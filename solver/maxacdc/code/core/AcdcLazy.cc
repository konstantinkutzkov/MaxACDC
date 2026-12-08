// MaxACDC lazy constraint evaluator (-acdc-lazy, with -acdc-encode):
// Holds exact Lemma 2.4' comparison constraints natively in flat CSR storage without adding
// upfront clauses or auxiliary variables. Active across both bottom-up and top-down search
// (reset cleanly on cancelUntilBeginning), with pre-lookahead conflict checks, 1-bit probe-gated
// lookahead core/unit extraction (lazyLkTouched), pre-search lazy unit propagation in
// simplePropagate(), and optional level-0 promotion of hot compact constraints.
//
// Three-tier hierarchical watched state machine (zero backtrack undo; epoch rebuilt only when
// equivLits, eliminatedVars, or live variable count changes):
//   Tier 0 (kStatePref):  watch ~pref only; zero work on escapes/terms while pref != False.
//   Tier 1 (kStateEsc):   watch 1 unblocked escape clause (2 escapes for bound < 0 under pre-prop).
//   Tier 2 (kStateTerms): watch heaviest-first non-true terms with total weight >= needSafe
//                         (plus watchMaxW slack under pre-prop so remaining single terms can force).
// Non-watched/auxiliary variables above lazyMaxWatchedVar are skipped in O(1).

#include <algorithm>
#include <cassert>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

namespace {
constexpr uint32_t kDupBit = 0x80000000U;
constexpr uint32_t kIdxMask = 0x7FFFFFFFU;
constexpr uint8_t kStatePref = 0;
constexpr uint8_t kStateEsc = 1;
constexpr uint8_t kStateTerms = 2;
constexpr uint8_t kStateRetired = 3;
constexpr uint8_t kFlagPrefActive = 1u << 0;
constexpr uint8_t kFlagEscActive = 1u << 1;
constexpr uint8_t kFlagTermLitActive = 1u << 2;
constexpr uint8_t kFlagDisjActive = 1u << 3;
constexpr uint8_t kFlagConjActive = 1u << 4;
constexpr uint8_t kFlagTermAny = kFlagTermLitActive | kFlagDisjActive | kFlagConjActive;

int lazyGcd(int a, int b) {
  while (b != 0) {
    int t = a % b;
    a = b;
    b = t;
  }
  return a;
}

uint64_t lazyHashLits(const Lit* p, size_t n) {
  uint64_t h = 0x9e3779b97f4a7c15ULL ^ (uint64_t)n;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ (uint64_t)(uint32_t)toInt(p[i])) * 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
  }
  h ^= h >> 30;
  h *= 0xbf58476d1ce4e5b9ULL;
  h ^= h >> 27;
  h *= 0x94d049bb133111ebULL;
  return h ^ (h >> 31);
}
}  // namespace

void Solver::lazyInit(std::vector<EncC>& cs, std::vector<Lit>& fix,
                      std::vector<std::vector<Lit>>& H, std::vector<std::vector<Lit>>& S) {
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
  lazyStrictCons = lazyNsCons = lazyUnitCons = 0;

  // Stage 1: Compact referenced hard escape clauses into flat CSR and release H immediately.
  std::vector<int32_t> hMap(H.size(), -1);
  uint32_t nH = 0;
  size_t totalHLits = 0;
  for (const EncC& c : cs) {
    for (int hi : c.esc) {
      if (hMap[hi] < 0) {
        hMap[hi] = (int32_t)nH++;
        totalHLits += H[hi].size();
      }
    }
  }
  lazyMHHead.resize((size_t)nH + 1);
  lazyMHLits.reserve(totalHLits);
  {
    std::vector<int> hOrder(nH);
    for (size_t hi = 0; hi < H.size(); hi++)
      if (hMap[hi] >= 0) hOrder[(size_t)hMap[hi]] = (int)hi;
    for (uint32_t m = 0; m < nH; m++) {
      lazyMHHead[m] = (uint32_t)lazyMHLits.size();
      const auto& cl = H[hOrder[m]];
      lazyMHLits.insert(lazyMHLits.end(), cl.begin(), cl.end());
    }
    lazyMHHead[nH] = (uint32_t)lazyMHLits.size();
  }
  std::vector<std::vector<Lit>>().swap(H);

  // Stage 2: Compact referenced long soft clauses into flat CSR and release S immediately.
  std::vector<int32_t> sMap(S.size(), -1);
  uint32_t nS = 0;
  size_t totalSLits = 0;
  for (const EncC& c : cs) {
    if (!c.conj.empty()) lazyHasConj = true;
    for (int si : c.conj) {
      if (sMap[si] < 0) {
        sMap[si] = (int32_t)nS++;
        totalSLits += S[si].size();
      }
    }
    for (int si : c.disj) {
      if (sMap[si] < 0) {
        sMap[si] = (int32_t)nS++;
        totalSLits += S[si].size();
      }
    }
  }
  lazyMSHead.resize((size_t)nS + 1);
  lazyMSLits.reserve(totalSLits);
  {
    std::vector<int> sOrder(nS);
    for (size_t si = 0; si < S.size(); si++)
      if (sMap[si] >= 0) sOrder[(size_t)sMap[si]] = (int)si;
    for (uint32_t m = 0; m < nS; m++) {
      lazyMSHead[m] = (uint32_t)lazyMSLits.size();
      const auto& cl = S[sOrder[m]];
      lazyMSLits.insert(lazyMSLits.end(), cl.begin(), cl.end());
    }
    lazyMSHead[nS] = (uint32_t)lazyMSLits.size();
  }
  std::vector<std::vector<Lit>>().swap(S);

  // Stage 3: Pack master constraints into flat CSR pools (exact reserve, zero per-con heap allocs) and release cs.
  size_t totLits = 0, totConj = 0, totDisj = 0, totEsc = 0;
  for (const EncC& c : cs) {
    totLits += c.lits.size();
    totConj += c.conj.size();
    totDisj += c.disj.size();
    totEsc += c.esc.size();
  }
  lazyCons.reserve(cs.size() + fix.size());
  lazyMasterLits.reserve(totLits);
  lazyMasterConj.reserve(totConj);
  lazyMasterDisj.reserve(totDisj);
  lazyMasterEsc.reserve(totEsc);

  for (const EncC& c : cs) {
    LazyMasterCon lc;
    lc.pref = c.pref;
    lc.bound = c.bound;
    lc.litsBeg = (uint32_t)lazyMasterLits.size();
    for (const auto& p : c.lits) lazyMasterLits.emplace_back(p.first, (int32_t)p.second);
    lc.litsEnd = (uint32_t)lazyMasterLits.size();
    lc.conjBeg = (uint32_t)lazyMasterConj.size();
    for (int si : c.conj) lazyMasterConj.push_back((uint32_t)sMap[si]);
    lc.conjEnd = (uint32_t)lazyMasterConj.size();
    lc.disjBeg = (uint32_t)lazyMasterDisj.size();
    for (int si : c.disj) lazyMasterDisj.push_back((uint32_t)sMap[si]);
    lc.disjEnd = (uint32_t)lazyMasterDisj.size();
    lc.escBeg = (uint32_t)lazyMasterEsc.size();
    for (int hi : c.esc) lazyMasterEsc.push_back((uint32_t)hMap[hi]);
    lc.escEnd = (uint32_t)lazyMasterEsc.size();
    lc.flags = (c.ns ? 1 : 0) | (c.pureSingle ? 4 : 0);
    if (c.ns) lazyNsCons++;
    else lazyStrictCons++;
    lazyCons.push_back(lc);
  }
  std::vector<EncC>().swap(cs);
  std::vector<int32_t>().swap(hMap);
  std::vector<int32_t>().swap(sMap);

  std::unordered_set<int> seenFix;
  for (Lit u : fix) {
    if (!seenFix.insert(toInt(u)).second) continue;
    LazyMasterCon lc;
    lc.pref = u;
    lc.bound = -1;
    lc.litsBeg = lc.litsEnd = (uint32_t)lazyMasterLits.size();
    lc.conjBeg = lc.conjEnd = (uint32_t)lazyMasterConj.size();
    lc.disjBeg = lc.disjEnd = (uint32_t)lazyMasterDisj.size();
    lc.escBeg = lc.escEnd = (uint32_t)lazyMasterEsc.size();
    lc.flags = 2;  // isUnit
    lazyUnitCons++;
    lazyCons.push_back(lc);
  }
  std::vector<Lit>().swap(fix);

  lazyActive = !lazyCons.empty();
  lazyNeedsRebuild = lazyActive;
  lazyQhead = 0;
  lazyOccVars = 0;
  lazyMaxWatchedVar = -1;
  lazyLitFlags.clear();
  lazyLitFlagsSz = 0;
  lazyLitEscCnt.clear();
  lazyLitDisjCnt.clear();
  lazyLkTouched = false;
  lazyElimSynced = lazyActive ? -1 : eliminatedVars.size();
  lazyLiveVarUsed.clear();
  lazyEpoch = 0;
  lazyViolCount.assign(lazyCons.size(), 0);
  lazyPromoted.assign(lazyCons.size(), 0);
  lazyUnpromotableEpoch.assign(lazyCons.size(), 0);
  lazyPromoteQueue.clear();
  lazyInitCpu += cpuTime() - tStart;
}

