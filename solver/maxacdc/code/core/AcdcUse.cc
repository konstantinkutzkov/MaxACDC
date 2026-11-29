// MaxACDC, C15 step 1 (13 Nov), C20 step 1 (16 Nov): the uses of the clauses
// that the encoder writes at the start (-acdc-use=<file>, with -acdc-encode;
// solver/PLAN.md, C15 and C20). The format of the file is described in
// solver/maxacdc/FORK.md and read by tools/analysis/c15_use.py and c20_stats.py.
//
// The functions below read the solver's state and change none of it, so the
// search is the same with and without the counters. Each clause gets a number
// in encAddClause (useAdd); its CRef is kept in useClauses and moved by
// relocAll. MaxCDCL changes clauses in place (vivification at the root, the
// substitution of equivalent literals), so the number follows a clause through
// the root steps; a clause that MaxCDCL removes is marked removed.

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Solver.h"
#include "utils/System.h"  // C39 part 2: cpuTime

#include <sys/resource.h>  // C39 part 2: the memory in the observe mode's records
#ifdef __APPLE__
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

using namespace Minisat;

static inline int useDimacs(Lit p) { return sign(p) ? -(var(p) + 1) : (var(p) + 1); }

void Solver::useAdd(CRef cr, Lit pref, int bound, int nTerms, const vec<Lit>& ps) {
  UseClause u;
  u.cr = cr;
  u.pref = pref;
  u.bound = bound;
  u.nTerms = nTerms;
  for (int i = 0; i < ps.size(); i++) u.lits.push_back(ps[i]);
  u.removedAt = '-';
  u.rootSize = ps.size();
  for (int k = 0; k < USE_KINDS; k++) u.cnt[k] = 0;
  u.callStamp = (uint64_t)-1;
  useClauses.push_back(u);
  if (!useMapCr.empty() && cr < useMapCr.back())  // the arena gives increasing CRefs; otherwise sort again
    useMapRebuild();
  else {
    useMapCr.push_back(cr);
    useMapId.push_back((int)useClauses.size() - 1);
  }
}

// C39 part 2: our clauses' CRefs in increasing order, with their numbers.
void Solver::useMapRebuild() {
  std::vector<std::pair<CRef, int>> v;
  v.reserve(useClauses.size());
  for (size_t i = 0; i < useClauses.size(); i++)
    if (useClauses[i].cr != CRef_Undef) v.emplace_back(useClauses[i].cr, (int)i);
  std::sort(v.begin(), v.end());
  useMapCr.resize(v.size());
  useMapId.resize(v.size());
  for (size_t i = 0; i < v.size(); i++) {
    useMapCr[i] = v[i].first;
    useMapId[i] = v[i].second;
  }
}

// Called by relocAll after the clause lists have been moved, while ca is still
// the old arena: a removed clause is marked, the others get their new CRef.
void Solver::useReloc(ClauseAllocator& to) {
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    if (u.cr == CRef_Undef) continue;
    if (ca[u.cr].mark() == 1) {
      u.cr = CRef_Undef;
      u.removedAt = useSearchStarted ? 's' : 'r';
      continue;
    }
    ca.reloc(u.cr, to);
  }
  useMapRebuild();
}

// initialization() has saved the clauses that cancelUntilBeginning rebuilds,
// in the order of `clauses`; record where each clause of ours is.
void Solver::useSave() {
  useSavedPos.assign(useClauses.size(), -1);
  for (int i = 0; i < clauses.size(); i++) {
    int id = useIdOfCRef(clauses[i]);
    if (id >= 0) useSavedPos[id] = i;
  }
}

// cancelUntilBeginning has rebuilt the saved clauses in a new arena, in the
// same order: a clause of ours that was saved is clauses[its position] again
// (alive, also if the search had removed it); the others stay removed.
void Solver::useRestore() {
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    int pos = i < useSavedPos.size() ? useSavedPos[i] : -1;
    if (pos >= 0 && pos < clauses.size()) {
      u.cr = clauses[pos];
      u.removedAt = '-';
    } else
      u.cr = CRef_Undef;
  }
  useMapRebuild();
}

