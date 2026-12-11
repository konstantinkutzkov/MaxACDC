// WMaxACDC (C41, step 2, 21 Nov): MaxACDC's constraints with weights, written at the start as clauses
// (-acdc-encode). The encoder is MaxACDC's (maxacdc/code/core/AcdcEncode.cc, C17 to C33), changed for
// weights as tools/acdcw.py is (C07, step 2; notes/c07_design.md, sections 2 and 5):
//   - the score that orients each variable, the bound and the terms are weight sums, and a soft clause of
//     three or more literals gives a term of its own weight; weights, bounds and sums are 64-bit;
//   - the delay of a counting constraint is the fewest terms whose weight exceeds the bound, plus the
//     escapes (-acdc-delay-maxacdc: MaxACDC's floor(bound / gcd) + 1 plus the escapes, the same for equal
//     weights);
//   - the forms (encPlan): MaxACDC's choice among the plain family, Sinz's sequential counter (equal weights
//     only) and the generalized totalizer, the smallest, when MaxACDC's own count applies (a bound small
//     enough for its table of b + 1 counters, as on every unweighted formula), when the weights are equal
//     after their gcd, or when the constraint has at most -acdc-max-terms terms; there the plain family's
//     count enumerates the minimal sets when the bound is too large for the table, and the totalizer has a
//     cap. A wider constraint with large unequal weights keeps its -acdc-max-terms heaviest terms with the
//     same bound (fewer while it has more than -acdc-max-sets minimal sets) and takes the plain family:
//     weaker, still exact (acdcw.py's plan_form). So on unweighted formulas it chooses as MaxACDC does, and on
//     Biq Mac's Ising set it writes what acdcw.py writes.
// Step 3 (21 Nov): MaxACDC's hooks into the search (C18, steps 6 to 7c), in WMaxCDCL's code: the auxiliary
// variables are written out by encInline where WMaxCDCL's elimination would remove them (its rules, not
// MaxCDCL's), the others are not decision variables and are decided last (encCompNext, from pickBranchLit),
// they are not candidates of the elimination unless pure, and our long clauses are not candidates of the
// subsumption (acdcSkipSbsm, with the flag Clause::acdc()). MaxACDC's use counters, dummies and trial are
// left out; the trial comes in steps 4 to 6.
// This file holds:
//   - encInit: called once, in addHardClausesForSoftClauses, before the soft literals exist: the rounds of
//     simplification, every variable's constraint (and with -acdc-nonstrict its non-strict one), the
//     selection, the escapes and the forms written, then the units;
//   - encSelect: the delay gate and the budget, which leave constraints out;
//   - encPlan: the form of a counting constraint and its size, for both encSelect's estimate and the writer;
//   - encNewAux, encAddClause, encInline, encFlush: an auxiliary variable, a clause, the auxiliary variables
//     written out, the end of encInit's buffer;
//   - encCompNext: the last phase of decisions, called by pickBranchLit during the search;
//   - encGone: a variable that the preprocessing eliminated or substituted gets no constraint;
//   - encPrint: the line `c acdc-encode {...}`, at the end of the run.

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <sys/resource.h>  // C51 (24 Nov): encMemLine
#ifdef __APPLE__  // C51 (24 Nov): encMemLine
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

// C47 step 2 (23 Nov): a hash of a clause's literals, for the identical clauses of -acdc-dedup and for the
// clauses without auxiliary variables that -acdc-budget-measure=1 counts once (MaxACDC's).
static uint64_t encHashLits(const Lit* p, uint32_t n) {
  uint64_t h = 1469598103934665603ULL ^ (uint64_t)n;
  for (uint32_t i = 0; i < n; i++) {
    h ^= (uint64_t)toInt(p[i]) + 0x9e3779b97f4a7c15ULL;
    h *= 1099511628211ULL;
    h ^= h >> 29;
  }
  return h;
}

// C47 step 2: the clauses without auxiliary variables that the kept constraints write (both lists), or one
// candidate's new ones; by hash, each entry with its literals and, for a copy of a soft clause, its index.
struct Solver::EncWritten {
  std::unordered_map<uint64_t, std::vector<uint32_t>> idx;
  std::vector<Lit> lits;
  std::vector<uint64_t> beg, hash;
  std::vector<uint32_t> len;
  std::vector<int> soft;
  bool has(const Lit* p, uint32_t n, uint64_t h, int sf) const {
    auto it = idx.find(h);
    if (it == idx.end()) return false;
    for (uint32_t e : it->second)
      if ((sf >= 0 && soft[e] == sf) || (len[e] == n && std::equal(p, p + n, lits.begin() + beg[e]))) return true;
    return false;
  }
  void add(const Lit* p, uint32_t n, uint64_t h, int sf) {
    idx[h].push_back((uint32_t)len.size());
    beg.push_back(lits.size());
    hash.push_back(h);
    len.push_back(n);
    soft.push_back(sf);
    lits.insert(lits.end(), p, p + n);
  }
  void addAll(const EncWritten& o) {
    for (size_t e = 0; e < o.len.size(); e++) add(&o.lits[o.beg[e]], o.len[e], o.hash[e], o.soft[e]);
  }
  void clear() {
    idx.clear();
    lits.clear();
    beg.clear();
    hash.clear();
    len.clear();
    soft.clear();
  }
};

typedef int64_t W;  // weights, bounds and sums

// MaxACDC's cap of the plain family: a constraint with more minimal sets does not take that form.
static const uint64_t PLAIN_CAP = 1000000;
// WMaxACDC: the cap of the totalizer, its clauses plus auxiliary variables. With large unequal weights its
// nodes hold up to 2^n sums; MaxACDC's totalizer has no cap.
static const uint64_t GTE_CAP = 1000000;

bool Solver::encGone(Var v) {
  // Eliminated or substituted by the preprocessing: the search does not assign such a variable, so encInit
  // gives it no constraint.
  return isEliminated(v) || rpr[toInt(mkLit(v))] != lit_Undef;
}

Lit Solver::encNewAux(bool roleTrue, char kind) {
  // An auxiliary variable, numbered in encInit's buffer only (encAuxLo, encAuxLo + 1, ... in the order
  // made); encFlush makes it a solver variable. The value of its role (MaxACDC, C18 step 6): true for an
  // escape variable ("R all false"), false for a counter output, a chain variable or a term variable.
  assert(encBuffering);
  const Var v = encAuxLo + (Var)encVirtRole.size();
  encVirtRole.push_back(roleTrue ? 1 : 0);
  encVirtKind.push_back(kind);
  return mkLit(v);
}

void Solver::encInline(uint64_t otherClauses, uint64_t otherVars, size_t c0, size_t a0) {
  // WMaxACDC (C41, step 3; MaxACDC's encInline, C18 step 7b): WMaxCDCL's elimination by resolution
  // (eliminate(), buildElimHeap(), eliminateVar() in eliminateVars.cc) applied to our auxiliary variables
  // before they exist, on encInit's buffer, without its propagation and its budget. A variable that qualifies
  // is written out: its clauses are replaced by their resolvents (Davis and Putnam), so the written clauses
  // allow the same assignments of the other variables. The rules are WMaxCDCL's, which differ from MaxCDCL's:
  // a candidate has an occurrence (MaxCDCL also wanted fewer than 50 in one sign); round 1 (grow -2) keeps
  // the variable unless its resolvents have no more literals in all than its clauses; rounds 2 and 3 (grow 0,
  // 2) unless there are no more resolvents than its clauses plus grow, none longer than 20 literals
  // (clause_limit; MaxCDCL allowed 200 when one side has a single clause); tautologies do not count; only
  // round 1 runs when the formula has more than 20 clauses per variable. The order is the order made.
  // C47 step 2: only the buffer's clauses from c0 and the auxiliary variables from a0 (a candidate written
  // alone by encTrialSize, whose clauses hold no other auxiliary variable); encInit's call takes all.
  const int A = (int)(encVirtRole.size() - a0);
  encVirtGone.resize(encVirtRole.size());
  std::fill(encVirtGone.begin() + a0, encVirtGone.end(), 0);
  encBufDead.resize(encBufLen.size());
  std::fill(encBufDead.begin() + c0, encBufDead.end(), 0);
  if (A == 0) return;
  const Var lo = encAuxLo + (Var)a0;
  auto isAux = [&](Lit l) { return var(l) >= lo; };  // the original variables are below encAuxLo
  auto oidx = [&](Lit l) { return 2 * (size_t)(var(l) - lo) + (sign(l) ? 1 : 0); };
  std::vector<std::vector<uint32_t>> occ(2 * (size_t)A);
  std::vector<int> nocc(2 * (size_t)A, 0);
  uint64_t live = 0;
  auto attach = [&](uint32_t c) {
    for (uint32_t i = 0; i < encBufLen[c]; i++) {
      const Lit l = encBufLits[encBufBeg[c] + i];
      if (isAux(l)) {
        occ[oidx(l)].push_back(c);
        nocc[oidx(l)]++;
      }
    }
    live++;
  };
  auto kill = [&](uint32_t c) {
    encBufDead[c] = 1;
    for (uint32_t i = 0; i < encBufLen[c]; i++) {
      const Lit l = encBufLits[encBufBeg[c] + i];
      if (isAux(l)) nocc[oidx(l)]--;
    }
    live--;
  };
  for (uint32_t c = (uint32_t)c0; c < (uint32_t)encBufLen.size(); c++) attach(c);
  auto collect = [&](size_t o, std::vector<uint32_t>& out) {  // the live clauses of a literal
    out.clear();
    std::vector<uint32_t>& L = occ[o];
    size_t j = 0;
    for (size_t i = 0; i < L.size(); i++)
      if (!encBufDead[L[i]]) {
        L[j++] = L[i];
        out.push_back(L[i]);
      }
    L.resize(j);
  };
  std::vector<uint32_t> mark(2 * (size_t)(lo + A) + 2, 0);
  uint32_t stamp = 0;
  std::vector<uint32_t> P, N;
  std::vector<Lit> res;
  std::vector<std::vector<Lit>> resolvents;
  const int grows[3] = {-2, 0, 2};
  // WMaxCDCL's test; C51 (24 Nov): with the chain links that encWriteEscapes no longer makes, as before
  const bool limited = otherClauses + live + (uint64_t)encChainExtraClauses >
                       20 * (otherVars + (uint64_t)A + (uint64_t)encChainExtraVars);
  const uint32_t sizeLimit = 20;                                            // WMaxCDCL's clause_limit
  for (int r = 0; r < (limited ? 1 : 3); r++) {
    const int grow = grows[r];
    std::vector<int> cand;
    for (int k = 0; k < A; k++)
      if (!encVirtGone[a0 + k] && (nocc[2 * k] > 0 || nocc[2 * k + 1] > 0)) cand.push_back(k);
    for (int k : cand) {
      collect(2 * (size_t)k, P);
      collect(2 * (size_t)k + 1, N);
      const Var x = lo + k;
      long totalLits = 0;
      for (uint32_t c : P) totalLits += encBufLen[c];
      for (uint32_t c : N) totalLits += encBufLen[c];
      const long limit = (long)P.size() + (long)N.size() + grow;
      long cnt = 0, resLits = 0;
      bool keep = false;
      resolvents.clear();
      for (int pass = 0; pass < 2 && !keep; pass++) {  // pass 0: the bound; pass 1: the resolvents
        for (uint32_t cp : P) {
          stamp++;
          for (uint32_t i = 0; i < encBufLen[cp]; i++) {
            const Lit l = encBufLits[encBufBeg[cp] + i];
            if (var(l) != x) mark[toInt(l)] = stamp;
          }
          for (uint32_t cn : N) {
            uint32_t sz = encBufLen[cp] - 1;
            bool taut = false;
            for (uint32_t i = 0; i < encBufLen[cn]; i++) {
              const Lit l = encBufLits[encBufBeg[cn] + i];
              if (var(l) == x) continue;
              if (mark[toInt(~l)] == stamp) {
                taut = true;
                break;
              }
              if (mark[toInt(l)] != stamp) sz++;
            }
            if (taut) continue;
            if (pass == 0) {
              if (grow < 0) {
                cnt++;
                resLits += sz;
                if (resLits > totalLits) keep = true;
              } else if (++cnt > limit || sz > sizeLimit)
                keep = true;
              if (keep) break;
            } else {
              res.clear();
              for (uint32_t i = 0; i < encBufLen[cp]; i++) {
                const Lit l = encBufLits[encBufBeg[cp] + i];
                if (var(l) != x) res.push_back(l);
              }
              for (uint32_t i = 0; i < encBufLen[cn]; i++) {
                const Lit l = encBufLits[encBufBeg[cn] + i];
                if (var(l) != x && mark[toInt(l)] != stamp) res.push_back(l);
              }
              resolvents.push_back(res);
            }
          }
          if (keep) break;
        }
      }
      if (keep) continue;
      for (uint32_t c : P) kill(c);
      for (uint32_t c : N) kill(c);
      for (auto& rc : resolvents) {
        assert(!rc.empty());
        std::sort(rc.begin(), rc.end());
        encBufBeg.push_back(encBufLits.size());
        encBufLen.push_back((uint32_t)rc.size());
        encBufDead.push_back(0);
        for (Lit l : rc) encBufLits.push_back(l);
        attach((uint32_t)encBufLen.size() - 1);
      }
      encVirtGone[a0 + k] = 1;
      switch (encVirtKind[a0 + k]) {  // the counters (encTrialSize puts them back)
        case 'e': encInlineEsc++; break;
        case 'c': encInlineChain++; break;
        case 't': encInlineTerm++; break;
        default: encInlineCounter++; break;
      }
    }
  }
}

void Solver::encFlush() {
  // The auxiliary variables that encInline keeps become solver variables, in the order made and contiguous
  // from encAuxLo (encCompNext's cursor runs over them). Step 3 (as MaxACDC, C18 step 6): they are not
  // decision variables, so the search never branches on them, and pickBranchLit decides the open ones last,
  // each with the value of its role (encCompNext). Then the clauses go to WMaxCDCL through encAddClause,
  // renumbered.
  assert(!encBuffering);
  const int A = (int)encVirtRole.size();
  std::vector<Var> real(A, var_Undef);
  for (int k = 0; k < A; k++) {
    if (encVirtGone[k]) continue;
    const bool roleTrue = encVirtRole[k];
    const Var v = newVar(!roleTrue, false);
    assert(v == encAuxLo + (Var)encAuxNeg.size());
    encAuxNeg.push_back(roleTrue ? 0 : 1);
    encAux++;
    real[k] = v;
  }
  // C47 step 2, -acdc-dedup: a clause identical to one written before is skipped. The buffer's clauses are
  // sorted and the renumbering keeps the order of the variables, so two written clauses are identical exactly
  // when their buffer literals are: a table of the clauses' hashes (open addressing) finds them.
  std::vector<uint32_t> seen;
  std::vector<uint64_t> seenHash;
  size_t mask = 0;
  if (encDedup) {
    size_t live = 0;
    for (size_t c = 0; c < encBufLen.size(); c++) live += !encBufDead[c];
    size_t cap = 16;
    while (cap < 2 * live) cap <<= 1;
    seen.assign(cap, 0);
    mask = cap - 1;
    seenHash.assign(encBufLen.size(), 0);
  }
  vec<Lit> ps;
  for (size_t c = 0; c < encBufLen.size(); c++) {
    if (encBufDead[c]) continue;
    if (encDedup) {
      const Lit* q = &encBufLits[encBufBeg[c]];
      const uint64_t h = encHashLits(q, encBufLen[c]);
      size_t at = h & mask;
      bool dup = false;
      while (seen[at]) {
        const uint32_t d = seen[at] - 1;
        if (seenHash[d] == h && encBufLen[d] == encBufLen[c] && std::equal(q, q + encBufLen[c], &encBufLits[encBufBeg[d]])) {
          dup = true;
          break;
        }
        at = (at + 1) & mask;
      }
      if (dup) {
        encDupSkipped++;
        continue;
      }
      seen[at] = (uint32_t)c + 1;
      seenHash[c] = h;
    }
    ps.clear();
    for (uint32_t i = 0; i < encBufLen[c]; i++) {
      Lit l = encBufLits[encBufBeg[c] + i];
      if (var(l) >= encAuxLo) {
        const Var w = real[var(l) - encAuxLo];
        assert(w != var_Undef);
        l = mkLit(w, sign(l));
      }
      ps.push(l);
    }
    encAddClause(ps);
  }
  std::vector<Lit>().swap(encBufLits);
  std::vector<uint64_t>().swap(encBufBeg);
  std::vector<uint32_t>().swap(encBufLen);
  std::vector<char>().swap(encBufDead);
  std::vector<char>().swap(encVirtRole);
  std::vector<char>().swap(encVirtKind);
  std::vector<char>().swap(encVirtGone);
}

Lit Solver::encCompNext() {
  // WMaxACDC (C41, step 3; MaxACDC's encCompNext, C18 step 6): the next open auxiliary variable, with the
  // value of its role, or lit_Undef. The variables before the cursor are assigned (a backtrack resets it); at
  // the end, one check pass from the start finds any open variable the cursor missed (counted; none is
  // expected). A variable that WMaxCDCL eliminated gets its value from WMaxCDCL's own extension of the model,
  // and one it made a decision variable is decided by the heap. With the original variables assigned and no
  // conflict, the values of the roles are those of the canonical extension, which satisfies every clause of
  // the encodings.
  const int N = (int)encAuxNeg.size();
  const int start = encCompCursor;
  for (int pass = 0; pass < 2; pass++) {
    for (; encCompCursor < N; encCompCursor++) {
      const Var v = encAuxLo + encCompCursor;
      if (value(v) != l_Undef || isEliminated(v) || decision[v]) continue;
      if (pass == 1) encCompMissed++;
      if (encCompLevel < 0) encCompLevel = decisionLevel() + 1;
      encCompDecisions++;
      return mkLit(v, encAuxNeg[encCompCursor]);
    }
    if (pass == 0) {
      if (start == 0) break;  // the whole range was scanned
      encCompCursor = 0;
    }
  }
  return lit_Undef;
}