void Solver::lazyResetForRecover() {
  lazyActive = !lazyCons.empty();
  lazyNeedsRebuild = lazyActive;
  lazyQhead = 0;
  lazyLitFlags.clear();
  lazyLitFlagsSz = 0;
  lazyLitEscCnt.clear();
  lazyLitDisjCnt.clear();
  lazyLkTouched = false;
  std::fill(lazyPromoted.begin(), lazyPromoted.end(), 0);
  std::fill(lazyViolCount.begin(), lazyViolCount.end(), 0);
  std::fill(lazyUnpromotableEpoch.begin(), lazyUnpromotableEpoch.end(), 0);
  lazyPromoteQueue.clear();
  lazyPromPool.clear();
  lazyPromOff.clear();
  lazyPromLen.clear();
  lazyPromHash.clear();
  lazyPromSlots.clear();
  lazyElimSynced = lazyActive ? -1 : eliminatedVars.size();
  lazyRecovers++;
}

void Solver::lazyRebuild() {
  const double tStart = cpuTime();
  const int nVarsLive = lazyLiveVars();
  (void)nVarsLive;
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

  // 1. Pre-compile flat live representatives for hard escape clauses (with dup bit).
  const uint32_t nH = lazyNumH();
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
  const uint32_t nS = lazyNumS();
  lazyHRepHead.resize((size_t)nH + 1);
  lazyHRepPacked.clear();
  std::vector<ClauseSum> hSum(nH);
  for (uint32_t hi = 0; hi < nH; hi++) {
    lazyHRepHead[hi] = (uint32_t)lazyHRepPacked.size();
    ClauseSum& hs = hSum[hi];
    st++;
    for (uint32_t q = lazyMHHead[hi], qe = lazyMHHead[hi + 1]; q < qe; q++) {
      const Lit rl = liveRep(lazyMHLits[q]);
      if (rl == lit_Undef) continue;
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

  // 2. Pre-compile flat live representatives for long soft clauses (with dup bit & undef flag).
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

  // 3. Compile live constraints, folding level-0 units & ~rp terms, and pruning dead constraints.
  lazyEpoch++;
  lazyLive.clear();
  lazyLive.reserve(lazyCons.size());
  lazyMasterToLive.assign(lazyCons.size(), -1);
  lazyEscPool.clear();
  lazyTermPool.clear();

  std::vector<uint8_t> hUsed(nH, 0);
  std::vector<uint8_t> sDisjUsed(nS, 0);
  std::vector<uint32_t> tmpEsc, tmpDisj, tmpConj;
  std::vector<std::pair<uint32_t, int32_t>> tmpLits;

  for (uint32_t mk = 0; mk < (uint32_t)lazyCons.size(); mk++) {
    if (lazyPromoted[mk] == 2) continue;
    const LazyMasterCon& c = lazyCons[mk];
    const Lit rp = liveRep(c.pref);
    if (rp == lit_Undef || isL0True(rp)) continue;
    const Lit nrp = ~rp;

    tmpEsc.clear();
    bool deadCon = false;
    for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
      const uint32_t hi = lazyMasterEsc[ei];
      const ClauseSum& hs = hSum[hi];
      if (hs.l0TrueCnt >= 2 || (hs.l0TrueCnt == 1 && hs.onlyL0True != nrp)) continue;
      if (hs.l0TrueCnt == 0 && !hs.hasDup) {
        if (hs.liveCnt >= 2) {
          tmpEsc.push_back(hi);
          continue;
        }
        const bool canBlock = (hs.liveCnt == 1 && hs.live1 != nrp);
        if (!canBlock) {
          deadCon = true;
          break;
        }
        tmpEsc.push_back(hi);
        continue;
      }
      bool permBlocked = false;
      bool canBlock = false;
      const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
      for (uint32_t p = beg; p < end; p++) {
        const uint32_t packed = lazyHRepPacked[p];
        const Lit q = toLit((int)(packed & kIdxMask));
        const bool isDup = (packed & kDupBit) != 0;
        if (q == nrp && !isDup) continue;
        if (q == nrp || isL0True(q)) {
          permBlocked = true;
          break;
        }
        if (!isL0False(q)) canBlock = true;
      }
      if (permBlocked) continue;
      if (!canBlock) {
        deadCon = true;
        break;
      }
      tmpEsc.push_back(hi);
    }
    if (deadCon) continue;

    int64_t liveBound = c.bound;
    tmpLits.clear();
    tmpDisj.clear();
    tmpConj.clear();

    if (liveBound >= 0) {
      st++;
      auto addLitTerm = [&](Lit rl, int32_t w) {
        if (rl == nrp || isL0True(rl)) {
          liveBound -= w;
          return;
        }
        if (rl == rp || isL0False(rl)) return;
        const uint32_t li = (uint32_t)toInt(rl);
        if (litStamp[li] != st) {
          litStamp[li] = st;
          litPos[li] = (uint32_t)tmpLits.size();
          tmpLits.emplace_back(li, w);
        } else {
          tmpLits[litPos[li]].second += w;
        }
      };

      for (uint32_t ti = c.litsBeg; ti < c.litsEnd; ti++) {
        const auto& p = lazyMasterLits[ti];
        const Lit rl = liveRep(p.first);
        if (rl != lit_Undef) addLitTerm(rl, p.second);
      }

      for (uint32_t di = c.disjBeg; di < c.disjEnd; di++) {
        const uint32_t si = lazyMasterDisj[di];
        const ClauseSum& ss = sSum[si];
        if (ss.l0TrueCnt >= 2 || (ss.l0TrueCnt == 1 && ss.onlyL0True != nrp)) {
          liveBound -= 1;
          continue;
        }
        if (ss.l0TrueCnt == 0 && !ss.hasDup && ss.liveCnt >= 4) {
          tmpDisj.push_back(si);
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
          liveBound -= 1;
        } else if (nLive == 1) {
          addLitTerm(onlyLit, 1);
        } else if (nLive >= 2) {
          tmpDisj.push_back(si);
        }
      }

      for (uint32_t ci = c.conjBeg; ci < c.conjEnd; ci++) {
        const uint32_t si = lazyMasterConj[ci];
        if (lazySHasUndef[si]) continue;
        bool impossible = false;
        int nLive = 0;
        Lit onlyLit = lit_Undef;
        const uint32_t beg = lazySRepHead[si], end = lazySRepHead[si + 1];
        for (uint32_t p = beg; p < end; p++) {
          const uint32_t packed = lazySRepPacked[p];
          const Lit q = toLit((int)(packed & kIdxMask));
          if (q == rp) continue;  // c.pref skipped; any duplicate of rp is False when rp is False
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
          liveBound -= 1;
        } else if (nLive == 1) {
          addLitTerm(~onlyLit, 1);
        } else {
          tmpConj.push_back(si);
        }
      }

      if (liveBound >= 0) {
        int64_t maxW = (int64_t)tmpDisj.size() + (int64_t)tmpConj.size();
        for (const auto& p : tmpLits) maxW += p.second;
        if (maxW <= liveBound) continue;  // constraint can never exceed bound in this epoch
      } else {
        tmpLits.clear();
        tmpDisj.clear();
        tmpConj.clear();
      }
    }

    LazyLiveCon lc;
    lc.pref = rp;
    lc.bound = liveBound < 0 ? -1 : (int32_t)liveBound;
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
    int64_t maxW = 0;
    if (lc.bound >= 0) {
      if (tmpLits.size() > 1) {
        std::sort(tmpLits.begin(), tmpLits.end(),
                  [](const std::pair<uint32_t, int32_t>& a, const std::pair<uint32_t, int32_t>& b) {
                    return a.second > b.second;
                  });
      }
      for (const auto& p : tmpLits) {
        lazyTermPool.push_back(LazyFlatTerm{p.first, p.second});
        maxW += p.second;
      }
      for (uint32_t si : tmpDisj) {
        lazyTermPool.push_back(LazyFlatTerm{si, 0});
        sDisjUsed[si] = 1;
        maxW += 1;
      }
      for (uint32_t si : tmpConj) {
        lazyTermPool.push_back(LazyFlatTerm{si, -1});
        maxW += 1;
      }
      lc.needSafe = (int32_t)(maxW - lc.bound);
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

  // 4. Collect actually-used hard escape and disjunctive occurrence pairs, compute tight watched-var span.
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

  // 5. Reset three-tier watch lists and park every live constraint in Tier 0 (watch ~pref).
  lazyHasTermLit = false;
  for (const auto& t : lazyTermPool) {
    if (t.weight > 0) {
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
    lazyWatchStale = 0;
    lazyWatchGcLimit = 8192ULL;
    lazyOccVars = nVarsLive;
    lazyMaxWatchedVar = -1;
    lazyLkTouched = false;
    lazyElimSynced = eliminatedVars.size();
    lazyNeedsRebuild = false;
    lazyQhead = 0;
    lazyRebuilds++;
    lazyRebuildCpu += cpuTime() - tStart;
    return;
  }

  // Size literal-indexed arrays tightly to 2*(maxWVar+1) instead of 2*nVarsLive so auxiliary
  // soft/cardinality variables added after encInit() take zero watch memory and skip lazyLitFlags in O(1).
  lazyLiveVarUsed.assign(nVarsLive, 0);
  int maxWVar = -1;
  auto bumpW = [&](Var v) {
    if (v > maxWVar) maxWVar = v;
    if (v >= 0 && v < nVarsLive) lazyLiveVarUsed[v] = 1;
  };
  for (uint32_t k = 0; k < (uint32_t)lazyLive.size(); k++) {
    const LazyLiveCon& c = lazyLive[k];
    bumpW(var(c.pref));
    for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
      const LazyFlatTerm& t = lazyTermPool[s];
      if (t.weight > 0) {
        bumpW(var(toLit((int)t.data)));
      } else if (t.weight < 0) {
        const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
        for (uint32_t p = beg; p < end; p++) {
          const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
          if (q == c.pref || isL0False(q)) continue;
          bumpW(var(q));
        }
      }
    }
  }
  for (const auto& p : hPairs) bumpW(var(toLit((int)p.first)));
  for (const auto& p : disjPairs) bumpW(var(toLit((int)p.first)));
  const size_t wLits = (maxWVar >= 0) ? (size_t)(maxWVar + 1) * 2 : 0;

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
  lazyMaxWatchedVar = maxWVar;
  lazyLkTouched = false;
  lazyElimSynced = eliminatedVars.size();
  lazyNeedsRebuild = false;
  lazyQhead = 0;
  lazyRebuilds++;
  lazyRebuildCpu += cpuTime() - tStart;
}

void Solver::lazyPushPrefWatch(uint32_t li, LazyWatch w) {
  auto& ws = lazyWatchPref[li];
  if (ws.empty()) lazyLitFlags[li] |= kFlagPrefActive;
  ws.push_back(w);
}

void Solver::lazyActivateEsc(uint32_t hi) {
  lazyEscActiveBits[hi >> 6] |= (1ULL << (hi & 63));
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
  lazyDisjActiveBits[si >> 6] |= (1ULL << (si & 63));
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

void Solver::lazyWatchGC() {
  for (uint32_t li = 0; li < (uint32_t)lazyWatchPref.size(); li++) {
    auto& ws = lazyWatchPref[li];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      if (lazyLive[ws[i].k].state == kStatePref && ws[i].gen == lazyLive[ws[i].k].gen) ws[out++] = ws[i];
    }
    ws.resize(out);
    if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
  }
  for (uint32_t hi = 0; hi < (uint32_t)lazyWatchEsc.size(); hi++) {
    auto& ws = lazyWatchEsc[hi];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyLiveCon& c = lazyLive[ws[i].k];
      if (c.state == kStateEsc && ws[i].gen == c.gen &&
          (lazyEscPool[c.escCur] == hi ||
           (c.escCur2 != UINT32_MAX && lazyEscPool[c.escCur2] == hi))) {
        ws[out++] = ws[i];
      }
    }
    ws.resize(out);
    if (out == 0) lazyDeactivateEsc(hi);
  }
  for (uint32_t li = 0; li < (uint32_t)lazyWatchTermLit.size(); li++) {
    auto& ws = lazyWatchTermLit[li];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyTermWatch& w = ws[i];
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
      const LazyTermWatch& w = ws[i];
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
      const LazyTermWatch& w = ws[i];
      if (lazyLive[w.k].state == kStateTerms && w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot])
        ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
  }
  lazyWatchStale = 0;
  lazyWatchGcs++;
}

bool Solver::lazyEscUnblocked(uint32_t hi, Lit pref) const {
  const Lit nrp = ~pref;
  const uint32_t beg = lazyHRepHead[hi], end = lazyHRepHead[hi + 1];
  for (uint32_t p = beg; p < end; p++) {
    const uint32_t packed = lazyHRepPacked[p];
    const Lit q = toLit((int)(packed & kIdxMask));
    if (q == nrp && !(packed & kDupBit)) continue;
    if (value(q) == l_True) return false;
  }
  return true;
}

bool Solver::lazyTermNonTrue(const LazyFlatTerm& t, Lit pref, Lit& conjLit) const {
  if (t.weight > 0) {
    return value(toLit((int)t.data)) != l_True;
  }
  if (t.weight == 0) {
    const Lit nrp = ~pref;
    const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
    for (uint32_t p = beg; p < end; p++) {
      const uint32_t packed = lazySRepPacked[p];
      const Lit q = toLit((int)(packed & kIdxMask));
      if (q == nrp && !(packed & kDupBit)) continue;
      if (value(q) == l_True) return false;
    }
    return true;
  }
  const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
  for (uint32_t p = beg; p < end; p++) {
    const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
    if (q == pref) continue;
    if (value(q) != l_False) {
      conjLit = q;
      return true;
    }
  }
  return false;
}

void Solver::lazyClearTermsWatch(LazyLiveCon& c, uint32_t excludeSlot) {
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    if (lazyTermWatched[s]) {
      if (s != excludeSlot) lazyWatchStale++;
      lazyTermWatched[s] = 0;
    }
  }
  c.watchW = 0;
  c.watchMaxW = 0;
}