// The root steps are over (solve_, after initialization): the clauses they
// removed are marked, the sizes recorded.
void Solver::useSearchStart() {
  for (size_t i = 0; i < useClauses.size(); i++) {
    UseClause& u = useClauses[i];
    if (u.cr == CRef_Undef) {
      u.rootSize = 0;
      continue;
    }
    if (ca[u.cr].mark() == 1) {
      u.cr = CRef_Undef;
      u.removedAt = 'r';
      u.rootSize = 0;
    } else
      u.rootSize = ca[u.cr].size();
  }
  useMapRebuild();
  useSearchStarted = true;
}

// The lookahead call ended in a conflict (a UB-cut): the clauses in the
// trace-backs of its contradictions count once each.
void Solver::useCallEnd() {
  useCuts++;
  for (size_t i = 0; i < useCallIds.size(); i++) useClauses[useCallIds[i]].cnt[USE_LK_CUT]++;
  useCallIds.clear();
}

// C39 part 2 (25 Nov; notes/c39_drop_design.md): the drop rule's measures and decisions, in the
// observe mode (-acdc-drop-observe): printed, nothing dropped, the search unchanged. The rule keeps its
// own table of our clauses (dropCls), so it needs neither the records nor the file of -acdc-use.

static bool dropByCr(const Solver::DropCl& a, const Solver::DropCl& b) { return a.cr < b.cr; }

void Solver::dropAdd(CRef cr, int owner, bool guard) {
  const int og = owner >= 0 ? 2 * owner + (guard ? 1 : 0) : -1;
  const bool sorted = dropCls.empty() || dropCls.back().cr < cr;  // the arena gives increasing CRefs
  dropCls.push_back(DropCl{cr, og, -1});
  if (!sorted) std::sort(dropCls.begin(), dropCls.end(), dropByCr);
}

// Called by relocAll after the clause lists have been moved, while ca is still the old arena. A removed
// clause keeps its entry (CRef_Undef), since the opening's rebuild can bring it back.
void Solver::dropReloc(ClauseAllocator& to) {
  for (size_t i = 0; i < dropCls.size(); i++) {
    DropCl& d = dropCls[i];
    if (d.cr == CRef_Undef) continue;
    if (ca[d.cr].mark() == 1)
      d.cr = CRef_Undef;
    else
      ca.reloc(d.cr, to);
  }
  std::sort(dropCls.begin(), dropCls.end(), dropByCr);
}

// initialization() has saved the clauses that cancelUntilBeginning rebuilds, in the order of `clauses`.
void Solver::dropSave() {
  for (size_t i = 0; i < dropCls.size(); i++) dropCls[i].savedPos = -1;
  for (int i = 0; i < clauses.size(); i++) {
    const CRef cr = clauses[i];
    if (!ca[cr].acdc()) continue;
    auto it = std::lower_bound(dropCls.begin(), dropCls.end(), DropCl{cr, 0, 0}, dropByCr);
    if (it != dropCls.end() && it->cr == cr) it->savedPos = i;
  }
}

// cancelUntilBeginning has rebuilt the saved clauses in the same order: a saved clause of ours is
// clauses[its position] again, also if the search had removed it; the others stay removed.
void Solver::dropRestore() {
  for (size_t i = 0; i < dropCls.size(); i++) {
    DropCl& d = dropCls[i];
    d.cr = (d.savedPos >= 0 && d.savedPos < clauses.size()) ? clauses[d.savedPos] : CRef_Undef;
  }
  std::sort(dropCls.begin(), dropCls.end(), dropByCr);
}

// The root steps are over (solve_, after initialization): the clauses they removed are marked.
void Solver::dropSearchStart() {
  for (size_t i = 0; i < dropCls.size(); i++)
    if (dropCls[i].cr != CRef_Undef && ca[dropCls[i].cr].mark() == 1) dropCls[i].cr = CRef_Undef;
  std::sort(dropCls.begin(), dropCls.end(), dropByCr);
  dropInit();
}