void Solver::encAddClause(vec<Lit>& ps) {
  // An ordinary permanent hard clause, written as WMaxCDCL writes its soft-literal clauses
  // (createHardClausesFromLits). Repeated literals are merged and a tautology is dropped; a unit goes on
  // the trail at level 0 at the end of encInit. Every literal is unassigned here.
  sort(ps);
  int j = 0;
  for (int i = 0; i < ps.size(); i++) {
    if (j > 0 && ps[i] == ps[j - 1]) continue;
    if (j > 0 && ps[i] == ~ps[j - 1]) return;  // sorted: x and -x are neighbours
    ps[j++] = ps[i];
  }
  ps.shrink(ps.size() - j);
  assert(ps.size() >= 1);
  if (encBuffering) {
    encBufBeg.push_back(encBufLits.size());
    encBufLen.push_back((uint32_t)ps.size());
    for (int i = 0; i < ps.size(); i++) encBufLits.push_back(ps[i]);
    return;
  }
  encClauses++;
  encLits += ps.size();
  if (encDump) {
    printf("c acdc-enc clause");
    for (int i = 0; i < ps.size(); i++) printf(" %d", (var(ps[i]) + 1) * (sign(ps[i]) ? -1 : 1));
    printf(" 0\n");
  }
  if (ps.size() == 1) {
    encUnitClauses++;
    encPendingUnits.push_back(ps[0]);
    return;
  }
  CRef cr = ca.alloc(ps, false);
  ca[cr].setAcdc(true);  // step 3 (as MaxACDC, C18 step 7): kept out of the subsumption when long
  clauses.push(cr);
  attachClause(cr);
}

// The minimal sets of terms whose weight exceeds the bound, the weights sorted in decreasing order: a
// depth-first search that adds terms in that order and stops a set as soon as it exceeds the bound. So the
// term that completes a set is its lightest, every proper subset weighs at most the bound, and every
// minimal set is found. suffix[j] is the weight of the terms j, j + 1, ... At most cap sets are kept (with
// keep); count goes up to cap + 1. MaxACDC's encCovers, with 64-bit weights.
static void encCovers(const std::vector<W>& w, const std::vector<W>& suffix, W bound, int from, W sum,
                      std::vector<int>& chosen, std::vector<std::vector<int>>& out, uint64_t& count, uint64_t cap,
                      bool keep) {
  for (int j = from; j < (int)w.size() && count <= cap; j++) {
    if (sum + suffix[j] <= bound) return;  // the terms left cannot exceed the bound
    chosen.push_back(j);
    if (sum + w[j] > bound) {
      count++;
      if (keep && count <= cap) out.push_back(chosen);
    } else
      encCovers(w, suffix, bound, j + 1, sum + w[j], chosen, out, count, cap, keep);
    chosen.pop_back();
  }
}

// The number of those sets, saturated at cap + 1. MaxACDC's table of b + 1 counters (c18_sizes.py,
// plain_count) when the table is small; with a large bound (large weights) the sets are enumerated, up to
// cap + 1 of them. Both count the same sets.
static uint64_t encPlainCount(const std::vector<W>& wDesc, W b, uint64_t cap) {
  if (b < 0) return 0;
  if ((uint64_t)b < 2000000 && ((uint64_t)b + 1) * (uint64_t)wDesc.size() <= 2000000ULL) {
    std::vector<uint64_t> cnt((size_t)b + 1, 0);
    cnt[0] = 1;
    uint64_t total = 0;
    for (W w : wDesc) {
      for (W s = std::max<W>(0, b - w + 1); s <= b; s++) total = std::min(cap + 1, total + cnt[(size_t)s]);
      for (W s = b; s >= w; s--) cnt[(size_t)s] = std::min(cap + 1, cnt[(size_t)s] + cnt[(size_t)(s - w)]);
    }
    return total;
  }
  std::vector<W> suffix(wDesc.size() + 1, 0);
  for (long i = (long)wDesc.size() - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + wDesc[i];
  std::vector<int> chosen;
  std::vector<std::vector<int>> none;
  uint64_t count = 0;
  encCovers(wDesc, suffix, b, 0, 0, chosen, none, count, cap, false);
  return count;
}

static W encGcd(W a, W b) {
  while (b) {
    W t = a % b;
    a = b;
    b = t;
  }
  return a;
}

// The clauses and auxiliary variables of the generalized totalizer over the weights w, cut at K; a node
// returns its output values. MaxACDC's encGteNode with 64-bit values, which must stay the mirror image of
// the writer's gte in encInit: the same split of the inputs, the same pairs of child values (0 included, the
// pair 0, 0 left out), the same cut at K and, at the root, only the output K. WMaxACDC: false once the
// clauses plus variables pass cap.
#ifndef NDEBUG  // C51 (24 Nov): the counts until C51, against which the debug builds check encGteCount
static bool encGteNode(const std::vector<W>& w, W K, int lo, int hi, bool root, uint64_t& ncl, uint64_t& naux,
                       uint64_t cap, std::map<W, int>& out) {
  out.clear();
  if (hi - lo == 1) {
    out[std::min(w[lo], K)] = 1;
    return true;
  }
  const int mid = (lo + hi) / 2;
  std::map<W, int> A, C;
  if (!encGteNode(w, K, lo, mid, false, ncl, naux, cap, A)) return false;
  if (!encGteNode(w, K, mid, hi, false, ncl, naux, cap, C)) return false;
  std::vector<W> av(1, 0), cv(1, 0);
  for (auto& kv : A) av.push_back(kv.first);
  for (auto& kv : C) cv.push_back(kv.first);
  for (W a : av)
    for (W c : cv) {
      if (a == 0 && c == 0) continue;
      const W val = std::min(a + c, K);
      if (root && val < K) continue;
      if (!out.count(val)) {
        naux++;
        out[val] = 1;
      }
      ncl++;
      if (ncl + naux > cap) return false;
    }
  return true;
}
#endif

// C51 (24 Nov; the user: "Yes, implement it"; notes/c51_form_choice.md): the counts of the form choice without walking
// the pairs of values. encGteNode (above; since C51 only in the debug builds, which check the new counts against it)
// counts at each node of the totalizer one clause for every pair (a, c) of its children's values, 0 included and the
// pair 0, 0 left out, one variable for every new value min(a + c, K), and at the root only the pairs reaching K. It
// walked the pairs with a std::map lookup each: about n^2/2 map operations for n terms of unit weight, 38 of the
// encoder's 40 s on circuit-debugging. The same numbers here: a node other than the root has (alpha + 1)(gamma + 1) - 1
// clauses, alpha and gamma being its children's numbers of values; the root's clauses are the pairs reaching K,
// counted in one pass over the two sorted lists; the new variables are the distinct sums. With unit weights the values
// below a node are 1, ..., min(leaves, K), so a node adds min(alpha + gamma, K) of them; with other weights the sums
// go into a bitset over 0..K, by shifts of the larger list or pair by pair, whichever costs less (a sorted list of the
// sums when K passes 2^26). And the plain family of unit weights: every set of b + 1 terms exceeds the bound and no
// smaller one does, so it has C(n, b + 1) sets (encBinomSat), where encPlainCount filled a table of b + 1 counters per
// term.

// min(C(n, k), sat): C(n - k + i, i) for i = 1, ..., k is an integer at every step and does not decrease
static uint64_t encBinomSat(uint64_t n, uint64_t k, uint64_t sat) {
  if (k > n) return 0;
  if (k > n - k) k = n - k;
  unsigned __int128 r = 1;
  for (uint64_t i = 1; i <= k; i++) {
    r = r * (unsigned __int128)(n - k + i) / i;
    if (r >= sat) return sat;
  }
  return (uint64_t)r;
}

// the pairs (a, c) with a + c >= K, a in {0} + A and c in {0} + C, both lists ascending
template <typename T>
static uint64_t encReach(const std::vector<T>& A, const std::vector<T>& C, T K) {
  uint64_t reach = 0;
  size_t p = A.size();  // A[p], A[p + 1], ... reach the need
  for (size_t j = 0; j <= C.size(); j++) {
    const T need = K - (j ? C[j - 1] : 0);  // falls as c rises
    while (p > 0 && A[p - 1] >= need) p--;
    reach += (uint64_t)(A.size() - p) + (need <= 0 ? 1 : 0);
  }
  return reach;
}

// the distinct min(a + c, K) > 0, a in {0} + A and c in {0} + C, ascending (A and C ascending, values in [1, K])
template <typename T>
static void encSumset(const std::vector<T>& A, const std::vector<T>& C, T K, std::vector<T>& out) {
  out.clear();
  const std::vector<T>& big = A.size() >= C.size() ? A : C;
  const std::vector<T>& small = A.size() >= C.size() ? C : A;
  const uint64_t pairs = (uint64_t)(big.size() + 1) * (uint64_t)(small.size() + 1);
  if (K > ((T)1 << 26)) {
    std::vector<T> s;
    s.reserve(pairs);
    for (size_t i = 0; i <= big.size(); i++)
      for (size_t j = 0; j <= small.size(); j++) {
        const int64_t v = (int64_t)(i ? big[i - 1] : 0) + (int64_t)(j ? small[j - 1] : 0);
        if (v > 0) s.push_back(v < (int64_t)K ? (T)v : K);
      }
    std::sort(s.begin(), s.end());
    s.erase(std::unique(s.begin(), s.end()), s.end());
    out.swap(s);
    return;
  }
  const size_t words = ((size_t)K >> 6) + 1;  // bits 0..K
  std::vector<uint64_t> acc(words, 0);
  if (pairs <= (uint64_t)(small.size() + 1) * words) {
    for (size_t i = 0; i <= big.size(); i++)
      for (size_t j = 0; j <= small.size(); j++) {
        const T s = (i ? big[i - 1] : 0) + (j ? small[j - 1] : 0);
        const size_t v = (size_t)(s < K ? s : K);
        acc[v >> 6] |= 1ULL << (v & 63);
      }
  } else {
    std::vector<uint64_t> base(words, 0);
    base[0] |= 1;  // a = 0
    for (T a : big) base[(size_t)a >> 6] |= 1ULL << ((size_t)a & 63);
    const T maxBig = big.empty() ? 0 : big.back();
    for (size_t j = 0; j <= small.size(); j++) {
      const T c = j ? small[j - 1] : 0;
      if (maxBig + c >= K) acc[(size_t)K >> 6] |= 1ULL << ((size_t)K & 63);  // a sum reaching K, folded into K
      const size_t ws = (size_t)c >> 6, bs = (size_t)c & 63;
      for (size_t i = words; i-- > ws;) {  // acc |= base << c, the bits past the last word dropped
        uint64_t v = base[i - ws] << bs;
        if (bs && i > ws) v |= base[i - ws - 1] >> (64 - bs);
        acc[i] |= v;
      }
    }
  }
  const size_t last = (size_t)K & 63;  // the bits past K are sums folded into K; 0 only from the pair 0, 0
  if (last < 63) acc[words - 1] &= (2ULL << last) - 1;
  acc[0] &= ~1ULL;
  for (size_t i = 0; i < words; i++)
    for (uint64_t x = acc[i]; x; x &= x - 1) out.push_back((T)(i * 64 + (size_t)__builtin_ctzll(x)));
}

// the number of values of a node of unit weights (1, ..., that number); false once clauses plus variables pass cap
static bool encGteUnitCap(W K, int lo, int hi, bool root, uint64_t& ncl, uint64_t& naux, uint64_t cap, uint64_t& m) {
  if (hi - lo == 1) {
    m = 1;  // min(1, K), K >= 1
    return true;
  }
  const int mid = (lo + hi) / 2;
  uint64_t a = 0, c = 0;
  if (!encGteUnitCap(K, lo, mid, false, ncl, naux, cap, a)) return false;
  if (!encGteUnitCap(K, mid, hi, false, ncl, naux, cap, c)) return false;
  if (root) {
    uint64_t reach = 0;  // the pairs (x, y), x <= a, y <= c, with x + y >= K
    for (uint64_t y = 0; y <= c; y++) {
      const W need = std::max<W>(0, K - (W)y);
      if (need <= (W)a) reach += a - (uint64_t)need + 1;
    }
    ncl += reach;
    naux += reach > 0 ? 1 : 0;
    m = reach > 0 ? 1 : 0;
    return ncl + naux <= cap;
  }
  ncl += (a + 1) * (c + 1) - 1;
  if (ncl + naux > cap) return false;  // the node's clauses alone pass the cap: its sums are not needed
  m = std::min<uint64_t>(a + c, (uint64_t)K);
  naux += m;
  return ncl + naux <= cap;
}

// a node's values, ascending, for weights other than unit; false once clauses plus variables pass cap
static bool encGteValsCap(const std::vector<W>& w, W K, int lo, int hi, bool root, uint64_t& ncl, uint64_t& naux,
                          uint64_t cap, std::vector<W>& out) {
  out.clear();
  if (hi - lo == 1) {
    out.push_back(std::min(w[lo], K));
    return true;
  }
  const int mid = (lo + hi) / 2;
  std::vector<W> A, C;
  if (!encGteValsCap(w, K, lo, mid, false, ncl, naux, cap, A)) return false;
  if (!encGteValsCap(w, K, mid, hi, false, ncl, naux, cap, C)) return false;
  if (root) {
    const uint64_t reach = encReach(A, C, K);
    ncl += reach;
    if (reach > 0) {
      naux++;
      out.push_back(K);
    }
    return ncl + naux <= cap;
  }
  ncl += (uint64_t)(A.size() + 1) * (uint64_t)(C.size() + 1) - 1;
  if (ncl + naux > cap) return false;  // the node's clauses alone pass the cap: its sums are not needed
  encSumset(A, C, K, out);
  naux += out.size();
  return ncl + naux <= cap;
}

// encGteNode's counts and answer over the terms w (at least one), cut at K: the running total of clauses plus
// variables only grows, so passing cap at a node gives the same false as passing it at a pair
static bool encGteCount(const std::vector<W>& w, W K, bool unit, uint64_t cap, uint64_t& ncl, uint64_t& naux) {
  if (unit) {
    uint64_t m = 0;
    return encGteUnitCap(K, 0, (int)w.size(), true, ncl, naux, cap, m);
  }
  std::vector<W> out;
  return encGteValsCap(w, K, 0, (int)w.size(), true, ncl, naux, cap, out);
}

// Solver::EncC is defined in core/Solver.h so core/AcdcLazy.cc shares it.

void Solver::encPlan(EncC& c) {
  // The form of a counting constraint and its size (MaxACDC's encChooseForm, C20 and C21: encSelect's
  // estimate and the writer both use it, so the budget counts the form that is written), with weights.
  if (c.form >= 0) return;
  const int L = (int)c.lits.size(), Cn = (int)c.conj.size(), n = L + Cn + (int)c.disj.size();
  std::vector<W> wt(n);
  for (int i = 0; i < L; i++) wt[i] = c.lits[i].second;
  for (int i = 0; i < Cn; i++) wt[L + i] = c.conj[i].first;
  for (int i = L + Cn; i < n; i++) wt[i] = c.disj[i - L - Cn].first;
  c.order.resize(n);
  for (int i = 0; i < n; i++) c.order[i] = i;
  std::stable_sort(c.order.begin(), c.order.end(), [&](int a, int q) { return wt[a] > wt[q]; });
  auto heaviest = [&](int k, W& gd, W& b) {  // the k heaviest weights, divided by their gcd
    gd = 0;
    for (int i = 0; i < k; i++) gd = encGcd(gd, wt[c.order[i]]);
    if (gd <= 0) gd = 1;
    std::vector<W> wd(k);
    for (int i = 0; i < k; i++) wd[i] = wt[c.order[i]] / gd;
    b = c.bound / gd;
    return wd;
  };
  W gd = 1, b = 0;
  std::vector<W> wd = heaviest(n, gd, b);
  bool equal = true;
  for (W x : wd) equal = equal && x == 1;
  // MaxACDC's choice when its own count applies (the table of b + 1 counters, as on every unweighted
  // formula, whose merged terms may weigh 1, 2, ...), when the weights are equal, or when the constraint is
  // narrow; otherwise, with large unequal weights over many terms, the cut below.
  const bool table = (uint64_t)b < 2000000 && ((uint64_t)b + 1) * (uint64_t)n <= 2000000ULL;
  if (table || equal || n <= encMaxTerms) {
    // MaxACDC's choice: the totalizer by default, the sequential counter when it is strictly smaller, and the
    // plain family when it is no larger than the smaller of these two.
    // C51 (24 Nov): the plain family of unit weights as a binomial, the totalizer's counts without walking the pairs
    const uint64_t plain =
        equal && b >= 0 ? encBinomSat((uint64_t)n, (uint64_t)b + 1, PLAIN_CAP + 1) : encPlainCount(wd, b, PLAIN_CAP);
    uint64_t gcl = 1, gaux = 0;  // the guard clause
    const bool gteOk = encGteCount(wd, b + 1, equal, GTE_CAP, gcl, gaux);
#ifndef NDEBUG
    {  // the counts until C51 must be the same
      uint64_t ocl = 1, oaux = 0;
      std::map<W, int> oroot;
      const bool ook = encGteNode(wd, b + 1, 0, n, true, ocl, oaux, GTE_CAP, oroot);
      assert(ook == gteOk && (!ook || (ocl == gcl && oaux == gaux)) && "C51: the totalizer's counts");
      assert(encPlainCount(wd, b, PLAIN_CAP) == plain && "C51: the plain family's count");
    }
#endif
    const bool seqOk = equal && b >= 1;
    const uint64_t nIn = (uint64_t)n, ub = (uint64_t)b;
    const uint64_t scl = seqOk ? 2 * nIn * ub + nIn - 3 * ub - 1 : 0;
    const uint64_t saux = seqOk ? ub * (nIn - 1) : 0;
    int form = gteOk ? 2 : -1;
    uint64_t size = gteOk ? gcl + gaux : UINT64_MAX;
    if (seqOk && scl + saux < size) {
      form = 1;
      size = scl + saux;
    }
    if (plain <= PLAIN_CAP && plain <= size) {
      form = 0;
      size = plain;
    }
    if (form >= 0) {
      c.form = form;
      c.size = size;
      c.keep = n;
      c.gd = gd;
      c.b = b;
      return;
    }
  }
  // The cut (acdcw.py's plan_form): the -acdc-max-terms heaviest terms with the same bound, fewer while they
  // have more than -acdc-max-sets minimal sets; the plain family.
  int k = std::min(n, encMaxTerms);
  uint64_t sets = 0;
  for (;; k--) {
    wd = heaviest(k, gd, b);
    sets = encPlainCount(wd, b, (uint64_t)encMaxSets);
    if (sets <= (uint64_t)encMaxSets || k <= 1) break;
  }
  c.form = 0;
  c.size = sets;
  c.keep = k;
  c.cut = k < n;
  c.gd = gd;
  c.b = b;
}

// C51 (24 Nov; the user: "we must first understand if we created the memory issue or it is a special case in
// MaxCDCL"): the process's memory when the encoder starts and when it ends, flushed at once: resident (rss), the heap
// in use (malloc, macOS only) and the peak resident set so far, with the process's CPU time.
static void encMemLine(const char* when, double cpu) {
  double rss = -1, heap = -1, peak = -1;
  struct rusage ru;
#ifdef __APPLE__
  if (getrusage(RUSAGE_SELF, &ru) == 0) peak = (double)ru.ru_maxrss / 1048576.0;  // bytes on macOS
  mach_task_basic_info_data_t info;
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS)
    rss = (double)info.resident_size / 1048576.0;
  malloc_statistics_t mst;
  malloc_zone_statistics(NULL, &mst);
  heap = (double)mst.size_in_use / 1048576.0;
#else
  if (getrusage(RUSAGE_SELF, &ru) == 0) peak = (double)ru.ru_maxrss / 1024.0;  // KiB on Linux
#endif
  printf("c acdc-mem encoder %s: rss %.0f MiB, heap %.0f MiB, peak rss %.0f MiB, cpu %.1f s\n", when, rss, heap, peak,
         cpu);
  fflush(stdout);
}

