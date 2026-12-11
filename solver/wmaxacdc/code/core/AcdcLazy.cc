// WMaxACDC lazy weighted constraint evaluator (-acdc-lazy):
// Holds full untruncated 64-bit weighted Lemma 2.4' constraints natively (0 aux
// vars, 0 upfront clauses) in flat CSR storage. Active across bottom-up and
// top-down search (reset on cancelUntilBeginning), with pre-lookahead conflict
// checks, 1-bit probe-gated lookahead core/unit extraction (lazyLkTouched),
// pre-search lazy unit propagation in findAMOs/failedLiteralDetection, and
// optional lookahead unit propagation, binary implicates, or level-0 promotion.
//
// Three-tier hierarchical watched state machine (zero backtrack undo; epoch
// rebuilt only when a live lazy variable is eliminated or live variable count changes):
//   Tier 0 (kStatePref):  watch ~pref only; zero work while pref != False.
//   Tier 1 (kStateEsc):   watch 1 unblocked escape (2 for bound < 0 under prop).
//   Tier 2 (kStateTerms): watch heaviest-first non-true terms totaling >= needSafe
//                         (plus watchMaxW slack under unit propagation).
// Non-watched/auxiliary variables above lazyMaxWatchedVar are skipped in O(1).

#include <algorithm>
#include <cassert>
#include <cinttypes>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/Solver.h"
#include "utils/System.h"

