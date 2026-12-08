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
#include <utility>
#include <vector>

#include <sys/resource.h>  // encMemLine on Linux
#ifdef __APPLE__  // C51 (24 Nov): encMemLine
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

static inline uint64_t encMix64(uint64_t x) {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

static inline uint64_t encHashLits(const Lit* p, size_t n) {
  uint64_t h = 0x9e3779b97f4a7c15ULL ^ (uint64_t)n;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (uint64_t)(uint32_t)toInt(p[i])) * 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
  }
  return encMix64(h);
}

// Flat arena + open-addressed hash table mapping sorted literal sets to an interned auxiliary literal.
struct EncLitSetMap {
  std::vector<Lit> pool;
  std::vector<uint64_t> off;
  std::vector<uint32_t> len;
  std::vector<Lit> val;
  std::vector<uint64_t> hashes;
  std::vector<uint32_t> slots;  // 0 = empty, else entry index + 1

  void rehash(size_t newCap) {
    slots.assign(newCap, 0);
    const size_t mask = newCap - 1;
    for (uint32_t i = 0; i < (uint32_t)val.size(); i++) {
      size_t idx = (size_t)hashes[i] & mask;
      while (slots[idx] != 0) idx = (idx + 1) & mask;
      slots[idx] = i + 1;
    }
  }

  Lit find(const Lit* p, uint32_t n, uint64_t h) const {
    if (slots.empty()) return lit_Undef;
    const size_t mask = slots.size() - 1;
    size_t idx = (size_t)h & mask;
    while (slots[idx] != 0) {
      const uint32_t e = slots[idx] - 1;
      if (hashes[e] == h && len[e] == n && std::equal(p, p + n, pool.data() + off[e]))
        return val[e];
      idx = (idx + 1) & mask;
    }
    return lit_Undef;
  }

  void insert(const Lit* p, uint32_t n, uint64_t h, Lit v) {
    if (slots.empty()) rehash(64);
    else if ((val.size() + 1) * 2 > slots.size()) rehash(slots.size() * 2);
    const uint32_t e = (uint32_t)val.size();
    off.push_back(pool.size());
    len.push_back(n);
    val.push_back(v);
    hashes.push_back(h);
    pool.insert(pool.end(), p, p + n);
    const size_t mask = slots.size() - 1;
    size_t idx = (size_t)h & mask;
    while (slots[idx] != 0) idx = (idx + 1) & mask;
    slots[idx] = e + 1;
  }
};

using EncNodeOut = std::vector<std::pair<int, Lit>>;

struct EncLitVecHash {
  size_t operator()(const std::vector<Lit>& v) const noexcept {
    return (size_t)encHashLits(v.data(), v.size());
  }
};

struct EncUnitRootKey {
  std::vector<Lit> lits;
  int K;
  bool operator==(const EncUnitRootKey& o) const noexcept { return K == o.K && lits == o.lits; }
};

struct EncUnitRootHash {
  size_t operator()(const EncUnitRootKey& k) const noexcept {
    return (size_t)encMix64(encHashLits(k.lits.data(), k.lits.size()) ^
                            ((uint64_t)(uint32_t)k.K * 0x9e3779b97f4a7c15ULL));
  }
};

struct EncWeightedKey {
  std::vector<std::pair<Lit, int>> items;
  int K;
  bool root;
  bool operator==(const EncWeightedKey& o) const noexcept {
    return K == o.K && root == o.root && items == o.items;
  }
};

struct EncWeightedHash {
  size_t operator()(const EncWeightedKey& k) const noexcept {
    uint64_t h = 0x9e3779b97f4a7c15ULL ^ (uint64_t)k.items.size();
    for (const auto& kv : k.items) {
      const uint64_t packed = ((uint64_t)(uint32_t)toInt(kv.first) << 32) | (uint32_t)kv.second;
      h = (h ^ packed) * 0xbf58476d1ce4e5b9ULL;
      h ^= h >> 27;
    }
    h ^= ((uint64_t)(uint32_t)k.K << 1) | (uint64_t)k.root;
    return (size_t)encMix64(h);
  }
};

struct Solver::EncShare {
  EncLitSetMap escIntern;
  EncLitSetMap conjIntern;
  EncLitSetMap disjIntern;
  std::unordered_map<int, std::vector<Lit>> disjChainLit;
  std::unordered_map<std::vector<Lit>, EncNodeOut, EncLitVecHash> unitGteCache;
  std::unordered_map<EncUnitRootKey, Lit, EncUnitRootHash> unitGteRootCache;
  std::unordered_map<EncWeightedKey, EncNodeOut, EncWeightedHash> weightedGteCache;
};

