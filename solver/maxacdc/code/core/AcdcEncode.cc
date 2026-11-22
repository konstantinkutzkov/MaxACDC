// MaxACDC, C17/C18 (14 Nov) to C20 (16 Nov): every variable's constraint as clauses, with -acdc-encode
// (working name). solver/PLAN.md, C18, step 3; the forms and their sizes in notes/c18_encodings.md, and
// tools/analysis/c18_sizes.py counts the same forms; solver/maxacdc/FORK.md describes the switches.
//
// C21 (17 Nov; the review's Q1.1): the encoder, moved here from the end of core/Solver.cc, which keeps
// MaxCDCL and our hooks into its functions (each marked with its stage). Its members are in the MaxACDC
// block of core/Solver.h. This file holds:
//   - encInit: called once, in addHardClausesForSoftClauses, before the soft literals exist: the rounds of
//     simplification, every variable's constraint, the escapes and the forms written, then the units;
//     with -acdc-nonstrict (C33, 19 Nov) also every variable's non-strict constraint of its non-preferred
//     literal, by the same construction with the bound one higher (notes/c33_design.md);
//   - encSelect (C20): the delay gate and the budget, which leave constraints out (-acdc-max-delay,
//     -acdc-budget and the switches of their order);
//   - encChooseForm: the size of each exact form of a counting constraint and the form chosen, for both
//     encSelect's estimate and the writer;
//   - encWriteDummies (C20, debug): the inert clauses of -acdc-dummy-long;
//   - encNewAux, encAddClause: an auxiliary variable, a clause; while encInit writes, both go to a buffer
//     (C18, step 7b), and encInline and encFlush then write out the auxiliary variables that MaxCDCL's
//     elimination would remove and give the clauses to MaxCDCL;
//   - encGone: a variable that MaxCDCL eliminated or substituted gets no constraint;
//   - encCompNext (C18, step 6): the last phase of decisions, called by pickBranchLit during the search;
//   - encPrint: the line `c acdc-encode {...}`, at the end of the run.

#include <math.h>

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

#include <sys/resource.h>  // C39, step 3: the copies' CPU time
#include <sys/wait.h>
#include <unistd.h>

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

bool Solver::encGone(Var v) {
  // Eliminated or substituted by MaxCDCL's simplification: the search does not
  // assign such a variable, so encInit gives it no constraint.
  return isEliminated(v) || rpr[toInt(mkLit(v))] != lit_Undef;
}

Lit Solver::encNewAux(bool roleTrue, char kind) {
  // C18, step 6 (15 Nov): not a decision variable, so the search never branches on it. Our
  // definitions run in one direction only, so it can stay open when every original variable is
  // assigned, and MaxCDCL checks every clause on its solutions (14 Nov: as non-decision variables
  // without more, the check failed, and until step 6 they were ordinary decision variables with
  // false as their first value). So when nothing else is left to decide, pickBranchLit decides the
  // open ones (encCompNext), as it decides MaxCDCL's open soft literals, each with the value of its
  // role: true for an escape variable ("R all false": its clauses force it false once a literal of R
  // is true), false for a counter output, a chain variable or a term variable (their clauses force
  // them true once their inputs make them true). With the original variables assigned and no
  // conflict, these are the values of the canonical extension, which satisfies every clause of the
  // encodings (solver/PLAN.md, C18, step 6). The optimum is the same: the models of the hard clauses
  // and the encodings, restricted to the original variables, are those of the hard clauses and the
  // constraints.
  // C18, step 7b (15 Nov): here the variable is numbered in encInit's buffer only (encAuxLo,
  // encAuxLo + 1, ... in the order made); encFlush makes the ones that encInline keeps solver
  // variables, in the same order and contiguous from encAuxLo, with newVar(!roleTrue, false).
  assert(encBuffering);
  const Var v = encAuxLo + (Var)encVirtRole.size();
  encVirtRole.push_back(roleTrue ? 1 : 0);
  encVirtKind.push_back(kind);
  return mkLit(v);
}

void Solver::encInline(uint64_t otherClauses, uint64_t otherVars) {
  // C18, step 7b (15 Nov; the user's idea): MaxCDCL's elimination by resolution (eliminate(),
  // buildElimHeap(), eliminateVar() in EliminateVars.cc) applied to our auxiliary variables before
  // they exist, on the buffer of encInit, without MaxCDCL's propagation and its budget. A variable
  // that qualifies is written out: its clauses are replaced by their resolvents. The rounds and
  // bounds are MaxCDCL's: a candidate has an occurrence and fewer than 50 occurrences in one sign
  // (fixed at the start of each round); round 1 (grow -2) keeps the variable unless its resolvents
  // have no more literals in all than its clauses; rounds 2 and 3 (grow 0, 2) unless there are no
  // more resolvents than its clauses plus grow, none longer than 20 literals (200 when one side has
  // a single clause); tautologies do not count; only round 1 runs when the formula has more than 20
  // clauses per variable. The order is the order made. Exact: the resolvents replace the variable
  // (Davis and Putnam), so the written clauses allow the same assignments of the other variables.
  // MaxCDCL also shortens some resolvents by propagation; each such clause follows from the clauses
  // already present (solver/PLAN.md, C18, step 7b).
  const int A = (int)encVirtRole.size();
  encVirtGone.assign(A, 0);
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
  std::vector<int> resOwner;  // C20: the owner of each resolvent (C21: with -acdc-use only, as encBufOwner)
  const int grows[3] = {-2, 0, 2};
  const bool limited = otherVars + A > 0 && (otherClauses + live) / (otherVars + A) > 20;
  for (int r = 0; r < (limited ? 1 : 3); r++) {
    const int grow = grows[r];
    std::vector<int> cand;
    for (int k = 0; k < A; k++)
      if (!encVirtGone[k] && (nocc[2 * k] > 0 || nocc[2 * k + 1] > 0) && (nocc[2 * k] < 50 || nocc[2 * k + 1] < 50))
        cand.push_back(k);
    for (int k : cand) {
      collect(2 * (size_t)k, P);
      collect(2 * (size_t)k + 1, N);
      const Var x = lo + k;
      long totalLits = 0;
      for (uint32_t c : P) totalLits += encBufLen[c];
      for (uint32_t c : N) totalLits += encBufLen[c];
      const long limit = (long)P.size() + (long)N.size() + grow;
      const uint32_t sizeLimit = (P.size() > 1 && N.size() > 1) ? 20 : 200;  // clause_limit, largeClauseLimit
      long cnt = 0, resLits = 0;
      bool keep = false;
      resolvents.clear();
      resOwner.clear();  // C20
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
              if (useOn) resOwner.push_back(encBufOwner[cp] >= 0 ? encBufOwner[cp] : encBufOwner[cn]);  // C20
            }
          }
          if (keep) break;
        }
      }
      if (keep) continue;
      for (uint32_t c : P) kill(c);
      for (uint32_t c : N) kill(c);
      for (size_t ri = 0; ri < resolvents.size(); ri++) {
        auto& rc = resolvents[ri];
        assert(!rc.empty());
        std::sort(rc.begin(), rc.end());
        if (useOn) encBufOwner.push_back(resOwner[ri]);  // C20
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
  // C18, step 7b: the auxiliary variables that encInline keeps become solver variables, in the order
  // made and contiguous from encAuxLo (step 6's cursor runs over them); then the clauses go to
  // MaxCDCL through encAddClause, renumbered.
  assert(!encBuffering);
  const int A = (int)encVirtRole.size();
  std::vector<Var> real(A, var_Undef);
  for (int k = 0; k < A; k++) {
    if (encVirtGone[k]) continue;
    const bool roleTrue = encVirtRole[k];
    // C39, step 1: in the dormant mode the auxiliary variables are numbered from encAuxLo but not made
    // solver variables, since new variables shift MaxCDCL's own (the soft literals come next) and its
    // search changes (seen in its substitution of equivalent literals). The dormant clauses hold the
    // original variables, below encAuxLo, and these numbers, which attaching (step 4) maps to new variables.
    const Var v = encDormant() ? encAuxLo + (Var)encAuxNeg.size() : newVar(!roleTrue, false);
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
    if (useOn) encCurOwner = encBufOwner[c];  // C20
    encAddClause(ps);
  }
  encCurOwner = -1;  // C20
  std::vector<int>().swap(encBufOwner);
  std::vector<Lit>().swap(encBufLits);
  std::vector<uint64_t>().swap(encBufBeg);
  std::vector<uint32_t>().swap(encBufLen);
  std::vector<char>().swap(encBufDead);
  // C21 (17 Nov; the review's Q4.9): the virtual variables' roles, kinds and marks are not read
  // again (encNewAux runs only while encInit buffers); encAuxNeg keeps the roles of the real ones.
  std::vector<char>().swap(encVirtRole);
  std::vector<char>().swap(encVirtKind);
  std::vector<char>().swap(encVirtGone);
}

