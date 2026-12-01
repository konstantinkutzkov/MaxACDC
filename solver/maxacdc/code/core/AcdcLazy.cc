// MaxACDC: lazy conflict-only constraint evaluator (-acdc-lazy, with -acdc-encode).
// Evaluates comparison constraints lazily at open search nodes after a first feasible incumbent
// is found (after propagation and lookahead), without modifying preprocessing, adding upfront
// clauses, or creating auxiliary variables.
//
// Maintains constraints with a three-tier hierarchical lazy watch structure (zero backtrack undo)
// over a pre-compiled flat epoch representation rebuilt only when equivLits/eliminatedVars/staticNbVars change:
//   Tier 0 (STATE_PREF):  watch ~pref only; zero work on terms or escapes while pref != False.
//   Tier 1 (STATE_ESC):   watch 1 unblocked escape clause hi (cyclic cursor over live escapes).
//   Tier 2 (STATE_TERMS): watch a subset of non-true terms with total weight >= maxW - bound.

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
    lc.flags = c.ns ? 1 : 0;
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

  lazyNeedsRebuild = true;
  lazyQhead = 0;
  lazyOccVars = 0;
  lazyEquivSynced = -1;
  lazyElimSynced = -1;
  lazyEpoch = 0;
  lazyViolCount.assign(lazyCons.size(), 0);
  lazyPromoted.assign(lazyCons.size(), 0);
  lazyUnpromotableEpoch.assign(lazyCons.size(), 0);
  lazyPromoteQueue.clear();
  lazyInitCpu += cpuTime() - tStart;
}

void Solver::lazyRebuild() {
  const double tStart = cpuTime();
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

  // 1. Pre-compile flat live representatives for hard escape clauses (with dup bit).
  const uint32_t nH = lazyNumH();
  const uint32_t nS = lazyNumS();
  lazyHRepHead.resize((size_t)nH + 1);
  lazyHRepPacked.clear();
  for (uint32_t hi = 0; hi < nH; hi++) {
    lazyHRepHead[hi] = (uint32_t)lazyHRepPacked.size();
    st++;
    for (uint32_t q = lazyMHHead[hi], qe = lazyMHHead[hi + 1]; q < qe; q++) {
      const Lit rl = liveRep(lazyMHLits[q]);
      if (rl == lit_Undef) continue;
      const uint32_t li = (uint32_t)toInt(rl);
      if (litStamp[li] != st) {
        litStamp[li] = st;
        litPos[li] = (uint32_t)lazyHRepPacked.size();
        lazyHRepPacked.push_back(li);
      } else {
        lazyHRepPacked[litPos[li]] |= kDupBit;
      }
    }
  }
  lazyHRepHead[nH] = (uint32_t)lazyHRepPacked.size();

  // 2. Pre-compile flat live representatives for long soft clauses (with dup bit & undef flag).
  lazySRepHead.resize((size_t)nS + 1);
  lazySRepPacked.clear();
  lazySHasUndef.assign(nS, 0);
  for (uint32_t si = 0; si < nS; si++) {
    lazySRepHead[si] = (uint32_t)lazySRepPacked.size();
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
      } else {
        lazySRepPacked[litPos[li]] |= kDupBit;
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
    lc.termCur = lc.termBeg;
    lc.gen = 1;
    lc.watchW = 0;
    lc.state = kStatePref;
    lc.flags = c.flags;
    lazyMasterToLive[mk] = (int32_t)lazyLive.size();
    lazyLive.push_back(lc);
  }

  lazyTermWatched.assign(lazyTermPool.size(), 0);

  // 4. Build static CSR maps only for actually-used hard escapes and disjunctive soft clauses.
  auto buildCsr = [&](std::vector<uint32_t>& head, std::vector<uint32_t>& data,
                      const std::vector<std::pair<uint32_t, uint32_t>>& pairs) {
    head.assign((size_t)nLits + 1, 0);
    for (const auto& p : pairs) head[p.first + 1]++;
    for (int i = 0; i < nLits; i++) head[i + 1] += head[i];
    data.resize(pairs.size());
    std::vector<uint32_t> pos(head.begin(), head.begin() + nLits);
    for (const auto& p : pairs) data[pos[p.first]++] = p.second;
  };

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
  buildCsr(lazyHHead, lazyHData, hPairs);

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
  buildCsr(lazyDisjHead, lazyDisjData, disjPairs);

  // 5. Reset three-tier watch lists and park every live constraint in Tier 0 (watch ~pref).
  lazyWatchPref.assign(nLits, {});
  lazyWatchEsc.assign(nH, {});
  lazyWatchTermLit.assign(nLits, {});
  lazyWatchDisj.assign(nS, {});
  lazyWatchConjLit.assign(lazyHasConj ? nLits : 0, {});
  lazyEscActiveBits.assign(((size_t)nH + 63) / 64, 0);
  lazyDisjActiveBits.assign(((size_t)nS + 63) / 64, 0);
  lazyEscNonEmpty = 0;
  lazyDisjNonEmpty = 0;
  lazyTermActiveCount = 0;

  for (uint32_t k = 0; k < (uint32_t)lazyLive.size(); k++) {
    lazyWatchPref[toInt(~lazyLive[k].pref)].push_back(LazyWatch{k, 1});
  }

  lazyWatchPushes = 0;
  lazyWatchGcLimit = std::max<uint64_t>(262144ULL, 4ULL * ((uint64_t)lazyTermPool.size() + lazyLive.size()));
  lazyOccVars = nVarsLive;
  lazyEquivSynced = equivLits.size();
  lazyElimSynced = eliminatedVars.size();
  lazyNeedsRebuild = false;
  lazyQhead = 0;
  lazyRebuilds++;
  lazyRebuildCpu += cpuTime() - tStart;
}