void Solver::dropInit() {
  const size_t n = encCons.size();
  conUses.assign(n, 0);
  conGuardUses.assign(n, 0);
  conStamp.assign(n, 0);
  conGuardStamp.assign(n, 0);
  conUses0.assign(n, 0);
  conGuardUses0.assign(n, 0);
  conDroppedAt.assign(n, -1);
  conCallStamp.assign(2 * n, 0);
  conForced.assign(n, 0);
  conForced0.assign(n, 0);
  forcedAll0 = forcedAll;
  forcedOurs0 = forcedOurs;
  dropBase = dropClock();  // the clock counts the search's ticks
  dropNext = (uint64_t)dropFirst;
  visAll0 = visAll;
  visOurs0 = visOurs;
  ev0 = conflicts;
  evOurs0 = evOurs;
  evGuard0 = evGuard;
  std::string c;
  dropCounters(c);
  size_t alive = 0;  // 26 Nov: our clauses still in the solver when the search starts
  for (size_t i = 0; i < dropCls.size(); i++)
    if (dropCls[i].cr != CRef_Undef) alive++;
  printf("c acdc-drop-start {\"constraints\": %zu, \"clauses\": %zu, \"clauses_alive\": %zu, \"first\": %" PRId64
         ", \"ratio\": %.3f, \"cum\": %s}\n",
         encCons.size(), dropCls.size(), alive, dropFirst, dropRatio, c.c_str());
  fflush(stdout);
}

// The running totals since the process started (the start line gives them at the search's start), and the
// state: the bounds' terms as MaxCDCL prints them in its o and LB lines, and the memory.
void Solver::dropCounters(std::string& out) {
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
  char buf[2048];
  snprintf(buf, sizeof(buf),
           "{\"cpu\": %.2f, \"conflicts\": %" PRIu64 ", \"decisions\": %" PRIu64 ", \"restarts\": %" PRIu64
           ", \"propagations\": %" PRIu64 ", \"lk_calls\": %" PRIu64 ", \"lk_success\": %" PRIu64
           ", \"lk_props\": %" PRIu64 ", \"ticks\": %" PRIu64 ", \"lk_ticks\": %" PRIu64 ", \"s_ticks\": %" PRIu64
           ", \"reads\": %" PRIu64 ", \"our_reads\": %" PRIu64 ", \"forced\": %" PRIu64 ", \"forced_ours\": %" PRIu64
           ", \"conflicts_ours\": %" PRIu64 ", \"conflicts_guard\": %" PRIu64 ", \"kind_p\": %" PRIu64
           ", \"kind_s\": %" PRIu64 ", \"kind_l\": %" PRIu64 ", \"sum_level\": %" PRIu64 ", \"analyses\": %" PRIu64
           ", \"sum_lbd\": %" PRIu64 ", \"sum_bt\": %" PRIu64 ", \"solutions\": %" PRIu64 ", \"lbs\": %" PRIu64
           ", \"feasible\": %d, \"ub\": %" PRId64 ", \"solution_cost\": %" PRId64 ", \"fixed_cost\": %" PRId64
           ", \"derived_cost\": %" PRId64 ", \"comp_pairs\": %d, \"rss_mib\": %.1f, \"heap_mib\": %.1f"
           ", \"peak_mib\": %.1f}",
           cpuTime(), conflicts, decisions, starts, propagations, LOOKAHEAD, nbLKsuccess, lk_propagations, ticks,
           lk_ticks, s_ticks, visAll, visOurs, forcedAll, forcedOurs, evOurs, evGuard, dropKindP, dropKindS, dropKindL,
           dropSumLevel, dropAnalyses, dropSumLbd, dropSumBt, dropSolutions, dropLbs, (int)feasible, UB, solutionCost,
           fixedCostBySearch, derivedCost, nbCompSoftLitPairs, rss, heap, peak);
  out = buf;
}

// Each conflict counts once for the run's shares and once per constraint, however many of its clauses
// take part.
void Solver::dropUse(int og, uint64_t ev) {
  if (lastOursEv != ev) {
    lastOursEv = ev;
    evOurs++;
  }
  if (og < 0) return;  // a clause several constraints share
  const bool guard = (og & 1) != 0;
  const size_t k = (size_t)(og >> 1);
  if (guard && lastGuardEv != ev) {
    lastGuardEv = ev;
    evGuard++;
  }
  if (k >= conUses.size()) return;
  if (conStamp[k] != ev) {
    conStamp[k] = ev;
    conUses[k]++;
  }
  if (guard && conGuardStamp[k] != ev) {
    conGuardStamp[k] = ev;
    conGuardUses[k]++;
  }
}