void Solver::lazyAttachTermWatch(uint32_t k, uint32_t slot, uint32_t gen, Lit conjLit) {
  const LazyFlatTerm& t = lazyTermPool[slot];
  if (t.weight > 0) {
    assert(var(toLit((int)t.data)) <= lazyMaxWatchedVar);
    auto& ws = lazyWatchTermLit[t.data];
    if (ws.empty()) lazyLitFlags[t.data] |= kFlagTermLitActive;
    ws.push_back(LazyTermWatch{k, slot, gen});
  } else if (t.weight == 0) {
    auto& ws = lazyWatchDisj[t.data];
    if (ws.empty()) lazyActivateDisj(t.data);
    ws.push_back(LazyTermWatch{k, slot, gen});
  } else {
    assert(var(conjLit) <= lazyMaxWatchedVar);
    const uint32_t li = (uint32_t)toInt(~conjLit);
    auto& ws = lazyWatchConjLit[li];
    if (ws.empty()) lazyLitFlags[li] |= kFlagConjActive;
    ws.push_back(LazyTermWatch{k, slot, gen});
  }
}

int Solver::lazyEmitPreUnit(Lit imp) {
  assert(value(imp) == l_Undef);
  lazyPreProps++;
  if (!simpleUncheckEnqueue(imp, CRef_Core)) {
    if (falseLits.size() + costByLA >= UB) {
      softConflictFlag = true;
      return 1;
    }
  }
  return 0;
}