void Solver::lazyWatchGC() {
  auto compactW = [&](std::vector<std::vector<LazyWatch>>& table) {
    for (auto& ws : table) {
      size_t out = 0;
      for (size_t i = 0; i < ws.size(); i++) {
        if (ws[i].gen == lazyLive[ws[i].k].gen) ws[out++] = ws[i];
      }
      ws.resize(out);
    }
  };
  auto compactTW = [&](std::vector<std::vector<LazyTermWatch>>& table) {
    for (auto& ws : table) {
      size_t out = 0;
      for (size_t i = 0; i < ws.size(); i++) {
        const LazyTermWatch& w = ws[i];
        if (w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot]) ws[out++] = w;
      }
      ws.resize(out);
    }
  };
  compactW(lazyWatchPref);
  lazyEscNonEmpty = 0;
  for (size_t hi = 0; hi < lazyWatchEsc.size(); hi++) {
    auto& ws = lazyWatchEsc[hi];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      if (ws[i].gen == lazyLive[ws[i].k].gen) ws[out++] = ws[i];
    }
    ws.resize(out);
    if (out == 0) {
      lazyEscActiveBits[hi >> 6] &= ~(1ULL << (hi & 63));
    } else {
      lazyEscNonEmpty++;
    }
  }
  compactTW(lazyWatchTermLit);
  lazyDisjNonEmpty = 0;
  for (size_t si = 0; si < lazyWatchDisj.size(); si++) {
    auto& ws = lazyWatchDisj[si];
    if (ws.empty()) continue;
    size_t out = 0;
    for (size_t i = 0; i < ws.size(); i++) {
      const LazyTermWatch& w = ws[i];
      if (w.gen == lazyLive[w.k].gen && lazyTermWatched[w.slot]) ws[out++] = w;
    }
    ws.resize(out);
    if (out == 0) {
      lazyDisjActiveBits[si >> 6] &= ~(1ULL << (si & 63));
    } else {
      lazyDisjNonEmpty++;
    }
  }
  if (!lazyWatchConjLit.empty()) compactTW(lazyWatchConjLit);
  lazyWatchPushes = 0;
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