// The search counts a conflict: it is the current event, and the contradictions of the lookahead call
// that found it, if the lookahead's bound did, belong to it.
void Solver::dropEvent(char kind) {
  dropEv = conflicts;
  dropInEv = true;
  if (kind == 'p')
    dropKindP++;
  else if (kind == 's')
    dropKindS++;
  else
    dropKindL++;
  dropSumLevel += (uint64_t)decisionLevel();
  for (size_t i = 0; i < dropPending.size(); i++) dropUse(dropPending[i], dropEv);
  dropPending.clear();
}

// The check: the shares over the window since the last check that decided, and the rule's decision,
// recorded but not applied: all constraints when both their share of the conflicts and their share of the
// forced original literals are below their share of the clause reads divided by the ratio; otherwise each
// constraint that neither took part in a conflict nor forced an original literal in the window. The two
// tests alone are recorded too (all_conflicts, all_props), and the constraints without a conflict.
void Solver::dropCheck() {
  dropChecks++;
  const uint64_t wVis = visAll - visAll0, wOurs = visOurs - visOurs0;
  const uint64_t wEv = conflicts - ev0, wEvO = evOurs - evOurs0, wEvG = evGuard - evGuard0;
  const uint64_t wF = forcedAll - forcedAll0, wFO = forcedOurs - forcedOurs0;
  const double cost = wVis ? (double)wOurs / (double)wVis : 0.0;
  const double use = wEv ? (double)wEvO / (double)wEv : 0.0;
  const double useG = wEv ? (double)wEvG / (double)wEv : 0.0;
  const double prop = wF ? (double)wFO / (double)wF : 0.0;
  const bool decide = wEv >= dropMinEvents;
  const bool allC = decide && use < cost / dropRatio;
  const bool allP = decide && prop < cost / dropRatio;
  const bool allT = allC && allP;
  std::vector<char> present(encCons.size(), 0);  // the constraints with a clause still in the solver
  for (size_t i = 0; i < dropCls.size(); i++) {
    const DropCl& d = dropCls[i];
    if (d.og >= 0 && d.cr != CRef_Undef && ca[d.cr].mark() != 1 && (size_t)(d.og >> 1) < present.size())
      present[d.og >> 1] = 1;
  }
  int nPresent = 0, alive = 0, unused = 0, unusedC = 0, droppedNow = 0, droppedAll = 0;
  for (size_t k = 0; k < present.size(); k++) {
    if (!present[k]) continue;
    nPresent++;
    if (conDroppedAt[k] >= 0) continue;
    alive++;
    if (conUses[k] == conUses0[k]) unusedC++;
    if (conUses[k] == conUses0[k] && conForced[k] == conForced0[k]) unused++;
  }
  if (decide && dropAllAt < 0) {
    for (size_t k = 0; k < present.size(); k++) {
      if (!present[k] || conDroppedAt[k] >= 0) continue;
      if (allT || (conUses[k] == conUses0[k] && conForced[k] == conForced0[k])) {
        conDroppedAt[k] = dropChecks;
        droppedNow++;
      }
    }
    if (allT) dropAllAt = dropChecks;
  }
  for (size_t k = 0; k < present.size(); k++)
    if (present[k] && conDroppedAt[k] >= 0) droppedAll++;
  std::string cumText;
  dropCounters(cumText);
  printf("c acdc-drop {\"check\": %d, \"cpu\": %.2f, \"conflicts\": %" PRIu64 ", \"clock\": %" PRIu64
         ", \"window_reads\": %" PRIu64 ", \"window_conflicts\": %" PRIu64 ", \"window_forced\": %" PRIu64
         ", \"cost_share\": %.4f, \"conflict_share\": %.4f, \"prop_share\": %.4f, \"conflict_share_guard\": %.4f"
         ", \"all\": %d, \"all_conflicts\": %d, \"all_props\": %d, \"decided\": %d, \"present\": %d"
         ", \"alive\": %d, \"unused\": %d, \"unused_conflicts\": %d, \"dropped_now\": %d, \"dropped\": %d"
         ", \"all_at\": %d, \"cum\": %s}\n",
         dropChecks, cpuTime(), conflicts, dropClock() - dropBase, wVis, wEv, wF, cost, use, prop, useG, (int)allT,
         (int)allC, (int)allP, (int)decide, nPresent, alive, unused, unusedC, droppedNow, droppedAll, dropAllAt,
         cumText.c_str());
  fflush(stdout);
  if (decide) {  // the next window starts here; without enough conflicts this one goes on
    visAll0 = visAll;
    visOurs0 = visOurs;
    ev0 = conflicts;
    evOurs0 = evOurs;
    evGuard0 = evGuard;
    conUses0 = conUses;
    conGuardUses0 = conGuardUses;
    forcedAll0 = forcedAll;
    forcedOurs0 = forcedOurs;
    conForced0 = conForced;
  }
  while (dropNext <= dropClock() - dropBase) dropNext *= 2;
}