namespace Minisat {

namespace {

static constexpr uint8_t kStatePref = 0;
static constexpr uint8_t kStateEsc = 1;
static constexpr uint8_t kStateTerms = 2;
static constexpr uint8_t kStateRetired = 3;

static constexpr uint8_t kTermLit = 0;
static constexpr uint8_t kTermDisj = 1;
static constexpr uint8_t kTermConj = 2;

static constexpr uint32_t kDupBit = 1u << 31;
static constexpr uint32_t kIdxMask = kDupBit - 1u;

static constexpr uint8_t kFlagPrefActive = 1u << 0;
static constexpr uint8_t kFlagEscActive = 1u << 1;
static constexpr uint8_t kFlagTermLitActive = 1u << 2;
static constexpr uint8_t kFlagDisjActive = 1u << 3;
static constexpr uint8_t kFlagConjActive = 1u << 4;
static constexpr uint8_t kFlagTermAny = kFlagTermLitActive | kFlagDisjActive | kFlagConjActive;

static inline uint64_t lazyHashLits(const Lit* q, uint32_t n) {
  uint64_t h = 0xCBF29CE484222325ULL;
  for (uint32_t i = 0; i < n; i++) {
    h ^= (uint64_t)(uint32_t)toInt(q[i]);
    h *= 0x100000001B3ULL;
  }
  return h;
}

static inline int64_t clampWeight(__int128 w) {
  assert(w > 0);
  if (w > (__int128)INT64_MAX) return INT64_MAX;
  return (int64_t)w;
}

// Merge duplicate literals in O(d log d) and cancel complementary pairs (v, ~v),
// subtracting each cancelled pair's minimum weight from liveBound.
static void mergeAndCancelLitAcc(std::vector<std::pair<uint32_t, __int128>>& litAcc,
                                 __int128& liveBound,
                                 std::vector<std::pair<uint32_t, int64_t>>& out) {
  out.clear();
  if (litAcc.empty()) return;
  std::sort(litAcc.begin(), litAcc.end(),
            [](const std::pair<uint32_t, __int128>& a, const std::pair<uint32_t, __int128>& b) {
              return a.first < b.first;
            });
  // Combine identical literals.
  size_t m = 0;
  for (size_t i = 0; i < litAcc.size(); i++) {
    if (m > 0 && litAcc[m - 1].first == litAcc[i].first) {
      litAcc[m - 1].second += litAcc[i].second;
    } else {
      litAcc[m++] = litAcc[i];
    }
  }
  litAcc.resize(m);
  // Complementary literals (2*v) and (2*v + 1) are adjacent after sorting by toInt(lit).
  out.reserve(m);
  for (size_t i = 0; i < m;) {
    if (i + 1 < m && (litAcc[i].first ^ 1u) == litAcc[i + 1].first) {
      __int128 w0 = litAcc[i].second;
      __int128 w1 = litAcc[i + 1].second;
      __int128 mn = w0 < w1 ? w0 : w1;
      liveBound -= mn;
      w0 -= mn;
      w1 -= mn;
      if (w0 > 0) out.emplace_back(litAcc[i].first, clampWeight(w0));
      if (w1 > 0) out.emplace_back(litAcc[i + 1].first, clampWeight(w1));
      i += 2;
    } else {
      if (litAcc[i].second > 0) out.emplace_back(litAcc[i].first, clampWeight(litAcc[i].second));
      i += 1;
    }
  }
}

}  // namespace

void Solver::LazyPromoSet::grow() {
  const size_t newCap = table.empty() ? 1024 : table.size() * 2;
  table.assign(newCap, 0);
  mask = newCap - 1;
  for (size_t idx = 0; idx < off.size(); idx++) {
    size_t pos = (size_t)hashes[idx] & mask;
    while (table[pos] != 0) pos = (pos + 1) & mask;
    table[pos] = (uint32_t)(idx + 1);
  }
}

bool Solver::LazyPromoSet::has(const Lit* q, uint32_t n, uint64_t h) const {
  if (table.empty()) return false;
  size_t pos = (size_t)h & mask;
  while (table[pos] != 0) {
    const uint32_t idx = table[pos] - 1;
    if (hashes[idx] == h && len[idx] == n &&
        std::equal(q, q + n, lits.begin() + (std::ptrdiff_t)off[idx])) {
      return true;
    }
    pos = (pos + 1) & mask;
  }
  return false;
}

bool Solver::LazyPromoSet::insert(const Lit* q, uint32_t n, uint64_t h) {
  if (table.empty() || (off.size() + 1) * 2 >= table.size()) grow();
  size_t pos = (size_t)h & mask;
  while (table[pos] != 0) {
    const uint32_t idx = table[pos] - 1;
    if (hashes[idx] == h && len[idx] == n &&
        std::equal(q, q + n, lits.begin() + (std::ptrdiff_t)off[idx])) {
      return false;
    }
    pos = (pos + 1) & mask;
  }
  const uint32_t idx = (uint32_t)off.size();
  off.push_back((uint64_t)lits.size());
  len.push_back(n);
  hashes.push_back(h);
  lits.insert(lits.end(), q, q + n);
  table[pos] = idx + 1;
  return true;
}

void Solver::lazyInit(std::vector<EncC>& cs, std::vector<std::vector<Lit>>& H,
                      std::vector<std::vector<Lit>>& S, std::vector<Lit>& fix) {
  const double tStart = cpuTime();
  lazyCons.clear();
  lazyMasterLits.clear();
  lazyMasterConj.clear();
  lazyMasterDisj.clear();
  lazyMasterEsc.clear();
  lazyMHHead.clear();
  lazyMHLits.clear();
  lazyMSHead.clear();
  lazyMSLits.clear();
  lazyHasConj = false;
  lazyBinClauses = 0;
  lazyBinUnits = 0;
  lazyBinRetired = 0;

  // H3b (-acdc-lazy-bin): before pre-search (findIndependentSets / findAMOs / eliminateEqLits),
  // emit exact 0-aux 2-literal implicates (1-escape bound < 0, and 0-escape single-term w > bound),
  // peeling covered terms and retiring fully-represented constraints from lazy evaluation.
  if (encLazyBin) {
    constexpr size_t kBinMaxClauseLits = 32;
    std::unordered_set<uint64_t> binSeen;
    vec<Lit> binPs;
    auto emitUnit = [&](Lit u) -> bool {
      if (value(u) == l_True) return true;
      if (value(u) == l_False) {
        ok = false;
        return false;
      }
      uncheckedEnqueue(u);
      lazyBinUnits++;
      if (propagate() != CRef_Undef) {
        ok = false;
        return false;
      }
      return true;
    };
    auto emitBin = [&](Lit a, Lit b) -> bool {
      if (a == ~b || value(a) == l_True || value(b) == l_True) return true;
      if (value(a) == l_False) return emitUnit(b);
      if (value(b) == l_False) return emitUnit(a);
      if (a == b) return emitUnit(a);
      uint32_t ia = (uint32_t)toInt(a), ib = (uint32_t)toInt(b);
      if (ia > ib) std::swap(ia, ib);
      const uint64_t key = ((uint64_t)ia << 32) | (uint64_t)ib;
      if (!binSeen.insert(key).second) return true;
      binPs.clear();
      binPs.push(toLit((int)ia));
      binPs.push(toLit((int)ib));
      CRef cr = ca.alloc(binPs, false);
      ca[cr].setAcdc(true);
      clauses.push(cr);
      attachClause(cr);
      lazyBinClauses++;
      return true;
    };

    for (Lit u : fix) {
      if (!emitUnit(u)) {
        std::vector<EncC>().swap(cs);
        std::vector<std::vector<Lit>>().swap(H);
        std::vector<std::vector<Lit>>().swap(S);
        std::vector<Lit>().swap(fix);
        lazyInitCpu += cpuTime() - tStart;
        return;
      }
    }
    fix.clear();

    std::vector<Lit> tmpLits;
    size_t keptOut = 0;
    for (size_t ci = 0; ci < cs.size(); ci++) {
      EncC& c = cs[ci];
      const Lit rp = c.pref;
      const Lit nrp = ~rp;
      if (value(rp) == l_True) {
        lazyBinRetired++;
        continue;
      }
      if (c.bound < 0) {
        if (c.esc.empty()) {
          if (!emitUnit(rp)) goto bin_unsat;
          lazyBinRetired++;
          continue;
        }
        if (c.esc.size() == 1) {
          const auto& hc = H[c.esc[0]];
          bool skippedNrp = false;
          bool blockedL0 = false;
          tmpLits.clear();
          for (Lit q : hc) {
            if (q == nrp && !skippedNrp) {
              skippedNrp = true;
              continue;
            }
            if (q == nrp || value(q) == l_True) {
              blockedL0 = true;
              break;
            }
            if (q == rp || value(q) == l_False) continue;
            tmpLits.push_back(q);
          }
          if (blockedL0) {
            if (!emitUnit(rp)) goto bin_unsat;
            lazyBinRetired++;
            continue;
          }
          if (tmpLits.empty()) {
            lazyBinRetired++;
            continue;
          }
          if (tmpLits.size() <= kBinMaxClauseLits) {
            for (Lit q : tmpLits) {
              if (!emitBin(rp, ~q)) goto bin_unsat;
            }
            lazyBinRetired++;
            continue;
          }
        }
      } else if (c.esc.empty()) {
        // Peel 1-lit terms with w > bound into exact binary clauses (rp v ~rl).
        bool peeled = false;
        size_t lOut = 0;
        for (size_t i = 0; i < c.lits.size(); i++) {
          if (c.lits[i].second > c.bound) {
            if (!emitBin(rp, ~c.lits[i].first)) goto bin_unsat;
            peeled = true;
            continue;
          }
          c.lits[lOut++] = c.lits[i];
        }
        c.lits.resize(lOut);

        // Peel disj terms [E = 1] with w > bound and |E| <= kBinMaxClauseLits.
        bool retired = (value(rp) == l_True);
        size_t dOut = 0;
        for (size_t i = 0; i < c.disj.size() && !retired; i++) {
          if (c.disj[i].first > c.bound) {
            const auto& sc = S[c.disj[i].second];
            bool skippedNrp = false;
            bool trueL0 = false;
            tmpLits.clear();
            for (Lit q : sc) {
              if (q == nrp && !skippedNrp) {
                skippedNrp = true;
                continue;
              }
              if (q == nrp || value(q) == l_True) {
                trueL0 = true;
                break;
              }
              if (q == rp || value(q) == l_False) continue;
              tmpLits.push_back(q);
            }
            if (trueL0) {
              if (!emitUnit(rp)) goto bin_unsat;
              retired = true;
              break;
            }
            if (tmpLits.empty()) {
              peeled = true;
              continue;  // term permanently False at level 0
            }
            if (tmpLits.size() <= kBinMaxClauseLits) {
              for (Lit q : tmpLits) {
                if (!emitBin(rp, ~q)) goto bin_unsat;
              }
              if (value(rp) == l_True) {
                retired = true;
                break;
              }
              peeled = true;
              continue;
            }
          }
          c.disj[dOut++] = c.disj[i];
        }
        if (retired || value(rp) == l_True) {
          lazyBinRetired++;
          continue;
        }
        if (peeled) c.pureSingle = false;
        c.disj.resize(dOut);

        __int128 remMaxW = 0;
        for (const auto& p : c.lits) remMaxW += p.second;
        for (const auto& p : c.conj) remMaxW += p.first;
        for (const auto& p : c.disj) remMaxW += p.first;
        if (remMaxW <= (__int128)c.bound) {
          lazyBinRetired++;
          continue;
        }
      }
      if (keptOut != ci) cs[keptOut] = std::move(c);
      keptOut++;
    }
    cs.resize(keptOut);
    goto bin_done;
  bin_unsat:
    std::vector<EncC>().swap(cs);
    std::vector<std::vector<Lit>>().swap(H);
    std::vector<std::vector<Lit>>().swap(S);
    std::vector<Lit>().swap(fix);
    lazyInitCpu += cpuTime() - tStart;
    return;
  bin_done:;
  }

  // Compact only the hard escape clauses referenced by cs into flat CSR, then free H.
  std::vector<int32_t> hMap(H.size(), -1);
  lazyMHHead.push_back(0);
  for (const EncC& c : cs) {
    for (int hi : c.esc) {
      if (hMap[hi] < 0) {
        hMap[hi] = (int32_t)(lazyMHHead.size() - 1);
        const auto& hc = H[hi];
        lazyMHLits.insert(lazyMHLits.end(), hc.begin(), hc.end());
        lazyMHHead.push_back((uint32_t)lazyMHLits.size());
      }
    }
  }
  std::vector<std::vector<Lit>>().swap(H);

  // Compact only the long soft clauses referenced by cs into flat CSR, then free S.
  std::vector<int32_t> sMap(S.size(), -1);
  lazyMSHead.push_back(0);
  for (const EncC& c : cs) {
    for (const auto& t : c.conj) {
      const int si = t.second;
      if (sMap[si] < 0) {
        sMap[si] = (int32_t)(lazyMSHead.size() - 1);
        const auto& sc = S[si];
        lazyMSLits.insert(lazyMSLits.end(), sc.begin(), sc.end());
        lazyMSHead.push_back((uint32_t)lazyMSLits.size());
      }
      lazyHasConj = true;
    }
    for (const auto& t : c.disj) {
      const int si = t.second;
      if (sMap[si] < 0) {
        sMap[si] = (int32_t)(lazyMSHead.size() - 1);
        const auto& sc = S[si];
        lazyMSLits.insert(lazyMSLits.end(), sc.begin(), sc.end());
        lazyMSHead.push_back((uint32_t)lazyMSLits.size());
      }
    }
  }
  std::vector<std::vector<Lit>>().swap(S);

  // Copy full untruncated weighted constraints (ignoring eager c.cut/c.keep) into CSR.
  lazyStrictCons = 0;
  lazyNsCons = 0;
  lazyUnitCons = 0;
  lazyCons.reserve(cs.size() + fix.size());
  for (const EncC& c : cs) {
    LazyMasterCon mc;
    mc.pref = c.pref;
    mc.bound = c.bound;
    const bool keepSoftTerms = (mc.bound >= 0) || c.pureSingle;
    mc.litsBeg = (uint32_t)lazyMasterLits.size();
    if (keepSoftTerms) {
      for (const auto& p : c.lits) lazyMasterLits.emplace_back(p.first, p.second);
    }
    mc.litsEnd = (uint32_t)lazyMasterLits.size();
    mc.conjBeg = (uint32_t)lazyMasterConj.size();
    if (keepSoftTerms) {
      for (const auto& p : c.conj) lazyMasterConj.emplace_back((uint32_t)sMap[p.second], p.first);
    }
    mc.conjEnd = (uint32_t)lazyMasterConj.size();
    mc.disjBeg = (uint32_t)lazyMasterDisj.size();
    if (keepSoftTerms) {
      for (const auto& p : c.disj) lazyMasterDisj.emplace_back((uint32_t)sMap[p.second], p.first);
    }
    mc.disjEnd = (uint32_t)lazyMasterDisj.size();
    mc.escBeg = (uint32_t)lazyMasterEsc.size();
    for (int hi : c.esc) lazyMasterEsc.push_back((uint32_t)hMap[hi]);
    mc.escEnd = (uint32_t)lazyMasterEsc.size();
    mc.flags = (c.ns ? 1 : 0) | (c.pureSingle ? 4 : 0);
    if (c.ns)
      lazyNsCons++;
    else
      lazyStrictCons++;
    lazyCons.push_back(mc);
  }
  std::vector<EncC>().swap(cs);
  std::vector<int32_t>().swap(hMap);
  std::vector<int32_t>().swap(sMap);

  // Any remaining dominating units after the round cap become unit lazy constraints.
  std::unordered_set<int> seenFix;
  for (Lit u : fix) {
    if (!seenFix.insert(toInt(u)).second) continue;
    LazyMasterCon mc;
    mc.pref = u;
    mc.bound = -1;
    mc.litsBeg = mc.litsEnd = (uint32_t)lazyMasterLits.size();
    mc.conjBeg = mc.conjEnd = (uint32_t)lazyMasterConj.size();
    mc.disjBeg = mc.disjEnd = (uint32_t)lazyMasterDisj.size();
    mc.escBeg = mc.escEnd = (uint32_t)lazyMasterEsc.size();
    mc.flags = 2;  // unit
    lazyUnitCons++;
    lazyCons.push_back(mc);
  }
  std::vector<Lit>().swap(fix);

  lazyNeedsRebuild = true;
  lazyQhead = 0;
  lazyOccVars = 0;
  lazyElimSynced = -1;
  lazyLiveVarUsed.clear();
  lazyLitFlags.clear();
  lazyLitFlagsSz = 0;
  lazyLitEscCnt.clear();
  lazyLitDisjCnt.clear();
  lazyEpoch = 0;
  lazyViolCount.assign(lazyCons.size(), 0);
  lazyPromoted.assign(lazyCons.size(), 0);
  lazyUnpromotableEpoch.assign(lazyCons.size(), 0);
  lazyPromoteQueue.clear();
  lazyPromoSeen.clear();
  lazyLkTouched = false;
  lazyClearLkReasons();
  lazyInitCpu += cpuTime() - tStart;
}

void Solver::lazyResetForRecover() {
  lazyRecovers++;
  lazyNeedsRebuild = true;
  lazyQhead = 0;
  lazyLitFlags.clear();
  lazyLitFlagsSz = 0;
  lazyLitEscCnt.clear();
  lazyLitDisjCnt.clear();
  lazyLkTouched = false;
  lazyClearLkReasons();
  std::fill(lazyViolCount.begin(), lazyViolCount.end(), 0);
  std::fill(lazyPromoted.begin(), lazyPromoted.end(), 0);
  std::fill(lazyUnpromotableEpoch.begin(), lazyUnpromotableEpoch.end(), 0);
  lazyPromoteQueue.clear();
  lazyPromoSeen.clear();
}

void Solver::lazyRebuild() {
  const double tStart = cpuTime();
  lazyEpoch++;
  lazyRebuilds++;

  const int nVarsLive = staticNbVars;
  const int nLits = 2 * nVarsLive;
  auto liveRep = [&](Lit l) -> Lit {
    Lit r = getRpr(l);
    if (var(r) >= nVarsLive || isEliminated(var(r))) return lit_Undef;
    return r;
  };
  auto isL0True = [&](Lit l) -> bool { return value(l) == l_True && level(var(l)) == 0; };
  auto isL0False = [&](Lit l) -> bool { return value(l) == l_False && level(var(l)) == 0; };

  std::vector<uint32_t> litStamp(nLits, 0);
  std::vector<uint32_t> litPos(nLits, 0);
  uint32_t st = 0;

  // 1. Pre-compile live representatives for referenced hard escape clauses (with O(1) L0/live summaries
  // so Step 3 avoids O(|H_i|^2) rescans on long hard clauses shared by many constraints).
  struct ClauseSum {
    uint32_t liveCnt = 0;
    uint32_t l0TrueCnt = 0;
    Lit onlyL0True = lit_Undef;
    Lit live1 = lit_Undef;
    Lit live2 = lit_Undef;
    uint8_t hasDup = 0;
  };
  const uint32_t nH = lazyMHHead.empty() ? 0 : (uint32_t)(lazyMHHead.size() - 1);
  const uint32_t nS = lazyMSHead.empty() ? 0 : (uint32_t)(lazyMSHead.size() - 1);
  lazyHRepHead.resize((size_t)nH + 1);
  lazyHRepPacked.clear();
  lazyHHasUndef.assign(nH, 0);
  std::vector<ClauseSum> hSum(nH);
  for (uint32_t hi = 0; hi < nH; hi++) {
    lazyHRepHead[hi] = (uint32_t)lazyHRepPacked.size();
    ClauseSum& hs = hSum[hi];
    st++;
    for (uint32_t q = lazyMHHead[hi], qe = lazyMHHead[hi + 1]; q < qe; q++) {
      const Lit rl = liveRep(lazyMHLits[q]);
      if (rl == lit_Undef) {
        lazyHHasUndef[hi] = 1;
        continue;
      }
      const uint32_t li = (uint32_t)toInt(rl);
      if (litStamp[li] != st) {
        litStamp[li] = st;
        litPos[li] = (uint32_t)lazyHRepPacked.size();
        lazyHRepPacked.push_back(li);
        if (isL0True(rl)) {
          hs.onlyL0True = rl;
          hs.l0TrueCnt++;
        } else if (!isL0False(rl)) {
          if (hs.liveCnt == 0)
            hs.live1 = rl;
          else if (hs.liveCnt == 1)
            hs.live2 = rl;
          hs.liveCnt++;
        }
      } else {
        lazyHRepPacked[litPos[li]] |= kDupBit;
        hs.hasDup = 1;
      }
    }
  }
  lazyHRepHead[nH] = (uint32_t)lazyHRepPacked.size();

  // 2. Pre-compile live representatives for referenced long soft clauses.
  lazySRepHead.resize((size_t)nS + 1);
  lazySRepPacked.clear();
  lazySHasUndef.assign(nS, 0);
  std::vector<ClauseSum> sSum(nS);
  for (uint32_t si = 0; si < nS; si++) {
    lazySRepHead[si] = (uint32_t)lazySRepPacked.size();
    ClauseSum& ss = sSum[si];
    st++;
    for (uint32_t q = lazyMSHead[si], qe = lazyMSHead[si + 1]; q < qe; q++) {
      const Lit rl = liveRep(lazyMSLits[q]);
      if (rl == lit_Undef) {
        lazySHasUndef[si] = 1;
        continue;
      }
      const uint32_t li = (uint32_t)toInt(rl);
      if (litStamp[li] != st) {
        litStamp[li] = st;
        litPos[li] = (uint32_t)lazySRepPacked.size();
        lazySRepPacked.push_back(li);
        if (isL0True(rl)) {
          ss.onlyL0True = rl;
          ss.l0TrueCnt++;
        } else if (!isL0False(rl)) {
          if (ss.liveCnt == 0)
            ss.live1 = rl;
          else if (ss.liveCnt == 1)
            ss.live2 = rl;
          ss.liveCnt++;
        }
      } else {
        lazySRepPacked[litPos[li]] |= kDupBit;
        ss.hasDup = 1;
      }
    }
  }
  lazySRepHead[nS] = (uint32_t)lazySRepPacked.size();

  // 3. Compile active master constraints into flat live pools.
  lazyLive.clear();
  lazyEscPool.clear();
  lazyTermPool.clear();
  lazyMasterToLive.assign(lazyCons.size(), -1);

  std::vector<uint8_t> hUsed(nH, 0), sDisjUsed(nS, 0);
  std::vector<uint32_t> tmpEsc;
  std::vector<std::pair<uint32_t, __int128>> litAcc;
  std::vector<std::pair<uint32_t, int64_t>> mergedLits, tmpDisj, tmpConj;

  for (uint32_t mk = 0; mk < (uint32_t)lazyCons.size(); mk++) {
    if (lazyPromoted[mk]) continue;
    const LazyMasterCon& c = lazyCons[mk];
    const Lit rp = liveRep(c.pref);
    if (rp == lit_Undef || isL0True(rp)) continue;
    const Lit nrp = ~rp;

    // Filter escapes under level-0 assignments and literal equivalences.
    tmpEsc.clear();
    bool permEscSaved = false;
    for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
      const uint32_t hi = lazyMasterEsc[ei];
      const ClauseSum& hs = hSum[hi];
      if (hs.l0TrueCnt >= 2 || (hs.l0TrueCnt == 1 && hs.onlyL0True != nrp)) continue;
      if (hs.l0TrueCnt == 0 && !hs.hasDup) {
        if (hs.liveCnt >= 3) {
          tmpEsc.push_back(hi);
          continue;
        }
        int nLiveOther = 0;
        if (hs.liveCnt >= 1 && hs.live1 != rp && hs.live1 != nrp) nLiveOther++;
        if (hs.liveCnt >= 2 && hs.live2 != rp && hs.live2 != nrp) nLiveOther++;
        if (nLiveOther == 0 && !lazyHHasUndef[hi]) {
          permEscSaved = true;
          break;
        }
        tmpEsc.push_back(hi);
        continue;
      }
      bool blockedL0 = false;
      int nLiveOther = 0;
      const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazyHRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        const bool isDup = (packed & kDupBit) != 0;
        if (q == nrp && !isDup) continue;
        if (q == nrp || isL0True(q)) {
          blockedL0 = true;
          break;
        }
        if (q == rp || isL0False(q)) continue;
        nLiveOther++;
      }
      if (blockedL0) continue;
      if (nLiveOther == 0 && !lazyHHasUndef[hi]) {
        // Every literal of R_i is level-0 false (or equal to pref, false when ~pref holds):
        // this escape permanently saves pref whenever ~pref is true.
        permEscSaved = true;
        break;
      }
      tmpEsc.push_back(hi);
    }
    if (permEscSaved) continue;