struct EncOcc {
  std::vector<uint64_t> head;
  std::vector<int> data;
  void build(size_t nLits, const std::vector<std::vector<Lit>>& clauses) {
    head.assign(nLits + 1, 0);
    uint64_t total = 0;
    for (const auto& c : clauses) {
      total += c.size();
      for (Lit l : c) head[(size_t)toInt(l) + 1]++;
    }
    for (size_t i = 0; i < nLits; i++) head[i + 1] += head[i];
    data.resize((size_t)total);
    std::vector<uint64_t> pos(head.begin(), head.begin() + nLits);
    for (size_t i = 0; i < clauses.size(); i++)
      for (Lit l : clauses[i]) data[(size_t)pos[(size_t)toInt(l)]++] = (int)i;
  }
  size_t size(size_t li) const { return (size_t)(head[li + 1] - head[li]); }
  bool empty(size_t li) const { return head[li] == head[li + 1]; }
  void release() {
    std::vector<uint64_t>().swap(head);
    std::vector<int>().swap(data);
  }
};

void Solver::encInit() {
  // Called in addHardClausesForSoftClauses before WMaxCDCL turns the soft clauses into soft literals, after
  // its first preprocessing: clauses holds the hard clauses left, softClauses the soft clauses, and
  // weightsBckp[i] the weight of softClauses[i]. The constraints follow tools/acdcw.py (build, classify):
  // Lemma 2.4' with weights in MaxACDC's orientation, for the clauses under the level-0 assignment.
  const double t0 = cpuTime();
  encMemLine("start", t0);
  // C51 (24 Nov; the user: "Yes, add the timings and run the four files"): the CPU time of each stage, summed over the
  // rounds and printed when the encoder ends (c acdc-time): the copies (H, S, the occurrence lists, d1/d2), the
  // candidates (pass 1), the tests (the records and both phases), finishing (pass 3), the units between rounds, the
  // selection (with the dump of the formula), the escape writer, the constraints, the inlining (with -acdc-dummy-long's
  // clauses), the flush and the rest (the last units)
  double tLap = t0;
  double tStage[11] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
  auto lap = [&](int k) {
    const double t = cpuTime();
    tStage[k] += t - tLap;
    tLap = t;
  };
  encRan = true;
  const int n = nVars();
  encAuxLo = n;
  // The rounds (MaxACDC, C18 step 7c): the hard and soft clauses under the level-0 assignment; every free
  // variable's constraint; an escape whose rest R the hard clauses refute by unit propagation can never hold
  // and is left out, and a refuted binary escape (-l v r) gives the unit r, which follows from the hard
  // clauses; the literals of the fixed kind and those units are set at level 0 and propagated, and the next
  // round starts from the reduced formula. The last round sets no unit; its constraints are written.
  std::vector<std::vector<Lit>> H, S;
  std::vector<W> Sw;  // the weight of each soft clause of S
  EncOcc hocc, socc;
  std::vector<W> w1, w2;  // the weight of the soft units (x), and of the soft clauses of two or more literals with
                          // x (C43; the binary ones only with -acdc-orient-short)
  std::vector<Lit> tmp;
  auto reduced = [&](Clause& c) {  // false if the clause drops out; fast path for size <= 2
    tmp.clear();
    for (int j = 0; j < c.size(); j++) {
      const lbool v = value(c[j]);
      if (v == l_True) return false;
      if (v == l_Undef) tmp.push_back(c[j]);
    }
    const size_t sz = tmp.size();
    if (sz == 0) return false;
    if (sz == 1) return true;
    if (sz == 2) {
      if (tmp[0] == ~tmp[1]) return false;
      if (tmp[1] < tmp[0]) std::swap(tmp[0], tmp[1]);
      if (tmp[0] == tmp[1]) tmp.pop_back();
      return true;
    }
    std::sort(tmp.begin(), tmp.end());
    tmp.erase(std::unique(tmp.begin(), tmp.end()), tmp.end());
    for (size_t j = 1; j < tmp.size(); j++)
      if (tmp[j] == ~tmp[j - 1]) return false;  // sorted: x and -x are neighbours
    return !tmp.empty();
  };
  auto filterHardInPlace = [&](std::vector<std::vector<Lit>>& vec) {
    size_t out = 0;
    for (size_t i = 0; i < vec.size(); i++) {
      auto& c = vec[i];
      bool sat = false;
      size_t j = 0;
      for (Lit l : c) {
        const lbool v = value(l);
        if (v == l_True) {
          sat = true;
          break;
        }
        if (v == l_Undef) c[j++] = l;
      }
      if (!sat && j > 0) {
        c.resize(j);
        if (out != i) vec[out] = std::move(c);
        out++;
      }
    }
    vec.resize(out);
  };
  auto filterSoftInPlace = [&](std::vector<std::vector<Lit>>& vec, std::vector<W>& wts) {
    size_t out = 0;
    for (size_t i = 0; i < vec.size(); i++) {
      auto& c = vec[i];
      bool sat = false;
      size_t j = 0;
      for (Lit l : c) {
        const lbool v = value(l);
        if (v == l_True) {
          sat = true;
          break;
        }
        if (v == l_Undef) c[j++] = l;
      }
      if (!sat && j > 0) {
        c.resize(j);
        if (out != i) {
          vec[out] = std::move(c);
          wts[out] = wts[i];
        }
        out++;
      }
    }
    vec.resize(out);
    wts.resize(out);
  };
  auto dimacs = [](Lit l) { return (var(l) + 1) * (sign(l) ? -1 : 1); };
  // Does unit propagation over the hard clauses refute "every literal of h but notPref false"? WMaxCDCL's
  // propagation at level 0 with its undo: no soft literal exists yet and the soft clauses are not watched.
  auto refuted = [&](const std::vector<Lit>& h, Lit notPref) -> bool {
    // C51 (23 Nov): on formulas with many hard clauses these tests took up to 2 minutes (C49's encoder check:
    // millions of tests per round, each a propagation over the hard clauses). The loop below leaves out the
    // tests that cannot change what is written; as a safety net the work is also counted in propagation
    // ticks (s_ticks), as the solver bounds each of its own simplifications by 10^9 (simplifyTicksLimit):
    // past -acdc-esc-ticks no test starts and the escape stays in its constraint, which is sound (the
    // constraint is only longer).
    if (encEscTicksMax > 0 && encEscTicks >= encEscTicksMax) {
      encEscSkipped++;
      return false;
    }
    encEscTests++;
    const uint64_t ticks0 = s_ticks;
    trailRecord = trail.size();
    falseLitsRecord = falseLits.size();
    bool confl = false;
    for (Lit r : h) {
      if (r == notPref) continue;
      if (value(r) == l_True) {
        confl = true;
        break;
      }
      if (value(r) == l_False) continue;
      simpleUncheckEnqueue(~r);
      if (simplePropagate() != CRef_Undef) {
        confl = true;
        break;
      }
    }
    cancelUntilRecord(trailRecord);
    softConflictFlag = false;
    encEscTicks += s_ticks - ticks0;
    return confl;
  };
  // Sets units at level 0 and propagates. The units hold in some optimal solution if the hard clauses have
  // a model (Lemma 3.1, and the escape units follow from the hard clauses), so a conflict means that the
  // hard clauses have none: then ok is false and initialization() reports it (WMaxACDC; MaxACDC asserts).
  auto setUnits = [&](const std::vector<Lit>& us) -> bool {
    bool enq = false;
    for (Lit u : us) {
      if (value(u) == l_True) continue;
      if (value(u) == l_False) return false;
      uncheckedEnqueue(u);
      enq = true;
    }
    if (enq) {
      CRef confl = propagate();
      softConflictFlag = false;
      if (confl != CRef_Undef) return false;
    }
    return true;
  };

  std::vector<EncC> cs;  // the constraints of the round
  std::vector<EncC> ns;  // C33: the non-strict constraints of the round (-acdc-nonstrict)
  std::string dumpLines;  // the last round's constraint lines for -acdc-encode-dump
  // C51 (24 Nov): pass 1's output, in the order of the variables: a dump line (a variable gone, a constraint void by
  // its count) or a constraint, finished in pass 3 after the tests (res: per escape, 1 when refuted)
  struct EncItem {
    bool isCons = false;
    Var v = 0;
    bool nonstrict = false;
    std::string text;
    EncC c;
    std::vector<char> res;
  };
  // C51 (24 Nov; the user: "You choose the seed and run the simpler version"): one phase of escape tests, in a random
  // order fixed by -acdc-esc-seed, the round and the phase (Fisher-Yates with splitmix64, the same on every platform).
  // After every 256 tests the phase stops when its yield is predicted too low: with s results in its W ticks so far,
  // the upper 95% bound on its rate, (s + 2 + 1.645 sqrt(s + 1)) / W (above the exact Poisson bound, which is 3 / W
  // for s = 0), below one result per -acdc-esc-yield ticks, once W reaches that many. The tests left are not made
  // (esc_stopped), so their escapes stay in their constraints, which is sound. A random order makes the tests made so
  // far a uniform sample of the phase, so their yield predicts the rest without the bias of the variables' order.
  // C51 (24 Nov; the user: "Can we just switch back the order after our trial that decided that we should
  // continue?"): the random order serves the prediction alone, and it costs time: where the gate rule's version and
  // this one both ran to the net (92 instances in C51's long tests), 10^9 ticks took a median 4.6 s in the
  // variables' order and 12.2 s in the random one, most likely as consecutive tests in the variables' order start
  // next to each other and find their clauses in the cache. So the random order is a trial: at the same checks the
  // phase switches when even the lower 95% bound on its rate, (s - 1.645 sqrt(s)) / W, is above one result per
  // -acdc-esc-yield ticks; the tests left are then made in the order of the list (the variables'), without further
  // checks since they are no longer a uniform sample (esc_switches), and the net bounds them as before. A phase made
  // to its end gives the same results in any order. With -acdc-esc-yield=0 nothing is predicted: the list's order.
  auto escPhase = [&](size_t count, uint64_t phase, auto&& test) {
    if (encEscYield == 0) {
      for (size_t k = 0; k < count; k++) test(k);
      return;
    }
    std::vector<uint32_t> perm(count);
    for (size_t k = 0; k < count; k++) perm[k] = (uint32_t)k;
    uint64_t st = encEscSeed * 0x9E3779B97F4A7C15ULL ^ ((uint64_t)encRounds << 8) ^ phase;
    auto next = [&st]() {
      uint64_t z = (st += 0x9E3779B97F4A7C15ULL);
      z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
      z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
      return z ^ (z >> 31);
    };
    for (size_t k = count; k > 1; k--) std::swap(perm[k - 1], perm[(size_t)(next() % k)]);
    const uint64_t t0 = encEscTicks;
    uint64_t s = 0;
    for (size_t k = 0; k < count; k++) {
      if (k > 0 && k % 256 == 0) {
        const double w = (double)(encEscTicks - t0), y = (double)encEscYield, sd = (double)s;
        if (w >= y && (sd + 2.0 + 1.645 * std::sqrt(sd + 1.0)) * y < w) {
          encEscStopped += count - k;
          encEscStops++;
          return;
        }
        if ((sd - 1.645 * std::sqrt(sd)) * y > w) {  // the switch: the rest in the list's order
          encEscSwitches++;
          std::sort(perm.begin() + (std::ptrdiff_t)k, perm.end());
          for (; k < count; k++) test((size_t)perm[k]);
          return;
        }
      }
      if (test((size_t)perm[k])) s++;
    }
  };
  // C51 (24 Nov; the user: "Yes, implement both"): the escapes refuted in a round are kept for the later rounds.
  // Each round builds its constraints again and tests their escapes again, while the net counts the ticks of all
  // rounds: when it ran out before the last round, that round made no test and the escapes left out in the earlier
  // rounds came back into the constraints (C51's long test of the yield version: 14 of the 107 instances where the
  // net decided show no result; on 11 the tests had found escapes before). A refuted escape stays refuted: the later
  // rounds only set more literals at level 0, so the same assignments still give the conflict, and the escape's
  // clause, while not satisfied, is the same clause without the literals set false. A record keeps the clause as its
  // round saw it (sorted and without duplicates, as reduced() writes it) with the preferred literal. At the start of
  // pass 2 the records drop the literals set false since; a record goes when its clause is satisfied or its variable
  // is set; an escape equal to a record is left out without a test (esc_carried), and a record left with two
  // literals, (-pref v r), gives the unit r as a refuted two-literal escape does.
  struct CarryRec {
    uint64_t h;    // carryHash of the clause and pref
    uint64_t off;  // the clause in carryLits
    uint32_t len;
    Lit pref;
  };
  std::vector<Lit> carryLits;
  std::vector<CarryRec> carry;
  size_t carrySorted = 0;  // carry[0, carrySorted) is sorted by h for the lookups; the round's new records follow
  auto carryHash = [](const Lit* p, size_t len, Lit pref) {
    uint64_t h = 0xCBF29CE484222325ULL ^ (uint64_t)toInt(pref);
    for (size_t j = 0; j < len; j++) h = (h ^ (uint64_t)toInt(p[j])) * 0x100000001B3ULL;
    return h;
  };
  auto carried = [&](const std::vector<Lit>& h, Lit pref) {
    if (carrySorted == 0) return false;
    const uint64_t key = carryHash(h.data(), h.size(), pref);
    auto end = carry.begin() + (std::ptrdiff_t)carrySorted;
    auto it = std::lower_bound(carry.begin(), end, key, [](const CarryRec& r, uint64_t k) { return r.h < k; });
    for (; it != end && it->h == key; ++it)
      if (it->pref == pref && it->len == h.size() &&
          std::equal(h.begin(), h.end(), carryLits.begin() + (std::ptrdiff_t)it->off))
        return true;
    return false;
  };
  char line[192];
  std::vector<Lit> fix;  // the units of this round
  size_t prevOrigHardSz = 0, prevOrigSoftSz = 0;
  for (;;) {
    encRounds++;
    if (encRounds == 1) {
      H.clear();
      S.clear();
      Sw.clear();
      H.reserve((size_t)clauses.size());
      for (int i = 0; i < clauses.size(); i++) {
        Clause& c = ca[clauses[i]];
        if (c.mark() == 0 && reduced(c)) H.push_back(tmp);
      }
      S.reserve((size_t)softClauses.size());
      Sw.reserve((size_t)softClauses.size());
      for (int i = 0; i < softClauses.size(); i++)
        if (weightsBckp[i] > 0 && reduced(ca[softClauses[i]])) {
          S.push_back(tmp);
          Sw.push_back(weightsBckp[i]);
        }
    } else {
      H.resize(prevOrigHardSz);
      S.resize(prevOrigSoftSz);
      Sw.resize(prevOrigSoftSz);
      filterHardInPlace(H);
      filterSoftInPlace(S, Sw);
    }
    const size_t origHardSz = H.size();
    const size_t origSoftSz = S.size();
    prevOrigHardSz = origHardSz;
    prevOrigSoftSz = origSoftSz;
    hocc.build(2 * (size_t)n, H);
    socc.build(2 * (size_t)n, S);
    w1.assign(2 * (size_t)n, 0);
    w2.assign(2 * (size_t)n, 0);
    for (size_t i = 0; i < origSoftSz; i++) {
      const std::vector<Lit>& s = S[i];
      if (s.size() == 1) w1[toInt(s[0])] += Sw[i];
      // C43 (21 Nov): every soft clause of two or more literals counts in w2, as in MaxACDC; the binary ones
      // only with -acdc-orient-short, the rule until then
      if (s.size() == 2 || (s.size() > 2 && !encOrientShort))
        for (Lit l : s) w2[toInt(l)] += Sw[i];
    }
    encLiftTseit = encLift1H = encLiftKH = 0;
    encSwapCons = 0;
    std::vector<uint8_t> isLifted, hLifted;
    std::vector<std::vector<int>> liftSocc;
    if (encLazy && encLazyLift) {
      // Corollary 3: partition V = X u A_fn u A_rel (ordered X > A_fn > A_rel).
      // A_fn: objective-only 2-way OR/AND Tseitin gates; A_rel: independent Pure1H / binary PureKH
      // relaxation variables. Lift their soft weights onto X and drop their defining/relaxing hard
      // clauses from X's escapes, while keeping standard single-flip constraints on A.
      constexpr size_t kMaxLiftClause = 64;
      constexpr size_t kMaxLiftConj = 32;
      isLifted.assign(n, 0);
      hLifted.assign(H.size(), 0);
      std::vector<uint8_t> usedAsInput(n, 0), hasNonUnitSoft(n, 0);
      for (size_t i = 0; i < origSoftSz; i++)
        if (S[i].size() >= 2)
          for (Lit l : S[i]) hasNonUnitSoft[var(l)] = 1;
      std::vector<uint32_t> litStamp(2 * (size_t)n, 0);
      std::vector<uint32_t> varStamp(n, 0);
      uint32_t st = 0, vst = 0;
      struct LiftSoft {
        W w;
        bool isConj;
        std::vector<Lit> lits;
      };
      std::vector<LiftSoft> lifts;

      // Pass A: objective-only 2-way Tseitin gates g <-> (l_1 v ... v l_k).
      for (Var v = 0; v < n; v++) {
        if (value(v) != l_Undef || encGone(v) || hasNonUnitSoft[v] || isLifted[v] || usedAsInput[v])
          continue;
        const Lit xv = mkLit(v);
        if (w1[toInt(xv)] == w1[toInt(~xv)]) continue;
        for (int pol = 0; pol < 2; pol++) {
          const Lit g = pol == 0 ? xv : ~xv;
          const size_t gi = (size_t)toInt(g), ngi = (size_t)toInt(~g);
          const uint64_t fBeg = hocc.head[ngi], fEnd = hocc.head[ngi + 1];
          if (fEnd - fBeg != 1) continue;
          const int fwdHi = hocc.data[(size_t)fBeg];
          if (hLifted[fwdHi]) continue;
          const auto& fwd = H[fwdHi];
          if (fwd.size() < 3 || fwd.size() > kMaxLiftClause + 1) continue;
          const size_t k = fwd.size() - 1;
          const uint64_t bBeg = hocc.head[gi], bEnd = hocc.head[gi + 1];
          if (bEnd - bBeg != k) continue;
          st++;
          bool okGate = true;
          for (Lit q : fwd) {
            if (q == ~g) continue;
            const Var qv = var(q);
            if (qv >= n || value(qv) != l_Undef || encGone(qv) || isLifted[qv]) {
              okGate = false;
              break;
            }
            litStamp[toInt(~q)] = st;
          }
          if (!okGate) continue;
          size_t matched = 0;
          for (uint64_t bi = bBeg; bi < bEnd; bi++) {
            const int bhi = hocc.data[(size_t)bi];
            if (hLifted[bhi] || H[bhi].size() != 2) {
              okGate = false;
              break;
            }
            const Lit partner = H[bhi][0] == g ? H[bhi][1] : H[bhi][0];
            if (litStamp[toInt(partner)] != st) {
              okGate = false;
              break;
            }
            litStamp[toInt(partner)] = 0;  // consume once to enforce exact bijection
            matched++;
          }
          if (!okGate || matched != k) continue;
          isLifted[v] = 1;
          hLifted[fwdHi] = 1;
          for (uint64_t bi = bBeg; bi < bEnd; bi++) hLifted[hocc.data[(size_t)bi]] = 1;
          std::vector<Lit> others;
          others.reserve(k);
          for (Lit q : fwd) {
            if (q == ~g) continue;
            usedAsInput[var(q)] = 1;
            others.push_back(q);
          }
          const W net = w1[gi] - w1[ngi];
          if (net > 0) {
            lifts.push_back(LiftSoft{net, false, std::move(others)});
          } else {
            for (Lit& q : others) q = ~q;
            lifts.push_back(LiftSoft{-net, true, std::move(others)});
          }
          encLiftTseit++;
          break;
        }
      }

      // Pass B: strict independent pure relaxation variables (Pure1H and binary PureKH).
      struct RelCand {
        Var v;
        Lit pen;
        W w;
        bool isKH;
        std::vector<Lit> lits;
      };
      std::vector<RelCand> cands;
      std::vector<uint8_t> candMask(n, 0);
      for (Var v = 0; v < n; v++) {
        if (value(v) != l_Undef || encGone(v) || hasNonUnitSoft[v] || isLifted[v] || usedAsInput[v])
          continue;
        const Lit xv = mkLit(v);
        const W wp = w1[toInt(xv)], wn = w1[toInt(~xv)];
        if ((wp > 0) == (wn > 0)) continue;  // need strictly one unit-soft polarity
        const Lit rew = wp > 0 ? xv : ~xv;
        const Lit pen = ~rew;
        const W wa = wp > 0 ? wp : wn;
        if (!hocc.empty((size_t)toInt(rew))) continue;
        const uint64_t pBeg = hocc.head[(size_t)toInt(pen)], pEnd = hocc.head[(size_t)toInt(pen) + 1];
        if (pBeg == pEnd) continue;
        bool anyUsedH = false;
        for (uint64_t pi = pBeg; pi < pEnd; pi++)
          if (hLifted[hocc.data[(size_t)pi]]) {
            anyUsedH = true;
            break;
          }
        if (anyUsedH) continue;
        if (pEnd - pBeg == 1) {
          const auto& cl = H[hocc.data[(size_t)pBeg]];
          if (cl.size() < 2 || cl.size() > kMaxLiftClause + 1) continue;
          std::vector<Lit> lits;
          lits.reserve(cl.size() - 1);
          bool okRel = true;
          for (Lit q : cl) {
            if (q == pen) continue;
            const Var qv = var(q);
            if (qv >= n || value(qv) != l_Undef || encGone(qv) || isLifted[qv]) {
              okRel = false;
              break;
            }
            lits.push_back(q);
          }
          if (!okRel || lits.empty()) continue;
          candMask[v] = 1;
          cands.push_back(RelCand{v, pen, wa, false, std::move(lits)});
        } else if (pEnd - pBeg <= kMaxLiftConj) {
          std::vector<Lit> lits;
          lits.reserve((size_t)(pEnd - pBeg));
          st++;
          vst++;
          bool okRel = true;
          for (uint64_t pi = pBeg; pi < pEnd; pi++) {
            const int hi = hocc.data[(size_t)pi];
            if (H[hi].size() != 2) {
              okRel = false;
              break;
            }
            const Lit u = H[hi][0] == pen ? H[hi][1] : H[hi][0];
            const Var uv = var(u);
            if (uv >= n || value(uv) != l_Undef || encGone(uv) || isLifted[uv]) {
              okRel = false;
              break;
            }
            if (litStamp[toInt(u)] == st) continue;  // duplicate binary clause
            if (varStamp[uv] == vst) {
              okRel = false;  // complementary literals u and ~u => psi_a == 0
              break;
            }
            litStamp[toInt(u)] = st;
            varStamp[uv] = vst;
            lits.push_back(u);
          }
          if (!okRel || lits.empty()) continue;
          candMask[v] = 1;
          cands.push_back(RelCand{v, pen, wa, lits.size() >= 2, std::move(lits)});
        }
      }
      for (auto& cand : cands) {
        bool indep = true;
        for (Lit q : cand.lits)
          if (candMask[var(q)]) {
            indep = false;
            break;
          }
        if (!indep) continue;
        isLifted[cand.v] = 2;  // tier 2 = A_rel (tier 0 = X, tier 1 = A_fn)
        const size_t pli = (size_t)toInt(cand.pen);
        for (uint64_t pi = hocc.head[pli], pe = hocc.head[pli + 1]; pi < pe; pi++)
          hLifted[hocc.data[(size_t)pi]] = 1;
        for (Lit q : cand.lits) usedAsInput[var(q)] = 1;
        lifts.push_back(LiftSoft{cand.w, cand.isKH, std::move(cand.lits)});
        (cand.isKH ? encLiftKH : encLift1H)++;
      }

      // Pass C: install lifted virtual soft clauses onto X (without touching A).
      if (!lifts.empty()) liftSocc.assign(2 * (size_t)n, {});
      for (auto& lf : lifts) {
        if (!lf.isConj) {
          const size_t sz = lf.lits.size();
          const int si = (int)S.size();
          S.push_back(std::move(lf.lits));
          Sw.push_back(lf.w);
          if (sz == 1) {
            const int li = toInt(S[si][0]);
            liftSocc[li].push_back(si);
            w1[li] += lf.w;
          } else {
            const bool countW2 = (sz == 2 || !encOrientShort);
            for (Lit q : S[si]) {
              const int li = toInt(q);
              liftSocc[li].push_back(si);
              if (countW2) w2[li] += lf.w;
            }
          }
        } else {
          // Conjunctive soft (w, u_1 ^ ... ^ u_k): for owner u_r, equivalent delta to
          // virtual clause (u_r v ~u_1 v ... v ~u_k), indexed strictly under liftSocc[u_r].
          const size_t k = lf.lits.size();
          const bool countW2 = (k == 2 || !encOrientShort);
          for (size_t r = 0; r < k; r++) {
            std::vector<Lit> cl;
            cl.reserve(k);
            for (size_t j = 0; j < k; j++) cl.push_back(j == r ? lf.lits[j] : ~lf.lits[j]);
            std::sort(cl.begin(), cl.end());
            const int si = (int)S.size();
            S.push_back(std::move(cl));
            Sw.push_back(lf.w);
            const int li = toInt(lf.lits[r]);
            liftSocc[li].push_back(si);
            if (countW2) w2[li] += lf.w;
          }
        }
      }
    }
    lap(0);
    cs.clear();
    ns.clear();
    dumpLines.clear();
    encSkipFixed = encSkipGone = encVoidCount = encVoidAlo = encNsVoid = 0;
    uint64_t deadRound = 0;
    fix.clear();  // the units of this round
    // C51 (24 Nov; the user: "You choose the seed and run the simpler version"): the round in three passes. Pass 1
    // builds the constraints in the order of the variables, as before. Pass 2 makes the escape tests in two phases,
    // the two-literal escapes and then the longer ones that the gate rule still needs, each in a random order and
    // stopped when its yield is predicted too low (escPhase). Pass 3 finishes the constraints in their order, so
    // the units, the dump and the lists come in the order of the variables. Within a round no test changes the
    // formula (the units are set after it), so the order decides which tests are made, never what they answer:
    // where no phase stops, the encoding is the one written before.
    std::vector<EncItem> items;
    std::vector<Lit> prefLit;
    std::vector<uint8_t> singleFlipPref;
    if (encLazy && encLazySwap) {
      prefLit.assign(n, lit_Undef);
      singleFlipPref.assign(2 * (size_t)n, 0);
    }
    for (Var v = 0; v < n; v++) {
      if (value(v) != l_Undef) {
        encSkipFixed++;
        continue;
      }
      if (encGone(v)) {
        encSkipGone++;
        if (encDump) {
          snprintf(line, sizeof line, "c acdc-enc var %d gone\n", v + 1);
          items.emplace_back();
          items.back().text = line;
        }
        continue;
      }
      const Lit x = mkLit(v);
      // the orientation: the soft units counted twice and the soft clauses of two or more literals (C43; the
      // binary ones only with -acdc-orient-short), by weight (128-bit, since twice a weight sum may pass 64
      // bits). The bound of l is W(-l) - W1(l) - 1, so l = x has the smaller (or equal) bound exactly when g >= 0.
      const __int128 g = (__int128)w2[toInt(x)] - w2[toInt(~x)] + 2 * ((__int128)w1[toInt(x)] - w1[toInt(~x)]);
      // When g == 0 in lazy mode (including all zero-soft variables), pick the polarity with fewer
      // hard escapes so negative pure literals become root units and escape lists stay minimal.
      const bool dropLiftedH = !isLifted.empty() && !isLifted[v];
      auto escDeg = [&](Lit l) -> size_t {
        const size_t li = (size_t)toInt(l);
        if (!dropLiftedH) return hocc.size(li);
        size_t cnt = 0;
        for (uint64_t q = hocc.head[li], qe = hocc.head[li + 1]; q < qe; q++)
          if (!hLifted[hocc.data[(size_t)q]]) cnt++;
        return cnt;
      };
      const Lit pl =
          (g > 0 || (g == 0 && (!encLazy || escDeg(~x) <= escDeg(x)))) ? x : ~x;
      if (!prefLit.empty()) prefLit[v] = pl;
      // C33: pass 0 builds Lemma 2.4''s constraint of l_v (strict: the bound W(-l) - W1(l) - 1); with
      // -acdc-nonstrict, pass 1 builds the non-strict constraint of -l_v with the bound one higher.
      for (int pass = 0; pass < (encNs ? 2 : 1); pass++) {
        const bool nonstrict = pass == 1;
        const char* tag = nonstrict ? "ns" : "var";
        EncC c;
        c.pref = nonstrict ? ~pl : pl;
        c.ns = nonstrict;
        W w1pos = 0, wneg = 0;
        std::map<int, W> w;  // literal index -> weight of the one-literal term
        auto addPosSoft = [&](int i) {
          const std::vector<Lit>& s = S[i];
          if (s.size() == 1)
            w1pos += Sw[i];
          else if (s.size() == 2)
            w[toInt(~(s[0] == c.pref ? s[1] : s[0]))] += Sw[i];  // [D = 0] for D = (u) is the literal -u
          else
            c.conj.push_back(std::make_pair(Sw[i], i));  // C46: D = S[i] without pref
        };
        auto addNegSoft = [&](int i) {
          const std::vector<Lit>& s = S[i];
          wneg += Sw[i];
          if (s.size() == 2)
            w[toInt(s[0] == ~c.pref ? s[1] : s[0])] += Sw[i];  // [E = 1] for E = (e) is the literal e
          else if (s.size() > 2)
            c.disj.push_back(std::make_pair(Sw[i], i));  // C46: E = S[i] without -pref
        };
        const size_t pi = (size_t)toInt(c.pref), npi = (size_t)toInt(~c.pref);
        for (uint64_t q = socc.head[pi], qe = socc.head[pi + 1]; q < qe; q++)
          addPosSoft(socc.data[(size_t)q]);
        if (!liftSocc.empty())
          for (int i : liftSocc[pi]) addPosSoft(i);
        for (uint64_t q = socc.head[npi], qe = socc.head[npi + 1]; q < qe; q++)
          addNegSoft(socc.data[(size_t)q]);
        if (!liftSocc.empty())
          for (int i : liftSocc[npi]) addNegSoft(i);
        W bound = wneg - w1pos - (nonstrict ? 0 : 1);  // C33: the non-strict bound is one higher
        for (auto& kv : w) {  // u and -u: one of the two always counts, so the pair lowers the bound
          if (kv.first & 1) continue;
          auto it = w.find(kv.first ^ 1);
          if (it == w.end()) continue;
          const W m = std::min(kv.second, it->second);
          kv.second -= m;
          it->second -= m;
          bound -= m;
        }
        for (auto& kv : w)
          if (kv.second > 0) c.lits.push_back(std::make_pair(toLit(kv.first), kv.second));
        c.bound = bound;
        const uint64_t eb = hocc.head[npi], ee = hocc.head[npi + 1];
        c.esc.reserve((size_t)(ee - eb));
        bool droppedLiftedH = false;
        if (dropLiftedH) {
          for (uint64_t q = eb; q < ee; q++) {
            const int hi = hocc.data[(size_t)q];
            if (!hLifted[hi])
              c.esc.push_back(hi);
            else
              droppedLiftedH = true;
          }
        } else {
          for (uint64_t q = eb; q < ee; q++) c.esc.push_back(hocc.data[(size_t)q]);
        }
        c.pureSingle = !droppedLiftedH &&
                       (liftSocc.empty() || (liftSocc[pi].empty() && liftSocc[npi].empty()));
        __int128 total = 0;
        for (auto& t : c.lits) total += t.second;
        for (auto& t : c.conj) total += t.first;
        for (auto& t : c.disj) total += t.first;
        if (bound >= 0 && total <= bound) {  // it can never cut
          (nonstrict ? encNsVoid : encVoidCount)++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc %s %d void_count\n", tag, v + 1);
            items.emplace_back();
            items.back().text = line;
          }
          continue;
        }
        items.emplace_back();  // finished in pass 3, after the tests
        items.back().isCons = true;
        items.back().v = v;
        items.back().nonstrict = nonstrict;
        items.back().c = std::move(c);
      }
    }
    lap(1);
    std::vector<char> binRes;
    // Dead-escape UP probing is kept off in lazy mode: keeping a dead escape costs 0 aux vars / 0 clauses
    // in lazy evaluation, whereas probing costs preprocessing time and reorders watch lists.
    if (!encLazy) {
      // C51 (24 Nov): the records of the earlier rounds under this round's level-0 assignment (above, carried)
      if (!carry.empty()) {
        std::vector<Lit> lits2;
        std::vector<CarryRec> carry2;
        lits2.reserve(carryLits.size());
        carry2.reserve(carry.size());
        for (const CarryRec& r : carry) {
          if (value(r.pref) != l_Undef) continue;  // its variable is set: no constraint
          const uint64_t off = lits2.size();
          bool sat = false;
          for (uint32_t j = 0; j < r.len && !sat; j++) {
            const Lit l = carryLits[r.off + j];
            if (value(l) == l_True)
              sat = true;
            else if (value(l) == l_Undef)
              lits2.push_back(l);
          }
          const uint32_t len = (uint32_t)(lits2.size() - off);
          if (sat || len < 2) {  // satisfied (fewer than two literals cannot occur after the level-0 propagation)
            lits2.resize(off);
            continue;
          }
          carry2.push_back(CarryRec{carryHash(lits2.data() + off, len, r.pref), off, len, r.pref});
        }
        std::sort(carry2.begin(), carry2.end(), [](const CarryRec& a, const CarryRec& b) { return a.h < b.h; });
        carryLits.swap(lits2);
        carry.swap(carry2);
      }
      carrySorted = carry.size();
      // pass 2, phase 1: the two-literal escapes, one test per literal r (does -r fail? the same answer for every
      // escape (-pref v r))
      binRes.assign(2 * (size_t)n, 0);  // per literal r: 1 asked, 2 refuted
      std::vector<Lit> binAsk;
      if (carrySorted > 0)  // C51 (24 Nov): r follows from a record left with two literals (above, carried)
        for (auto& it : items)
          if (it.isCons)
            for (int i : it.c.esc)
              if (H[i].size() == 2) {
                const Lit r = H[i][0] == ~it.c.pref ? H[i][1] : H[i][0];
                if (binRes[toInt(r)] != 2 && carried(H[i], it.c.pref)) {
                  binRes[toInt(r)] = 2;
                  encEscCarried++;
                }
              }
      for (auto& it : items)
        if (it.isCons)
          for (int i : it.c.esc)
            if (H[i].size() == 2) {
              const Lit r = H[i][0] == ~it.c.pref ? H[i][1] : H[i][0];
              if (!binRes[toInt(r)]) {
                binRes[toInt(r)] = 1;
                binAsk.push_back(r);
              }
            }
      escPhase(binAsk.size(), 1, [&](size_t k) {
        const std::vector<Lit> h(1, binAsk[k]);
        if (!refuted(h, lit_Undef)) return false;  // refuted counts the tests it makes
        binRes[toInt(binAsk[k])] = 2;
        return true;
      });
      // phase 2: the longer escapes that the gate rule still needs (C51, 23 Nov: when the delay without the escapes
      // plus the two-literal escapes left already passes the gate's bound, encSelect drops the constraint whatever
      // the longer ones give, so they stay untested: esc_gated)
      std::vector<std::pair<uint32_t, uint32_t>> longAsk;  // (item, escape)
      for (size_t t = 0; t < items.size(); t++) {
        EncItem& it = items[t];
        if (!it.isCons) continue;
        int64_t binLeft = 0;
        bool anyLong = false;
        for (int i : it.c.esc) {
          if (H[i].size() != 2) {
            anyLong = true;
            continue;
          }
          if (binRes[toInt(H[i][0] == ~it.c.pref ? H[i][1] : H[i][0])] != 2) binLeft++;
        }
        if (!anyLong) continue;
        const bool longNeeded = !(encMaxDelay >= 0 && encDelayBase(it.c) + binLeft > (int64_t)encMaxDelay);
        it.res.assign(it.c.esc.size(), 0);
        for (size_t q = 0; q < it.c.esc.size(); q++)
          if (H[it.c.esc[q]].size() != 2) {
            if (!longNeeded) {
              encEscGated++;
            } else if (carried(H[it.c.esc[q]], it.c.pref)) {  // C51 (24 Nov): refuted in an earlier round
              it.res[q] = 1;
              encEscCarried++;
            } else {
              longAsk.push_back(std::make_pair((uint32_t)t, (uint32_t)q));
            }
          }
      }
      escPhase(longAsk.size(), 2, [&](size_t k) {
        EncItem& it = items[longAsk[k].first];
        const uint32_t q = longAsk[k].second;
        const std::vector<Lit>& h = H[it.c.esc[q]];
        if (!refuted(h, ~it.c.pref)) return false;
        it.res[q] = 1;
        carry.push_back(CarryRec{0, carryLits.size(), (uint32_t)h.size(), it.c.pref});  // C51: for the later rounds
        carryLits.insert(carryLits.end(), h.begin(), h.end());
        return true;
      });
    }
    lap(2);
    std::vector<uint32_t> binMark(2 * (size_t)n, 0);
    uint32_t binStamp = 0;
    // pass 3: the constraints finished in the order of the variables
    for (auto& it : items) {
      if (!it.isCons) {
        dumpLines += it.text;
        continue;
      }
      EncC& c = it.c;
      const Var v = it.v;
      const bool nonstrict = it.nonstrict;
      const char* tag = nonstrict ? "ns" : "var";
      const W bound = c.bound;
      if (!encLazy && !c.esc.empty()) {  // C18, step 7c: the escapes that unit propagation refutes are left out
        std::vector<char> gone(c.esc.size(), 0);
        for (size_t q = 0; q < c.esc.size(); q++) {  // the two-literal escapes
          const int i = c.esc[q];
          if (H[i].size() != 2) continue;
          const Lit r = H[i][0] == ~c.pref ? H[i][1] : H[i][0];
          if (binRes[toInt(r)] != 2) continue;
          gone[q] = 1;  // (-pref v r): r follows from the hard clauses
          fix.push_back(r);
          encEscUnits++;
        }
        for (size_t q = 0; q < c.esc.size(); q++) {  // the longer ones
          if (it.res.empty() || !it.res[q]) continue;
          const int i = c.esc[q];
          gone[q] = 1;
          deadRound++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc %s %d", nonstrict ? "nsdead" : "dead", v + 1);
            dumpLines += line;
            for (Lit l : H[i]) {
              snprintf(line, sizeof line, " %d", dimacs(l));
              dumpLines += line;
            }
            dumpLines += " 0\n";
          }
        }
        size_t j = 0;
        for (size_t q = 0; q < c.esc.size(); q++)
          if (!gone[q]) c.esc[j++] = c.esc[q];
        c.esc.resize(j);
      }
      const char* kind = bound < 0 ? (c.esc.empty() ? "fixed" : "preference") : "counting";
      if (bound < 0 && c.esc.empty()) {  // l_v: the pure-literal and dominating-unit case
        fix.push_back(c.pref);
        (nonstrict ? encNsUnits : encUnits)++;
        continue;
      }
      if (!c.esc.empty()) {  // void by an at-least-one clause: the exactly-one pattern
        if (++binStamp == 0) {
          std::fill(binMark.begin(), binMark.end(), 0);
          binStamp = 1;
        }
        bool anyBin = false;
        for (int i : c.esc)
          if (H[i].size() == 2) {
            binMark[toInt(H[i][0] == ~c.pref ? H[i][1] : H[i][0])] = binStamp;
            anyBin = true;
          }
        const size_t pi = (size_t)toInt(c.pref);
        bool alo = false;
        if (anyBin)
          for (uint64_t q = hocc.head[pi], qe = hocc.head[pi + 1]; q < qe; q++) {
            const int i = hocc.data[(size_t)q];
            bool all = H[i].size() >= 2;
            for (Lit ql : H[i])
              if (ql != c.pref && binMark[toInt(~ql)] != binStamp) {
                all = false;
                break;
              }
            if (all) {
              alo = true;
              break;
            }
          }
        if (alo) {
          (nonstrict ? encNsVoid : encVoidAlo)++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc %s %d void_alo\n", tag, v + 1);
            dumpLines += line;
          }
          continue;
        }
        if (encLazy) {  // void_gate (exact dual of void_alo): escape E where (pref v ~r) in H for all r in E \ {~pref}
          if (++binStamp == 0) {
            std::fill(binMark.begin(), binMark.end(), 0);
            binStamp = 1;
          }
          bool anyBinPref = false;
          for (uint64_t q = hocc.head[pi], qe = hocc.head[pi + 1]; q < qe; q++) {
            const int i = hocc.data[(size_t)q];
            if (H[i].size() != 2) continue;
            const Lit ql = H[i][0] == c.pref ? H[i][1] : H[i][0];
            binMark[toInt(~ql)] = binStamp;
            anyBinPref = true;
          }
          if (anyBinPref) {
            bool gateVoid = false;
            for (int i : c.esc) {
              bool allForcedFalse = false;
              for (Lit r : H[i]) {
                if (r == ~c.pref) continue;
                if (binMark[toInt(r)] != binStamp) {
                  allForcedFalse = false;
                  break;
                }
                allForcedFalse = true;
              }
              if (allForcedFalse) {
                gateVoid = true;
                break;
              }
            }
            if (gateVoid) {
              (nonstrict ? encNsVoid : encVoidAlo)++;
              continue;
            }
          }
        }
      }
      if (encDump) {
        snprintf(line, sizeof line, "c acdc-enc %s %d %s pref %d bound %" PRId64 "\n", tag, v + 1, kind,
                 dimacs(c.pref), (int64_t)bound);
        dumpLines += line;
      }
      if (!singleFlipPref.empty() && bound < 0) singleFlipPref[toInt(c.pref)] = 1;
      (nonstrict ? ns : cs).push_back(std::move(c));  // C46: moved, not copied
    }
    const bool hitRoundCap = encLazy && encRounds >= 16 && (encRounds >= 128 || cpuTime() - t0 >= 5.0);
    if (encLazy && encLazySwap && (fix.empty() || hitRoundCap)) {
      // Corollary 4: pair-swap domination on binary hard mutexes H |= (~a v ~b).
      // Run once single-flip Pass 3 reaches fixed point (or on the final capped round), using the exact
      // same global ordering (X < A_fn < A_rel) and preferred literals prefLit[v] over (H_orig, S_orig).
      constexpr size_t kMaxSwapPairs = 100000;
      constexpr uint64_t kMaxSwapWork = 4000000;
      constexpr uint64_t kMaxSwapCons = 25000;
      constexpr size_t kMaxSwapsPerSrc = 2;
      const bool swapGateOn = !(encGateHardOnly && origHardSz == 0);
      const int64_t baseCap = (swapGateOn && encMaxDelay >= 0) ? (int64_t)encMaxDelay : 15;
      const int64_t swapDelayCap = std::min<int64_t>(baseCap, 8);
      auto ordRank = [&](Var v) -> int64_t {
        const int64_t tier = isLifted.empty() ? 0 : (int64_t)isLifted[v];
        return tier * (int64_t)n + (int64_t)v;
      };
      std::vector<std::pair<int, int>> pairs;
      for (size_t hi = 0; hi < origHardSz; hi++) {
        if (H[hi].size() != 2) continue;
        Lit a = ~H[hi][0], b = ~H[hi][1];
        const Var va = var(a), vb = var(b);
        if (va == vb || value(va) != l_Undef || value(vb) != l_Undef || encGone(va) || encGone(vb))
          continue;
        if (ordRank(va) > ordRank(vb)) std::swap(a, b);
        pairs.emplace_back(toInt(a), toInt(b));
      }
      if (!pairs.empty()) {
        std::vector<uint8_t> swapFixed(2 * (size_t)n, 0);
        for (Lit u : fix) swapFixed[toInt(u)] = 1;
        std::vector<uint8_t> hasOrigSoft(2 * (size_t)n, 0);
        for (size_t si = 0; si < origSoftSz; si++)
          for (Lit q : S[si]) hasOrigSoft[toInt(q)] = 1;
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        auto pairDeg = [&](const std::pair<int, int>& p) -> size_t {
          return hocc.size((size_t)p.first) + hocc.size((size_t)(p.first ^ 1)) +
                 hocc.size((size_t)p.second) + hocc.size((size_t)(p.second ^ 1));
        };
        std::sort(pairs.begin(), pairs.end(), [&](const std::pair<int, int>& x, const std::pair<int, int>& y) {
          const size_t dx = pairDeg(x), dy = pairDeg(y);
          return dx != dy ? dx < dy : x < y;
        });
        if (pairs.size() > kMaxSwapPairs) pairs.resize(kMaxSwapPairs);

        struct SwapCand {
          int64_t delay;
          W bound;
          bool nonstrict;
          Lit src, dst;
          std::vector<std::pair<Lit, W>> lits;
          std::vector<std::pair<int, bool>> extList;
          std::vector<std::pair<int, bool>> swapConj, swapDisj;
        };
        auto candBetter = [](const SwapCand& x, const SwapCand& y) -> bool {
          if (x.delay != y.delay) return x.delay < y.delay;
          const int xc = x.bound >= 0 ? 1 : 0, yc = y.bound >= 0 ? 1 : 0;
          if (xc != yc) return xc < yc;
          if (x.bound != y.bound) return x.bound < y.bound;
          return toInt(x.dst) < toInt(y.dst);
        };
        std::vector<std::vector<SwapCand>> perSrc(2 * (size_t)n);
        std::vector<int> touchedSrc;

        std::vector<uint32_t> hTaut(origHardSz, 0), hSeen(origHardSz, 0);
        std::vector<uint32_t> sSeen(origSoftSz, 0);
        std::vector<uint32_t> forcedSt(2 * (size_t)n, 0), binEscSt(2 * (size_t)n, 0);
        uint32_t hTautId = 0, hSeenId = 0, sSeenId = 0, forcedId = 0, binEscId = 0;
        std::vector<std::pair<int, bool>> extList;
        std::vector<std::pair<int, bool>> swapConj, swapDisj;
        std::vector<Lit> restBuf;
        uint64_t swapWork = 0;

        for (const auto& pr : pairs) {
          if (swapWork >= kMaxSwapWork) break;
          const Lit a = toLit(pr.first), b = toLit(pr.second);
          const Lit pa = prefLit[var(a)];
          if (pa == lit_Undef) continue;
          // Two directions: (src=b -> dst=a, strict iff pa==a) and (src=a -> dst=b, strict iff pa==~a).
          for (int dir = 0; dir < 2; dir++) {
            const Lit src = (dir == 0) ? b : a;
            const Lit dst = (dir == 0) ? a : b;
            const bool nonstrict = (dir == 0) ? (pa != a) : (pa != ~a);
            if (nonstrict && !encNs) continue;
            const int siSrc = toInt(src), siNotSrc = toInt(~src);
            const int siDst = toInt(dst), siNotDst = toInt(~dst);
            if (swapFixed[siNotSrc]) continue;
            const uint64_t hDstB = hocc.head[(size_t)siDst], hDstE = hocc.head[(size_t)siDst + 1];
            const uint64_t hSrcB = hocc.head[(size_t)siSrc], hSrcE = hocc.head[(size_t)siSrc + 1];
            if (!hasOrigSoft[siDst] && (hDstB == hDstE || hSrcB == hSrcE)) continue;

            // Mark clauses containing dst or ~src (tautologies in F_ij); also check shared hard clause (src & dst).
            hTautId++;
            swapWork += (uint64_t)(hDstE - hDstB) + (uint64_t)(hSrcE - hSrcB);
            for (uint64_t q = hDstB; q < hDstE; q++) hTaut[hocc.data[(size_t)q]] = hTautId;
            bool sharedHard = false;
            for (uint64_t q = hSrcB; q < hSrcE; q++) {
              if (hTaut[hocc.data[(size_t)q]] == hTautId) {
                sharedHard = true;
                break;
              }
            }
            if (!hasOrigSoft[siDst] && !sharedHard) continue;  // strictly subsumed by single-flip on src
            forcedId++;
            const uint64_t hNotSrcB = hocc.head[(size_t)siNotSrc], hNotSrcE = hocc.head[(size_t)siNotSrc + 1];
            swapWork += (uint64_t)(hNotSrcE - hNotSrcB);
            for (uint64_t q = hNotSrcB; q < hNotSrcE; q++) {
              const int hi = hocc.data[(size_t)q];
              hTaut[hi] = hTautId;
              if (H[hi].size() == 2) {
                const Lit r = H[hi][0] == ~src ? H[hi][1] : H[hi][0];
                forcedSt[toInt(r)] = forcedId;
              }
            }

            // Collect external hard escapes in (hocc[src] u hocc[~dst]) \ (hocc[dst] u hocc[~src]).
            extList.clear();
            hSeenId++;
            bool impossible = false;
            bool tooManyEsc = false;
            bool droppedAnyForced = false;
            auto scanEscRange = [&](uint64_t beg, uint64_t end, bool fromNotDst) {
              swapWork += (uint64_t)(end - beg);
              for (uint64_t qi = beg; qi < end; qi++) {
                const int hi = hocc.data[(size_t)qi];
                if (hTaut[hi] == hTautId || hSeen[hi] == hSeenId) continue;
                hSeen[hi] = hSeenId;
                const auto& cl = H[hi];
                bool blockedBySrc = false;
                bool allForcedFalse = true;
                bool hasNotDstLit = fromNotDst;
                for (Lit q : cl) {
                  if (q == src) continue;
                  if (q == ~dst) {
                    hasNotDstLit = true;
                    continue;
                  }
                  if (forcedSt[toInt(q)] == forcedId) {
                    blockedBySrc = true;
                    break;
                  }
                  if (forcedSt[toInt(~q)] != forcedId) allForcedFalse = false;
                }
                if (blockedBySrc) {
                  droppedAnyForced = true;
                  continue;
                }
                if (allForcedFalse) {
                  impossible = true;
                  return;
                }
                if ((int64_t)extList.size() >= swapDelayCap) {
                  tooManyEsc = true;
                  return;
                }
                extList.emplace_back(hi, !hasNotDstLit);
              }
            };
            scanEscRange(hSrcB, hSrcE, false);
            if (!impossible && !tooManyEsc)
              scanEscRange(hocc.head[(size_t)siNotDst], hocc.head[(size_t)siNotDst + 1], true);
            if (impossible || tooManyEsc) continue;

            // If this cannot be a root unit and src already has kMaxSwapsPerSrc tighter swaps, skip early.
            auto& bucket = perSrc[siSrc];
            if (!extList.empty() && bucket.size() >= kMaxSwapsPerSrc &&
                (int64_t)extList.size() > bucket.back().delay) {
              continue;
            }

            // Build soft delta in F_ij over original S[0..origSoftSz-1].
            W w1pos = 0, wneg = 0;
            std::map<int, W> wmap;
            swapConj.clear();
            swapDisj.clear();
            sSeenId++;
            auto scanSoftRange = [&](int litIdx) {
              const uint64_t beg = socc.head[(size_t)litIdx], end = socc.head[(size_t)litIdx + 1];
              swapWork += (uint64_t)(end - beg);
              for (uint64_t qi = beg; qi < end; qi++) {
                const int si = socc.data[(size_t)qi];
                if ((size_t)si >= origSoftSz || sSeen[si] == sSeenId) continue;
                sSeen[si] = sSeenId;
                const auto& cl = S[si];
                bool hasZ = false, hasNZ = false, hasDstLit = false, hasNotDstLit = false;
                restBuf.clear();
                for (Lit q : cl) {
                  if (q == dst) {
                    hasZ = true;
                    hasDstLit = true;
                  } else if (q == ~src) {
                    hasZ = true;
                  } else if (q == src) {
                    hasNZ = true;
                  } else if (q == ~dst) {
                    hasNZ = true;
                    hasNotDstLit = true;
                  } else {
                    restBuf.push_back(q);
                  }
                }
                if (hasZ && hasNZ) continue;  // tautology in F_ij
                const W sw = Sw[si];
                if (hasZ) {
                  if (restBuf.empty())
                    w1pos += sw;
                  else if (restBuf.size() == 1)
                    wmap[toInt(~restBuf[0])] += sw;
                  else
                    swapConj.emplace_back(si, hasDstLit);
                } else {
                  wneg += sw;
                  if (restBuf.size() == 1)
                    wmap[toInt(restBuf[0])] += sw;
                  else if (restBuf.size() >= 2)
                    swapDisj.emplace_back(si, hasNotDstLit);
                }
              }
            };
            scanSoftRange(siDst);
            scanSoftRange(siNotSrc);
            scanSoftRange(siSrc);
            scanSoftRange(siNotDst);

            W bound = wneg - w1pos - (nonstrict ? 0 : 1);
            for (auto& kv : wmap) {
              if (kv.first & 1) continue;
              auto it = wmap.find(kv.first ^ 1);
              if (it == wmap.end()) continue;
              const W m = std::min(kv.second, it->second);
              kv.second -= m;
              it->second -= m;
              bound -= m;
            }
            EncC tmpC;
            tmpC.pref = ~src;
            tmpC.ns = nonstrict;
            tmpC.bound = bound;
            __int128 total = 0;
            for (auto& kv : wmap) {
              if (kv.second > 0) {
                tmpC.lits.emplace_back(toLit(kv.first), kv.second);
                total += kv.second;
              }
            }
            for (const auto& sc : swapConj) total += Sw[sc.first];
            for (const auto& sd : swapDisj) total += Sw[sd.first];
            if (bound >= 0 && total <= bound) continue;  // void count

            // Root unit check (always uncapped, deduplicated against Pass 3 fix & earlier pairs).
            if (bound < 0 && extList.empty()) {
              swapFixed[siNotSrc] = 1;
              fix.push_back(tmpC.pref);
              encSwapUnits++;
              continue;
            }
            // Skip preference swap that is strictly weaker than src's single-flip preference constraint.
            if (bound < 0 && !sharedHard && !droppedAnyForced && singleFlipPref[siNotSrc]) continue;

            // Delay check before void_alo and buffering.
            for (const auto& sc : swapConj) tmpC.conj.emplace_back(Sw[sc.first], sc.first);
            for (const auto& sd : swapDisj) tmpC.disj.emplace_back(Sw[sd.first], sd.first);
            const int64_t base = encDelayBase(tmpC);
            if (base == INT64_MAX || base + (int64_t)extList.size() > swapDelayCap) continue;
            const int64_t delay = base + (int64_t)extList.size();

            SwapCand cand;
            cand.delay = delay;
            cand.bound = bound;
            cand.nonstrict = nonstrict;
            cand.src = src;
            cand.dst = dst;
            if (bucket.size() >= kMaxSwapsPerSrc && !candBetter(cand, bucket.back())) continue;

            // void_alo check on binary external escapes against hocc[~src].
            if (!extList.empty()) {
              binEscId++;
              bool anyBinEsc = false;
              for (const auto& ex : extList) {
                Lit onlyR = lit_Undef;
                int rcnt = 0;
                for (Lit q : H[ex.first]) {
                  if (q == src || q == ~dst) continue;
                  onlyR = q;
                  if (++rcnt > 1) break;
                }
                if (rcnt == 1) {
                  binEscSt[toInt(onlyR)] = binEscId;
                  anyBinEsc = true;
                }
              }
              if (anyBinEsc) {
                bool alo = false;
                for (uint64_t qi = hNotSrcB; qi < hNotSrcE; qi++) {
                  const int hi = hocc.data[(size_t)qi];
                  if (H[hi].size() < 2) continue;
                  bool all = true;
                  for (Lit q : H[hi])
                    if (q != ~src && binEscSt[toInt(~q)] != binEscId) {
                      all = false;
                      break;
                    }
                  if (all) {
                    alo = true;
                    break;
                  }
                }
                if (alo) continue;
              }
            }

            cand.lits = std::move(tmpC.lits);
            cand.extList = extList;
            cand.swapConj = swapConj;
            cand.swapDisj = swapDisj;
            if (bucket.empty()) touchedSrc.push_back(siSrc);
            bucket.push_back(std::move(cand));
            std::sort(bucket.begin(), bucket.end(), candBetter);
            if (bucket.size() > kMaxSwapsPerSrc) bucket.pop_back();
          }
        }

        // Only rank & materialize virtual swap clauses on the final round; if new swap root units
        // were found on a non-final round, propagate them first without building discarded clauses.
        if (fix.empty() || hitRoundCap) {
          std::vector<SwapCand*> chosen;
          for (int siSrc : touchedSrc) {
            if (swapFixed[siSrc ^ 1]) continue;
            for (auto& cand : perSrc[siSrc]) chosen.push_back(&cand);
          }
          if (chosen.size() > kMaxSwapCons) {
            std::nth_element(chosen.begin(), chosen.begin() + (std::ptrdiff_t)kMaxSwapCons, chosen.end(),
                             [&](const SwapCand* x, const SwapCand* y) {
                               if (candBetter(*x, *y)) return true;
                               if (candBetter(*y, *x)) return false;
                               return toInt(x->src) < toInt(y->src);
                             });
            chosen.resize(kMaxSwapCons);
          }

          // Materialize virtual escapes (src v R_h) into H and virtual softs (~src v D_s)/(src v E_s) into S.
          for (SwapCand* cp : chosen) {
            SwapCand& cand = *cp;
            const Lit src = cand.src, dst = cand.dst;
            EncC c;
            c.pref = ~src;
            c.ns = cand.nonstrict;
            c.bound = cand.bound;
            c.lits = std::move(cand.lits);
            c.esc.reserve(cand.extList.size());
            for (const auto& ex : cand.extList) {
              if (ex.second) {
                c.esc.push_back(ex.first);
              } else {
                std::vector<Lit> hv;
                hv.reserve(H[ex.first].size());
                hv.push_back(src);
                for (Lit q : H[ex.first])
                  if (q != src && q != ~dst) hv.push_back(q);
                std::sort(hv.begin(), hv.end());
                const int nhi = (int)H.size();
                H.push_back(std::move(hv));
                c.esc.push_back(nhi);
              }
            }
            c.conj.reserve(cand.swapConj.size());
            for (const auto& sc : cand.swapConj) {
              const int osi = sc.first;
              if (!sc.second) {
                c.conj.emplace_back(Sw[osi], osi);
                continue;
              }
              std::vector<Lit> sv;
              sv.reserve(S[osi].size());
              sv.push_back(~src);
              for (Lit q : S[osi])
                if (q != dst && q != ~src) sv.push_back(q);
              std::sort(sv.begin(), sv.end());
              const int nsi = (int)S.size();
              S.push_back(std::move(sv));
              Sw.push_back(Sw[osi]);
              c.conj.emplace_back(Sw[osi], nsi);
            }
            c.disj.reserve(cand.swapDisj.size());
            for (const auto& sd : cand.swapDisj) {
              const int osi = sd.first;
              if (!sd.second) {
                c.disj.emplace_back(Sw[osi], osi);
                continue;
              }
              std::vector<Lit> sv;
              sv.reserve(S[osi].size());
              sv.push_back(src);
              for (Lit q : S[osi])
                if (q != src && q != ~dst) sv.push_back(q);
              std::sort(sv.begin(), sv.end());
              const int nsi = (int)S.size();
              S.push_back(std::move(sv));
              Sw.push_back(Sw[osi]);
              c.disj.emplace_back(Sw[osi], nsi);
            }
            (cand.nonstrict ? ns : cs).push_back(std::move(c));
            encSwapCons++;
          }
        }
      }
    }
    lap(3);
    if (fix.empty() || hitRoundCap) {  // the last round: its constraints are written / handed to lazy
      encEscDead = deadRound;
      break;
    }
    if (!setUnits(fix)) {
      ok = false;
      encMemLine("end", cpuTime());
      encTime = cpuTime() - t0;
      return;
    }
    fix.clear();
    lap(4);
  }
  if (encDump) {  // the formula the constraints are computed from
    printf("c acdc-enc vars %d\n", n);
    printf("c acdc-enc level0");
    for (Var v = 0; v < n; v++)
      if (value(v) != l_Undef) printf(" %d", value(v) == l_True ? v + 1 : -(v + 1));
    printf(" 0\n");
    for (auto& c : H) {
      printf("c acdc-enc hard");
      for (Lit l : c) printf(" %d", dimacs(l));
      printf(" 0\n");
    }
    for (size_t i = 0; i < S.size(); i++) {  // WMaxACDC: with the weight first
      printf("c acdc-enc soft %" PRId64, (int64_t)Sw[i]);
      for (Lit l : S[i]) printf(" %d", dimacs(l));
      printf(" 0\n");
    }
    fputs(dumpLines.c_str(), stdout);
  }
  if (encMeasure == 1) {  // C47 step 2: the escape writer's table for the candidates written alone, and the
    encEscLit.clear();  // clauses without auxiliary variables already written (C51: only the clauses with escapes)
    encWritten = new EncWritten();
  }
  if (encBudget > 0 || encMaxDelay >= 0)  // the delay gate, then the budget
    encSelect(cs, H, S, encBudget, false);
  if (encNs) {  // C33: the non-strict constraints, by the same gate and order, within a budget of their own
    encNsBuilt = ns.size();
    if (encNsBudget > 0 || encMaxDelay >= 0) encSelect(ns, H, S, encNsBudget, true);
    encNsKept = ns.size();
    cs.insert(cs.end(), std::make_move_iterator(ns.begin()), std::make_move_iterator(ns.end()));  // C46: moved
    std::vector<EncC>().swap(ns);
  }
  delete encWritten;  // C47 step 2
  encWritten = nullptr;
  lap(5);
  if (encLazy) {
    // Hand selected full-precision constraints to the lazy evaluator (0 aux vars, 0 upfront clauses).
    hocc.release();
    socc.release();
    std::vector<W>().swap(w1);
    std::vector<W>().swap(w2);
    std::vector<W>().swap(Sw);
    std::vector<Lit>().swap(carryLits);
    std::vector<CarryRec>().swap(carry);
    lazyInit(cs, H, S, fix);
    std::vector<std::vector<Lit>>().swap(H);
    std::vector<std::vector<Lit>>().swap(S);
    encMemLine("end", cpuTime());
    encTime = cpuTime() - t0;
    return;
  }
  encBuffering = true;  // the clauses go to a buffer until encFlush

  // C47 step 2 (23 Nov): the escapes and the constraints, by encWriteEscapes and encWriteOne, which a
  // candidate written alone (encTrialSize) shares; with -acdc-budget-measure=1 the constraints with bound 0
  // and no escape are written in their inlined form (encWriteDirect).
  if (encMeasure == 1) {
    encDirectSeen = new EncWritten();
    encSoftHash.resize(S.size());
    for (size_t i = 0; i < S.size(); i++) encSoftHash[i] = encHashLits(S[i].data(), (uint32_t)S[i].size());
  }
  encEscLit.clear();  // C51 (24 Nov): an entry only for the clauses with escapes, freed after the constraints
  {
    std::vector<const EncC*> all;
    for (auto& c : cs) all.push_back(&c);
    encWriteEscapes(all, H);
  }
  lap(6);
  // The constraints: a guard G = (l, escapes); then the one clause G, or a counting form with G.
  for (auto& c : cs) encWriteOne(c, H, S);
  lap(7);
  std::unordered_map<int, std::vector<Lit>>().swap(encEscLit);  // C51 (24 Nov): not read again
  delete encDirectSeen;  // C47 step 2
  encDirectSeen = nullptr;
  std::vector<uint64_t>().swap(encSoftHash);

  // Step 3 (as MaxACDC, C18 step 7b): the auxiliary variables that WMaxCDCL's elimination would remove are
  // written out (encInline); the others become solver variables and the clauses go to WMaxCDCL (encFlush).
  // WMaxCDCL's ratio of clauses to variables counts, for each soft clause of k >= 2 literals, the k + 1
  // clauses and the soft literal that createHardClausesFromLits adds.
  encBuffering = false;
  {
    uint64_t softCl = 0, softVars = 0;
    for (auto& c : S)
      if (c.size() >= 2) {
        softCl += c.size() + 1;
        softVars++;
      }
    encInline((uint64_t)H.size() + softCl, (uint64_t)n + softVars);
  }
  lap(8);
  encFlush();
  lap(9);

  // The units at level 0, propagated at once: the fixed preferred literals were set by the rounds; these are
  // the unit clauses of the encodings.
  std::vector<Lit> units;
  units.swap(encPendingUnits);
  if (!setUnits(units)) ok = false;
  lap(10);
  printf("c acdc-time copies %.2f candidates %.2f tests %.2f finish %.2f units %.2f select %.2f escapes %.2f "
         "constraints %.2f inline %.2f flush %.2f rest %.2f total %.2f rounds %" PRIu64 "\n",
         tStage[0], tStage[1], tStage[2], tStage[3], tStage[4], tStage[5], tStage[6], tStage[7], tStage[8], tStage[9],
         tStage[10], tLap - t0, encRounds);
  fflush(stdout);
  encMemLine("end", cpuTime());
  encTime = cpuTime() - t0;
  if (encDump) fflush(stdout);
}

