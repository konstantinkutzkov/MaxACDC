// MaxACDC, C15 (13 Nov): a sample of the family as clauses, kept by a
// frequent-items summary (-acdc-sample=<k>, -acdc-sample-kb=<KB>;
// solver/PLAN.md, C15, step 3; described in solver/maxacdc/FORK.md).
//
// The stream: every clause our check creates (pcCheck, pcCheckPref) for a
// constraint equal to its master, and every use of a stored clause in a conflict
// analysis or in the trace-back of a lookahead contradiction. SpaceSaving with
// the stream-summary structure (Metwally, Agrawal, El Abbadi 2005) keeps k
// counters at constant cost per event: a clause not in the summary replaces one
// of the least count and inherits that count as its error. A clause is stored
// once its guaranteed count (count minus error) reaches 2. A stored clause is a
// learnt clause marked CORE in a list of our own: MaxCDCL never uses a learnt
// clause to subsume or strengthen an original one, nor in elimination, so it
// may be deleted (as an original clause it could subsume a soft clause's clause,
// which its deletion would then lose); the mark keeps updateClauseUse from
// moving it into MaxCDCL's tiers. It is attached and removed at decision level
// 0 only. After an elimination or substitution, a stored clause with a removed
// variable is taken out and attached again, translated. Its literals are
// kept, so that after a failed try (cancelUntilBeginning rebuilds only the
// clauses saved at the start) it is put back. At each clean-up of the search
// the counts are halved.
//
// Soundness: a stored clause is a clause of the family of a master constraint,
// so it holds for alpha* in every try, as the clauses -acdc-clauses writes at the
// start do.

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <functional>
#include <vector>

#include "core/Solver.h"

using namespace Minisat;

static const double kSmpClauseFixed = 12 + 16;  // header and two watchers, in bytes
static const double kSmpEntryBytes = 48;        // a summary entry with its share of the hash map

// The clauses of the family of C(l_v) with these term weights and bound: the
// minimal sets S of terms with w(S) > b, by size. S is minimal when w(S) > b and
// w(S) - w(t) <= b for its lightest term t. With the weights in decreasing order
// and term i as the lightest member (the latest of equal weights), the other
// members come from the terms before i, with a weight W in (b - w_i, b].
static void smpFamily(std::vector<int> w, int b, double& clauses, double& lits) {
  if (b < 0 || w.empty()) return;
  std::sort(w.begin(), w.end(), std::greater<int>());
  int T = (int)w.size();
  std::vector<std::vector<double>> dp(b + 1, std::vector<double>(T + 1, 0.0));
  dp[0][0] = 1.0;  // subsets of the terms before i: weight s <= b, m members
  for (int i = 0; i < T; i++) {
    for (int s = std::max(0, b - w[i] + 1); s <= b; s++)
      for (int m = 0; m <= i; m++)
        if (dp[s][m] > 0) {
          clauses += dp[s][m];
          lits += dp[s][m] * (m + 2);  // l_v and the m + 1 negated terms
        }
    for (int s = b; s >= w[i]; s--)
      for (int m = i + 1; m >= 1; m--) dp[s][m] += dp[s - w[i]][m - 1];
  }
}

void Solver::smpInit() {
  smpBClauses = smpBLits = 0;
  for (size_t v = 0; v < pcPref.size(); v++) {
    if (pcPref[v] == lit_Undef) continue;
    std::vector<int> w;
    for (size_t i = 0; i < pcTerms[v].size(); i++) w.push_back(pcTerms[v][i].second);
    smpFamily(w, pcBound[v], smpBClauses, smpBLits);
  }
  smpBBytes = smpBClauses * kSmpClauseFixed + 4.0 * smpBLits;
  smpBudgetBytes = std::min(smpPercent / 100.0 * smpBBytes, 1024.0 * smpCapKB);
  double avgLits = smpBClauses > 0 ? smpBLits / smpBClauses : 0;
  // per entry: the clause in the arena, the copy of its literals, the entry
  double perEntry = kSmpClauseFixed + 8.0 * avgLits + kSmpEntryBytes;
  smpK = smpBClauses > 0 ? (int)std::min(smpBudgetBytes / perEntry, 1e9) : 0;
  smpMaster.assign(pcPref.size(), 1);
  smpE.reserve(smpK);
  smpMap.reserve(2 * (size_t)smpK + 16);
}