int Solver::lazyForceEscapeSimple(uint32_t k, uint32_t onlyEscIdx) {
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
      lazyPreConfl++;
      return 3;  // tautological escape became blocked after forcing an earlier literal in it
    }
    const int rc = lazyEmitPreUnit(~q);
    if (rc != 0) return rc;
  }
  return 0;
}

int Solver::lazyForceTermsSimple(uint32_t k, int32_t slack) {
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    const LazyFlatTerm& t = lazyTermPool[s];
    if (t.w() <= slack) break;  // terms sorted in non-increasing weight order
    if (t.weight > 0) {
      const Lit rl = toLit((int)t.data);
      if (value(rl) == l_Undef) {
        const int rc = lazyEmitPreUnit(~rl);
        if (rc != 0) return rc;
      }
    } else if (t.weight == 0) {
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
          const int rc = lazyEmitPreUnit(~q);
          if (rc != 0) return rc;
        }
      }
    } else {
      // Conjunctive soft clause (weight 1): if zero True and exactly one Undef literal, force it True.
      const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
      Lit onlyU = lit_Undef;
      int nUndef = 0;
      bool anyTrue = false;
      for (uint32_t p = beg; p < end; p++) {
        const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
        if (q == rp) continue;
        const lbool vq = value(q);
        if (vq == l_True) {
          anyTrue = true;
          break;
        }
        if (vq == l_Undef) {
          onlyU = q;
          if (++nUndef > 1) break;
        }
      }
      if (!anyTrue && nUndef == 1) {
        const int rc = lazyEmitPreUnit(onlyU);
        if (rc != 0) return rc;
      }
    }
  }
  return 0;
}

// Called when value(c.pref) == l_False and we need unblocked escape(s) (Tier 1) or
// watched non-true terms (Tier 2).
// Return codes:
//   0: watch updated, no conflict
//   1: softConflictFlag tripped during simpleProp (stop early, no hard conflict)
//   2: hard lazy conflict (caller's watch left untouched)
//   3: tautological conflict during simpleProp AFTER committing Tier 1 watch (caller drops old watch)
int Solver::lazyTryEnterEscOrTerms(uint32_t k, uint32_t keepEsc, uint32_t excludeEsc,
                                   bool inLookahead, bool simpleProp) {
  lazyEvals++;
  LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  assert(value(rp) == l_False);

  // 1. Search escapes for unblocked escape(s) (Tier 1; 2 escapes when simpleProp && bound < 0).
  const uint32_t nEsc = c.escEnd - c.escBeg;
  if (nEsc > 0) {
    uint32_t aliveKeep = keepEsc;
    if (aliveKeep != UINT32_MAX && !lazyEscUnblocked(lazyEscPool[aliveKeep], rp)) {
      aliveKeep = UINT32_MAX;
    }
    const int needEsc = (simpleProp && c.bound < 0) ? 2 : 1;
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
      if (simpleProp && c.bound < 0) return lazyForceEscapeSimple(k, found[0]);
      return 0;
    }
  }

  // 2. All escapes are blocked; if bound < 0 this is an immediate conflict.
  if (c.bound < 0) {
    if (simpleProp) lazyPreConfl++;
    else lazySynthesizeConflict(k, inLookahead);
    return 2;
  }

  // 3. Collect non-true terms heaviest-first up to needSafe (+ firstW when simpleProp).
  lazyReplSlots.clear();
  int32_t sumW = 0;
  int32_t firstW = 0;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    Lit conjLit = lit_Undef;
    if (lazyTermNonTrue(lazyTermPool[s], rp, conjLit)) {
      const int32_t tw = lazyTermPool[s].w();
      if (firstW == 0) firstW = tw;
      lazyReplSlots.emplace_back(s, conjLit);
      sumW += tw;
      if (simpleProp ? (sumW >= c.needSafe + firstW) : (sumW >= c.needSafe)) break;
    }
  }
  if (sumW < c.needSafe) {
    if (simpleProp) lazyPreConfl++;
    else lazySynthesizeConflict(k, inLookahead);
    return 2;
  }

  if (keepEsc != UINT32_MAX) lazyWatchStale++;
  c.gen++;
  c.state = kStateTerms;
  c.escCur2 = UINT32_MAX;
  lazyTermActiveCount++;
  c.watchW = sumW;
  c.watchMaxW = firstW;
  for (const auto& p : lazyReplSlots) {
    lazyTermWatched[p.first] = 1;
    lazyAttachTermWatch(k, p.first, c.gen, p.second);
  }
  if (simpleProp && sumW < c.needSafe + firstW) {
    return lazyForceTermsSimple(k, sumW - c.needSafe);
  }
  return 0;
}

// Called in Tier 2 when watched term `slot` has genuinely become True.
// Return codes match lazyTryEnterEscOrTerms (0/1/2).
int Solver::lazyWakeTerm(uint32_t k, uint32_t slot, bool inLookahead, bool simpleProp) {
  lazyEvals++;
  LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  assert(c.state == kStateTerms && lazyTermWatched[slot] == 1);

  // Fast collapse to Tier 0 if pref is no longer False (due to backtracking).
  if (value(rp) != l_False) {
    lazyClearTermsWatch(c, slot);
    lazyTermActiveCount--;
    c.gen++;
    c.escCur2 = UINT32_MAX;
    c.state = kStatePref;
    lazyPushPrefWatch((uint32_t)toInt(~rp), LazyWatch{k, c.gen});
    return 0;
  }

  // Collapse to Tier 1 if any escape is currently unblocked (due to backtracking).
  if (c.escBeg < c.escEnd) {
    const uint32_t nEsc = c.escEnd - c.escBeg;
    uint32_t start = c.escCur;
    if (start < c.escBeg || start >= c.escEnd) start = c.escBeg;
    for (uint32_t step = 0; step < nEsc; step++) {
      uint32_t idx = start + step;
      if (idx >= c.escEnd) idx -= nEsc;
      const uint32_t hi = lazyEscPool[idx];
      if (lazyEscUnblocked(hi, rp)) {
        lazyClearTermsWatch(c, slot);
        lazyTermActiveCount--;
        c.gen++;
        c.escCur = idx;
        c.escCur2 = UINT32_MAX;
        c.state = kStateEsc;
        auto& ws = lazyWatchEsc[hi];
        if (ws.empty()) lazyActivateEsc(hi);
        ws.push_back(LazyWatch{k, c.gen});
        return 0;
      }
    }
  }

  // Try to drop `slot` in O(1) if remaining watched weight satisfies invariant.
  const int32_t wSlot = lazyTermPool[slot].w();
  int32_t remW = c.watchW - wSlot;
  if (!simpleProp) {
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
  lazyReplSlots.clear();
  int32_t curMaxW = 0;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    if (s == slot) continue;
    if (lazyTermWatched[s]) {
      if (curMaxW == 0) curMaxW = lazyTermPool[s].w();
      if (simpleProp && remW >= c.needSafe + curMaxW) break;
      continue;
    }
    Lit conjLit = lit_Undef;
    if (lazyTermNonTrue(lazyTermPool[s], rp, conjLit)) {
      const int32_t tw = lazyTermPool[s].w();
      if (curMaxW == 0) curMaxW = tw;
      lazyReplSlots.emplace_back(s, conjLit);
      remW += tw;
      if (simpleProp ? (remW >= c.needSafe + curMaxW) : (remW >= c.needSafe)) break;
    }
  }
  if (remW < c.needSafe) {
    if (simpleProp) lazyPreConfl++;
    else lazySynthesizeConflict(k, inLookahead);
    return 2;
  }

  lazyTermWatched[slot] = 0;
  c.watchW = remW;
  c.watchMaxW = curMaxW;
  for (const auto& p : lazyReplSlots) {
    lazyTermWatched[p.first] = 1;
    lazyAttachTermWatch(k, p.first, c.gen, p.second);
  }
  if (simpleProp && remW < c.needSafe + curMaxW) {
    return lazyForceTermsSimple(k, remW - c.needSafe);
  }
  return 0;
}

