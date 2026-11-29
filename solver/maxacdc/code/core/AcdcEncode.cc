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
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <sys/resource.h>  // C39, step 3: the copies' CPU time
#ifdef __APPLE__  // C51 (24 Nov): encMemLine
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif
#include <sys/wait.h>
#include <unistd.h>

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

// C47 step 2 (23 Nov): a hash of a clause's literals, for the identical clauses of -acdc-dedup and for the
// clauses without auxiliary variables that -acdc-budget-measure=1 counts once.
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

bool Solver::encGone(Var v) {
  // Eliminated or substituted by MaxCDCL's simplification: the search does not
  // assign such a variable, so encInit gives it no constraint. C52: with -acdc-encode-after, also a soft
  // literal read back as its clause, which is not a variable of the problem read (its value is its clause's).
  // C53, step 2c: nor one of our auxiliary variables, which exist only when the loop runs the encoder again (a
  // constraint of its own could fix it and so switch off the clauses that define it)
  return isEliminated(v) || rpr[toInt(mkLit(v))] != lit_Undef ||
         (encAfter && (size_t)v < encReadVar.size() && encReadVar[v]) || encIsAux(v);
}

void Solver::encReadInstance() {
  // C52 (27 Nov; notes/c52_design.md, option A): after MaxCDCL's simplification, the problem its search solves:
  // the hard clauses it holds and, as soft clauses, the literals of allSoftLits. A soft literal p made for a soft
  // clause of two or more literals (createHardClausesFromLits: the clauses (C v -p) and (p v -l) for each l of C,
  // so p == C) reads back as C when that definition is intact under the level-0 assignment: exactly one clause holds
  // -p, and p occurs otherwise only in the clauses (p v -l), one for each literal l of C. Then C is a soft clause of
  // the problem read and the definition's clauses leave its hard clauses; p is no variable of it, and since p occurs
  // nowhere else it can always take C's value, so the problem read has MaxCDCL's optima. Any other soft literal is a
  // unit soft clause.
  const int nv = nVars();
  encReadSoft.clear();
  encReadSkip.clear();
  encReadVar.assign((size_t)nv, 0);
  encReadBack = encReadUnit = encReadChanged = encReadHard = encReadClauses = 0;
  // Only free allSoftLits that also occur in nonUnitSoftLits are tested for a definition.
  // Index both signs of those variables, including occurrences outside the possible definition.
  std::vector<int> defSlot;
  int nDefs = 0;
  if (nonUnitSoftLits.size() > 0) {
    const int nonUnit = -2;
    defSlot.assign(nv, -1);
    for (int i = 0; i < nonUnitSoftLits.size(); i++) defSlot[var(nonUnitSoftLits[i])] = nonUnit;
    for (int i = 0; i < allSoftLits.size(); i++) {
      const Lit p = allSoftLits[i];
      if (defSlot[var(p)] == nonUnit && value(p) == l_Undef) defSlot[var(p)] = nDefs++;
    }
  }
  struct DefOcc { std::vector<CRef> bySign[2]; };
  std::vector<DefOcc> occ(nDefs);
  for (int i = 0; i < clauses.size(); i++) {
    const CRef cr = clauses[i];
    if (removed(cr)) continue;
    const Clause& c = ca[cr];
    bool sat = false;
    for (int k = 0; k < c.size() && !sat; k++) sat = value(c[k]) == l_True;
    if (sat) continue;
    encReadClauses++;
    if (nDefs > 0)
      for (int k = 0; k < c.size(); k++) {
        const Lit l = c[k];
        const int slot = defSlot[var(l)];
        if (slot >= 0) occ[slot].bySign[sign(l)].push_back(cr);
      }
  }
  std::vector<Lit> C, rest;
  for (int i = 0; i < allSoftLits.size(); i++) {
    const Lit p = allSoftLits[i];
    if (value(p) != l_Undef) continue;
    bool read = false;
    const int slot = nDefs > 0 ? defSlot[var(p)] : -1;
    if (slot >= 0 && occ[slot].bySign[!sign(p)].size() == 1) {
      const Clause& d = ca[occ[slot].bySign[!sign(p)][0]];
      C.clear();
      for (int k = 0; k < d.size(); k++)
        if (d[k] != ~p && value(d[k]) == l_Undef) C.push_back(d[k]);
      const std::vector<CRef>& pos = occ[slot].bySign[sign(p)];
      bool ok = !C.empty() && pos.size() == C.size();
      rest.clear();
      for (size_t k = 0; ok && k < pos.size(); k++) {  // each (p v -l), with only these two literals free
        const Clause& b = ca[pos[k]];
        int nFree = 0;
        Lit o = lit_Undef;
        for (int q = 0; q < b.size(); q++)
          if (value(b[q]) == l_Undef) {
            nFree++;
            if (b[q] != p) o = b[q];
          }
        if (nFree != 2 || o == lit_Undef) ok = false;
        else rest.push_back(~o);
      }
      if (ok) {
        std::sort(C.begin(), C.end());
        std::sort(rest.begin(), rest.end());
        ok = C == rest;
      }
      if (ok) {
        encReadSoft.push_back(C);
        encReadSkip.push_back(occ[slot].bySign[!sign(p)][0]);
        for (CRef cr : pos) encReadSkip.push_back(cr);
        encReadVar[var(p)] = 1;
        encReadBack++;
        read = true;
      }
    }
    if (!read) {
      encReadSoft.push_back(std::vector<Lit>(1, p));
      if (slot >= 0) encReadChanged++;
      else encReadUnit++;
    }
  }
  std::sort(encReadSkip.begin(), encReadSkip.end());
  encReadSkip.erase(std::unique(encReadSkip.begin(), encReadSkip.end()), encReadSkip.end());
  encReadHard = encReadClauses - encReadSkip.size();
  printf("c acdc-encode-after {\"clauses\": %" PRIu64 ", \"soft\": %d, \"fixed\": %d, \"read_back\": %" PRIu64
         ", \"read_unit\": %" PRIu64 ", \"read_changed\": %" PRIu64 ", \"hard\": %" PRIu64 "}\n",
         encReadClauses, allSoftLits.size(), trail.size(), encReadBack, encReadUnit, encReadChanged, encReadHard);
  fflush(stdout);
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

void Solver::encInline(uint64_t otherClauses, uint64_t otherVars, size_t c0, size_t a0) {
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
  // C47 step 2: only the buffer's clauses from c0 and the auxiliary variables from a0 (a candidate written
  // alone by encTrialSize, whose clauses hold no other auxiliary variable); encInit's call takes all.
  const int A = (int)(encVirtRole.size() - a0);
  encVirtGone.resize(encVirtRole.size());
  std::fill(encVirtGone.begin() + a0, encVirtGone.end(), 0);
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
  std::vector<int> resOwner;  // C20: the owner of each resolvent (C21: with -acdc-use only, as encBufOwner)
  const int grows[3] = {-2, 0, 2};
  // C51 (24 Nov): with the chain links that encWriteEscapes no longer makes, as before (encChainExtraClauses)
  const uint64_t ratioCl = otherClauses + live + (uint64_t)encChainExtraClauses;
  const uint64_t ratioVars = otherVars + (uint64_t)A + (uint64_t)encChainExtraVars;
  const bool limited = ratioVars > 0 && ratioCl / ratioVars > 20;
  for (int r = 0; r < (limited ? 1 : 3); r++) {
    const int grow = grows[r];
    std::vector<int> cand;
    for (int k = 0; k < A; k++)
      if (!encVirtGone[a0 + k] && (nocc[2 * k] > 0 || nocc[2 * k + 1] > 0) && (nocc[2 * k] < 50 || nocc[2 * k + 1] < 50))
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
              if (encOwners) resOwner.push_back(encBufOwner[cp] >= 0 ? encBufOwner[cp] : encBufOwner[cn]);  // C20 (C39 part 2: also for the drop rule)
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
        if (encOwners) encBufOwner.push_back(resOwner[ri]);  // C20 (C39 part 2: also for the drop rule)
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
    if (encOwners) encCurOwner = encBufOwner[c];  // C20 (C39 part 2: also for the drop rule)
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
    if (encOwners) encBufOwner.push_back(encCurOwner);  // C20 (C21: only the counters of -acdc-use read it; C39 part 2: and the drop rule)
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
  if (encHold) {  // C53, step 2: kept back until MaxCDCL's simplification is over (encReleaseHeld)
    encHeldBeg.push_back(encHeldLits.size());
    encHeldLen.push_back((uint32_t)ps.size());
    encHeldOwner.push_back(encCurOwner);
    for (int i = 0; i < ps.size(); i++) encHeldLits.push_back(ps[i]);
    return;
  }
  encAttach(ps, encCurOwner);
}

void Solver::encAttach(vec<Lit>& ps, int owner) {
  // C53, step 2: the end of encAddClause as a function of its own, for the clauses held back as well.
  CRef cr = ca.alloc(ps, false);
  ca[cr].setAcdc(true);  // C18, step 7: kept out of MaxCDCL's subsumption when long (acdcSkipSbsm)
  clauses.push(cr);
  attachClause(cr);
  if (useOn) {  // C20: counted by the constraint it belongs to (pref 0 in the file: shared)
    if (owner >= 0) {
      const EncCon& k = encCons[owner];
      useAdd(cr, k.pref, k.bound, k.nTerms, ps);
    } else
      useAdd(cr, lit_Undef, -2, 0, ps);
  }
  if (dropOn) {  // C39 part 2: the drop rule's table; a guard contains l_v
    bool guard = false;
    if (owner >= 0)
      for (int i = 0; i < ps.size(); i++)
        if (ps[i] == encCons[owner].pref) guard = true;
    dropAdd(cr, owner, guard);
  }
}

bool Solver::encReleaseHeld() {
  // C53, step 2 (27 Nov; notes/c53_design.md): our clauses, computed and kept back at the current place, given to
  // MaxCDCL once its simplification is over. Its simplification keeps every solution's restriction to the variables
  // left (its clauses are original ones, resolvents, definitions, and literals the formula makes equivalent; its
  // derived cost keeps every cost), so an optimum that satisfies our clauses still satisfies them there: a clause with
  // a variable MaxCDCL eliminated is dropped (dropping our clauses only weakens them), a merged literal is replaced by
  // its representative, a literal fixed at level 0 satisfies the clause or leaves it. A clause left empty would
  // contradict that; it is counted (encHeldEmpty, always 0 so far) and dropped.
  vec<Lit> ps;
  for (size_t k = 0; k < encHeldLen.size(); k++) {
    ps.clear();
    bool drop = false, sat = false;
    for (uint32_t q = 0; q < encHeldLen[k] && !drop && !sat; q++) {
      Lit l = encHeldLits[encHeldBeg[k] + q];
      const Lit r = getRpr(l);  // first: MaxCDCL marks a merged variable eliminated as well (eliminateEqLits_)
      if (r != l) {
        encHeldSubst++;
        l = r;
      }
      if (isEliminated(var(l))) {
        drop = true;
        break;
      }
      const lbool v = value(l);
      if (v == l_True) sat = true;
      else if (v == l_Undef) ps.push(l);
    }
    if (drop) {
      encHeldDropped++;
      continue;
    }
    if (!sat) {  // repeated literals and tautologies after the substitution
      sort(ps);
      int j = 0;
      for (int i = 0; i < ps.size() && !sat; i++) {
        if (j > 0 && ps[i] == ps[j - 1]) continue;
        if (j > 0 && ps[i] == ~ps[j - 1]) sat = true;
        ps[j++] = ps[i];
      }
      ps.shrink(ps.size() - j);
    }
    if (sat) {
      encHeldSat++;
      continue;
    }
    if (ps.size() == 0) {
      encHeldEmpty++;
      continue;
    }
    if (ps.size() == 1) {
      encHeldUnits++;
      if (value(ps[0]) == l_Undef) uncheckedEnqueue(ps[0]);
      continue;
    }
    encAttach(ps, encHeldOwner[k]);
    encHeldAdded++;
  }
  std::vector<Lit>().swap(encHeldLits);
  std::vector<uint64_t>().swap(encHeldBeg);
  std::vector<uint32_t>().swap(encHeldLen);
  std::vector<int>().swap(encHeldOwner);
  const bool ok0 = propagate() == CRef_Undef;
  softConflictFlag = false;
  printf("c acdc-encode-release {\"added\": %" PRIu64 ", \"dropped\": %" PRIu64 ", \"satisfied\": %" PRIu64
         ", \"units\": %" PRIu64 ", \"substituted\": %" PRIu64 ", \"empty\": %" PRIu64 ", \"conflict\": %d}\n",
         encHeldAdded, encHeldDropped, encHeldSat, encHeldUnits, encHeldSubst, encHeldEmpty, ok0 ? 0 : 1);
  fflush(stdout);
  return ok0;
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
#ifndef NDEBUG  // C51 (24 Nov): the counts until C51, against which the debug builds check encGteCount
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

// the number of values of a node of unit weights (1, ..., that number)
static uint64_t encGteUnit(int64_t K, int lo, int hi, bool root, uint64_t& ncl, uint64_t& naux) {
  if (hi - lo == 1) return 1;  // min(1, K), K >= 1
  const int mid = (lo + hi) / 2;
  const uint64_t a = encGteUnit(K, lo, mid, false, ncl, naux);
  const uint64_t c = encGteUnit(K, mid, hi, false, ncl, naux);
  if (root) {
    uint64_t reach = 0;  // the pairs (x, y), x <= a, y <= c, with x + y >= K
    for (uint64_t y = 0; y <= c; y++) {
      const int64_t need = std::max<int64_t>(0, K - (int64_t)y);
      if (need <= (int64_t)a) reach += a - (uint64_t)need + 1;
    }
    ncl += reach;
    naux += reach > 0 ? 1 : 0;
    return reach > 0 ? 1 : 0;
  }
  ncl += (a + 1) * (c + 1) - 1;
  const uint64_t m = std::min<uint64_t>(a + c, (uint64_t)K);
  naux += m;
  return m;
}

// a node's values, ascending, for weights other than unit
static void encGteVals(const std::vector<int>& w, int K, int lo, int hi, bool root, uint64_t& ncl, uint64_t& naux,
                       std::vector<int>& out) {
  out.clear();
  if (hi - lo == 1) {
    out.push_back(std::min(w[lo], K));
    return;
  }
  const int mid = (lo + hi) / 2;
  std::vector<int> A, C;
  encGteVals(w, K, lo, mid, false, ncl, naux, A);
  encGteVals(w, K, mid, hi, false, ncl, naux, C);
  if (root) {
    const uint64_t reach = encReach(A, C, K);
    ncl += reach;
    if (reach > 0) {
      naux++;
      out.push_back(K);
    }
    return;
  }
  ncl += (uint64_t)(A.size() + 1) * (uint64_t)(C.size() + 1) - 1;
  encSumset(A, C, K, out);
  naux += out.size();
}

// encGteNode's counts over the terms w (at least one), cut at K
static void encGteCount(const std::vector<int>& w, int K, bool unit, uint64_t& ncl, uint64_t& naux) {
  if (unit) {
    encGteUnit(K, 0, (int)w.size(), true, ncl, naux);
    return;
  }
  std::vector<int> out;
  encGteVals(w, K, 0, (int)w.size(), true, ncl, naux, out);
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
  // C51 (24 Nov): the plain family of unit weights as a binomial, the totalizer's counts without walking the pairs
  const uint64_t plain =
      unit && b >= 0 ? encBinomSat((uint64_t)nIn, (uint64_t)b + 1, PLAIN_CAP + 1) : encPlainCount(wDesc, b, PLAIN_CAP);
  uint64_t gcl = 1, gaux = 0;  // the guard clause
  encGteCount(wDesc, b + 1, unit, gcl, gaux);
#ifndef NDEBUG
  {  // the counts until C51 must be the same
    uint64_t ocl = 1, oaux = 0;
    encGteNode(wDesc, b + 1, 0, (int)wDesc.size(), true, ocl, oaux);
    assert(ocl == gcl && oaux == gaux && "C51: the totalizer's counts");
    assert(encPlainCount(wDesc, b, PLAIN_CAP) == plain && "C51: the plain family's count");
  }
#endif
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

bool Solver::encInit() {
  // Called in addHardClausesForSoftClauses before MaxCDCL turns the soft clauses into soft literals,
  // after its preprocessing: clauses holds the hard clauses left, softClauses the soft clauses. The
  // constraints follow tools/analysis/c17_inventory.py (build, classify_void): Lemma 2.4' in the
  // fork's orientation, for the clauses under the level-0 assignment.
  const double t0 = cpuTime();
  const int trail0 = trail.size();  // C53, step 2c: the variables this call fixes, for the line c acdc-units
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

  // Every feasible instance has an optimum satisfying these units. A contradictory unit or
  // hard propagation conflict therefore proves infeasibility. A soft bound hit is separate.
  auto applyUnits = [&](const std::vector<Lit>& units) {
    assert(decisionLevel() == 0);
    const int before = trail.size();
    for (Lit u : units)
      if (!enqueue(u)) return false;
    if (trail.size() == before) return true;
    const bool consistent = propagate() == CRef_Undef;
    softConflictFlag = false;
    return consistent;
  };
  const int n = nVars();
  if (!encUnitsOnly) encAuxLo = n;  // C18, step 6: the auxiliary variables are n, n + 1, ... (encNewAux); C53 step
                                    // 2c: a run of the units only makes none and keeps the range of the earlier ones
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

  std::vector<EncC> cs;    // the constraints of the round (EncC, above)
  std::vector<EncC> ns;    // C33: the non-strict constraints of the round (-acdc-nonstrict)
  std::string dumpLines;   // the last round's constraint lines for -acdc-encode-dump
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
  char line[128];
  for (;;) {
    encRounds++;
    H.clear();
    S.clear();
    if (!encAfter) {
      for (int i = 0; i < clauses.size(); i++)
        if (reduced(ca[clauses[i]])) H.push_back(tmp);
      for (int i = 0; i < softClauses.size(); i++)
        if (reduced(ca[softClauses[i]])) S.push_back(tmp);
    } else {  // C52: the problem read by encReadInstance, under this round's level-0 assignment
      for (int i = 0; i < clauses.size(); i++)
        if (!removed(clauses[i]) && !std::binary_search(encReadSkip.begin(), encReadSkip.end(), clauses[i]) &&
            reduced(ca[clauses[i]]))
          H.push_back(tmp);
      for (const std::vector<Lit>& s : encReadSoft) {
        bool sat = false;
        tmp.clear();
        for (Lit l : s) {
          if (value(l) == l_True) sat = true;
          if (value(l) == l_Undef) tmp.push_back(l);
        }
        std::sort(tmp.begin(), tmp.end());
        tmp.erase(std::unique(tmp.begin(), tmp.end()), tmp.end());
        for (size_t j = 1; j < tmp.size() && !sat; j++) sat = tmp[j] == ~tmp[j - 1];
        if (!sat && !tmp.empty()) S.push_back(tmp);
      }
    }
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
    lap(0);
    cs.clear();
    ns.clear();  // C33
    dumpLines.clear();
    encSkipFixed = encSkipGone = encVoidCount = encVoidAlo = encNsVoid = 0;
    uint64_t deadRound = 0;
    std::vector<Lit> fix;  // the units of this round
    // C51 (24 Nov; the user: "You choose the seed and run the simpler version"): the round in three passes. Pass 1
    // builds the constraints in the order of the variables, as before. Pass 2 makes the escape tests in two phases,
    // the two-literal escapes and then the longer ones that the gate rule still needs, each in a random order and
    // stopped when its yield is predicted too low (escPhase). Pass 3 finishes the constraints in their order, so
    // the units, the dump and the lists come in the order of the variables. Within a round no test changes the
    // formula (the units are set after it), so the order decides which tests are made, never what they answer:
    // where no phase stops, the encoding is the one written before.
    std::vector<EncItem> items;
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
    std::vector<char> binRes(2 * (size_t)n, 0);  // per literal r: 1 asked, 2 refuted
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
      if (!refuted(h, lit_Undef)) return false;  // refuted counts the tests it makes (none in the dormant mode, C39)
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
      // C53, step 2c: in a run of the units only, a long escape matters only where refuting it can fix pref: a
      // constraint with a negative bound whose two-literal escapes are all refuted (it is of the fixed kind once its
      // escapes are gone); elsewhere a result would only shorten clauses that this run does not write. The units are
      // the same as with every test made.
      const bool longNeeded = encUnitsOnly ? (encUnitsLong && it.c.bound < 0 && binLeft == 0)
                                           : !(encMaxDelay >= 0 && encDelayBase(it.c) + binLeft > (int64_t)encMaxDelay);
      it.res.assign(it.c.esc.size(), 0);
      for (size_t q = 0; q < it.c.esc.size(); q++)
        if (H[it.c.esc[q]].size() != 2) {
          if (!longNeeded) {
            if (!encDormant()) encEscGated++;
          } else if (carried(H[it.c.esc[q]], it.c.pref)) {  // C51 (24 Nov): refuted in an earlier round
            it.res[q] = 1;
            encEscCarried++;
          } else {
            longAsk.push_back(std::make_pair((uint32_t)t, (uint32_t)q));
          }
        }
    }
    // C53, step 2c: in a run of the units only, a constraint can fix pref only if every escape is refuted, so its
    // tests stop at the first escape not refuted (the same units; the list's order keeps a constraint's escapes
    // together, and with the escape tests run to their end the list's order is used)
    std::vector<char> unitsDead(encUnitsOnly ? items.size() : 0, 0);
    escPhase(longAsk.size(), 2, [&](size_t k) {
      EncItem& it = items[longAsk[k].first];
      const uint32_t q = longAsk[k].second;
      const std::vector<Lit>& h = H[it.c.esc[q]];
      if (encUnitsOnly && unitsDead[longAsk[k].first]) return false;
      if (!refuted(h, ~it.c.pref)) {
        if (encUnitsOnly) unitsDead[longAsk[k].first] = 1;
        return false;
      }
      it.res[q] = 1;
      carry.push_back(CarryRec{0, carryLits.size(), (uint32_t)h.size(), it.c.pref});  // C51: for the later rounds
      carryLits.insert(carryLits.end(), h.begin(), h.end());
      return true;
    });
    lap(2);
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
      const int bound = c.bound;
      if (!c.esc.empty()) {  // C18, step 7c: the escapes that unit propagation refutes are left out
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
    lap(3);
    if (encDormant()) {  // C39, step 1: no literal is set at level 0; the round's units stay dormant
      encEscDead = deadRound;
      encDormUnits.insert(encDormUnits.end(), fix.begin(), fix.end());
      if (!encWarm) encTrialFix = fix;  // C39, step 2: for the conflict check
      break;
    }
    if (fix.empty()) {  // the last round: its constraints are written
      encEscDead = deadRound;
      break;
    }
    if (!applyUnits(fix)) return ok = false;
    lap(4);
  }
  if (encUnitsOnly) {  // C53, step 2c: the loop's run of the units only: the rounds above set them; nothing is written
    lap(10);
    printf("c acdc-units {\"fixed\": %d, \"rounds\": %" PRIu64 ", \"cpu\": %.3f, \"copies\": %.2f, \"candidates\": "
           "%.2f, \"tests\": %.2f, \"finish\": %.2f, \"units\": %.2f, \"esc_tests\": %" PRIu64 "}\n",
           trail.size() - trail0, encRounds, tLap - t0, tStage[0], tStage[1], tStage[2], tStage[3], tStage[4],
           encEscTests);
    fflush(stdout);
    encTime += cpuTime() - t0;
    return true;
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
  if (encMeasure == 1) {  // C47 step 2: the escape writer's table for the candidates written alone, and the
    encEscLit.clear();  // clauses without auxiliary variables already written (C51: only the clauses with escapes)
    encWritten = new EncWritten();
  }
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
  delete encWritten;  // C47 step 2
  encWritten = nullptr;
  if (encDormant() && !encWarm) {  // the legacy trial evaluates the definitions, warm sampling reads emitted CNF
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
  lap(5);
  encBuffering = true;  // C18, step 7b: the clauses go to a buffer until encInline and encFlush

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
  for (auto& c : cs) {
    if (encOwners) {  // C20: the clauses written below belong to this constraint (C21: a record for -acdc-use; C39 part 2: and the drop rule)
      encCurOwner = (int)encCons.size();
      encCons.push_back(EncCon{c.pref, c.bound, 0, 0, -1, (int)c.esc.size(), c.ns});
    }
    encWriteOne(c, H, S);
  }
  lap(7);
  std::unordered_map<int, std::vector<Lit>>().swap(encEscLit);  // C51 (24 Nov): not read again
  delete encDirectSeen;  // C47 step 2
  encDirectSeen = nullptr;
  std::vector<uint64_t>().swap(encSoftHash);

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
  lap(8);
  encFlush();
  lap(9);

  assert(!encDormant() || encPendingUnits.empty());  // Dormant units go to encDormUnits.
  if (!applyUnits(encPendingUnits)) return ok = false;
  std::vector<Lit>().swap(encPendingUnits);
  lap(10);
  printf("c acdc-time copies %.2f candidates %.2f tests %.2f finish %.2f units %.2f select %.2f escapes %.2f "
         "constraints %.2f inline %.2f flush %.2f rest %.2f total %.2f rounds %" PRIu64 "\n",
         tStage[0], tStage[1], tStage[2], tStage[3], tStage[4], tStage[5], tStage[6], tStage[7], tStage[8], tStage[9],
         tStage[10], tLap - t0, encRounds);
  fflush(stdout);
  encMemLine("end", cpuTime());
  encTime += cpuTime() - t0;  // C53, step 2c: summed over the calls (one call before step 2c)
  if (encDump) fflush(stdout);
  return true;
}

// C47 step 2 (23 Nov): encInit's escape writer, a function of its own since a candidate written alone
// (encTrialSize) shares it. The escapes from hard clauses of three or more literals: "every literal of the
// clause but -l false", one auxiliary literal per pair, or through prefix and suffix chains shared by the
// clause, whichever is smaller for that clause (c18_sizes.py, chain_cost); encEscLit[i][p] receives the
// escape of hard clause i at position p. The hard clauses go in order, and each one's positions in order.
void Solver::encWriteEscapes(const std::vector<const EncC*>& cs, const std::vector<std::vector<Lit>>& H) {
  encChainExtraClauses = encChainExtraVars = 0;  // C51 (24 Nov): see the chains below
  std::vector<std::tuple<int, int, int>> at;  // (hard clause, position, the constraint's index in cs)
  for (size_t ci = 0; ci < cs.size(); ci++)
    for (int i : cs[ci]->esc)
      if (H[i].size() >= 3)
        at.push_back(std::make_tuple(i, (int)(std::find(H[i].begin(), H[i].end(), ~cs[ci]->pref) - H[i].begin()),
                                     (int)ci));
  std::sort(at.begin(), at.end());
  for (size_t a = 0; a < at.size();) {
    size_t z = a;
    while (z < at.size() && std::get<0>(at[z]) == std::get<0>(at[a])) z++;
    const int i = std::get<0>(at[a]);
    const std::vector<Lit>& h = H[i];
    const int m = (int)h.size();
    std::vector<int> P, owner;  // the positions, in order, and the constraint of each (C20: -acdc-use)
    for (size_t q = a; q < z; q++) {
      P.push_back(std::get<1>(at[q]));
      owner.push_back(std::get<2>(at[q]));
    }
    a = z;
    const int lo = P.front(), hi = P.back();
    const long pairCost = (long)P.size() * m;  // per position: 1 variable, m - 1 clauses
    const int pre = std::max(0, hi - 1), suf = std::max(0, m - 2 - lo);
    long chainCost = 3L * (pre + suf) + (long)P.size();
    for (int p : P) chainCost += (p >= 1) + (p <= m - 2);
    encEscLit[i].assign(m, lit_Undef);
    if (pairCost <= chainCost) {
      encEscPair++;
      for (size_t q = 0; q < P.size(); q++) {
        const int p = P[q];
        if (encOwners) encCurOwner = owner[q];  // C20 (C39 part 2: also for the drop rule)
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
      encCurOwner = -1;  // C20: the chains are shared by the clause's escapes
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
        if (encOwners) encCurOwner = q >= 0 ? owner[q] : -1;  // C20 (C39 part 2: also for the drop rule)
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
void Solver::encWriteOne(const EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S) {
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
    vec<Lit> ps;
    G.copyTo(ps);
    encAddClause(ps);
    return;
  }
  if (encDirectSeen != nullptr && c.esc.empty()) {  // C47 step 2: bound 0 after the gcd, written inlined
    int gd = 0;
    for (auto& t : c.lits) gd = encGcd(gd, t.second);
    if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
    if (gd > 0 && c.bound / gd == 0) {
      encCounting++;
      encFormPlain++;
      if (encOwners && !encInTrial) {  // C20 (C39 part 2: also for the drop rule)
        EncCon& k = encCons[encCurOwner];
        k.bound = 0;
        k.nTerms = (int)(c.lits.size() + c.conj.size() + c.disj.size());
        k.weight = 0;
        for (auto& t : c.lits) k.weight += t.second / gd;
        k.weight += (int)(c.conj.size() + c.disj.size());
        k.form = 0;
      }
      encWriteDirect(c, S);
      return;
    }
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
  if (encOwners && !encInTrial) {  // C20 (C47: not for a candidate written alone; C39 part 2: also for the drop rule)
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

// C47 step 2 (23 Nov): with -acdc-budget-measure=1, a counting constraint with bound 0 after the gcd and no escape
// is written in its inlined form: (l, -u) for each one-literal term u, the soft clause (l, D) itself for each
// [D = 0], and (l, -e) for each e of each [E = 1] (each term variable of its plain form has one negative clause,
// so encInline would write it out in round 1; tools/analysis/c47_measure.py, formula_b0). A clause that such a
// constraint has already written is not written again (encDirectSeen; dup_skipped). So the kept constraints of
// set covering, whose clauses are copies of the coverage clauses, write each coverage clause once, and no term
// definition: written as before, every term definition (t, D) would first hold a copy of D (about 500 million
// literals on scpnrf1, against 0.5 million written).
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
  for (int i : c.conj) put(S[i].data(), (uint32_t)S[i].size(), encSoftHash[i], i);
  for (int i : c.disj)
    for (Lit e : S[i])
      if (e != ~c.pref) pair(c.pref, ~e);
}

// C47 step 2 (23 Nov; solver/PLAN.md, C47): the clauses and literals a candidate writes alone after the
// inlining. It is written into the buffer with its escapes as pairs (alone, a pair never costs more than a
// chain), the inlining runs on its clauses and variables only, with its own test of the clause ratio, the
// live clauses are counted and those without auxiliary variables appended to freeLits and freeLen, and the
// buffer, the variables and the counters are put back as they were (tools/analysis/c47_measure.py, trial_free).
void Solver::encTrialSize(const EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S,
                          uint64_t otherClauses, uint64_t otherVars, uint64_t& cl, uint64_t& lits,
                          std::vector<Lit>& freeLits, std::vector<uint32_t>& freeLen) {
  const size_t nb = encBufLen.size(), nl = encBufLits.size(), na = encVirtRole.size(), no = encBufOwner.size();
  const uint64_t saved[] = {encPref,       encCounting,  encTermAux,  encEscAux,    encEscPair,
                            encEscChain,   encFormPlain, encFormSeq,  encFormGte,   encInlineEsc,
                            encInlineChain, encInlineTerm, encInlineCounter};
  const int savedOwner = encCurOwner;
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
  if (encOwners) encBufOwner.resize(no);  // C39 part 2: with -acdc-use or the drop rule
  encVirtRole.resize(na);
  encVirtKind.resize(na);
  encVirtGone.resize(na);
  uint64_t* back[] = {&encPref,       &encCounting,  &encTermAux,  &encEscAux,    &encEscPair,
                      &encEscChain,   &encFormPlain, &encFormSeq,  &encFormGte,   &encInlineEsc,
                      &encInlineChain, &encInlineTerm, &encInlineCounter};
  for (size_t k = 0; k < sizeof(saved) / sizeof(saved[0]); k++) *back[k] = saved[k];
  encCurOwner = savedOwner;
  encBuffering = savedBuffering;
  encInTrial = false;
}

// C51 (23 Nov): a constraint's delay without its escapes, as encSelect's gate counts it (the gate adds one per
// escape left): 0 with a negative bound, else the bound over the gcd of the terms' weights, plus 1. encInit uses
// it to leave untested the longer escapes of a constraint that the gate drops whatever they give.
int64_t Solver::encDelayBase(const EncC& c) const {
  if (c.bound < 0) return 0;
  int gd = 0;
  for (auto& t : c.lits) gd = encGcd(gd, t.second);
  if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
  if (gd <= 0) gd = 1;  // no term: such a constraint is void and never reaches the gate
  return c.bound / gd + 1;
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
    return (int)(encDelayBase(c) + (int64_t)c.esc.size());  // C51: the base shared with encInit's escape tests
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
  uint64_t used = 0, usedLits = 0;
  if (encMeasure == 1 && budget > 0) {
    // C47 step 2 (23 Nov; solver/PLAN.md, C47; -acdc-budget-measure=1). Each candidate the gate keeps is sized
    // after the inlining: by formula (bound 0 after the gcd, no escape: each term variable has one negative
    // clause and is inlined in round 1; set covering's non-strict shape with 23 or more terms), else written
    // alone and inlined (encTrialSize), unless its estimate passes 4 times the clause budget. The candidates
    // go by delay, degree and then their literals; each is kept while the clauses and literals it adds fit in
    // budget times the formula's clauses and literals (first fit), where a clause without auxiliary
    // variables that a kept constraint of either list has written already adds nothing
    // (tools/analysis/c47_measure.py, select_added).
    uint64_t softLong = 0, formulaLits = 0;
    for (auto& s : S) {
      softLong += s.size() >= 2;
      formulaLits += s.size();
    }
    for (auto& h : H) formulaLits += h.size();
    const uint64_t oc = (uint64_t)H.size() + softLong, ov = (uint64_t)n + softLong;  // encInline's counts
    bool shape = H.empty();  // set covering's: long soft clauses all positive, soft units all negative
    for (size_t i = 0; shape && i < S.size(); i++) {
      if (S[i].size() == 1)
        shape = sign(S[i][0]);
      else
        for (Lit l : S[i])
          if (sign(l)) shape = false;
    }
    const double capLits = budget * (double)formulaLits;
    std::vector<uint64_t> szCl(cs.size(), 0), szLits(cs.size(), 0), fLitBeg(cs.size(), 0);
    std::vector<size_t> fBeg(cs.size(), 0);
    std::vector<uint32_t> fCnt(cs.size(), 0);
    std::vector<char> via(cs.size(), 0);  // 1: bound 0, by formula; 2: the non-strict shape, by formula; 3: alone
    std::vector<Lit> fLits;               // the clauses without auxiliary variables of those written alone
    std::vector<uint32_t> fLen;
    auto formulaB0 = [&](const EncC& c, uint64_t& cl, uint64_t& lits) -> bool {
      if (!c.esc.empty() || c.bound < 0) return false;
      int gd = 0;
      for (auto& t : c.lits) gd = encGcd(gd, t.second);
      if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
      if (gd <= 0 || c.bound / gd != 0) return false;
      cl = c.lits.size() + c.conj.size();  // (l, -u), (l, D)
      lits = 2 * c.lits.size();
      for (int i : c.conj) lits += S[i].size();
      for (int i : c.disj) {  // (l, -e) for each e of E
        cl += S[i].size() - 1;
        lits += 2 * (S[i].size() - 1);
      }
      return true;
    };
    auto formulaNs = [&](const EncC& c, uint64_t& cl, uint64_t& lits) -> bool {
      if (!shape || !c.esc.empty() || !c.conj.empty() || c.disj.size() < 2 || c.bound < 0) return false;
      for (auto& t : c.lits)
        if (t.second != 1) return false;
      const long nT = (long)c.lits.size() + (long)c.disj.size();
      if (c.bound != nT - 1 || nT < 23 || (nT >= 199 && nT <= 201)) return false;
      uint64_t rest = 0;
      for (int i : c.disj) rest += S[i].size() - 1;
      const uint64_t live = 1 + rest, A = c.disj.size();
      if ((ov + A > 0 && (oc + live) / (ov + A) > 20) || nT > 201) {  // none of its term variables is inlined
        cl = 1 + rest;
        lits = (uint64_t)(1 + nT) + 2 * rest;
        return true;
      }
      std::unordered_set<int> one;  // the plain clause holds -u for each one-literal term u
      for (auto& t : c.lits) one.insert(toInt(t.first));
      uint64_t first = 0, lits1 = 0;  // its first term variable is inlined in round 2: |E_1| resolvents
      for (Lit e : S[c.disj[0]]) {
        if (e == ~c.pref) continue;
        first++;
        lits1 += (uint64_t)nT + 1 - (one.count(toInt(e)) ? 1 : 0);
      }
      cl = rest;
      lits = lits1 + 2 * (rest - first);
      return true;
    };
    std::vector<std::tuple<int64_t, int64_t, uint64_t, size_t>> sized;  // (delay, degree, literals, index)
    for (auto& o : order) {
      const size_t i = std::get<3>(o);
      const EncC& c = cs[i];
      if (formulaB0(c, szCl[i], szLits[i])) {
        via[i] = 1;
        encSizedFormula++;
      } else if (formulaNs(c, szCl[i], szLits[i])) {
        via[i] = 2;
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
        for (int s : c.conj) see(S[s].data(), (uint32_t)S[s].size(), softHash[s], s);
        for (int s : c.disj)
          for (Lit e : S[s])
            if (e != ~c.pref) pair(c.pref, ~e);
      } else if (via[i] == 3) {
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
        continue;  // first fit: try the next one (in an order by size alone, none of the later ones fits)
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

void Solver::trialDiscardAtRoot() {
  assert(decisionLevel() == 0);
  std::vector<std::vector<Lit>>().swap(encDormClauses);
  std::vector<Lit>().swap(encDormUnits);
  std::vector<char>().swap(encAuxNeg);
  encOn = false;
}

bool Solver::trialActivateAtRoot() {
  assert(encWarmDecided && feasible && decisionLevel() == 0);
  const double start = cpuTime();
  const Var sourceAux = encAuxLo;
  const Var staticEnd = staticNbVars;
  // MaxCDCL recycles its entire dynamic suffix for cardinality. A persistent
  // variable can be appended only while that suffix is empty.
  const bool canAllocate = nVars() == staticEnd;
  encAuxLo = nVars();
  std::vector<char> roles;
  roles.swap(encAuxNeg);
  std::vector<Var> real(roles.size(), var_Undef);
  uint64_t added = 0, units = 0, subst = 0, eliminated = 0, sat = 0, auxSkipped = 0;
  vec<Lit> ps;
  std::vector<Lit> newAux;
  auto attach = [&](const Lit* input, size_t size) -> bool {
    ps.clear();
    newAux.clear();
    for (size_t i = 0; i < size; ++i) {
      Lit l = input[i];
      if (var(l) >= sourceAux) {
        const size_t k = var(l) - sourceAux;
        assert(k < roles.size());
        if (!canAllocate) {
          ++auxSkipped;
          return true;
        }
        if (real[k] == var_Undef) {
          newAux.push_back(l);
          continue;
        }
        l = mkLit(real[k], sign(l));
      } else {
        l = getRpr(l);
        subst += l != input[i];
        // A forgotten variable or a recyclable representative cannot occur in
        // a permanent clause. Drop the entire clause, including for a unit.
        if (isEliminated(var(l)) || var(l) >= staticEnd) {
          ++eliminated;
          return true;
        }
      }
      if (value(l) == l_True) {
        ++sat;
        return true;
      }
      if (value(l) == l_Undef) ps.push(l);
    }
    for (Lit l : newAux) {
      const size_t k = var(l) - sourceAux;
      if (real[k] == var_Undef) {
        real[k] = newVar(roles[k], false);
        encAuxNeg.push_back(roles[k]);
        staticNbVars = nVars();
      }
      ps.push(mkLit(real[k], sign(l)));
    }
    sort(ps);
    int j = 0;
    for (int i = 0; i < ps.size(); ++i) {
      if (j && ps[i] == ps[j - 1]) continue;
      if (j && ps[i] == ~ps[j - 1]) {
        ++sat;
        return true;
      }
      ps[j++] = ps[i];
    }
    ps.shrink(ps.size() - j);
    if (!j) return false;
    if (j == 1) {
      uncheckedEnqueue(ps[0]);
      ++units;
    } else {
      encAttach(ps, -1);
      ++added;
    }
    return true;
  };

  bool consistent = true;
  for (Lit u : encDormUnits)
    if (!(consistent = attach(&u, 1))) break;
  if (consistent)
    for (const auto& c : encDormClauses)
      if (!(consistent = attach(c.data(), c.size()))) break;
  std::vector<std::vector<Lit>>().swap(encDormClauses);
  std::vector<Lit>().swap(encDormUnits);
  // The incumbent belongs to the original problem. A conflict at this point
  // closes its strict improvement bound. Keep that incumbent and its model.
  if (consistent && units)
    consistent = lPropagate() == CRef_Undef && !softConflictFlag;
  printf("c acdc-activation {\"clauses\": %" PRIu64 ", \"units\": %" PRIu64 ", \"aux\": %zu"
         ", \"remapped\": %" PRIu64 ", \"eliminated\": %" PRIu64 ", \"satisfied\": %" PRIu64
         ", \"aux_skipped\": %" PRIu64 ", \"conflict\": %d, \"seconds\": %.6f}\n",
         added, units, encAuxNeg.size(), subst, eliminated, sat, auxSkipped, !consistent, cpuTime() - start);
  fflush(stdout);
  return consistent;
}

// At geometrically spaced failed or open nodes, read a rotating, stratified
// slice of the emitted clauses. Treat virtual and projected variables as
// unavailable, and cap both representative-chain and CNF reads.
void Solver::warmSample(WarmObservation& observation) {
  const double sampleStart = cpuTime();
  const size_t n = encDormClauses.size() + encDormUnits.size();
  ++observation.samples;
  const size_t count = std::min<size_t>(16, n);
  for (size_t i = 0; i < count; ++i) {
    const size_t k = (i * n / count + (observation.samples - 1) * 37) % n;
    const bool unit = k < encDormUnits.size();
    const Lit* begin = unit ? &encDormUnits[k] : encDormClauses[k - encDormUnits.size()].data();
    const size_t len = unit ? 1 : encDormClauses[k - encDormUnits.size()].size();
    size_t reads = 0, open = 0;
    Lit openLits[64];
    bool unknown = false, satisfied = false;
    for (size_t j = 0; j < len; ++j) {
      Lit l = begin[j];
      if (reads == 64 || var(l) >= encAuxLo) {
        unknown = true;
        break;
      }
      ++reads;
      while (rpr[toInt(l)] != lit_Undef && reads < 64) {
        l = rpr[toInt(l)];
        ++reads;
      }
      if (rpr[toInt(l)] != lit_Undef || isEliminated(var(l)) || dynVar(var(l))) {
        unknown = true;
        break;
      }
      if (value(l) == l_True) {
        satisfied = true;
        break;
      }
      if (value(l) == l_Undef) openLits[open++] = l;
    }
    observation.reads += reads;
    if (unknown) ++observation.unknown;
    else {
      if (!satisfied && open > 1) {
        std::sort(openLits, openLits + open);
        open = std::unique(openLits, openLits + open) - openLits;
        for (size_t j = 1; j < open; ++j)
          if (openLits[j] == ~openLits[j - 1]) satisfied = true;
      }
      ++observation.checked;
      observation.broken += !satisfied && open == 0;
      observation.unit += !satisfied && open == 1;
    }
  }
  warmObservationCpu += cpuTime() - sampleStart;
}

void Solver::trialConflict() {
  // Called before backtracking, with the conflict assignment still available.
  if (encWarm) {
    if (warmFailed.samples < 16 && conflicts == (uint64_t(1) << warmFailed.samples)) warmSample(warmFailed);
    return;
  }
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
  if (encWarm || trialOver || encTrialProbes <= 0 || trialPending) return;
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
  if (encTrial > 0) trialPrint();  // C39, step 2: when the run ends before the trial does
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
         ", \"esc_ticks\": %" PRIu64 ", \"esc_ticks_max\": %" PRIu64 ", \"esc_skipped\": %" PRIu64 ", \"esc_gated\": %" PRIu64
         ", \"esc_stopped\": %" PRIu64 ", \"esc_stops\": %" PRIu64 ", \"esc_yield\": %" PRIu64 ", \"esc_seed\": %" PRIu64
         ", \"esc_switches\": %" PRIu64 ", \"esc_carried\": %" PRIu64
         ", \"budget\": %.3f, \"budget_kept\": %" PRIu64 ", \"budget_dropped\": %" PRIu64 ", \"budget_used\": %" PRIu64
         ", \"max_delay\": %d, \"order_delay\": %d, \"gate_dropped\": %" PRIu64 ", \"order_degree\": %d"
         ", \"delay_bound\": %d, \"dummies\": %" PRIu64 ", \"orient_short\": %d"
         ", \"nonstrict\": %d, \"ns_budget\": %.3f, \"ns_built\": %" PRIu64 ", \"ns_void\": %" PRIu64
         ", \"ns_units\": %" PRIu64 ", \"ns_kept\": %" PRIu64 ", \"ns_dropped\": %" PRIu64 ", \"ns_used\": %" PRIu64
         ", \"ns_gate_dropped\": %" PRIu64
         ", \"measure\": %d, \"dedup\": %d, \"budget_used_lits\": %" PRIu64 ", \"ns_used_lits\": %" PRIu64
         ", \"dup_skipped\": %" PRIu64 ", \"sized_alone\": %" PRIu64 ", \"sized_formula\": %" PRIu64
         ", \"too_big\": %" PRIu64
         ", \"trial\": %.1f, \"dormant_clauses\": %zu, \"dormant_units\": %zu"
         ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encEscTicks, encEscTicksMax, encEscSkipped, encEscGated, encEscStopped, encEscStops, encEscYield, encEscSeed, encEscSwitches, encEscCarried, encBudget, encBudgetKept, encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay, encGateDropped,
         encOrderDegree, encDelayBound, encDummies, (int)encOrientShort, (int)encNs, encNsBudget, encNsBuilt, encNsVoid, encNsUnits,
         encNsKept, encNsDropped, encNsUsed, encNsGateDropped, encMeasure, (int)encDedup, encBudgetUsedLits,
         encNsUsedLits, encDupSkipped, encSizedAlone, encSizedFormula, encTooBig, encTrial, encDormClauses.size(),
         encDormUnits.size(), encTime);
  fflush(stdout);
  if (useOn && !useCountPath.empty()) useWrite();  // C20: the uses of our clauses (C39 part 2: only with the file)
  if (dropOn) dropPrintEnd();                       // C39 part 2: the drop rule's totals
}