void Solver::lazyClearTermsWatch(LazyLiveCon& c) {
  if (c.termEnd > c.termBeg) {
    std::memset(&lazyTermWatched[c.termBeg], 0, c.termEnd - c.termBeg);
  }
  c.watchW = 0;
}

void Solver::lazyAttachTermWatch(uint32_t k, uint32_t slot, uint32_t gen, Lit conjLit) {
  const LazyFlatTerm& t = lazyTermPool[slot];
  if (t.weight > 0) {
    lazyWatchTermLit[t.data].push_back(LazyTermWatch{k, slot, gen});
  } else if (t.weight == 0) {
    auto& ws = lazyWatchDisj[t.data];
    if (ws.empty()) {
      lazyDisjActiveBits[t.data >> 6] |= (1ULL << (t.data & 63));
      lazyDisjNonEmpty++;
    }
    ws.push_back(LazyTermWatch{k, slot, gen});
  } else {
    lazyWatchConjLit[toInt(~conjLit)].push_back(LazyTermWatch{k, slot, gen});
  }
  lazyWatchPushes++;
}

// Called when value(c.pref) == l_False and we need an unblocked escape (Tier 1) or
// watched non-true terms (Tier 2). Returns true on conflict (leaving caller's watch intact).
// skipEscIdx == UINT32_MAX when called from Tier 0; otherwise the escape index that just got blocked.
bool Solver::lazyTryEnterEscOrTerms(uint32_t k, uint32_t skipEscIdx) {
  lazyEvals++;
  LazyLiveCon& c = lazyLive[k];
  assert(value(c.pref) == l_False);

  // 1. Search escapes cyclically for an unblocked escape (Tier 1).
  if (c.escBeg < c.escEnd) {
    const uint32_t nEsc = c.escEnd - c.escBeg;
    const uint32_t startOff = c.escCur - c.escBeg;
    for (uint32_t step = 0; step < nEsc; step++) {
      const uint32_t idx = c.escBeg + (startOff + step) % nEsc;
      if (idx == skipEscIdx) continue;
      const uint32_t hi = lazyEscPool[idx];
      if (lazyEscUnblocked(hi, c.pref)) {
        c.escCur = idx;
        c.state = kStateEsc;
        auto& ws = lazyWatchEsc[hi];
        if (ws.empty()) {
          lazyEscActiveBits[hi >> 6] |= (1ULL << (hi & 63));
          lazyEscNonEmpty++;
        }
        ws.push_back(LazyWatch{k, c.gen});
        lazyWatchPushes++;
        return false;
      }
    }
  }

  // 2. All escapes are blocked; if bound < 0 this is an immediate conflict.
  if (c.bound < 0) {
    lazySynthesizeConflict(k);
    return true;
  }

  // 3. Collect non-true terms up to needSafe (Tier 2).
  lazyReplSlots.clear();
  int32_t sumW = 0;
  const uint32_t nTerms = c.termEnd - c.termBeg;
  const uint32_t startOff = c.termCur - c.termBeg;
  uint32_t lastIdx = c.termCur;
  for (uint32_t step = 0; step < nTerms; step++) {
    const uint32_t s = c.termBeg + (startOff + step) % nTerms;
    lastIdx = s;
    Lit conjLit = lit_Undef;
    if (lazyTermNonTrue(lazyTermPool[s], c.pref, conjLit)) {
      lazyReplSlots.emplace_back(s, conjLit);
      sumW += lazyTermPool[s].w();
      if (sumW >= c.needSafe) break;
    }
  }
  if (sumW < c.needSafe) {
    lazySynthesizeConflict(k);
    return true;
  }

  c.termCur = (lastIdx + 1 < c.termEnd) ? (lastIdx + 1) : c.termBeg;
  c.state = kStateTerms;
  lazyTermActiveCount++;
  c.watchW = sumW;
  for (const auto& p : lazyReplSlots) {
    lazyTermWatched[p.first] = 1;
    lazyAttachTermWatch(k, p.first, c.gen, p.second);
  }
  return false;
}