void Solver::lazyDedupCoreConfl() {
  assert(coreConfl.size() >= 1);
  sort(coreConfl);
  const int nVarsLive = lazyLiveVars();
  (void)nVarsLive;
  int out = 0;
  for (int i = 0; i < coreConfl.size(); i++) {
    if (out > 0 && coreConfl[i] == coreConfl[out - 1]) continue;
    assert(var(coreConfl[i]) < nVarsLive && !isEliminated(var(coreConfl[i])) && value(coreConfl[i]) == l_False);
    coreConfl[out++] = coreConfl[i];
  }
  coreConfl.shrink(coreConfl.size() - out);
  assert(coreConfl.size() >= 1);
}

void Solver::lazySynthesizeConflict(uint32_t k, bool inLookahead) {
  const LazyLiveCon& c = lazyLive[k];
  const Lit rp = c.pref;
  const Lit nrp = ~rp;
  assert(value(rp) == l_False);

  lazyEscLits.clear();
  for (uint32_t e = c.escBeg; e < c.escEnd; e++) {
    const uint32_t hi = lazyEscPool[e];
    Lit best = lit_Undef;
    int bestLv = INT32_MAX;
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
    assert(best != lit_Undef);
    lazyEscLits.push_back(~best);
  }

  auto recordViol = [&](uint32_t mk) {
    if (inLookahead) return;
    lazyViolCount[mk]++;
    if (encLazyPromote > 0 && lazyPromoted[mk] == 0 &&
        lazyViolCount[mk] >= (uint32_t)encLazyPromote &&
        lazyUnpromotableEpoch[mk] != lazyEpoch) {
      lazyPromoted[mk] = 1;
      lazyPromoteQueue.push_back(mk);
    }
  };

  if (c.bound < 0) {
    coreConfl.clear();
    coreConfl.push(rp);
    for (Lit q : lazyEscLits) coreConfl.push(q);
    lazyDedupCoreConfl();
    if (inLookahead) {
      lazyLkConflicts++;
    } else {
      lazyConflicts++;
      lazyLitSum += (uint64_t)coreConfl.size();
      if (c.flags & 1) lazyNsConflicts++;
      if (c.flags & 2) lazyUnitConflicts++;
      recordViol(c.masterIdx);
    }
    return;
  }

  lazyTerms.clear();
  int64_t total = 0;
  for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
    const LazyFlatTerm& t = lazyTermPool[s];
    if (t.weight > 0) {
      const Lit rl = toLit((int)t.data);
      if (value(rl) == l_True) {
        total += t.weight;
        lazyTerms.push_back(LazyTerm{level(var(rl)), t.weight, 0, ~rl, 0});
      }
    } else if (t.weight == 0) {
      Lit best = lit_Undef;
      int bestLv = INT32_MAX;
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
        total += 1;
        lazyTerms.push_back(LazyTerm{bestLv, 1, 0, ~best, 0});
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
        total += 1;
        lazyTerms.push_back(LazyTerm{maxLv, 1, 1, lit_Undef, t.data});
      }
    }
  }
  assert(total > c.bound);
  (void)total;

  std::sort(lazyTerms.begin(), lazyTerms.end(), [](const LazyTerm& a, const LazyTerm& b) {
    if (a.lv != b.lv) return a.lv < b.lv;
    if (a.w != b.w) return a.w > b.w;
    return a.kind < b.kind;
  });
  int64_t acc = 0;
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

  coreConfl.clear();
  coreConfl.push(rp);
  for (Lit q : lazyEscLits) coreConfl.push(q);
  for (size_t i = 0; i < used; i++) {
    if (!lazyPicked[i]) continue;
    const LazyTerm& t = lazyTerms[i];
    if (t.kind == 0) {
      coreConfl.push(t.lit);
    } else {
      const uint32_t beg = lazySRepHead[t.si], end = lazySRepHead[t.si + 1];
      for (uint32_t p = beg; p < end; p++) {
        const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
        if (q == rp) continue;
        assert(value(q) == l_False);
        coreConfl.push(q);
      }
    }
  }
  lazyDedupCoreConfl();
  if (inLookahead) {
    lazyLkConflicts++;
  } else {
    lazyConflicts++;
    lazyLitSum += (uint64_t)coreConfl.size();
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
    assert(c.bound >= 0 && "3-tier lazy watch missed a violated unit/one-clause constraint");
    int64_t trueW = 0;
    Lit dummy = lit_Undef;
    for (uint32_t s = c.termBeg; s < c.termEnd; s++) {
      if (!lazyTermNonTrue(lazyTermPool[s], c.pref, dummy)) trueW += lazyTermPool[s].w();
    }
    assert(trueW <= c.bound && "3-tier lazy watch missed a violated counting constraint");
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

bool Solver::lazyScanTrail(bool inLookahead, bool simpleProp) {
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

    // Tier 0: constraints parked on ~pref (l == ~pref means pref just became False).
    if (fl & kFlagPrefActive) {
      auto& ws = lazyWatchPref[li];
      size_t out = 0;
      for (size_t wi = 0; wi < ws.size(); wi++) {
        const LazyWatch w = ws[wi];
        const LazyLiveCon& c = lazyLive[w.k];
        if (c.state != kStatePref || w.gen != c.gen) continue;
        const int rc = lazyTryEnterEscOrTerms(w.k, UINT32_MAX, UINT32_MAX, inLookahead, simpleProp);
        if (rc != 0) {
          if (rc == 2) ws[out++] = w;  // keep Tier-0 watch intact on conflict before commit
          for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
          ws.resize(out);
          if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
          lazyQhead = i;
          return rc >= 2;
        }
      }
      ws.resize(out);
      if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagPrefActive;
    }

    // Tier 1: constraints parked on open hard escape(s) hi containing l.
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
          if (c.state != kStateEsc || w.gen != c.gen) continue;
          const bool match1 = (lazyEscPool[c.escCur] == hi);
          const bool match2 = (c.escCur2 != UINT32_MAX && lazyEscPool[c.escCur2] == hi);
          if (!match1 && !match2) continue;
          if (!isDup && l == ~c.pref) {
            ws[out++] = w;
            continue;
          }
          if (value(c.pref) != l_False) {
            if (c.escCur2 != UINT32_MAX) lazyWatchStale++;
            if (c.escEnd - c.escBeg > 1) {
              c.escCur = (c.escCur + 1 < c.escEnd) ? (c.escCur + 1) : c.escBeg;
            }
            c.gen++;
            c.escCur2 = UINT32_MAX;
            c.state = kStatePref;
            lazyPushPrefWatch((uint32_t)toInt(~c.pref), LazyWatch{w.k, c.gen});
            continue;
          }
          const uint32_t excludeEsc = match1 ? c.escCur : c.escCur2;
          const uint32_t keepEsc = match1 ? c.escCur2 : c.escCur;
          const int rc = lazyTryEnterEscOrTerms(w.k, keepEsc, excludeEsc, inLookahead, simpleProp);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyDeactivateEsc(hi);
            lazyQhead = i;
            return rc >= 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyDeactivateEsc(hi);
      }
    }

    if (fl & kFlagTermAny) {
      // Tier 2a: one-literal terms becoming True.
      if (fl & kFlagTermLitActive) {
        auto& ws = lazyWatchTermLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          const LazyLiveCon& c = lazyLive[w.k];
          if (c.state != kStateTerms || w.gen != c.gen || !lazyTermWatched[w.slot]) continue;
          const int rc = lazyWakeTerm(w.k, w.slot, inLookahead, simpleProp);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagTermLitActive;
            lazyQhead = i;
            return rc >= 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagTermLitActive;
      }

      // Tier 2b: disjunctive long soft clauses becoming True.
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
            if (c.state != kStateTerms || w.gen != c.gen || !lazyTermWatched[w.slot]) continue;
            if (!isDup && l == ~c.pref) {
              ws[out++] = w;
              continue;
            }
            const int rc = lazyWakeTerm(w.k, w.slot, inLookahead, simpleProp);
            if (rc != 0) {
              if (rc == 2) ws[out++] = w;
              for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
              ws.resize(out);
              if (out == 0) lazyDeactivateDisj(si);
              lazyQhead = i;
              return rc >= 2;
            }
          }
          ws.resize(out);
          if (out == 0) lazyDeactivateDisj(si);
        }
      }

      // Tier 2c: conjunctive long soft clauses whose watched literal ~l just became False.
      if (fl & kFlagConjActive) {
        auto& ws = lazyWatchConjLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          const LazyLiveCon& c = lazyLive[w.k];
          if (c.state != kStateTerms || w.gen != c.gen || !lazyTermWatched[w.slot]) continue;
          const LazyFlatTerm& t = lazyTermPool[w.slot];
          const Lit rp = c.pref;
          Lit repl = lit_Undef;
          const uint32_t beg = lazySRepHead[t.data], end = lazySRepHead[t.data + 1];
          for (uint32_t p = beg; p < end; p++) {
            const Lit q = toLit((int)(lazySRepPacked[p] & kIdxMask));
            if (q == rp) continue;
            if (value(q) != l_False) {
              repl = q;
              break;
            }
          }
          if (repl != lit_Undef) {
            assert(var(repl) <= lazyMaxWatchedVar);
            const uint32_t rli = (uint32_t)toInt(~repl);
            auto& rws = lazyWatchConjLit[rli];
            if (rws.empty()) lazyLitFlags[rli] |= kFlagConjActive;
            rws.push_back(w);
            continue;
          }
          const int rc = lazyWakeTerm(w.k, w.slot, inLookahead, simpleProp);
          if (rc != 0) {
            if (rc == 2) ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
            lazyQhead = i;
            return rc >= 2;
          }
        }
        ws.resize(out);
        if (out == 0) lazyLitFlags[li] &= (uint8_t)~kFlagConjActive;
      }
    }

    lazyQhead = i + 1;
  }

  return false;
}