// C47 step 2 (23 Nov): encInit's escape writer, a function of its own since a candidate written alone
// (encTrialSize) shares it. The escapes from hard clauses of three or more literals: "every literal of the
// clause but -l false", one auxiliary literal per pair, or through prefix and suffix chains shared by the
// clause, whichever is smaller for that clause (MaxACDC; c18_sizes.py, chain_cost); encEscLit[i][p] receives
// the escape of hard clause i at position p. The hard clauses go in order, and each one's positions in order.
void Solver::encWriteEscapes(const std::vector<const EncC*>& cs, const std::vector<std::vector<Lit>>& H) {
  encChainExtraClauses = encChainExtraVars = 0;  // C51 (24 Nov): see the chains below
  std::vector<std::pair<int, int>> at;  // (hard clause, position)
  for (const EncC* c : cs)
    for (int i : c->esc)
      if (H[i].size() >= 3)
        at.push_back(std::make_pair(i, (int)(std::find(H[i].begin(), H[i].end(), ~c->pref) - H[i].begin())));
  std::sort(at.begin(), at.end());
  for (size_t a = 0; a < at.size();) {
    size_t z = a;
    while (z < at.size() && at[z].first == at[a].first) z++;
    const int i = at[a].first;
    const std::vector<Lit>& h = H[i];
    const int m = (int)h.size();
    std::vector<int> P;  // the positions, in order
    for (size_t q = a; q < z; q++) P.push_back(at[q].second);
    a = z;
    const int lo = P.front(), hi = P.back();
    const long pairCost = (long)P.size() * m;  // per position: 1 variable, m - 1 clauses
    const int pre = std::max(0, hi - 1), suf = std::max(0, m - 2 - lo);
    long chainCost = 3L * (pre + suf) + (long)P.size();
    for (int p : P) chainCost += (p >= 1) + (p <= m - 2);
    encEscLit[i].assign(m, lit_Undef);
    if (pairCost <= chainCost) {
      encEscPair++;
      for (int p : P) {
        Lit u = encNewAux(true, 'e');  // escape: "R all false"
        encEscAux++;
        for (int j = 0; j < m; j++)
          if (j != p) {
            vec<Lit> ps;
            ps.push(~u);
            ps.push(~h[j]);
            encAddClause(ps);
          }
        encEscLit[i][p] = u;
      }
    } else {
      encEscChain++;
      // C51 (24 Nov; the user: "Yes please", on notes/c51_encoder_memory.md): the chains as encInline's first round
      // leaves them. Until C51 every link was made (Pre[j]: some of h[0..j] true, j = 1, ..., hi - 1; Suf[j]: some of
      // h[j..m-1] true, j = m - 2, ..., lo + 1; two clauses per link) and encInline took the links in the order made:
      // a link with one negative occurrence (the next link) went, its j' + 1 positive clauses replaced by j' + 1
      // resolvents, so a stretch of L links between two escapes appended about L^2 / 2 clauses that the next step
      // killed again, all kept in the buffer until encFlush (a 217 MiB exploit-synthesis file, whose 1,025 longest hard
      // clauses have 1,000 to 1,601 literals: about 120 million such clauses, 5.5 GB and about 10 s). The first round
      // keeps a variable whose resolvents have more literals than its clauses; all are binary here, so a link stays
      // exactly when it has two negative occurrences (the next link and an escape) and three or more positive ones.
      // The walk below makes only those links and writes the clauses the first round ends with: for a link that stays,
      // its positive clauses (x, Pre[j]) and its escape clause; for one that goes, its resolvents with its escape
      // clause, (x, -u). x runs over the literals gathered since the last link that stayed (the -h of the stretch and
      // that link), in the order the first round gathers them. The kept links stay variables in the order made before,
      // the escape variables follow as before, and the links that go count as the first round counted them (esc_aux,
      // inline_chain; and, for encInline's test of the ratio of clauses to variables, encChainExtraClauses and
      // encChainExtraVars). So the clauses written in the end are the same set; only their order differs (the first
      // round appended its resolvents after the constraints' clauses).
      std::vector<int> qAt(m, -1);  // the escape at each position
      for (size_t q = 0; q < P.size(); q++) qAt[P[q]] = (int)q;
      const int nPre = std::max(0, hi - 1), nSuf = std::max(0, m - 2 - lo);
      std::vector<char> keepPre(m, 0), keepSuf(m, 0);  // the links that stay, from the counts alone
      int kept = 0;
      for (int j = 1, xs = 2; j <= hi - 1; j++) {  // xs: the positive occurrences of Pre[j]
        if ((j < hi - 1) + (qAt[j + 1] >= 0) == 2 && xs >= 3) {
          keepPre[j] = 1;
          kept++;
          xs = 2;  // Pre[j + 1]: (-h[j+1], Pre[j+1]) and (-Pre[j], Pre[j+1])
        } else
          xs++;  // Pre[j + 1]: (-h[j+1], Pre[j+1]) and the resolvents (x, Pre[j+1])
      }
      for (int j = m - 2, xs = 2; j >= lo + 1; j--) {
        if ((j > lo + 1) + (qAt[j - 1] >= 0) == 2 && xs >= 3) {
          keepSuf[j] = 1;
          kept++;
          xs = 2;
        } else
          xs++;
      }
      std::vector<Lit> Pre(m, lit_Undef), Suf(m, lit_Undef), U(P.size(), lit_Undef);
      for (int j = 1; j <= hi - 1; j++)
        if (keepPre[j]) Pre[j] = encNewAux(false, 'c');  // chain: upward
      for (int j = m - 2; j >= lo + 1; j--)
        if (keepSuf[j]) Suf[j] = encNewAux(false, 'c');  // chain: upward
      for (size_t q = 0; q < P.size(); q++) {
        U[q] = encNewAux(true, 'e');  // escape: "R all false"
        encEscLit[i][P[q]] = U[q];
      }
      encEscAux += (uint64_t)(nPre + nSuf) + P.size();
      encInlineChain += (uint64_t)(nPre + nSuf - kept);
      int64_t made = 0, before = 2 * (int64_t)(nPre + nSuf);
      for (int p : P) before += (p >= 1) + (p <= m - 2);
      auto put = [&](Lit a, Lit b, int q) {  // a clause of two literals; q: its escape, -1 for the chain's own
        vec<Lit> ps;
        ps.push(a);
        ps.push(b);
        encAddClause(ps);
        made++;
      };
      // X: the literals gathered since the last link that stayed, latest last (the first round's order is latest first)
      std::vector<Lit> X;
      if (hi - 1 >= 1) X = {~h[0], ~h[1]};
      for (int j = 1; j <= hi - 1; j++) {
        const int q = qAt[j + 1];
        if (keepPre[j]) {
          for (size_t k = X.size(); k-- > 0;) put(X[k], Pre[j], -1);
          if (q >= 0) put(~U[q], ~Pre[j], q);
          X = {~Pre[j], ~h[j + 1]};
        } else {
          if (q >= 0)
            for (size_t k = X.size(); k-- > 0;) put(X[k], ~U[q], q);
          if (j < hi - 1) X.push_back(~h[j + 1]);
        }
      }
      X.clear();
      if (m - 2 >= lo + 1) X = {~h[m - 1], ~h[m - 2]};
      for (int j = m - 2; j >= lo + 1; j--) {
        const int q = qAt[j - 1];
        if (keepSuf[j]) {
          for (size_t k = X.size(); k-- > 0;) put(X[k], Suf[j], -1);
          if (q >= 0) put(~U[q], ~Suf[j], q);
          X = {~Suf[j], ~h[j - 1]};
        } else {
          if (q >= 0)
            for (size_t k = X.size(); k-- > 0;) put(X[k], ~U[q], q);
          if (j > lo + 1) X.push_back(~h[j - 1]);
        }
      }
      if (qAt[1] >= 0) put(~U[qAt[1]], ~h[0], qAt[1]);  // Pre[0] is h[0]
      if (qAt[m - 2] >= 0) put(~U[qAt[m - 2]], ~h[m - 1], qAt[m - 2]);  // Suf[m-1] is h[m-1]
      encChainExtraClauses += before - made;
      encChainExtraVars += nPre + nSuf - kept;
    }
  }
}