Lit Solver::encCompNext() {
  // C18, step 6: the next open auxiliary variable, with the value of its role, or lit_Undef. The
  // variables before the cursor are assigned (a backtrack resets it); at the end, one check pass from
  // the start finds any open variable the cursor missed (counted; none is expected). A variable
  // eliminated or replaced by MaxCDCL gets its value from MaxCDCL's own extension of the model, and
  // one that MaxCDCL turned into a decision variable (the representative of a replaced decision
  // variable) is decided by the heap.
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
  // An ordinary permanent hard clause, written as MaxCDCL writes its soft-literal clauses
  // (createHardClausesFromLits). Repeated literals are merged and a tautology is dropped; a unit
  // goes on the trail at level 0 at the end of encInit. Every literal is unassigned here.
  sort(ps);
  int j = 0;
  for (int i = 0; i < ps.size(); i++) {
    if (j > 0 && ps[i] == ps[j - 1]) continue;
    if (j > 0 && ps[i] == ~ps[j - 1]) return;  // sorted: x and -x are neighbours
    ps[j++] = ps[i];
  }
  ps.shrink(ps.size() - j);
  assert(ps.size() >= 1);
  if (encBuffering) {  // C18, step 7b: into encInit's buffer; encFlush adds what encInline keeps
    if (useOn) encBufOwner.push_back(encCurOwner);  // C20 (C21: only the counters of -acdc-use read it)
    encBufBeg.push_back(encBufLits.size());
    encBufLen.push_back((uint32_t)ps.size());
    encBufDead.push_back(0);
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
  if (encDormant()) {  // C39, step 1: kept dormant, not given to MaxCDCL
    if (ps.size() == 1) {
      encUnitClauses++;
      encDormUnits.push_back(ps[0]);
      return;
    }
    encDormClauses.emplace_back(ps.size());
    for (int i = 0; i < ps.size(); i++) encDormClauses.back()[i] = ps[i];
    return;
  }
  if (ps.size() == 1) {
    encUnitClauses++;
    encPendingUnits.push_back(ps[0]);
    return;
  }
  CRef cr = ca.alloc(ps, false);
  ca[cr].setAcdc(true);  // C18, step 7: kept out of MaxCDCL's subsumption when long (acdcSkipSbsm)
  clauses.push(cr);
  attachClause(cr);
  if (useOn) {  // C20: counted by the constraint it belongs to (pref 0 in the file: shared)
    if (encCurOwner >= 0) {
      const EncCon& k = encCons[encCurOwner];
      useAdd(cr, k.pref, k.bound, k.nTerms, ps);
    } else
      useAdd(cr, lit_Undef, -2, 0, ps);
  }
}

// The minimal sets of terms whose weight exceeds the bound, the weights sorted in decreasing order:
// a depth-first search that adds terms in that order and stops a set as soon as it exceeds the bound.
// So the term that completes a set is its lightest, and every proper subset weighs at most the bound;
// and every minimal set is found, since all its prefixes weigh at most the bound. suffix[j] is the
// weight of the terms j, j + 1, ... At most cap sets are kept; count goes up to cap + 1.
static void encCovers(const std::vector<int>& w, const std::vector<long>& suffix, long bound, int from,
                      long sum, std::vector<int>& chosen, std::vector<std::vector<int>>& out,
                      uint64_t& count, uint64_t cap) {
  for (int j = from; j < (int)w.size() && count <= cap; j++) {
    if (sum + suffix[j] <= bound) return;  // the terms left cannot exceed the bound
    chosen.push_back(j);
    if (sum + w[j] > bound) {
      count++;
      if (count <= cap) out.push_back(chosen);
    } else
      encCovers(w, suffix, bound, j + 1, sum + w[j], chosen, out, count, cap);
    chosen.pop_back();
  }
}

// The number of those sets (c18_sizes.py, plain_count), saturated at cap + 1.
static uint64_t encPlainCount(const std::vector<int>& wDesc, int b, uint64_t cap) {
  std::vector<uint64_t> cnt(b + 1, 0);
  cnt[0] = 1;
  uint64_t total = 0;
  for (int w : wDesc) {
    for (int s = std::max(0, b - w + 1); s <= b; s++) total = std::min(cap + 1, total + cnt[s]);
    for (int s = b; s >= w; s--) cnt[s] = std::min(cap + 1, cnt[s] + cnt[s - w]);
  }
  return total;
}

static int encGcd(int a, int b) {
  while (b) {
    int t = a % b;
    a = b;
    b = t;
  }
  return a;
}

// C20, step 3: the clauses and auxiliary variables of the generalized totalizer over the weights w (in
// encInit's order), cut at K; a node returns its output values. C21 (17 Nov): it counts what the node
// lambda of encInit's gte writes, and the two must stay mirror images: the same split of the inputs, the
// same pairs of child values (0 included, the pair 0, 0 left out), the same cut at K and, at the root,
// only the output K; one variable per new output value and one clause per pair. encChooseForm adds the
// guard clause.
static std::map<int, int> encGteNode(const std::vector<int>& w, int K, int lo, int hi, bool root, uint64_t& ncl,
                                     uint64_t& naux) {
  std::map<int, int> out;
  if (hi - lo == 1) {
    out[std::min(w[lo], K)] = 1;
    return out;
  }
  const int mid = (lo + hi) / 2;
  std::map<int, int> A = encGteNode(w, K, lo, mid, false, ncl, naux), C = encGteNode(w, K, mid, hi, false, ncl, naux);
  std::vector<int> av(1, 0), cv(1, 0);
  for (auto& kv : A) av.push_back(kv.first);
  for (auto& kv : C) cv.push_back(kv.first);
  for (int a : av)
    for (int c : cv) {
      if (a == 0 && c == 0) continue;
      const int val = std::min(a + c, K);
      if (root && val < K) continue;
      if (!out.count(val)) {
        naux++;
        out[val] = 1;
      }
      ncl++;
    }
  return out;
}

// The cap of the plain family: a constraint with more minimal sets does not take that form
// (encPlainCount saturates at PLAIN_CAP + 1, and encCovers keeps at most PLAIN_CAP sets).
static const uint64_t PLAIN_CAP = 1000000;

// C20, C21 (17 Nov; the review's Q1.2): the form of a counting constraint and its size, clauses plus
// auxiliary variables. encSelect's estimate and encInit's writer both call it, so the budget counts the
// form that is written. wDesc: the weights of the terms after dividing by their gcd, in decreasing order
// (the order of the writer's inputs); b: the bound after the same division. The sizes: the plain family,
// one clause per minimal set (encPlainCount, at most PLAIN_CAP); Sinz's sequential counter, for unit
// weights and b >= 1 only, 2nb + n - 3b - 1 clauses and b(n - 1) variables over n terms; the generalized
// totalizer, encGteNode plus the guard clause. The totalizer by default, the sequential counter when it
// is strictly smaller, and the plain family when it is no larger than the smaller of these two.
struct EncForm {
  int form;       // 0 plain, 1 sequential counter, 2 totalizer
  uint64_t size;  // the chosen form's clauses plus auxiliary variables
};
static EncForm encChooseForm(const std::vector<int>& wDesc, int b) {
  bool unit = true;
  for (int x : wDesc) unit = unit && x == 1;
  const long nIn = (long)wDesc.size();
  const uint64_t plain = encPlainCount(wDesc, b, PLAIN_CAP);
  uint64_t gcl = 1, gaux = 0;  // the guard clause
  encGteNode(wDesc, b + 1, 0, (int)wDesc.size(), true, gcl, gaux);
  const bool seqOk = unit && b >= 1;
  const uint64_t scl = seqOk ? (uint64_t)(2 * nIn * b + nIn - 3L * b - 1) : 0;
  const uint64_t saux = seqOk ? (uint64_t)b * (uint64_t)(nIn - 1) : 0;
  EncForm f = {2, gcl + gaux};
  if (seqOk && scl + saux < f.size) {
    f.form = 1;
    f.size = scl + saux;
  }
  if (plain <= PLAIN_CAP && plain <= f.size) {
    f.form = 0;
    f.size = plain;
  }
  return f;
}

// A constraint as encInit computes it (Lemma 2.4'), declared in core/Solver.h so that encSelect can take
// the list: the preferred literal l_v, the bound, the terms and the escapes.
struct Solver::EncC {
  Lit pref;
  int bound;
  std::vector<std::pair<Lit, int>> lits;  // one-literal terms, with weights
  // C46 (22 Nov): the long terms as indices into encInit's soft clauses S: conj holds the soft clauses with
  // pref, each giving the term [D = 0] (every literal of D false) for D = S[i] without pref; disj those with
  // -pref, each giving [E = 1] (one literal true) for E = S[i] without -pref. Until C46 each term was a copy
  // of D or E, once per variable of the clause and copied twice more: 4.2 to 5.0 GiB on set covering's
  // scpnrf against 0.6 to 0.8 GiB for MaxCDCL (the C44 audit). The readers go through S in its order and
  // skip the one literal, so they see the literals of D and E in the same order as before.
  std::vector<int> conj, disj;
  std::vector<int> esc;  // the hard clauses (-pref v R)
  bool ns = false;       // C33: the non-strict constraint of the non-preferred literal (pref is then -l_v)
};

void Solver::encInit() {
  // Called in addHardClausesForSoftClauses before MaxCDCL turns the soft clauses into soft literals,
  // after its preprocessing: clauses holds the hard clauses left, softClauses the soft clauses. The
  // constraints follow tools/analysis/c17_inventory.py (build, classify_void): Lemma 2.4' in the
  // fork's orientation, for the clauses under the level-0 assignment.
  const double t0 = cpuTime();
  const int n = nVars();
  encAuxLo = n;  // C18, step 6: the auxiliary variables are n, n + 1, ... (encNewAux)
  // C18, step 7c (15 Nov; the user: "1. Simplify the formula for unit propagation, pure literals, unit
  // clause domination. 2. Generate constraints and decide what to encode and how to encode it. 3.
  // Simplify the formula again"). Rounds until nothing changes: the hard and soft clauses under the
  // level-0 assignment; every free variable's constraint (Lemma 2.4'); an escape whose rest R the hard
  // clauses refute by unit propagation (every literal of R false gives a conflict) can never hold and is
  // left out, and a refuted binary escape (-l v r) gives the unit r, which follows from the hard clauses;
  // the literals of the fixed kind (a negative bound and no escape left: pure literals, dominating unit
  // clauses) and those units are set at level 0 and propagated, and the next round starts from the
  // reduced formula. Each round keeps an optimum of its formula (Lemma 3.1: its canonical optimum
  // satisfies all its constraints, and every model satisfies the units that follow from the hard
  // clauses), hence an optimum of the instance. The last round sets no unit; its constraints are written.
  std::vector<std::vector<Lit>> H, S;
  std::vector<std::vector<int>> hocc, socc;
  std::vector<int> d1, d2;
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
  // C18, step 7c: does unit propagation over the hard clauses refute "every literal of h but notPref
  // false"? MaxCDCL's propagation at level 0 with its undo, as its elimination probes clauses
  // (crossResolvents): no soft literal exists yet and the soft clauses are not watched.
  auto refuted = [&](const std::vector<Lit>& h, Lit notPref) -> bool {
    // C39, step 1: not in the dormant mode. The test propagates at level 0, and although it undoes the
    // assignments, the propagation reorders MaxCDCL's watch lists, so its search would no longer be
    // MaxCDCL's. An escape that this test would refute stays in the constraint: it can never hold, so
    // the constraint is the same, only longer.
    if (encDormant()) return false;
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

  std::vector<EncC> cs;    // the constraints of the round (EncC, above)
  std::vector<EncC> ns;    // C33: the non-strict constraints of the round (-acdc-nonstrict)
  std::vector<Lit> units;  // C18, step 7c: the fixed literals are set during the rounds; empty here
  std::string dumpLines;   // the last round's constraint lines for -acdc-encode-dump
  char line[128];
  for (;;) {
    encRounds++;
    H.clear();
    S.clear();
    for (int i = 0; i < clauses.size(); i++)
      if (reduced(ca[clauses[i]])) H.push_back(tmp);
    for (int i = 0; i < softClauses.size(); i++)
      if (reduced(ca[softClauses[i]])) S.push_back(tmp);
    hocc.assign(2 * (size_t)n, std::vector<int>());
    socc.assign(2 * (size_t)n, std::vector<int>());
    for (size_t i = 0; i < H.size(); i++)
      for (Lit l : H[i]) hocc[toInt(l)].push_back((int)i);
    for (size_t i = 0; i < S.size(); i++)
      for (Lit l : S[i]) socc[toInt(l)].push_back((int)i);
    d1.assign(2 * (size_t)n, 0);
    d2.assign(2 * (size_t)n, 0);
    for (auto& s : S) {
      if (s.size() == 1) d1[toInt(s[0])]++;
      // C43 (21 Nov): every soft clause of two or more literals counts in d2, so that the orientation below
      // compares the two literals' bounds d(-l) - d1(l) - 1 over all soft clauses; MaxACDC's rule until then
      // (made for Max-Cut and Max 2-SAT) counted the binary ones only, so a variable in longer soft clauses
      // alone tied and took its positive literal (-acdc-orient-short keeps that rule)
      if (s.size() == 2 || (s.size() > 2 && !encOrientShort))
        for (Lit l : s) d2[toInt(l)]++;
    }
    cs.clear();
    ns.clear();  // C33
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
      Lit x = mkLit(v);
      // the bound of l is d(-l) - d1(l) - 1, so l = x has the smaller (or equal) bound exactly when g >= 0
      int g = d2[toInt(x)] - d2[toInt(~x)] + 2 * (d1[toInt(x)] - d1[toInt(~x)]);
      const Lit pl = g >= 0 ? x : ~x;  // the preferred literal l_v
      // C33 (19 Nov): pass 0 builds Lemma 2.4''s constraint of l_v (strict: the bound d(-l) - d1(l) - 1).
      // With -acdc-nonstrict, pass 1 builds the non-strict constraint of -l_v by the same construction with
      // the bound one higher: on the branch l_v = 1, setting v to -l_v must not satisfy strictly more soft
      // clauses (notes/c33_design.md). A `continue` below ends the pass, not the variable.
      for (int pass = 0; pass < (encNs ? 2 : 1); pass++) {
        const bool nonstrict = pass == 1;
        const char* tag = nonstrict ? "ns" : "var";
        EncC c;
        c.pref = nonstrict ? ~pl : pl;
        c.ns = nonstrict;
        int d1pos = 0, dneg = 0;
        std::map<int, int> w;  // literal index -> weight of the one-literal term
        for (int i : socc[toInt(c.pref)]) {
          const std::vector<Lit>& s = S[i];
          if (s.size() == 1)
            d1pos++;
          else if (s.size() == 2)
            w[toInt(~(s[0] == c.pref ? s[1] : s[0]))]++;  // [D = 0] for D = (u) is the literal -u
          else
            c.conj.push_back(i);  // C46: D = S[i] without pref
        }
        for (int i : socc[toInt(~c.pref)]) {
          const std::vector<Lit>& s = S[i];
          dneg++;
          if (s.size() == 2)
            w[toInt(s[0] == ~c.pref ? s[1] : s[0])]++;  // [E = 1] for E = (e) is the literal e
          else if (s.size() > 2)
            c.disj.push_back(i);  // C46: E = S[i] without -pref
        }
        int bound = dneg - d1pos - (nonstrict ? 0 : 1);  // C33: the non-strict bound is one higher
        for (auto& kv : w) {  // u and -u: one of the two always counts, so the pair lowers the bound by 1
          if (kv.first & 1) continue;
          auto it = w.find(kv.first ^ 1);
          if (it == w.end()) continue;
          int m = std::min(kv.second, it->second);
          kv.second -= m;
          it->second -= m;
          bound -= m;
        }
        for (auto& kv : w)
          if (kv.second > 0) c.lits.push_back(std::make_pair(toLit(kv.first), kv.second));
        c.bound = bound;
        c.esc = hocc[toInt(~c.pref)];
        long total = (long)c.conj.size() + (long)c.disj.size();
        for (auto& t : c.lits) total += t.second;
        if (bound >= 0 && total <= bound) {  // it can never cut
          (nonstrict ? encNsVoid : encVoidCount)++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc %s %d void_count\n", tag, v + 1);
            dumpLines += line;
          }
          continue;
        }
        // C18, step 7c: the escapes that unit propagation refutes are left out
        if (!c.esc.empty()) {
          size_t j = 0;
          for (size_t q = 0; q < c.esc.size(); q++) {
            const int i = c.esc[q];
            if (!encDormant()) encEscTests++;  // C39: no test in the dormant mode (refuted)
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
          snprintf(line, sizeof line, "c acdc-enc %s %d %s pref %d bound %d\n", tag, v + 1, kind, dimacs(c.pref),
                   bound);
          dumpLines += line;
        }
        (nonstrict ? ns : cs).push_back(std::move(c));  // C46: moved, not copied
      }
    }
    if (encDormant()) {  // C39, step 1: no literal is set at level 0; the round's units stay dormant
      encEscDead = deadRound;
      encDormUnits.insert(encDormUnits.end(), fix.begin(), fix.end());
      encTrialFix = fix;  // C39, step 2: for the conflict check
      break;
    }
    if (fix.empty()) {  // the last round: its constraints are written
      encEscDead = deadRound;
      break;
    }
    bool enq = false;
    for (Lit u : fix) {
      if (value(u) == l_True) continue;
      assert(value(u) == l_Undef && "C18: a unit of encInit is false at level 0");
      if (value(u) == l_Undef) {
        uncheckedEnqueue(u);
        enq = true;
      }
    }
    if (enq) {
      CRef confl = propagate();
      assert(confl == CRef_Undef);
      (void)confl;
      softConflictFlag = false;
    }
  }
  if (encDump) {  // the formula the constraints are computed from (tools/analysis/c18_encode_test.py)
    printf("c acdc-enc vars %d\n", n);
    printf("c acdc-enc level0");
    for (Var v = 0; v < n; v++)
      if (value(v) != l_Undef) printf(" %d", value(v) == l_True ? v + 1 : -(v + 1));
    printf(" 0\n");
    for (int k = 0; k < 2; k++)
      for (auto& c : k ? S : H) {
        printf("c acdc-enc %s", k ? "soft" : "hard");
        for (Lit l : c) printf(" %d", dimacs(l));
        printf(" 0\n");
      }
    fputs(dumpLines.c_str(), stdout);
  }
  encFormulaHard = H.size();  // C20
  encFormulaSoft = S.size();
  std::vector<int> dummyLens;  // C20 (debug, -acdc-dummy-long): the lengths of the gated-out one-clause constraints
  if (encBudget > 0 || encMaxDelay >= 0)  // C20, steps 3 and 4: the delay gate, then the budget
    encSelect(cs, H, S, n, dummyLens, encBudget, false);
  if (encNs) {  // C33: the non-strict constraints, by the same gate and order, within a budget of their own
    encNsBuilt = ns.size();
    std::vector<int> none;  // -acdc-dummy-long applies to Lemma 2.4''s constraints only
    if (encNsBudget > 0 || encMaxDelay >= 0) encSelect(ns, H, S, n, none, encNsBudget, true);
    encNsKept = ns.size();
    // written as the others: the record's literal satisfies it (C46: moved, not copied)
    cs.insert(cs.end(), std::make_move_iterator(ns.begin()), std::make_move_iterator(ns.end()));
    std::vector<EncC>().swap(ns);
  }
  if (encDormant()) {  // C39, step 2: the definitions of the dormant constraints, for the conflict check
    for (const EncC& c : cs) {
      EncT t;
      t.pref = c.pref;
      t.bound = c.bound;
      t.lits = c.lits;
      for (int i : c.conj) {  // C46: the terms' literals from S, as EncC held them until C46
        std::vector<Lit> D;
        for (Lit l : S[i])
          if (l != c.pref) D.push_back(l);
        t.conj.push_back(D);
      }
      for (int i : c.disj) {
        std::vector<Lit> E;
        for (Lit l : S[i])
          if (l != ~c.pref) E.push_back(l);
        t.disj.push_back(E);
      }
      for (int i : c.esc) {
        std::vector<Lit> R;
        for (Lit l : H[i])
          if (l != ~c.pref) R.push_back(l);
        t.esc.push_back(R);
      }
      encTrialCons.push_back(std::move(t));
    }
    for (Lit u : encTrialFix) encTrialCons.push_back(EncT{u, -1, {}, {}, {}, {}});
    trialConsBroken.assign(encTrialCons.size(), 0);
    trialSaved.assign(64, 0);
  }
  encBuffering = true;  // C18, step 7b: the clauses go to a buffer until encInline and encFlush

  // The escapes from hard clauses of three or more literals: "every literal of the clause but -l
  // false", one auxiliary literal per pair, or through prefix and suffix chains shared by the
  // clause, whichever is smaller for that clause (c18_sizes.py, chain_cost).
  std::vector<std::vector<Lit>> escLit(H.size());
  {
    std::vector<std::vector<int>> pos(H.size());
    std::vector<std::vector<int>> ownerAt(H.size());  // C20: the constraint of each escape position (C21: -acdc-use)
    for (auto& c : cs)
      for (int i : c.esc)
        if (H[i].size() >= 3) {
          const int p = (int)(std::find(H[i].begin(), H[i].end(), ~c.pref) - H[i].begin());
          pos[i].push_back(p);
          if (useOn) {
            if (ownerAt[i].empty()) ownerAt[i].assign(H[i].size(), -1);
            ownerAt[i][p] = (int)(&c - &cs[0]);  // the index of c's record in encCons, below
          }
        }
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
          if (useOn) encCurOwner = ownerAt[i][p];  // C20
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
        encCurOwner = -1;  // C20: the chains are shared by the clause's escapes
        std::vector<Lit> Pre(m, lit_Undef), Suf(m, lit_Undef);
        Pre[0] = h[0];  // Pre[j]: some of h[0..j] true (upward); Suf[j]: some of h[j..m-1] true
        for (int j = 1; j < hi; j++) {
          Pre[j] = encNewAux(false, 'c');  // chain: upward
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
          Suf[j] = encNewAux(false, 'c');  // chain: upward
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
          if (useOn) encCurOwner = ownerAt[i][p];  // C20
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

  // The generalized totalizer over (literal, weight) inputs, cut at K = b + 1, upward clauses only,
  // the root reduced to its output K (c18_sizes.py, gte_build): the auxiliary variables are created
  // and the clauses written, and the root's output is returned. C21 (17 Nov): encGteNode counts the
  // same clauses and variables for encChooseForm (until then this lambda also counted, with a flag
  // write = false); the two must stay mirror images.
  std::function<Lit(const std::vector<std::pair<Lit, int>>&, int)> gte =
      [&](const std::vector<std::pair<Lit, int>>& in, int b) -> Lit {
    const int K = b + 1;
    std::function<std::map<int, Lit>(int, int, bool)> node = [&](int lo, int hi,
                                                                 bool root) -> std::map<int, Lit> {
      std::map<int, Lit> out;
      if (hi - lo == 1) {
        out[std::min(in[lo].second, K)] = in[lo].first;
        return out;
      }
      int mid = (lo + hi) / 2;
      std::map<int, Lit> A = node(lo, mid, false), C = node(mid, hi, false);
      std::vector<std::pair<int, Lit>> av(1, std::make_pair(0, lit_Undef)), cv(av);
      for (auto& kv : A) av.push_back(kv);
      for (auto& kv : C) cv.push_back(kv);
      for (auto& a : av)
        for (auto& c : cv) {
          if (a.first == 0 && c.first == 0) continue;
          int val = std::min(a.first + c.first, K);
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
    std::map<int, Lit> root = node(0, (int)in.size(), true);
    auto it = root.find(K);
    return it == root.end() ? lit_Undef : it->second;
  };

  // The constraints: a guard G = (l, escapes); then the one clause G, or a counting form with G.
  for (auto& c : cs) {
    if (useOn) {  // C20: the clauses written below belong to this constraint (C21: a record for -acdc-use only)
      encCurOwner = (int)encCons.size();
      encCons.push_back(EncCon{c.pref, c.bound, 0, 0, -1, (int)c.esc.size(), c.ns});
    }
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
      vec<Lit> ps;
      G.copyTo(ps);
      encAddClause(ps);
      continue;
    }
    encCounting++;
    std::vector<std::pair<Lit, int>> in(c.lits.begin(), c.lits.end());
    for (int i : c.conj) {  // t, true once every literal of D is false (C46: D = S[i] without pref)
      Lit t = encNewAux(false, 't');  // term: upward
      encTermAux++;
      vec<Lit> ps;
      ps.push(t);
      for (Lit d : S[i])
        if (d != c.pref) ps.push(d);
      encAddClause(ps);
      in.push_back(std::make_pair(t, 1));
    }
    for (int i : c.disj) {  // t, true once a literal of E is true (C46: E = S[i] without -pref)
      Lit t = encNewAux(false, 't');  // term: upward
      encTermAux++;
      for (Lit e : S[i]) {
        if (e == ~c.pref) continue;
        vec<Lit> ps;
        ps.push(~e);
        ps.push(t);
        encAddClause(ps);
      }
      in.push_back(std::make_pair(t, 1));
    }
    int gd = 0;
    for (auto& t : in) gd = encGcd(gd, t.second);
    for (auto& t : in) t.second /= gd;
    const int b = c.bound / gd;
    std::stable_sort(in.begin(), in.end(), [](const std::pair<Lit, int>& a, const std::pair<Lit, int>& q) {
      return a.second > q.second;
    });
    std::vector<int> wd;
    for (auto& t : in) wd.push_back(t.second);
    const long nIn = (long)in.size();
    const int form = encChooseForm(wd, b).form;  // 0 plain, 1 sequential counter, 2 totalizer
    if (useOn) {  // C20
      EncCon& k = encCons[encCurOwner];
      k.bound = b;
      k.nTerms = (int)nIn;
      k.weight = 0;
      for (int w : wd) k.weight += w;
      k.form = form;
    }
    if (form == 0) {
      encFormPlain++;
      std::vector<long> suffix(nIn + 1, 0);
      for (long i = nIn - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + wd[i];
      std::vector<int> chosen;
      std::vector<std::vector<int>> sets;
      uint64_t count = 0;
      encCovers(wd, suffix, b, 0, 0, chosen, sets, count, PLAIN_CAP);
      for (auto& set : sets) {
        vec<Lit> ps;
        G.copyTo(ps);
        for (int j : set) ps.push(~in[j].first);
        encAddClause(ps);
      }
    } else if (form == 1) {  // Sinz's sequential counter; its overflow clauses carry the guard
      encFormSeq++;
      const int k = b;
      std::vector<std::vector<Lit>> s(nIn - 1, std::vector<Lit>(k + 1, lit_Undef));
      for (long i = 0; i + 1 < nIn; i++)
        for (int j = 1; j <= k; j++) s[i][j] = encNewAux(false, 'k');  // counter: upward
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

  encCurOwner = -1;  // C20
  if (encDummyLong && !dummyLens.empty())  // C20 (debug): inert clauses in place of the gated-out constraints
    encWriteDummies(H, S, n, dummyLens);
  // C18, step 7b (15 Nov): the auxiliary variables that MaxCDCL's elimination would remove are
  // written out (encInline); the others become solver variables and the clauses go to MaxCDCL
  // (encFlush). MaxCDCL's ratio of clauses to variables counts each soft clause of two or more
  // literals as a clause and a soft literal.
  encBuffering = false;
  {
    uint64_t softLong = 0;
    for (auto& c : S) softLong += c.size() >= 2;
    encInline((uint64_t)H.size() + softLong, (uint64_t)n + softLong);
  }
  encFlush();

  // The units at level 0, propagated at once, as simplifyOriginalClauses propagates the units it
  // finds: the fixed preferred literals and the unit clauses of the encodings. The optimal assignment
  // of Lemma 3.1 satisfies them, the encodings and the hard clauses, so there is no conflict. The soft
  // conflict that propagate() may report here is MaxCDCL's test of the bound, UB, which still holds the
  // parser's total weight: it fires when there is no soft clause (UB = 0), means nothing before the
  // soft literals exist, and is cleared.
  units.insert(units.end(), encPendingUnits.begin(), encPendingUnits.end());
  std::vector<Lit>().swap(encPendingUnits);  // C21 (the review's Q4.9): consumed, not read again
  assert(!encDormant() || units.empty());  // C39: dormant units go to encDormUnits, nothing is set here
  bool enq = false;
  for (Lit u : units) {
    if (value(u) == l_True) continue;
    assert(value(u) == l_Undef && "C18: a unit of encInit is false at level 0");
    if (value(u) == l_Undef) {
      uncheckedEnqueue(u);
      enq = true;
    }
  }
  if (enq) {
    CRef confl = propagate();
    assert(confl == CRef_Undef);
    (void)confl;
    softConflictFlag = false;
  }
  encTime = cpuTime() - t0;
  if (encDump) fflush(stdout);
}

// C20, steps 3 to 6 (16 Nov), a function of its own since C21 (17 Nov; the review's Q1.1): which
// constraints of encInit's list cs are written. The delay gate (-acdc-max-delay, -acdc-gate-hard-only)
// leaves out the constraints that need more literals set before they can act.
// The budget (-acdc-budget=<k>) takes the others in the order of -acdc-order-delay and
// -acdc-order-degree, then by estimated size and index, and keeps each one whose estimate still fits in
// k times the clauses of the formula the constraints are computed from (first fit: one that does not fit
// is skipped); without the budget, the gate alone decides. The formula: the hard clauses H and nSoft
// soft clauses over n variables. cs keeps the selected constraints in their original order; dummyLens
// receives the length of each one-clause constraint the gate leaves out (-acdc-dummy-long). C33 (19 Nov):
// budget is -acdc-budget for Lemma 2.4''s constraints and -acdc-nonstrict-budget for the non-strict ones
// (ns: their counters, and no dummies); the two lists are selected apart.
void Solver::encSelect(std::vector<EncC>& cs, const std::vector<std::vector<Lit>>& H,
                       const std::vector<std::vector<Lit>>& S, int n, std::vector<int>& dummyLens, double budget,
                       bool ns) {
  const size_t nSoft = S.size();  // C46: S itself, since the long terms are indices into it
  // The estimated size of a constraint's encoding: one clause, or the form encChooseForm chooses, as
  // the writer in encInit does; plus the terms' variables and clauses, and the long escapes as pairs.
  auto estimate = [&](const EncC& c) -> uint64_t {
    uint64_t esc = 0;
    for (int i : c.esc)
      if (H[i].size() >= 3) esc += H[i].size();  // as a pair: one variable and m - 1 clauses
    if (c.bound < 0) return 1 + esc;
    uint64_t terms = 0;
    std::vector<int> w;
    for (auto& t : c.lits) w.push_back(t.second);
    for (size_t k = 0; k < c.conj.size(); k++) {
      terms += 2;  // a variable and its clause
      w.push_back(1);
    }
    for (int i : c.disj) {
      terms += 1 + (S[i].size() - 1);  // a variable and one clause per literal of E (C46: S[i] without -pref)
      w.push_back(1);
    }
    int gd = 0;
    for (int x : w) gd = encGcd(gd, x);
    for (int& x : w) x /= gd;
    const int b = c.bound / gd;
    std::stable_sort(w.begin(), w.end(), [](int a, int q) { return a > q; });
    return encChooseForm(w, b).size + terms + esc;
  };
  auto delay = [&](const EncC& c) -> int {  // the literals to set before c can act
    if (c.bound < 0) return (int)c.esc.size();
    int gd = 0;
    for (auto& t : c.lits) gd = encGcd(gd, t.second);
    if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
    return c.bound / gd + 1 + (int)c.esc.size();
  };
  encDelayBound = encMaxDelay;  // C21: -acdc-delay-log, which could raise it to floor(log2 n), was removed
  const bool gateOn = !(encGateHardOnly && H.empty());  // C20, step 6: without hard clauses, no gate
  if (!gateOn) encDelayBound = -1;
  std::vector<double> hdeg;  // C20, step 5: the weighted degree of each variable in the short hard clauses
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
    // C46 (22 Nov): with every degree 0 the mean is 0 (the loops below only add zeros: about 10^9 additions on
    // set covering, the C44 audit), so the key is 0 as before
    if (!hdegAny) return 0;
    double s = 0;
    int k = 0;
    auto add = [&](Lit l) {
      s += hdeg[var(l)];
      k++;
    };
    add(c.pref);
    for (auto& t : c.lits) add(t.first);
    for (int i : c.conj)  // C46: D = S[i] without pref, in S's order as before
      for (Lit l : S[i])
        if (l != c.pref) add(l);
    for (int i : c.disj)  // E = S[i] without -pref
      for (Lit l : S[i])
        if (l != ~c.pref) add(l);
    const int64_t v = (int64_t)llround(1000.0 * s / k);
    return encOrderDegree > 0 ? -v : v;
  };
  const double cap = budget * (double)(H.size() + nSoft);
  std::vector<std::tuple<int64_t, int64_t, uint64_t, size_t>> order;  // (delay, degree, size, index)
  std::vector<uint64_t> est(cs.size(), 0);
  std::vector<char> keep(cs.size(), 0);
  for (size_t i = 0; i < cs.size(); i++) {
    const int d = delay(cs[i]);
    if (encDelayBound >= 0 && d > encDelayBound) {
      (ns ? encNsGateDropped : encGateDropped)++;
      if (encDummyLong && !ns && cs[i].bound < 0) dummyLens.push_back(1 + (int)cs[i].esc.size());
      continue;
    }
    est[i] = estimate(cs[i]);  // C21: only for the constraints the gate keeps; it has no side effects
    order.push_back(std::make_tuple(encOrderDelay && gateOn ? (int64_t)d : (int64_t)0, degreeKey(cs[i]), est[i], i));
  }
  std::sort(order.begin(), order.end());
  uint64_t used = 0;
  for (auto& o : order) {
    const size_t i = std::get<3>(o);
    if (budget > 0 && (double)(used + est[i]) > cap) {
      (ns ? encNsDropped : encBudgetDropped)++;
      continue;  // first fit: try the next one (in an order by size alone, none of the later ones fits)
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

// C20 (16 Nov; debug, -acdc-dummy-long), a function of its own since C21 (17 Nov; the review's Q1.1):
// in place of each one-clause constraint the delay gate left out (its length in dummyLens), an inert
// clause of the same length, into encInit's buffer with no constraint as owner: a hard clause of H plus
// random literals over other unassigned variables, or, with -acdc-dummy-model, random literals over
// distinct unassigned variables, the first one true in that solution (core/Solver.h). S: the soft
// clauses (their unit clauses give the polarities); n: the variables of the formula.
void Solver::encWriteDummies(const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S, int n,
                             const std::vector<int>& dummyLens) {
  uint64_t rng = 12345;
  auto next = [&]() -> uint32_t {
    rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t)(rng >> 33);
  };
  std::vector<size_t> hpool;
  for (size_t i = 0; i < H.size(); i++)
    if (H[i].size() >= 2) hpool.push_back(i);
  std::vector<char> used(n, 0);
  std::vector<char> model;  // -acdc-dummy-model: the values of an optimal solution ('0'/'1' per variable)
  if (!encDummyModel.empty()) {
    FILE* mf = fopen(encDummyModel.c_str(), "r");
    if (mf == NULL) {
      printf("c acdc-dummy-model: cannot read %s\n", encDummyModel.c_str());
      exit(1);
    }
    char buf[4096];
    while (fgets(buf, sizeof buf, mf))
      if (buf[0] == 'v')
        for (char* q = buf + 1; *q; q++)
          if (*q == '0' || *q == '1') model.push_back(*q);
    fclose(mf);
    if ((int)model.size() < n) {
      printf("c acdc-dummy-model: %zu values for %d variables\n", model.size(), n);
      exit(1);
    }
  }
  std::vector<int> softSign(n, -1);  // the sign of each variable's unit soft clause, -1 if none
  for (auto& s : S)
    if (s.size() == 1) softSign[var(s[0])] = sign(s[0]) ? 1 : 0;
  for (size_t k = 0; k < dummyLens.size() && (!hpool.empty() || !model.empty()); k++) {
    vec<Lit> ps;
    if (model.empty()) {
      const std::vector<Lit>& h = H[hpool[next() % hpool.size()]];
      for (Lit l : h) {
        ps.push(l);
        used[var(l)] = 1;
      }
    }
    // with a model: each variable in the polarity of its unit soft clause (as the gated-out one-clause
    // constraints have), random otherwise; the first variable is one whose literal is true in the solution
    auto lit = [&](Var v) { return softSign[v] >= 0 ? mkLit(v, softSign[v]) : mkLit(v, next() & 1); };
    for (int guard = 0; ps.size() < dummyLens[k] && guard < 100000; guard++) {
      const Var v = (Var)(next() % (uint32_t)n);
      if (used[v] || value(v) != l_Undef) continue;
      const Lit l = model.empty() ? mkLit(v, next() & 1) : lit(v);
      if (!model.empty() && ps.size() == 0 && (model[v] == '1') == sign(l)) continue;  // the first: true in it
      used[v] = 1;
      ps.push(l);
    }
    for (int j = 0; j < ps.size(); j++) used[var(ps[j])] = 0;
    encAddClause(ps);
    encDummies++;
  }
}

void Solver::trialConflict() {
  // C39, step 2: called at every conflict of the trial, at the conflict's level, before the backtrack.
  if (trialOver) return;
  if ((conflicts & 255) == 0 && cpuTime() >= encTrial) {
    trialOver = true;
    trialEnd = cpuTime();
    trialPrint();
    return;
  }
  const int level0 = decisionLevel();
  int bestLevel = INT32_MAX;  // the earliest level at which a broken constraint became certain
  // A variable MaxCDCL has replaced by an equivalent literal is read through that literal (rpr, followed to
  // its end): MaxCDCL no longer assigns it, so read directly its terms would never count.
  auto rep = [&](Lit l) {
    for (int step = 0; step < 64 && rpr[toInt(l)] != lit_Undef && rpr[toInt(l)] != l; step++) l = rpr[toInt(l)];
    return l;
  };
  auto value = [&](Lit l) { return Solver::value(rep(l)); };
  auto level = [&](Var v) { return Solver::level(var(rep(mkLit(v)))); };
  std::vector<std::pair<int, int>> tl;  // (level, weight) of the true terms of a broken constraint
  for (size_t k = 0; k < encTrialCons.size(); k++) {
    const EncT& t = encTrialCons[k];
    trialReads++;
    if (value(t.pref) != l_False) continue;
    int lv = level(var(t.pref));
    bool open = false;
    for (const auto& R : t.esc) {  // an escape is false for sure once a literal of R is true
      int first = INT32_MAX;
      for (Lit l : R) {
        trialReads++;
        if (value(l) == l_True) first = std::min(first, level(var(l)));
      }
      if (first == INT32_MAX) {
        open = true;
        break;
      }
      lv = std::max(lv, first);
    }
    if (open) continue;
    long sum = 0;
    tl.clear();
    for (const auto& p : t.lits) {
      trialReads++;
      if (value(p.first) == l_True) {
        sum += p.second;
        tl.push_back(std::make_pair(level(var(p.first)), p.second));
      }
    }
    for (const auto& D : t.conj) {  // [D = 0]: every literal false, certain at the last one's level
      int last = 0;
      bool all = true;
      for (Lit l : D) {
        trialReads++;
        if (value(l) != l_False) {
          all = false;
          break;
        }
        last = std::max(last, level(var(l)));
      }
      if (all) {
        sum++;
        tl.push_back(std::make_pair(last, 1));
      }
    }
    for (const auto& E : t.disj) {  // [E = 1]: a literal true, certain at the first one's level
      int first = INT32_MAX;
      for (Lit l : E) {
        trialReads++;
        if (value(l) == l_True) first = std::min(first, level(var(l)));
      }
      if (first != INT32_MAX) {
        sum++;
        tl.push_back(std::make_pair(first, 1));
      }
    }
    if (sum <= t.bound) continue;
    trialConsBroken[k]++;
    // the level at which the weight of the true terms first passed the bound: the earliest terms first
    std::sort(tl.begin(), tl.end());
    long acc = 0;
    int termLevel = 0;
    for (const auto& p : tl) {
      acc += p.second;
      termLevel = p.first;
      if (acc > t.bound) break;
    }
    if (t.bound < 0) termLevel = 0;
    bestLevel = std::min(bestLevel, std::max(lv, termLevel));
  }
  const bool broken = bestLevel != INT32_MAX;
  trialConfl++;
  trialBroken += broken;
  if (broken) trialSaved[std::min(63, std::max(0, level0 - bestLevel))]++;
  if (!feasible) {  // the opening: in it the cap only grows, and it grows when a cap fails
    if (UB != trialCapUB) {
      if (trialCapUB >= 0) {
        trialFailedConfl += trialCapConfl;
        trialFailedBroken += trialCapBroken;
      }
      trialCapConfl = trialCapBroken = 0;
      trialCapUB = UB;
    }
    trialCapConfl++;
    trialCapBroken += broken;
  } else {  // after the opening: the stretch under the current upper bound
    if (trialCapUB >= 0) {  // the opening's last cap: it failed if it lies at or below the largest failed cap
      if (trialCapUB <= (int64_t)infeasibleUB) {  // (the first solution can come before any conflict
        trialFailedConfl += trialCapConfl;        // under the cap that succeeds)
        trialFailedBroken += trialCapBroken;
      }
      trialCapConfl = trialCapBroken = 0;
      trialCapUB = -1;
    }
    if (UB != trialSegUB) {
      trialSegConfl = trialSegBroken = 0;
      trialSegUB = UB;
    }
    trialSegConfl++;
    trialSegBroken += broken;
  }
}

void Solver::trialProbeStart() {
  // C39, step 3: called in search() after the propagation, without conflict, just before the lookahead.
  if (trialOver || encTrialProbes <= 0 || trialPending) return;
  const double now = cpuTime();
  if (now < trialNextProbe) return;
  trialNextProbe = now + encTrial / encTrialProbes;
  // with the dormant clauses; the control only with -acdc-trial-control (it matched MaxCDCL's own lookahead
  // on every counted probe of the checks, so by default it is left out and the probes cost half)
  const int codes[2] = {trialFork(true), encTrialControl ? trialFork(false) : 0};
  for (int m = 0; m < 2; m++) trialProbeFailM[m] += codes[m] < 0;
  if (codes[0] < 0 || codes[1] < 0) {
    trialProbeFail++;
    return;
  }
  trialPendCodes[0] = codes[0];
  trialPendCodes[1] = codes[1];
  trialPendLK = LOOKAHEAD;
  trialPending = true;
}

void Solver::trialProbeEnd(bool open) {
  // C39, step 3: after the lookahead; open: no conflict, the node stays open.
  if (!trialPending) return;
  trialPending = false;
  if (!open || LOOKAHEAD == trialPendLK) {
    trialProbeSkip++;
    return;
  }
  const int* codes = trialPendCodes;
  trialBacktrack(decisionLevel());  // C39, step 3b: a subtree that ended unseen ends here
  trialRecs.push_back(TrialRec{decisionLevel(), conflicts, codes[0] == 0 ? 4 : codes[0], !feasible, UB, -1});
  trialOpenRecs.push_back((int)trialRecs.size() - 1);
  if (!feasible) {  // the stretches as in trialConflict
    if (UB != trialPCapUB) {
      if (trialPCapUB >= 0)
        for (int m = 0; m < 2; m++)
          for (int i = 0; i < TK; i++) trialPFailed[m][i] += trialPCap[m][i];
      for (int m = 0; m < 2; m++)
        for (int i = 0; i < TK; i++) trialPCap[m][i] = 0;
      trialPCapUB = UB;
    }
  } else {
    if (trialPCapUB >= 0) {
      if (trialPCapUB <= (int64_t)infeasibleUB)
        for (int m = 0; m < 2; m++)
          for (int i = 0; i < TK; i++) trialPFailed[m][i] += trialPCap[m][i];
      for (int m = 0; m < 2; m++)
        for (int i = 0; i < TK; i++) trialPCap[m][i] = 0;
      trialPCapUB = -1;
    }
    if (UB != trialPSegUB) {
      for (int m = 0; m < 2; m++)
        for (int i = 0; i < TK; i++) trialPSeg[m][i] = 0;
      trialPSegUB = UB;
    }
  }
  for (int m = 0; m < (encTrialControl ? 2 : 1); m++) {
    const int k = codes[m] == 0 ? 4 : codes[m];
    uint64_t* s = feasible ? trialPSeg[m] : trialPCap[m];
    trialPAll[m][0]++;
    trialPAll[m][k]++;
    s[0]++;
    s[k]++;
  }
}

void Solver::trialBacktrack(int level) {
  // C39, step 3b: MaxCDCL backtracks to level; every probed node above it has finished its subtree.
  while (!trialOpenRecs.empty() && trialRecs[trialOpenRecs.back()].level > level) {
    TrialRec& r = trialRecs[trialOpenRecs.back()];
    r.size = (int64_t)(conflicts - r.c0);
    trialOpenRecs.pop_back();
  }
}

int Solver::trialFork(bool attach) {
  fflush(stdout);  // the copy ends with _exit and writes nothing, but its buffer must not repeat ours
  const pid_t pid = fork();
  if (pid < 0) return -1;
  if (pid == 0) _exit(trialChild(attach));
  int status = 0;
  if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) > 3) return -1;
  return WEXITSTATUS(status);
}

int Solver::trialChild(bool attach) {
  // C39, step 3: the copy, at the node. The dormant clauses get solver variables for their auxiliary
  // numbers (encAuxLo + k), after every variable of the copy; a clause true at the node is left out, since
  // the copy only adds assignments; a false one means a constraint is broken here; a unit one propagates.
  if (!attach) {  // the control: the same lookahead at the same node, without the dormant clauses
    nbLKsuccess = LOOKAHEAD;
    return lookahead() ? 0 : 3;
  }
  const Var base = nVars();
  for (int k = 0; k < (int)encAuxNeg.size(); k++) newVar(encAuxNeg[k] != 0, false);
  // An original variable that MaxCDCL has replaced by an equivalent literal stands for that literal (rpr,
  // followed to its end); a clause or unit with a variable MaxCDCL has eliminated is left out (any subset
  // of the constraints is safe). Without this, a copy could assign a variable that MaxCDCL no longer keeps.
  bool gone = false;
  auto map = [&](Lit l) {
    if (var(l) >= encAuxLo) return mkLit(base + (var(l) - encAuxLo), sign(l));
    for (int step = 0; step < 64 && rpr[toInt(l)] != lit_Undef && rpr[toInt(l)] != l; step++) l = rpr[toInt(l)];
    if (isEliminated(var(l))) gone = true;
    return l;
  };
  // A unit with no clause goes on a decision level of its own, so that MaxCDCL's conflict analysis in the
  // lookahead sees it as a decision; a literal a dormant clause implies goes on the current level (on the
  // lowest level its clause allows, the analysis met it out of the trail's order and stopped at its asserts).
  for (Lit u0 : encDormUnits) {
    gone = false;
    const Lit u = map(u0);
    if (gone) continue;
    if (value(u) == l_False) return 1;
    if (value(u) == l_Undef) {
      newDecisionLevel();
      uncheckedEnqueue(u, decisionLevel());
    }
  }
  vec<Lit> ps;
  for (const auto& c : encDormClauses) {
    ps.clear();
    bool sat = false;
    gone = false;
    for (Lit l0 : c) {
      const Lit l = map(l0);
      if (value(l) == l_True) {
        sat = true;
        break;
      }
      ps.push(l);
    }
    if (sat || gone) continue;
    sort(ps);  // a replaced variable can repeat a literal or meet its negation
    int w = 0;
    bool taut = false;
    for (int i = 0; i < ps.size(); i++) {
      if (w > 0 && ps[i] == ps[w - 1]) continue;
      if (w > 0 && ps[i] == ~ps[w - 1]) {
        taut = true;
        break;
      }
      ps[w++] = ps[i];
    }
    if (taut) continue;
    ps.shrink(ps.size() - w);
    int j = 0;  // the open literals first
    for (int i = 0; i < ps.size(); i++)
      if (value(ps[i]) == l_Undef) std::swap(ps[i], ps[j++]);
    if (j == 0) return 1;
    CRef cr = ca.alloc(ps, false);
    attachClause(cr);
    if (j == 1) uncheckedEnqueue(ps[0], decisionLevel(), cr);
  }
  softConflictFlag = false;
  CRef confl = lPropagate();
  if (confl != CRef_Undef || softConflictFlag) return 2;
  nbLKsuccess = LOOKAHEAD;  // makes lookahead_ run (its gate always runs it then)
  return lookahead() ? 0 : 3;
}

void Solver::trialPrint() {
  if (trialPrinted) return;
  trialPrinted = true;
  // the opening's pending cap: failed if it lies at or below the largest failed cap, else still open; the
  // cap that ended in the first solution did not fail, and its counts stay out (cleared in trialConflict)
  uint64_t openC = 0, openB = 0;
  const int64_t openUB = (!feasible && trialCapUB > (int64_t)infeasibleUB) ? trialCapUB : -1;
  if (trialCapUB >= 0) {
    if (trialCapUB <= (int64_t)infeasibleUB) {
      trialFailedConfl += trialCapConfl;
      trialFailedBroken += trialCapBroken;
    } else if (!feasible) {
      openC = trialCapConfl;
      openB = trialCapBroken;
    }
    trialCapConfl = trialCapBroken = 0;
  }
  uint64_t nb = 0, sumSaved = 0, consBroken = 0;
  for (size_t i = 0; i < trialSaved.size(); i++) {
    nb += trialSaved[i];
    sumSaved += i * trialSaved[i];
  }
  uint64_t half = 0, median = 0;
  for (size_t i = 0; i < trialSaved.size(); i++) {
    half += trialSaved[i];
    if (2 * half >= nb && nb > 0) {
      median = i;
      break;
    }
  }
  for (uint32_t c : trialConsBroken) consBroken += c > 0;
  // C39, step 3: the probes' pending cap, resolved as the conflicts' one
  if (trialPCapUB >= 0) {
    for (int m = 0; m < 2; m++) {
      if (trialPCapUB <= (int64_t)infeasibleUB)
        for (int i = 0; i < TK; i++) trialPFailed[m][i] += trialPCap[m][i];
      if (trialPCapUB <= (int64_t)infeasibleUB || feasible)
        for (int i = 0; i < TK; i++) trialPCap[m][i] = 0;
    }
  }
  // C39, step 3b: the probes weighed by their subtrees, by stretch: [all, closed by the constraints]
  // A probe at level 0, the root, is left out: its subtree is the whole search under the cap or the upper
  // bound (on spinglass5_4, 5 such probes weighed 21,203 conflicts, more than the run).
  uint64_t wF[2] = {0, 0}, wC[2] = {0, 0}, wS[2] = {0, 0}, unfinished = 0, roots = 0;
  for (TrialRec& r : trialRecs) {
    if (r.level == 0) {
      roots++;
      continue;
    }
    const uint64_t s = r.size >= 0 ? (uint64_t)r.size : (unfinished++, conflicts - r.c0);
    uint64_t* w = nullptr;
    if (r.opening) {
      if (r.ub <= (int64_t)infeasibleUB)
        w = wF;
      else if (!feasible)
        w = wC;
    } else if (r.ub == trialPSegUB)
      w = wS;
    if (!w) continue;
    w[0] += s;
    if (r.k != 4) w[1] += s;
  }
  struct rusage ru;
  getrusage(RUSAGE_CHILDREN, &ru);
  const double childCpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
  auto arr = [](const uint64_t* a) {
    char s[160];
    snprintf(s, sizeof s, "[%" PRIu64 ", %" PRIu64 ", %" PRIu64 ", %" PRIu64 ", %" PRIu64 "]", a[0], a[1], a[2], a[3], a[4]);
    return std::string(s);
  };
  const uint64_t bothC = trialFailedConfl + trialSegConfl, bothB = trialFailedBroken + trialSegBroken;
  printf("c acdc-trial {\"seconds\": %.1f, \"ended\": %.1f, \"over\": %d, \"conflicts\": %" PRIu64
         ", \"broken\": %" PRIu64 ", \"failed_caps_conflicts\": %" PRIu64 ", \"failed_caps_broken\": %" PRIu64
         ", \"open_cap\": %" PRId64 ", \"open_cap_conflicts\": %" PRIu64 ", \"open_cap_broken\": %" PRIu64
         ", \"last_ub\": %" PRId64 ", \"last_ub_conflicts\": %" PRIu64 ", \"last_ub_broken\": %" PRIu64
         ", \"share_both\": %.4f, \"levels_saved_mean\": %.2f, \"levels_saved_median\": %" PRIu64
         ", \"constraints\": %zu, \"constraints_broken\": %" PRIu64 ", \"reads\": %" PRIu64
         ", \"probes_aimed\": %d, \"probe_fail\": %" PRIu64 ", \"probe_fail_with\": %" PRIu64 ", \"probe_fail_control\": %" PRIu64 ", \"probe_skip\": %" PRIu64 ", \"probes\": %s, \"probes_failed_caps\": %s"
         ", \"probes_open_cap\": %s, \"probes_last_ub\": %s, \"control\": %s, \"control_failed_caps\": %s"
         ", \"control_open_cap\": %s, \"control_last_ub\": %s, \"probe_child_seconds\": %.2f"
         ", \"weight_failed_caps\": [%" PRIu64 ", %" PRIu64 "], \"weight_open_cap\": [%" PRIu64 ", %" PRIu64 "]"
         ", \"weight_last_ub\": [%" PRIu64 ", %" PRIu64 "], \"subtrees_unfinished\": %" PRIu64 ", \"root_probes\": %" PRIu64 "}\n",
         encTrial, trialOver ? trialEnd : cpuTime(), (int)trialOver, trialConfl, trialBroken, trialFailedConfl,
         trialFailedBroken, openUB, openC, openB, feasible ? trialSegUB : (int64_t)-1,
         trialSegConfl, trialSegBroken, bothC ? (double)bothB / bothC : 0.0, nb ? (double)sumSaved / nb : 0.0,
         median, encTrialCons.size(), consBroken, trialReads, encTrialProbes, trialProbeFail, trialProbeFailM[0], trialProbeFailM[1], trialProbeSkip, arr(trialPAll[0]).c_str(),
         arr(trialPFailed[0]).c_str(), arr(trialPCap[0]).c_str(), arr(trialPSeg[0]).c_str(), arr(trialPAll[1]).c_str(),
         arr(trialPFailed[1]).c_str(), arr(trialPCap[1]).c_str(), arr(trialPSeg[1]).c_str(), childCpu, wF[0], wF[1], wC[0], wC[1], wS[0], wS[1],
         unfinished, roots);
  fflush(stdout);
}

void Solver::encPrint() {
  if (encDormant()) trialPrint();  // C39, step 2: when the run ends before the trial does
  printf("c acdc-encode {\"units\": %" PRIu64 ", \"one_clause\": %" PRIu64 ", \"counting\": %" PRIu64
         ", \"void_count\": %" PRIu64 ", \"void_alo\": %" PRIu64 ", \"skip_fixed\": %" PRIu64
         ", \"skip_gone\": %" PRIu64 ", \"form_plain\": %" PRIu64 ", \"form_seq\": %" PRIu64
         ", \"form_gte\": %" PRIu64 ", \"clauses\": %" PRIu64 ", \"literals\": %" PRIu64
         ", \"aux\": %" PRIu64 ", \"esc_aux\": %" PRIu64 ", \"term_aux\": %" PRIu64
         ", \"esc_clauses_pair\": %" PRIu64 ", \"esc_clauses_chain\": %" PRIu64 ", \"unit_clauses\": %" PRIu64
         ", \"comp_decisions\": %" PRIu64 ", \"comp_conflicts\": %" PRIu64 ", \"comp_missed\": %" PRIu64
         ", \"sbsm_skipped\": %" PRIu64 ", \"elim_skipped\": %" PRIu64 ", \"inline_esc\": %" PRIu64
         ", \"inline_chain\": %" PRIu64 ", \"inline_term\": %" PRIu64 ", \"inline_counter\": %" PRIu64
         ", \"rounds\": %" PRIu64 ", \"esc_tests\": %" PRIu64 ", \"esc_dead\": %" PRIu64 ", \"esc_units\": %" PRIu64
         ", \"budget\": %.3f, \"budget_kept\": %" PRIu64 ", \"budget_dropped\": %" PRIu64 ", \"budget_used\": %" PRIu64
         ", \"max_delay\": %d, \"order_delay\": %d, \"gate_dropped\": %" PRIu64 ", \"order_degree\": %d"
         ", \"delay_bound\": %d, \"dummies\": %" PRIu64 ", \"orient_short\": %d"
         ", \"nonstrict\": %d, \"ns_budget\": %.3f, \"ns_built\": %" PRIu64 ", \"ns_void\": %" PRIu64
         ", \"ns_units\": %" PRIu64 ", \"ns_kept\": %" PRIu64 ", \"ns_dropped\": %" PRIu64 ", \"ns_used\": %" PRIu64
         ", \"ns_gate_dropped\": %" PRIu64
         ", \"trial\": %.1f, \"dormant_clauses\": %zu, \"dormant_units\": %zu"
         ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encBudget, encBudgetKept, encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay, encGateDropped,
         encOrderDegree, encDelayBound, encDummies, (int)encOrientShort, (int)encNs, encNsBudget, encNsBuilt, encNsVoid, encNsUnits,
         encNsKept, encNsDropped, encNsUsed, encNsGateDropped, encTrial, encDormClauses.size(), encDormUnits.size(),
         encTime);
  fflush(stdout);
  if (useOn) useWrite();  // C20: the uses of our clauses
}