bool Solver::lazyCheck(bool inLookahead, bool ignoreEvery) {
  if (!encLazy || lazyCons.empty()) return false;
  if (!inLookahead) {
    if (!ignoreEvery && ++lazyOpenNodes % (uint64_t)encLazyEvery != 0) return false;
    if (ignoreEvery) lazyOpenNodes++;
    lazyChecks++;
  } else {
    lazyLkChecks++;
  }

  if (lazyNeedsSync()) lazyRebuild();
  if (lazyLive.empty() || lazyQhead >= trail.size()) {
    lazyLkTouched = false;
    return false;
  }
  if (!inLookahead && lazyWatchStale >= lazyWatchGcLimit) lazyWatchGC();

  if (lazyScanTrail(inLookahead, false)) return true;
  lazyLkTouched = false;
#ifndef NDEBUG
  if (lazyLive.size() <= 128) lazyVerifyNoneViolated();
#endif
  return false;
}

bool Solver::lazyPropagateSimple() {
  if (!encLazy || lazyCons.empty()) return false;
  if (lazyNeedsSync()) lazyRebuild();
  if (lazyLive.empty() || lazyQhead >= trail.size()) {
    lazyLkTouched = false;
    return false;
  }
  if (lazyWatchStale >= lazyWatchGcLimit) lazyWatchGC();

  if (lazyScanTrail(false, true)) return true;
  lazyLkTouched = false;
#ifndef NDEBUG
  if (!softConflictFlag && lazyLive.size() <= 128) lazyVerifyNoneViolated();
#endif
  return false;
}

bool Solver::lazyPromClauseSeenOrInsert(const vec<Lit>& ps) {
  const uint32_t n = (uint32_t)ps.size();
  const Lit* p = &ps[0];
  const uint64_t h = lazyHashLits(p, n);
  if (!lazyPromSlots.empty()) {
    const size_t mask = lazyPromSlots.size() - 1;
    size_t idx = (size_t)h & mask;
    while (lazyPromSlots[idx] != 0) {
      const uint32_t e = lazyPromSlots[idx] - 1;
      if (lazyPromHash[e] == h && lazyPromLen[e] == n &&
          std::equal(p, p + n, lazyPromPool.data() + lazyPromOff[e]))
        return true;
      idx = (idx + 1) & mask;
    }
  }
  if (lazyPromSlots.empty() || (lazyPromLen.size() + 1) * 2 > lazyPromSlots.size()) {
    const size_t newCap = lazyPromSlots.empty() ? 256 : lazyPromSlots.size() * 2;
    lazyPromSlots.assign(newCap, 0);
    const size_t mask = newCap - 1;
    for (uint32_t i = 0; i < (uint32_t)lazyPromLen.size(); i++) {
      size_t idx = (size_t)lazyPromHash[i] & mask;
      while (lazyPromSlots[idx] != 0) idx = (idx + 1) & mask;
      lazyPromSlots[idx] = i + 1;
    }
  }
  const uint32_t e = (uint32_t)lazyPromLen.size();
  lazyPromOff.push_back(lazyPromPool.size());
  lazyPromLen.push_back(n);
  lazyPromHash.push_back(h);
  lazyPromPool.insert(lazyPromPool.end(), p, p + n);
  const size_t mask = lazyPromSlots.size() - 1;
  size_t idx = (size_t)h & mask;
  while (lazyPromSlots[idx] != 0) idx = (idx + 1) & mask;
  lazyPromSlots[idx] = e + 1;
  return false;
}