// C47 step 2 (23 Nov): encInit's writer of one constraint, a function of its own since a candidate written alone
// (encTrialSize) shares it: the guard G = (l, escapes); then the one clause G, or a counting form with G.
void Solver::encWriteOne(EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S) {
  // The generalized totalizer over (literal, weight) inputs, cut at K = b + 1, upward clauses only, the root
  // reduced to its output K: the auxiliary variables are created, the clauses written, and the root's output
  // returned. encGteNode counts the same clauses and variables for encPlan; the two must stay mirror images.
  std::function<Lit(const std::vector<std::pair<Lit, W>>&, W)> gte = [&](const std::vector<std::pair<Lit, W>>& in,
                                                                         W b) -> Lit {
    const W K = b + 1;
    std::function<std::map<W, Lit>(int, int, bool)> node = [&](int lo, int hi, bool root) -> std::map<W, Lit> {
      std::map<W, Lit> out;
      if (hi - lo == 1) {
        out[std::min(in[lo].second, K)] = in[lo].first;
        return out;
      }
      int mid = (lo + hi) / 2;
      std::map<W, Lit> A = node(lo, mid, false), C = node(mid, hi, false);
      std::vector<std::pair<W, Lit>> av(1, std::make_pair((W)0, lit_Undef)), cv(av);
      for (auto& kv : A) av.push_back(kv);
      for (auto& kv : C) cv.push_back(kv);
      for (auto& a : av)
        for (auto& c : cv) {
          if (a.first == 0 && c.first == 0) continue;
          const W val = std::min(a.first + c.first, K);
          if (root && val < K) continue;
          auto it = out.find(val);
          if (it == out.end()) it = out.emplace(val, encNewAux(false, 'k')).first;
          vec<Lit> ps;
          if (a.first) ps.push(~a.second);
          if (c.first) ps.push(~c.second);
          ps.push(it->second);
          encAddClause(ps);
        }
      return out;
    };
    std::map<W, Lit> root = node(0, (int)in.size(), true);
    auto it = root.find(K);
    return it == root.end() ? lit_Undef : it->second;
  };

  const int v1 = var(c.pref) + 1;
  const char* tag = c.ns ? "ns" : "var";
  vec<Lit> G;
  G.push(c.pref);
  for (int i : c.esc) {
    const std::vector<Lit>& h = H[i];
    if (h.size() == 2)
      G.push(h[0] == ~c.pref ? ~h[1] : ~h[0]);  // R = (r) all false: -r
    else
    {
      auto e = encEscLit.find(i);  // C51: written by encWriteEscapes for every escape of three or more literals
      assert(e != encEscLit.end());
      G.push(e->second[std::find(h.begin(), h.end(), ~c.pref) - h.begin()]);
    }
  }
  if (c.bound < 0) {
    encPref++;
    if (encDump && !encInTrial) printf("c acdc-enc kept %s %d one 0 0\n", tag, v1);
    vec<Lit> ps;
    G.copyTo(ps);
    encAddClause(ps);
    return;
  }
  encCounting++;
  encPlan(c);
  if (c.cut) encCut++;
  const int L = (int)c.lits.size(), Cn = (int)c.conj.size(), nT = L + Cn + (int)c.disj.size();
  if (encDump && !encInTrial)
    printf("c acdc-enc kept %s %d %s %d %d\n", tag, v1, c.form == 0 ? "plain" : c.form == 1 ? "seq" : "gte",
           c.keep, nT);
  if (encDirectSeen != nullptr && c.esc.empty() && c.form == 0 && c.b == 0 && c.keep == nT && !c.cut) {
    encFormPlain++;  // C47 step 2: bound 0 after the gcd, all terms kept: written inlined
    encWriteDirect(c, S);
    return;
  }
  // The kept terms; those of long soft clauses get auxiliary variables, in the order of the constraint's
  // terms (conj, then disj), as in MaxACDC.
  std::vector<char> kept(nT, 0);
  for (int i = 0; i < c.keep; i++) kept[c.order[i]] = 1;
  std::vector<Lit> termLit(nT, lit_Undef);
  std::vector<W> termW(nT, 0);
  for (int i = 0; i < L; i++) {
    termLit[i] = c.lits[i].first;
    termW[i] = c.lits[i].second;
  }
  for (int i = 0; i < Cn; i++) {  // t, true once every literal of D is false
    termW[L + i] = c.conj[i].first;
    if (!kept[L + i]) continue;
    Lit t = encNewAux(false, 't');
    encTermAux++;
    vec<Lit> ps;
    ps.push(t);
    for (Lit d : S[c.conj[i].second])  // C46: D = S[i] without pref
      if (d != c.pref) ps.push(d);
    encAddClause(ps);
    termLit[L + i] = t;
  }
  for (int i = L + Cn; i < nT; i++) {  // t, true once a literal of E is true
    termW[i] = c.disj[i - L - Cn].first;
    if (!kept[i]) continue;
    Lit t = encNewAux(false, 't');
    encTermAux++;
    for (Lit e : S[c.disj[i - L - Cn].second]) {  // C46: E = S[i] without -pref
      if (e == ~c.pref) continue;
      vec<Lit> ps;
      ps.push(~e);
      ps.push(t);
      encAddClause(ps);
    }
    termLit[i] = t;
  }
  std::vector<std::pair<Lit, W>> in;  // the kept terms, heaviest first, their weights divided by the gcd
  for (int i = 0; i < c.keep; i++) in.push_back(std::make_pair(termLit[c.order[i]], termW[c.order[i]] / c.gd));
  const W b = c.b;
  const long nIn = (long)in.size();
  if (c.form == 0) {
    encFormPlain++;
    std::vector<W> wd(nIn), suffix(nIn + 1, 0);
    for (long i = 0; i < nIn; i++) wd[i] = in[i].second;
    for (long i = nIn - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + wd[i];
    std::vector<int> chosen;
    std::vector<std::vector<int>> sets;
    uint64_t count = 0;
    encCovers(wd, suffix, b, 0, 0, chosen, sets, count, c.cut ? (uint64_t)encMaxSets : PLAIN_CAP, true);
    for (auto& set : sets) {
      vec<Lit> ps;
      G.copyTo(ps);
      for (int j : set) ps.push(~in[j].first);
      encAddClause(ps);
    }
  } else if (c.form == 1) {  // Sinz's sequential counter (equal weights); its overflow clauses carry the guard
    encFormSeq++;
    const int k = (int)b;
    std::vector<std::vector<Lit>> s(nIn - 1, std::vector<Lit>(k + 1, lit_Undef));
    for (long i = 0; i + 1 < nIn; i++)
      for (int j = 1; j <= k; j++) s[i][j] = encNewAux(false, 'k');
    auto cl = [&](std::initializer_list<Lit> lits, bool guard) {
      vec<Lit> ps;
      for (Lit l : lits) ps.push(l);
      if (guard)
        for (int t = 0; t < G.size(); t++) ps.push(G[t]);
      encAddClause(ps);
    };
    std::vector<Lit> xs;
    for (auto& t : in) xs.push_back(t.first);
    cl({~xs[0], s[0][1]}, false);
    for (int j = 2; j <= k; j++) cl({~s[0][j]}, false);
    for (long i = 1; i + 1 < nIn; i++) {
      cl({~xs[i], s[i][1]}, false);
      cl({~s[i - 1][1], s[i][1]}, false);
      for (int j = 2; j <= k; j++) {
        cl({~xs[i], ~s[i - 1][j - 1], s[i][j]}, false);
        cl({~s[i - 1][j], s[i][j]}, false);
      }
      cl({~xs[i], ~s[i - 1][k]}, true);
    }
    cl({~xs[nIn - 1], ~s[nIn - 2][k]}, true);
  } else {
    encFormGte++;
    Lit o = gte(in, b);
    assert(o != lit_Undef);
    vec<Lit> ps;
    G.copyTo(ps);
    ps.push(~o);
    encAddClause(ps);
  }
}

// C47 step 2 (23 Nov; MaxACDC's encWriteDirect): with -acdc-budget-measure=1, a counting constraint that encPlan
// gives the plain form with bound 0 and all its terms, and no escape, is written in its inlined form: (l, -u) for
// each one-literal term u, the soft clause (l, D) itself for each [D = 0], and (l, -e) for each e of each
// [E = 1]; a clause that such a constraint has already written is not written again (encDirectSeen;
// dup_skipped). Written as before, every term definition would first hold a copy of its soft clause.
void Solver::encWriteDirect(const EncC& c, const std::vector<std::vector<Lit>>& S) {
  vec<Lit> ps;
  auto put = [&](const Lit* q, uint32_t len, uint64_t h, int sf) {
    if (encDirectSeen->has(q, len, h, sf)) {
      encDupSkipped++;
      return;
    }
    encDirectSeen->add(q, len, h, sf);
    ps.clear();
    for (uint32_t j = 0; j < len; j++) ps.push(q[j]);
    encAddClause(ps);
  };
  Lit two[2];
  auto pair = [&](Lit a, Lit b) {  // the clause (a, b), sorted as encAddClause sorts
    two[0] = a < b ? a : b;
    two[1] = a < b ? b : a;
    put(two, 2, encHashLits(two, 2), -1);
  };
  for (auto& t : c.lits) pair(c.pref, ~t.first);
  for (auto& t : c.conj) put(S[t.second].data(), (uint32_t)S[t.second].size(), encSoftHash[t.second], t.second);
  for (auto& t : c.disj)
    for (Lit e : S[t.second])
      if (e != ~c.pref) pair(c.pref, ~e);
}

// C47 step 2 (23 Nov; solver/PLAN.md, C47): the clauses and literals a candidate writes alone after the
// inlining (MaxACDC's encTrialSize): written into the buffer with its escapes as pairs, inlined on its own
// clauses and variables with its own test of the clause ratio, counted (those without auxiliary variables
// appended to freeLits and freeLen), and the buffer, the variables and the counters put back as they were.
void Solver::encTrialSize(EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S,
                          uint64_t otherClauses, uint64_t otherVars, uint64_t& cl, uint64_t& lits,
                          std::vector<Lit>& freeLits, std::vector<uint32_t>& freeLen) {
  const size_t nb = encBufLen.size(), nl = encBufLits.size(), na = encVirtRole.size();
  const uint64_t saved[] = {encPref,      encCounting,  encTermAux,     encEscAux,     encEscPair,
                            encEscChain,  encFormPlain, encFormSeq,     encFormGte,    encCut,
                            encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter};
  const bool savedBuffering = encBuffering;
  encBuffering = true;
  encInTrial = true;
  std::vector<const EncC*> alone(1, &c);
  encWriteEscapes(alone, H);
  encWriteOne(c, H, S);
  encInline(otherClauses, otherVars, nb, na);
  cl = lits = 0;
  for (size_t k = nb; k < encBufLen.size(); k++) {
    if (encBufDead[k]) continue;
    const Lit* q = &encBufLits[encBufBeg[k]];
    const uint32_t len = encBufLen[k];
    cl++;
    lits += len;
    bool aux = false;
    for (uint32_t j = 0; j < len && !aux; j++) aux = var(q[j]) >= encAuxLo;
    if (aux) continue;
    freeLen.push_back(len);
    freeLits.insert(freeLits.end(), q, q + len);
  }
  encBufLits.resize(nl);
  encBufBeg.resize(nb);
  encBufLen.resize(nb);
  encBufDead.resize(nb);
  encVirtRole.resize(na);
  encVirtKind.resize(na);
  encVirtGone.resize(na);
  uint64_t* back[] = {&encPref,      &encCounting,  &encTermAux,     &encEscAux,     &encEscPair,
                      &encEscChain,  &encFormPlain, &encFormSeq,     &encFormGte,    &encCut,
                      &encInlineEsc, &encInlineChain, &encInlineTerm, &encInlineCounter};
  for (size_t k = 0; k < sizeof(saved) / sizeof(saved[0]); k++) *back[k] = saved[k];
  encBuffering = savedBuffering;
  encInTrial = false;
}

// C51 (23 Nov): a constraint's delay without its escapes, as encSelect's gate counts it (the gate adds one per
// escape left): 0 with a negative bound; with -acdc-delay-maxacdc the bound over the gcd of the one-literal
// weights, plus 1; else the fewest terms whose weight exceeds the bound (INT64_MAX if none: void). encInit uses
// it to leave untested the longer escapes of a constraint that the gate drops whatever they give.
int64_t Solver::encDelayBase(const EncC& c) const {
  if (c.bound < 0) return 0;
  if (c.bound == 0 && !encDelayMaxacdc) {
    return (!c.lits.empty() || !c.conj.empty() || !c.disj.empty()) ? 1 : INT64_MAX;
  }
  if (encDelayMaxacdc) {  // MaxACDC's formula: floor(bound / gcd of the one-literal weights) + 1
    W gd = 0;
    for (auto& t : c.lits) gd = encGcd(gd, t.second);
    if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
    if (gd <= 0) gd = 1;
    return c.bound / gd + 1;
  }
  std::vector<W> w;  // the fewest terms whose weight exceeds the bound
  for (auto& t : c.lits) w.push_back(t.second);
  for (auto& t : c.conj) w.push_back(t.first);
  for (auto& t : c.disj) w.push_back(t.first);
  std::sort(w.begin(), w.end(), [](W a, W q) { return a > q; });
  __int128 s = 0;
  for (size_t k = 0; k < w.size(); k++) {
    s += w[k];
    if (s > c.bound) return (int64_t)(k + 1);
  }
  return INT64_MAX;  // void; encInit leaves such constraints out
}

// The delay gate and the budget (MaxACDC's encSelect, C20 and C33), with weights: which constraints of
// encInit's list cs are written. The delay gate (-acdc-max-delay, -acdc-gate-hard-only) leaves out the
// constraints that need more literals set before they can act. The budget takes the others in the order of
// -acdc-order-delay and -acdc-order-degree, then by estimated size and index, and keeps each one whose
// estimate still fits in budget times the clauses of the formula the constraints are computed from (first
// fit); 0 keeps all. budget is -acdc-budget for Lemma 2.4''s constraints and -acdc-nonstrict-budget for the
// non-strict ones (ns); the two lists are selected apart.
void Solver::encSelect(std::vector<EncC>& cs, const std::vector<std::vector<Lit>>& H,
                       const std::vector<std::vector<Lit>>& S, double budget, bool ns) {
  const size_t nSoft = S.size();  // C46: S itself, since the long terms are indices into it
  // The estimated size: one clause, or the form encPlan chooses; plus the kept terms' variables and clauses,
  // and the long escapes as pairs.
  auto estimate = [&](EncC& c) -> uint64_t {
    uint64_t esc = 0;
    for (int i : c.esc)
      if (H[i].size() >= 3) esc += H[i].size();  // as a pair: one variable and m - 1 clauses
    if (c.bound < 0) return 1 + esc;
    encPlan(c);
    const int L = (int)c.lits.size(), Cn = (int)c.conj.size();
    uint64_t terms = 0;
    for (int i = 0; i < c.keep; i++) {
      const int t = c.order[i];
      if (t < L) continue;
      if (t < L + Cn)
        terms += 2;  // a variable and its clause
      else
        terms += 1 + (S[c.disj[t - L - Cn].second].size() - 1);  // a variable and one clause per literal of E
    }
    return c.size + terms + esc;
  };
  auto delay = [&](const EncC& c) -> int64_t {  // the literals to set before c can act
    const int64_t d = encDelayBase(c);  // C51: the base shared with encInit's escape tests
    return d == INT64_MAX ? INT64_MAX : d + (int64_t)c.esc.size();
  };
  encDelayBound = encMaxDelay;
  const bool gateOn = !(encGateHardOnly && H.empty());  // without hard clauses, no gate
  if (!gateOn) encDelayBound = -1;
  if (encLazy && budget <= 0) {
    // Lazy mode with no clause budget: apply only the delay gate without planning eager forms.
    // When raw escape count exceeds the remaining delay cap, check whether a small hitting set
    // of {H_i \ {~pref}} covers all escapes (one-pass frequency check + bounded greedy peeling).
    constexpr int64_t kMaxConstraintScan = 8192;
    int64_t hitBudget = 20000000;
    std::vector<uint32_t> litCnt;
    std::vector<int> touched;
    std::vector<int> uncov;
    auto escHitSetAtMost = [&](const EncC& c, int64_t cap) -> bool {
      const int64_t m = (int64_t)c.esc.size();
      if (m <= cap) return true;
      if (cap <= 0) return false;
      int64_t sumR = 0;
      for (int hi : c.esc) sumR += (int64_t)H[hi].size() - 1;
      if (sumR <= 0 || sumR > kMaxConstraintScan || hitBudget < sumR) return false;
      if (litCnt.empty()) litCnt.assign(2 * (size_t)nVars(), 0);
      hitBudget -= sumR;
      const Lit np = ~c.pref;
      touched.clear();
      int bestLit = -1;
      uint32_t fmax = 0;
      for (int hi : c.esc) {
        for (Lit q : H[hi]) {
          if (q == np) continue;
          const int qi = toInt(q);
          const uint32_t cnt = ++litCnt[qi];
          if (cnt == 1) touched.push_back(qi);
          if (cnt > fmax) {
            fmax = cnt;
            bestLit = qi;
          }
        }
      }
      auto cleanup = [&]() {
        for (int qi : touched) litCnt[qi] = 0;
        touched.clear();
      };
      if ((int64_t)fmax >= m) {
        cleanup();
        return true;
      }
      if (fmax == 0 || (m + (int64_t)fmax - 1) / (int64_t)fmax > cap || cap == 1) {
        cleanup();
        return false;
      }
      uncov.assign(c.esc.begin(), c.esc.end());
      int64_t picks = 0;
      while (!uncov.empty() && picks < cap) {
        if (bestLit < 0 || fmax == 0) break;
        const int64_t rem = (int64_t)uncov.size();
        const int64_t remCap = cap - picks;
        if ((rem + (int64_t)fmax - 1) / (int64_t)fmax > remCap) break;
        picks++;
        hitBudget -= rem * 4;
        const Lit chosen = toLit(bestLit);
        size_t out = 0;
        for (size_t ui = 0; ui < uncov.size(); ui++) {
          const int hi = uncov[ui];
          const auto& cl = H[hi];
          if (std::binary_search(cl.begin(), cl.end(), chosen)) {
            for (Lit q : cl) {
              if (q == np) continue;
              litCnt[toInt(q)]--;
            }
          } else {
            uncov[out++] = hi;
          }
        }
        uncov.resize(out);
        if (uncov.empty()) {
          cleanup();
          return true;
        }
        if (picks == cap || hitBudget <= 0) break;
        bestLit = -1;
        fmax = 0;
        size_t tout = 0;
        for (size_t ti = 0; ti < touched.size(); ti++) {
          const int qi = touched[ti];
          const uint32_t cnt = litCnt[qi];
          if (cnt == 0) continue;
          touched[tout++] = qi;
          if (cnt > fmax) {
            fmax = cnt;
            bestLit = qi;
          }
        }
        touched.resize(tout);
      }
      cleanup();
      return false;
    };

    std::vector<uint8_t> varHasSoft;
    if (encDelayBound >= 0) {
      varHasSoft.assign((size_t)nVars(), 0);
      for (const auto& sc : S)
        for (Lit q : sc)
          if (var(q) < nVars()) varHasSoft[var(q)] = 1;
    }

    std::vector<EncC> kept;
    kept.reserve(cs.size());
    for (size_t i = 0; i < cs.size(); i++) {
      if (encDelayBound >= 0) {
        const int64_t base = encDelayBase(cs[i]);
        if (base == INT64_MAX || base > encDelayBound) {
          (ns ? encNsGateDropped : encGateDropped)++;
          continue;
        }
        const int64_t escCap = encDelayBound - base;
        if ((int64_t)cs[i].esc.size() > escCap) {
          const int64_t hsCap = varHasSoft[var(cs[i].pref)] ? escCap : std::min<int64_t>(escCap, 1);
          if (!escHitSetAtMost(cs[i], hsCap)) {
            (ns ? encNsGateDropped : encGateDropped)++;
            continue;
          }
        }
      }
      kept.push_back(std::move(cs[i]));
    }
    if (ns) {
      encNsUsed = 0;
      encNsUsedLits = 0;
    } else {
      encBudgetKept = kept.size();
      encBudgetUsed = 0;
      encBudgetUsedLits = 0;
    }
    cs.swap(kept);
    return;
  }
  std::vector<double> hdeg;  // the weighted degree of each variable in the short hard clauses
  bool hdegAny = false;      // C46: some hard clause has 2 or 3 literals, so some degree is not 0
  if (encOrderDegree != 0) {
    hdeg.assign(nVars(), 0.0);
    for (auto& h : H)
      if (h.size() == 2 || h.size() == 3) {
        hdegAny = true;
        for (Lit l : h) hdeg[var(l)] += 1.0 / (double)(h.size() - 1);
      }
  }
  auto degreeKey = [&](const EncC& c) -> int64_t {  // the mean over l_v and the terms' literals, as a key
    if (encOrderDegree == 0) return 0;
    if (!hdegAny) return 0;  // C46: every degree is 0, so the mean is 0, as the loops below would compute
    double s = 0;
    int k = 0;
    auto add = [&](Lit l) {
      s += hdeg[var(l)];
      k++;
    };
    add(c.pref);
    for (auto& t : c.lits) add(t.first);
    for (auto& D : c.conj)  // C46: D = S[i] without pref, in S's order as before
      for (Lit l : S[D.second])
        if (l != c.pref) add(l);
    for (auto& E : c.disj)  // E = S[i] without -pref
      for (Lit l : S[E.second])
        if (l != ~c.pref) add(l);
    const int64_t v = (int64_t)llround(1000.0 * s / k);
    return encOrderDegree > 0 ? -v : v;
  };
  const double cap = budget * (double)(H.size() + nSoft);
  std::vector<std::tuple<int64_t, int64_t, uint64_t, size_t>> order;  // (delay, degree, size, index)
  std::vector<uint64_t> est(cs.size(), 0);
  std::vector<char> keep(cs.size(), 0);
  for (size_t i = 0; i < cs.size(); i++) {
    const int64_t d = delay(cs[i]);
    if (encDelayBound >= 0 && d > encDelayBound) {
      (ns ? encNsGateDropped : encGateDropped)++;
      continue;
    }
    est[i] = estimate(cs[i]);
    order.push_back(std::make_tuple(encOrderDelay && gateOn ? d : (int64_t)0, degreeKey(cs[i]), est[i], i));
  }
  uint64_t used = 0, usedLits = 0;
  if (encMeasure == 1 && budget > 0) {
    // C47 step 2 (23 Nov; solver/PLAN.md, C47; -acdc-budget-measure=1; MaxACDC's, with weights). Each candidate
    // the gate keeps is sized after the inlining: by formula when encPlan gives it the plain form with bound 0
    // and all its terms, and it has no escape (each term variable has one negative clause and is inlined in
    // round 1), else written alone and inlined (encTrialSize), unless its estimate passes 4 times the clause
    // budget. The candidates go by delay, degree and then their literals; each is kept while the clauses and
    // literals it adds fit in budget times the formula's clauses and literals (first fit), where a clause
    // without auxiliary variables that a kept constraint of either list has written already adds nothing
    // (tools/analysis/c47_measure.py, select_added).
    uint64_t softCl = 0, softVars = 0, formulaLits = 0;
    for (auto& s : S) {
      if (s.size() >= 2) {
        softCl += s.size() + 1;
        softVars++;
      }
      formulaLits += s.size();
    }
    for (auto& h : H) formulaLits += h.size();
    const uint64_t oc = (uint64_t)H.size() + softCl, ov = (uint64_t)nVars() + softVars;  // encInline's counts
    const double capLits = budget * (double)formulaLits;
    std::vector<uint64_t> szCl(cs.size(), 0), szLits(cs.size(), 0), fLitBeg(cs.size(), 0);
    std::vector<size_t> fBeg(cs.size(), 0);
    std::vector<uint32_t> fCnt(cs.size(), 0);
    std::vector<char> via(cs.size(), 0);  // 1: bound 0, by formula; 3: written alone
    std::vector<Lit> fLits;               // the clauses without auxiliary variables of those written alone
    std::vector<uint32_t> fLen;
    auto formulaB0 = [&](EncC& c, uint64_t& cl, uint64_t& lits) -> bool {
      if (!c.esc.empty() || c.bound < 0) return false;
      encPlan(c);
      const int nT = (int)(c.lits.size() + c.conj.size() + c.disj.size());
      if (c.form != 0 || c.b != 0 || c.keep != nT || c.cut) return false;
      cl = c.lits.size() + c.conj.size();  // (l, -u), (l, D)
      lits = 2 * c.lits.size();
      for (auto& t : c.conj) lits += S[t.second].size();
      for (auto& t : c.disj) {  // (l, -e) for each e of E
        cl += S[t.second].size() - 1;
        lits += 2 * (S[t.second].size() - 1);
      }
      return true;
    };
    std::vector<std::tuple<int64_t, int64_t, uint64_t, size_t>> sized;  // (delay, degree, literals, index)
    for (auto& o : order) {
      const size_t i = std::get<3>(o);
      EncC& c = cs[i];
      if (formulaB0(c, szCl[i], szLits[i])) {
        via[i] = 1;
        encSizedFormula++;
      } else if ((double)est[i] > 4.0 * budget * (double)(H.size() + nSoft)) {
        encTooBig++;
        (ns ? encNsDropped : encBudgetDropped)++;
        continue;
      } else {
        via[i] = 3;
        fBeg[i] = fLen.size();
        fLitBeg[i] = fLits.size();
        encTrialSize(c, H, S, oc, ov, szCl[i], szLits[i], fLits, fLen);
        fCnt[i] = (uint32_t)(fLen.size() - fBeg[i]);
        encSizedAlone++;
      }
      sized.push_back(std::make_tuple(std::get<0>(o), std::get<1>(o), szLits[i], i));
    }
    std::sort(sized.begin(), sized.end());
    std::vector<uint64_t> softHash(S.size());
    for (size_t i = 0; i < S.size(); i++) softHash[i] = encHashLits(S[i].data(), (uint32_t)S[i].size());
    EncWritten mine;  // the clauses a candidate adds
    Lit two[2];
    for (auto& o : sized) {
      const size_t i = std::get<3>(o);
      const EncC& c = cs[i];
      mine.clear();
      uint64_t freeCl = 0, freeLits = 0, newCl = 0, newLits = 0;
      auto see = [&](const Lit* q, uint32_t len, uint64_t h, int sf) {
        freeCl++;
        freeLits += len;
        if (encWritten->has(q, len, h, sf) || mine.has(q, len, h, sf)) return;
        mine.add(q, len, h, sf);
        newCl++;
        newLits += len;
      };
      auto pair = [&](Lit a, Lit b) {  // the clause (a, b), sorted as encAddClause sorts
        two[0] = a < b ? a : b;
        two[1] = a < b ? b : a;
        see(two, 2, encHashLits(two, 2), -1);
      };
      if (via[i] == 1) {
        for (auto& t : c.lits) pair(c.pref, ~t.first);
        for (auto& t : c.conj) see(S[t.second].data(), (uint32_t)S[t.second].size(), softHash[t.second], t.second);
        for (auto& t : c.disj)
          for (Lit e : S[t.second])
            if (e != ~c.pref) pair(c.pref, ~e);
      } else {
        uint64_t off = fLitBeg[i];
        for (uint32_t q = 0; q < fCnt[i]; q++) {
          const uint32_t len = fLen[fBeg[i] + q];
          see(&fLits[off], len, encHashLits(&fLits[off], len), -1);
          off += len;
        }
      }
      const uint64_t addCl = szCl[i] - freeCl + newCl, addLits = szLits[i] - freeLits + newLits;
      if ((double)(used + addCl) > cap || (double)(usedLits + addLits) > capLits) {
        (ns ? encNsDropped : encBudgetDropped)++;
        continue;
      }
      keep[i] = 1;
      used += addCl;
      usedLits += addLits;
      encWritten->addAll(mine);
    }
  } else {
    std::sort(order.begin(), order.end());
    for (auto& o : order) {
      const size_t i = std::get<3>(o);
      if (budget > 0 && (double)(used + est[i]) > cap) {
        (ns ? encNsDropped : encBudgetDropped)++;
        continue;  // first fit: try the next one
      }
      keep[i] = 1;
      used += est[i];
    }
  }
  std::vector<EncC> kept;
  for (size_t i = 0; i < cs.size(); i++)
    if (keep[i]) kept.push_back(std::move(cs[i]));  // C46: moved, not copied
  if (ns) {
    encNsUsed = used;
    encNsUsedLits = usedLits;  // C47 step 2
  } else {
    encBudgetKept = kept.size();
    encBudgetUsed = used;
    encBudgetUsedLits = usedLits;
  }
  cs.swap(kept);
}

void Solver::encPrint() {
  printf("c acdc-encode {\"units\": %" PRIu64 ", \"one_clause\": %" PRIu64 ", \"counting\": %" PRIu64
         ", \"void_count\": %" PRIu64 ", \"void_alo\": %" PRIu64 ", \"skip_fixed\": %" PRIu64
         ", \"skip_gone\": %" PRIu64 ", \"form_plain\": %" PRIu64 ", \"form_seq\": %" PRIu64
         ", \"form_gte\": %" PRIu64 ", \"cut\": %" PRIu64 ", \"clauses\": %" PRIu64 ", \"literals\": %" PRIu64
         ", \"aux\": %" PRIu64 ", \"esc_aux\": %" PRIu64 ", \"term_aux\": %" PRIu64
         ", \"esc_clauses_pair\": %" PRIu64 ", \"esc_clauses_chain\": %" PRIu64 ", \"unit_clauses\": %" PRIu64
         ", \"comp_decisions\": %" PRIu64 ", \"comp_conflicts\": %" PRIu64 ", \"comp_missed\": %" PRIu64
         ", \"sbsm_skipped\": %" PRIu64 ", \"elim_skipped\": %" PRIu64 ", \"inline_esc\": %" PRIu64
         ", \"inline_chain\": %" PRIu64 ", \"inline_term\": %" PRIu64 ", \"inline_counter\": %" PRIu64
         ", \"rounds\": %" PRIu64 ", \"esc_tests\": %" PRIu64 ", \"esc_dead\": %" PRIu64 ", \"esc_units\": %" PRIu64
         ", \"esc_ticks\": %" PRIu64 ", \"esc_ticks_max\": %" PRIu64 ", \"esc_skipped\": %" PRIu64 ", \"esc_gated\": %" PRIu64
         ", \"esc_stopped\": %" PRIu64 ", \"esc_stops\": %" PRIu64 ", \"esc_yield\": %" PRIu64 ", \"esc_seed\": %" PRIu64
         ", \"esc_switches\": %" PRIu64 ", \"esc_carried\": %" PRIu64
         ", \"budget\": %.3f, \"budget_kept\": %" PRIu64 ", \"budget_dropped\": %" PRIu64 ", \"budget_used\": %" PRIu64
         ", \"max_delay\": %d, \"order_delay\": %d, \"gate_dropped\": %" PRIu64 ", \"order_degree\": %d"
         ", \"delay_bound\": %d, \"delay_maxacdc\": %d, \"max_terms\": %d, \"max_sets\": %d, \"orient_short\": %d"
         ", \"nonstrict\": %d, \"ns_budget\": %.3f, \"ns_built\": %" PRIu64 ", \"ns_void\": %" PRIu64
         ", \"ns_units\": %" PRIu64 ", \"ns_kept\": %" PRIu64 ", \"ns_dropped\": %" PRIu64 ", \"ns_used\": %" PRIu64
         ", \"ns_gate_dropped\": %" PRIu64
         ", \"measure\": %d, \"dedup\": %d, \"budget_used_lits\": %" PRIu64 ", \"ns_used_lits\": %" PRIu64
         ", \"dup_skipped\": %" PRIu64 ", \"sized_alone\": %" PRIu64 ", \"sized_formula\": %" PRIu64
         ", \"too_big\": %" PRIu64 ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encCut, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encEscTicks, encEscTicksMax, encEscSkipped, encEscGated, encEscStopped, encEscStops, encEscYield, encEscSeed, encEscSwitches, encEscCarried, encBudget, encBudgetKept,
         encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay, encGateDropped, encOrderDegree,
         encDelayBound, (int)encDelayMaxacdc, encMaxTerms, encMaxSets, (int)encOrientShort, (int)encNs, encNsBudget, encNsBuilt,
         encNsVoid, encNsUnits, encNsKept, encNsDropped, encNsUsed, encNsGateDropped, encMeasure, (int)encDedup,
         encBudgetUsedLits, encNsUsedLits, encDupSkipped, encSizedAlone, encSizedFormula, encTooBig, encTime);
  fflush(stdout);
}