    __int128 liveBound = c.bound;
    litAcc.clear();
    mergedLits.clear();
    tmpDisj.clear();
    tmpConj.clear();

    if (liveBound >= 0) {
      for (uint32_t li = c.litsBeg; li < c.litsEnd; li++) {
        const Lit rl = liveRep(lazyMasterLits[li].first);
        const int64_t w = lazyMasterLits[li].second;
        if (rl == lit_Undef || rl == rp || isL0False(rl)) continue;
        if (rl == nrp || isL0True(rl)) {
          liveBound -= w;
          continue;
        }
        litAcc.emplace_back((uint32_t)toInt(rl), (__int128)w);
      }

      for (uint32_t di = c.disjBeg; di < c.disjEnd; di++) {
        const uint32_t si = lazyMasterDisj[di].first;
        const int64_t w = lazyMasterDisj[di].second;
        const ClauseSum& ss = sSum[si];
        if (ss.l0TrueCnt >= 2 || (ss.l0TrueCnt == 1 && ss.onlyL0True != nrp)) {
          liveBound -= w;
          continue;
        }
        if (ss.l0TrueCnt == 0 && !ss.hasDup && ss.liveCnt >= 4) {
          tmpDisj.emplace_back(si, w);
          continue;
        }
        bool permTrue = false;
        int nLive = 0;
        Lit onlyLit = lit_Undef;
        const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const uint32_t packed = lazySRepPacked[p];
          const Lit q = toLit((int)(packed & kIdxMask));
          const bool isDup = (packed & kDupBit) != 0;
          if (q == nrp && !isDup) continue;
          if (q == nrp || isL0True(q)) {
            permTrue = true;
            break;
          }
          if (q == rp || isL0False(q)) continue;
          onlyLit = q;
          nLive++;
        }
        if (permTrue) {
          liveBound -= w;
        } else if (nLive == 1) {
          litAcc.emplace_back((uint32_t)toInt(onlyLit), (__int128)w);
        } else if (nLive >= 2) {
          tmpDisj.emplace_back(si, w);
        }
      }

      for (uint32_t ci = c.conjBeg; ci < c.conjEnd; ci++) {
        const uint32_t si = lazyMasterConj[ci].first;
        const int64_t w = lazyMasterConj[ci].second;
        if (lazySHasUndef[si]) continue;
        bool impossible = false;
        int nLive = 0;
        Lit onlyLit = lit_Undef;
        const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const uint32_t packed = lazySRepPacked[p];
          const Lit q = toLit((int)(packed & kIdxMask));
          if (q == rp) continue;
          if (q == nrp || isL0True(q)) {
            impossible = true;
            break;
          }
          if (isL0False(q)) continue;
          onlyLit = q;
          nLive++;
        }
        if (impossible) continue;
        if (nLive == 0) {
          liveBound -= w;
        } else if (nLive == 1) {
          litAcc.emplace_back((uint32_t)toInt(~onlyLit), (__int128)w);
        } else {
          tmpConj.emplace_back(si, w);
        }
      }

      mergeAndCancelLitAcc(litAcc, liveBound, mergedLits);

      if (liveBound >= 0) {
        __int128 maxW = 0;
        for (const auto& p : mergedLits) maxW += p.second;
        for (const auto& p : tmpDisj) maxW += p.second;
        for (const auto& p : tmpConj) maxW += p.second;
        if (maxW <= liveBound) continue;  // void in this epoch
      } else {
        mergedLits.clear();
        tmpDisj.clear();
        tmpConj.clear();
      }
    }

    LazyLiveCon lc;
    lc.pref = rp;
    lc.bound = liveBound < 0 ? (__int128)-1 : liveBound;
    lc.masterIdx = mk;
    lc.escBeg = (uint32_t)lazyEscPool.size();
    for (uint32_t hi : tmpEsc) {
      lazyEscPool.push_back(hi);
      hUsed[hi] = 1;
    }
    lc.escEnd = (uint32_t)lazyEscPool.size();
    lc.escCur = lc.escBeg;
    lc.escCur2 = UINT32_MAX;

    lc.termBeg = (uint32_t)lazyTermPool.size();
    __int128 maxW = 0;
    if (lc.bound >= 0) {
      for (const auto& p : mergedLits) {
        lazyTermPool.push_back(LazyFlatTerm{p.second, p.first, kTermLit});
        maxW += p.second;
      }
      for (const auto& p : tmpDisj) {
        lazyTermPool.push_back(LazyFlatTerm{p.second, p.first, kTermDisj});
        sDisjUsed[p.first] = 1;
        maxW += p.second;
      }
      for (const auto& p : tmpConj) {
        lazyTermPool.push_back(LazyFlatTerm{p.second, p.first, kTermConj});
        maxW += p.second;
      }
      // Sort all terms descending by 64-bit weight (heaviest-first Tier-2 watching).
      std::sort(lazyTermPool.begin() + (std::ptrdiff_t)lc.termBeg, lazyTermPool.end(),
                [](const LazyFlatTerm& a, const LazyFlatTerm& b) {
                  if (a.weight != b.weight) return a.weight > b.weight;
                  return a.kind < b.kind;
                });
      lc.needSafe = maxW - lc.bound;
      assert(lc.needSafe >= 1);
    } else {
      lc.needSafe = 0;
    }
    lc.termEnd = (uint32_t)lazyTermPool.size();
    lc.gen = 1;
    lc.watchW = 0;
    lc.watchMaxW = 0;
    lc.state = kStatePref;
    lc.flags = c.flags;
    lazyMasterToLive[mk] = (int32_t)lazyLive.size();
    lazyLive.push_back(lc);
  }

  lazyTermWatched.assign(lazyTermPool.size(), 0);

  // 4. Collect actually-used escape and disjunctive occurrence pairs, compute tight watched-var span.
  std::vector<std::pair<uint32_t, uint32_t>> hPairs, disjPairs;
  for (uint32_t hi = 0; hi < nH; hi++) {
    if (!hUsed[hi]) continue;
    const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazyHRepPacked[p];
      const uint32_t li = packed & kIdxMask;
      if (isL0False(toLit((int)li))) continue;
      hPairs.emplace_back(li, hi | (packed & kDupBit));
    }
  }

  for (uint32_t si = 0; si < nS; si++) {
    if (!sDisjUsed[si]) continue;
    const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazySRepPacked[p];
      const uint32_t li = packed & kIdxMask;
      if (isL0False(toLit((int)li))) continue;
      disjPairs.emplace_back(li, si | (packed & kDupBit));
    }
  }

  // 5. Reset 3-tier watch lists and park every live constraint in Tier 0 (~pref).
  lazyHasTermLit = false;
  for (const auto& t : lazyTermPool) {
    if (t.kind == kTermLit) {
      lazyHasTermLit = true;
      break;
    }
  }
  lazyEscActiveBits.assign(((size_t)nH + 63) / 64, 0);
  lazyDisjActiveBits.assign(((size_t)nS + 63) / 64, 0);
  lazyEscNonEmpty = 0;
  lazyDisjNonEmpty = 0;
  lazyTermActiveCount = 0;

  if (lazyLive.empty()) {
    lazyHHead.clear();
    lazyHData.clear();
    lazyDisjHead.clear();
    lazyDisjData.clear();
    lazyWatchPref.clear();
    lazyWatchEsc.clear();
    lazyWatchTermLit.clear();
    lazyWatchDisj.clear();
    lazyWatchConjLit.clear();
    lazyLitFlags.clear();
    lazyLitFlagsSz = 0;
    lazyLitEscCnt.clear();
    lazyLitDisjCnt.clear();
    lazyLiveVarUsed.assign(nVarsLive, 0);
    lazyMaxWatchedVar = -1;
    lazyWatchStale = 0;
    lazyWatchGcLimit = 8192ULL;
    lazyOccVars = nVarsLive;
    lazyElimSynced = eliminatedVars.size();
    lazyNeedsRebuild = false;
    lazyQhead = 0;
    lazyLkTouched = false;
    lazyClearLkReasons();
    lazyRebuildCpu += cpuTime() - tStart;
    return;
  }

  // Compute tight upper bound and exact membership bitmask of variables referenced by live lazy watches,
  // sizing literal-indexed arrays to 2*(maxV+1) so auxiliary soft/card vars take zero watch memory.
  lazyLiveVarUsed.assign(nVarsLive, 0);
  int maxV = -1;
  auto bumpV = [&](Var v) {
    if (v > maxV) maxV = v;
    if (v >= 0 && v < nVarsLive) lazyLiveVarUsed[v] = 1;
  };
  for (const auto& lc : lazyLive) {
    bumpV(var(lc.pref));
    for (uint32_t s = lc.termBeg; s < lc.termEnd; s++) {
      const LazyFlatTerm& t = lazyTermPool[s];
      if (t.kind == kTermLit) {
        bumpV(var(toLit((int)t.data)));
      } else if (t.kind == kTermConj) {
        const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
        for (uint32_t p = beg; p < end; p++) bumpV(var(toLit((int)(lazySRepPacked[p] & kIdxMask))));
      }
    }
  }
  for (const auto& p : hPairs) bumpV(var(toLit((int)p.first)));
  for (const auto& p : disjPairs) bumpV(var(toLit((int)p.first)));
  lazyMaxWatchedVar = maxV;
  const size_t wLits = (maxV >= 0) ? (size_t)(maxV + 1) * 2 : 0;

  auto buildCsr = [&](std::vector<uint32_t>& head, std::vector<uint32_t>& data,
                      const std::vector<std::pair<uint32_t, uint32_t>>& pairs) {
    head.assign(wLits + 1, 0);
    for (const auto& p : pairs) head[p.first + 1]++;
    for (size_t i = 0; i < wLits; i++) head[i + 1] += head[i];
    data.resize(pairs.size());
    std::vector<uint32_t> pos(head.begin(), head.begin() + wLits);
    for (const auto& p : pairs) data[pos[p.first]++] = p.second;
  };
  buildCsr(lazyHHead, lazyHData, hPairs);
  buildCsr(lazyDisjHead, lazyDisjData, disjPairs);

  lazyWatchPref.assign(wLits, {});
  lazyWatchEsc.assign(nH, {});
  lazyWatchTermLit.assign(lazyHasTermLit ? wLits : 0, {});
  lazyWatchDisj.assign(nS, {});
  lazyWatchConjLit.assign(lazyHasConj ? wLits : 0, {});
  lazyLitFlags.assign(wLits, 0);
  lazyLitFlagsSz = (uint32_t)wLits;
  lazyLitEscCnt.assign(wLits, 0);
  lazyLitDisjCnt.assign(wLits, 0);

  for (uint32_t k = 0; k < (uint32_t)lazyLive.size(); k++) {
    lazyPushPrefWatch((uint32_t)toInt(~lazyLive[k].pref), LazyWatch{k, 1});
  }

  lazyWatchStale = 0;
  const uint64_t bucketSpan =
      (uint64_t)lazyWatchPref.size() + (uint64_t)lazyWatchEsc.size() +
      (uint64_t)lazyWatchTermLit.size() + (uint64_t)lazyWatchDisj.size() +
      (uint64_t)lazyWatchConjLit.size();
  const uint64_t liveSpan = (uint64_t)lazyTermPool.size() + (uint64_t)lazyLive.size();
  lazyWatchGcLimit = std::max<uint64_t>(8192ULL, std::max<uint64_t>(bucketSpan, 4ULL * liveSpan));
  lazyOccVars = nVarsLive;
  lazyElimSynced = eliminatedVars.size();
  lazyNeedsRebuild = false;
  lazyQhead = 0;
  lazyLkTouched = false;
  lazyClearLkReasons();
  lazyRebuildCpu += cpuTime() - tStart;
}

void Solver::lazyPushPrefWatch(uint32_t li, LazyWatch w) {
  auto& ws = lazyWatchPref[li];
  if (ws.empty()) lazyLitFlags[li] |= kFlagPrefActive;
  ws.push_back(w);
}

