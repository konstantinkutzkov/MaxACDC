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
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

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

void Solver::encInline(uint64_t otherClauses, uint64_t otherVars) {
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
  const int A = (int)encVirtRole.size();
  encVirtGone.assign(A, 0);
  encBufDead.assign(encBufLen.size(), 0);
  if (A == 0) return;
  const Var lo = encAuxLo;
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
  for (uint32_t c = 0; c < (uint32_t)encBufLen.size(); c++) attach(c);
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
  const bool limited = otherClauses + live > 20 * (otherVars + (uint64_t)A);  // WMaxCDCL's test
  const uint32_t sizeLimit = 20;                                            // WMaxCDCL's clause_limit
  for (int r = 0; r < (limited ? 1 : 3); r++) {
    const int grow = grows[r];
    std::vector<int> cand;
    for (int k = 0; k < A; k++)
      if (!encVirtGone[k] && (nocc[2 * k] > 0 || nocc[2 * k + 1] > 0)) cand.push_back(k);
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
      encVirtGone[k] = 1;
      switch (encVirtKind[k]) {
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
  vec<Lit> ps;
  for (size_t c = 0; c < encBufLen.size(); c++) {
    if (encBufDead[c]) continue;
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

// A constraint as encInit computes it (Lemma 2.4', with weights): the preferred literal l_v, the bound, the
// terms and the escapes; and encPlan's result for a counting constraint.
struct Solver::EncC {
  Lit pref;
  W bound = 0;
  std::vector<std::pair<Lit, W>> lits;  // one-literal terms, with weights
  // C46 (22 Nov): the long terms as (weight, index into encInit's soft clauses S): conj holds the soft clauses
  // with pref, each giving [D = 0] (all of D false) for D = S[i] without pref; disj those with -pref, each giving
  // [E = 1] (one true) for E = S[i] without -pref. Until C46 each term held a copy of D or E (MaxACDC's encoder
  // reached 4.2 to 5.0 GiB on set covering this way, the C44 audit). The readers go through S in its order and
  // skip the one literal, so they see the literals in the same order as before.
  std::vector<std::pair<W, int>> conj, disj;
  std::vector<int> esc;  // the hard clauses (-pref v R)
  bool ns = false;  // C33: the non-strict constraint of the non-preferred literal (pref is then -l_v)
  int form = -1;    // encPlan: 0 plain, 1 sequential counter, 2 totalizer; -1 not planned yet
  int keep = 0;     // the terms kept, the first `keep` of order (all of them unless cut)
  bool cut = false;
  W gd = 1, b = 0;          // the gcd of the kept terms' weights, and the bound divided by it
  uint64_t size = 0;        // the chosen form's clauses plus auxiliary variables
  std::vector<int> order;   // the terms, heaviest first (stable): the one-literal terms, then conj, then disj
};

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
    const uint64_t plain = encPlainCount(wd, b, PLAIN_CAP);
    uint64_t gcl = 1, gaux = 0;  // the guard clause
    std::map<W, int> root;
    const bool gteOk = encGteNode(wd, b + 1, 0, n, true, gcl, gaux, GTE_CAP, root);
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

void Solver::encInit() {
  // Called in addHardClausesForSoftClauses before WMaxCDCL turns the soft clauses into soft literals, after
  // its first preprocessing: clauses holds the hard clauses left, softClauses the soft clauses, and
  // weightsBckp[i] the weight of softClauses[i]. The constraints follow tools/acdcw.py (build, classify):
  // Lemma 2.4' with weights in MaxACDC's orientation, for the clauses under the level-0 assignment.
  const double t0 = cpuTime();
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
  std::vector<std::vector<int>> hocc, socc;
  std::vector<W> w1, w2;  // the weight of the soft units (x), and of the soft clauses of two or more literals with
                          // x (C43; the binary ones only with -acdc-orient-short)
  std::vector<Lit> tmp;
  auto reduced = [&](Clause& c) {  // false if the clause drops out
    tmp.clear();
    for (int j = 0; j < c.size(); j++) {
      lbool v = value(c[j]);
      if (v == l_True) return false;
      if (v == l_Undef) tmp.push_back(c[j]);
    }
    std::sort(tmp.begin(), tmp.end());
    tmp.erase(std::unique(tmp.begin(), tmp.end()), tmp.end());
    for (size_t j = 1; j < tmp.size(); j++)
      if (tmp[j] == ~tmp[j - 1]) return false;  // sorted: x and -x are neighbours
    return !tmp.empty();
  };
  auto dimacs = [](Lit l) { return (var(l) + 1) * (sign(l) ? -1 : 1); };
  // Does unit propagation over the hard clauses refute "every literal of h but notPref false"? WMaxCDCL's
  // propagation at level 0 with its undo: no soft literal exists yet and the soft clauses are not watched.
  auto refuted = [&](const std::vector<Lit>& h, Lit notPref) -> bool {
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
  char line[192];
  for (;;) {
    encRounds++;
    H.clear();
    S.clear();
    Sw.clear();
    for (int i = 0; i < clauses.size(); i++) {
      Clause& c = ca[clauses[i]];
      if (c.mark() == 0 && reduced(c)) H.push_back(tmp);
    }
    for (int i = 0; i < softClauses.size(); i++)
      if (weightsBckp[i] > 0 && reduced(ca[softClauses[i]])) {
        S.push_back(tmp);
        Sw.push_back(weightsBckp[i]);
      }
    hocc.assign(2 * (size_t)n, std::vector<int>());
    socc.assign(2 * (size_t)n, std::vector<int>());
    for (size_t i = 0; i < H.size(); i++)
      for (Lit l : H[i]) hocc[toInt(l)].push_back((int)i);
    for (size_t i = 0; i < S.size(); i++)
      for (Lit l : S[i]) socc[toInt(l)].push_back((int)i);
    w1.assign(2 * (size_t)n, 0);
    w2.assign(2 * (size_t)n, 0);
    for (size_t i = 0; i < S.size(); i++) {
      const std::vector<Lit>& s = S[i];
      if (s.size() == 1) w1[toInt(s[0])] += Sw[i];
      // C43 (21 Nov): every soft clause of two or more literals counts in w2, as in MaxACDC; the binary ones
      // only with -acdc-orient-short, the rule until then
      if (s.size() == 2 || (s.size() > 2 && !encOrientShort))
        for (Lit l : s) w2[toInt(l)] += Sw[i];
    }
    cs.clear();
    ns.clear();
    dumpLines.clear();
    encSkipFixed = encSkipGone = encVoidCount = encVoidAlo = encNsVoid = 0;
    uint64_t deadRound = 0;
    std::vector<Lit> fix;  // the units of this round
    for (Var v = 0; v < n; v++) {
      if (value(v) != l_Undef) {
        encSkipFixed++;
        continue;
      }
      if (encGone(v)) {
        encSkipGone++;
        if (encDump) {
          snprintf(line, sizeof line, "c acdc-enc var %d gone\n", v + 1);
          dumpLines += line;
        }
        continue;
      }
      const Lit x = mkLit(v);
      // the orientation: the soft units counted twice and the soft clauses of two or more literals (C43; the
      // binary ones only with -acdc-orient-short), by weight (128-bit, since twice a weight sum may pass 64
      // bits). The bound of l is W(-l) - W1(l) - 1, so l = x has the smaller (or equal) bound exactly when g >= 0.
      const __int128 g = (__int128)w2[toInt(x)] - w2[toInt(~x)] + 2 * ((__int128)w1[toInt(x)] - w1[toInt(~x)]);
      const Lit pl = g >= 0 ? x : ~x;  // the preferred literal l_v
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
        for (int i : socc[toInt(c.pref)]) {
          const std::vector<Lit>& s = S[i];
          if (s.size() == 1)
            w1pos += Sw[i];
          else if (s.size() == 2)
            w[toInt(~(s[0] == c.pref ? s[1] : s[0]))] += Sw[i];  // [D = 0] for D = (u) is the literal -u
          else
            c.conj.push_back(std::make_pair(Sw[i], i));  // C46: D = S[i] without pref
        }
        for (int i : socc[toInt(~c.pref)]) {
          const std::vector<Lit>& s = S[i];
          wneg += Sw[i];
          if (s.size() == 2)
            w[toInt(s[0] == ~c.pref ? s[1] : s[0])] += Sw[i];  // [E = 1] for E = (e) is the literal e
          else if (s.size() > 2)
            c.disj.push_back(std::make_pair(Sw[i], i));  // C46: E = S[i] without -pref
        }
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
        c.esc = hocc[toInt(~c.pref)];
        __int128 total = 0;
        for (auto& t : c.lits) total += t.second;
        for (auto& t : c.conj) total += t.first;
        for (auto& t : c.disj) total += t.first;
        if (bound >= 0 && total <= bound) {  // it can never cut
          (nonstrict ? encNsVoid : encVoidCount)++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc %s %d void_count\n", tag, v + 1);
            dumpLines += line;
          }
          continue;
        }
        if (!c.esc.empty()) {  // the escapes that unit propagation refutes are left out
          size_t j = 0;
          for (size_t q = 0; q < c.esc.size(); q++) {
            const int i = c.esc[q];
            encEscTests++;
            if (!refuted(H[i], ~c.pref)) {
              c.esc[j++] = i;
              continue;
            }
            if (H[i].size() == 2) {  // (-pref v r): r follows from the hard clauses
              fix.push_back(H[i][0] == ~c.pref ? H[i][1] : H[i][0]);
              encEscUnits++;
            } else {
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
          }
          c.esc.resize(j);
        }
        const char* kind = bound < 0 ? (c.esc.empty() ? "fixed" : "preference") : "counting";
        if (bound < 0 && c.esc.empty()) {  // l_v: the pure-literal and dominating-unit case
          fix.push_back(c.pref);
          (nonstrict ? encNsUnits : encUnits)++;
          continue;
        }
        if (!c.esc.empty()) {  // void by an at-least-one clause: the exactly-one pattern
          std::unordered_set<int> bin;  // r of the binary escapes (-pref v r)
          for (int i : c.esc)
            if (H[i].size() == 2) bin.insert(toInt(H[i][0] == ~c.pref ? H[i][1] : H[i][0]));
          bool alo = false;
          if (!bin.empty())
            for (int i : hocc[toInt(c.pref)]) {
              bool all = H[i].size() >= 2;
              for (Lit q : H[i])
                if (q != c.pref && !bin.count(toInt(~q))) {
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
        }
        if (encDump) {
          snprintf(line, sizeof line, "c acdc-enc %s %d %s pref %d bound %" PRId64 "\n", tag, v + 1, kind,
                   dimacs(c.pref), (int64_t)bound);
          dumpLines += line;
        }
        (nonstrict ? ns : cs).push_back(std::move(c));  // C46: moved, not copied
      }
    }
    if (fix.empty()) {  // the last round: its constraints are written
      encEscDead = deadRound;
      break;
    }
    if (!setUnits(fix)) {
      ok = false;
      encTime = cpuTime() - t0;
      return;
    }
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
  if (encBudget > 0 || encMaxDelay >= 0)  // the delay gate, then the budget
    encSelect(cs, H, S, encBudget, false);
  if (encNs) {  // C33: the non-strict constraints, by the same gate and order, within a budget of their own
    encNsBuilt = ns.size();
    if (encNsBudget > 0 || encMaxDelay >= 0) encSelect(ns, H, S, encNsBudget, true);
    encNsKept = ns.size();
    cs.insert(cs.end(), std::make_move_iterator(ns.begin()), std::make_move_iterator(ns.end()));  // C46: moved
    std::vector<EncC>().swap(ns);
  }
  encBuffering = true;  // the clauses go to a buffer until encFlush

  // The escapes from hard clauses of three or more literals: "every literal of the clause but -l false", one
  // auxiliary literal per pair, or through prefix and suffix chains shared by the clause, whichever is smaller
  // for that clause (MaxACDC; c18_sizes.py, chain_cost).
  std::vector<std::vector<Lit>> escLit(H.size());
  {
    std::vector<std::vector<int>> pos(H.size());
    for (auto& c : cs)
      for (int i : c.esc)
        if (H[i].size() >= 3) pos[i].push_back((int)(std::find(H[i].begin(), H[i].end(), ~c.pref) - H[i].begin()));
    for (size_t i = 0; i < H.size(); i++) {
      if (pos[i].empty()) continue;
      const std::vector<Lit>& h = H[i];
      const int m = (int)h.size();
      std::vector<int>& P = pos[i];
      std::sort(P.begin(), P.end());
      const int lo = P.front(), hi = P.back();
      const long pairCost = (long)P.size() * m;  // per position: 1 variable, m - 1 clauses
      const int pre = std::max(0, hi - 1), suf = std::max(0, m - 2 - lo);
      long chainCost = 3L * (pre + suf) + (long)P.size();
      for (int p : P) chainCost += (p >= 1) + (p <= m - 2);
      escLit[i].assign(m, lit_Undef);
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
          escLit[i][p] = u;
        }
      } else {
        encEscChain++;
        std::vector<Lit> Pre(m, lit_Undef), Suf(m, lit_Undef);
        Pre[0] = h[0];  // Pre[j]: some of h[0..j] true (upward); Suf[j]: some of h[j..m-1] true
        for (int j = 1; j < hi; j++) {
          Pre[j] = encNewAux(false, 'c');
          encEscAux++;
          vec<Lit> a, b;
          a.push(~h[j]);
          a.push(Pre[j]);
          encAddClause(a);
          b.push(~Pre[j - 1]);
          b.push(Pre[j]);
          encAddClause(b);
        }
        Suf[m - 1] = h[m - 1];
        for (int j = m - 2; j > lo; j--) {
          Suf[j] = encNewAux(false, 'c');
          encEscAux++;
          vec<Lit> a, b;
          a.push(~h[j]);
          a.push(Suf[j]);
          encAddClause(a);
          b.push(~Suf[j + 1]);
          b.push(Suf[j]);
          encAddClause(b);
        }
        for (int p : P) {
          Lit u = encNewAux(true, 'e');  // escape: "R all false"
          encEscAux++;
          if (p >= 1) {
            vec<Lit> a;
            a.push(~u);
            a.push(~Pre[p - 1]);
            encAddClause(a);
          }
          if (p <= m - 2) {
            vec<Lit> a;
            a.push(~u);
            a.push(~Suf[p + 1]);
            encAddClause(a);
          }
          escLit[i][p] = u;
        }
      }
    }
  }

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

  // The constraints: a guard G = (l, escapes); then the one clause G, or a counting form with G.
  for (auto& c : cs) {
    const int v1 = var(c.pref) + 1;
    const char* tag = c.ns ? "ns" : "var";
    vec<Lit> G;
    G.push(c.pref);
    for (int i : c.esc) {
      const std::vector<Lit>& h = H[i];
      if (h.size() == 2)
        G.push(h[0] == ~c.pref ? ~h[1] : ~h[0]);  // R = (r) all false: -r
      else
        G.push(escLit[i][std::find(h.begin(), h.end(), ~c.pref) - h.begin()]);
    }
    if (c.bound < 0) {
      encPref++;
      if (encDump) printf("c acdc-enc kept %s %d one 0 0\n", tag, v1);
      vec<Lit> ps;
      G.copyTo(ps);
      encAddClause(ps);
      continue;
    }
    encCounting++;
    encPlan(c);
    if (c.cut) encCut++;
    const int L = (int)c.lits.size(), Cn = (int)c.conj.size(), nT = L + Cn + (int)c.disj.size();
    if (encDump)
      printf("c acdc-enc kept %s %d %s %d %d\n", tag, v1, c.form == 0 ? "plain" : c.form == 1 ? "seq" : "gte",
             c.keep, nT);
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
  encFlush();

  // The units at level 0, propagated at once: the fixed preferred literals were set by the rounds; these are
  // the unit clauses of the encodings.
  std::vector<Lit> units;
  units.swap(encPendingUnits);
  if (!setUnits(units)) ok = false;
  encTime = cpuTime() - t0;
  if (encDump) fflush(stdout);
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
    if (c.bound < 0) return (int64_t)c.esc.size();
    if (encDelayMaxacdc) {  // MaxACDC's formula: floor(bound / gcd of the one-literal weights) + 1
      W gd = 0;
      for (auto& t : c.lits) gd = encGcd(gd, t.second);
      if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
      if (gd <= 0) gd = 1;
      return c.bound / gd + 1 + (int64_t)c.esc.size();
    }
    std::vector<W> w;  // the fewest terms whose weight exceeds the bound
    for (auto& t : c.lits) w.push_back(t.second);
    for (auto& t : c.conj) w.push_back(t.first);
    for (auto& t : c.disj) w.push_back(t.first);
    std::sort(w.begin(), w.end(), [](W a, W q) { return a > q; });
    __int128 s = 0;
    for (size_t k = 0; k < w.size(); k++) {
      s += w[k];
      if (s > c.bound) return (int64_t)(k + 1) + (int64_t)c.esc.size();
    }
    return INT64_MAX;  // void; encInit leaves such constraints out
  };
  encDelayBound = encMaxDelay;
  const bool gateOn = !(encGateHardOnly && H.empty());  // without hard clauses, no gate
  if (!gateOn) encDelayBound = -1;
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
  std::sort(order.begin(), order.end());
  uint64_t used = 0;
  for (auto& o : order) {
    const size_t i = std::get<3>(o);
    if (budget > 0 && (double)(used + est[i]) > cap) {
      (ns ? encNsDropped : encBudgetDropped)++;
      continue;  // first fit: try the next one
    }
    keep[i] = 1;
    used += est[i];
  }
  std::vector<EncC> kept;
  for (size_t i = 0; i < cs.size(); i++)
    if (keep[i]) kept.push_back(std::move(cs[i]));  // C46: moved, not copied
  if (ns) {
    encNsUsed = used;
  } else {
    encBudgetKept = kept.size();
    encBudgetUsed = used;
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
         ", \"budget\": %.3f, \"budget_kept\": %" PRIu64 ", \"budget_dropped\": %" PRIu64 ", \"budget_used\": %" PRIu64
         ", \"max_delay\": %d, \"order_delay\": %d, \"gate_dropped\": %" PRIu64 ", \"order_degree\": %d"
         ", \"delay_bound\": %d, \"delay_maxacdc\": %d, \"max_terms\": %d, \"max_sets\": %d, \"orient_short\": %d"
         ", \"nonstrict\": %d, \"ns_budget\": %.3f, \"ns_built\": %" PRIu64 ", \"ns_void\": %" PRIu64
         ", \"ns_units\": %" PRIu64 ", \"ns_kept\": %" PRIu64 ", \"ns_dropped\": %" PRIu64 ", \"ns_used\": %" PRIu64
         ", \"ns_gate_dropped\": %" PRIu64 ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encCut, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encBudget, encBudgetKept,
         encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay, encGateDropped, encOrderDegree,
         encDelayBound, (int)encDelayMaxacdc, encMaxTerms, encMaxSets, (int)encOrientShort, (int)encNs, encNsBudget, encNsBuilt,
         encNsVoid, encNsUnits, encNsKept, encNsDropped, encNsUsed, encNsGateDropped, encTime);
  fflush(stdout);
}