// Called in Tier 2 when watched term `slot` has genuinely become True.
// Returns true on conflict (leaving c's Tier-2 watches and `slot` completely untouched).
bool Solver::lazyWakeTerm(uint32_t k, uint32_t slot) {
  lazyEvals++;
  LazyLiveCon& c = lazyLive[k];
  assert(c.state == kStateTerms && lazyTermWatched[slot] == 1);

  // Fast collapse to Tier 0 if pref is no longer False (due to backtracking).
  if (value(c.pref) != l_False) {
    lazyClearTermsWatch(c);
    lazyTermActiveCount--;
    c.gen++;
    c.state = kStatePref;
    lazyWatchPref[toInt(~c.pref)].push_back(LazyWatch{k, c.gen});
    lazyWatchPushes++;
    return false;
  }

  // Collapse to Tier 1 if any escape is currently unblocked (due to backtracking).
  if (c.escBeg < c.escEnd) {
    const uint32_t nEsc = c.escEnd - c.escBeg;
    const uint32_t startOff = c.escCur - c.escBeg;
    for (uint32_t step = 0; step < nEsc; step++) {
      const uint32_t idx = c.escBeg + (startOff + step) % nEsc;
      const uint32_t hi = lazyEscPool[idx];
      if (lazyEscUnblocked(hi, c.pref)) {
        lazyClearTermsWatch(c);
        lazyTermActiveCount--;
        c.gen++;
        c.escCur = idx;
        c.state = kStateEsc;
        auto& ws = lazyWatchEsc[hi];
        if (ws.empty()) {
          lazyEscActiveBits[hi >> 6] |= (1ULL << (hi & 63));
          lazyEscNonEmpty++;
        }
        ws.push_back(LazyWatch{k, c.gen});
        lazyWatchPushes++;
        return false;
      }
    }
  }

  // Try to replace `slot` in Tier 2 without touching any other watched term.
  const int32_t wSlot = lazyTermPool[slot].w();
  int32_t remW = c.watchW - wSlot;
  if (remW >= c.needSafe) {
    lazyTermWatched[slot] = 0;
    c.watchW = remW;
    return false;
  }

  lazyReplSlots.clear();
  const uint32_t nTerms = c.termEnd - c.termBeg;
  const uint32_t startOff = c.termCur - c.termBeg;
  uint32_t lastIdx = c.termCur;
  for (uint32_t step = 0; step < nTerms; step++) {
    const uint32_t s = c.termBeg + (startOff + step) % nTerms;
    lastIdx = s;
    if (lazyTermWatched[s]) continue;
    Lit conjLit = lit_Undef;
    if (lazyTermNonTrue(lazyTermPool[s], c.pref, conjLit)) {
      lazyReplSlots.emplace_back(s, conjLit);
      remW += lazyTermPool[s].w();
      if (remW >= c.needSafe) break;
    }
  }
  if (remW < c.needSafe) {
    lazySynthesizeConflict(k);
    return true;
  }

  lazyTermWatched[slot] = 0;
  c.watchW = remW;
  c.termCur = (lastIdx + 1 < c.termEnd) ? (lastIdx + 1) : c.termBeg;
  for (const auto& p : lazyReplSlots) {
    lazyTermWatched[p.first] = 1;
    lazyAttachTermWatch(k, p.first, c.gen, p.second);
  }
  return false;
}

void Solver::lazyDedupCoreConfl() {
  assert(coreConfl.size() >= 1);
  sort(coreConfl);
  int out = 0;
  for (int i = 0; i < coreConfl.size(); i++) {
    if (out > 0 && coreConfl[i] == coreConfl[out - 1]) continue;
    assert(var(coreConfl[i]) < staticNbVars && !isEliminated(var(coreConfl[i])) && value(coreConfl[i]) == l_False);
    coreConfl[out++] = coreConfl[i];
  }
  coreConfl.shrink(coreConfl.size() - out);
  assert(coreConfl.size() >= 1);
}