// After pcRebuild (C16): a working constraint that differs from its master holds
// only while the replacements it comes from hold, so its clauses stay out.
void Solver::smpRefreshMaster() {
  if (!pcRename || pcPref0.empty()) return;  // without masters, every live constraint is its own
  smpMaster.assign(pcPref.size(), 0);
  std::vector<std::pair<Lit, int>> a, b;
  for (size_t c = 0; c < pcPref.size() && c < pcPref0.size(); c++) {
    if (pcPref[c] == lit_Undef || pcPref[c] != pcPref0[c] || pcBound[c] != pcBound0[c]) continue;
    a = pcTerms[c];
    b = pcTerms0[c];
    if (a.size() != b.size()) continue;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    smpMaster[c] = (a == b);
  }
}

// ----------------------------------------------------------------- the summary
int Solver::smpBucketAfter(int after, uint32_t count) {
  int b;
  if (!smpBFree.empty()) {
    b = smpBFree.back();
    smpBFree.pop_back();
  } else {
    b = (int)smpB.size();
    smpB.push_back(SmpBucket());
  }
  SmpBucket& B = smpB[b];
  B.count = count;
  B.first = -1;
  B.prev = after;
  B.next = after < 0 ? smpMinB : smpB[after].next;
  if (B.next >= 0) smpB[B.next].prev = b;
  if (after >= 0)
    smpB[after].next = b;
  else
    smpMinB = b;
  return b;
}

void Solver::smpUnlinkEntry(int e) {  // frees the bucket if it becomes empty
  SmpEntry& E = smpE[e];
  int b = E.bucket;
  if (E.prev >= 0)
    smpE[E.prev].next = E.next;
  else
    smpB[b].first = E.next;
  if (E.next >= 0) smpE[E.next].prev = E.prev;
  E.prev = E.next = E.bucket = -1;
  if (smpB[b].first < 0) {
    SmpBucket& B = smpB[b];
    if (B.prev >= 0)
      smpB[B.prev].next = B.next;
    else
      smpMinB = B.next;
    if (B.next >= 0) smpB[B.next].prev = B.prev;
    smpBFree.push_back(b);
  }
}

void Solver::smpLinkEntry(int e, int b) {
  SmpEntry& E = smpE[e];
  E.bucket = b;
  E.prev = -1;
  E.next = smpB[b].first;
  if (E.next >= 0) smpE[E.next].prev = e;
  smpB[b].first = e;
}

void Solver::smpIncrement(int e) {
  int b = smpE[e].bucket;
  uint32_t c = smpB[b].count + 1;
  int nb = smpB[b].next;
  if (nb < 0 || smpB[nb].count != c) nb = smpBucketAfter(b, c);
  smpUnlinkEntry(e);  // may free b; nb is linked after it
  smpLinkEntry(e, nb);
}

static uint64_t smpHash(const std::vector<Lit>& ls) {
  uint64_t h = 0x9E3779B97F4A7C15ULL;
  for (size_t i = 0; i < ls.size(); i++) {
    h ^= (uint64_t)toInt(ls[i]) + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 31;
  }
  return h;
}

void Solver::smpEvent(const vec<Lit>& ps) {
  if (smpK <= 0) return;
  smpEvents++;
  smpTmp.clear();
  for (int i = 0; i < ps.size(); i++) smpTmp.push_back(ps[i]);
  std::sort(smpTmp.begin(), smpTmp.end());
  uint64_t h = smpHash(smpTmp);
  std::unordered_map<uint64_t, int>::iterator it = smpMap.find(h);
  int e;
  if (it != smpMap.end()) {
    e = it->second;
    smpIncrement(e);
  } else {
    if ((int)smpE.size() < smpK) {  // a new entry with count 1
      e = (int)smpE.size();
      SmpEntry E;
      E.hash = h;
      E.err = 0;
      E.bucket = E.prev = E.next = -1;
      E.stored = -1;
      E.blockEpoch = (uint32_t)-1;
      smpE.push_back(E);
      int b;
      if (smpMinB < 0 || smpB[smpMinB].count > 1)
        b = smpBucketAfter(-1, 1);
      else if (smpB[smpMinB].count == 1)
        b = smpMinB;
      else {  // the least count is 0 (after a halving)
        int nb = smpB[smpMinB].next;
        b = (nb >= 0 && smpB[nb].count == 1) ? nb : smpBucketAfter(smpMinB, 1);
      }
      smpLinkEntry(e, b);
    } else {  // SpaceSaving: replace an entry of the least count
      e = smpB[smpMinB].first;
      smpEvict(e);
      smpMap.erase(smpE[e].hash);
      smpE[e].hash = h;
      smpE[e].err = smpB[smpMinB].count;
      smpE[e].blockEpoch = (uint32_t)-1;
      smpIncrement(e);
      smpReplaced++;
    }
    smpMap[h] = e;
  }
  SmpEntry& E = smpE[e];
  if (E.stored < 0 && E.blockEpoch != smpEpoch && smpB[E.bucket].count - E.err >= 2) smpAdmit(e);
}