bool Solver::encGone(Var v) {
  // Eliminated or substituted by MaxCDCL's simplification: the search does not
  // assign such a variable, so encInit gives it no constraint.
  return isEliminated(v) || rpr[toInt(mkLit(v))] != lit_Undef || encIsAux(v);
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
  const int A = (int)encVirtRole.size();
  encVirtGone.assign(encVirtRole.size(), 0);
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
  // C51 (24 Nov): with the chain links that encWriteEscapes no longer makes, as before (encChainExtraClauses)
  const uint64_t ratioCl = otherClauses + live + (uint64_t)encChainExtraClauses;
  const uint64_t ratioVars = otherVars + (uint64_t)A + (uint64_t)encChainExtraVars;
  const bool limited = ratioVars > 0 && ratioCl / ratioVars > 20;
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
      for (size_t ri = 0; ri < resolvents.size(); ri++) {
        auto& rc = resolvents[ri];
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
  // C18, step 7b: the auxiliary variables that encInline keeps become solver variables, in the order
  // made and contiguous from encAuxLo (step 6's cursor runs over them); then the clauses go to
  // MaxCDCL through encAddClause, renumbered.
  assert(!encBuffering);
  const int A = (int)encVirtRole.size();
  std::vector<Var> real(A, var_Undef);
  for (int k = 0; k < A; k++) {
    if (encVirtGone[k]) continue;
    const bool roleTrue = encVirtRole[k];
    // In dormant mode (-acdc-warm), auxiliary variables are numbered from encAuxLo without
    // allocating solver variables yet, so plain search stays identical until activation.
    const Var v = encDormant() ? encAuxLo + (Var)encAuxNeg.size() : newVar(!roleTrue, false);
    assert(v == encAuxLo + (Var)encAuxNeg.size());
    encAuxNeg.push_back(roleTrue ? 0 : 1);
    encAux++;
    real[k] = v;
  }
  size_t liveCount = 0;
  for (size_t c = 0; c < encBufLen.size(); c++)
    if (!encBufDead[c]) liveCount++;
  // Open-addressed exact clause deduplication over live sorted buffer clauses (virtual->real
  // mapping is strictly monotone, so identical virtual clauses map to identical solver clauses).
  std::vector<uint32_t> dupSlots;
  size_t dupMask = 0;
  const bool useDedup = liveCount > 0 && encBufLen.size() < (size_t)UINT32_MAX;
  if (useDedup) {
    size_t cap = 16;
    const size_t minCap = liveCount + (liveCount >> 1) + 1;  // <= 0.67 load factor
    while (cap < minCap) cap <<= 1;
    dupSlots.assign(cap, 0);
    dupMask = cap - 1;
  }
  vec<Lit> ps;
  for (size_t c = 0; c < encBufLen.size(); c++) {
    if (encBufDead[c]) continue;
    const uint32_t len = encBufLen[c];
    const Lit* raw = encBufLits.data() + encBufBeg[c];
    if (useDedup) {
      const uint64_t h = encHashLits(raw, len);
      size_t idx = (size_t)h & dupMask;
      bool dup = false;
      while (dupSlots[idx] != 0) {
        const uint32_t prev = dupSlots[idx] - 1;
        if (encBufLen[prev] == len && std::equal(raw, raw + len, encBufLits.data() + encBufBeg[prev])) {
          dup = true;
          break;
        }
        idx = (idx + 1) & dupMask;
      }
      if (dup) {
        encDupSkipped++;
        continue;
      }
      dupSlots[idx] = (uint32_t)c + 1;
    }
    ps.clear();
    for (uint32_t i = 0; i < len; i++) {
      Lit l = raw[i];
      if (var(l) >= encAuxLo) {
        const Var w = real[var(l) - encAuxLo];
        assert(w != var_Undef);
        l = mkLit(w, sign(l));
      }
      ps.push(l);
    }
    encAddClause(ps);
  }
  std::vector<uint32_t>().swap(dupSlots);
  std::vector<Lit>().swap(encBufLits);
  std::vector<uint64_t>().swap(encBufBeg);
  std::vector<uint32_t>().swap(encBufLen);
  std::vector<char>().swap(encBufDead);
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
  if (encDormant()) {  // dormant mode (-acdc-warm): kept dormant, not given to MaxCDCL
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
  encAttach(ps);
}

void Solver::encAddBin(Lit a, Lit b) {
  if (a == ~b) return;
  if (b < a) std::swap(a, b);
  if (encBuffering) {
    encBufBeg.push_back(encBufLits.size());
    encBufDead.push_back(0);
    encBufLits.push_back(a);
    if (a == b) {
      encBufLen.push_back(1);
    } else {
      encBufLits.push_back(b);
      encBufLen.push_back(2);
    }
    return;
  }
  vec<Lit> ps;
  ps.push(a);
  if (a != b) ps.push(b);
  encAddClause(ps);
}

void Solver::encAddTern(Lit a, Lit b, Lit c) {
  if (b < a) std::swap(a, b);
  if (c < b) std::swap(b, c);
  if (b < a) std::swap(a, b);
  if (a == ~b || b == ~c) return;
  if (encBuffering) {
    encBufBeg.push_back(encBufLits.size());
    encBufDead.push_back(0);
    uint32_t len = 1;
    encBufLits.push_back(a);
    if (b != a) {
      encBufLits.push_back(b);
      len++;
    }
    if (c != b) {
      encBufLits.push_back(c);
      len++;
    }
    encBufLen.push_back(len);
    return;
  }
  vec<Lit> ps;
  ps.push(a);
  ps.push(b);
  ps.push(c);
  encAddClause(ps);
}

void Solver::encAttach(vec<Lit>& ps) {
  CRef cr = ca.alloc(ps, false);
  ca[cr].setAcdc(true);  // C18, step 7: kept out of MaxCDCL's subsumption when long (acdcSkipSbsm)
  clauses.push(cr);
  attachClause(cr);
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

// C51 (24 Nov): the counts of the form choice without walking the pairs of values.
// A node other than the root has (alpha + 1)(gamma + 1) - 1 clauses, alpha and gamma
// being its children's numbers of values; the root's clauses are the pairs reaching K,
// counted in one pass over the two sorted lists; the new variables are the distinct sums.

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

// Compact CSR occurrence table for encInit's H and S (replaces 4*n separate std::vector<int> allocations).
struct EncOcc {
  std::vector<uint32_t> head;
  std::vector<int> data;
  void build(size_t nLits, const std::vector<std::vector<Lit>>& clauses) {
    head.assign(nLits + 1, 0);
    size_t total = 0;
    for (const auto& c : clauses) {
      total += c.size();
      for (Lit l : c) head[(size_t)toInt(l) + 1]++;
    }
    for (size_t i = 0; i < nLits; i++) head[i + 1] += head[i];
    data.resize(total);
    std::vector<uint32_t> pos(head.begin(), head.begin() + nLits);
    for (size_t i = 0; i < clauses.size(); i++)
      for (Lit l : clauses[i]) data[pos[(size_t)toInt(l)]++] = (int)i;
  }
  void release() {
    std::vector<uint32_t>().swap(head);
    std::vector<int>().swap(data);
  }
};

static int encPosInSorted(const std::vector<Lit>& h, Lit target) {
  auto it = std::lower_bound(h.begin(), h.end(), target);
  assert(it != h.end() && *it == target);
  return (int)(it - h.begin());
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

bool Solver::encInit() {
  // Called in addHardClausesForSoftClauses before MaxCDCL turns the soft clauses into soft literals,
  // after its preprocessing: clauses holds the hard clauses left, softClauses the soft clauses. The
  // constraints follow tools/analysis/c17_inventory.py (build, classify_void): Lemma 2.4' in the
  // fork's orientation, for the clauses under the level-0 assignment.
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
  EncOcc hocc, socc;
  std::vector<int> d1, d2;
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
  auto filterInPlace = [&](std::vector<std::vector<Lit>>& vec) {
    // Clauses from round 1 are already sorted, deduplicated, and non-tautological;
    // subsequent rounds only add level-0 assignments, so filtering in place preserves order.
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
  std::vector<int> termW(2 * (size_t)n, 0);      // reused flat weight map for one-literal terms
  std::vector<int> termTouched;                  // literal indices modified in termW
  std::vector<uint32_t> binMark(2 * (size_t)n, 0);  // reused stamp table for ALO void check
  uint32_t binStamp = 0;
  std::vector<Lit> lazyFix;
  char line[128];
  for (uint64_t localRound = 0;; localRound++) {
    encRounds++;
    if (localRound == 0) {
      H.clear();
      S.clear();
      H.reserve(clauses.size());
      for (int i = 0; i < clauses.size(); i++)
        if (reduced(ca[clauses[i]])) H.push_back(tmp);
      S.reserve(softClauses.size());
      for (int i = 0; i < softClauses.size(); i++)
        if (reduced(ca[softClauses[i]])) S.push_back(tmp);
    } else {
      filterInPlace(H);
      filterInPlace(S);
    }
    const size_t origHardSz = H.size();
    const size_t origSoftSz = S.size();
    hocc.build(2 * (size_t)n, H);
    socc.build(2 * (size_t)n, S);
    d1.assign(2 * (size_t)n, 0);
    d2.assign(2 * (size_t)n, 0);
    for (auto& s : S) {
      if (s.size() == 1) d1[toInt(s[0])]++;
      if (s.size() >= 2)
        for (Lit l : s) d2[toInt(l)]++;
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
      constexpr int kMaxLiftMult = 16;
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
        int w;
        bool isConj;
        std::vector<Lit> lits;
      };
      std::vector<LiftSoft> lifts;

      // Pass A: objective-only 2-way Tseitin gates g <-> (l_1 v ... v l_k).
      for (Var v = 0; v < n; v++) {
        if (value(v) != l_Undef || encGone(v) || hasNonUnitSoft[v] || isLifted[v] || usedAsInput[v])
          continue;
        const Lit xv = mkLit(v);
        const int diff = d1[toInt(xv)] - d1[toInt(~xv)];
        if (diff == 0 || std::abs(diff) > kMaxLiftMult) continue;
        for (int pol = 0; pol < 2; pol++) {
          const Lit g = pol == 0 ? xv : ~xv;
          const size_t gi = (size_t)toInt(g), ngi = (size_t)toInt(~g);
          const uint32_t fBeg = hocc.head[ngi], fEnd = hocc.head[ngi + 1];
          if (fEnd - fBeg != 1) continue;
          const int fwdHi = hocc.data[fBeg];
          if (hLifted[fwdHi]) continue;
          const auto& fwd = H[fwdHi];
          if (fwd.size() < 3 || fwd.size() > kMaxLiftClause + 1) continue;
          const size_t k = fwd.size() - 1;
          const uint32_t bBeg = hocc.head[gi], bEnd = hocc.head[gi + 1];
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
          for (uint32_t bi = bBeg; bi < bEnd; bi++) {
            const int bhi = hocc.data[bi];
            if (hLifted[bhi] || H[bhi].size() != 2) {
              okGate = false;
              break;
            }
            const Lit partner = H[bhi][0] == g ? H[bhi][1] : H[bhi][0];
            if (litStamp[toInt(partner)] != st) {
              okGate = false;
              break;
            }
            litStamp[toInt(partner)] = 0;
            matched++;
          }
          if (!okGate || matched != k) continue;
          isLifted[v] = 1;
          hLifted[fwdHi] = 1;
          for (uint32_t bi = bBeg; bi < bEnd; bi++) hLifted[hocc.data[bi]] = 1;
          std::vector<Lit> others;
          others.reserve(k);
          for (Lit q : fwd) {
            if (q == ~g) continue;
            usedAsInput[var(q)] = 1;
            others.push_back(q);
          }
          const int net = d1[gi] - d1[ngi];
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
        int w;
        bool isKH;
        std::vector<Lit> lits;
      };
      std::vector<RelCand> cands;
      std::vector<uint8_t> candMask(n, 0);
      for (Var v = 0; v < n; v++) {
        if (value(v) != l_Undef || encGone(v) || hasNonUnitSoft[v] || isLifted[v] || usedAsInput[v])
          continue;
        const Lit xv = mkLit(v);
        const int wp = d1[toInt(xv)], wn = d1[toInt(~xv)];
        if ((wp > 0) == (wn > 0)) continue;
        const Lit rew = wp > 0 ? xv : ~xv;
        const Lit pen = ~rew;
        const int wa = wp > 0 ? wp : wn;
        if (wa > kMaxLiftMult) continue;
        const size_t ri = (size_t)toInt(rew), pi = (size_t)toInt(pen);
        if (hocc.head[ri + 1] != hocc.head[ri]) continue;
        const uint32_t pBeg = hocc.head[pi], pEnd = hocc.head[pi + 1];
        const size_t pCnt = pEnd - pBeg;
        if (pCnt == 0) continue;
        bool anyUsedH = false;
        for (uint32_t qi = pBeg; qi < pEnd; qi++)
          if (hLifted[hocc.data[qi]]) {
            anyUsedH = true;
            break;
          }
        if (anyUsedH) continue;
        if (pCnt == 1) {
          const auto& cl = H[hocc.data[pBeg]];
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
        } else if (pCnt <= kMaxLiftConj) {
          std::vector<Lit> lits;
          lits.reserve(pCnt);
          st++;
          vst++;
          bool okRel = true;
          for (uint32_t qi = pBeg; qi < pEnd; qi++) {
            const int hi = hocc.data[qi];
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
            if (litStamp[toInt(u)] == st) continue;
            if (varStamp[uv] == vst) {
              okRel = false;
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
        const size_t pi = (size_t)toInt(cand.pen);
        for (uint32_t qi = hocc.head[pi]; qi < hocc.head[pi + 1]; qi++) hLifted[hocc.data[qi]] = 1;
        for (Lit q : cand.lits) usedAsInput[var(q)] = 1;
        lifts.push_back(LiftSoft{cand.w, cand.isKH, std::move(cand.lits)});
        (cand.isKH ? encLiftKH : encLift1H)++;
      }

      // Pass C: install lifted virtual soft clauses onto X via liftSocc (leaving A untouched).
      if (!lifts.empty()) {
        liftSocc.assign(2 * (size_t)n, {});
        for (auto& lf : lifts) {
          for (int rep = 0; rep < lf.w; rep++) {
            if (!lf.isConj) {
              const size_t sz = lf.lits.size();
              const int si = (int)S.size();
              S.push_back(lf.lits);
              if (sz == 1) {
                const int li = toInt(S[si][0]);
                liftSocc[li].push_back(si);
                d1[li]++;
              } else {
                for (Lit q : S[si]) {
                  const int li = toInt(q);
                  liftSocc[li].push_back(si);
                  d2[li]++;
                }
              }
            } else {
              const size_t k = lf.lits.size();
              for (size_t r = 0; r < k; r++) {
                std::vector<Lit> cl;
                cl.reserve(k);
                for (size_t j = 0; j < k; j++) cl.push_back(j == r ? lf.lits[j] : ~lf.lits[j]);
                std::sort(cl.begin(), cl.end());
                const int si = (int)S.size();
                S.push_back(std::move(cl));
                const int li = toInt(lf.lits[r]);
                liftSocc[li].push_back(si);
                d2[li]++;
              }
            }
          }
        }
      }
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
    std::vector<Lit> prefLit;
    std::vector<uint8_t> singleFlipPref;
    if (encLazy && encLazySwap) {
      prefLit.assign(n, lit_Undef);
      singleFlipPref.assign(2 * (size_t)n, 0);
    }
    // On huge pure MaxSAT (H.empty()) formulas in lazy mode, non-strict constraints double
    // encoder/rebuild cost and RSS (~1-3 GB) while rarely firing; keep strict + root units only.
    constexpr int kLazyPureNsVarCap = 200000;
    const bool buildNs = encNs && !(encLazy && H.empty() && n > kLazyPureNsVarCap);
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
      // When g == 0 in lazy mode (including all zero-soft variables), pick the polarity with fewer
      // hard escapes so negative pure literals become root units and escape lists stay minimal.
      const size_t xi = (size_t)toInt(x), nxi = (size_t)toInt(~x);
      const bool dropLiftedH = !isLifted.empty() && !isLifted[v];
      auto escDeg = [&](size_t li) -> size_t {
        if (!dropLiftedH) return hocc.head[li + 1] - hocc.head[li];
        size_t cnt = 0;
        for (uint32_t q = hocc.head[li], qe = hocc.head[li + 1]; q < qe; q++)
          if (!hLifted[hocc.data[q]]) cnt++;
        return cnt;
      };
      const Lit pl = (g > 0 || (g == 0 && (!encLazy || escDeg(nxi) <= escDeg(xi)))) ? x : ~x;
      if (!prefLit.empty()) prefLit[v] = pl;
      // C33 (19 Nov): pass 0 builds Lemma 2.4''s constraint of l_v (strict: the bound d(-l) - d1(l) - 1).
      // With -acdc-nonstrict, pass 1 builds the non-strict constraint of -l_v by the same construction with
      // the bound one higher: on the branch l_v = 1, setting v to -l_v must not satisfy strictly more soft
      // clauses (notes/c33_design.md). A `continue` below ends the pass, not the variable.
      for (int pass = 0; pass < (buildNs ? 2 : 1); pass++) {
        const bool nonstrict = pass == 1;
        const char* tag = nonstrict ? "ns" : "var";
        EncC c;
        c.pref = nonstrict ? ~pl : pl;
        c.ns = nonstrict;
        int d1pos = 0, dneg = 0;
        termTouched.clear();
        auto addTerm = [&](int li) {
          if (termW[li] == 0) termTouched.push_back(li);
          termW[li]++;
        };
        const size_t pi = (size_t)toInt(c.pref), npi = (size_t)toInt(~c.pref);
        for (uint32_t q = socc.head[pi], qe = socc.head[pi + 1]; q < qe; q++) {
          const int i = socc.data[q];
          const std::vector<Lit>& s = S[i];
          if (s.size() == 1)
            d1pos++;
          else if (s.size() == 2)
            addTerm(toInt(~(s[0] == c.pref ? s[1] : s[0])));  // [D = 0] for D = (u) is the literal -u
          else
            c.conj.push_back(i);  // C46: D = S[i] without pref
        }
        if (!liftSocc.empty()) {
          for (int i : liftSocc[pi]) {
            const std::vector<Lit>& s = S[i];
            if (s.size() == 1)
              d1pos++;
            else if (s.size() == 2)
              addTerm(toInt(~(s[0] == c.pref ? s[1] : s[0])));
            else
              c.conj.push_back(i);
          }
        }
        for (uint32_t q = socc.head[npi], qe = socc.head[npi + 1]; q < qe; q++) {
          const int i = socc.data[q];
          const std::vector<Lit>& s = S[i];
          dneg++;
          if (s.size() == 2)
            addTerm(toInt(s[0] == ~c.pref ? s[1] : s[0]));  // [E = 1] for E = (e) is the literal e
          else if (s.size() > 2)
            c.disj.push_back(i);  // C46: E = S[i] without -pref
        }
        if (!liftSocc.empty()) {
          for (int i : liftSocc[npi]) {
            const std::vector<Lit>& s = S[i];
            dneg++;
            if (s.size() == 2)
              addTerm(toInt(s[0] == ~c.pref ? s[1] : s[0]));
            else if (s.size() > 2)
              c.disj.push_back(i);
          }
        }
        int bound = dneg - d1pos - (nonstrict ? 0 : 1);  // C33: the non-strict bound is one higher
        if (!termTouched.empty()) {
          std::sort(termTouched.begin(), termTouched.end());
          for (int li : termTouched) {  // u and -u: one of the two always counts, so the pair lowers the bound by 1
            if ((li & 1) == 0 && termW[li ^ 1] > 0) {
              const int m = std::min(termW[li], termW[li ^ 1]);
              termW[li] -= m;
              termW[li ^ 1] -= m;
              bound -= m;
            }
          }
          c.lits.reserve(termTouched.size());
          for (int li : termTouched) {
            if (termW[li] > 0) {
              c.lits.push_back(std::make_pair(toLit(li), termW[li]));
              termW[li] = 0;
            }
          }
        }
        c.bound = bound;
        bool droppedLiftedH = false;
        if (dropLiftedH) {
          c.esc.reserve(hocc.head[npi + 1] - hocc.head[npi]);
          for (uint32_t q = hocc.head[npi], qe = hocc.head[npi + 1]; q < qe; q++) {
            const int hi = hocc.data[q];
            if (!hLifted[hi]) c.esc.push_back(hi);
            else droppedLiftedH = true;
          }
        } else {
          c.esc.assign(hocc.data.begin() + hocc.head[npi], hocc.data.begin() + hocc.head[npi + 1]);
        }
        c.pureSingle = !droppedLiftedH &&
                       (liftSocc.empty() || (liftSocc[pi].empty() && liftSocc[npi].empty()));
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
    std::vector<char> binRes;
    // Skip dead-escape UP probing (and its ask/shuffle overhead) in dormant and lazy modes.
    if (!encDormant()) {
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
      const bool longNeeded = !(encMaxDelay >= 0 && encDelayBase(it.c) + binLeft > (int64_t)encMaxDelay);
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
      if (!encDormant() && !c.esc.empty()) {  // C18, step 7c: the escapes that unit propagation refutes are left out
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
        bool alo = false;
        if (anyBin) {
          const size_t pi = (size_t)toInt(c.pref);
          for (uint32_t q = hocc.head[pi], qe = hocc.head[pi + 1]; q < qe; q++) {
            const int i = hocc.data[q];
            bool all = H[i].size() >= 2;
            for (Lit l : H[i])
              if (l != c.pref && binMark[toInt(~l)] != binStamp) {
                all = false;
                break;
              }
            if (all) {
              alo = true;
              break;
            }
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
          const size_t pi = (size_t)toInt(c.pref);
          for (uint32_t q = hocc.head[pi], qe = hocc.head[pi + 1]; q < qe; q++) {
            const int i = hocc.data[q];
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
        snprintf(line, sizeof line, "c acdc-enc %s %d %s pref %d bound %d\n", tag, v + 1, kind, dimacs(c.pref),
                 bound);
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
      std::sort(pairs.begin(), pairs.end());
      pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
      auto hLen = [&](size_t li) -> size_t { return hocc.head[li + 1] - hocc.head[li]; };
      auto pairDeg = [&](const std::pair<int, int>& p) -> size_t {
        return hLen((size_t)p.first) + hLen((size_t)(p.first ^ 1)) +
               hLen((size_t)p.second) + hLen((size_t)(p.second ^ 1));
      };
      std::sort(pairs.begin(), pairs.end(), [&](const std::pair<int, int>& x, const std::pair<int, int>& y) {
        const size_t dx = pairDeg(x), dy = pairDeg(y);
        return dx != dy ? dx < dy : x < y;
      });
      if (pairs.size() > kMaxSwapPairs) pairs.resize(kMaxSwapPairs);

      struct SwapCand {
        int64_t delay;
        int bound;
        bool nonstrict;
        Lit src, dst;
        std::vector<std::pair<Lit, int>> lits;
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
        for (int dir = 0; dir < 2; dir++) {
          const Lit src = (dir == 0) ? b : a;
          const Lit dst = (dir == 0) ? a : b;
          const bool nonstrict = (dir == 0) ? (pa != a) : (pa != ~a);
          if (nonstrict && !encNs) continue;
          const size_t siSrc = (size_t)toInt(src), siNotSrc = (size_t)toInt(~src);
          const size_t siDst = (size_t)toInt(dst), siNotDst = (size_t)toInt(~dst);
          if (swapFixed[siNotSrc]) continue;
          const bool dstHasOrigSoft = (socc.head[siDst + 1] > socc.head[siDst]);
          const size_t dstHLen = hLen(siDst), srcHLen = hLen(siSrc);
          if (!dstHasOrigSoft && (dstHLen == 0 || srcHLen == 0)) continue;

          hTautId++;
          swapWork += dstHLen + srcHLen;
          for (uint32_t q = hocc.head[siDst], qe = hocc.head[siDst + 1]; q < qe; q++)
            hTaut[hocc.data[q]] = hTautId;
          bool sharedHard = false;
          for (uint32_t q = hocc.head[siSrc], qe = hocc.head[siSrc + 1]; q < qe; q++) {
            if (hTaut[hocc.data[q]] == hTautId) {
              sharedHard = true;
              break;
            }
          }
          if (!dstHasOrigSoft && !sharedHard) continue;
          forcedId++;
          swapWork += hLen(siNotSrc);
          for (uint32_t q = hocc.head[siNotSrc], qe = hocc.head[siNotSrc + 1]; q < qe; q++) {
            const int hi = hocc.data[q];
            hTaut[hi] = hTautId;
            if (H[hi].size() == 2) {
              const Lit r = H[hi][0] == ~src ? H[hi][1] : H[hi][0];
              forcedSt[toInt(r)] = forcedId;
            }
          }

          extList.clear();
          hSeenId++;
          bool impossible = false;
          bool tooManyEsc = false;
          bool droppedAnyForced = false;
          auto scanEscRange = [&](size_t li, bool fromNotDst) {
            swapWork += hLen(li);
            for (uint32_t q = hocc.head[li], qe = hocc.head[li + 1]; q < qe; q++) {
              const int hi = hocc.data[q];
              if (hTaut[hi] == hTautId || hSeen[hi] == hSeenId) continue;
              hSeen[hi] = hSeenId;
              const auto& cl = H[hi];
              bool blockedBySrc = false;
              bool allForcedFalse = true;
              bool hasNotDstLit = fromNotDst;
              for (Lit l : cl) {
                if (l == src) continue;
                if (l == ~dst) {
                  hasNotDstLit = true;
                  continue;
                }
                if (forcedSt[toInt(l)] == forcedId) {
                  blockedBySrc = true;
                  break;
                }
                if (forcedSt[toInt(~l)] != forcedId) allForcedFalse = false;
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
          scanEscRange(siSrc, false);
          if (!impossible && !tooManyEsc) scanEscRange(siNotDst, true);
          if (impossible || tooManyEsc) continue;

          auto& bucket = perSrc[siSrc];
          if (!extList.empty() && bucket.size() >= kMaxSwapsPerSrc &&
              (int64_t)extList.size() > bucket.back().delay) {
            continue;
          }

          int d1pos = 0, dneg = 0;
          termTouched.clear();
          auto addSwapTerm = [&](int li) {
            if (termW[li] == 0) termTouched.push_back(li);
            termW[li]++;
          };
          swapConj.clear();
          swapDisj.clear();
          sSeenId++;
          auto scanSoftRange = [&](size_t li) {
            swapWork += socc.head[li + 1] - socc.head[li];
            for (uint32_t q = socc.head[li], qe = socc.head[li + 1]; q < qe; q++) {
              const int si = socc.data[q];
              if (sSeen[si] == sSeenId) continue;
              sSeen[si] = sSeenId;
              const auto& cl = S[si];
              bool hasZ = false, hasNZ = false, hasDstLit = false, hasNotDstLit = false;
              restBuf.clear();
              for (Lit l : cl) {
                if (l == dst) {
                  hasZ = true;
                  hasDstLit = true;
                } else if (l == ~src) {
                  hasZ = true;
                } else if (l == src) {
                  hasNZ = true;
                } else if (l == ~dst) {
                  hasNZ = true;
                  hasNotDstLit = true;
                } else {
                  restBuf.push_back(l);
                }
              }
              if (hasZ && hasNZ) continue;
              if (hasZ) {
                if (restBuf.empty())
                  d1pos++;
                else if (restBuf.size() == 1)
                  addSwapTerm(toInt(~restBuf[0]));
                else
                  swapConj.emplace_back(si, hasDstLit);
              } else {
                dneg++;
                if (restBuf.size() == 1)
                  addSwapTerm(toInt(restBuf[0]));
                else if (restBuf.size() >= 2)
                  swapDisj.emplace_back(si, hasNotDstLit);
              }
            }
          };
          scanSoftRange(siDst);
          scanSoftRange(siNotSrc);
          scanSoftRange(siSrc);
          scanSoftRange(siNotDst);

          int bound = dneg - d1pos - (nonstrict ? 0 : 1);
          EncC tmpC;
          tmpC.pref = ~src;
          tmpC.ns = nonstrict;
          if (!termTouched.empty()) {
            std::sort(termTouched.begin(), termTouched.end());
            for (int li : termTouched) {
              if ((li & 1) == 0 && termW[li ^ 1] > 0) {
                const int m = std::min(termW[li], termW[li ^ 1]);
                termW[li] -= m;
                termW[li ^ 1] -= m;
                bound -= m;
              }
            }
            tmpC.lits.reserve(termTouched.size());
            for (int li : termTouched) {
              if (termW[li] > 0) {
                tmpC.lits.emplace_back(toLit(li), termW[li]);
                termW[li] = 0;
              }
            }
          }
          tmpC.bound = bound;
          long total = (long)swapConj.size() + (long)swapDisj.size();
          for (const auto& t : tmpC.lits) total += t.second;
          if (bound >= 0 && total <= bound) continue;

          if (bound < 0 && extList.empty()) {
            swapFixed[siNotSrc] = 1;
            fix.push_back(tmpC.pref);
            encSwapUnits++;
            continue;
          }
          if (bound < 0 && !sharedHard && !droppedAnyForced && singleFlipPref[siNotSrc]) continue;

          for (const auto& sc : swapConj) tmpC.conj.push_back(sc.first);
          for (const auto& sd : swapDisj) tmpC.disj.push_back(sd.first);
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

          if (!extList.empty()) {
            binEscId++;
            bool anyBinEsc = false;
            for (const auto& ex : extList) {
              Lit onlyR = lit_Undef;
              int rcnt = 0;
              for (Lit l : H[ex.first]) {
                if (l == src || l == ~dst) continue;
                onlyR = l;
                if (++rcnt > 1) break;
              }
              if (rcnt == 1) {
                binEscSt[toInt(onlyR)] = binEscId;
                anyBinEsc = true;
              }
            }
            if (anyBinEsc) {
              bool alo = false;
              for (uint32_t q = hocc.head[siNotSrc], qe = hocc.head[siNotSrc + 1]; q < qe; q++) {
                const int hi = hocc.data[q];
                if (H[hi].size() < 2) continue;
                bool all = true;
                for (Lit l : H[hi])
                  if (l != ~src && binEscSt[toInt(~l)] != binEscId) {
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
          if (bucket.empty()) touchedSrc.push_back((int)siSrc);
          bucket.push_back(std::move(cand));
          std::sort(bucket.begin(), bucket.end(), candBetter);
          if (bucket.size() > kMaxSwapsPerSrc) bucket.pop_back();
        }
      }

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
            for (Lit l : H[ex.first])
              if (l != src && l != ~dst) hv.push_back(l);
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
            c.conj.push_back(osi);
            continue;
          }
          std::vector<Lit> sv;
          sv.reserve(S[osi].size());
          sv.push_back(~src);
          for (Lit l : S[osi])
            if (l != dst && l != ~src) sv.push_back(l);
          std::sort(sv.begin(), sv.end());
          const int nsi = (int)S.size();
          S.push_back(std::move(sv));
          c.conj.push_back(nsi);
        }
        c.disj.reserve(cand.swapDisj.size());
        for (const auto& sd : cand.swapDisj) {
          const int osi = sd.first;
          if (!sd.second) {
            c.disj.push_back(osi);
            continue;
          }
          std::vector<Lit> sv;
          sv.reserve(S[osi].size());
          sv.push_back(src);
          for (Lit l : S[osi])
            if (l != src && l != ~dst) sv.push_back(l);
          std::sort(sv.begin(), sv.end());
          const int nsi = (int)S.size();
          S.push_back(std::move(sv));
          c.disj.push_back(nsi);
        }
        (cand.nonstrict ? ns : cs).push_back(std::move(c));
        encSwapCons++;
      }
      }
      }
    }
    lap(3);
    if (encDormant() && !encLazy) {  // dormant warm mode: no literal set at level 0
      encEscDead = deadRound;
      encDormUnits.insert(encDormUnits.end(), fix.begin(), fix.end());
      break;
    }
    if (fix.empty()) {  // the last round: its constraints are written / stored lazily
      encEscDead = deadRound;
      break;
    }
    if (hitRoundCap) {  // cap cascading unit-only rounds in lazy mode
      encEscDead = deadRound;
      lazyFix.swap(fix);
      break;
    }
    H.resize(origHardSz);  // drop round-local virtual escape/lifted clauses before next round's filterInPlace
    S.resize(origSoftSz);
    if (!applyUnits(fix)) return ok = false;
    lap(4);
  }
  // Release round-loop scratch tables before selection, writing, inlining, and flushing.
  hocc.release();
  socc.release();
  std::vector<int>().swap(d1);
  std::vector<int>().swap(d2);
  std::vector<int>().swap(termW);
  std::vector<int>().swap(termTouched);
  std::vector<uint32_t>().swap(binMark);
  std::vector<Lit>().swap(carryLits);
  std::vector<CarryRec>().swap(carry);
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
  if (encBudget > 0 || encMaxDelay >= 0 || encLazy)  // C20, steps 3 and 4: the delay gate, then the budget
    encSelect(cs, H, S, encBudget, false);
  if (encNs) {  // C33: the non-strict constraints, by the same gate and order, within a budget of their own
    encNsBuilt = ns.size();
    if (encNsBudget > 0 || encMaxDelay >= 0 || encLazy) encSelect(ns, H, S, encNsBudget, true);
    encNsKept = ns.size();
    cs.insert(cs.end(), std::make_move_iterator(ns.begin()), std::make_move_iterator(ns.end()));
    std::vector<EncC>().swap(ns);
  }
  if (encLazy) {
    lazyInit(cs, lazyFix, H, S);
    if (lazyCons.empty() && encUnits == 0) {
      // Zero-ACDC fallback: avoid perturbing lookahead tie-breaking when ACDC found nothing.
      acdcLkCache = false;
      acdcLkOrder = false;
    }
    encTime += cpuTime() - t0;
    return true;
  }
  lap(5);
  encBuffering = true;  // C18, step 7b: the clauses go to a buffer until encInline and encFlush

  encEscLit.clear();  // C51 (24 Nov): an entry only for the clauses with escapes, freed after the constraints
  encChainExtraClauses = encChainExtraVars = 0;
  {
    EncShare share;
    encShare = &share;
    {
      std::vector<const EncC*> all;
      all.reserve(cs.size());
      for (auto& c : cs) all.push_back(&c);
      encWriteEscapes(all, H);
      encWriteDisjTerms(all, S);
    }
    lap(6);
    // The constraints: a guard G = (l, escapes); then the one clause G, or a counting form with G.
    for (auto& c : cs) encWriteOne(c, H, S);
    lap(7);
    encShare = nullptr;
  }
  std::unordered_map<int, std::vector<Lit>>().swap(encEscLit);  // C51 (24 Nov): not read again

  // C18, step 7b (15 Nov): the auxiliary variables that MaxCDCL's elimination would remove are
  // written out (encInline); the others become solver variables and the clauses go to MaxCDCL
  // (encFlush). MaxCDCL's ratio of clauses to variables counts each soft clause of two or more
  // literals as a clause and a soft literal.
  encBuffering = false;
  const uint64_t hSize = H.size();
  uint64_t softLong = 0;
  for (auto& c : S) softLong += c.size() >= 2;
  // Release H, S, and cs before peak-memory inlining and flushing into ca.
  std::vector<std::vector<Lit>>().swap(H);
  std::vector<std::vector<Lit>>().swap(S);
  std::vector<EncC>().swap(cs);
  encInline(hSize + softLong, (uint64_t)n + softLong);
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
  std::vector<std::pair<int, int>> at;  // (hard clause, position)
  for (size_t ci = 0; ci < cs.size(); ci++)
    for (int i : cs[ci]->esc)
      if (H[i].size() >= 3)
        at.push_back(std::make_pair(i, encPosInSorted(H[i], ~cs[ci]->pref)));
  std::sort(at.begin(), at.end());
  at.erase(std::unique(at.begin(), at.end()), at.end());
  std::vector<Lit> tmpR;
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
      for (size_t q = 0; q < P.size(); q++) {
        const int p = P[q];
        Lit u = lit_Undef;
        if (encShare) {
          tmpR.clear();
          tmpR.reserve((size_t)(m - 1));
          for (int j = 0; j < m; j++)
            if (j != p) tmpR.push_back(h[j]);
          const uint64_t hr = encHashLits(tmpR.data(), tmpR.size());
          u = encShare->escIntern.find(tmpR.data(), (uint32_t)tmpR.size(), hr);
          if (u != lit_Undef) {
            encEscReused++;
          } else {
            u = encNewAux(true, 'e');  // escape: "R all false"
            encEscAux++;
            for (Lit r : tmpR) encAddBin(~u, ~r);
            encShare->escIntern.insert(tmpR.data(), (uint32_t)tmpR.size(), hr, u);
          }
        } else {
          u = encNewAux(true, 'e');  // escape: "R all false"
          encEscAux++;
          for (int j = 0; j < m; j++)
            if (j != p) encAddBin(~u, ~h[j]);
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
      auto put = [&](Lit a, Lit b, int) {  // a clause of two literals
        encAddBin(a, b);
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

// Prefix/suffix chains for long disjunctive soft-clause terms (dual of encWriteEscapes).
// For each soft clause S[i] of length >= 3 used by non-direct-b0 constraints at positions P,
// when chainCost < pairCost we build pre-inlined upward prefix/suffix chains into
// encShare->disjChainLit[i][p] (roleTrue = false, matching t_p: some s[j] for j != p true => t_p).
void Solver::encWriteDisjTerms(const std::vector<const EncC*>& cs, const std::vector<std::vector<Lit>>& S) {
  if (!encShare) return;
  std::vector<std::pair<int, int>> at;  // (soft clause, position of ~pref)
  for (size_t ci = 0; ci < cs.size(); ci++) {
    const EncC& c = *cs[ci];
    if (c.bound < 0 || c.disj.empty()) continue;
    if (c.esc.empty() && c.bound / encGcdOf(c) == 0) continue;  // direct-emit fast path
    for (int i : c.disj)
      if (S[i].size() >= 3) at.push_back(std::make_pair(i, encPosInSorted(S[i], ~c.pref)));
  }
  if (at.empty()) return;
  std::sort(at.begin(), at.end());
  at.erase(std::unique(at.begin(), at.end()), at.end());
  for (size_t a = 0; a < at.size();) {
    size_t z = a;
    while (z < at.size() && at[z].first == at[a].first) z++;
    const int i = at[a].first;
    const std::vector<Lit>& s = S[i];
    const int m = (int)s.size();
    std::vector<int> P;
    P.reserve(z - a);
    for (size_t q = a; q < z; q++) P.push_back(at[q].second);
    a = z;
    const int lo = P.front(), hi = P.back();
    const long pairCost = (long)P.size() * m;  // per position: 1 variable, m - 1 clauses
    const int nPre = std::max(0, hi - 1), nSuf = std::max(0, m - 2 - lo);
    long chainCost = 3L * (nPre + nSuf) + (long)P.size();
    for (int p : P) chainCost += (p >= 1) + (p <= m - 2);
    if (pairCost <= chainCost) continue;  // handled per-term via encShare->disjIntern
    encDisjChain++;
    auto& slot = encShare->disjChainLit[i];
    slot.assign(m, lit_Undef);
    std::vector<int> qAt(m, -1);
    for (size_t q = 0; q < P.size(); q++) qAt[P[q]] = (int)q;
    std::vector<char> keepPre(m, 0), keepSuf(m, 0);
    int kept = 0;
    for (int j = 1, xs = 2; j <= hi - 1; j++) {
      if ((j < hi - 1) + (qAt[j + 1] >= 0) == 2 && xs >= 3) {
        keepPre[j] = 1;
        kept++;
        xs = 2;
      } else
        xs++;
    }
    for (int j = m - 2, xs = 2; j >= lo + 1; j--) {
      if ((j > lo + 1) + (qAt[j - 1] >= 0) == 2 && xs >= 3) {
        keepSuf[j] = 1;
        kept++;
        xs = 2;
      } else
        xs++;
    }
    std::vector<Lit> Pre(m, lit_Undef), Suf(m, lit_Undef), T(P.size(), lit_Undef);
    for (int j = 1; j <= hi - 1; j++)
      if (keepPre[j]) Pre[j] = encNewAux(false, 'c');
    for (int j = m - 2; j >= lo + 1; j--)
      if (keepSuf[j]) Suf[j] = encNewAux(false, 'c');
    for (size_t q = 0; q < P.size(); q++) {
      T[q] = encNewAux(false, 't');
      slot[P[q]] = T[q];
    }
    encTermAux += (uint64_t)(nPre + nSuf) + P.size();
    encInlineChain += (uint64_t)(nPre + nSuf - kept);
    int64_t made = 0, before = 2 * (int64_t)(nPre + nSuf);
    for (int p : P) before += (p >= 1) + (p <= m - 2);
    auto put = [&](Lit aLit, Lit bLit) {
      encAddBin(aLit, bLit);
      made++;
    };
    std::vector<Lit> X;
    if (hi - 1 >= 1) X = {~s[0], ~s[1]};
    for (int j = 1; j <= hi - 1; j++) {
      const int q = qAt[j + 1];
      if (keepPre[j]) {
        for (size_t k = X.size(); k-- > 0;) put(X[k], Pre[j]);
        if (q >= 0) put(T[q], ~Pre[j]);
        X = {~Pre[j], ~s[j + 1]};
      } else {
        if (q >= 0)
          for (size_t k = X.size(); k-- > 0;) put(X[k], T[q]);
        if (j < hi - 1) X.push_back(~s[j + 1]);
      }
    }
    X.clear();
    if (m - 2 >= lo + 1) X = {~s[m - 1], ~s[m - 2]};
    for (int j = m - 2; j >= lo + 1; j--) {
      const int q = qAt[j - 1];
      if (keepSuf[j]) {
        for (size_t k = X.size(); k-- > 0;) put(X[k], Suf[j]);
        if (q >= 0) put(T[q], ~Suf[j]);
        X = {~Suf[j], ~s[j - 1]};
      } else {
        if (q >= 0)
          for (size_t k = X.size(); k-- > 0;) put(X[k], T[q]);
        if (j > lo + 1) X.push_back(~s[j - 1]);
      }
    }
    if (qAt[1] >= 0) put(T[qAt[1]], ~s[0]);
    if (qAt[m - 2] >= 0) put(T[qAt[m - 2]], ~s[m - 1]);
    encChainExtraClauses += before - made;
    encChainExtraVars += nPre + nSuf - kept;
  }
}

// C47 step 2 (23 Nov): encInit's writer of one constraint, a function of its own since a candidate written alone
// (encTrialSize) shares it: the guard G = (l, escapes); then the one clause G, or a counting form with G.
void Solver::encWriteOne(const EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S) {
  // The generalized totalizer over (literal, weight) inputs, cut at K = b + 1, upward clauses only,
  // the root reduced to its output K (c18_sizes.py, gte_build). Uses a flat direct-indexed lookup
  // table for K <= 65536 and hash-consed subtree sharing across constraints via encShare.
  auto gte = [&](const std::vector<std::pair<Lit, int>>& in, int b) -> Lit {
    const int K = b + 1;
    std::vector<Lit> valLit;
    std::vector<int> touched;
    if (K <= 65536) valLit.assign((size_t)K + 1, lit_Undef);
    std::vector<int64_t> prefW(in.size() + 1, 0);
    for (size_t i = 0; i < in.size(); i++) prefW[i + 1] = prefW[i] + in[i].second;
    using NodeOut = EncNodeOut;
    std::function<NodeOut(int, int, bool)> node = [&](int lo, int hi, bool root) -> NodeOut {
      NodeOut out;
      if (hi - lo == 1) {
        out.emplace_back(std::min(in[lo].second, K), in[lo].first);
        return out;
      }
      const bool isUnit = (in[lo].second == 1 && in[hi - 1].second == 1);
      std::vector<Lit> unitKey;
      EncWeightedKey weightedKey;
      if (encShare) {
        if (isUnit) {
          unitKey.reserve((size_t)(hi - lo));
          for (int idx = lo; idx < hi; idx++) unitKey.push_back(in[idx].first);
          auto it = encShare->unitGteCache.find(unitKey);
          if (it != encShare->unitGteCache.end()) {
            if (root) {
              if (K <= (int)it->second.size()) {
                assert(it->second[K - 1].first == K);
                encGteReused++;
                out.emplace_back(K, it->second[K - 1].second);
                return out;
              }
            } else {
              const int need = std::min(hi - lo, K);
              if ((int)it->second.size() >= need) {
                encGteReused++;
                out.assign(it->second.begin(), it->second.begin() + need);
                return out;
              }
            }
          }
          if (root) {
            EncUnitRootKey rk{unitKey, K};
            auto itr = encShare->unitGteRootCache.find(rk);
            if (itr != encShare->unitGteRootCache.end()) {
              encGteReused++;
              out.emplace_back(K, itr->second);
              return out;
            }
          }
        } else {
          const int64_t subSum = prefW[hi] - prefW[lo];
          const int effK = root ? K : (int)std::min<int64_t>((int64_t)K, subSum);
          weightedKey.items.assign(in.begin() + lo, in.begin() + hi);
          weightedKey.K = effK;
          weightedKey.root = root;
          auto it = encShare->weightedGteCache.find(weightedKey);
          if (it != encShare->weightedGteCache.end()) {
            encGteReused++;
            return it->second;
          }
        }
      }
      const int mid = (lo + hi) / 2;
      NodeOut A = node(lo, mid, false), C = node(mid, hi, false);
      if (K <= 65536) {
        touched.clear();
        for (size_t ia = 0; ia <= A.size(); ia++) {
          const int af = ia ? A[ia - 1].first : 0;
          const Lit al = ia ? A[ia - 1].second : lit_Undef;
          for (size_t ic = 0; ic <= C.size(); ic++) {
            const int cf = ic ? C[ic - 1].first : 0;
            if (af == 0 && cf == 0) continue;
            const int val = std::min(af + cf, K);
            if (root && val < K) continue;
            Lit o = valLit[val];
            if (o == lit_Undef) {
              o = encNewAux(false, 'k');
              valLit[val] = o;
              touched.push_back(val);
            }
            if (af && cf) encAddTern(~al, ~C[ic - 1].second, o);
            else if (af) encAddBin(~al, o);
            else encAddBin(~C[ic - 1].second, o);
          }
        }
        std::sort(touched.begin(), touched.end());
        out.reserve(touched.size());
        for (int v : touched) {
          out.emplace_back(v, valLit[v]);
          valLit[v] = lit_Undef;
        }
      } else {
        std::map<int, Lit> mp;
        for (size_t ia = 0; ia <= A.size(); ia++) {
          const int af = ia ? A[ia - 1].first : 0;
          const Lit al = ia ? A[ia - 1].second : lit_Undef;
          for (size_t ic = 0; ic <= C.size(); ic++) {
            const int cf = ic ? C[ic - 1].first : 0;
            if (af == 0 && cf == 0) continue;
            const int val = std::min(af + cf, K);
            if (root && val < K) continue;
            auto it = mp.find(val);
            if (it == mp.end()) it = mp.emplace(val, encNewAux(false, 'k')).first;
            if (af && cf) encAddTern(~al, ~C[ic - 1].second, it->second);
            else if (af) encAddBin(~al, it->second);
            else encAddBin(~C[ic - 1].second, it->second);
          }
        }
        out.assign(mp.begin(), mp.end());
      }
      if (encShare) {
        if (isUnit) {
          if (root) {
            if (!out.empty()) {
              assert(out[0].first == K);
              encShare->unitGteRootCache.emplace(EncUnitRootKey{std::move(unitKey), K}, out[0].second);
            }
          } else {
            auto& slot = encShare->unitGteCache[std::move(unitKey)];
            if (out.size() > slot.size()) slot = out;
          }
        } else {
          encShare->weightedGteCache.emplace(std::move(weightedKey), out);
        }
      }
      return out;
    };
    NodeOut root = node(0, (int)in.size(), true);
    for (const auto& kv : root)
      if (kv.first == K) return kv.second;
    return lit_Undef;
  };

  vec<Lit> G, ps;
  G.push(c.pref);
  for (int i : c.esc) {
    const std::vector<Lit>& h = H[i];
    if (h.size() == 2)
      G.push(h[0] == ~c.pref ? ~h[1] : ~h[0]);  // R = (r) all false: -r
    else {
      auto e = encEscLit.find(i);  // C51: written by encWriteEscapes for every escape of three or more literals
      assert(e != encEscLit.end());
      G.push(e->second[encPosInSorted(h, ~c.pref)]);
    }
  }
  if (c.bound < 0) {
    encPref++;
    G.copyTo(ps);
    encAddClause(ps);
    return;
  }
  const int gd = encGcdOf(c);
  const int b = c.bound / gd;
  encCounting++;
  // Direct-emit fast path for b == 0 without escapes: skips creating and immediately inlining
  // millions of throwaway term auxiliary variables.
  if (b == 0 && c.esc.empty()) {
    encFormPlain++;
    encDirectB0++;
    for (const auto& t : c.lits) encAddBin(c.pref, ~t.first);
    for (int i : c.conj) {
      ps.clear();
      ps.push(c.pref);
      for (Lit d : S[i])
        if (d != c.pref) ps.push(d);
      encAddClause(ps);
    }
    for (int i : c.disj) {
      for (Lit e : S[i])
        if (e != ~c.pref) encAddBin(c.pref, ~e);
    }
    return;
  }
  std::vector<std::pair<Lit, int>> in(c.lits.begin(), c.lits.end());
  in.reserve(c.lits.size() + c.conj.size() + c.disj.size());
  std::vector<Lit> tmpTerm;
  for (int i : c.conj) {  // t, true once every literal of D is false (C46: D = S[i] without pref)
    Lit t = lit_Undef;
    if (encShare) {
      tmpTerm.clear();
      tmpTerm.reserve(S[i].size() - 1);
      for (Lit d : S[i])
        if (d != c.pref) tmpTerm.push_back(d);
      const uint64_t ht = encHashLits(tmpTerm.data(), tmpTerm.size());
      t = encShare->conjIntern.find(tmpTerm.data(), (uint32_t)tmpTerm.size(), ht);
      if (t != lit_Undef) {
        encTermReused++;
      } else {
        t = encNewAux(false, 't');  // term: upward
        encTermAux++;
        ps.clear();
        ps.push(t);
        for (Lit d : tmpTerm) ps.push(d);
        encAddClause(ps);
        encShare->conjIntern.insert(tmpTerm.data(), (uint32_t)tmpTerm.size(), ht, t);
      }
    } else {
      t = encNewAux(false, 't');  // term: upward
      encTermAux++;
      ps.clear();
      ps.push(t);
      for (Lit d : S[i])
        if (d != c.pref) ps.push(d);
      encAddClause(ps);
    }
    in.push_back(std::make_pair(t, 1));
  }
  for (int i : c.disj) {  // t, true once a literal of E is true (C46: E = S[i] without -pref)
    Lit t = lit_Undef;
    if (encShare) {
      auto itc = encShare->disjChainLit.find(i);
      if (itc != encShare->disjChainLit.end()) {
        t = itc->second[encPosInSorted(S[i], ~c.pref)];
        assert(t != lit_Undef);
      }
    }
    if (t == lit_Undef) {
      if (encShare) {
        tmpTerm.clear();
        tmpTerm.reserve(S[i].size() - 1);
        for (Lit e : S[i])
          if (e != ~c.pref) tmpTerm.push_back(e);
        const uint64_t ht = encHashLits(tmpTerm.data(), tmpTerm.size());
        t = encShare->disjIntern.find(tmpTerm.data(), (uint32_t)tmpTerm.size(), ht);
        if (t != lit_Undef) {
          encTermReused++;
        } else {
          t = encNewAux(false, 't');  // term: upward
          encTermAux++;
          for (Lit e : tmpTerm) encAddBin(~e, t);
          encShare->disjIntern.insert(tmpTerm.data(), (uint32_t)tmpTerm.size(), ht, t);
        }
      } else {
        t = encNewAux(false, 't');  // term: upward
        encTermAux++;
        for (Lit e : S[i]) {
          if (e == ~c.pref) continue;
          encAddBin(~e, t);
        }
      }
    }
    in.push_back(std::make_pair(t, 1));
  }
  for (auto& t : in) t.second /= gd;
  std::sort(in.begin(), in.end(), [](const std::pair<Lit, int>& a, const std::pair<Lit, int>& q) {
    return a.second != q.second ? a.second > q.second : a.first < q.first;
  });
  std::vector<int> wd;
  wd.reserve(in.size());
  for (auto& t : in) wd.push_back(t.second);
  const long nIn = (long)in.size();
  const int form = c.form >= 0 ? c.form : encChooseForm(wd, b).form;  // 0 plain, 1 sequential counter, 2 totalizer
  assert(c.form < 0 || c.form == encChooseForm(wd, b).form);
  if (form == 0) {
    encFormPlain++;
    std::vector<long> suffix(nIn + 1, 0);
    for (long i = nIn - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + wd[i];
    std::vector<int> chosen;
    std::vector<std::vector<int>> sets;
    uint64_t count = 0;
    encCovers(wd, suffix, b, 0, 0, chosen, sets, count, PLAIN_CAP);
    for (auto& set : sets) {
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
    auto clGuard = [&](Lit a, Lit bLit) {
      ps.clear();
      ps.push(a);
      ps.push(bLit);
      for (int t = 0; t < G.size(); t++) ps.push(G[t]);
      encAddClause(ps);
    };
    encAddBin(~in[0].first, s[0][1]);
    for (int j = 2; j <= k; j++) {
      ps.clear();
      ps.push(~s[0][j]);
      encAddClause(ps);
    }
    for (long i = 1; i + 1 < nIn; i++) {
      encAddBin(~in[i].first, s[i][1]);
      encAddBin(~s[i - 1][1], s[i][1]);
      for (int j = 2; j <= k; j++) {
        encAddTern(~in[i].first, ~s[i - 1][j - 1], s[i][j]);
        encAddBin(~s[i - 1][j], s[i][j]);
      }
      clGuard(~in[i].first, ~s[i - 1][k]);
    }
    clGuard(~in[nIn - 1].first, ~s[nIn - 2][k]);
  } else {
    encFormGte++;
    Lit o = gte(in, b);
    assert(o != lit_Undef);
    G.copyTo(ps);
    ps.push(~o);
    encAddClause(ps);
  }
}

int Solver::encGcdOf(const EncC& c) const {
  if (c.gcd > 0) return c.gcd;
  int gd = 0;
  for (auto& t : c.lits) gd = encGcd(gd, t.second);
  if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
  if (gd <= 0) gd = 1;  // no term: such a constraint is void and never reaches the gate
  c.gcd = gd;
  return gd;
}

// C51 (23 Nov): a constraint's delay without its escapes, as encSelect's gate counts it (the gate adds one per
// escape left): 0 with a negative bound, else the bound over the gcd of the terms' weights, plus 1. encInit uses
// it to leave untested the longer escapes of a constraint that the gate drops whatever they give.
int64_t Solver::encDelayBase(const EncC& c) const {
  if (c.bound < 0) return 0;
  return c.bound / encGcdOf(c) + 1;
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
                       const std::vector<std::vector<Lit>>& S, double budget, bool ns) {
  const size_t nSoft = S.size();  // C46: S itself, since the long terms are indices into it
  std::vector<int> w;
  // The estimated size of a constraint's encoding: one clause, or the form encChooseForm chooses, as
  // the writer in encInit does; plus the terms' variables and clauses, and the long escapes as pairs.
  auto estimate = [&](EncC& c) -> uint64_t {
    uint64_t esc = 0;
    for (int i : c.esc)
      if (H[i].size() >= 3) esc += H[i].size();  // as a pair: one variable and m - 1 clauses
    if (c.bound < 0) return 1 + esc;
    uint64_t terms = 0;
    const int gd = encGcdOf(c);
    const int b = c.bound / gd;
    terms += 2 * (uint64_t)c.conj.size();  // a variable and its clause
    for (int i : c.disj) terms += S[i].size();  // a variable and one clause per literal of E (C46: S[i] without -pref)
    const size_t nTerms = c.lits.size() + c.conj.size() + c.disj.size();
    if (b == 0 && nTerms <= PLAIN_CAP) {
      // Every scaled term weight is >= 1 > 0, so plain has exactly nTerms singleton covers,
      // matching encChooseForm(w, 0) in O(1) without sorting or walking encGteCount.
      c.form = 0;
      return (uint64_t)nTerms + terms + esc;
    }
    w.clear();
    w.reserve(nTerms);
    for (auto& t : c.lits) w.push_back(t.second / gd);
    w.insert(w.end(), c.conj.size() + c.disj.size(), 1);
    std::stable_sort(w.begin(), w.end(), [](int a, int q) { return a > q; });
    const EncForm f = encChooseForm(w, b);
    c.form = f.form;
    return f.size + terms + esc;
  };
  auto delay = [&](const EncC& c) -> int {  // the literals to set before c can act
    return (int)(encDelayBase(c) + (int64_t)c.esc.size());  // C51: the base shared with encInit's escape tests
  };
  encDelayBound = encMaxDelay;  // C21: -acdc-delay-log, which could raise it to floor(log2 n), was removed
  const bool gateOn = !(encGateHardOnly && H.empty());  // C20, step 6: without hard clauses, no gate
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

    // Safety cap for ungated lazy mode (encDelayBound < 0, e.g. H.empty() with -acdc-gate-hard-only):
    // drop hopelessly wide Tier-2 constraints (especially over multi-literal soft clauses, conj+disj > 0)
    // whose watches churn without firing (e.g. ramsey-numbers deg=306, circuit-debugging hub deg=49k).
    constexpr int64_t kLazyUngatedMaxDelay = 32;
    constexpr int64_t kLazyUngatedMaxMultiDelay = 16;

    std::vector<EncC> kept;
    kept.reserve(cs.size());
    for (size_t i = 0; i < cs.size(); i++) {
      const int64_t base = encDelayBase(cs[i]);
      if (encDelayBound >= 0) {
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
      } else {
        const bool hasMulti = !cs[i].conj.empty() || !cs[i].disj.empty();
        const int64_t cap = hasMulti ? kLazyUngatedMaxMultiDelay : kLazyUngatedMaxDelay;
        if (base == INT64_MAX || base + (int64_t)cs[i].esc.size() > cap) {
          (ns ? encNsGateDropped : encGateDropped)++;
          continue;
        }
      }
      kept.push_back(std::move(cs[i]));
    }
    if (ns) {
      encNsUsed = 0;
    } else {
      encBudgetKept = kept.size();
      encBudgetUsed = 0;
    }
    cs.swap(kept);
    return;
  }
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
      continue;
    }
    est[i] = estimate(cs[i]);  // C21: only for the constraints the gate keeps; it has no side effects
    order.push_back(std::make_tuple(encOrderDelay && gateOn ? (int64_t)d : (int64_t)0, degreeKey(cs[i]), est[i], i));
  }
  uint64_t used = 0;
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
      encAttach(ps);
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

void Solver::encPrint() {
  if (encLazy) lazyPrint();
  printf("c acdc-encode {\"units\": %" PRIu64 ", \"one_clause\": %" PRIu64 ", \"counting\": %" PRIu64
         ", \"void_count\": %" PRIu64 ", \"void_alo\": %" PRIu64 ", \"skip_fixed\": %" PRIu64
         ", \"skip_gone\": %" PRIu64 ", \"form_plain\": %" PRIu64 ", \"form_seq\": %" PRIu64
         ", \"form_gte\": %" PRIu64 ", \"clauses\": %" PRIu64 ", \"literals\": %" PRIu64
         ", \"aux\": %" PRIu64 ", \"esc_aux\": %" PRIu64 ", \"term_aux\": %" PRIu64
         ", \"esc_clauses_pair\": %" PRIu64 ", \"esc_clauses_chain\": %" PRIu64 ", \"unit_clauses\": %" PRIu64
         ", \"esc_reused\": %" PRIu64 ", \"term_reused\": %" PRIu64 ", \"disj_chain\": %" PRIu64
         ", \"gte_reused\": %" PRIu64 ", \"direct_b0\": %" PRIu64 ", \"dup_skipped\": %" PRIu64
         ", \"comp_decisions\": %" PRIu64 ", \"comp_conflicts\": %" PRIu64 ", \"comp_missed\": %" PRIu64
         ", \"sbsm_skipped\": %" PRIu64 ", \"elim_skipped\": %" PRIu64 ", \"inline_esc\": %" PRIu64
         ", \"inline_chain\": %" PRIu64 ", \"inline_term\": %" PRIu64 ", \"inline_counter\": %" PRIu64
         ", \"rounds\": %" PRIu64 ", \"esc_tests\": %" PRIu64 ", \"esc_dead\": %" PRIu64 ", \"esc_units\": %" PRIu64
         ", \"esc_ticks\": %" PRIu64 ", \"esc_skipped\": %" PRIu64 ", \"esc_gated\": %" PRIu64
         ", \"esc_stopped\": %" PRIu64 ", \"esc_stops\": %" PRIu64 ", \"esc_switches\": %" PRIu64
         ", \"esc_carried\": %" PRIu64
         ", \"budget\": %.3f, \"budget_kept\": %" PRIu64 ", \"budget_dropped\": %" PRIu64 ", \"budget_used\": %" PRIu64
         ", \"max_delay\": %d, \"order_delay\": %d, \"gate_dropped\": %" PRIu64 ", \"order_degree\": %d"
         ", \"delay_bound\": %d"
         ", \"nonstrict\": %d, \"ns_budget\": %.3f, \"ns_built\": %" PRIu64 ", \"ns_void\": %" PRIu64
         ", \"ns_units\": %" PRIu64 ", \"ns_kept\": %" PRIu64 ", \"ns_dropped\": %" PRIu64 ", \"ns_used\": %" PRIu64
         ", \"ns_gate_dropped\": %" PRIu64
         ", \"dormant_clauses\": %zu, \"dormant_units\": %zu"
         ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encEscReused, encTermReused, encDisjChain, encGteReused, encDirectB0, encDupSkipped,
         encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encEscTicks, encEscSkipped, encEscGated, encEscStopped, encEscStops, encEscSwitches,
         encEscCarried, encBudget, encBudgetKept, encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay,
         encGateDropped, encOrderDegree, encDelayBound, (int)encNs, encNsBudget, encNsBuilt, encNsVoid, encNsUnits,
         encNsKept, encNsDropped, encNsUsed, encNsGateDropped, encDormClauses.size(), encDormUnits.size(), encTime);
  fflush(stdout);
}