void Solver::lazyActivateEsc(uint32_t hi) {
  lazyEscActiveBits[hi >> 6] |= 1ULL << (hi & 63);
  lazyEscNonEmpty++;
  for (uint32_t p = lazyHRepHead[hi], end = lazyHRepHead[hi + 1]; p < end; p++) {
    const uint32_t q = lazyHRepPacked[p] & kIdxMask;
    if (q < lazyLitFlagsSz && lazyLitEscCnt[q]++ == 0) lazyLitFlags[q] |= kFlagEscActive;
  }
}

void Solver::lazyDeactivateEsc(uint32_t hi) {
  lazyEscActiveBits[hi >> 6] &= ~(1ULL << (hi & 63));
  lazyEscNonEmpty--;
  for (uint32_t p = lazyHRepHead[hi], end = lazyHRepHead[hi + 1]; p < end; p++) {
    const uint32_t q = lazyHRepPacked[p] & kIdxMask;
    if (q < lazyLitFlagsSz) {
      assert(lazyLitEscCnt[q] > 0);
      if (--lazyLitEscCnt[q] == 0) lazyLitFlags[q] &= (uint8_t)~kFlagEscActive;
    }
  }
}

void Solver::lazyActivateDisj(uint32_t si) {
  lazyDisjActiveBits[si >> 6] |= 1ULL << (si & 63);
  lazyDisjNonEmpty++;
  for (uint32_t p = lazySRepHead[si], end = lazySRepHead[si + 1]; p < end; p++) {
    const uint32_t q = lazySRepPacked[p] & kIdxMask;
    if (q < lazyLitFlagsSz && lazyLitDisjCnt[q]++ == 0) lazyLitFlags[q] |= kFlagDisjActive;
  }
}

void Solver::lazyDeactivateDisj(uint32_t si) {
  lazyDisjActiveBits[si >> 6] &= ~(1ULL << (si & 63));
  lazyDisjNonEmpty--;
  for (uint32_t p = lazySRepHead[si], end = lazySRepHead[si + 1]; p < end; p++) {
    const uint32_t q = lazySRepPacked[p] & kIdxMask;
    if (q < lazyLitFlagsSz) {
      assert(lazyLitDisjCnt[q] > 0);
      if (--lazyLitDisjCnt[q] == 0) lazyLitFlags[q] &= (uint8_t)~kFlagDisjActive;
    }
  }
}

bool Solver::lazyEscUnblocked(uint32_t hi, Lit rp) const {
  const Lit nrp = ~rp;
  const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
  for (uint32_t p = beg; p < end; p++) {
    const uint32_t packed = lazyHRepPacked[p];
    const Lit q = toLit((int)(packed & kIdxMask));
    if (q == nrp && !(packed & kDupBit)) continue;
    if (value(q) == l_True) return false;
  }
  return true;
}

bool Solver::lazyTermNonTrue(const LazyFlatTerm& t, Lit rp, Lit& watchLit) const {
  if (t.kind == kTermLit) {
    const Lit rl = toLit((int)t.data);
    if (value(rl) == l_True) return false;
    watchLit = rl;
    return true;
  }
  if (t.kind == kTermDisj) {
    const Lit nrp = ~rp;
    const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazySRepPacked[p];
      const Lit q = toLit((int)(packed & kIdxMask));
      if (q == nrp && !(packed & kDupBit)) continue;
      if (value(q) == l_True) return false;
    }
    watchLit = lit_Undef;
    return true;
  }
  // kTermConj: [D = 0] is non-true iff some literal q in D = S[si] \ {rp} is != l_False.
  const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
  for (uint32_t p = beg; p < end; p++) {
    const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
    if (q == rp) continue;
    if (value(q) != l_False) {
      watchLit = ~q;  // fires when q becomes l_False (~q becomes l_True on trail)
      return true;
    }
  }
  return false;
}

void Solver::lazyAttachTermWatch(uint32_t k, uint32_t slot, const LazyFlatTerm& t, Lit watchLit,
                                 uint32_t gen) {
  if (t.kind == kTermLit) {
    assert(var(watchLit) <= lazyMaxWatchedVar);
    const uint32_t li = (uint32_t)toInt(watchLit);
    auto& ws = lazyWatchTermLit[li];
    if (ws.empty()) lazyLitFlags[li] |= kFlagTermLitActive;
    ws.push_back(LazyTermWatch{k, slot, gen});
  } else if (t.kind == kTermDisj) {
    const uint32_t si = t.data;
    auto& ws = lazyWatchDisj[si];
    if (ws.empty()) lazyActivateDisj(si);
    ws.push_back(LazyTermWatch{k, slot, gen});
  } else {
    assert(var(watchLit) <= lazyMaxWatchedVar);
    const uint32_t li = (uint32_t)toInt(watchLit);
    auto& ws = lazyWatchConjLit[li];
    if (ws.empty()) lazyLitFlags[li] |= kFlagConjActive;
    ws.push_back(LazyTermWatch{k, slot, gen});
  }
}

// Attempt to move constraint k (whose ~pref is currently True) into Tier 1 (open
// escape(s)) or Tier 2 (heaviest-first watched non-true terms covering needSafe,
// or needSafe + watchMaxW when unit propagation is active).
// propMode: 0 = conflict-only, 1 = lookahead unit prop (H1b), 2 = pre-search unit prop (H3a).
// Return codes:
//   0: watches committed, no conflict/stop
//   1: watches committed, soft conflict hit during H1b lazy unit propagation
//   2: lazy conflict BEFORE commit (two-phase commit: caller keeps old watch valid)
//   3: lazy conflict AFTER commit (e.g. tautological escape forced during H1b/H3a)
int Solver::lazyTryEnterEscOrTerms(uint32_t k, uint32_t excludeEsc, uint32_t keepEsc,
                                   bool inLookahead, int propMode, bool multilocks,
                                   vec<Lit>* amoTrueLits) {
  LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const bool wantProp = (propMode != 0) || encLazyLkProp;

  // Try Tier 1: look for open escape(s). For bound < 0 with wantProp, watch 2 open
  // escapes so we detect when only 1 open escape remains (Case U2 escape forcing).
  const uint32_t nEsc = c.escEnd - c.escBeg;
  if (nEsc > 0) {
    uint32_t aliveKeep = keepEsc;
    if (aliveKeep != UINT32_MAX && !lazyEscUnblocked(lazyEscPool[aliveKeep], rp)) {
      aliveKeep = UINT32_MAX;
    }
    const int needEsc = (wantProp && c.bound < 0) ? 2 : 1;
    uint32_t found[2] = {UINT32_MAX, UINT32_MAX};
    int nFound = 0;
    if (aliveKeep != UINT32_MAX) found[nFound++] = aliveKeep;
    if (nFound < needEsc) {
      uint32_t start = c.escCur;
      if (start < c.escBeg || start >= c.escEnd) start = c.escBeg;
      for (uint32_t step = 0; step < nEsc; step++) {
        uint32_t idx = start + step;
        if (idx >= c.escEnd) idx -= nEsc;
        if (idx == excludeEsc || idx == aliveKeep) continue;
        const uint32_t hi = lazyEscPool[idx];
        if (lazyEscUnblocked(hi, rp)) {
          found[nFound++] = idx;
          if (nFound == needEsc) break;
        }
      }
    }
    auto attachEsc = [&](uint32_t idx, uint32_t gen) {
      const uint32_t hi = lazyEscPool[idx];
      auto& ws = lazyWatchEsc[hi];
      if (ws.empty()) lazyActivateEsc(hi);
      ws.push_back(LazyWatch{k, gen});
    };
    if (nFound == 2) {
      assert(lazyEscPool[found[0]] != lazyEscPool[found[1]]);
      if (aliveKeep != UINT32_MAX) {
        // Keep c.gen so found[0]'s existing watch remains valid; only attach found[1].
        c.escCur = found[0];
        c.escCur2 = found[1];
        attachEsc(found[1], c.gen);
      } else {
        if (keepEsc != UINT32_MAX) lazyWatchStale++;
        c.gen++;
        c.state = kStateEsc;
        c.escCur = found[0];
        c.escCur2 = found[1];
        attachEsc(found[0], c.gen);
        attachEsc(found[1], c.gen);
      }
      return 0;
    }
    if (nFound == 1) {
      if (aliveKeep != UINT32_MAX) {
        c.escCur = found[0];
        c.escCur2 = UINT32_MAX;
      } else {
        if (keepEsc != UINT32_MAX) lazyWatchStale++;
        c.gen++;
        c.state = kStateEsc;
        c.escCur = found[0];
        c.escCur2 = UINT32_MAX;
        attachEsc(found[0], c.gen);
      }
      if (propMode != 0 && c.bound < 0)
        return lazyForceEscape(k, found[0], propMode, multilocks, amoTrueLits);
      return 0;
    }
  }

  // All escapes blocked (or none exist). If bound < 0, immediate conflict!
  if (c.bound < 0) {
    if (propMode == 2)
      lazyPreConfl++;
    else
      lazyBuildConflict(k, inLookahead);
    return 2;
  }

  // Try Tier 2: scan heaviest-first for non-true terms.
  lazyTmpWatchSlots.clear();
  __int128 accW = 0;
  int64_t firstW = 0;
  Lit wl = lit_Undef;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    if (lazyTermNonTrue(lazyTermPool[s], rp, wl)) {
      if (firstW == 0) firstW = lazyTermPool[s].weight;
      lazyTmpWatchSlots.emplace_back(s, wl);
      accW += lazyTermPool[s].weight;
      if (wantProp ? (accW >= c.needSafe + firstW) : (accW >= c.needSafe)) break;
    }
  }
  if (accW < c.needSafe) {
    if (propMode == 2)
      lazyPreConfl++;
    else
      lazyBuildConflict(k, inLookahead);
    return 2;
  }

  // Commit Tier 2 watches.
  if (keepEsc != UINT32_MAX) lazyWatchStale++;
  c.gen++;
  c.state = kStateTerms;
  c.watchW = accW;
  c.watchMaxW = firstW;
  c.escCur2 = UINT32_MAX;
  lazyTermActiveCount++;
  for (const auto& sw : lazyTmpWatchSlots) {
    lazyTermWatched[sw.first] = 1;
    lazyAttachTermWatch(k, sw.first, lazyTermPool[sw.first], sw.second, c.gen);
  }
  if (propMode != 0 && accW < c.needSafe + firstW) {
    return lazyForceTerms(k, accW - c.needSafe, propMode, multilocks, amoTrueLits);
  }
  return 0;
}

// Wake a watched term slot of constraint k (currently in kStateTerms).
// Return codes match lazyTryEnterEscOrTerms (0/1/2/3).
int Solver::lazyWakeTerm(uint32_t k, uint32_t slot, bool inLookahead, int propMode,
                         bool multilocks, vec<Lit>* amoTrueLits) {
  LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const bool wantProp = (propMode != 0) || encLazyLkProp;

  // Backtracked above ~pref? Return cleanly to Tier 0.
  if (value(rp) != l_False) {
    for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
      if (lazyTermWatched[s]) {
        if (s != slot) lazyWatchStale++;
        lazyTermWatched[s] = 0;
      }
    }
    c.watchW = 0;
    c.watchMaxW = 0;
    c.escCur2 = UINT32_MAX;
    c.gen++;
    c.state = kStatePref;
    lazyTermActiveCount--;
    lazyPushPrefWatch((uint32_t)toInt(~rp), LazyWatch{k, c.gen});
    return 0;
  }

  // Check if the watched term itself is still non-true (e.g., conj found another non-false lit).
  const LazyFlatTerm& wt = lazyTermPool[slot];
  Lit wl = lit_Undef;
  if (lazyTermNonTrue(wt, rp, wl)) {
    lazyAttachTermWatch(k, slot, wt, wl, c.gen);
    return 0;
  }

  // Term became True. First check if backtracking re-opened an escape (Tier 1).
  if (c.escBeg < c.escEnd) {
    for (uint32_t idx = c.escBeg; idx < c.escEnd; idx++) {
      const uint32_t hi = lazyEscPool[idx];
      if (lazyEscUnblocked(hi, rp)) {
        for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
          if (lazyTermWatched[s]) {
            if (s != slot) lazyWatchStale++;
            lazyTermWatched[s] = 0;
          }
        }
        c.watchW = 0;
        c.watchMaxW = 0;
        c.gen++;
        c.state = kStateEsc;
        c.escCur = idx;
        c.escCur2 = UINT32_MAX;
        lazyTermActiveCount--;
        auto& ws = lazyWatchEsc[hi];
        if (ws.empty()) lazyActivateEsc(hi);
        ws.push_back(LazyWatch{k, c.gen});
        return 0;
      }
    }
  }

  // Drop slot's weight; if remaining watched weight still satisfies invariant, done in O(1)!
  __int128 remW = c.watchW - wt.weight;
  if (!wantProp) {
    if (remW >= c.needSafe) {
      lazyTermWatched[slot] = 0;
      c.watchW = remW;
      return 0;
    }
  } else {
    if (remW >= c.needSafe + c.watchMaxW) {
      lazyTermWatched[slot] = 0;
      c.watchW = remW;
      return 0;
    }
  }

  // Refill heaviest-first from unwatched non-true terms (two-phase commit).
  lazyTmpWatchSlots.clear();
  int64_t curMaxW = 0;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    if (s == slot) continue;
    if (lazyTermWatched[s]) {
      if (curMaxW == 0) curMaxW = lazyTermPool[s].weight;
      if (wantProp && remW >= c.needSafe + curMaxW) break;
      continue;
    }
    if (lazyTermNonTrue(lazyTermPool[s], rp, wl)) {
      if (curMaxW == 0) curMaxW = lazyTermPool[s].weight;
      lazyTmpWatchSlots.emplace_back(s, wl);
      remW += lazyTermPool[s].weight;
      if (wantProp ? (remW >= c.needSafe + curMaxW) : (remW >= c.needSafe)) break;
    }
  }
  if (remW < c.needSafe) {
    if (propMode == 2)
      lazyPreConfl++;
    else
      lazyBuildConflict(k, inLookahead);
    return 2;
  }

  // Commit replacement watches.
  lazyTermWatched[slot] = 0;
  c.watchW = remW;
  c.watchMaxW = curMaxW;
  for (const auto& sw : lazyTmpWatchSlots) {
    lazyTermWatched[sw.first] = 1;
    lazyAttachTermWatch(k, sw.first, lazyTermPool[sw.first], sw.second, c.gen);
  }
  if (propMode != 0 && remW < c.needSafe + curMaxW) {
    return lazyForceTerms(k, remW - c.needSafe, propMode, multilocks, amoTrueLits);
  }
  return 0;
}