void Solver::lazySynthesizeConflict(uint32_t k) {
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
    lazyConflicts++;
    lazyLitSum += (uint64_t)coreConfl.size();
    if (c.flags & 1) lazyNsConflicts++;
    if (c.flags & 2) lazyUnitConflicts++;
    recordViol(c.masterIdx);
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
  lazyConflicts++;
  lazyLitSum += (uint64_t)coreConfl.size();
  if (c.flags & 1) lazyNsConflicts++;
  recordViol(c.masterIdx);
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
}
#endif

bool Solver::lazyCheck() {
  if (!encLazy || !feasible || lazyCons.empty()) return false;
  if (++lazyOpenNodes % (uint64_t)encLazyEvery != 0) return false;
  lazyChecks++;

  if (lazyNeedsRebuild || equivLits.size() != lazyEquivSynced ||
      eliminatedVars.size() != lazyElimSynced || lazyOccVars < staticNbVars) {
    lazyRebuild();
  }
  if (lazyLive.empty() || lazyQhead >= trail.size()) return false;
  if (lazyWatchPushes >= lazyWatchGcLimit) lazyWatchGC();

  for (int i = lazyQhead; i < trail.size(); i++) {
    const Lit l = trail[i];
    if (var(l) >= lazyOccVars) {
      lazyQhead = i + 1;
      continue;
    }
    const int li = toInt(l);

    // Tier 0: constraints parked on ~pref (l == ~pref means pref just became False).
    if (!lazyWatchPref[li].empty()) {
      auto& ws = lazyWatchPref[li];
      size_t out = 0;
      for (size_t wi = 0; wi < ws.size(); wi++) {
        const LazyWatch w = ws[wi];
        if (w.gen != lazyLive[w.k].gen) continue;
        if (lazyTryEnterEscOrTerms(w.k, UINT32_MAX)) {
          ws[out++] = w;
          for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
          ws.resize(out);
          lazyQhead = i;
          return true;
        }
      }
      ws.resize(out);
    }

    // Tier 1: constraints parked on an open hard escape hi containing l.
    if (lazyEscNonEmpty > 0) {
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
          if (w.gen != c.gen) continue;
          if (!isDup && l == ~c.pref) {
            ws[out++] = w;
            continue;
          }
          if (value(c.pref) != l_False) {
            c.state = kStatePref;
            lazyWatchPref[toInt(~c.pref)].push_back(LazyWatch{w.k, c.gen});
            lazyWatchPushes++;
            continue;
          }
          if (lazyTryEnterEscOrTerms(w.k, c.escCur)) {
            ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            lazyQhead = i;
            return true;
          }
        }
        ws.resize(out);
        if (out == 0) {
          lazyEscActiveBits[hi >> 6] &= ~(1ULL << (hi & 63));
          lazyEscNonEmpty--;
        }
      }
    }

    if (lazyTermActiveCount > 0) {
      // Tier 2a: one-literal terms becoming True.
      if (!lazyWatchTermLit[li].empty()) {
        auto& ws = lazyWatchTermLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          if (w.gen != lazyLive[w.k].gen || !lazyTermWatched[w.slot]) continue;
          if (lazyWakeTerm(w.k, w.slot)) {
            ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            lazyQhead = i;
            return true;
          }
        }
        ws.resize(out);
      }

      // Tier 2b: disjunctive long soft clauses becoming True.
      if (lazyDisjNonEmpty > 0) {
        for (uint32_t p = lazyDisjHead[li], end = lazyDisjHead[li + 1]; p < end; p++) {
          const uint32_t entry = lazyDisjData[p];
          const uint32_t si = entry & kIdxMask;
          if (!(lazyDisjActiveBits[si >> 6] & (1ULL << (si & 63)))) continue;
          auto& ws = lazyWatchDisj[si];
          const bool isDup = (entry & kDupBit) != 0;
          size_t out = 0;
          for (size_t wi = 0; wi < ws.size(); wi++) {
            const LazyTermWatch w = ws[wi];
            if (w.gen != lazyLive[w.k].gen || !lazyTermWatched[w.slot]) continue;
            if (!isDup && l == ~lazyLive[w.k].pref) {
              ws[out++] = w;
              continue;
            }
            if (lazyWakeTerm(w.k, w.slot)) {
              ws[out++] = w;
              for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
              ws.resize(out);
              lazyQhead = i;
              return true;
            }
          }
          ws.resize(out);
          if (out == 0) {
            lazyDisjActiveBits[si >> 6] &= ~(1ULL << (si & 63));
            lazyDisjNonEmpty--;
          }
        }
      }

      // Tier 2c: conjunctive long soft clauses whose watched literal ~l just became False.
      if (!lazyWatchConjLit.empty() && !lazyWatchConjLit[li].empty()) {
        auto& ws = lazyWatchConjLit[li];
        size_t out = 0;
        for (size_t wi = 0; wi < ws.size(); wi++) {
          const LazyTermWatch w = ws[wi];
          if (w.gen != lazyLive[w.k].gen || !lazyTermWatched[w.slot]) continue;
          const LazyFlatTerm& t = lazyTermPool[w.slot];
          const Lit rp = lazyLive[w.k].pref;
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
            lazyWatchConjLit[toInt(~repl)].push_back(w);
            lazyWatchPushes++;
            continue;
          }
          if (lazyWakeTerm(w.k, w.slot)) {
            ws[out++] = w;
            for (size_t r = wi + 1; r < ws.size(); r++) ws[out++] = ws[r];
            ws.resize(out);
            lazyQhead = i;
            return true;
          }
        }
        ws.resize(out);
      }
    }

    lazyQhead = i + 1;
  }