void Solver::smpUse(CRef cr) {
  if (cr == CRef_Undef || (size_t)cr >= smpIdOf.size() || smpIdOf[cr] == 0) return;
  int e = smpS[smpIdOf[cr] - 1].entry;
  if (e < 0) return;
  smpUses++;
  smpIncrement(e);
}

// ------------------------------------------------------------- stored clauses
void Solver::smpAdmit(int e) {  // the literals are those of the current event (smpTmp)
  int s;
  if (!smpSFree.empty()) {
    s = smpSFree.back();
    smpSFree.pop_back();
  } else {
    s = (int)smpS.size();
    smpS.push_back(SmpStored());
  }
  SmpStored& S = smpS[s];
  S.lits = smpTmp;
  S.cr = CRef_Undef;
  S.entry = e;
  S.state = 'p';
  S.arenaBytes = 0;
  smpE[e].stored = s;
  smpToAttach.push_back(s);
  smpPending = true;
  smpAdmitted++;
  smpBytesNow += 4.0 * S.lits.size();
  smpStoredNow++;
}

void Solver::smpEvict(int e) {  // the entry is about to be reused: its clause goes
  int s = smpE[e].stored;
  if (s < 0) return;
  smpE[e].stored = -1;
  smpEvicted++;
  SmpStored& S = smpS[s];
  S.entry = -1;
  if (S.state == 'a') {
    S.state = 'd';
    smpToDelete.push_back(s);
    smpPending = true;
  } else
    smpFreeSlot(s);  // to attach, or removed by MaxCDCL: nothing in the arena
}

void Solver::smpFreeSlot(int s) {
  SmpStored& S = smpS[s];
  if (S.state == 'f') return;
  smpBytesNow -= 4.0 * S.lits.size() + S.arenaBytes;
  S.arenaBytes = 0;
  smpStoredNow--;
  if (S.entry >= 0) smpE[S.entry].stored = -1;
  S.entry = -1;
  S.lits.clear();
  S.cr = CRef_Undef;
  S.state = 'f';
  smpSFree.push_back(s);
}