void Solver::dropPrintEnd() {
  std::string cumText;
  dropCounters(cumText);
  int dropped = 0;
  for (size_t k = 0; k < conDroppedAt.size(); k++)
    if (conDroppedAt[k] >= 0) dropped++;
  printf("c acdc-drop-end {\"checks\": %d, \"all_at\": %d, \"dropped\": %d, \"constraints\": %zu, \"clauses\": %zu"
         ", \"clock\": %" PRIu64 ", \"reads\": %" PRIu64 ", \"our_reads\": %" PRIu64 ", \"conflicts\": %" PRIu64
         ", \"conflicts_ours\": %" PRIu64 ", \"conflicts_guard\": %" PRIu64 ", \"forced\": %" PRIu64
         ", \"forced_ours\": %" PRIu64 ", \"first\": %" PRId64 ", \"ratio\": %.3f, \"cum\": %s}\n",
         dropChecks, dropAllAt, dropped, encCons.size(), dropCls.size(), dropClock() - dropBase, visAll, visOurs,
         conflicts, evOurs, evGuard, forcedAll, forcedOurs, dropFirst, dropRatio, cumText.c_str());
  fflush(stdout);
}

void Solver::useWrite() {
  FILE* f = fopen(useCountPath.c_str(), "w");
  if (f == NULL) {
    printf("c acdc-use: cannot write %s\n", useCountPath.c_str());
    return;
  }
  // "conflicts 0" and the "# L" line: the L lines, the per-conflict counts of true literals,
  // were written with the native constraints only (removed in C21); kept so that the format of
  // the file and of the stdout line is unchanged.
  fprintf(f, "# acdc-use 1 (MaxACDC, C15 step 1)\n");
  fprintf(f, "# vars %d conflicts 0 calls %" PRIu64 " cuts %" PRIu64 " clauses %zu\n", nbOrignalVars, useCalls,
          useCuts, useClauses.size());
  fprintf(f,
          "# C id pref bound terms root_size end_size removed ms lk_forced lk_core1 lk_core2 lk_cut "
          "lk_aux ms_forced ms_aux | the clause as written\n");
  fprintf(f, "# L literal conflicts_true\n");
  // C20 (16 Nov): the constraints of -acdc-encode; pref 0 marks a clause several constraints share
  fprintf(f, "# formula hard %" PRIu64 " soft %" PRIu64 " aux_first %d aux %zu search_conflicts %" PRIu64 "\n",
          encFormulaHard, encFormulaSoft, (int)encAuxLo + 1, encAuxNeg.size(), conflicts);
  fprintf(f, "# K index pref bound terms weight form escapes (form: -1 one clause, 0 plain, 1 sequential, "
             "2 totalizer; bound and weight after dividing by the gcd of the weights)\n");
  fprintf(f, "# N: the same for a non-strict constraint of -acdc-nonstrict (C33); pref is its literal, -l_v\n");
  for (size_t k = 0; k < encCons.size(); k++) {
    const EncCon& e = encCons[k];
    fprintf(f, "%c %zu %d %d %d %d %d %d\n", e.ns ? 'N' : 'K', k, useDimacs(e.pref), e.bound, e.nTerms, e.weight,
            e.form, e.nEsc);
  }
  for (size_t i = 0; i < useClauses.size(); i++) {
    const UseClause& u = useClauses[i];
    char removed = u.removedAt;
    int endSize = 0;
    if (u.cr != CRef_Undef) {
      if (ca[u.cr].mark() == 1)
        removed = 's';
      else
        endSize = ca[u.cr].size();
    }
    fprintf(f, "C %zu %d %d %d %d %d %c", i, useDimacs(u.pref), u.bound, u.nTerms, u.rootSize, endSize, removed);
    for (int k = 0; k < USE_KINDS; k++) fprintf(f, " %" PRIu64, u.cnt[k]);
    fprintf(f, " |");
    for (size_t j = 0; j < u.lits.size(); j++) fprintf(f, " %d", useDimacs(u.lits[j]));
    fprintf(f, "\n");
  }
  fclose(f);
  printf("c acdc-use {\"clauses\": %zu, \"conflicts\": 0, \"calls\": %" PRIu64 ", \"cuts\": %" PRIu64 "}\n",
         useClauses.size(), useCalls, useCuts);
  fflush(stdout);
}