bool Solver::lazyPromoteAtRoot() {
  assert(encLazy && encLazyPromote > 0 && decisionLevel() == 0);
  if (lazyPromoteQueue.empty()) return true;
  const double tStart = cpuTime();
  const int nVarsLive = lazyLiveVars();
  (void)nVarsLive;
  auto liveRep = [&](Lit l) -> Lit {
    Lit r = getRpr(l);
    if (var(r) >= nVarsLive || isEliminated(var(r))) return lit_Undef;
    return r;
  };
  auto retireMaster = [&](uint32_t mk) {
    lazyPromoted[mk] = 2;
    if (mk < lazyMasterToLive.size()) {
      const int32_t k = lazyMasterToLive[mk];
      if (k >= 0 && (size_t)k < lazyLive.size() && lazyLive[k].masterIdx == mk &&
          lazyLive[k].state != kStateRetired) {
        if (lazyLive[k].state == kStatePref) {
          lazyWatchStale++;
        } else if (lazyLive[k].state == kStateEsc) {
          lazyWatchStale += (lazyLive[k].escCur2 != UINT32_MAX ? 2u : 1u);
        } else if (lazyLive[k].state == kStateTerms) {
          lazyClearTermsWatch(lazyLive[k]);
          lazyTermActiveCount--;
        }
        lazyLive[k].gen++;
        lazyLive[k].state = kStateRetired;
      }
    }
  };

  std::vector<uint32_t> queue;
  queue.swap(lazyPromoteQueue);

  bool consistent = true;
  uint64_t unitsBatch = 0;
  vec<Lit> ps;
  auto attach = [&](const std::vector<Lit>& raw) -> bool {
    ps.clear();
    for (Lit l : raw) {
      if (value(l) == l_True) return true;
      if (value(l) == l_Undef) ps.push(l);
    }
    sort(ps);
    int j = 0;
    for (int i = 0; i < ps.size(); i++) {
      if (j > 0 && ps[i] == ps[j - 1]) continue;
      if (j > 0 && ps[i] == ~ps[j - 1]) return true;
      ps[j++] = ps[i];
    }
    ps.shrink(ps.size() - j);
    if (j == 0) return false;
    if (j == 1) {
      uncheckedEnqueue(ps[0]);
      unitsBatch++;
      lazyPromotedUnits++;
      return true;
    }
    if (!lazyPromClauseSeenOrInsert(ps)) {
      encAttach(ps);
      lazyPromotedClauses++;
    }
    return true;
  };

  struct PromTerm {
    uint8_t kind;  // 0: single lit, 1: disj lits (E), 2: conj lits (D)
    int32_t w;
    Lit lit;
    std::vector<Lit> lits;
  };

  std::vector<std::vector<Lit>> escList;
  std::vector<PromTerm> terms;
  std::vector<std::pair<Lit, int32_t>> litAcc;
  std::vector<int> chosen;
  std::vector<std::vector<int>> covers;
  std::vector<Lit> base;
  std::vector<const std::vector<Lit>*> choices;

  const uint64_t promCap = (uint64_t)encLazyPromoteCap;
  for (uint32_t mk : queue) {
    if (!consistent) break;
    if (lazyPromoted[mk] == 2) continue;
    const LazyMasterCon& c = lazyCons[mk];
    const Lit rp = liveRep(c.pref);
    if (rp == lit_Undef || value(rp) == l_True) {
      retireMaster(mk);
      continue;
    }
    const Lit nrp = ~rp;

    // 1. Fold escapes under current level-0 state and rpr.
    escList.clear();
    uint64_t escProd = 1;
    bool deadCon = false;
    bool tooBig = false;
    for (uint32_t ei = c.escBeg; ei < c.escEnd; ei++) {
      const uint32_t hi = lazyMasterEsc[ei];
      bool permBlocked = false;
      std::vector<Lit> R;
      int nrpCount = 0;
      for (uint32_t q = lazyMHHead[hi], qe = lazyMHHead[hi + 1]; q < qe; q++) {
        const Lit rl = liveRep(lazyMHLits[q]);
        if (rl == lit_Undef) continue;
        if (rl == nrp) {
          nrpCount++;
          if (nrpCount >= 2) {
            permBlocked = true;
            break;
          }
          continue;
        }
        if (value(rl) == l_True) {
          permBlocked = true;
          break;
        }
        if (rl == rp || value(rl) == l_False) continue;
        R.push_back(rl);
      }
      if (permBlocked) continue;
      std::sort(R.begin(), R.end());
      R.erase(std::unique(R.begin(), R.end()), R.end());
      if (R.empty()) {
        deadCon = true;
        break;
      }
      if (R.size() > promCap || escProd * (uint64_t)R.size() > promCap) {
        tooBig = true;
        break;
      }
      escProd *= (uint64_t)R.size();
      escList.push_back(std::move(R));
    }
    if (deadCon) {
      retireMaster(mk);
      continue;
    }
    if (tooBig) {
      lazyPromoted[mk] = 0;
      lazyUnpromotableEpoch[mk] = lazyEpoch;
      lazyPromoteSkipped++;
      continue;
    }

    // 2. Fold terms and bound under current level-0 state and rpr.
    int64_t liveBound = c.bound;
    terms.clear();
    litAcc.clear();
    if (liveBound >= 0) {
      auto addLitTerm = [&](Lit rl, int32_t w) {
        if (rl == nrp || value(rl) == l_True) {
          liveBound -= w;
          return;
        }
        if (rl == rp || value(rl) == l_False) return;
        litAcc.emplace_back(rl, w);
      };

      for (uint32_t ti = c.litsBeg; ti < c.litsEnd; ti++) {
        const auto& p = lazyMasterLits[ti];
        const Lit rl = liveRep(p.first);
        if (rl != lit_Undef) addLitTerm(rl, p.second);
      }

      for (uint32_t di = c.disjBeg; di < c.disjEnd; di++) {
        const uint32_t si = lazyMasterDisj[di];
        bool permTrue = false;
        int nrpCount = 0;
        std::vector<Lit> E;
        for (uint32_t q = lazyMSHead[si], qe = lazyMSHead[si + 1]; q < qe; q++) {
          const Lit rl = liveRep(lazyMSLits[q]);
          if (rl == lit_Undef) continue;
          if (rl == nrp) {
            nrpCount++;
            if (nrpCount >= 2) {
              permTrue = true;
              break;
            }
            continue;
          }
          if (value(rl) == l_True) {
            permTrue = true;
            break;
          }
          if (rl == rp || value(rl) == l_False) continue;
          E.push_back(rl);
        }
        if (permTrue) {
          liveBound -= 1;
        } else {
          std::sort(E.begin(), E.end());
          E.erase(std::unique(E.begin(), E.end()), E.end());
          if (E.size() == 1) {
            addLitTerm(E[0], 1);
          } else if (E.size() >= 2) {
            PromTerm pt;
            pt.kind = 1;
            pt.w = 1;
            pt.lit = lit_Undef;
            pt.lits = std::move(E);
            terms.push_back(std::move(pt));
          }
        }
      }

      for (uint32_t ci = c.conjBeg; ci < c.conjEnd; ci++) {
        const uint32_t si = lazyMasterConj[ci];
        bool impossible = false;
        std::vector<Lit> D;
        for (uint32_t q = lazyMSHead[si], qe = lazyMSHead[si + 1]; q < qe; q++) {
          const Lit rl = liveRep(lazyMSLits[q]);
          if (rl == lit_Undef) {
            impossible = true;
            break;
          }
          if (rl == rp) continue;
          if (rl == nrp || value(rl) == l_True) {
            impossible = true;
            break;
          }
          if (value(rl) == l_False) continue;
          D.push_back(rl);
        }
        if (impossible) continue;
        std::sort(D.begin(), D.end());
        D.erase(std::unique(D.begin(), D.end()), D.end());
        if (D.empty()) {
          liveBound -= 1;
        } else if (D.size() == 1) {
          addLitTerm(~D[0], 1);
        } else {
          PromTerm pt;
          pt.kind = 2;
          pt.w = 1;
          pt.lit = lit_Undef;
          pt.lits = std::move(D);
          terms.push_back(std::move(pt));
        }
      }

      if (!litAcc.empty()) {
        std::sort(litAcc.begin(), litAcc.end(),
                  [](const std::pair<Lit, int32_t>& a, const std::pair<Lit, int32_t>& b) {
                    return a.first < b.first;
                  });
        size_t out = 0;
        for (size_t i = 0; i < litAcc.size(); i++) {
          if (out > 0 && litAcc[i].first == litAcc[out - 1].first) {
            litAcc[out - 1].second += litAcc[i].second;
          } else {
            litAcc[out++] = litAcc[i];
          }
        }
        litAcc.resize(out);
        for (const auto& kv : litAcc) {
          PromTerm pt;
          pt.kind = 0;
          pt.w = kv.second;
          pt.lit = kv.first;
          terms.push_back(std::move(pt));
        }
      }
    }

    // 3. Enumerate minimal covers up to promCap clauses.
    covers.clear();
    if (liveBound < 0) {
      covers.emplace_back();  // single empty cover: emit guard clause(s)
    } else {
      int64_t maxW = 0;
      int gd = 0;
      for (const auto& pt : terms) {
        maxW += pt.w;
        gd = lazyGcd(gd, pt.w);
      }
      if (maxW <= liveBound) {
        retireMaster(mk);
        continue;
      }
      if (gd <= 0) gd = 1;
      for (auto& pt : terms) pt.w /= gd;
      const int64_t b = liveBound / gd;
      std::sort(terms.begin(), terms.end(), [](const PromTerm& a, const PromTerm& q) {
        if (a.w != q.w) return a.w > q.w;
        return a.kind < q.kind;
      });
      const int nT = (int)terms.size();
      std::vector<int64_t> suffix((size_t)nT + 1, 0);
      for (int i = nT - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + terms[i].w;
      chosen.clear();
      uint64_t totalClauses = 0;
      bool aborted = false;
      std::function<void(int, int64_t, uint64_t)> enumCovers = [&](int from, int64_t sum, uint64_t mult) {
        for (int j = from; j < nT && !aborted; j++) {
          if (sum + suffix[j] <= b) return;
          const uint64_t nextMult =
              mult * (terms[j].kind == 1 ? (uint64_t)terms[j].lits.size() : 1ULL);
          if (nextMult > promCap) {
            aborted = true;
            return;
          }
          chosen.push_back(j);
          if (sum + terms[j].w > b) {
            totalClauses += nextMult;
            if (totalClauses > promCap) {
              aborted = true;
            } else {
              covers.push_back(chosen);
            }
          } else {
            enumCovers(j + 1, sum + terms[j].w, nextMult);
          }
          chosen.pop_back();
        }
      };
      enumCovers(0, 0, escProd);
      if (aborted) {
        lazyPromoted[mk] = 0;
        lazyUnpromotableEpoch[mk] = lazyEpoch;
        lazyPromoteSkipped++;
        continue;
      }
    }

    // 4. Emit and attach all clauses for this constraint, then retire it from lazy watch in O(1).
    for (const auto& cov : covers) {
      if (!consistent) break;
      base.clear();
      base.push_back(rp);
      choices.clear();
      for (const auto& R : escList) choices.push_back(&R);
      for (int j : cov) {
        const PromTerm& pt = terms[j];
        if (pt.kind == 0) {
          base.push_back(~pt.lit);
        } else if (pt.kind == 2) {
          for (Lit d : pt.lits) base.push_back(d);
        } else {
          choices.push_back(&pt.lits);
        }
      }
      std::function<void(size_t)> emitExpanded = [&](size_t idx) {
        if (!consistent) return;
        if (idx == choices.size()) {
          consistent = attach(base);
          return;
        }
        for (Lit q : *choices[idx]) {
          base.push_back(~q);
          emitExpanded(idx + 1);
          base.pop_back();
          if (!consistent) return;
        }
      };
      emitExpanded(0);
    }
    retireMaster(mk);
    lazyPromotedCons++;
  }

  if (consistent && unitsBatch > 0) {
    consistent = (lPropagate() == CRef_Undef && !softConflictFlag && costByLA < UB);
  }
  lazyPromoteCpu += cpuTime() - tStart;
  return consistent;
}

uint64_t Solver::lazyPolishModel() {
  if (!encLazy || lazyCons.empty() || UB == 0) return 0;
  auto mval = [&](Lit l) -> bool {
    const bool vt = (model[var(l)] == l_True);
    return sign(l) ? !vt : vt;
  };
  uint64_t totalSaved = 0;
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
      int64_t total = 0;
      for (uint32_t i = c.litsBeg; i < c.litsEnd; i++) {
        if (mval(lazyMasterLits[i].first)) total += lazyMasterLits[i].second;
      }
      for (uint32_t i = c.conjBeg; i < c.conjEnd; i++) {
        const uint32_t si = lazyMasterConj[i];
        bool allOtherFalse = true;
        for (uint32_t p = lazyMSHead[si], pe = lazyMSHead[si + 1]; p < pe; p++) {
          const Lit q = lazyMSLits[p];
          if (q != c.pref && mval(q)) {
            allOtherFalse = false;
            break;
          }
        }
        if (allOtherFalse) total += 1;
      }
      for (uint32_t i = c.disjBeg; i < c.disjEnd; i++) {
        const uint32_t si = lazyMasterDisj[i];
        bool anyOtherTrue = false;
        for (uint32_t p = lazyMSHead[si], pe = lazyMSHead[si + 1]; p < pe; p++) {
          const Lit q = lazyMSLits[p];
          if (q != ~c.pref && mval(q)) {
            anyOtherTrue = true;
            break;
          }
        }
        if (anyOtherTrue) total += 1;
      }
      const int64_t strictBound = (c.flags & 1) ? (int64_t)c.bound : (int64_t)c.bound + 1;
      const int64_t delta = total - strictBound;
      if (delta > 0) {
        assert((uint64_t)delta <= UB);
        model[var(c.pref)] = sign(c.pref) ? l_False : l_True;
        UB -= (uint64_t)delta;
        totalSaved += (uint64_t)delta;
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
  printf("c acdc-lazy {\"cons\": %zu, \"live_cons\": %zu, \"strict\": %" PRIu64 ", \"nonstrict\": %" PRIu64
         ", \"units\": %" PRIu64 ", \"h_clauses\": %" PRIu32 ", \"s_clauses\": %" PRIu32
         ", \"every\": %d, \"promote\": %d, \"promote_cap\": %d"
         ", \"pre_lk\": %d, \"lk\": %d, \"pre_prop\": %d, \"on_conflict\": %d, \"polish\": %d"
         ", \"open_nodes\": %" PRIu64 ", \"checks\": %" PRIu64 ", \"evals\": %" PRIu64
         ", \"conflicts\": %" PRIu64 ", \"pre_lk_confl\": %" PRIu64
         ", \"lk_checks\": %" PRIu64 ", \"lk_skipped\": %" PRIu64 ", \"lk_confl\": %" PRIu64
         ", \"lk_cores\": %" PRIu64 ", \"lk_units\": %" PRIu64
         ", \"pre_props\": %" PRIu64 ", \"pre_confl\": %" PRIu64 ", \"recovers\": %" PRIu64
         ", \"polish_flips\": %" PRIu64 ", \"polish_saved\": %" PRIu64
         ", \"ns_conflicts\": %" PRIu64 ", \"unit_conflicts\": %" PRIu64
         ", \"level0_unsat\": %" PRIu64 ", \"lit_sum\": %" PRIu64 ", \"rebuilds\": %" PRIu64
         ", \"watch_gcs\": %" PRIu64
         ", \"promoted_cons\": %" PRIu64 ", \"promoted_clauses\": %" PRIu64
         ", \"promoted_units\": %" PRIu64 ", \"promote_skipped\": %" PRIu64
         ", \"lift_tseit\": %" PRIu64 ", \"lift_1h\": %" PRIu64 ", \"lift_kh\": %" PRIu64
         ", \"swap_cons\": %" PRIu64 ", \"swap_units\": %" PRIu64
         ", \"init_cpu\": %.3f, \"rebuild_cpu\": %.3f, \"promote_cpu\": %.3f}\n",
         lazyCons.size(), lazyLive.size(), lazyStrictCons, lazyNsCons, lazyUnitCons, lazyNumH(), lazyNumS(),
         encLazyEvery, encLazyPromote, encLazyPromoteCap,
         encLazyPreLk ? 1 : 0, encLazyLk ? 1 : 0, encLazyPreProp ? 1 : 0,
         encLazyOnConflict ? 1 : 0, encLazyPolish ? 1 : 0,
         lazyOpenNodes, lazyChecks, lazyEvals,
         lazyConflicts, lazyPreLkConflicts,
         lazyLkChecks, lazyLkSkipped, lazyLkConflicts, lazyLkCores, lazyLkUnits,
         lazyPreProps, lazyPreConfl, lazyRecovers,
         lazyPolishFlips, lazyPolishSaved,
         lazyNsConflicts, lazyUnitConflicts, lazyLevel0Unsat, lazyLitSum,
         lazyRebuilds, lazyWatchGcs,
         lazyPromotedCons, lazyPromotedClauses, lazyPromotedUnits, lazyPromoteSkipped,
         encLiftTseit, encLift1H, encLiftKH, encSwapCons, encSwapUnits,
         lazyInitCpu, lazyRebuildCpu, lazyPromoteCpu);
  fflush(stdout);
}