// At decision level 0, between propagation and simplify() in search(): delete
// the evicted clauses, attach the admitted ones. A clause satisfied at level 0
// is not stored; one with fewer than two unassigned literals neither (a unit or
// a conflict at level 0 is left to MaxCDCL), and its entry is not admitted
// again in this try. Literals false at level 0 are left out of the attached
// clause; the copy keeps them, for the put-back after a failed try.
bool Solver::smpLevel0() {
  smpPending = false;
  for (size_t i = 0; i < smpToDelete.size(); i++) {
    int s = smpToDelete[i];
    SmpStored& S = smpS[s];
    if (S.state != 'd') continue;
    if (S.cr != CRef_Undef) {
      if ((size_t)S.cr < smpIdOf.size()) smpIdOf[S.cr] = 0;
      if (ca[S.cr].mark() != 1) removeClause(S.cr);
    }
    smpDeleted++;
    smpFreeSlot(s);
  }
  smpToDelete.clear();
  vec<Lit> ps;
  for (size_t i = 0; i < smpToAttach.size(); i++) {
    int s = smpToAttach[i];
    SmpStored& S = smpS[s];
    if (S.state != 'p') continue;
    ps.clear();
    bool sat = false, gone = false;
    for (size_t j = 0; j < S.lits.size() && !sat && !gone; j++) {
      Lit q = S.lits[j];
      if (isEliminated(var(q))) {  // MaxCDCL removed the variable in this try: its representative, or nothing
        if (rpr[toInt(q)] == lit_Undef || isEliminated(var(getRpr(q)))) {
          gone = true;
          break;
        }
        q = getRpr(q);
      }
      lbool v = value(q);
      if (v == l_True)
        sat = true;
      else if (v == l_Undef) {
        bool dup = false;
        for (int k = 0; k < ps.size(); k++)
          if (ps[k] == q)
            dup = true;
          else if (ps[k] == ~q)
            sat = true;  // a tautology after the replacement
        if (!dup) ps.push(q);
      }
    }
    if (sat || gone || ps.size() < 2) {
      if (sat)
        smpRootSat++;
      else if (gone)
        smpRootGone++;
      else
        smpRootShort++;
      if (S.entry >= 0) smpE[S.entry].blockEpoch = smpEpoch;
      smpFreeSlot(s);
      continue;
    }
    CRef cr = ca.alloc(ps, true);
    ca[cr].mark(CORE);  // keeps updateClauseUse from moving it into MaxCDCL's tiers
    ca[cr].set_lbd(ps.size());
    attachClause(cr);
    S.cr = cr;
    S.state = 'a';
    if ((size_t)cr >= smpIdOf.size()) smpIdOf.resize((size_t)cr + 1, 0);
    smpIdOf[cr] = s + 1;
    smpAttached++;
    S.arenaBytes = kSmpClauseFixed + 4.0 * ps.size();
    smpBytesNow += S.arenaBytes;
  }
  smpToAttach.clear();
  double entries = kSmpEntryBytes * smpE.size();
  if (smpBytesNow + entries > smpBytesPeak) smpBytesPeak = smpBytesNow + entries;
  if (smpStoredNow > smpStoredPeak) smpStoredPeak = smpStoredNow;
  return true;
}

// At the end of eliminate() and eliminateEqLits_ (level 0): MaxCDCL rewrites or
// removes its own clauses, not ours, so a stored clause with a variable it has
// eliminated or substituted is taken out and attached again at the next level
// 0, translated (or not attached in this try).
void Solver::smpAfterElim() {
  for (size_t s = 0; s < smpS.size(); s++) {
    SmpStored& S = smpS[s];
    if ((S.state != 'a' && S.state != 'd') || S.cr == CRef_Undef || ca[S.cr].mark() == 1) continue;
    Clause& c = ca[S.cr];
    bool gone = false;
    for (int j = 0; j < c.size() && !gone; j++) gone = isEliminated(var(c[j]));
    if (!gone) continue;
    if ((size_t)S.cr < smpIdOf.size()) smpIdOf[S.cr] = 0;
    removeClause(S.cr);
    smpBytesNow -= S.arenaBytes;
    S.arenaBytes = 0;
    S.cr = CRef_Undef;
    if (S.state == 'd')
      smpFreeSlot((int)s);
    else {
      S.state = 'p';
      smpToAttach.push_back((int)s);
      smpPending = true;
      smpReattached++;
    }
  }
}

// Where MaxCDCL collects its core learnt clauses into the occurrence lists
// (backwardSubsume, moreEliminateEqLits, eliminate), ours go in too, as core
// learnt clauses: substitution then rewrites them in place, elimination removes
// those with an eliminated variable, and subsumption treats them as it treats
// its own learnt clauses (a learnt clause that subsumes an original one
// strengthens it in place, so deleting ours later loses nothing).
void Solver::smpCollect(bool toSubsume) {
  smpCRefs.clear();
  for (size_t s = 0; s < smpS.size(); s++) {
    SmpStored& S = smpS[s];
    if ((S.state == 'a' || S.state == 'd') && S.cr != CRef_Undef && !removed(S.cr)) smpCRefs.push(S.cr);
  }
  collectClauses(smpCRefs, CORE, toSubsume);
}