void Solver::lazyWatchGC() {
  lazyWatchGcs++;
  for (uint32_t li = 0; li < (uint32_t)lazyWatchPref.size(); li++) {
    auto& ws = lazyWatchPref[li];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyWatch w = ws[i];
      if (lazyLive[w.k].state == kStatePref && w.gen == lazyLive[w.k].gen) ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
  }
  for (uint32_t hi = 0; hi < (uint32_t)lazyWatchEsc.size(); hi++) {
    auto& ws = lazyWatchEsc[hi];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyWatch w = ws[i];
      const LazyLiveCon& c = lazyLive[w.k];
      if (c.state == kStateEsc && w.gen == c.gen &&
          (lazyEscPool[c.escCur] == hi ||
           (c.escCur2 != UINT32_MAX && lazyEscPool[c.escCur2] == hi)))
        ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyDeactivateEsc(hi);
  }
  for (uint32_t li = 0; li < (uint32_t)lazyWatchTermLit.size(); li++) {
    auto& ws = lazyWatchTermLit[li];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyTermWatch w = ws[i];
      if (lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot])
        ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagTermLitActive;
  }
  for (uint32_t si = 0; si < (uint32_t)lazyWatchDisj.size(); si++) {
    auto& ws = lazyWatchDisj[si];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyTermWatch w = ws[i];
      if (lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot])
        ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyDeactivateDisj(si);
  }
  for (uint32_t li = 0; li < (uint32_t)lazyWatchConjLit.size(); li++) {
    auto& ws = lazyWatchConjLit[li];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyTermWatch w = ws[i];
      if (lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot])
        ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
  }
  lazyWatchStale = 0;
}

void Solver::lazyDedupConfl() {
  if ((int)lazyLitSeen.size() < nVars()) lazyLitSeen.assign(nVars(), 0);
  if (++lazyLitSeenStamp == 0) {
    std::fill(lazyLitSeen.begin(), lazyLitSeen.end(), 0);
    lazyLitSeenStamp = 1;
  }
  const uint32_t stamp = lazyLitSeenStamp;
  int out = 0;
  for (int i = 0; i < lazyConfl.size(); i++) {
    const Lit q = lazyConfl[i];
    const Var v = var(q);
    assert(value(q) == l_False && "lazy conflict clause contains non-false literal");
    if (lazyLitSeen[v] == stamp) continue;
    lazyLitSeen[v] = stamp;
    lazyConfl[out++] = q;
  }
  lazyConfl.shrink(lazyConfl.size() - out);
}

void Solver::lazyBuildConflict(uint32_t k, bool inLookahead) {
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  assert(value(rp) == l_False);

  // Explain every escape as blocked by picking its lowest-level True literal.
  lazyEscLits.clear();
  for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
    const uint32_t hi = lazyEscPool[ei];
    Lit best = lit_Undef;
    int bestLv = INT_MAX;
    const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazyHRepPacked[p];
      const Lit q = toLit((int)(packed & kIdxMask));
      if (q == nrp && !(packed & kDupBit)) continue;
      if (value(q) == l_True) {
        const int lv = level(var(q));
        if (lv < bestLv) {
          bestLv = lv;
          best = q;
          if (lv == 0) break;
        }
      }
    }
    assert(best != lit_Undef && "escape expected blocked in lazyBuildConflict");
    lazyEscLits.push_back(~best);
  }

  auto recordViol = [&](uint32_t mk) {
    if (inLookahead) return;
    if (encLazyPromote > 0 && !lazyPromoted[mk] && lazyUnpromotableEpoch[mk] != lazyEpoch) {
      const uint32_t cnt = ++lazyViolCount[mk];
      if (cnt == (uint32_t)encLazyPromote) lazyPromoteQueue.push_back(mk);
    }
  };

  if (c.bound < 0) {
    lazyConfl.clear();
    lazyConfl.push(rp);
    for (Lit q : lazyEscLits) lazyConfl.push(q);
    lazyDedupConfl();
    if (inLookahead) {
      lazyLkConflicts++;
    } else {
      lazyConflicts++;
      lazyPrefConflicts++;
      lazyLitSum += (uint64_t)lazyConfl.size();
      if (c.flags & 1) lazyNsConflicts++;
      recordViol(c.masterIdx);
    }
    return;
  }

  // Collect all currently-true weighted terms.
  lazyTerms.clear();
  __int128 total = 0;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    const LazyFlatTerm& t = lazyTermPool[s];
    if (t.kind == kTermLit) {
      const Lit rl = toLit((int)t.data);
      if (value(rl) == l_True) {
        total += t.weight;
        lazyTerms.push_back(LazyTermCand{level(var(rl)), t.weight, 0, ~rl, 0});
      }
    } else if (t.kind == kTermDisj) {
      Lit best = lit_Undef;
      int bestLv = INT_MAX;
      const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazySRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        if (q == nrp && !(packed & kDupBit)) continue;
        if (value(q) == l_True) {
          const int lv = level(var(q));
          if (lv < bestLv) {
            bestLv = lv;
            best = q;
            if (lv == 0) break;
          }
        }
      }
      if (best != lit_Undef) {
        total += t.weight;
        lazyTerms.push_back(LazyTermCand{bestLv, t.weight, 0, ~best, 0});
      }
    } else {
      int maxLv = 0;
      bool allFalse = true;
      const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
      for (uint32_t p = beg; p < end; p++) {
        const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
        if (q == rp) continue;
        if (value(q) != l_False) {
          allFalse = false;
          break;
        }
        const int lv = level(var(q));
        if (lv > maxLv) maxLv = lv;
      }
      if (allFalse) {
        total += t.weight;
        lazyTerms.push_back(LazyTermCand{maxLv, t.weight, 1, lit_Undef, t.data});
      }
    }
  }
  assert(total > c.bound);
  (void)total;

  // Baseline Step-1 cover synthesis: lowest decision level first, tie-break heaviest first.
  std::sort(lazyTerms.begin(), lazyTerms.end(), [](const LazyTermCand& a, const LazyTermCand& b) {
    if (a.lv != b.lv) return a.lv < b.lv;
    if (a.w != b.w) return a.w > b.w;
    return a.kind < b.kind;
  });

  __int128 acc = 0;
  size_t used = 0;
  while (used < lazyTerms.size() && acc <= c.bound) {
    acc += lazyTerms[used].w;
    used++;
  }
  assert(acc > c.bound);
  lazyPicked.assign(used, 1);
  for (size_t i = used; i > 0; i--) {
    if (acc - lazyTerms[i - 1].w > c.bound) {
      acc -= lazyTerms[i - 1].w;
      lazyPicked[i - 1] = 0;
    }
  }

  lazyConfl.clear();
  lazyConfl.push(rp);
  for (Lit q : lazyEscLits) lazyConfl.push(q);
  for (size_t i = 0; i < used; i++) {
    if (!lazyPicked[i]) continue;
    const LazyTermCand& t = lazyTerms[i];
    if (t.kind == 0) {
      lazyConfl.push(t.lit);
    } else {
      const uint32_t beg = lazySRepHead[t.si], end = lazySRepHead[t.si + 1];
      for (uint32_t p = beg; p < end; p++) {
        const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
        if (q == rp) continue;
        assert(value(q) == l_False);
        lazyConfl.push(q);
      }
    }
  }
  lazyDedupConfl();
  if (inLookahead) {
    lazyLkConflicts++;
  } else {
    lazyConflicts++;
    if (c.bound == 0)
      lazyB0Conflicts++;
    else
      lazyBposConflicts++;
    lazyLitSum += (uint64_t)lazyConfl.size();
    if (c.flags & 1) lazyNsConflicts++;
    recordViol(c.masterIdx);
  }
}

#ifndef NDEBUG
void Solver::lazyVerifyNoneViolated() const {
  for (uint32_t k = 0; k < (uint32_t)lazyLive.size(); k++) {
    const LazyLiveCon& c = lazyLive[k];
    if (c.state == kStateRetired) continue;
    if (value(c.pref) != l_False) continue;
    bool openEsc = false;
    for (uint32_t e = c.escBeg; e < c.escEnd; e++) {
      if (lazyEscUnblocked(lazyEscPool[e], c.pref)) {
        openEsc = true;
        break;
      }
    }
    if (openEsc) continue;
    assert(c.bound >= 0 && "3-tier weighted lazy watch missed a violated pref/unit constraint");
    __int128 trueW = 0;
    Lit dummy = lit_Undef;
    for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
      if (!lazyTermNonTrue(lazyTermPool[s], c.pref, dummy)) trueW += lazyTermPool[s].weight;
    }
    assert(trueW <= c.bound && "3-tier weighted lazy watch missed a violated counting constraint");
  }
  if (lazyLitFlagsSz > 0 && lazyLitFlagsSz <= 4096) {
    std::vector<uint32_t> expEsc(lazyLitFlagsSz, 0), expDisj(lazyLitFlagsSz, 0);
    uint64_t actualStale = 0;
    for (uint32_t hi = 0; hi < (uint32_t)lazyWatchEsc.size(); hi++) {
      if (lazyWatchEsc[hi].empty()) continue;
      for (uint32_t p = lazyHRepHead[hi], end = lazyHRepHead[hi + 1]; p < end; p++) {
        const uint32_t q = lazyHRepPacked[p] & kIdxMask;
        if (q < lazyLitFlagsSz) expEsc[q]++;
      }
      for (const auto& w : lazyWatchEsc[hi]) {
        const LazyLiveCon& c = lazyLive[w.k];
        if (!(c.state == kStateEsc && w.gen == c.gen &&
              (lazyEscPool[c.escCur] == hi ||
               (c.escCur2 != UINT32_MAX && lazyEscPool[c.escCur2] == hi))))
          actualStale++;
      }
    }
    for (uint32_t si = 0; si < (uint32_t)lazyWatchDisj.size(); si++) {
      if (lazyWatchDisj[si].empty()) continue;
      for (uint32_t p = lazySRepHead[si], end = lazySRepHead[si + 1]; p < end; p++) {
        const uint32_t q = lazySRepPacked[p] & kIdxMask;
        if (q < lazyLitFlagsSz) expDisj[q]++;
      }
      for (const auto& w : lazyWatchDisj[si]) {
        const LazyLiveCon& c = lazyLive[w.k];
        if (!(c.state == kStateTerms && w.gen == c.gen && lazyTermWatched[w.slot])) actualStale++;
      }
    }
    for (uint32_t li = 0; li < lazyLitFlagsSz; li++) {
      assert(expEsc[li] == lazyLitEscCnt[li]);
      assert(expDisj[li] == lazyLitDisjCnt[li]);
      uint8_t exp = 0;
      if (!lazyWatchPref[li].empty()) exp |= kFlagPrefActive;
      if (expEsc[li] > 0) exp |= kFlagEscActive;
      if (!lazyWatchTermLit.empty() && !lazyWatchTermLit[li].empty()) exp |= kFlagTermLitActive;
      if (expDisj[li] > 0) exp |= kFlagDisjActive;
      if (!lazyWatchConjLit.empty() && !lazyWatchConjLit[li].empty()) exp |= kFlagConjActive;
      assert(lazyLitFlags[li] == exp);
      for (const auto& w : lazyWatchPref[li])
        if (!(lazyLive[w.k].state == kStatePref && w.gen == lazyLive[w.k].gen)) actualStale++;
      if (!lazyWatchTermLit.empty())
        for (const auto& w : lazyWatchTermLit[li])
          if (!(lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot]))
            actualStale++;
      if (!lazyWatchConjLit.empty())
        for (const auto& w : lazyWatchConjLit[li])
          if (!(lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot]))
            actualStale++;
    }
    assert(actualStale <= lazyWatchStale);
  }
}
#endif