#ifndef NDEBUG
  if (lazyLive.size() <= 128) lazyVerifyNoneViolated();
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
  assert(encLazy && encLazyPromote > 0 && feasible && decisionLevel() == 0);
  if (lazyPromoteQueue.empty()) return true;
  const double tStart = cpuTime();
  const int nVarsLive = staticNbVars;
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
        if (lazyLive[k].state == kStateTerms) {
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

void Solver::lazyPrint() const {
  printf("c acdc-lazy {\"cons\": %zu, \"live_cons\": %zu, \"strict\": %" PRIu64 ", \"nonstrict\": %" PRIu64
         ", \"units\": %" PRIu64 ", \"h_clauses\": %" PRIu32 ", \"s_clauses\": %" PRIu32
         ", \"every\": %d, \"promote\": %d, \"promote_cap\": %d"
         ", \"open_nodes\": %" PRIu64 ", \"checks\": %" PRIu64 ", \"evals\": %" PRIu64
         ", \"conflicts\": %" PRIu64 ", \"ns_conflicts\": %" PRIu64 ", \"unit_conflicts\": %" PRIu64
         ", \"level0_unsat\": %" PRIu64 ", \"lit_sum\": %" PRIu64 ", \"rebuilds\": %" PRIu64
         ", \"watch_gcs\": %" PRIu64
         ", \"promoted_cons\": %" PRIu64 ", \"promoted_clauses\": %" PRIu64
         ", \"promoted_units\": %" PRIu64 ", \"promote_skipped\": %" PRIu64
         ", \"init_cpu\": %.3f, \"rebuild_cpu\": %.3f, \"promote_cpu\": %.3f}\n",
         lazyCons.size(), lazyLive.size(), lazyStrictCons, lazyNsCons, lazyUnitCons, lazyNumH(), lazyNumS(),
         encLazyEvery, encLazyPromote, encLazyPromoteCap, lazyOpenNodes, lazyChecks, lazyEvals,
         lazyConflicts, lazyNsConflicts, lazyUnitConflicts, lazyLevel0Unsat, lazyLitSum,
         lazyRebuilds, lazyWatchGcs,
         lazyPromotedCons, lazyPromotedClauses, lazyPromotedUnits, lazyPromoteSkipped,
         lazyInitCpu, lazyRebuildCpu, lazyPromoteCpu);
  fflush(stdout);
}