// C20 (17 Nov): -acdc-conflict-trail. One line per conflict of the search: the conflict's number, its
// kind (p: a clause false under propagation, s: the soft-conflict flag, l: the lookahead's bound), the
// upper bound and the decision level at that moment, and the value of each original variable (1, 0,
// or . for unassigned). tools/analysis/c20_trail.py checks the lines against the constraints.
void Solver::trailWrite(char kind) {
  static std::string vals;
  vals.resize(nbOrignalVars);
  for (Var v = 0; v < nbOrignalVars; v++) {
    lbool x = value(v);
    vals[v] = x == l_True ? '1' : (x == l_False ? '0' : '.');
  }
  fprintf(trailOut, "%" PRIu64 " %c %" PRId64 " %d %s\n", conflicts, kind, UB, decisionLevel(), vals.c_str());
}

// ---------------------------------------------------------------------------------------------------------------------
// C53, step 1 (27 Nov; notes/c53_design.md; the user: "yes"): the preprocessing's steps. Each step records a snapshot
// before and after it: the CPU time, MaxCDCL's work counters (propagation, simplification and lookahead ticks,
// propagations) and the formula (the original clauses attached and their literals, counted over `clauses`; the
// variables, those fixed at level 0, those MaxCDCL's elimination took, the soft clauses or soft literals, the derived
// cost). The counting is left out of the steps' CPU time and summed in prepOverhead. Only reads.

Solver::PrepSnap Solver::prepSnap() {
  PrepSnap s;
  for (int i = 0; i < clauses.size(); i++) {
    const CRef cr = clauses[i];
    if (removed(cr)) continue;
    const Clause& c = ca[cr];
    if (c.learnt()) continue;
    s.clauses++;
    s.lits += (uint64_t)c.size();
  }
  s.ticks = ticks;
  s.sTicks = s_ticks;
  s.lkTicks = lk_ticks;
  s.props = propagations;
  s.sProps = s_propagations;
  s.vars = nVars();
  s.fixed = trail.size();
  s.elim = eliminatedVars.size();
  s.soft = prepSoftMade ? allSoftLits.size() : softClauses.size();
  s.derived = prepSoftMade ? derivedCost : 0;  // set by MaxCDCL only once the soft literals exist
  s.equiv = equivLits.size();
  return s;
}

void Solver::prepBegin(const char* name) {
  const double t0 = cpuTime();
  PrepStep st;
  st.name = name;
  st.a = prepSnap();
  st.a.cpu = cpuTime();  // the step starts after the counting
  prepOverhead += st.a.cpu - t0;
  prepSteps.push_back(st);
}

void Solver::prepEnd() {
  if (prepSteps.empty()) return;
  const double t1 = cpuTime();  // the step ends before the counting
  PrepSnap s = prepSnap();
  s.cpu = t1;
  prepOverhead += cpuTime() - t1;
  prepSteps.back().b = s;
}