int Solver::lazyEmitUnit(uint32_t k, Lit imp, uint32_t skipEscIdx, uint32_t extraConjSi,
                         __int128 needCover, int propMode, bool multilocks,
                         vec<Lit>* amoTrueLits) {
  assert(value(imp) == l_Undef);
  if (propMode == 2) {
    simpleUncheckEnqueue(imp, CRef_Lazy);
    if (amoTrueLits && isSoftLits(imp)) amoTrueLits->push(imp);
    lazyPreProps++;
    return 0;
  }
  if (lazyLkReasonHead.size() > kLazyPropMax) return 0;
  if ((int)lazyLitSeen.size() < nVars()) lazyLitSeen.assign(nVars(), 0);
  if (++lazyLitSeenStamp == 0) {
    std::fill(lazyLitSeen.begin(), lazyLitSeen.end(), 0);
    lazyLitSeenStamp = 1;
  }
  const uint32_t stamp = lazyLitSeenStamp;
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  assert(value(rp) == l_False);

  lazyLkReasonLits.push_back(imp);
  lazyLitSeen[var(imp)] = stamp;

  auto addReasonLit = [&](Lit q) {
    assert(value(q) == l_False && "lazy LK unit reason contains non-false literal");
    const Var v = var(q);
    if (lazyLitSeen[v] != stamp) {
      lazyLitSeen[v] = stamp;
      lazyLkReasonLits.push_back(q);
    }
  };

  addReasonLit(rp);

  // Explain every blocked escape (excluding the forced escape itself, if any).
  for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
    if (ei == skipEscIdx) continue;
    const uint32_t hi = lazyEscPool[ei];
    Lit best = lit_Undef;
    int bestLv = INT_MAX;
    const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazyHRepPacked[p];
      const Lit q = toLit((int)(packed & kIdxMask));
      if (q == nrp && !(packed & kDupBit)) continue;
      if (value(q) == l_True) {
        const int lv = level(var(q));
        if (lv < bestLv) {
          bestLv = lv;
          best = q;
          if (lv == 0) break;
        }
      }
    }
    assert(best != lit_Undef && "escape expected blocked in lazyEmitLkUnit");
    addReasonLit(~best);
  }

  // For forced conjunctive term [D = 0] -> [D = 1]: include all other (false) literals of D.
  if (extraConjSi != UINT32_MAX) {
    const uint32_t beg = lazySRepHead[extraConjSi], end = lazySRepHead[extraConjSi + 1];
    for (uint32_t p = beg; p < end; p++) {
      const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
      if (q == rp || q == imp) continue;
      addReasonLit(q);
    }
  }

  // For weighted counting term forcing: cover currently-True terms summing to > needCover.
  if (c.bound >= 0 && needCover >= 0) {
    lazyTerms.clear();
    __int128 total = 0;
    for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
      const LazyFlatTerm& t = lazyTermPool[s];
      if (t.kind == kTermLit) {
        const Lit rl = toLit((int)t.data);
        if (value(rl) == l_True) {
          total += t.weight;
          lazyTerms.push_back(LazyTermCand{level(var(rl)), t.weight, 0, ~rl, 0});
        }
      } else if (t.kind == kTermDisj) {
        Lit best = lit_Undef;
        int bestLv = INT_MAX;
        const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
        for (uint32_t p = beg; p < end; p++) {
          const uint32_t packed = lazySRepPacked[p];
          const Lit q = toLit((int)(packed & kIdxMask));
          if (q == nrp && !(packed & kDupBit)) continue;
          if (value(q) == l_True) {
            const int lv = level(var(q));
            if (lv < bestLv) {
              bestLv = lv;
              best = q;
              if (lv == 0) break;
            }
          }
        }
        if (best != lit_Undef) {
          total += t.weight;
          lazyTerms.push_back(LazyTermCand{bestLv, t.weight, 0, ~best, 0});
        }
      } else {
        int maxLv = 0;
        bool allFalse = true;
        const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
        for (uint32_t p = beg; p < end; p++) {
          const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
          if (q == rp) continue;
          if (value(q) != l_False) {
            allFalse = false;
            break;
          }
          const int lv = level(var(q));
          if (lv > maxLv) maxLv = lv;
        }
        if (allFalse) {
          total += t.weight;
          lazyTerms.push_back(LazyTermCand{maxLv, t.weight, 1, lit_Undef, t.data});
        }
      }
    }
    assert(total > needCover);
    (void)total;
    std::sort(lazyTerms.begin(), lazyTerms.end(), [](const LazyTermCand& a, const LazyTermCand& b) {
      if (a.lv != b.lv) return a.lv < b.lv;
      if (a.w != b.w) return a.w > b.w;
      return a.kind < b.kind;
    });
    __int128 acc = 0;
    size_t used = 0;
    while (used < lazyTerms.size() && acc <= needCover) {
      acc += lazyTerms[used].w;
      used++;
    }
    assert(acc > needCover);
    lazyPicked.assign(used, 1);
    for (size_t i = used; i > 0; i--) {
      if (acc - lazyTerms[i - 1].w > needCover) {
        acc -= lazyTerms[i - 1].w;
        lazyPicked[i - 1] = 0;
      }
    }
    for (size_t i = 0; i < used; i++) {
      if (!lazyPicked[i]) continue;
      const LazyTermCand& t = lazyTerms[i];
      if (t.kind == 0) {
        addReasonLit(t.lit);
      } else {
        const uint32_t beg = lazySRepHead[t.si], end = lazySRepHead[t.si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
          if (q == rp) continue;
          addReasonLit(q);
        }
      }
    }
  }

  lazyLkReasonHead.push_back((uint32_t)lazyLkReasonLits.size());
  const uint32_t ridx = (uint32_t)lazyLkReasonHead.size() - 2;
  const CRef cr = makeLazyPropCRef(ridx);
  assert((uint32_t)ca.size() < CRef_LazyPropMin);

  lazyLkProps++;
  if (skipEscIdx != UINT32_MAX)
    lazyLkPropsEsc++;
  else
    lazyLkPropsTerm++;

  if (multilocks) {
    uncheckedEnqueueForLKMultilocks(imp, cr);
    if (falseVar != var_Undef || allFalseCores.size() > 0) return 1;
  } else {
    uncheckedEnqueueForLK(imp, cr);
    if (falseVar != var_Undef) return 1;
  }
  return 0;
}

int Solver::lazyForceEscape(uint32_t k, uint32_t onlyEscIdx, int propMode, bool multilocks,
                            vec<Lit>* amoTrueLits) {
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  const uint32_t hi = lazyEscPool[onlyEscIdx];
  const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
  for (uint32_t p = beg; p < end; p++) {
    const uint32_t packed = lazyHRepPacked[p];
    const Lit q = toLit((int)(packed & kIdxMask));
    if (q == nrp && !(packed & kDupBit)) continue;
    const lbool vq = value(q);
    if (vq == l_False) continue;
    if (vq == l_True) {
      // Tautological escape became blocked by an earlier forced literal in the same escape.
      if (propMode == 2)
        lazyPreConfl++;
      else
        lazyBuildConflict(k, true);
      return 3;
    }
    const int rc =
        lazyEmitUnit(k, ~q, onlyEscIdx, UINT32_MAX, -1, propMode, multilocks, amoTrueLits);
    if (rc != 0) return rc;
  }
  return 0;
}

int Solver::lazyForceTerms(uint32_t k, __int128 slack, int propMode, bool multilocks,
                           vec<Lit>* amoTrueLits) {
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    const LazyFlatTerm& t = lazyTermPool[s];
    if ((__int128)t.weight <= slack) break;  // terms sorted descending by weight
    const __int128 needCover = c.bound - t.weight;
    if (t.kind == kTermLit) {
      const Lit rl = toLit((int)t.data);
      if (value(rl) == l_Undef) {
        const int rc =
            lazyEmitUnit(k, ~rl, UINT32_MAX, UINT32_MAX, needCover, propMode, multilocks, amoTrueLits);
        if (rc != 0) return rc;
      }
    } else if (t.kind == kTermDisj) {
      const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
      bool alreadyTrue = false;
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazySRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        if (q == nrp && !(packed & kDupBit)) continue;
        if (value(q) == l_True) {
          alreadyTrue = true;
          break;
        }
      }
      if (alreadyTrue) continue;
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazySRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        if (q == nrp && !(packed & kDupBit)) continue;
        if (value(q) == l_Undef) {
          const int rc =
              lazyEmitUnit(k, ~q, UINT32_MAX, UINT32_MAX, needCover, propMode, multilocks, amoTrueLits);
          if (rc != 0) return rc;
        }
      }
    } else {
      // kTermConj: forcing [D = 0] False means forcing [D = 1]; unit iff exactly 1 Undef and 0 True.
      const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
      Lit undefLit = lit_Undef;
      int nUndef = 0;
      bool hasTrue = false;
      for (uint32_t p = beg; p < end; p++) {
        const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
        if (q == rp) continue;
        const lbool vq = value(q);
        if (vq == l_True) {
          hasTrue = true;
          break;
        }
        if (vq == l_Undef) {
          if (++nUndef > 1) break;
          undefLit = q;
        }
      }
      if (!hasTrue && nUndef == 1) {
        const int rc =
            lazyEmitUnit(k, undefLit, UINT32_MAX, t.data, needCover, propMode, multilocks, amoTrueLits);
        if (rc != 0) return rc;
      }
    }
  }
  return 0;
}