// At each clean-up of the search: the counts and errors are halved, so that the
// summary follows the search as it moves; the buckets are rebuilt.
void Solver::smpDecay() {
  if (smpE.empty()) return;
  std::vector<std::pair<uint32_t, int>> order;
  order.reserve(smpE.size());
  for (size_t e = 0; e < smpE.size(); e++) {
    order.push_back(std::make_pair(smpB[smpE[e].bucket].count / 2, (int)e));
    smpE[e].err /= 2;
  }
  std::sort(order.begin(), order.end());
  smpB.clear();
  smpBFree.clear();
  smpMinB = -1;
  int last = -1;
  for (size_t i = 0; i < order.size(); i++) {
    if (last < 0 || smpB[last].count != order[i].first) last = smpBucketAfter(last, order[i].first);
    smpLinkEntry(order[i].second, last);
  }
  smpDecays++;
}

// In relocAll, after the clause lists have moved and while ca is still the old
// arena: the stored clauses get their new CRefs; MaxCDCL may have removed some
// (satisfied at level 0, or a variable eliminated).
void Solver::smpReloc(ClauseAllocator& to) {
  size_t top = 0;
  for (size_t s = 0; s < smpS.size(); s++) {
    SmpStored& S = smpS[s];
    if ((S.state != 'a' && S.state != 'd') || S.cr == CRef_Undef) continue;
    if (ca[S.cr].mark() == 1) {
      smpBytesNow -= S.arenaBytes;
      S.arenaBytes = 0;
      S.cr = CRef_Undef;
      if (S.state == 'd')
        smpFreeSlot((int)s);
      else {
        S.state = 'r';
        smpRemovedByMaxCDCL++;
      }
      continue;
    }
    ca.reloc(S.cr, to);
    if ((size_t)S.cr + 1 > top) top = (size_t)S.cr + 1;
  }
  smpIdOf.assign(top, 0);
  for (size_t s = 0; s < smpS.size(); s++)
    if ((smpS[s].state == 'a' || smpS[s].state == 'd') && smpS[s].cr != CRef_Undef) smpIdOf[smpS[s].cr] = (int)s + 1;
}

// After cancelUntilBeginning has rebuilt the saved clauses in a new arena: the
// stored clauses are gone from it and are put back at the next level 0, from
// their copies (master literals, valid in every try).
void Solver::smpRestore() {
  smpEpoch++;
  smpIdOf.clear();
  smpToDelete.clear();
  smpToAttach.clear();
  for (size_t s = 0; s < smpS.size(); s++) {
    SmpStored& S = smpS[s];
    if (S.state == 'a' || S.state == 'r') {
      smpBytesNow -= S.arenaBytes;
      S.arenaBytes = 0;
      S.cr = CRef_Undef;
      S.state = 'p';
      smpToAttach.push_back((int)s);
      smpPutBack++;
    } else if (S.state == 'd') {
      S.cr = CRef_Undef;
      smpFreeSlot((int)s);
    } else if (S.state == 'p')
      smpToAttach.push_back((int)s);
  }
  smpPending = !smpToAttach.empty();
}

void Solver::smpPrint() {
  printf("c acdc-sample {\"percent\": %d, \"cap_kb\": %d, \"b_clauses\": %.0f, \"b_bytes\": %.0f, "
         "\"budget_bytes\": %.0f, \"entries\": %d, \"entries_used\": %zu, \"events\": %" PRIu64 ", \"uses\": %" PRIu64
         ", \"replaced\": %" PRIu64 ", \"admitted\": %" PRIu64 ", \"attached\": %" PRIu64 ", \"evicted\": %" PRIu64
         ", \"deleted\": %" PRIu64 ", \"put_back\": %" PRIu64 ", \"root_sat\": %" PRIu64 ", \"root_short\": %" PRIu64
         ", \"root_gone\": %" PRIu64 ", \"reattached\": %" PRIu64 ", \"removed_by_maxcdcl\": %" PRIu64 ", \"decays\": %" PRIu64 ", \"stored_peak\": %" PRIu64
         ", \"bytes_peak\": %.0f}\n",
         smpPercent, smpCapKB, smpBClauses, smpBBytes, smpBudgetBytes, smpK, smpE.size(), smpEvents, smpUses,
         smpReplaced, smpAdmitted, smpAttached, smpEvicted, smpDeleted, smpPutBack, smpRootSat, smpRootShort,
         smpRootGone, smpReattached, smpRemovedByMaxCDCL, smpDecays, smpStoredPeak, smpBytesPeak);
  fflush(stdout);
}