void Solver::prepPrint() {
  std::string out = "c prep {\"steps\": [";
  char buf[1024];
  for (size_t k = 0; k < prepSteps.size(); k++) {
    const PrepStep& st = prepSteps[k];
    const PrepSnap &a = st.a, &b = st.b;
    snprintf(buf, sizeof buf,
             "%s{\"step\": \"%s\", \"cpu\": %.3f, \"ticks\": %" PRIu64 ", \"s_ticks\": %" PRIu64 ", \"lk_ticks\": %" PRIu64
             ", \"props\": %" PRIu64 ", \"s_props\": %" PRIu64 ", \"clauses\": [%" PRId64 ", %" PRId64 "], \"lits\": [%" PRIu64
             ", %" PRIu64 "], \"vars\": [%" PRId64 ", %" PRId64 "], \"fixed\": [%" PRId64 ", %" PRId64 "], \"elim\": [%" PRId64
             ", %" PRId64 "], \"soft\": [%" PRId64 ", %" PRId64 "], \"derived\": [%" PRId64 ", %" PRId64 "], \"equiv\": [%" PRId64
             ", %" PRId64 "]}",
             k ? ", " : "", st.name.c_str(), b.cpu - a.cpu, b.ticks - a.ticks, b.sTicks - a.sTicks, b.lkTicks - a.lkTicks,
             b.props - a.props, b.sProps - a.sProps, a.clauses, b.clauses, a.lits, b.lits, a.vars, b.vars, a.fixed, b.fixed,
             a.elim, b.elim, a.soft, b.soft, a.derived, b.derived, a.equiv, b.equiv);
    out += buf;
  }
  snprintf(buf, sizeof buf, "], \"loop\": %d, \"rounds\": %d, \"elim_sweeps\": %" PRIu64 ", \"elim_full\": %" PRIu64
           ", \"clauses_when\": %d"
           ", \"enc_runs\": %" PRIu64 ", \"overhead\": %.3f, \"total\": %.3f}", (int)prepLoop, prepRounds,
           prepElimSweeps, prepElimFull, prepLoop && encOn ? prepClauses : -1, prepEncRuns, prepOverhead, cpuTime());
  out += buf;
  printf("%s\n", out.c_str());
  fflush(stdout);
}