int Solver::lazyScanTrail(bool inLookahead, int propMode, bool multilocks, vec<Lit>* amoTrueLits) {
  for (int i = lazyQhead; i < trail.size(); i++) {
    const Lit l = trail[i];
    const uint32_t li = (uint32_t)toInt(l);
    if (li >= lazyLitFlagsSz) {
      lazyQhead = i + 1;
      continue;
    }
    const uint8_t fl = lazyLitFlags[li];
    if (!fl) {
      lazyQhead = i + 1;
      continue;
    }

    // Tier 0: constraints parked on ~pref.
    if (fl & kFlagPrefActive) {
      auto& ws = lazyWatchPref[li];
      size_t out = 0;
      for (size_t wi = 0; wi < ws.size(); wi++) {
        const LazyWatch w = ws[wi];
        if (w.gen != lazyLive[w.k].gen) continue;
        lazyWakesPref++;
        const int rc = lazyTryEnterEscOrTerms(w.k, UINT32_MAX, UINT32_MAX, inLookahead, propMode,
                                              multilocks, amoTrueLits);
        if (rc != 0) {
          if (rc == 2) ws[out++] = w;
          for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
          ws.resize(out);
          if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
          lazyQhead = i;
          return (rc == 1) ? 1 : 2;
        }
      }
      ws.resize(out);
      if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
    }

    // Tier 1: constraints parked on an open hard escape containing l.
    if (fl & kFlagEscActive) {
      for (uint32_t p = lazyHHead[li], end = lazyHHead[li + 1]; p < end; p++) {
        const uint32_t entry = lazyHData[p];
        const uint32_t hi = entry & kIdxMask;
        if (!(lazyEscActiveBits[hi >> 6] & (1ULL << (hi & 63)))) continue;
        auto& ws = lazyWatchEsc[hi];
        const bool isDup = (entry & kDupBit) != 0;
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyWatch w = ws[wi];
          LazyLiveCon& c = lazyLive[w.k];
          if (w.gen != c.gen || c.state != kStateEsc) continue;
          const bool hit1 = (lazyEscPool[c.escCur] == hi);
          const bool hit2 = (c.escCur2 != UINT32_MAX && lazyEscPool[c.escCur2] == hi);
          if (!hit1 && !hit2) continue;
          if (!isDup && l == ~c.pref) {
            ws[out++] = w;
            continue;
          }
          lazyWakesEsc++;
          if (value(c.pref) != l_False) {
            if (c.escCur2 != UINT32_MAX) lazyWatchStale++;
            if (c.escEnd - c.escBeg > 1) {
              c.escCur = (c.escCur + 1 < c.escEnd) ? (c.escCur + 1) : c.escBeg;
            }
            c.gen++;
            c.state = kStatePref;
            c.escCur2 = UINT32_MAX;
            lazyPushPrefWatch((uint32_t)toInt(~c.pref), LazyWatch{w.k, c.gen});
            continue;
          }
          const uint32_t excl = hit1 ? c.escCur : c.escCur2;
          const uint32_t keep = hit1 ? c.escCur2 : c.escCur;
          const int rc = lazyTryEnterEscOrTerms(w.k, excl, keep, inLookahead, propMode, multilocks,
                                                amoTrueLits);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyDeactivateEsc(hi);
            lazyQhead = i;
            return (rc == 1) ? 1 : 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyDeactivateEsc(hi);
      }
    }

    // Tier 2: constraints actively watching weighted terms.
    if (fl & kFlagTermAny) {
      // Tier 2a: one-literal terms becoming True.
      if (fl & kFlagTermLitActive) {
        auto& ws = lazyWatchTermLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          if (w.gen != lazyLive[w.k].gen || !lazyTermWatched[w.slot]) continue;
          lazyWakesTerm++;
          const int rc = lazyWakeTerm(w.k, w.slot, inLookahead, propMode, multilocks, amoTrueLits);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagTermLitActive;
            lazyQhead = i;
            return (rc == 1) ? 1 : 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagTermLitActive;
      }

      // Tier 2b: disjunctive terms [E = 1] becoming True.
      if (fl & kFlagDisjActive) {
        for (uint32_t p = lazyDisjHead[li], end = lazyDisjHead[li + 1]; p < end; p++) {
          const uint32_t entry = lazyDisjData[p];
          const uint32_t si = entry & kIdxMask;
          if (!(lazyDisjActiveBits[si >> 6] & (1ULL << (si & 63)))) continue;
          auto& ws = lazyWatchDisj[si];
          const bool isDup = (entry & kDupBit) != 0;
          size_t out = 0;
          for (size_t wi = 0; wi < ws.size(); wi++) {
            const LazyTermWatch w = ws[wi];
            const LazyLiveCon& c = lazyLive[w.k];
            if (w.gen != c.gen || !lazyTermWatched[w.slot]) continue;
            if (!isDup && l == ~c.pref) {
              ws[out++] = w;
              continue;
            }
            lazyWakesTerm++;
            const int rc =
                lazyWakeTerm(w.k, w.slot, inLookahead, propMode, multilocks, amoTrueLits);
            if (rc != 0) {
              if (rc == 2) ws[out++] = w;
              for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
              ws.resize(out);
              if (out == 0) lazyDeactivateDisj(si);
              lazyQhead = i;
              return (rc == 1) ? 1 : 2;
            }
          }
          ws.resize(out);
          if (out == 0) lazyDeactivateDisj(si);
        }
      }

      // Tier 2c: conjunctive terms [D = 0] whose watched literal became False (~l on trail).
      if (fl & kFlagConjActive) {
        auto& ws = lazyWatchConjLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          if (w.gen != lazyLive[w.k].gen || !lazyTermWatched[w.slot]) continue;
          lazyWakesTerm++;
          const int rc = lazyWakeTerm(w.k, w.slot, inLookahead, propMode, multilocks, amoTrueLits);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
            lazyQhead = i;
            return (rc == 1) ? 1 : 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
      }
    }

    lazyQhead = i + 1;
  }

  return 0;
}

bool Solver::lazyCheck(bool inLookahead) {
  if (!encLazy || lazyCons.empty()) return false;
  if (inLookahead) {
    lazyLkChecks++;
    assert(!lazyNeedsRebuild && eliminatedVars.size() == lazyElimSynced &&
           lazyOccVars >= staticNbVars);
  } else {
    lazyChecks++;
    if (lazyNeedsSync()) lazyRebuild();
  }
  if (lazyLive.empty() || lazyQhead >= trail.size()) return false;
  if (!inLookahead && lazyWatchStale >= lazyWatchGcLimit) lazyWatchGC();

  if (lazyScanTrail(inLookahead, 0, false, nullptr) != 0) return true;
#ifndef NDEBUG
  lazyVerifyNoneViolated();
#endif
  return false;
}

// H1b: Lookahead lazy unit propagation & conflict detection.
// Returns: 0 = clean (lazyQhead == trail.size()), 1 = soft conflict hit during enqueue,
//          2 = lazy conflict in lazyConfl (CRef_Lazy).
int Solver::lazyPropagateLK(bool multilocks) {
  if (!encLazy || lazyCons.empty()) return 0;
  lazyLkChecks++;
  assert(!lazyNeedsRebuild && eliminatedVars.size() == lazyElimSynced &&
         lazyOccVars >= staticNbVars);
  if (lazyLive.empty() || lazyQhead >= trail.size()) {
    lazyLkTouched = false;
    return 0;
  }
  const int rc = lazyScanTrail(true, 1, multilocks, nullptr);
  if (rc != 0) return rc;
  lazyLkTouched = false;
#ifndef NDEBUG
  lazyVerifyNoneViolated();
#endif
  return 0;
}

// H3a: Pre-search lazy unit propagation & conflict detection inside simplePropagate /
// simplePropagateForAMO (no reason clauses or lazyBuildConflict needed).
// Returns true on lazy conflict, false otherwise.
bool Solver::lazyPropagateSimple(vec<Lit>* amoTrueLits) {
  if (!encLazy || lazyCons.empty()) return false;
  if (lazyNeedsSync()) lazyRebuild();
  if (lazyLive.empty() || lazyQhead >= trail.size()) {
    lazyLkTouched = false;
    return false;
  }
  if (lazyWatchStale >= lazyWatchGcLimit) lazyWatchGC();
  const int rc = lazyScanTrail(false, 2, false, amoTrueLits);
  if (rc != 0) return true;
  lazyLkTouched = false;
#ifndef NDEBUG
  lazyVerifyNoneViolated();
#endif
  return false;
}

// On-demand root promotion: expand hot compact constraints into aux-free plain
// hard clauses at decision level 0 and retire them from lazy checking.
bool Solver::lazyPromoteAtRoot() {
  assert(decisionLevel() == 0);
  if (!encLazy || encLazyPromote <= 0 || lazyPromoteQueue.empty()) return true;
  const double tStart = cpuTime();

  if (lazyNeedsSync()) lazyRebuild();

  std::vector<uint32_t> queue;
  queue.swap(lazyPromoteQueue);

  const int nVarsLive = staticNbVars;
  const uint64_t cap = (uint64_t)std::max(1, encLazyPromoteCap);
  auto liveRep = [&](Lit l) -> Lit {
    Lit r = getRpr(l);
    if (var(r) >= nVarsLive || isEliminated(var(r))) return lit_Undef;
    return r;
  };
  auto isL0True = [&](Lit l) -> bool { return value(l) == l_True && level(var(l)) == 0; };
  auto isL0False = [&](Lit l) -> bool { return value(l) == l_False && level(var(l)) == 0; };

  auto retireLive = [&](uint32_t mk) {
    lazyPromoted[mk] = 1;
    if (mk < lazyMasterToLive.size()) {
      const int32_t lk = lazyMasterToLive[mk];
      if (lk >= 0 && lk < (int32_t)lazyLive.size()) {
        LazyLiveCon& lc = lazyLive[lk];
        if (lc.state == kStatePref) {
          lazyWatchStale++;
        } else if (lc.state == kStateEsc) {
          lazyWatchStale += (lc.escCur2 != UINT32_MAX ? 2u : 1u);
        } else if (lc.state == kStateTerms) {
          for (uint32_t s = lc.termBeg; s < lc.termEnd; s++) {
            if (lazyTermWatched[s]) {
              lazyWatchStale++;
              lazyTermWatched[s] = 0;
            }
          }
          lc.watchW = 0;
          lazyTermActiveCount--;
        }
        lc.state = kStateRetired;
        lc.gen++;
      }
    }
  };

  struct PromoTerm {
    int64_t w;
    uint8_t kind;  // 0: lit, 1: disj, 2: conj
    Lit lit;
    std::vector<Lit> lits;  // for disj/conj: live literals
  };

  vec<Lit> ps;
  auto emitClause = [&](const std::vector<Lit>& raw) -> int {
    // Returns: 1 = ok, 0 = root conflict (return false), 2 = skipped (taut/sat/dup)
    ps.clear();
    for (Lit l : raw) {
      const lbool val = value(l);
      if (val == l_True) return 2;
      if (val == l_False) continue;
      ps.push(l);
    }
    if (ps.size() == 0) return 0;
    std::sort(&ps[0], &ps[0] + ps.size());
    int j = 0;
    for (int i = 0; i < ps.size(); i++) {
      if (j > 0 && ps[i] == ps[j - 1]) continue;
      if (j > 0 && ps[i] == ~ps[j - 1]) return 2;  // tautology
      ps[j++] = ps[i];
    }
    ps.shrink(ps.size() - j);
    if (ps.size() == 0) return 0;
    if (ps.size() == 1) {
      if (value(ps[0]) == l_True) return 2;
      if (value(ps[0]) == l_False) return 0;
      uncheckedEnqueue(ps[0]);
      if (propagate() != CRef_Undef || softConflictFlag) {
        softConflictFlag = false;
        return 0;
      }
      lazyPromotedClauses++;
      return 1;
    }
    const uint64_t h = lazyHashLits(&ps[0], (uint32_t)ps.size());
    if (!lazyPromoSeen.insert(&ps[0], (uint32_t)ps.size(), h)) {
      lazyPromoteDups++;
      return 2;
    }
    CRef cr = ca.alloc(ps, false);
    ca[cr].setAcdc(true);
    clauses.push(cr);
    attachClause(cr);
    lazyPromotedClauses++;
    return 1;
  };

  std::vector<std::vector<Lit>> liveEscs;
  std::vector<std::pair<uint32_t, __int128>> litAcc;
  std::vector<std::pair<uint32_t, int64_t>> mergedLits;
  std::vector<PromoTerm> terms;

  for (uint32_t mk : queue) {
    if (lazyPromoted[mk] || lazyUnpromotableEpoch[mk] == lazyEpoch) continue;
    const LazyMasterCon& c = lazyCons[mk];
    const Lit rp = liveRep(c.pref);
    if (rp == lit_Undef || isL0True(rp)) continue;
    const Lit nrp = ~rp;

    // 1. Collect live escapes (skip promotion if any escape lost an eliminated lit).
    liveEscs.clear();
    bool skipPromo = false;
    bool permEscSaved = false;
    uint64_t escProd = 1;
    for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
      const uint32_t hi = lazyMasterEsc[ei];
      if (lazyHHasUndef[hi]) {
        skipPromo = true;
        break;
      }
      bool blockedL0 = false;
      std::vector<Lit> el;
      const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazyHRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        const bool isDup = (packed & kDupBit) != 0;
        if (q == nrp && !isDup) continue;
        if (q == nrp || isL0True(q)) {
          blockedL0 = true;
          break;
        }
        if (q == rp || isL0False(q)) continue;
        el.push_back(~q);
      }
      if (blockedL0) continue;
      if (el.empty()) {
        permEscSaved = true;
        break;
      }
      if (escProd > cap / (uint64_t)el.size()) {
        skipPromo = true;
        break;
      }
      escProd *= (uint64_t)el.size();
      liveEscs.push_back(std::move(el));
    }
    if (permEscSaved) {
      retireLive(mk);
      continue;
    }
    if (skipPromo) {
      lazyPromoteSkipped++;
      lazyUnpromotableEpoch[mk] = lazyEpoch;
      continue;
    }

    // 2. Simplify terms under current level-0 assignments.
    __int128 liveBound = c.bound;
    litAcc.clear();
    mergedLits.clear();
    terms.clear();

    if (liveBound >= 0) {
      for (uint32_t li = c.litsBeg; li < c.litsEnd; li++) {
        const Lit rl = liveRep(lazyMasterLits[li].first);
        const int64_t w = lazyMasterLits[li].second;
        if (rl == lit_Undef || rl == rp || isL0False(rl)) continue;
        if (rl == nrp || isL0True(rl)) {
          liveBound -= w;
          continue;
        }
        litAcc.emplace_back((uint32_t)toInt(rl), (__int128)w);
      }
      for (uint32_t di = c.disjBeg; di < c.disjEnd; di++) {
        const uint32_t si = lazyMasterDisj[di].first;
        const int64_t w = lazyMasterDisj[di].second;
        bool permTrue = false;
        std::vector<Lit> dl;
        const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const uint32_t packed = lazySRepPacked[p];
          const Lit q = toLit((int)(packed & kIdxMask));
          const bool isDup = (packed & kDupBit) != 0;
          if (q == nrp && !isDup) continue;
          if (q == nrp || isL0True(q)) {
            permTrue = true;
            break;
          }
          if (q == rp || isL0False(q)) continue;
          dl.push_back(q);
        }
        if (permTrue) {
          liveBound -= w;
        } else if (dl.size() == 1) {
          litAcc.emplace_back((uint32_t)toInt(dl[0]), (__int128)w);
        } else if (dl.size() >= 2) {
          terms.push_back(PromoTerm{w, kTermDisj, lit_Undef, std::move(dl)});
        }
      }
      for (uint32_t ci = c.conjBeg; ci < c.conjEnd; ci++) {
        const uint32_t si = lazyMasterConj[ci].first;
        const int64_t w = lazyMasterConj[ci].second;
        if (lazySHasUndef[si]) continue;
        bool impossible = false;
        std::vector<Lit> cl;
        const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
          if (q == rp) continue;
          if (q == nrp || isL0True(q)) {
            impossible = true;
            break;
          }
          if (isL0False(q)) continue;
          cl.push_back(q);
        }
        if (impossible) continue;
        if (cl.empty()) {
          liveBound -= w;
        } else if (cl.size() == 1) {
          litAcc.emplace_back((uint32_t)toInt(~cl[0]), (__int128)w);
        } else {
          terms.push_back(PromoTerm{w, kTermConj, lit_Undef, std::move(cl)});
        }
      }

      mergeAndCancelLitAcc(litAcc, liveBound, mergedLits);
      if (liveBound < 0) {
        mergedLits.clear();
        terms.clear();
      } else {
        for (const auto& p : mergedLits) {
          terms.push_back(PromoTerm{p.second, kTermLit, toLit((int)p.first), {}});
        }
        __int128 maxW = 0;
        for (const auto& t : terms) maxW += t.w;
        if (maxW <= liveBound) {
          retireLive(mk);
          continue;
        }
      }
    }

    // 3. Enumerate plain CNF clauses and check exact clause count <= cap.
    std::vector<std::vector<Lit>> planned;
    auto expandEscapes = [&](const std::vector<Lit>& base, uint64_t& count) -> bool {
      if (escProd > cap - count) return false;
      std::vector<Lit> cur = base;
      auto dfsEsc = [&](auto&& self, size_t ei) -> bool {
        if (ei == liveEscs.size()) {
          planned.push_back(cur);
          count++;
          return count <= cap;
        }
        for (Lit el : liveEscs[ei]) {
          cur.push_back(el);
          if (!self(self, ei + 1)) return false;
          cur.pop_back();
        }
        return true;
      };
      return dfsEsc(dfsEsc, 0);
    };

    bool fits = true;
    uint64_t plannedCnt = 0;
    if (liveBound < 0) {
      std::vector<Lit> base(1, rp);
      fits = expandEscapes(base, plannedCnt);
    } else {
      std::sort(terms.begin(), terms.end(), [](const PromoTerm& a, const PromoTerm& b) {
        if (a.w != b.w) return a.w > b.w;
        return a.kind < b.kind;
      });
      const size_t nT = terms.size();
      std::vector<__int128> suffix(nT + 1, 0);
      for (size_t i = nT; i > 0; i--) suffix[i - 1] = suffix[i] + terms[i - 1].w;

      std::vector<size_t> chosen;
      auto emitCover = [&](const std::vector<size_t>& cov) -> bool {
        // Compute clause expansion factor from disjunctive terms in cov.
        uint64_t mult = escProd;
        for (size_t idx : cov) {
          if (terms[idx].kind == kTermDisj) {
            const uint64_t sz = (uint64_t)terms[idx].lits.size();
            if (mult > cap / sz) return false;
            mult *= sz;
          }
        }
        if (mult > cap - plannedCnt) return false;
        std::vector<Lit> base;
        base.push_back(rp);
        std::vector<size_t> disjIdxs;
        for (size_t idx : cov) {
          const PromoTerm& t = terms[idx];
          if (t.kind == kTermLit) {
            base.push_back(~t.lit);
          } else if (t.kind == kTermConj) {
            for (Lit q : t.lits) base.push_back(q);
          } else {
            disjIdxs.push_back(idx);
          }
        }
        auto dfsDisj = [&](auto&& self, size_t di) -> bool {
          if (di == disjIdxs.size()) return expandEscapes(base, plannedCnt);
          for (Lit q : terms[disjIdxs[di]].lits) {
            base.push_back(~q);
            if (!self(self, di + 1)) return false;
            base.pop_back();
          }
          return true;
        };
        return dfsDisj(dfsDisj, 0);
      };

      auto dfsCov = [&](auto&& self, size_t idx, __int128 curW, int64_t lastW) -> bool {
        if (curW > liveBound) {
          // Minimal cover iff dropping the lightest included term (lastW, since sorted desc) <= liveBound.
          if (curW - lastW <= liveBound) return emitCover(chosen);
          return true;
        }
        if (idx == nT || curW + suffix[idx] <= liveBound) return true;
        chosen.push_back(idx);
        if (!self(self, idx + 1, curW + terms[idx].w, terms[idx].w)) return false;
        chosen.pop_back();
        return self(self, idx + 1, curW, lastW);
      };
      fits = dfsCov(dfsCov, 0, 0, 0);
    }

    if (!fits) {
      lazyPromoteSkipped++;
      lazyUnpromotableEpoch[mk] = lazyEpoch;
      continue;
    }

    for (const auto& cl : planned) {
      if (emitClause(cl) == 0) {
        lazyPromoteCpu += cpuTime() - tStart;
        return false;
      }
    }
    retireLive(mk);
    lazyPromotedCount++;
  }

  lazyPromoteCpu += cpuTime() - tStart;
  return true;
}

int64_t Solver::lazyPolishModel() {
  if (!encLazy || lazyCons.empty() || UB <= 0) return 0;
  auto mval = [&](Lit l) -> bool {
    const bool vt = (model[var(l)] == l_True);
    return sign(l) ? !vt : vt;
  };
  int64_t totalSaved = 0;
  for (int pass = 0; pass < 8 && UB > 0; pass++) {
    uint64_t passFlips = 0;
    for (const LazyMasterCon& c : lazyCons) {
      if (!(c.flags & 4)) continue;  // pure single-variable Lemma 2.4' constraints only
      if (mval(c.pref)) continue;
      bool blocked = true;
      for (uint32_t e = c.escBeg; e < c.escEnd; e++) {
        const uint32_t hi = lazyMasterEsc[e];
        bool satOther = false;
        for (uint32_t p = lazyMHHead[hi], pe = lazyMHHead[hi + 1]; p < pe; p++) {
          const Lit q = lazyMHLits[p];
          if (q != ~c.pref && mval(q)) {
            satOther = true;
            break;
          }
        }
        if (!satOther) {
          blocked = false;
          break;
        }
      }
      if (!blocked) continue;
      __int128 total = 0;
      for (uint32_t i = c.litsBeg; i < c.litsEnd; i++) {
        if (mval(lazyMasterLits[i].first)) total += (__int128)lazyMasterLits[i].second;
      }
      for (uint32_t i = c.conjBeg; i < c.conjEnd; i++) {
        const uint32_t si = lazyMasterConj[i].first;
        bool allOtherFalse = true;
        for (uint32_t p = lazyMSHead[si], pe = lazyMSHead[si + 1]; p < pe; p++) {
          const Lit q = lazyMSLits[p];
          if (q != c.pref && mval(q)) {
            allOtherFalse = false;
            break;
          }
        }
        if (allOtherFalse) total += (__int128)lazyMasterConj[i].second;
      }
      for (uint32_t i = c.disjBeg; i < c.disjEnd; i++) {
        const uint32_t si = lazyMasterDisj[i].first;
        bool anyOtherTrue = false;
        for (uint32_t p = lazyMSHead[si], pe = lazyMSHead[si + 1]; p < pe; p++) {
          const Lit q = lazyMSLits[p];
          if (q != ~c.pref && mval(q)) {
            anyOtherTrue = true;
            break;
          }
        }
        if (anyOtherTrue) total += (__int128)lazyMasterDisj[i].second;
      }
      const __int128 strictBound =
          (c.flags & 1) ? (__int128)c.bound : (__int128)c.bound + 1;
      const __int128 delta = total - strictBound;
      if (delta > 0) {
        assert(delta <= (__int128)UB);
        const int64_t gain = (int64_t)delta;
        model[var(c.pref)] = sign(c.pref) ? l_False : l_True;
        UB -= gain;
        totalSaved += gain;
        lazyPolishFlips++;
        passFlips++;
        if (UB == 0) break;
      }
    }
    if (passFlips == 0) break;
  }
  lazyPolishSaved += totalSaved;
  return totalSaved;
}

void Solver::lazyPrint() const {
  const double avgLits = lazyConflicts ? (double)lazyLitSum / (double)lazyConflicts : 0.0;
  printf("c acdc-lazy {\"strict\": %" PRIu64 ", \"ns\": %" PRIu64 ", \"units_lazy\": %" PRIu64
         ", \"enc_units\": %" PRIu64 ", \"enc_rounds\": %" PRIu64 ", \"rebuilds\": %" PRIu64
         ", \"recovers\": %" PRIu64 ", \"checks\": %" PRIu64 ", \"conflicts\": %" PRIu64
         ", \"pref_confl\": %" PRIu64 ", \"b0_confl\": %" PRIu64 ", \"bpos_confl\": %" PRIu64
         ", \"ns_confl\": %" PRIu64 ", \"l0_unsat\": %" PRIu64 ", \"avg_lits\": %.2f"
         ", \"pre_lk\": %d, \"lk\": %d, \"lk_prop\": %d, \"pre_prop\": %d, \"bin\": %d"
         ", \"on_conflict\": %d, \"polish\": %d, \"sattime_pure\": %d"
         ", \"pre_lk_confl\": %" PRIu64 ", \"lk_checks\": %" PRIu64 ", \"lk_skipped\": %" PRIu64
         ", \"lk_confl\": %" PRIu64 ", \"lk_cores\": %" PRIu64 ", \"lk_units\": %" PRIu64
         ", \"lk_props\": %" PRIu64 ", \"lk_props_esc\": %" PRIu64 ", \"lk_props_term\": %" PRIu64
         ", \"bin_clauses\": %" PRIu64 ", \"bin_units\": %" PRIu64 ", \"bin_retired\": %" PRIu64
         ", \"pre_props\": %" PRIu64 ", \"pre_confl\": %" PRIu64
         ", \"polish_flips\": %" PRIu64 ", \"polish_saved\": %" PRId64
         ", \"sattime_skipped\": %" PRIu64
         ", \"wakes_pref\": %" PRIu64 ", \"wakes_esc\": %" PRIu64 ", \"wakes_term\": %" PRIu64
         ", \"watch_gc\": %" PRIu64 ", \"promote_k\": %d, \"promote_cap\": %d"
         ", \"promoted\": %" PRIu64 ", \"promote_clauses\": %" PRIu64
         ", \"promote_skipped\": %" PRIu64 ", \"promote_dups\": %" PRIu64
         ", \"lift_tseit\": %" PRIu64 ", \"lift_1h\": %" PRIu64 ", \"lift_kh\": %" PRIu64
         ", \"swap_cons\": %" PRIu64 ", \"swap_units\": %" PRIu64
         ", \"enc_time\": %.4f, \"init_cpu\": %.4f, \"rebuild_cpu\": %.4f, \"promote_cpu\": %.4f}\n",
         lazyStrictCons, lazyNsCons, lazyUnitCons, encUnits, encRounds, lazyRebuilds, lazyRecovers,
         lazyChecks, lazyConflicts, lazyPrefConflicts, lazyB0Conflicts, lazyBposConflicts,
         lazyNsConflicts, lazyLevel0Unsat, avgLits, encLazyPreLk ? 1 : 0, encLazyLk ? 1 : 0,
         encLazyLkProp ? 1 : 0, encLazyPreProp ? 1 : 0, encLazyBin ? 1 : 0,
         encLazyOnConflict ? 1 : 0, encLazyPolish ? 1 : 0,
         encLazySattimePure ? 1 : 0, lazyPreLkConflicts,
         lazyLkChecks, lazyLkSkipped, lazyLkConflicts, lazyLkCores, lazyLkUnits, lazyLkProps,
         lazyLkPropsEsc, lazyLkPropsTerm, lazyBinClauses, lazyBinUnits, lazyBinRetired,
         lazyPreProps, lazyPreConfl, lazyPolishFlips, lazyPolishSaved, lazySattimeSkipped,
         lazyWakesPref, lazyWakesEsc, lazyWakesTerm, lazyWatchGcs, encLazyPromote,
         encLazyPromoteCap, lazyPromotedCount, lazyPromotedClauses, lazyPromoteSkipped,
         lazyPromoteDups, encLiftTseit, encLift1H, encLiftKH, encSwapCons, encSwapUnits,
         encTime, lazyInitCpu, lazyRebuildCpu, lazyPromoteCpu);
  fflush(stdout);
}

}  // namespace Minisat