// C53, step 2b (27 Nov): the loop's change test. Two formulas count as the same when they have the same number of
// variables fixed and eliminated, the same number of equivalences recorded, the same number of original clauses and
// the same hash of them. The hash does not depend on the order of the clauses nor on the order of the literals in a
// clause, and it changes when any clause changes (up to collisions of 64-bit hashes). No amount matters: any
// difference is a change. Its CPU time belongs to the loop's steps.
static inline uint64_t prepMix(uint64_t x) {  // splitmix64's finalizer
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

Solver::PrepFp Solver::prepFingerprint() {
  PrepFp f;
  f.fixed = trail.size();
  f.elim = eliminatedVars.size();
  f.equiv = equivLits.size();
  for (int i = 0; i < clauses.size(); i++) {
    const CRef cr = clauses[i];
    if (removed(cr)) continue;
    const Clause& c = ca[cr];
    if (c.learnt()) continue;
    uint64_t h = (uint64_t)c.size();
    for (int k = 0; k < c.size(); k++) h += prepMix((uint64_t)toInt(c[k]));
    f.clauses++;
    f.hash += prepMix(h);
  }
  return f;
}

// C53, step 2b (27 Nov; the user: "We should stop the simplification loop only if all possible procedures don't
// yield anything. Even a single eliminated clause or a variable might trigger a cascade ... progress is any change on
// the formula that is allowed under the rules, no counting literals or clauses, just a change in the formula"): with
// -acdc-preprocess MaxCDCL's simplifications run in rounds until a whole round changes nothing. A round: the
// elimination (eliminate(): MaxCDCL's backward subsumption and equivalent literals, then its elimination rounds, swept
// again as long as a sweep changes the formula), then the shortening of the original clauses
// (simplifyOriginalClauses). By default a procedure runs only when the formula differs from what its own last run
// left. With -acdc-prep-audit, a full round checks that stopping decision. Each run is a step of `c prep` (r<round>_elimination,
// r<round>_vivification). The shortening's first run is MaxCDCL's own, before the incompatible soft literals;
// prepFpViv is what it left.
bool Solver::prepFixpoint() {
  // C53, step 2c: called again after our clauses come in (-acdc-prep-clauses 1 and 2); the rounds go on counting, and
  // the elimination runs at least once in each call
  PrepFp fpElim;
  bool elimRan = false;
  bool audit = false;
  // The only formula changes in this loop happen in the four procedures below. Each one updates f; carry its
  // value into the next round. A second invocation after releasing clauses gets a fresh initial fingerprint.
  PrepFp f = prepFingerprint();
  for (;;) {
    prepRounds++;
    bool elimChanged = false, vivChanged = false, encChanged = false, probeChanged = false;
    if ((audit || !elimRan || !(f == fpElim)) && !((prepPlain & 1) && prepElimDone)) {
      prepBegin(("r" + std::to_string(prepRounds) + "_elimination").c_str());
      if (prepPlain & 1) {  // MaxCDCL's elimination, once (its sweep and budgets: the loop's rules are off for it)
        prepLoop = false;
        const bool ok1 = eliminate();
        prepLoop = true;
        prepElimDone = true;
        if (!ok1) return false;
      } else if (!eliminate())
        return false;
      fpElim = prepFingerprint();
      prepEnd();
      elimRan = true;
      elimChanged = !(fpElim == f);
      f = fpElim;
    }
    if (!(prepPlain & 2) && (audit || !(f == prepFpViv))) {
      prepBegin(("r" + std::to_string(prepRounds) + "_vivification").c_str());
      if (!simplifyOriginalClauses()) return false;
      prepFpViv = prepFingerprint();
      prepEnd();
      vivChanged = !(prepFpViv == f);
      f = prepFpViv;
    }
    // C53, step 2c: our encoder, its units only, on the formula read back as the problem MaxCDCL's search solves
    if (encOn && !encDormant() && !(prepPlain & 4) && (audit || !(f == prepFpEnc))) {
      prepBegin(("r" + std::to_string(prepRounds) + "_encoder").c_str());
      const bool after0 = encAfter;
      encAfter = true;
      encUnitsOnly = true;
      encReadInstance();
      const bool consistent = encInit();
      encUnitsOnly = false;
      encAfter = after0;
      if (!consistent) return false;
      prepEncRuns++;
      prepFpEnc = prepFingerprint();
      prepEnd();
      encChanged = !(prepFpEnc == f);
      f = prepFpEnc;
    }
    // C53, step 2c: MaxCDCL's probing (failedLiteralDetection: failed literals, literals implied both ways, equivalent
    // literals, which the next elimination substitutes), one complete pass per run
    if (!(prepPlain & 8) && (audit || !(f == prepFpProbe))) {
      prepBegin(("r" + std::to_string(prepRounds) + "_probing").c_str());
      // the decision heaps hold every free decision variable, so that the pass probes them all (MaxCDCL builds them
      // when its search starts, rebuildOrderHeap, and builds them again then)
      rebuildOrderHeap();
      if (!failedLiteralDetection()) return false;
      prepFpProbe = prepFingerprint();
      prepEnd();
      probeChanged = !(prepFpProbe == f);
      f = prepFpProbe;
    }
    const bool changed = elimChanged || vivChanged || encChanged || probeChanged;
    if (audit) {
      printf("c prep-audit {\"round\": %d, \"changed\": %d, \"elimination\": %d, \"vivification\": %d, "
             "\"encoder\": %d, \"probing\": %d}\n", prepRounds, changed, elimChanged, vivChanged, encChanged, probeChanged);
      fflush(stdout);
    }
    if (!changed && (!prepAudit || audit)) break;
    // An ordinary unchanged round requests confirmation. A productive audit resumes normal scheduling, so all
    // downstream reductions are applied and the next stopping decision is checked again.
    audit = !changed;
    if (prepRounds >= 100000) {  // a guard against a defect only: every change removes a variable or a literal
      printf("c prep-loop stopped after %d rounds (a defect: the rounds should end by themselves)\n", prepRounds);
      break;
    }
  }
  return true;
}
