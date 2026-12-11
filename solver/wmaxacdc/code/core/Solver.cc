/***************************************************************************************[Solver.cc]
 MiniSat -- Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
 Copyright (c) 2007-2010, Niklas Sorensson

Chanseok Oh's MiniSat Patch Series -- Copyright (c) 2015, Chanseok Oh

Maple_LCM, Based on MapleCOMSPS_DRUP --Copyright (c) 2017, Mao Luo, Chu-Min LI,
Fan Xiao: implementing a learnt clause minimisation approach Reference: M. Luo,
C.-M. Li, F. Xiao, F. Manya, and Z. L. , “An effective learnt clause
minimization approach for cdcl sat solvers,” in IJCAI-2017, 2017, pp.703-711.

Maple_CM, Based on Maple_LCM --Copyright (c) 2018, Chu-Min LI, Mao Luo, Fan
Xiao: implementing a clause minimisation approach.


Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
**************************************************************************************************/

// Based on newMaxMaple_CM+distACT1W5lastPointAllLRB+

// Based on MaxCDCL3+coreRedctnBis+lookhead+clsRedtn+

// Based on MaxCDCL4+lastConfl+auxiHeap+adaptRL+

// Based on MaxCDCL5+softLits+binS+keepsuc+clsRdn-+-, exploiting conflicting
// soft literals when two soft literals l1 and l2 are conflicting, i.e., they
// cannot be satisfied at the same time without violating a hard clause, then
// they can be combined into one soft clause. See Li & Quan AAAI2010 for
// different encodings of MaxClique into patial MaxSAT

// Based on newMaxCDCL8+lkUB+lastConfl-+initConfls, treat specially the soft
// lits involved in disjoint inconsistent sets

// Based on newMaxCDCL11+sUB2times+harden4, create new variables to shorten
// clauses when hardening

// Based on MaxCDCL12bis+act+gc20, detect initial conflicts (different but noy
// necessarily disjoint) and create initial clauses to represent them

// Based on MaxCDCL15UB+saveDynVars-+shortenCls+coretier2+hard+lim4

// Based on newMaxCDCL16+ub+reset+partitnMin2

// Based on MaxCDCL20+lb3

// Based on MaxCDCL21-localrdtn+hardenbis

// Based on newMaxCDCL22+core5+s+purharden3+allUIP+LRBlastL

// Based on newMaxCDCL23+minLBD+core5+hardenEnable2

// Based on MaxCDCL27+quasiConfl

// Based on MaxCDCL30-dist+cardinality+hardC

// Based on newMaxCDCL31bis++dynvarDec+alt+isetCls

// Based on newMaxCDCL32+isetscls-+cls--+hconfl3+allAct

// Based on newMaxCDCL33+unitIset2+nk10k+flyRdtn

// Based on MaxCDCL35+impGbaselineBis++--isetcls+mto+

// Based on new5MaxCDCL37+uip2+isetclsbis+inv+coef2

// Based on MaxCDCL1.0+quasi-+prepro+bin2++fl+vsids01+binRes+

// Based on WMaxCDCL1.7-maxhs-satlike-reuseDyn-fromScratch-noRename+eq

#define _CRT_SECURE_NO_DEPRECATE

#ifdef _MSC_VER
// #include <io.h>
// #include <process.h>
#else
#include <unistd.h>
#endif

#ifdef _MSC_VER
#include <windows.h>

#include <thread>

#define _MSC_VER_Sleep
#endif

#include <math.h>
#include <signal.h>

#include <algorithm>  // WMaxACDC (C46, step 2): std::sort, std::min, std::max in findAMOs
#include <limits>

#include "PrintFlags.h"
#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/Logger.h"
#ifdef FLAG_USE_SCIP
#include "scipmaxsat/scip_solver.h"
#endif
#include "utils/System.h"

using namespace Minisat;

#ifdef BIN_DRUP
int Solver::buf_len = 0;
unsigned char Solver::drup_buf[2 * 1024 * 1024];
unsigned char* Solver::buf_ptr = drup_buf;
#endif

//=================================================================================================
// Options:

static const char* _cat = "CORE";

static DoubleOption opt_step_size(_cat, "step-size", "Initial step size", 0.40,
                                  DoubleRange(0, false, 1, false));
static DoubleOption opt_step_size_dec(_cat, "step-size-dec",
                                      "Step size decrement", 0.000001,
                                      DoubleRange(0, false, 1, false));
static DoubleOption opt_min_step_size(_cat, "min-step-size",
                                      "Minimal step size", 0.06,
                                      DoubleRange(0, false, 1, false));
static DoubleOption opt_var_decay(_cat, "var-decay",
                                  "The variable activity decay factor", 0.80,
                                  DoubleRange(0, false, 1, false));
static DoubleOption opt_clause_decay(_cat, "cla-decay",
                                     "The clause activity decay factor", 0.999,
                                     DoubleRange(0, false, 1, false));
static DoubleOption opt_random_var_freq(
    _cat, "rnd-freq",
    "The frequency with which the decision heuristic tries to choose a random "
    "variable",
    0, DoubleRange(0, true, 1, true));
static DoubleOption opt_random_seed(_cat, "rnd-seed",
                                    "Used by the random variable selection",
                                    91648253,
                                    DoubleRange(0, false, HUGE_VAL, false));
static IntOption opt_ccmin_mode(
    _cat, "ccmin-mode",
    "Controls conflict clause minimization (0=none, 1=basic, 2=deep)", 2,
    IntRange(0, 2));
static IntOption opt_phase_saving(
    _cat, "phase-saving",
    "Controls the level of phase saving (0=none, 1=limited, 2=full)", 2,
    IntRange(0, 2));
static BoolOption opt_rnd_init_act(_cat, "rnd-init",
                                   "Randomize the initial activity", false);
static IntOption opt_restart_first(_cat, "rfirst", "The base restart interval",
                                   100, IntRange(1, INT32_MAX));
static DoubleOption opt_restart_inc(_cat, "rinc",
                                    "Restart interval increase factor", 2,
                                    DoubleRange(1, false, HUGE_VAL, false));
static DoubleOption opt_garbage_frac(_cat, "gc-frac",
                                     "The fraction of wasted memory allowed "
                                     "before a garbage collection is triggered",
                                     0.40,
                                     DoubleRange(0, false, HUGE_VAL, false));

//=================================================================================================
// Constructor/Destructor:

Solver::Solver()
    : drup_file(NULL),
      verbosity(0),
      step_size(opt_step_size),
      step_size_dec(opt_step_size_dec),
      min_step_size(opt_min_step_size),
      timer(5000),
      var_decay(opt_var_decay),
      clause_decay(opt_clause_decay),
      random_var_freq(opt_random_var_freq),
      random_seed(opt_random_seed),
      VSIDS(false),
      ccmin_mode(opt_ccmin_mode),
      phase_saving(opt_phase_saving),
      rnd_pol(false),
      rnd_init_act(opt_rnd_init_act),
      garbage_frac(opt_garbage_frac),
      restart_first(opt_restart_first),
      restart_inc(opt_restart_inc),
      learntsize_factor((double)1 / (double)3),
      learntsize_inc(1.1),
      learntsize_adjust_start_confl(100),
      learntsize_adjust_inc(1.5),
      solves(0),
      starts(0),
      decisions(0),
      rnd_decisions(0),
      propagations(0),
      conflicts(0),
      conflicts_VSIDS(0),
      dec_vars(0),
      clauses_literals(0),
      learnts_literals(0),
      max_literals(0),
      tot_literals(0),
      ok(true),
      cla_inc(1),
      var_inc(1),
      watches_bin(WatcherDeleted(ca)),
      watches(WatcherDeleted(ca)),
      qhead(0),
      simpDB_assigns(-1),
      simpDB_props(0),
      order_heap_CHB(VarOrderLt(activity_CHB)),
      order_heap_VSIDS(VarOrderLt(activity_VSIDS)),
      progress_estimate(0),
      remove_satisfied(false),
      core_lbd_cut(5),
      global_lbd_sum(0),
      lbd_queue(50),
      next_T2_reduce(10000),
      next_L_reduce(15000),
      counter(0),
      conflict_budget(-1),
      propagation_budget(-1),
      asynch_interrupt(false),
      nbSimplifyAll(0),
      s_propagations(0),
      nbGrbgCllct(0),
      curSimplify(1),
      nbconfbeforesimplify(1000),
      incSimplify(1000),
      var_iLevel_inc(1),
      my_var_decay(0.6),
      softConflicts(0),
      softLiterals(0),
      softConflictFlag(false),
      totalWeight(0),
      nbClauseReduce(0),
      lookaheadConflictCost(0),
      nonInferenceCost(0),
      updateCost(0),
      lastConflLits(VarOrderWeightDec(weights, &acdcLkValidHeap)),
      orderHeapLookahead(VarOrderWeightActivityDec(weights, activityLB, acdcLkValidHeap)),
      tier2_lbd_cut(7),
      coreLimit(50000),
      coreInactiveLimit(100000),
      tier2Limit(7000),
      tier2InactiveLimit(30000),
      quasiSoftConflicts(0),
      fixedByQuasiConfl(0),
      CCPBadded(false),
      GACPBadded(false),
      totalNbConflsL(0),
      savedNbConflsL(0),
      totalNbConflsFailL(0),
      savedNbConflsFailL(0),
      coreConflictIn0(false),
      LOOKAHEAD(0),
      nbLKsuccess(0),
      savedLOOKAHEAD(0),
      savednbLKsuccess(0),
      redoLookahead(false),
      REDO_LOOKAHEAD(0),
      TodoSecondLookahead(false),
      SECOND_LOOKAHEAD_TIME(0),
      LOOKAHEAD_MULTILOCKS(0),
      LOOKAHEAD_MULTILOCKS_SUCCS(0),
      LOOKAHEAD_MULTILOCKS_MULTICORES(0),
      LOOKAHEAD_MULTILOCKS_SKIP(0),
      hardenHeap(VarOrderWeightDec(weights)),
      nbFlyReduced(0),
      pureSoftConfl(0),
      nbFixedByLH(0),
      la_conflicts(0),
      la_softConflicts(0),
      SEED(5),
      SEED_FLAG(5),
      nbEqUse(0),
      solutionCost(0),
      UB(INT64_MAX),
      feasible(false),
      nSoftLits(0),
      countedWeight(0),
      countedWeightRecord(0),
      satisfiedWeightRecord(0),
      totalCost(0),
      satCost(0),
      hardWeight(0),
      derivedEmptyWeight(0),
      feasibleNbEq(0),
      prevEquivLitsNb(0),
      nbSoftEq(0),
      prevNbSoftEq(0),
      sbsmTtlg(0),
      sbsmAbsFail(0),
      allsbsm(0),
      smeq(0),
      s_ticks(0),
      ticks(0),
      lk_ticks(0),
      lk_ticks_unlock(0),
      nbUnitResolv(0),
      nbUnitViviResolv(0),
      shortened(0),
      nbSimplifing(0),
      nbRemovedLits(0),
      nbAllResolvs(0),
      nbLearntResolvs(0),
      nb1stClauseSimpL(0),
      nbSavedResolvL(0),
      sbsmRslv(0),
      delLitRslv(0),
      nbRemovedClausesByElim(0),
      nbSavedResolv(0),
      nb1stClauseSimp(0),
      clause_limit(20),
      grow(0),
      saved_s_up(0),
      elim_heap(ElimLt(curr_activity)),
      occurIn(ClauseDeleted(ca)),
      occurInLocal(ClauseDeleted(ca)) {
  vec<Lit> dummy(1, lit_Undef);
  bwdsub_tmpunit = ca.alloc(dummy);
}

Solver::~Solver() {
  if (drup_file != NULL) fclose(drup_file);
}

// simplify All
//
CRef Solver::simplePropagate(bool useLazy, int* hardEndOut) {
  softConflictFlag = false;
  CRef confl = CRef_Undef;
  int num_props = 0;
  int myTicks = 0;
  if (hardEndOut != nullptr) *hardEndOut = -1;
  watches.cleanAll();
  watches_bin.cleanAll();
  while (true) {
    while (qhead < trail.size()) {
      Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.
      vec<Watcher>& ws = watches[p];
      Watcher *i, *j, *end;
      num_props++;
      // First, Propagate binary clauses
      vec<Watcher>& wbin = watches_bin[p];
      myTicks += wbin.size();

      for (int k = 0; k < wbin.size(); k++) {
        Lit imp = wbin[k].blocker;
        if (value(imp) == l_False) {
          binConfl[0] = ~p;
          binConfl[1] = imp;
          binConflDom = clauseIsDom(wbin[k].cref);
          s_ticks += myTicks;
          return CRef_Bin;
        }
        if (value(imp) == l_Undef) {
          simpleUncheckEnqueue(imp, wbin[k].cref);
        }
      }
      myTicks += ws.size();
      for (i = j = (Watcher*)ws, end = i + ws.size(); i != end;) {
        // Try to avoid inspecting the clause:
        Lit blocker = i->blocker;
        if (value(blocker) == l_True) {
          *j++ = *i++;
          continue;
        }
        // Make sure the false literal is data[1]:
        CRef cr = i->cref;
        Clause& c = ca[cr];
        Lit false_lit = ~p;
        if (c[0] == false_lit) c[0] = c[1], c[1] = false_lit;
        assert(c[1] == false_lit);
        // If 0th watch is true, then clause is already satisfied.
        // However, 0th watch is not the blocker, make it blocker using a new
        // watcher w why not simply do i->blocker=first in this case?
        Lit first = c[0];
        //  Watcher w     = Watcher(cr, first);
        if (first != blocker && value(first) == l_True) {
          i->blocker = first;
          *j++ = *i++;
          continue;
        }
        assert(c.lastPoint() >= 2);
        if (c.lastPoint() > c.size()) c.setLastPoint(2);
        for (int k = c.lastPoint(); k < c.size(); k++) {
          if (value(c[k]) == l_Undef) {
            // watcher i is abandonned using i++, because cr watches now ~c[k]
            // instead of p the blocker is first in the watcher. However, the
            // blocker in the corresponding watcher in ~first is not c[1]
            Watcher w = Watcher(cr, first);
            i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(w);
            myTicks += k - c.lastPoint();
            c.setLastPoint(k + 1);
            goto NextClause;
          } else if (value(c[k]) == l_True) {
            i->blocker = c[k];
            *j++ = *i++;
            c.setLastPoint(k);
            goto NextClause;
          }
        }
        for (int k = 2; k < c.lastPoint(); k++) {
          if (value(c[k]) == l_Undef) {
            // watcher i is abandonned using i++, because cr watches now ~c[k]
            // instead of p the blocker is first in the watcher. However, the
            // blocker in the corresponding watcher in ~first is not c[1]
            Watcher w = Watcher(cr, first);
            i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(w);
            myTicks += k - 2;
            c.setLastPoint(k + 1);
            goto NextClause;
          } else if (value(c[k]) == l_True) {
            i->blocker = c[k];
            *j++ = *i++;
            c.setLastPoint(k);
            goto NextClause;
          }
        }
        // Did not find watch -- clause is unit under assignment:
        i->blocker = first;
        *j++ = *i++;
        if (value(first) == l_False) {
          confl = cr;
          qhead = trail.size();
          // Copy the remaining watches:
          while (i < end) *j++ = *i++;
        } else {
          simpleUncheckEnqueue(first, cr);
        }
      NextClause:;
      }
      ws.shrink(i - j);
    }
    if (hardEndOut != nullptr && *hardEndOut < 0) *hardEndOut = trail.size();
    if (confl != CRef_Undef || !useLazy || !encLazy || lazyCons.empty()) break;
    if (!lazyNeedsSync() && !lazyLkTouched) {
      lazyQhead = trail.size();
      break;
    }
    const int prevTrail = trail.size();
    if (lazyPropagateSimple(nullptr)) {
      confl = CRef_Lazy;
      qhead = trail.size();
      break;
    }
    if (trail.size() == prevTrail) break;
  }
  s_propagations += num_props;
  s_ticks += myTicks;

  if (confl == CRef_Undef && countedWeight >= UB) {
    softConflictFlag = true;
  }

  return confl;
}

CRef Solver::simplePropagateForAMO(vec<Lit>& trueLits, bool useLazy) {
  softConflictFlag = false;
  CRef confl = CRef_Undef;
  int num_props = 0;
  watches.cleanAll();
  watches_bin.cleanAll();
  while (true) {
    while (qhead < trail.size()) {
      Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.
      vec<Watcher>& ws = watches[p];
      Watcher *i, *j, *end;
      num_props++;
      // First, Propagate binary clauses
      vec<Watcher>& wbin = watches_bin[p];

      for (int k = 0; k < wbin.size(); k++) {
        Lit imp = wbin[k].blocker;
        if (value(imp) == l_False) {
          binConfl[0] = ~p;
          binConfl[1] = imp;
          binConflDom = clauseIsDom(wbin[k].cref);
          return CRef_Bin;
        }
        if (value(imp) == l_Undef) {
          simpleUncheckEnqueue(imp, wbin[k].cref);
          if (isSoftLits(imp)) trueLits.push(imp);
        }
      }
      for (i = j = (Watcher*)ws, end = i + ws.size(); i != end;) {
        // Try to avoid inspecting the clause:
        Lit blocker = i->blocker;
        if (value(blocker) == l_True) {
          *j++ = *i++;
          continue;
        }
        // Make sure the false literal is data[1]:
        CRef cr = i->cref;
        Clause& c = ca[cr];
        Lit false_lit = ~p;
        if (c[0] == false_lit) c[0] = c[1], c[1] = false_lit;
        assert(c[1] == false_lit);
        // If 0th watch is true, then clause is already satisfied.
        // However, 0th watch is not the blocker, make it blocker using a new
        // watcher w why not simply do i->blocker=first in this case?
        Lit first = c[0];
        //  Watcher w     = Watcher(cr, first);
        if (first != blocker && value(first) == l_True) {
          i->blocker = first;
          *j++ = *i++;
          continue;
        }
        assert(c.lastPoint() >= 2);
        if (c.lastPoint() > c.size()) c.setLastPoint(2);
        for (int k = c.lastPoint(); k < c.size(); k++) {
          if (value(c[k]) == l_Undef) {
            // watcher i is abandonned using i++, because cr watches now ~c[k]
            // instead of p the blocker is first in the watcher. However, the
            // blocker in the corresponding watcher in ~first is not c[1]
            Watcher w = Watcher(cr, first);
            i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(w);
            c.setLastPoint(k + 1);
            goto NextClause;
          } else if (value(c[k]) == l_True) {
            i->blocker = c[k];
            *j++ = *i++;
            c.setLastPoint(k);
            goto NextClause;
          }
        }
        for (int k = 2; k < c.lastPoint(); k++) {
          if (value(c[k]) == l_Undef) {
            // watcher i is abandonned using i++, because cr watches now ~c[k]
            // instead of p the blocker is first in the watcher. However, the
            // blocker in the corresponding watcher in ~first is not c[1]
            Watcher w = Watcher(cr, first);
            i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(w);
            c.setLastPoint(k + 1);
            goto NextClause;
          } else if (value(c[k]) == l_True) {
            i->blocker = c[k];
            *j++ = *i++;
            c.setLastPoint(k);
            goto NextClause;
          }
        }
        // Did not find watch -- clause is unit under assignment:
        i->blocker = first;
        *j++ = *i++;
        if (value(first) == l_False) {
          confl = cr;
          qhead = trail.size();
          // Copy the remaining watches:
          while (i < end) *j++ = *i++;
        } else {
          simpleUncheckEnqueue(first, cr);
          if (isSoftLits(first)) trueLits.push(first);
        }
      NextClause:;
      }
      ws.shrink(i - j);
    }
    if (confl != CRef_Undef || !useLazy || !encLazy || lazyCons.empty()) break;
    if (!lazyNeedsSync() && !lazyLkTouched) {
      lazyQhead = trail.size();
      break;
    }
    const int prevTrail = trail.size();
    if (lazyPropagateSimple(&trueLits)) {
      confl = CRef_Lazy;
      qhead = trail.size();
      break;
    }
    if (trail.size() == prevTrail) break;
  }
  s_propagations += num_props;

  if (confl == CRef_Undef && countedWeight >= UB) {
    softConflictFlag = true;
  }
  return confl;
}

void Solver::simpleUncheckEnqueue(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var v = var(p);
  assigns[v] =
      lbool(!sign(p));  // this makes a lbool object whose value is sign(p)
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  vardata[var(p)].index = trail.size();
  trail.push_(p);
  if ((uint32_t)toInt(p) < lazyLitFlagsSz && lazyLitFlags[toInt(p)]) lazyLkTouched = true;

  if (isSoftLits(v) &&
      value(softLits[v]) == l_False) {  // a soft clause is falsified
    assert(softLits[v] == ~p);
    falseLits.push(softLits[v]);
    assert(weights[v] >= 0);
    countedWeight += weights[v];
  }
}

void Solver::setTrailRecord() {
  trailRecord = trail.size();
  falseLitsRecord = falseLits.size();
  satisfiedWeightRecord = satisfiedWeight;
  countedWeightRecord = countedWeight;
  lazyLkTouched = false;
  if (encLazyLkProp) lazyClearLkReasons();
}

void Solver::resetTrailRecord() {
  trail.shrink(trail.size() - trailRecord);
  falseLits.shrink(falseLits.size() - falseLitsRecord);
  countedWeight = countedWeightRecord;
  satisfiedWeight = satisfiedWeightRecord;
  if (encLazy && lazyQhead > trailRecord) lazyQhead = trailRecord;
  lazyLkTouched = false;
  if (encLazyLkProp) lazyClearLkReasons();
}

void Solver::cancelUntilTrailRecord() {
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Var x = var(trail[c]);
    assigns[x] = l_Undef;
    nbActiveVars[toInt(trail[c])] = trailRecord;
  }
  qhead = trailRecord;
  resetTrailRecord();
}

void Solver::cancelUntilTrailRecordUnsee() {
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Var x = var(trail[c]);
    assigns[x] = l_Undef;
    seen[x] = 0;
    insertSoftLitOrder(x);
  }
  qhead = trailRecord;
  resetTrailRecord();
}

bool Solver::removed(CRef cr) { return ca[cr].mark() == 1; }

void Solver::simplereduceClause(CRef cr, int pathC, bool domRes) {
  nbFlyReduced++;
  Clause& c = ca[cr];
  assert(value(c[0]) == l_True);
  if (domRes && !c.learnt() && encLazy && encLazySattimePure) return;
  if (feasible || c.learnt()) {
    detachClause(cr, true);
    int max_i = 2;
    // Find the first literal assigned at the next-highest level:
    for (int i = 3; i < c.size(); i++)
      if (level(var(c[i])) >= level(var(c[max_i]))) max_i = i;
    // here c must contain at least 3 literals assigned at level(var(c[1])):
    // c[0], c[1] and c[max_i], otherwise pathC==1, where c[0] is satisfied
    assert(level(var(c[1])) == level(var(c[max_i])));
    // put this literal at index 0:
    c[0] = c[max_i];

    for (int i = max_i + 1; i < c.size(); i++) c[i - 1] = c[i];
    c.shrink(1);
    if (domRes && c.learnt()) c.setDomDerived(true);
    attachClause(cr);
  }
}

void Solver::simpleAnalyze(CRef confl, vec<Lit>& out_learnt, bool True_confl,
                           bool flysbsmrslv, bool* out_dom) {
  int pathC = 0;
  Lit p;  // = lit_Undef;
  int index = trail.size() - 1;
  bool dom = false;
  failedLits.clear();

  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) > 0);
    assert(level(var(binConfl[1])) > 0);
    if (binConflDom) dom = true;
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
  } else {
    if (clauseIsDom(confl)) dom = true;
    Clause& c = ca[confl];  // c can be binary clause
    if (True_confl && c.size() == 2 && value(c[0]) == l_False) {
      assert(value(c[1]) == l_True);
      Lit tmp = c[0];
      c[0] = c[1], c[1] = tmp;
    }
    for (int i = (True_confl ? 1 : 0); i < c.size(); i++)
      if (level(var(c[i])) > 0) {
        seen[var(c[i])] = 1;
        pathC++;
      }
  }
  while (pathC > 0) {
    // Select next clause to look at:
    while (!seen[var(trail[index--])]);
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC == 0 && out_learnt.size() == 0 && confl != CRef_Undef)
      failedLits.push(p);
    if (confl != CRef_Undef) {
      if (clauseIsDom(confl)) dom = true;
      // reason_clause.push(confl);
      Clause& c = ca[confl];
      // Special case for binary clauses
      // The first one has to be SAT
      if (c.size() == 2 && value(c[0]) == l_False) {
        assert(value(c[1]) == l_True);
        Lit tmp = c[0];
        c[0] = c[1], c[1] = tmp;
      }
      int nbSeen = 0;
#ifndef NDEBUG
      int nbNotSeen = 0;
#endif
      int resolventSize = pathC + out_learnt.size();
      // if True_confl==true, then choose p begin with the 1th index of c;
      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];
        Var v = var(q);
        if (level(v) > 0) {
          if (seen[v])
            nbSeen++;
          else {
#ifndef NDEBUG
            nbNotSeen++;
#endif
            seen[v] = 1;
            pathC++;
          }
        }
      }
      assert(resolventSize == pathC + out_learnt.size() - nbNotSeen);
      if (flysbsmrslv && pathC > 1 && p != lit_Undef && nbSeen >= resolventSize)
        simplereduceClause(confl, pathC, dom);
    } else if (confl == CRef_Undef) {
      out_learnt.push(~p);
      seen[var(p)] = 1;
    }
  }
  for (int i = 0; i < out_learnt.size(); i++) seen[var(out_learnt[i])] = 0;
  if (out_dom) *out_dom = dom;
}

void Solver::simpleAnalyzeSoftConflict(vec<Lit>& out_learnt, bool* out_dom) {
  int pathC = 0;
  Lit p;
  CRef confl;
  int index = trail.size() - 1;
  bool dom = false;
  failedLits.clear();

  for (int a = falseLitsRecord; a < falseLits.size(); a++) {
    Var v = var(falseLits[a]);
    if (!seen[v] && level(v) > 0) {
      seen[v] = 1;
      pathC++;
    }
  }
  while (pathC > 0) {
    while (!seen[var(trail[index--])]);
    // if the reason cr from the 0-level assigned var, we must break avoid move
    // forth further; but attention that maybe seen[x]=1 and never be clear.
    // However makes no matter;
    if (trailRecord > index + 1) break;
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC == 0 && out_learnt.size() == 0 && confl != CRef_Undef)
      failedLits.push(p);
    if (confl == CRef_Undef)
      out_learnt.push(~p);
    else {
      if (clauseIsDom(confl)) dom = true;
      // reason_clause.push(confl);
      Clause& c = ca[confl];
      // Special case for binary clauses: the first one has to be SAT
      if (c.size() == 2 && value(c[0]) == l_False) {
        assert(value(c[1]) == l_True);
        Lit tmp = c[0];
        c[0] = c[1], c[1] = tmp;
      }
      for (int j = 1; j < c.size(); j++) {
        Var v = var(c[j]);
        if (!seen[v] && level(v) > 0) {
          seen[v] = 1;
          pathC++;
        }
      }
    }
  }
  if (out_dom) *out_dom = dom;
}

bool Solver::simplifyLearnt(Clause& c, CRef cr, vec<Lit>& lits, bool* out_dom) {
  setTrailRecord();
  failedLits.clear();
  if (out_dom) *out_dom = false;

  bool True_confl = false, sat = false, false_lit = false;
  int i, j;
  CRef confl;
  for (int i = 0; i < c.size(); i++) {
    if (value(c[i]) == l_True) {
      sat = true;
      break;
    } else if (value(c[i]) == l_False) {
      false_lit = true;
    }
  }
  if (sat) {
    removeClause(cr);
    return false;
  } else {
    if (false_lit) {
      int li, lj;
      for (li = lj = 0; li < c.size(); li++) {
        if (value(c[li]) != l_False) {
          c[lj++] = c[li];
        } else
          assert(li > 1);
      }
      detachClause(cr, true);
      c.shrink(li - lj);
      attachClause(cr);
    }
    original_length_record += c.size();

    assert(c.size() > 1);

    Lit implied = lit_Undef;
    lits.clear();
    for (i = 0; i < c.size(); i++) lits.push(c[i]);
    assert(lits.size() == c.size());
    for (i = 0, j = 0; i < lits.size(); i++) {
      if (value(lits[i]) == l_Undef) {
        assert(toInt(var(lits[i])) < nVars());
        simpleUncheckEnqueue(~lits[i]);
        lits[j++] = lits[i];
        confl = simplePropagate();
        if (confl != CRef_Undef || softConflictFlag) {
          break;
        }
      } else {
        if (value(lits[i]) == l_True) {
          lits[j++] = lits[i];
          True_confl = true;
          implied = lits[i];
          confl = reason(var(lits[i]));
          assert(confl != CRef_Undef);
          break;
        }
      }
    }
    if (j < lits.size()) {
      lits.shrink(lits.size() - j);
    }
    assert(lits.size() > 0 && lits.size() == j);

    if (confl != CRef_Undef || True_confl == true || softConflictFlag) {
      simp_learnt_clause.clear();
      //  simp_reason_clause.clear();
      if (softConflictFlag) {
        simpleAnalyzeSoftConflict(simp_learnt_clause, out_dom);
        softConflictFlag = false;
      } else {
        if (True_confl == true) {
          simp_learnt_clause.push(implied);
        }
        simpleAnalyze(confl, simp_learnt_clause, True_confl, true, out_dom);
      }
      assert(simp_learnt_clause.size() <= lits.size());
      cancelUntilTrailRecord();
      if (simp_learnt_clause.size() < lits.size()) {
        for (i = 0; i < simp_learnt_clause.size(); i++) {
          lits[i] = simp_learnt_clause[i];
        }
        lits.shrink(lits.size() - i);
      }
      assert(simp_learnt_clause.size() == lits.size());
    } else
      cancelUntilTrailRecord();

    simplified_length_record += lits.size();
    return true;
  }
}

#define simplifyTicksLimit 1000000000

bool Solver::simplifyLearnt_core() {
#ifdef printVivificationData
  int learnts_core_size_before = learnts_core.size();
#endif
  int nblevels;
  vec<Lit> lits;
  uint64_t saved_s_ticks = s_ticks;
#ifdef printVivificationData
  int nbSimplified = 0, nbSimplifing = 0, nbShortened = 0;
#endif
  int ci, cj;

  for (ci = 0, cj = 0; ci < learnts_core.size(); ci++) {
    CRef cr = learnts_core[ci];
    Clause& c = ca[cr];

    if (removed(cr))
      continue;
    else if ((c.simplified() && !WithNewUB) ||
             (c.learnt() && (c.touched() + coreInactiveLimit < conflicts ||
                             c.activity() == 0)) ||
             s_ticks - saved_s_ticks > simplifyTicksLimit) {
      learnts_core[cj++] = learnts_core[ci];
#ifdef printVivificationData
      nbSimplified++;
#endif
    } else {
#ifdef printVivificationData
      nbSimplifing++;
#endif
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < c.size(); i++) add_oc.push(c[i]);
      }
      bool vivDom = false;
      if (simplifyLearnt(c, cr, lits, &vivDom)) {
        if (drup_file && add_oc.size() != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        if (lits.size() == 1) {
          // int savedFalseLits=falseLits.size();
          //  when unit clause occur, enqueue and propagate
          uncheckedEnqueue(lits[0]);
          for (int i = 0; i < failedLits.size(); i++) {
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          }
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            // ok = false;
            return false;
          }
          // delete the clause memory in logic
          detachClause(cr, true);
          c.mark(1);
          ca.free(cr);
        } else {
          if (c.size() > lits.size()) {
#ifdef printVivificationData
            nbShortened++;
#endif
            detachClause(cr, true);
            for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
            c.shrink(c.size() - lits.size());
            c.calcAbstraction();
            if (vivDom && c.learnt()) c.setDomDerived(true);
            attachClause(cr);

            nblevels = computeLBD(c);
            if (nblevels < c.lbd()) {
              c.set_lbd(nblevels);
            }
          }
          if (c.learnt()) learnts_core[cj++] = learnts_core[ci];
          c.setSimplified(2);
          for (int i = 0; i < failedLits.size(); i++)
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            return false;
          }
        }
      }
    }
  }
  learnts_core.shrink(ci - cj);

#ifdef printVivificationData
  printf(
      "c nbLearnts_core %d / %d, nbSimplified: %d, nbSimplifing: %d, of which "
      "nbShortened: %d\n",
      learnts_core_size_before, learnts_core.size(), nbSimplified, nbSimplifing,
      nbShortened);
#endif

  return true;
}

struct reduceTIER2_lt {
  ClauseAllocator& ca;
  reduceTIER2_lt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) {
    if (ca[x].touched() < ca[y].touched()) return true;
    if (ca[x].touched() > ca[y].touched()) return false;

    if (ca[x].lbd() > ca[y].lbd()) return true;
    if (ca[x].lbd() < ca[y].lbd()) return false;

    // Finally we can use old activity or size, we choose the last one
    return ca[x].size() > ca[y].size();
  }
};

bool Solver::simplifyLearnt_tier2() {
#ifdef printVivificationData
  // int learnts_tier2_size_before = learnts_tier2.size();
#endif

  int nblevels;
  vec<Lit> lits;
  uint64_t saved_s_ticks = s_ticks;
#ifdef printVivificationData
  int nbSimplified = 0, nbSimplifing = 0, nbShortened = 0;
#endif
  int ci, cj;

  for (ci = 0, cj = 0; ci < learnts_tier2.size(); ci++) {
    CRef cr = learnts_tier2[ci];
    Clause& c = ca[cr];

    if (removed(cr) || c.mark() != TIER2)
      continue;
    else if ((c.simplified() && !WithNewUB) || c.activity() == 0 ||
             s_ticks - saved_s_ticks > simplifyTicksLimit) {
      learnts_tier2[cj++] = learnts_tier2[ci];
#ifdef printVivificationData
      nbSimplified++;
#endif
    } else {
#ifdef printVivificationData
      nbSimplifing++;
#endif
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < c.size(); i++) add_oc.push(c[i]);
      }
      bool vivDom = false;
      if (simplifyLearnt(c, cr, lits, &vivDom)) {
        if (drup_file && add_oc.size() != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        if (lits.size() == 1) {
          // when unit clause occur, enqueue and propagate
          uncheckedEnqueue(lits[0]);
          for (int i = 0; i < failedLits.size(); i++) {
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          }
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            // ok = false;
            return false;
          }
          // delete the clause memory in logic
          detachClause(cr, true);
          c.mark(1);
          ca.free(cr);
          // updateIsetLock(savedFalseLits);
        } else {
          if (c.size() > lits.size()) {
#ifdef printVivificationData
            nbShortened++;
#endif
            detachClause(cr, true);
            for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
            c.shrink(c.size() - lits.size());
            if (vivDom && c.learnt()) c.setDomDerived(true);
            attachClause(cr);
            c.calcAbstraction();

            nblevels = computeLBD(c);
            if (nblevels < c.lbd()) {
              c.set_lbd(nblevels);
            }
          }

          if (c.learnt())
            if (c.lbd() <= core_lbd_cut) {
              learnts_core.push(cr);
              c.mark(CORE);
            } else
              learnts_tier2[cj++] = learnts_tier2[ci];
          c.setSimplified(2);
          for (int i = 0; i < failedLits.size(); i++) {
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          }
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            return false;
          }
        }
      }
    }
  }
  learnts_tier2.shrink(ci - cj);

#ifdef printVivificationData
  printf(
      "c nbLearnts_tier2 %d / %d, nbSimplified: %d, nbSimplifing: %d, of which "
      "nbShortened: %d\n",
      learnts_tier2_size_before, learnts_tier2.size(), nbSimplified,
      nbSimplifing, nbShortened);
#endif
  return true;
}

void Solver::cancelUntilTrailRecord1(int hardEnd) {
  if (hardEnd < 0) hardEnd = trail.size();
  counter += 2;
  const uint64_t hardMark = counter - 1;
  for (int c = trailRecord; c < hardEnd; c++) {
    Lit l = trail[c];
    bool pure = true;
    if (c > trailRecord && encLazy && encLazySattimePure) {
      CRef r = reason(var(l));
      if (r == CRef_Lazy) {
        pure = false;
      } else if (r != CRef_Undef) {
        const Clause& rc = ca[r];
        if (rc.domDerived() || rc.acdc()) {
          pure = false;
        } else {
          for (int k = 0; k < rc.size(); k++) {
            Lit q = rc[k];
            if (var(q) != var(l) && level(var(q)) > 0 &&
                seen2[toInt(~q)] != hardMark) {
              pure = false;
              break;
            }
          }
        }
      }
    }
    seen2[toInt(l)] = pure ? hardMark : counter;
  }
  for (int c = hardEnd; c < trail.size(); c++) {
    seen2[toInt(trail[c])] = counter;
  }
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Lit l = trail[c];
    assigns[var(l)] = l_Undef;
    nbActiveVars[toInt(l)] = trailRecord;
  }
  qhead = trailRecord;
  resetTrailRecord();
}

Lit Solver::getRpr(Lit p) {
  while (rpr[toInt(p)] != lit_Undef) {
    p = rpr[toInt(p)];
  }
  assert(rpr[toInt(p)] == lit_Undef);
  return p;
}

void Solver::cancelUntilTrailRecord2(Lit p, int& nbeq, int& nbSoftEq,
                                     int hardEnd) {
  if (hardEnd < 0) hardEnd = trail.size();
  const uint64_t hardMark = counter - 1;
  for (int c = trailRecord; c < hardEnd; c++) {
    Lit l = trail[c];
    assert(!seen[var(l)]);
    bool pure = true;
    if (c > trailRecord && encLazy && encLazySattimePure) {
      CRef r = reason(var(l));
      if (r == CRef_Lazy) {
        pure = false;
      } else if (r != CRef_Undef) {
        const Clause& rc = ca[r];
        if (rc.domDerived() || rc.acdc()) {
          pure = false;
        } else {
          for (int k = 0; k < rc.size(); k++) {
            Lit q = rc[k];
            if (var(q) != var(l) && level(var(q)) > 0 && !seen[var(q)]) {
              pure = false;
              break;
            }
          }
        }
      }
    }
    if (pure) seen[var(l)] = 1;
  }
  impliedLits.clear();
  p = getRpr(p);
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Lit l = trail[c];
    const bool pureNeg = (c < hardEnd) && (seen[var(l)] != 0);
    if (c < hardEnd) seen[var(l)] = 0;
    assigns[var(l)] = l_Undef;
    nbActiveVars[toInt(l)] = trailRecord;
    if (seen2[toInt(l)] >= hardMark)
      impliedLits.push(l);
    else if (pureNeg && seen2[toInt(~l)] == hardMark && !dynVar(var(l)) &&
             !dynVar(var(p))) {
      // p implies ~l and ~p implies l strictly under H (never embed
      // dominance-only equivalences into equivLits)
      Lit q = getRpr(~l);
      if (p != q) {
        assert(rpr[toInt(p)] == lit_Undef && rpr[toInt(q)] == lit_Undef);
        assert(rpr[toInt(~p)] == lit_Undef && rpr[toInt(~q)] == lit_Undef);
        if (isSoftLits(var(p)) && isSoftLits(var(q))) {
          if (weights[var(q)] > weights[var(p)]) {
            Lit r = p;
            p = q;
            q = r;
          }
        } else if (isSoftLits(var(q))) {
          Lit r = p;
          p = q;
          q = r;
        } else if (dynVar(var(p)) && !dynVar(var(q))) {
          Lit r = p;
          p = q;
          q = r;
        }

        rpr[toInt(q)] = p;
        rpr[toInt(~q)] = ~p;
        nbeq++;
        equivLits.push(q);
        if (isSoftLits(var(p)) && isSoftLits(var(q))) nbSoftEq++;
      }
    }
  }
  qhead = trailRecord;
  resetTrailRecord();
}

Lit Solver::simplePickBranchLit() {
  Var next = var_Undef;
  Heap<VarOrderLt>& order_heap = VSIDS ? order_heap_VSIDS : order_heap_CHB;

  while (next == var_Undef || value(next) != l_Undef || !decision[next])
    if (order_heap.empty())
      return lit_Undef;
    else {
      next = order_heap.removeMin();
    }
  return mkLit(next, polarity[next]);
}

void Solver::getUIPs(CRef confl, Lit testedLit, vec<Lit>& uips) {
  int pathC;
  Lit p = lit_Undef;
  int index = trail.size() - 1;

  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) > 0);
    assert(level(var(binConfl[1])) > 0);
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
  } else if (confl == CRef_Lazy) {
    uips.push(testedLit);
    return;
  } else if (confl != CRef_Undef) {
    pathC = 0;
    Clause& c = ca[confl];  // c can be binary clause
    // if (c.size() == 2) // && value(c[0]) == l_False) {
    //   pushTrueLitAt0(c);
    for (int i = 0; i < c.size(); i++)
      if (level(var(c[i])) > 0) {
        seen[var(c[i])] = 1;
        pathC++;
      }
  } else {
    pathC = 0;
    for (int a = falseLitsRecord; a < falseLits.size(); a++) {
      Var v = var(falseLits[a]);
      if (!seen[v] &&
          level(v) > 0) {  // && trailIndex(v)>coreUnlockTime(inCore[v]) ) )) {
        seen[v] = 1;
        pathC++;
      }
    }
  }
  while (p != testedLit) {
    // Select next clause to look at:
    while (!seen[var(trail[index--])]);
    assert(index + 1 >= trailRecord);
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC == 0) uips.push(p);
    if (p == testedLit)
      break;
    else if (confl == CRef_Lazy) {
      for (int k = trailRecord; k < trail.size(); k++) seen[var(trail[k])] = 0;
      uips.clear();
      uips.push(testedLit);
      return;
    } else {
      assert(confl != CRef_Undef);
      Clause& c = ca[confl];
      if (c.size() == 2) fixBinClauseOrder(c);
      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];
        if (!seen[var(q)] && level(var(q)) > 0) {
          seen[var(q)] = 1;
          pathC++;
        }
      }
    }
  }
  assert(pathC == 0 && uips.last() == testedLit);
  // if (uips.size() > 2 && confl == CRef_Undef)
  //   printf("c %d uips in fl by softConfl******\n", uips.size());
}

#define maxNbTestedVars 500

bool Solver::failedLiteralDetection() {
  int maxNoFail = 0, nbeq = 0, myNbSoftEq = 0;
  CRef confl;
  bool res = true;

#ifdef printFailLiteralDetectionData
  int nbFailedLits = 0, nbTested = 0;
  uint64_t saved_s_ticks = s_ticks;
  int initTrail = trail.size(), nbI = 0;
#endif

  const bool useLazyPre = encLazy && encLazyPreProp;
  if (useLazyPre && lazyCheck(false)) return false;
  setTrailRecord();
  while ((maxNoFail <= maxNbTestedVars)) {
    Lit p = simplePickBranchLit();
    if (p == lit_Undef) break;
    if (dynVar(var(p))) {
      testedVars.push(var(p));
      continue;
    }
#ifdef printFailLiteralDetectionData
    nbTested++;
#endif
    simpleUncheckEnqueue(p);
    int hardPosEnd = -1;
    confl = simplePropagate(useLazyPre, &hardPosEnd);
    if (confl != CRef_Undef || softConflictFlag) {
      vec<Lit> uips;
      getUIPs(confl, p, uips);
      maxNoFail = 0;
      cancelUntilTrailRecord();
      softConflictFlag = false;
      for (int i = uips.size() - 1; i >= 0; i--) uncheckedEnqueue(~uips[i]);
      assert(value(p) == l_False);
      assert(decisionLevel() == 0);
      if (propagate() != CRef_Undef || softConflictFlag == true ||
          (useLazyPre && lazyCheck(false))) {
        res = false;
        break;
      }
      setTrailRecord();
#ifdef printFailLiteralDetectionData
      nbFailedLits++;
#endif
    } else {
      cancelUntilTrailRecord1(hardPosEnd);
      simpleUncheckEnqueue(~p);
      int hardNegEnd = -1;
      confl = simplePropagate(useLazyPre, &hardNegEnd);
      if (confl != CRef_Undef || softConflictFlag) {
        vec<Lit> uips;
        getUIPs(confl, ~p, uips);
        maxNoFail = 0;
        cancelUntilTrailRecord();
        softConflictFlag = false;
        for (int i = uips.size() - 1; i >= 0; i--) uncheckedEnqueue(~uips[i]);
        assert(value(p) == l_True);
        if (propagate() != CRef_Undef || softConflictFlag == true ||
            (useLazyPre && lazyCheck(false))) {
          res = false;
          break;
        }
        setTrailRecord();
#ifdef printFailLiteralDetectionData
        nbFailedLits++;
#endif
      } else {
        cancelUntilTrailRecord2(p, nbeq, myNbSoftEq, hardNegEnd);
        if (impliedLits.size() > 0) {
#ifdef printFailLiteralDetectionData
          nbI += impliedLits.size();
#endif
          maxNoFail = 0;
          for (int i = 0; i < impliedLits.size(); i++)
            uncheckedEnqueue(impliedLits[i]);
          if (propagate() != CRef_Undef || softConflictFlag == true ||
              (useLazyPre && lazyCheck(false))) {
            res = false;
            break;
          }
          setTrailRecord();
        } else
          maxNoFail++;
        if (value(p) == l_Undef) testedVars.push(var(p));
      }
    }
  }
  for (int i = 0; i < testedVars.size(); i++)
    if (value(testedVars[i]) == l_Undef) insertVarOrder(testedVars[i]);
  testedVars.clear();

#ifdef printFailLiteralDetectionData
  printf(
      "c FLits %d, nbI %d, fixedByFL %d, ttFixed %d, nbTested: %d, confl "
      "%" PRIu64 ", nbeq %d, nbSoftEq %d, ticks %" PRIu64 "(%" PRIu64 ")\n",
      nbFailedLits, nbI, trail.size() - initTrail, trail.size(), nbTested,
      conflicts, nbeq, myNbSoftEq, s_ticks - saved_s_ticks, s_ticks);
#endif

  feasibleNbEq += nbeq;
  nbSoftEq += myNbSoftEq;

  return res;
}

bool Solver::eliminateEqLit(CRef cr, Var v, Var targetV) {
  Clause& c = ca[cr];
  assert(c.size() > 1);
  assert(decisionLevel() == 0);
  detachClause(cr, true);
  // p1 is the rpr lit of c[i] such that var(c[i])==v; p2 is c[i], rpr of a lit
  // of v
  Lit p1 = lit_Undef, p2 = lit_Undef;
  for (int i = 0; i < c.size(); i++) {
    if (var(c[i]) == v) {
      p1 = getRpr(c[i]);
      if (p2 == lit_Undef) {
        // c[i] such that var(c[i]) is encountered first, replace it with its
        // rpr
        c[i] = p1;
      } else if (p1 == p2) {
        // the rpr of c[i] was already encountered, discard it
        c[i] = c.last();
        c.shrink(1);
        nbEqUse++;
        break;
      } else if (p1 == ~p2) {
        c.mark(1);
        ca.free(cr);
        nbEqUse++;
        return true;
      }
    } else if (var(c[i]) == targetV) {
      p2 = c[i];
      if (p1 == p2) {
        c[i] = c.last();
        c.shrink(1);
        nbEqUse++;
        break;
      } else if (p1 == ~p2) {
        c.mark(1);
        ca.free(cr);
        nbEqUse++;
        return true;
      }
    }
  }
  if (c.size() == 1) {
    printf("c unit clause produced by equLit substitution\n");
    uncheckedEnqueue(c[0]);
    if (propagate() != CRef_Undef || softConflictFlag == true) {
      return false;
    }
    c.mark(1);
    ca.free(cr);
  } else {
    attachClause(cr);
    c.calcAbstraction();
    if (p2 == lit_Undef)  // cr was not in the list of targetV
      occurIn[targetV].push(cr);
  }
  return true;
}

bool Solver::extendEquivLitValue(int debut, bool all) {
  for (int i = equivLits.size() - 1; i >= debut; i--) {
    Lit p = equivLits[i];
    Lit targetP = getRpr(p);
    if (!eliminated[var(targetP)] || all) {
      if (value(targetP) == l_True) {
        assert(eliminated[var(p)] || value(p) != l_False);
        assigns[var(p)] = lbool(!sign(p));
      } else if (value(targetP) == l_False) {
        assert(eliminated[var(p)] || value(p) != l_True);
        assigns[var(p)] = lbool(sign(p));
      }
    }
  }
  return true;
}

bool Solver::eliminateEqLits_(int& debut, bool PBCremoved) {
  int nb = 0, savedNbEqUse = nbEqUse, nbSofts = 0;
  bool toRepeat, softLitRemoved = false;
  int64_t savedUB = UB;

  do {
    toRepeat = false;
    for (int i = debut; i < equivLits.size(); i++) {
      Lit p = equivLits[i];
      if (PBCremoved && dynVar(var(p))) continue;
      Lit targetP = getRpr(p);
      if (value(p) == l_Undef && value(targetP) != l_Undef) {
        toRepeat = true;
        printf("c eqLits not both assigned\n");
        if (value(targetP) == l_True)
          uncheckedEnqueue(p);
        else
          uncheckedEnqueue(~p);
        if (propagate() != CRef_Undef || softConflictFlag == true) {
          return false;
        }
      } else if (value(p) != l_Undef && value(targetP) == l_Undef) {
        toRepeat = true;
        printf("c eqLits not both assigned\n");
        if (value(p) == l_True)
          uncheckedEnqueue(targetP);
        else
          uncheckedEnqueue(~targetP);
        if (propagate() != CRef_Undef || softConflictFlag == true) {
          return false;
        }
      }
    }
  } while (toRepeat);

  for (int i = debut; i < equivLits.size(); i++) {
    Lit p = equivLits[i];
    Var v = var(p);

    if (eliminated[v]) continue;

    if (value(v) == l_Undef) {
      Lit targetP = getRpr(p);
      Var targetV = var(targetP);
      if (PBCremoved && (dynVar(v) || dynVar(targetV))) continue;

      if (value(targetP) != l_Undef && !eliminated[v]) {
        if (value(targetP) == l_True) {
          uncheckedEnqueue(p);
        } else {
          uncheckedEnqueue(~p);
        }
        if (propagate() != CRef_Undef || softConflictFlag) {
          return false;
        }
        continue;
      }

      if (isSoftLits(v) && isSoftLits(targetV)) {
        if (sign(p) ^ sign(softLits[v]) == sign(targetP) ^
            sign(softLits[targetV])) {
          weights[targetV] += weights[v];
          weightsBckp[targetV] += weights[v];
          hardenHeap.update(targetV);
          if (acdcLkValidHeap && orderHeapLookahead.inHeap(targetV))
            orderHeapLookahead.update(targetV);
        } else {
          if (weights[targetV] < weights[v]) {
            rpr[toInt(targetP)] = p;
            rpr[toInt(~targetP)] = ~p;
            rpr[toInt(p)] = lit_Undef;
            rpr[toInt(~p)] = lit_Undef;

            assert(equivLits[i] == p);

            Lit tmpP = p;
            p = targetP;
            targetP = tmpP;
            Var tmpV = v;
            v = targetV;
            targetV = tmpV;
            equivLits[i] = p;
          }
          int64_t w, emptyWeight;
          w = weights[targetV] - weights[v];
          emptyWeight = weights[v];
          weights[targetV] = w;
          weightsBckp[targetV] = w;
          hardenHeap.update(targetV);
          if (acdcLkValidHeap && orderHeapLookahead.inHeap(targetV))
            orderHeapLookahead.update(targetV);
          infeasibleUB -= emptyWeight;
          totalCost -= emptyWeight;
          derivedEmptyWeight += emptyWeight;
          UB -= emptyWeight;
          if (UB <= 0) return false;
        }
        weights[v] = 0;
        hardenHeap.update(v);
        if (acdcLkValidHeap && orderHeapLookahead.inHeap(v))
          orderHeapLookahead.update(v);
        weightsBckp[v] = 0;
        removeSoftLit(softLits[v]);
        nbSofts++;
        if (weightsBckp[targetV] == 0) {
          removeSoftLit(softLits[targetV]);
          nbSofts++;
          setDecisionVar(targetV, true);
        }
        softLitRemoved = true;
      } else if (isSoftLits(v) && !isSoftLits(targetV)) {
        rpr[toInt(targetP)] = p;
        rpr[toInt(~targetP)] = ~p;
        rpr[toInt(p)] = lit_Undef;
        rpr[toInt(~p)] = lit_Undef;

        assert(equivLits[i] == p);

        Lit tmpP = p;
        p = targetP;
        targetP = tmpP;
        Var tmpV = v;
        v = targetV;
        targetV = tmpV;

        equivLits[i] = p;
      }
      assert(targetP == getRpr(p));
      assert(~targetP == getRpr(~p));
      assert(targetV == var(targetP));
      assert(v == var(p));

      vec<CRef>& cs = occurIn.lookup(v);
      assert(!isSoftLits(v) || isSoftLits(targetV));
      for (int j = 0; j < cs.size(); j++) {
        CRef cr = cs[j];
        if (cleanClause(cr) && !eliminateEqLit(cr, v, targetV)) return false;
        if (value(targetV) != l_Undef) break;
      }
      if (value(targetV) != l_Undef) {
        i--;
        continue;
      }

      watches.cleanAll();
      watches_bin.cleanAll();

      assert(watches[mkLit(v)].size() == 0);
      assert(watches[~mkLit(v)].size() == 0);
      assert(watches_bin[mkLit(v)].size() == 0);
      assert(watches_bin[~mkLit(v)].size() == 0);

      if (activity_VSIDS[v] > activity_VSIDS[targetV]) {
        activity_VSIDS[targetV] = activity_VSIDS[v];
        if (order_heap_VSIDS.inHeap(targetV))
          order_heap_VSIDS.decrease(targetV);
      }
      if (activity_CHB[v] > activity_CHB[targetV]) {
        activity_CHB[targetV] = activity_CHB[v];
        if (order_heap_CHB.inHeap(targetV)) order_heap_CHB.decrease(targetV);
      }
      if (decision[v]) {
        setDecisionVar(v, false);
        if (!decision[targetV]) {
          setDecisionVar(targetV, true);
          insertSoftLitOrder(targetV);
          insertVarOrder(targetV);
        }
      }
      eliminatedVars.push(v);
      eliminated[v] = true;
      nb += cs.size();
    } else {
      // Literal v can be assigned when eliminating its related clauses,
      // so we need to check the consistency of the assignment with the
      // equation.
      Lit targetP = getRpr(p);
      Var targetV = var(targetP);
      if (PBCremoved && (dynVar(v) || dynVar(targetV))) continue;
      if (eliminated[v] || eliminated[targetV]) continue;

      if (value(targetP) != l_Undef) {
        if (value(p) != value(targetP)) {
          // To fix an edge case: (x1 = x2 = x3), (-x1 v -x3) ^ (x1 v x3),
          // propagate x3 -> -x1 did not detect the conflict because some
          // intermediate clauses are deleted from the clause database. So we
          // need this check here!
          return false;
        }
      } else {
        // In this case, we can propagate p -> targetP based on the equation.
        if (value(p) == l_True) {
          uncheckedEnqueue(targetP);
        } else {
          uncheckedEnqueue(~targetP);
        }
        if (propagate() != CRef_Undef || softConflictFlag) {
          return false;
        }
      }
    }
  }

  if (verbosity >= 1) {
    printf(
        "c %d clauses modified by %d eqLits with %d eqUse, DecreasedUB %" PRId64
        ", rm soft %d\n",
        nb, equivLits.size() - debut, nbEqUse - savedNbEqUse, savedUB - UB,
        nbSofts);
  }
  debut = equivLits.size();
  if (softLitRemoved) {
    int i, j;
    for (i = 0, j = 0; i < allSoftLits.size(); i++)
      if (isSoftLits(allSoftLits[i])) allSoftLits[j++] = allSoftLits[i];
    allSoftLits.shrink(allSoftLits.size() - j);

    for (i = 0, j = 0; i < softLitsPBorder.size(); i++)
      if (isSoftLits(softLitsPBorder[i]))
        softLitsPBorder[j++] = softLitsPBorder[i];
    softLitsPBorder.shrink(softLitsPBorder.size() - j);
  }
  return true;
}

bool Solver::eliminateEqLits() {
  bool PBCremoved = false;
  if (nbSoftEq > prevNbSoftEq) {
    if (PBC.size() > 0) {
      for (int ci = 0; ci < PBC.size(); ci++) removeClause(PBC[ci]);
      PBC.clear();
      CCPBadded = false;
      collectDynVars();
      watches.cleanAll();
      watches_bin.cleanAll();
      checkGarbage();
      PBCremoved = true;
    }
    prevNbSoftEq = nbSoftEq;
  }

  int nv = PBCremoved ? staticNbVars : nVars();
  occurIn.init(nv);
  for (int i = 0; i < nv; i++) occurIn[i].clear();

  collectClauses(clauses);
  collectClauses(learnts_core, CORE);
  collectClauses(learnts_tier2, TIER2);
  collectClauses(PBC, CORE);
  collectClauses(learnts_local, LOCAL);

  if (!eliminateEqLits_(prevEquivLitsNb, PBCremoved)) return false;

  if (UB <= countedWeight) return false;
  if (lPropagate() != CRef_Undef || softConflictFlag) {
    conflicts++;
    return false;
  }

  if (PBCremoved) {
    addPBConstraints();
    if (lPropagate() != CRef_Undef || softConflictFlag) return false;
  }
  return true;
}

bool Solver::simplifyAll() {
  simplified_length_record = original_length_record = 0;

  if (!ok || propagate() != CRef_Undef) return false;

  if (!failedLiteralDetection()) return false;
  if (!simplifyLearnt_core()) return false;
  if (!simplifyLearnt_tier2()) return false;

  WithNewUB = false;
  checkGarbage();
  return true;
}

#define lbdLimitForOriCls 20

struct clauseSize_lt {
  ClauseAllocator& ca;
  clauseSize_lt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) const { return ca[x].size() < ca[y].size(); }
};

#define simpLimit 200000000
#define tolerance 100

bool Solver::simplifyOriginalClauses(vec<CRef>& clauseSet) {
  int last_shorten = 0;
  vec<Lit> lits;
  uint64_t saved_s_up = s_propagations;

  int ci, cj;

  sort(clauseSet, clauseSize_lt(ca));

#ifdef printVivificationData
  int nbShortened = 0, nbShortening = 0;
  int nbRemoved = 0, nbOriginalClauses_before = clauses.size();
  double begin_simp_time = cpuTime();
#endif
  for (ci = 0, cj = 0; ci < clauseSet.size(); ci++) {
    CRef cr = clauseSet[ci];
    Clause& c = ca[cr];
    if (removed(cr)) continue;

    if ((c.size() == 2 && (nbActiveVars[toInt(~c[0])] >= trail.size() &&
                           nbActiveVars[toInt(~c[1])] >= trail.size())) ||
        (s_propagations - saved_s_up > simpLimit &&
         ci - last_shorten > tolerance))
      clauseSet[cj++] = clauseSet[ci];
    else {
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < c.size(); i++) add_oc.push(c[i]);
      }

      bool vivDom = false;
      if (simplifyLearnt(c, cr, lits, &vivDom)) {
        if (c.size() > lits.size() && vivDom && !c.learnt() && encLazy &&
            encLazySattimePure) {
          // Keep original hard clauses in clauses strictly pure-H for Satttime.
          clauseSet[cj++] = clauseSet[ci];
          continue;
        }
        if (drup_file && add_oc.size() != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
          binDRUP('d', add_oc, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");

          fprintf(drup_file, "d ");
          for (int i = 0; i < add_oc.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(add_oc[i]) + 1) * (-2 * sign(add_oc[i]) + 1));
          fprintf(drup_file, "0\n");
#endif
        }
#ifdef printVivificationData
        nbShortening++;
#endif
        if (lits.size() == 1) {
          last_shorten = ci;
          // when unit clause occur, enqueue and propagate
          uncheckedEnqueue(lits[0]);
          for (int i = 0; i < failedLits.size(); i++) {
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          }
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            ok = false;
            return false;
          }
          // delete the clause memory in logic
          detachClause(cr, true);
          c.mark(1);
          ca.free(cr);
        } else {
          if (c.size() > lits.size()) {
            last_shorten = ci;
#ifdef printVivificationData
            nbShortened++;
            nbRemoved += c.size() - lits.size();
#endif
          }
          detachClause(cr, true);
          for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
          c.shrink(c.size() - lits.size());
          attachClause(cr);
          assert(c == ca[cr]);
          clauseSet[cj++] = clauseSet[ci];
          //  c.setSimplified(2);

          for (int i = 0; i < failedLits.size(); i++) {
            if (value(failedLits[i]) == l_Undef)
              uncheckedEnqueue(~failedLits[i]);
          }
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            return false;
          }
        }
      }
    }
  }
  clauseSet.shrink(ci - cj);

#ifdef printVivificationData
  double avg;
  if (nbShortened > 0)
    avg = ((double)nbRemoved) / nbShortened;
  else
    avg = 0;
  printf(
      "c nb Clauses before/after: %d / %d, nbShortening: %d, nbShortened: %d, "
      "avg nbLits removed: %4.2lf\n",
      nbOriginalClauses_before, clauseSet.size(), nbShortening, nbShortened,
      avg);
  printf("c Original clause minimization time: %5.2lfs, number UPs: %" PRIu64
         "\n",
         cpuTime() - begin_simp_time, s_propagations - saved_s_up);
#endif
  return true;
}

//=================================================================================================
// Minor methods:

// Creates a new SAT variable in the solver. If 'decision' is cleared, variable
// will not be used as a decision variable (NOTE! This has effects on the
// meaning of a SATISFIABLE result).
Var Solver::newVar(bool sign, bool dvar) {
  int v = nVars();
  watches_bin.init(mkLit(v, false));
  watches_bin.init(mkLit(v, true));
  watches.init(mkLit(v, false));
  watches.init(mkLit(v, true));
  assigns.push(l_Undef);
  vardata.push(mkVarData(CRef_Undef, 0, -1));
  activity_CHB.push(0);
  activity_VSIDS.push(rnd_init_act ? drand(random_seed) * 0.00001 : 0);

  picked.push(0);
  conflicted.push(0);
  almost_conflicted.push(0);
#ifdef ANTI_EXPLORATION
  canceled.push(0);
#endif

  seen.push(0);
  seen2.push(0);
  seen2.push(0);
  polarity.push(sign);
  decision.push();
  trail.capacity(v + 1);

  var_iLevel.push(0);      // PROBABLY LOCAL
  var_iLevel_tmp.push(0);  // PROBABLY LOCAL
  pathCs.push(0);

  involved.push(0);

  imply.push(lit_Undef);
  imply.push(lit_Undef);

  conflictLits.init(mkLit(v, false));
  conflictLits.init(mkLit(v, true));
  softLits.push(lit_Undef);
  activityLB.push(0);
  weights.push(0);
  softVarLocked.push(0);

  setDecisionVar(v, dvar);

  nbActiveVars.push(-1);
  nbActiveVars.push(-1);

  score.push(0);
  tmp_score.push(0);
  flip_time.push(0);
  tabu_sattime.push(0);
  assignsLS.push(false);
  inClauses.init(mkLit(v, true));
  neibors.init(v);
  unsatSVidx.push(-1);
  arm_n_picks.push(0);
  Vsoft.push(1);
  coresOfVar.init(v);
  unlockCoreOfVar.push(-1);
  hardened.push(false);
  amosOfVar.push(-1);

  savedDecision.push(false);
  rpr.push(lit_Undef);
  rpr.push(lit_Undef);

  touched.push(0);
  litTrail.push(0);
  litTrail.push(0);

  curr_activity.push(0);
  elim_heap.insert(v);
  eliminated.push(false);
  n_occ.push(0);
  n_occ.push(0);
  occurIn.init(v);
  occurInLocal.init(v);

  return v;
}

bool Solver::addClause_(vec<Lit>& ps, int64_t weight) {
  assert(decisionLevel() == 0);
  if (!ok) return false;
  // Check if clause is satisfied and remove false/duplicate literals:
  sort(ps);
  Lit p;
  int i, j;
  if (drup_file) {
    add_oc.clear();
    for (int i = 0; i < ps.size(); i++) add_oc.push(ps[i]);
  }
  for (i = j = 0, p = lit_Undef; i < ps.size(); i++)
    if (value(ps[i]) == l_True || ps[i] == ~p)
      return true;
    else if (value(ps[i]) != l_False && ps[i] != p)
      ps[j++] = p = ps[i];
  ps.shrink(i - j);

  if (drup_file && i != j) {
#ifdef BIN_DRUP
    binDRUP('a', ps, drup_file);
    binDRUP('d', add_oc, drup_file);
#else
    for (int i = 0; i < ps.size(); i++)
      fprintf(drup_file, "%i ", (var(ps[i]) + 1) * (-2 * sign(ps[i]) + 1));
    fprintf(drup_file, "0\n");

    fprintf(drup_file, "d ");
    for (int i = 0; i < add_oc.size(); i++)
      fprintf(drup_file, "%i ",
              (var(add_oc[i]) + 1) * (-2 * sign(add_oc[i]) + 1));
    fprintf(drup_file, "0\n");
#endif
  }

  if (ps.size() == 0) {
    if (hardWeight > 0 && weight >= hardWeight || initUB > 0 && weight > initUB)
      return ok = false;
    else
      solutionCost += weight;
  } else if (hardWeight > 0 && weight >= hardWeight ||
             initUB > 0 && weight > initUB) {
    // Input is a hard clause.
    if (ps.size() == 1) {
      uncheckedEnqueue(ps[0]);
      return ok = (propagate() == CRef_Undef);
    } else {
      CRef cr = ca.alloc(ps, false);
      clauses.push(cr);
      attachClause(cr);
    }
    if (initUB > 0 && weight > initUB && weight < hardWeight) {
      satCost += weight;
    }
  } else {
    // Input is a soft clause.
    CRef cr = ca.alloc(ps, false);
    softClauses.push(cr);
    weightsBckp.push(weight);
  }
  return true;
}

void Solver::attachClause(CRef cr) {
  const Clause& c = ca[cr];
  assert(c.size() > 1);
  OccLists<Lit, vec<Watcher>, WatcherDeleted>& ws =
      c.size() == 2 ? watches_bin : watches;

  ws[~c[0]].push(Watcher(cr, c[1]));
  ws[~c[1]].push(Watcher(cr, c[0]));
  if (c.learnt()) {
    learnts_literals += c.size();
  } else {
    clauses_literals += c.size();
  }
}

void Solver::detachClause(CRef cr, bool strict) {
  const Clause& c = ca[cr];

  assert(c.size() > 1);
  OccLists<Lit, vec<Watcher>, WatcherDeleted>& ws =
      c.size() == 2 ? watches_bin : watches;

  if (strict) {
    remove(ws[~c[0]], Watcher(cr, c[1]));
    remove(ws[~c[1]], Watcher(cr, c[0]));
  } else {
    // Lazy detaching: (NOTE! Must clean all watcher lists before garbage
    // collecting this clause)
    ws.smudge(~c[0]);
    ws.smudge(~c[1]);
  }

  if (c.learnt())
    learnts_literals -= c.size();
  else
    clauses_literals -= c.size();
}

void Solver::removeClause(CRef cr) {
  Clause& c = ca[cr];
  if (c.mark() == 1) return;

  if (drup_file) {
    if (c.mark() != 1) {
#ifdef BIN_DRUP
      binDRUP('d', c, drup_file);
#else
      fprintf(drup_file, "d ");
      for (int i = 0; i < c.size(); i++)
        fprintf(drup_file, "%i ", (var(c[i]) + 1) * (-2 * sign(c[i]) + 1));
      fprintf(drup_file, "0\n");
#endif
    } else
      printf("c Bug. I don't expect this to happen.\n");
  }

  detachClause(cr);
  // Don't leave pointers to free'd memory!
  if (locked(c)) {
    Lit implied = c.size() != 2 ? c[0] : (value(c[0]) == l_True ? c[0] : c[1]);
    vardata[var(implied)].reason = CRef_Undef;
  }
  if (c.mark() != 1) {
    c.mark(1);
    ca.free(cr);
  }
}

bool Solver::satisfied(const Clause& c, bool checkFullAssignments) const {
  for (int i = 0; i < c.size(); i++) {
    if (checkFullAssignments) {
      assert(value(c[i]) == l_True || value(c[i]) == l_False);
    }
    if (value(c[i]) == l_True) return true;
  }
  return false;
}

/* Revert to the state at given level (keeping all assignment at 'level' but not
 * beyond). */
void Solver::cancelUntil(int level) {
  if (decisionLevel() > level) {
    for (int c = trail.size() - 1; c >= trail_lim[level]; c--) {
      Var x = var(trail[c]);

      if (!VSIDS) {
        uint32_t age = conflicts - picked[x];
        if (age > 0) {
          double adjusted_reward =
              ((double)(conflicted[x] + almost_conflicted[x])) / ((double)age);
          double old_activity = activity_CHB[x];
          activity_CHB[x] =
              step_size * adjusted_reward + ((1 - step_size) * old_activity);
          if (order_heap_CHB.inHeap(x)) {
            if (activity_CHB[x] > old_activity)
              order_heap_CHB.decrease(x);
            else
              order_heap_CHB.increase(x);
          }
        }
#ifdef ANTI_EXPLORATION
        canceled[x] = conflicts;
#endif
      }
      assigns[x] = l_Undef;
      if (phase_saving > 1 || (phase_saving == 1) && c > trail_lim.last())
        polarity[x] = sign(trail[c]);
      insertSoftLitOrder(x);
      insertVarOrder(x);
      if (isSoftLits(x)) {
        hardenHeap.update(x);
        hardened[x] = false;
      }
    }

    qhead = trail_lim[level];
    trail.shrink(trail.size() - trail_lim[level]);
    trail_lim.shrink(trail_lim.size() - level);
    falseLits.shrink(falseLits.size() - falseLits_lim[level]);
    falseLits_lim.shrink(falseLits_lim.size() - level);

    countedWeight = countedWeight_lim[level];
    countedWeight_lim.shrink(countedWeight_lim.size() - level);

    satisfiedWeight = satisfiedWeight_lim[level];
    satisfiedWeight_lim.shrink(satisfiedWeight_lim.size() - level);

    for (int i = hardens_lim[level]; i < hardens.size(); i++) {
      assert(ca[hardens[i]].mark() != 1);
      ca[hardens[i]].mark(1);
      ca.free(hardens[i]);
    }
    hardens.shrink_(hardens.size() - hardens_lim[level]);
    hardens_lim.shrink(hardens_lim.size() - level);

#ifndef NDEBUG

    int64_t falseLitsWeight = 0;
    for (int i = 0; i < falseLits.size(); ++i)
      falseLitsWeight += weightsBckp[var(falseLits[i])];
    assert(falseLitsWeight == countedWeight);

    int64_t wT = 0, wF = 0;
    for (int i = 0; i < trail.size(); i++) {
      Lit p = trail[i];
      Var v = var(p);
      if (isSoftLits(v)) {
        if (softLits[v] == p)
          wT += weightsBckp[v];
        else
          wF += weightsBckp[v];
      }
    }
    assert(wF == countedWeight);
    assert(wT == satisfiedWeight);
#endif
    if (encOn) {  // WMaxACDC (C41, step 3; as MaxACDC, C18 step 6): the last phase of decisions
      encCompCursor = 0;
      if (encCompLevel > level) encCompLevel = -1;
    }
    if (encLazy && lazyQhead > trail_lim[level]) lazyQhead = trail_lim[level];
  }
}

void Solver::cancelUntilUB() {
  assert(countedWeight >= UB);
  assert(countedWeight_lim.size() == decisionLevel());
  int level = decisionLevel() - 1;
  while (level > 0 && countedWeight_lim[level] > UB) level--;

  printf("Canceled from %d to %d\n", decisionLevel(), level);
  cancelUntil(decisionLevel() - 1);
}

//=================================================================================================
// Major methods:

/* Pick a literal for branch. The literal is consists of var and polarity.
 * The var is picked from VSIDS or CHB priority queue with the highest activity.
 * The polarity comes from the last assignment of var. */
Lit Solver::pickBranchLit() {
  Var next = var_Undef;
  Heap<VarOrderLt>& order_heap = VSIDS ? order_heap_VSIDS : order_heap_CHB;

  // Activity based decision:
  while (next == var_Undef || value(next) != l_Undef ||
         (!decision[next] && !isSoftLits(next))) {
    if (order_heap.empty()) {
      // Pick decision variables at first, then consider soft variables.
      for (int i = 0; i < savedAllSoftLits.size(); i++) {
        Lit p = savedAllSoftLits[i];
        if (isSoftLits(var(p)) && value(p) == l_Undef &&
            !order_heap.inHeap(var(p))) {
          order_heap.insert(var(p));
        }
      }
      // No variables left to pick, return Undef.
      if (order_heap.empty()) {
        // WMaxACDC (C41, step 3; as MaxACDC, C18 step 6): then our open
        // auxiliary variables, each with the value of its role; lit_Undef only
        // when none is left.
        if (encOn) {
          Lit a = encCompNext();
          if (a != lit_Undef) return a;
        }
        return lit_Undef;
      }
    } else {
#ifdef ANTI_EXPLORATION
      if (!VSIDS) {
        Var v = order_heap_CHB[0];
        uint32_t age = conflicts - canceled[v];
        while (age > 0) {
          double decay = pow(0.95, age);
          activity_CHB[v] *= decay;
          if (order_heap_CHB.inHeap(v)) {
            order_heap_CHB.increase(v);
          }
          canceled[v] = conflicts;
          v = order_heap_CHB[0];
          age = conflicts - canceled[v];
        }
      }
#endif
      next = order_heap.removeMin();
    }
  }
  return mkLit(next, polarity[next]);
}

void Solver::reduceClause(CRef cr, int pathC, bool domRes) {
  nbFlyReduced++;
  Clause& c = ca[cr];
  assert(value(c[0]) == l_True);
  if (domRes && !c.learnt() && encLazy && encLazySattimePure) return;
  if (feasible || c.learnt()) {
    if (pathC == 1) {
      // the clause learnt from the conflict will take the place of cr
      return;
    }
    detachClause(cr, true);
    int max_i = 2;
    // Find the first literal assigned at the next-highest level:
    for (int i = 3; i < c.size(); i++)
      if (level(var(c[i])) >= level(var(c[max_i]))) max_i = i;
    // here c must contain at least 3 literals assigned at level(var(c[1])):
    // c[0], c[1] and c[max_i], otherwise pathC==1, where c[0] is satisfied
    assert(level(var(c[1])) == level(var(c[max_i])));
    // put this literal at index 0:
    c[0] = c[max_i];

    for (int i = max_i + 1; i < c.size(); i++) c[i - 1] = c[i];
    c.shrink(1);
    if (domRes && c.learnt()) c.setDomDerived(true);
    attachClause(cr);
  }
}

void Solver::updateClauseUse(CRef confl, bool always) {
  Clause& c = ca[confl];
  int lbd = computeLBD(c);
  if (lbd < c.lbd() || always) {
    if (lbd == 1) c.setSimplified(0);
    if (c.simplified() > 0) c.setSimplified(c.simplified() - 1);
    if (c.learnt()) {
      if (c.lbd() <= 30) c.removable(false);  // Protect once from reduction.
      // move confl into CORE or TIER2 if the new lbd is small enough
      if (c.mark() != CORE) {
        if (lbd <= core_lbd_cut) {
          learnts_core.push(confl);
          c.mark(CORE);
        } else if (lbd <= tier2_lbd_cut && c.mark() == LOCAL) {
          // Bug: 'cr' may already be in 'learnts_tier2', e.g., if 'cr' was
          // demoted from TIER2 to LOCAL previously and if that 'cr' is not
          // cleaned from 'learnts_tier2' yet.
          learnts_tier2.push(confl);
          c.mark(TIER2);
        }
      }
    }
    c.set_lbd(lbd);
  }
  if (c.learnt()) {
    if (c.mark() == TIER2 || c.mark() == CORE) c.touched() = conflicts;
    claBumpActivity(c);
  }
}

bool Solver::conflInHardens(CRef confl) {
  for (int i = 0; i < hardens.size(); i++) {
    if (hardens[i] == confl) {
      return true;
    }
  }
  return false;
}

/*_________________________________________________________________________________________________
 |
 |  analyze : (confl : Clause*) (out_learnt : vec<Lit>&) (out_btlevel : int&) ->
 [void]
 |
 |  Description:
 |    Analyze conflict and produce a reason clause.
 |
 |    Pre-conditions:
 |      * 'out_learnt' is assumed to be cleared.
 |      * Current decision level must be greater than root level.
 |
 |    Post-conditions:
 |      * 'out_learnt[0]' is the asserting literal at level 'out_btlevel'.
 |      * If out_learnt.size() > 1 then 'out_learnt[1]' has the greatest
 decision level of the |        rest of literals. There may be others from the
 same level though.
 |
 |________________________________________________________________________________________________@*/
void Solver::analyze(CRef confl, vec<Lit>& out_learnt, int& out_btlevel,
                     int& out_lbd, bool* out_dom) {
  int pathC = 0;
  Lit p = lit_Undef;
  vec<Lit> c2;
  bool dom = false;

  // Generate conflict clause:
  //
  out_learnt.push();  // (leave room for the asserting literal)
  int index = trail.size() - 1;
  assert(!isLazyPropCRef(confl));

  if (conflicts == 2 && confl != CRef_Bin && confl != CRef_Lazy) {
    LAM_PRINT(LOOKAHEAD, "confl %u : ", confl);
    Clause& c = ca[confl];
    for (int i = 0; i < c.size(); i++) {
      LAM_PRINT(LOOKAHEAD, "%s(%u,%d), ", lit2str(c[i]), reason(var(c[i])),
                level(var(c[i])));
    }
    LAM_PRINT(LOOKAHEAD, "\n");
  }

  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) == decisionLevel());
    assert(level(var(binConfl[1])) == decisionLevel());
    if (binConflDom) dom = true;
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
    if (VSIDS) {
      varBumpActivity(var(binConfl[0]), .5);
      varBumpActivity(var(binConfl[1]), .5);
      add_tmp.push(binConfl[0]);
      add_tmp.push(binConfl[1]);
    } else {
      conflicted[var(binConfl[0])]++;
      conflicted[var(binConfl[1])]++;
    }
  } else if (confl == CRef_Lazy) {
    dom = true;
    for (int i = 0; i < lazyConfl.size(); i++) {
      const Lit q = lazyConfl[i];
      assert(value(q) == l_False);
      const Var v = var(q);
      if (level(v) > 0) {
        assert(!seen[v]);
        if (VSIDS) {
          varBumpActivity(v, .5);
          add_tmp.push(q);
        } else {
          conflicted[v]++;
        }
        seen[v] = 1;
        if (level(v) >= decisionLevel())
          pathC++;
        else
          out_learnt.push(q);
      }
    }
    assert(pathC >= 1);
  } else {
    if (clauseIsDom(confl)) dom = true;
    updateClauseUse(confl);
    Clause& c = ca[confl];
    for (int i = 0; i < c.size(); i++)
      if (level(var(c[i])) > 0) {
        Var v = var(c[i]);
        if (VSIDS) {
          varBumpActivity(v, .5);
          add_tmp.push(c[i]);
        } else {
          conflicted[v]++;
        }
        seen[v] = 1;
        if (level(v) >= decisionLevel())
          pathC++;
        else
          out_learnt.push(c[i]);
      }
  }
  while (pathC > 0) {
    // Select next clause to look at:
    while (!seen[var(trail[index--])]);
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC > 0) {
      if (confl == CRef_Undef) {
        LAM_PRINT(LOOKAHEAD,
                  "conflicts %" PRIu64
                  ", pathC %d, lit %s, assignment reason %u \ntrail: ",
                  conflicts, pathC, lit2str(p), confl);
        LAM_PRINT(LOOKAHEAD, "\n");
      }
      assert(confl != CRef_Undef);  // (otherwise should be UIP)
    } else {
      break;
    }

    bool hardenedLit = isSoftLits(p) && hardened[var(p)];
    bool fromHarden = false;
    if (hardenedLit) {
      assert(isSoftLits(p) || isSoftLits(~p));
      const bool hDom = clauseIsDom(confl);
      if (hDom) dom = true;
      Clause& c = ca[confl];
      c[0] = p;
      int lbd = computeLBD(c);
      // Virtual clause, need to be created
      if (lbd <= tier2_lbd_cut) {
        fromHarden = true;
        // Important to make a copy, since alloc may reallocate 'c'
        getClauseLits(c, c2);
        confl = ca.alloc(c2, true);
        if (hDom) ca[confl].setDomDerived(true);
        attachClause(confl);
      } else {
        for (int j = 1; j < c.size(); j++) {
          Lit q = c[j];
          Var v = var(q);
          if (level(v) > 0) {
            if (!seen[v]) {
              if (VSIDS) {
                varBumpActivity(v, .5);
                add_tmp.push(q);
              } else
                conflicted[v]++;
              seen[v] = 1;
              if (level(v) >= decisionLevel())
                pathC++;
              else
                out_learnt.push(q);
            }
          }
        }
      }
    }

    if (!hardenedLit || fromHarden) {
      if (clauseIsDom(confl)) dom = true;
      Clause& c = ca[confl];
      fixBinClauseOrder(c);
      updateClauseUse(confl, fromHarden);
      assert(!fromHarden || c.mark() == CORE || c.mark() == TIER2);

      int nbSeen = 0;
#ifndef NDEBUG
      int nbNotSeen = 0;
#endif
      int resolventSize = pathC + out_learnt.size() - 1;
      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];
        Var v = var(q);
        if (level(v) > 0) {
          if (seen[v])
            nbSeen++;
          else /*if (!redundantLit(q))*/
          {
#ifndef NDEBUG
            nbNotSeen++;
#endif
            if (VSIDS) {
              varBumpActivity(v, .5);
              add_tmp.push(q);
            } else {
              conflicted[v]++;
            }
            seen[v] = 1;
            if (level(v) >= decisionLevel()) {
              pathC++;
            } else
              out_learnt.push(q);
          }
          //  else printf("m\n");
        }
      }
      assert(resolventSize == pathC + out_learnt.size() - 1 - nbNotSeen);
      if (p != lit_Undef && nbSeen >= resolventSize)
        reduceClause(confl, pathC, dom);  // printf("a\n");
    }
  }
  out_learnt[0] = ~p;

  simplifyConflictClause(out_learnt, out_btlevel, out_lbd, &dom);
  if (out_dom) *out_dom = dom;
}

// Try further learnt clause minimization by means of binary clause resolution.
bool Solver::binResMinimize(vec<Lit>& out_learnt, bool* out_dom) {
  // Preparation: remember which false variables we have in 'out_learnt'.
  counter++;
  for (int i = 1; i < out_learnt.size(); i++)
    seen2[var(out_learnt[i])] = counter;

  int to_remove = 0, limit = out_learnt.size() / 2;
  for (int j = 1; j < limit; j++) {
    Lit p = out_learnt[j];
    if (seen2[var(p)] == counter) {
      // Get the list of binary clauses containing 'p'.
      const vec<Watcher>& ws = watches_bin[~p];

      for (int i = 0; i < ws.size(); i++) {
        Lit the_other = ws[i].blocker;
        // Does 'the_other' appear negatively in 'out_learnt'?
        if (seen2[var(the_other)] == counter && value(the_other) == l_True) {
          if (out_dom && clauseIsDom(ws[i].cref)) *out_dom = true;
          to_remove++;
          seen2[var(the_other)] =
              counter - 1;  // Remember to remove this variable.
        }
      }
    }
  }
  const vec<Watcher>& ws = watches_bin[~out_learnt[0]];
  for (int i = 0; i < ws.size(); i++) {
    Lit the_other = ws[i].blocker;
    // Does 'the_other' appear negatively in 'out_learnt'?
    if (seen2[var(the_other)] == counter && value(the_other) == l_True) {
      if (out_dom && clauseIsDom(ws[i].cref)) *out_dom = true;
      to_remove++;
      seen2[var(the_other)] = counter - 1;  // Remember to remove this variable.
    }
  }
  // Shrink.
  if (to_remove > 0) {
    int last = out_learnt.size() - 1;
    for (int i = 1; i < out_learnt.size() - to_remove; i++)
      if (seen2[var(out_learnt[i])] != counter)
        out_learnt[i--] = out_learnt[last--];
    out_learnt.shrink(to_remove);
  }
  return to_remove != 0;
}

// Check if 'p' can be removed. 'abstract_levels' is used to abort early if the
// algorithm is visiting literals at levels that cannot be removed later.
bool Solver::litRedundant(Lit p, uint32_t abstract_levels, bool* out_dom) {
  analyze_stack.clear();
  analyze_stack.push(p);
  int top = analyze_toclear.size();
  bool usedDom = false;
  while (analyze_stack.size() > 0) {
    Var v = var(analyze_stack.last());
    CRef rea = reason(v);
    assert(rea != CRef_Undef);

    if (clauseIsDom(rea)) usedDom = true;
    Clause& c = ca[rea];
    analyze_stack.pop();
    if (!isSoftLits(v) || !hardened[v]) fixBinClauseOrder(c);

    for (int i = 1; i < c.size(); i++) {
      Lit p = c[i];
      if (!seen[var(p)] && level(var(p)) > 0) {
        if (reason(var(p)) != CRef_Undef &&
            (abstractLevel(var(p)) & abstract_levels) != 0) {
          seen[var(p)] = 1;
          analyze_stack.push(p);
          analyze_toclear.push(p);
        } else {
          for (int j = top; j < analyze_toclear.size(); j++)
            seen[var(analyze_toclear[j])] = 0;
          analyze_toclear.shrink(analyze_toclear.size() - top);
          return false;
        }
      }
    }
  }

  if (usedDom && out_dom) *out_dom = true;
  return true;
}

/*_________________________________________________________________________________________________
 |
 |  analyzeFinal : (p : Lit)  ->  [void]
 |
 |  Description:
 |    Specialized analysis procedure to express the final conflict in terms of
 assumptions. |    Calculates the (possibly empty) set of assumptions that led
 to the assignment of 'p', and |    stores the result in 'out_conflict'.
 |________________________________________________________________________________________________@*/
void Solver::analyzeFinal(Lit p, vec<Lit>& out_conflict) {
  out_conflict.clear();
  out_conflict.push(p);

  if (decisionLevel() == 0) return;

  seen[var(p)] = 1;

  for (int i = trail.size() - 1; i >= trail_lim[0]; i--) {
    Var x = var(trail[i]);
    if (seen[x]) {
      if (reason(x) == CRef_Undef) {
        assert(level(x) > 0);
        out_conflict.push(~trail[i]);
      } else {
        Clause& c = ca[reason(x)];
        for (int j = c.size() == 2 ? 0 : 1; j < c.size(); j++) {
          if (level(var(c[j])) > 0) {
            seen[var(c[j])] = 1;
          }
        }
      }
      seen[x] = 0;
    }
  }

  seen[var(p)] = 0;
}

// new 2024.01.30
void Solver::uncheckedEnqueue(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var x = var(p);
  if (!VSIDS) {
    picked[x] = conflicts;
    conflicted[x] = 0;
    almost_conflicted[x] = 0;
#ifdef ANTI_EXPLORATION
    uint32_t age = conflicts - canceled[var(p)];
    if (age > 0) {
      double decay = pow(0.95, age);
      activity_CHB[var(p)] *= decay;
      if (order_heap_CHB.inHeap(var(p))) {
        order_heap_CHB.increase(var(p));
      }
    }
#endif
  }

  assigns[x] = lbool(!sign(p));
  vardata[x] = mkVarData(from, decisionLevel(), trail.size());
  trail.push_(p);

  if (isSoftLits(x) && weightsBckp[x] > 0) {
    // Var x has some part of weights are locked.
    if (weights[x] != weightsBckp[x]) {
      assignedVars.push(x);
    }
    if (softLits[x] == ~p) {  // a soft clause is falsified
      falseLits.push(~p);
      countedWeight += weights[x];
    } else {
      assert(value(p) == l_True);
      satisfiedWeight += weights[x];
    }
  }
}

/**************************************************************************
 *  Description:
 *    Propagates all enqueued facts. If a conflict arises, the conflicting
 * clause is returned, otherwise CRef_Undef.
 *
 *  Post-conditions:
 *    The propagation queue is empty, even if there was a conflict.
 *************************************************************************/
CRef Solver::propagate() {
  softConflictFlag = false;
  CRef confl = CRef_Undef;
  int num_props = 0;
  uint64_t myTicks = 0;

  watches.cleanAll();
  watches_bin.cleanAll();

  while (qhead < trail.size()) {
    Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.
    vec<Watcher>& ws = watches[p];
    Watcher *i, *j, *end;
    num_props++;

    vec<Watcher>& ws_bin = watches_bin[p];  // Propagate binary clauses first.
    myTicks += ws_bin.size();
    for (int k = 0; k < ws_bin.size(); k++) {
      Lit the_other = ws_bin[k].blocker;
      if (value(the_other) == l_False) {
        binConfl[0] = ~p;
        binConfl[1] = the_other;
        binConflDom = clauseIsDom(ws_bin[k].cref);
        confl = CRef_Bin;
#ifdef LOOSE_PROP_STAT
        ticks += myTicks;
        return confl;
#else
        goto ExitProp;
#endif
      } else if (value(the_other) == l_Undef) {
        uncheckedEnqueue(the_other, ws_bin[k].cref);
      }
    }

    myTicks += ws.size();
    for (i = j = (Watcher*)ws, end = i + ws.size(); i != end;) {
      // Try to avoid inspecting the clause:
      Lit blocker = i->blocker;
      if (value(blocker) == l_True) {
        *j++ = *i++;
        continue;
      }

      // Make sure the false literal is data[1]:
      CRef cr = i->cref;
      Clause& c = ca[cr];
      Lit false_lit = ~p;
      if (c[0] == false_lit) c[0] = c[1], c[1] = false_lit;
      assert(c[1] == false_lit);

      // If 0th watch is true, then clause is already satisfied.
      Lit first = c[0];
      if (first != blocker && value(first) == l_True) {
        i->blocker = first;
        *j++ = *i++;
        continue;
      }

      // Look for new watch:
      assert(c.lastPoint() >= 2);
      if (c.lastPoint() > c.size()) {
        c.setLastPoint(2);
      }

      // Check from last point to the end:
      for (int k = c.lastPoint(); k < c.size(); k++) {
        if (value(c[k]) == l_Undef) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          myTicks += k - c.lastPoint();
          c.setLastPoint(k + 1);
          goto NextClause;
        } else if (value(c[k]) == l_True) {
          i->blocker = c[k];
          *j++ = *i++;
          myTicks += k - c.lastPoint();
          c.setLastPoint(k);
          goto NextClause;
        }
      }

      // lastpoint is outdated, so we need to check from the beginning:
      for (int k = 2; k < c.lastPoint(); k++) {
        if (value(c[k]) == l_Undef) {
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          myTicks += k - 2;
          c.setLastPoint(k + 1);
          goto NextClause;
        } else if (value(c[k]) == l_True) {
          i->blocker = c[k];
          *j++ = *i++;
          myTicks += k - 2;
          c.setLastPoint(k);
          goto NextClause;
        }
      }
      myTicks += c.size() - 2;
      // Did not find watch -- clause is unit under assignment:
      i->blocker = first;
      *j++ = *i++;
      if (value(first) == l_False) {
        confl = cr;
        qhead = trail.size();
        // Copy the remaining watches:
        while (i < end) {
          *j++ = *i++;
        }
      } else {
        uncheckedEnqueue(first, cr);
      }
    NextClause:;
    }
    ws.shrink(i - j);
  }

  propagations += num_props;
  simpDB_props -= num_props;

  if (assignedVars.size() > 0) {
    updateCoresAfterAssignment();
  }

  if (confl == CRef_Undef && countedWeight + lookaheadConflictCost >= UB) {
#ifndef NDEBUG
    // [DEBUG] check that the counted weight is correct.
    int64_t w = 0;
    for (int i = 0; i < falseLits.size(); i++) {
      w += weights[var(falseLits[i])];
    }
    assert(w == countedWeight);
#endif
    assert(!CCPBadded || lookaheadConflictCost > 0 || (encLazy && encLazyPreProp));
    softConflictFlag = true;
  }
  ticks += myTicks;
  return confl;
}

bool Solver::redundantLit(Lit p) {
  Lit q = imply[toInt(p)];
  return q != lit_Undef && value(q) == l_False && seen[var(q)];
}

void Solver::getAllUIP(vec<Lit>& out_learnt, int& out_btlevel, int& out_lbd,
                       bool* out_dom) {
  assert(out_learnt.size() > 2);
  vec<Lit> uips;
  uips.clear();
  uips.push(out_learnt[0]);
  bool uipDom = false;
  counter++;
  int minLevel = decisionLevel(), lbd = 0;
  for (int i = 1; i < out_learnt.size(); i++) {
    Var v = var(out_learnt[i]);
    if (level(v) > 0) {
      assert(!seen[v]);
      seen[v] = 1;
      pathCs[level(v)]++;
      if (minLevel > level(v)) minLevel = level(v);
      if (seen2[level(v)] != counter) {
        lbd++;
        seen2[level(v)] = counter;
      }
    }
  }
  int limit = trail_lim[minLevel - 1];  // begining position of level minLevel
  for (int i = trail_lim[level(var(out_learnt[1]))] - 1; i >= limit; i--) {
    assert(limit >= 0);
    Lit p = trail[i];
    Var v = var(p);
    if (seen[v]) {
      int currentDecLevel = level(v);
      assert(pathCs[currentDecLevel] > 0);
      seen[v] = 0;
      if (--pathCs[currentDecLevel] == 0) {
        // v is the last var of the level directly involved in the conflict
        uips.push(~p);
        lbd--;
      } else {
        assert(reason(v) != CRef_Undef);
        CRef rea = reason(v);
        Clause& c = ca[rea];
        if (!isSoftLits(v) || !hardened[v]) fixBinClauseOrder(c);

        int j;
        for (j = 1; j < c.size(); j++) {
          Lit q = c[j];
          Var v1 = var(q);
          if (!seen[v1] && level(v1) > 0 && !redundantLit(q) &&
              seen2[level(v1)] != counter)
            break;  // new level
        }
        if (j < c.size()) {
          uips.push(~p);
          if (uips.size() + lbd >= out_learnt.size()) {
            for (int k = i; k >= limit; k--) {
              Lit q = trail[k];
              Var vv = var(q);
              if (seen[vv]) {
                seen[vv] = 0;
                pathCs[level(vv)] = 0;
              }
            }
            break;
          }
        } else {
          if (clauseIsDom(rea)) uipDom = true;
          for (j = 1; j < c.size(); j++) {
            Lit q = c[j];
            Var v1 = var(q);
            if (!seen[v1] && level(v1) > 0 && !redundantLit(q)) {
              assert(level(v1) < pathCs.size() && minLevel <= level(v1));
              seen[v1] = 1;
              pathCs[level(v1)]++;
            }
          }
        }
      }
    }
  }
  if (uips.size() + lbd < out_learnt.size()) {
#ifndef NDEBUG
    int myLevel = decisionLevel() + 1;
#endif
    out_learnt.clear();
    for (int i = 0; i < uips.size(); i++) {
      out_learnt.push(uips[i]);
#ifndef NDEBUG
      assert(myLevel >= level(var(uips[i])));
      myLevel = level(var(uips[i]));
#endif
    }
    out_btlevel = level(var(out_learnt[1]));
    if (uipDom && out_dom) *out_dom = true;
  }
}

void Solver::seeReason(vec<Lit>& conflictClause, int& maxConflLevel, Lit q) {
  Var v = var(q);
  assert(level(v) > 0);
  assert(value(q) == l_False);
  if (!seen[v]) {
    seen[v] = 1;
    conflictClause.push(q);
    if (level(v) > maxConflLevel) maxConflLevel = level(v);
  }
}

void Solver::seeReasons(vec<Lit>& conflictClause, int& maxConflLevel,
                        vec<Lit>& reasons) {
  for (int j = 0; j < reasons.size(); j++) {
    Lit q = reasons[j];
    Var v = var(q);
    assert(value(q) == l_False);
    if (!seen[v] && level(v) > 0) {
      seen[v] = 1;
      conflictClause.push(q);
      if (level(v) > maxConflLevel) maxConflLevel = level(v);
    }
  }
}

void Solver::getConflictingClause(vec<Lit>& conflictClause,
                                  int& maxConflLevel) {
  int64_t usedCountedWeight = countedWeight + lookaheadConflictCost;
  int debutFalse =
      falseLits_lim.size() > 0 ? falseLits_lim[0] : falseLits.size();
  maxConflLevel = 0;

  //-1: not involved
  //-2: involved by more than one
  // i >=0: involved  just by i-th core
  vec<int> coreOfLevel(decisionLevel() + 1, -1);
  vec<int> nLevelsOfCore(falseLits.size() + localCores.size(), 0);
  vec<int> minLevelOfCore(falseLits.size() + localCores.size(), INT32_MAX);
  vec<int> skipCores;    // Cores candidate to be skipped
  vec<int> neededCores;  // Cores that cannot be skipped

  // Identify decision levels only involved by 1 core
  // and the cores that could be removed
  for (int i = debutFalse; i < falseLits.size(); i++) {
    Var v = var(falseLits[i]);
    if (coreOfLevel[level(v)] == -1)
      coreOfLevel[level(v)] = i;
    else if (coreOfLevel[level(v)] >= 0)
      coreOfLevel[level(v)] = -2;
    if (usedCountedWeight >= UB + weights[v])
      skipCores.push(i);
    else
      neededCores.push(i);
  }

  for (int i = 0; i < activeCores.size(); i++) {
    int core = activeCores[i];
    if (localCores[core].weight > 0) {
      vec<int> newLevels;
      for (int j = 0; j < localCores[core].reasons.size(); j++) {
        Lit q = localCores[core].reasons[j];
        Var v = var(q);
        if (coreOfLevel[level(v)] == -1)
          newLevels.push(level(v));
        else if (coreOfLevel[level(v)] >= 0)
          coreOfLevel[level(v)] = -2;
      }
      for (int j = 0; j < newLevels.size(); j++)
        coreOfLevel[newLevels[j]] = falseLits.size() + core;

      if (usedCountedWeight >= UB + localCores[core].weight)
        skipCores.push(falseLits.size() + core);
      else
        neededCores.push(falseLits.size() + core);
    }
  }

  // Compute the number of levels that each core would remove, and the minimum
  // level
  for (int i = 1; i <= decisionLevel(); i++) {
    int core = coreOfLevel[i];
    if (core >= 0) {  // If just one core uses this level
      if (nLevelsOfCore[core] == 0) minLevelOfCore[core] = i;
      nLevelsOfCore[core]++;
    }
  }

  // Add all mandatory cores
  for (int i = 0; i < neededCores.size(); i++) {
    int core = neededCores[i];
    if (core < falseLits.size()) {
      Lit q = falseLits[core];
      seeReason(conflictClause, maxConflLevel, q);
    } else {
      core -= falseLits.size();
      seeReasons(conflictClause, maxConflLevel, localCores[core].reasons);
    }
  }

  sort(skipCores, SkipCoresOrder(nLevelsOfCore, minLevelOfCore));
  // Add removable cores if cost is not reached
  for (int i = 0; i < skipCores.size(); i++) {
    int core = skipCores[i];
    if (core < falseLits.size()) {
      Lit q = falseLits[core];
      Var v = var(q);
      assert(level(v) > 0);
      assert(value(q) == l_False);
      if (usedCountedWeight >= UB + weights[v]) {
        usedCountedWeight -= weights[v];
      } else {
        seeReason(conflictClause, maxConflLevel, q);
      }
    } else {
      core -= falseLits.size();
      if (usedCountedWeight >= UB + localCores[core].weight) {
        usedCountedWeight -= localCores[core].weight;
      } else {
        seeReasons(conflictClause, maxConflLevel, localCores[core].reasons);
      }
    }
  }

  for (int a = 0; a < conflictClause.size(); a++)
    seen[var(conflictClause[a])] = 0;

  // Check that some has been skipped if possible
  assert(skipCores.size() == 0 ||
         usedCountedWeight < countedWeight + lookaheadConflictCost);
  assert(usedCountedWeight >= UB);
}

void Solver::getConflictingClauseSimple(vec<Lit>& conflictClause,
                                        int& maxConflLevel) {
  int debutFalse =
      falseLits_lim.size() > 0 ? falseLits_lim[0] : falseLits.size();
  maxConflLevel = 0;

  for (int i = debutFalse; i < falseLits.size(); i++)
    seeReason(conflictClause, maxConflLevel, falseLits[i]);

  for (int i = 0; i < activeCores.size(); i++) {
    int core = activeCores[i];
    if (localCores[core].weight > 0) {
      seeReasons(conflictClause, maxConflLevel, localCores[core].reasons);
    }
  }

  for (int a = 0; a < conflictClause.size(); a++)
    seen[var(conflictClause[a])] = 0;
}

void Solver::analyzeSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                 int& out_lbd, bool* out_dom) {
  int pathC = 0;
  Lit p = lit_Undef;
  vec<Lit> c2;
  CRef confl;
  bool dom = false;

  if (countedWeight >= UB) {
    pureSoftConfl++;
  }

  for (int i = 0; i < activeCores.size(); i++) {
    int core = activeCores[i];
    if (localCores[core].weight > 0 && localCores[core].domDerived) dom = true;
  }

  // Generate conflict clause:
  vec<Lit> conflictClause;
  int maxConflLevel;
  getConflictingClauseSimple(conflictClause, maxConflLevel);

  out_learnt.push();  // (leave room for the asserting literal)
  for (int a = 0; a < conflictClause.size(); a++) {
    Var v = var(conflictClause[a]);
    if (!seen[v]) {
      assert(level(v) > 0);
      seen[v] = 1;
      if (VSIDS) {
        varBumpActivity(v, .5);
        add_tmp.push(conflictClause[a]);
      } else {
        conflicted[v]++;
      }
      if (level(v) >= maxConflLevel) {
        pathC++;
      } else {
        out_learnt.push(conflictClause[a]);
      }
    }
  }

  assert(pathC > 0 || maxConflLevel == 0);
  if (maxConflLevel == 0) {
    printf("c ***** \n");
    assert(pathC == 0 && softConflictFlag);
    out_btlevel = 0;
    out_lbd = 0;
    out_learnt.clear();
    if (out_dom) *out_dom = dom;
    return;
  }

  int index = trail.size() - 1;
  while (pathC > 0) {
    while (!seen[var(trail[index--])]);
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    // sign(p) returns the last bit of p. p is positive iff sign(p)= 0 or false
    // p should not be UIP if it is a negative auxi literal (i.e., if it
    // represents a false soft clause) if (pathC == 0 && !(isSoftLits(var(p)) &&
    // sign(p))) if (pathC == 0 && !(isSoftLits(var(p))))
    if (pathC == 0) break;

    bool hardenedLit = isSoftLits(p) && hardened[var(p)];
    bool fromHarden = false;
    if (hardenedLit) {
      assert(isSoftLits(p) || isSoftLits(~p));
      const bool hDom = clauseIsDom(confl);
      if (hDom) dom = true;
      Clause& c = ca[confl];
      c[0] = p;
      int lbd = computeLBD(c);
      // Virtual clause, need to be created
      if (lbd <= tier2_lbd_cut) {
        fromHarden = true;
        // Important to make a copy, since alloc may reallocate 'c'
        getClauseLits(c, c2);
        confl = ca.alloc(c2, true);
        if (hDom) ca[confl].setDomDerived(true);
        attachClause(confl);
      } else {
        for (int j = 1; j < c.size(); j++) {
          Lit q = c[j];
          Var v = var(q);
          if (level(v) > 0) {
            if (!seen[v]) {
              if (VSIDS) {
                varBumpActivity(v, .5);
                add_tmp.push(q);
              } else {
                conflicted[v]++;
              }
              seen[v] = 1;
              if (level(v) >= maxConflLevel) {
                pathC++;
              } else {
                out_learnt.push(q);
              }
            }
          }
        }
      }
    }

    if (!hardenedLit || fromHarden) {
      if (confl == CRef_Undef) {
        LAM_PRINT(LOOKAHEAD, "lit %s, assignment reason %u\n", lit2str(p),
                  confl);
      }
      assert(confl != CRef_Undef);  // (otherwise should be UIP)
      if (clauseIsDom(confl)) dom = true;
      Clause& c = ca[confl];

      fixBinClauseOrder(c);
      updateClauseUse(confl, fromHarden);
      assert(!fromHarden || c.mark() == CORE || c.mark() == TIER2);

      int nbSeen = 0;
#ifndef NDEBUG
      int nbNotSeen = 0;
#endif
      int resolventSize = pathC + out_learnt.size() - 1;
      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];
        Var v = var(q);
        if (level(v) > 0) {
          if (seen[v])
            nbSeen++;
          else {
#ifndef NDEBUG
            nbNotSeen++;
#endif
            if (VSIDS) {
              varBumpActivity(v, .5);
              add_tmp.push(q);
            } else {
              conflicted[v]++;
            }
            seen[v] = 1;
            if (level(v) >= maxConflLevel) {
              pathC++;
            } else {
              out_learnt.push(q);
            }
          }
        }
      }
      assert(resolventSize == pathC + out_learnt.size() - 1 - nbNotSeen);
      if (pathC > 1 && nbSeen >= resolventSize) {
        reduceClause(confl, pathC, dom);
      }
    }
  }
  out_learnt[0] = ~p;

  simplifyConflictClause(out_learnt, out_btlevel, out_lbd, &dom);
  softLiterals += out_learnt.size();
  assert(out_btlevel > 0 || out_learnt.size() == 1);
  if (out_lbd > core_lbd_cut) {
    getAllUIP(out_learnt, out_btlevel, out_lbd, &dom);
  }
  if (out_dom) *out_dom = dom;
}

void Solver::simplifyConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                                    int& out_lbd, bool* out_dom) {
  // Simplify conflict clause:
  int i, j;
  out_learnt.copyTo(analyze_toclear);
  if (ccmin_mode == 2) {
    uint32_t abstract_level = 0;
    /* Maintain an abstraction of levels involved in conflict. */
    for (i = 1; i < out_learnt.size(); i++) {
      abstract_level |= abstractLevel(var(out_learnt[i]));
    }

    for (i = j = 1; i < out_learnt.size(); i++) {
      if (reason(var(out_learnt[i])) == CRef_Undef ||
          !litRedundant(out_learnt[i], abstract_level, out_dom)) {
        out_learnt[j++] = out_learnt[i];
      }
    }
  } else if (ccmin_mode == 1) {
    for (i = j = 1; i < out_learnt.size(); i++) {
      Var x = var(out_learnt[i]);

      if (reason(x) == CRef_Undef) {
        out_learnt[j++] = out_learnt[i];
      } else {
        CRef rx = reason(var(out_learnt[i]));
        Clause& c = ca[rx];
        if (isSoftLits(x) && hardened[x]) {
          c[0] = out_learnt[i];
        }
        bool kept = false;
        for (int k = c.size() == 2 ? 0 : 1; k < c.size(); k++) {
          if (!seen[var(c[k])] && level(var(c[k])) > 0) {
            out_learnt[j++] = out_learnt[i];
            kept = true;
            break;
          }
        }
        if (!kept && out_dom && clauseIsDom(rx)) *out_dom = true;
      }
    }
  } else {
    i = j = out_learnt.size();
  }

  max_literals += out_learnt.size();
  out_learnt.shrink(i - j);
  tot_literals += out_learnt.size();

  out_lbd = computeLBD(out_learnt);
  if (out_lbd <= tier2_lbd_cut &&
      out_learnt.size() <= 35)  // Try further minimization?
    if (binResMinimize(out_learnt, out_dom))
      out_lbd = computeLBD(out_learnt);  // Recompute LBD if minimized.

  // Find correct backtrack level:
  if (out_learnt.size() == 1)
    out_btlevel = 0;
  else {
    int max_i = 1;
    // Find the first literal assigned at the next-highest level:
    for (int i = 2; i < out_learnt.size(); i++)
      if (level(var(out_learnt[i])) > level(var(out_learnt[max_i]))) max_i = i;
    // Swap-in this literal at index 1:
    Lit p = out_learnt[max_i];
    out_learnt[max_i] = out_learnt[1];
    out_learnt[1] = p;
    out_btlevel = level(var(p));
  }

  if (VSIDS) {
    for (int i = 0; i < add_tmp.size(); i++) {
      Var v = var(add_tmp[i]);
      if (level(v) >= out_btlevel - 1) {
        varBumpActivity(v, 1);
      }
    }
    add_tmp.clear();
  } else {
    seen[var(out_learnt[0])] = true;
    for (int i = out_learnt.size() - 1; i >= 0; i--) {
      Var v = var(out_learnt[i]);
      CRef rea = reason(v);
      if (rea != CRef_Undef) {
        const Clause& reaC = ca[rea];
        if (isSoftLits(v) && hardened[v]) {
          reaC[0] = out_learnt[i];
        }
        for (int i = 0; i < reaC.size(); i++) {
          Lit l = reaC[i];
          if (!seen[var(l)]) {
            seen[var(l)] = true;
            almost_conflicted[var(l)]++;
            analyze_toclear.push(l);
          }
        }
      }
    }
  }
  for (int j = 0; j < analyze_toclear.size(); j++) {
    seen[var(analyze_toclear[j])] = 0;  // ('seen[]' is now cleared)
  }
}

/*_________________________________________________________________________________________________
 |
 |  reduceDB : ()  ->  [void]
 |
 |  Description:
 |    Remove half of the learnt clauses, minus the clauses locked by the current
 assignment. Locked |    clauses are clauses that are reason to some assignment.
 Binary clauses are never removed.
 |________________________________________________________________________________________________@*/
struct reduceDB_lt {
  ClauseAllocator& ca;
  reduceDB_lt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) {
    if (ca[x].activity() < ca[y].activity()) return true;
    if (ca[x].activity() > ca[y].activity()) return false;

    if (ca[x].lbd() > ca[y].lbd()) return true;
    if (ca[x].lbd() < ca[y].lbd()) return false;

    // Finally we can use old activity or size, we choose the last one
    return ca[x].size() > ca[y].size();
  }
};

bool Solver::simplifyLearnt_local() {
#ifdef printReduceDBdata
  int learnts_local_size_before = learnts_local.size(),
      savedTrail = trail.size();
  int nbSimplified = 0, nbSimplifing = 0, nbShortened = 0;
#endif
  int nblevels;
  vec<Lit> lits;

  int ci, cj;

  sort(learnts_local, reduceDB_lt(ca));

  int limit = 7 * learnts_local.size() / 8;

  for (ci = limit, cj = limit; ci < learnts_local.size(); ci++) {
    CRef cr = learnts_local[ci];
    Clause& c = ca[cr];

    if (removed(cr))
      continue;
    else if ((c.simplified() && !WithNewUB) || c.activity() == 0) {
      learnts_local[cj++] = learnts_local[ci];
#ifdef printReduceDBdata
      nbSimplified++;
#endif
    } else {
#ifdef printReduceDBdata
      nbSimplifing++;
#endif
      int oriLength = c.size();
      bool vivDom = false;
      if (simplifyLearnt(c, cr, lits, &vivDom)) {
        if (drup_file && oriLength != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        if (lits.size() == 1) {
          // when unit clause occur, enqueue and propagate
          uncheckedEnqueue(lits[0]);
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            // ok = false;
            return false;
          }
          // delete the clause memory in logic
          detachClause(cr, true);
          c.mark(1);
          ca.free(cr);
        } else {
#ifdef printReduceDBdata
          if (c.size() > lits.size()) nbShortened++;
#endif
          if (c.size() > lits.size() && vivDom && c.learnt())
            c.setDomDerived(true);
          detachClause(cr, true);
          for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
          c.shrink(c.size() - lits.size());
          attachClause(cr);

          nblevels = computeLBD(c);
          if (nblevels < c.lbd()) {
            c.set_lbd(nblevels);
          }

          if (c.lbd() <= core_lbd_cut) {
            learnts_core.push(cr);
            c.mark(CORE);
          } else if (c.lbd() <= tier2_lbd_cut) {
            learnts_tier2.push(cr);
            c.mark(TIER2);
          } else
            learnts_local[cj++] = learnts_local[ci];
          c.setSimplified(2);
        }
      }
    }
  }
  learnts_local.shrink(ci - cj);

#ifdef printReduceDBdata
  printf(
      "c nbLearnts_local %d / %d, nbSimplified: %d, nbSimplifing: %d, of which "
      "nbShortened: %d, fixed: %d\n",
      learnts_local_size_before, learnts_local.size(), nbSimplified,
      nbSimplifing, nbShortened, trail.size() - savedTrail);
#endif

  return true;
}

void Solver::reduceDB() {
  int i, j;

  sort(learnts_local, reduceDB_lt(ca));

  int limit = learnts_local.size() / 2;
#ifdef printReduceDBdata
  int totalLocalSize = 0, removedSize = 0;
#endif
  for (i = j = 0; i < learnts_local.size(); i++) {
    Clause& c = ca[learnts_local[i]];
#ifdef printReduceDBdata
    totalLocalSize += c.size();
#endif
    if (c.learnt() && c.mark() == LOCAL)
      if (c.removable() && !locked(c) && i < limit) {
#ifdef printReduceDBdata
        removedSize += c.size();
#endif
        removeClause(learnts_local[i]);
      } else {
        if (!c.removable()) limit++;
        c.removable(true);
        learnts_local[j++] = learnts_local[i];
      }
  }
  learnts_local.shrink(i - j);
#ifdef printReduceDBdata
  printf(
      "c local removedSize: %d(%4.2f), over totalLocalSize: %d (%4.2f), "
      "NBremoved: %d, over nbLocalBefore: %d\n",
      removedSize, (float)removedSize / (i - j), totalLocalSize,
      (float)totalLocalSize / i, i - j, i);
  printf("c %d ca size: %d, ca wasted: %d (%4.3f)\n\n", nbClauseReduce,
         ca.size(), ca.wasted(), (float)ca.wasted() / ca.size());
#endif
  checkGarbage();
}

void Solver::reduceDB_Tier2() {
  sort(learnts_tier2, reduceTIER2_lt(ca));
  int i, j;
  int limit = learnts_tier2.size() / 2;

  for (i = j = 0; i < learnts_tier2.size(); i++) {
    Clause& c = ca[learnts_tier2[i]];
    if (c.learnt() && c.mark() == TIER2) {
      assert(c.lbd() > 2);
      if (i < limit) {
        learnts_local.push(learnts_tier2[i]);
        c.mark(LOCAL);
        c.activity() = 0;
        claBumpActivity(c);
      } else
        learnts_tier2[j++] = learnts_tier2[i];
    }
  }
  learnts_tier2.shrink(i - j);
}

struct reduceCORE_lt {
  ClauseAllocator& ca;
  reduceCORE_lt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) {
    if (ca[x].lbd() > ca[y].lbd()) return true;
    if (ca[x].lbd() < ca[y].lbd()) return false;

    // Finally we can use old activity or size, we choose the last one
    return ca[x].size() > ca[y].size();
  }
};

void Solver::reduceDB_core() {
  int i, j;

  sort(learnts_core, reduceCORE_lt(ca));

  int limit = learnts_core.size() / 2;
#ifdef printReduceDBdata
  int totalLocalSize = 0, removedSize = 0;
#endif

  for (i = j = 0; i < learnts_core.size(); i++) {
    Clause& c = ca[learnts_core[i]];
#ifdef printReduceDBdata
    totalLocalSize += c.size();
#endif
    if (c.learnt() && c.mark() == CORE)
      if (i < limit && c.lbd() > 2 &&
          c.touched() + coreInactiveLimit < conflicts) {
        learnts_tier2.push(learnts_core[i]);
        c.mark(TIER2);
#ifdef printReduceDBdata
        removedSize += c.size();
#endif
      } else {
        learnts_core[j++] = learnts_core[i];
      }
  }
  learnts_core.shrink(i - j);
#ifdef printReduceDBdata
  printf(
      "c core removedSize: %d(%4.2f), over totalCoreSize: %d (%4.2f), "
      "NBremoved: %d, over nbCoreBefore: %d\n",
      removedSize, (float)removedSize / (i - j > 0 ? i - j : 1), totalLocalSize,
      (float)totalLocalSize / i, i - j, i);
  printf("c %d ca size: %d, ca wasted: %d (%4.3f)\n\n", nbClauseReduce,
         ca.size(), ca.wasted(), (float)ca.wasted() / ca.size());

  printf("core: %d, last: %u, lastlbd: %d, core_lbd_cut: %d\n\n",
         learnts_core.size(), ca[learnts_core.last()].touched(),
         ca[learnts_core.last()].lbd(), core_lbd_cut);
#endif
}

void Solver::removeSatisfied(vec<CRef>& cs) {
  int i, j;
  for (i = j = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.mark() != 1) {
      if (satisfied(c))
        removeClause(cs[i]);
      else
        cs[j++] = cs[i];
    }
  }
  cs.shrink(i - j);
}

void Solver::safeRemoveSatisfied(vec<CRef>& cs, unsigned valid_mark) {
  int i, j;
  for (i = j = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.mark() == valid_mark)
      if (satisfied(c))
        removeClause(cs[i]);
      else
        cs[j++] = cs[i];
  }
  cs.shrink(i - j);
}

/* Add decision variables and soft lits into branching heap and sorting them by
 * their activities. */
void Solver::rebuildOrderHeap() {
  vec<Var> vs;  // Collection of unassigned decision variables.

  // Rebuild original decision variables:
  for (Var v = 0; v < nVars(); v++) {
    if (decision[v] && value(v) == l_Undef) {
      vs.push(v);
    }
  }
  order_heap_CHB.build(vs);
  order_heap_VSIDS.build(vs);

  // Rebuild soft variables:
  vs.clear();
  for (int i = 0; i < allSoftLits.size(); i++) {
    Var v = var(allSoftLits[i]);
    if (value(v) == l_Undef) {
      vs.push(v);
    }
  }
  orderHeapLookahead.build(vs);
}

/*_________________________________________________________________________________________________
 |
 |  simplify : [void]  ->  [bool]
 |
 |  Description:
 |    Simplify the clause database according to the current top-level assigment.
 Currently, the only |    thing done here is the removal of satisfied clauses,
 but more things can be put here.
 |________________________________________________________________________________________________@*/
bool Solver::simplify(bool simplifyOriginal) {
  assert(decisionLevel() == 0);

  if (!ok || propagate() != CRef_Undef) return ok = false;

  if (nAssigns() == simpDB_assigns || (simpDB_props > 0)) return true;

  // Remove satisfied clauses:
  removeSatisfied(learnts_core);  // Should clean core first.
  safeRemoveSatisfied(learnts_tier2, TIER2);
  safeRemoveSatisfied(learnts_local, LOCAL);
  if (simplifyOriginal)  // Can be turned off.
    removeSatisfied(clauses);
  checkGarbage();
  rebuildOrderHeap();

  simpDB_assigns = nAssigns();
  simpDB_props =
      clauses_literals + learnts_literals;  // (shouldn't depend on stats
                                            // really, but it will do for now)

  return true;
}

CRef Solver::lPropagate() {
  CRef confl = propagate();
#ifndef FLAG_NO_HARDEN
  while (confl == CRef_Undef && !softConflictFlag && !coreConflictIn0 &&
         (assignCoreLits(confl) || harden())) {
    if (confl != CRef_Undef || softConflictFlag || coreConflictIn0) break;
    confl = propagate();
  }
#endif
  return confl;
}

int Solver::setCounter(CRef cr) {
  int j, k;
  Clause& c = ca[cr];
  counter++;
  for (j = 0, k = 0; j < c.size(); j++) {
    if (value(c[j]) == l_Undef) {
      seen2[toInt(c[j])] = counter;
      c[k++] = c[j];
    }
  }
  c.shrink(j - k);
  return k;
}

// return the number of literals whose seen2 is equal to counter, i.e. in the
// previous intersection. The seen2 of these literals are incremented for the
// next iterations nb is the number of literals in the new intersection whose
// seen2 is equal tp the new counter
int Solver::countCommunLiterals(CRef cr) {
  int i, j, nb = 0;
  Clause& c = ca[cr];
  for (i = 0, j = 0; i < c.size(); i++) {
    if (value(c[i]) == l_Undef) {
      if (seen2[toInt(c[i])] == counter) {
        seen2[toInt(c[i])]++;
        nb++;
      }
      c[j++] = c[i];
    } else
      assert(i > 1);
  }
  c.shrink(i - j);
  counter++;
  return nb;
}

void Solver::splitClauses(vec<CRef>& cs) {
  vec<Lit> communLits;
  communLits.clear();
  CRef cr = cs[0];
  Clause& c = ca[cr];
  int lbd = c.lbd();
  for (int i = 0; i < c.size(); i++)
    if (seen2[toInt(c[i])] == counter) {
      communLits.push(c[i]);
    }
  Var v = newAuxiVar();
  Lit p = mkLit(v);

  int a, b, clauseType = LOCAL;
  bool toAttache;
  bool anyDom = false;
  for (int i = 0; i < cs.size(); i++) {
    CRef cr1 = cs[i];
    if (clauseIsDom(cr1)) anyDom = true;
    Clause& c1 = ca[cr1];
    if (lbd > c1.lbd()) lbd = c1.lbd();
    assert(c1.mark() != 1);
    if (c1.mark() == CORE)
      clauseType = CORE;
    else if (c1.mark() == TIER2 && clauseType == LOCAL)
      clauseType = TIER2;

    if (seen2[toInt(c1[0])] == counter || seen2[toInt(c1[1])] == counter) {
      detachClause(cr1, true);
      toAttache = true;
    } else
      toAttache = false;

    int k = 0;
    for (a = 0, b = 0; a < c1.size(); a++) {
      if (seen2[toInt(c1[a])] == counter) {
        k++;
      } else
        c1[b++] = c1[a];
    }
    assert(communLits.size() == k);
    assert(b < c1.size() && a > b && a == c1.size());

    c1[b++] = ~p;
    c1.shrink(a - b);
    if (b <= 1)
      printf("%d, %d, %d, %d, %d\n", b, k, communLits.size(), cs.size(), i);
    assert(b > 1);
    if (toAttache) attachClause(cr1);
  }

  communLits.push(p);
  CRef cr2 = ca.alloc(communLits, true);
  if (anyDom) ca[cr2].setDomDerived(true);
  attachClause(cr2);
  ca[cr2].mark(clauseType);
  ca[cr2].set_lbd(lbd);
  if (clauseType == CORE) {
    learnts_core.push(cr2);
    ca[cr2].touched() = conflicts;
  } else if (clauseType == TIER2) {
    learnts_tier2.push(cr2);
    ca[cr2].touched() = conflicts;
  } else {
    learnts_local.push(cr2);
    claBumpActivity(ca[cr2]);
  }
  watches.cleanAll();
  watches_bin.cleanAll();

  nbSavedLits += cs.size() * (communLits.size() - 1) - (communLits.size() + 1);
}

#define splitClauseSize 20
#define limitOfNbClausesToSplit 4

void Solver::identifyClausesToSplit(vec<CRef>& cs) {
  int i = 0, j;
  vec<CRef> toSplit;

  removeSatisfied(cs);

  while (i < cs.size()) {
    CRef cr = cs[i];
    if (ca[cr].size() < splitClauseSize) {
      i++;
      continue;
    }
    toSplit.clear();
    int nbCommunLits = setCounter(cr), minSize = ca[cr].size();
    toSplit.push(cr);
    for (j = i + 1; j < cs.size() && 2 * nbCommunLits >= UB; j++) {
      CRef cr1 = cs[j];
      int oldMinSize = minSize, oldnbCommunLits = nbCommunLits;
      if (ca[cr1].size() < splitClauseSize) continue;
      if (ca[cr1].size() < minSize) minSize = ca[cr1].size();
      // intersection
      nbCommunLits = countCommunLiterals(cr1);
      if (nbCommunLits == ca[cr1].size()) {
        for (int a = 0; a < toSplit.size(); a++) removeClause(toSplit[a]);
        toSplit.clear();
        break;
      } else if (nbCommunLits == ca[cr].size()) {
        removeClause(cr1);
        continue;
      }
      if (2 * nbCommunLits >= minSize)
        toSplit.push(cr1);
      else {
        // remove the last intersection
        Clause& c = ca[cr1];
        for (int a = 0; a < c.size(); a++) {
          if (seen2[toInt(c[a])] == counter) seen2[toInt(c[a])]--;
        }
        counter--;
        minSize = oldMinSize;
        nbCommunLits = oldnbCommunLits;
        break;
      }
    }
    i = j;
    if (toSplit.size() > limitOfNbClausesToSplit) splitClauses(toSplit);
  }
}

void Solver::simplelookback(CRef confl, Var falseVar, vec<Lit>& lits,
                            vec<Lit>& out_learnt) {
  int pathC = 0;
  out_learnt.clear();
  lits.clear();
  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) > decisionLevel());
    assert(level(var(binConfl[1])) > decisionLevel());
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
  } else {
    Clause& c = ca[confl];
    if (falseVar != var_Undef) {
      if (c.size() == 2 && value(c[0]) == l_False) {
        // Special case for binary clauses: the first one has to be SAT
        assert(value(c[1]) == l_True);
        Lit tmp = c[0];
        c[0] = c[1];
        c[1] = tmp;
      }
      assert(!seen[falseVar] && level(falseVar) > decisionLevel());
      out_learnt.push(~softLits[falseVar]);
      lits.push(~softLits[falseVar]);
    }
    for (int i = (falseVar == var_Undef ? 0 : 1); i < c.size(); i++) {
      Lit q = c[i];
      Var v = var(q);
      if (level(v) > 0 && !seen[v]) {
        seen[v] = 1;
        if (level(v) > decisionLevel()) pathC++;
      }
    }
  }
  int index = trail.size() - 1;
  while (index >= trailRecord) {
    Lit p = trail[index--];
    Var v = var(p);
    if (seen[v]) {
      seen[v] = 0;
      pathC--;
      confl = reason(v);
      if (pathC == 0 && falseVar == var_Undef && lits.size() == 0) {
        out_learnt.push(~p);
        for (index = trail.size() - 1; index >= trailRecord; index--) {
          Lit q = trail[index];
          Var vv = var(q);
          assert(!seen[vv]);
          assigns[vv] = l_Undef;
          if (isSoftLits(vv)) insertSoftLitOrder(vv);
        }
        qhead = trailRecord;
        trail.shrink(trail.size() - trailRecord);
        return;
      }
      if (confl == CRef_Undef) {
        lits.push(~p);
        out_learnt.push(~p);
      } else {
        Clause& rc = ca[confl];
        // Special case for binary clauses: the first one has to be SAT
        if (rc.size() == 2 && value(rc[0]) == l_False) {
          assert(value(rc[1]) == l_True);
          Lit tmp = rc[0];
          rc[0] = rc[1], rc[1] = tmp;
        }
        for (int j = 1; j < rc.size(); j++) {
          Lit q = rc[j];
          Var vv = var(q);
          if (level(vv) > 0 && !seen[vv]) {
            seen[vv] = 1;
            if (level(vv) > decisionLevel()) pathC++;
          }
        }
      }
    }
  }
}

double Solver::avgAct(vec<CRef>& cs, int& nb0) {
  double act = 0;
  nb0 = 0;
  for (int i = 0; i < cs.size(); i++) {
    if (ca[cs[i]].activity() == 0)
      nb0++;
    else
      act += ca[cs[i]].activity();
  }
  if (act > 0)
    return act / cs.size();
  else
    return 0;
}

/* search : (nof_conflicts : int) (params : const SearchParams&)  ->  [lbool]
 *
 *  Description:
 *    Search for a model the specified number of conflicts.
 *
 *  Output:
 *    l_True: if a partial assigment that is consistent with respect to the
 *     clauseset is found. If all variables are decision variables, this means
 *     that the clause set is satisfiable.
 *    l_False: if the clause set is
 *     unsatisfiable. 'l_Undef' if the bound on number of conflicts is reached.
 */
lbool Solver::search(int& nof_conflicts) {
  static int noSatTime = 0;
  static int satTimeWait = 0;

#ifndef NDEBUG
  /* Check the state of all the soft literals. A soft literal should be:
   * either assigned or in the hardenHeap. */
  for (int i = 0; i < allSoftLits.size(); i++) {
    assert(!isSoftLits(allSoftLits[i]) || value(allSoftLits[i]) != l_Undef ||
           hardenHeap.inHeap(var(allSoftLits[i])));
  }
#endif

  assert(ok);
  int backtrack_level;  // [AUX] Store the level to backtrack to after conflict.
  int lbd;              // [AUX] Store the lbd value of the learnt clause.
  vec<Lit> learnt_clause;  // [AUX] Store the learnt clause.
  bool cached = false;

  // Record the 'UB' at last search (after elimination).
  static int64_t prevUB = 0;
  starts++;

  assert(hardens.size() == 0);

  // Do unit propagation at decision level 0. Return false if conflict.
  if (lPropagate() != CRef_Undef || softConflictFlag) {
    conflicts++;
    return l_False;
  }

#ifndef FLAG_NO_ADDPB
  if (prevUB != UB && UB > 1) {
    addPBConstraints();
    if (lPropagate() != CRef_Undef || softConflictFlag) {
      conflicts++;
      return l_False;
    }
  }
#endif

  // inprocessing elimination 1
  // Record the 'UB' at last search (before elimination).
  static int64_t prevUB2 = 0;
#ifdef printElimVarsData
  static int nbElimByVars = 0;
#endif

  if (prevUB2 < UB) {
    previousTrail = initTrail;
  }
  prevUB2 = UB;

  if (trail.size() - previousTrail >
      (staticNbVars - initTrail - eliminatedVars.size()) / 100) {
#ifdef printElimVarsData
    ++nbElimByVars;
    printf(
        "\nc nbElimByVars %d, totalFixedVars %d, nbFixedVarsSince %d, starts "
        "%" PRIu64 ", conflicts %" PRIu64 ", VSIDS %d\n",
        nbElimByVars, trail.size(), trail.size() - previousTrail, starts,
        conflicts, VSIDS);
#endif
    if (!eliminate(false)) return l_False;
    if (lPropagate() != CRef_Undef || softConflictFlag) {
      conflicts++;
      return l_False;
    }
  }

  if (subconflicts >= curSimplify * nbconfbeforesimplify) {
    if (!eliminate()) return l_False;

    bool toSimplify = qhead == trail.size();

    if (toSimplify) {
      nbSimplifyAll++;
      if (!simplifyAll()) {
        return l_False;
      }
      curSimplify = (subconflicts / nbconfbeforesimplify) + 1;
      nbconfbeforesimplify += incSimplify;
    }
  }

  /* prevUB < UB means last problem with prevBU is unsat. The learnt cores are
   * useless and need to be removed. */
  if (prevUB < UB) {
    localCores.clear();
    lastCores.clear();
    freeCores.clear();
  }

  prevUB = UB;

  assert(lookaheadConflictCost == 0);
  assert(activeCores.size() == 0);

  if (encLazy && encLazyPromote > 0 && !lazyPromoteQueue.empty() &&
      decisionLevel() == 0) {
    if (!lazyPromoteAtRoot()) return l_False;
  }

  bool checkDomAfterBacktrack = false;
  for (;;) {
    if (stopRequested && onStop) onStop();  // WMaxACDC (C41; as MaxACDC, C21): a timeout or an interrupt ends the run here
    LHconfl = CRef_Undef;
    CRef confl = lPropagate();
    if (confl == CRef_Undef && !softConflictFlag && encLazy &&
        qhead == trail.size()) {
      if (encLazyOnConflict) {
        if (checkDomAfterBacktrack) {
          checkDomAfterBacktrack = false;
          if (lazyNeedScan() && lazyCheck(false)) {
            confl = CRef_Lazy;
            lazyPreLkConflicts++;
          }
        }
      } else if ((encLazyPreLk || encLazyLk) && lazyNeedScan() &&
                 lazyCheck(false)) {
        confl = CRef_Lazy;
        lazyPreLkConflicts++;
      }
    }
    if (confl == CRef_Undef && !softConflictFlag) {
      // No conflict after a new decision. Try lookahead.
      // WMaxACDC (C41, step 3; as MaxACDC, C18 step 6): not in the last phase
      // of decisions, where every soft literal is assigned and the lookahead
      // has nothing to bound.
      if (!(encOn && encInComp()) && lookaheadQscore()) {
        confl = LHconfl;
        if (confl == CRef_Undef && !softConflictFlag) {
          confl = lPropagate();  // TODO: why do we need this?
        }
        if (activeCores.size() > 0 && !softConflictFlag &&
            confl == CRef_Undef) {
          resetConflicts();
#ifndef NDEBUG
          for (int i = 0; i < staticNbVars; i++) {
            if (weights[i] != weightsBckp[i])
              LAM_PRINT(LOOKAHEAD,
                        "after resetConflicts, var %d weights %" PRId64
                        ", weightsBckp %" PRId64 " \n",
                        i, weights[i], weightsBckp[i]);
            assert(weights[i] == weightsBckp[i]);
          }
#endif
        }
        if (coreConflictIn0) {
          coreConflictIn0 = false;
          resetConflicts();
          return l_False;
        }
      }
      if (confl == CRef_Undef && !softConflictFlag && encLazy &&
          !encLazyOnConflict && qhead == trail.size() && lazyNeedScan() &&
          lazyCheck(false)) {
        confl = CRef_Lazy;
      }
    }
    if (confl != CRef_Undef || softConflictFlag) {
      /* Encounter a conflict after a new decision or maybe lookahead. Learn a
       * new hard clause and backtrack. */
      if (LHconfl != CRef_Undef) {
        la_conflicts++;
      }

      if (VSIDS) {
        // Update VSIDS decay factor.
        if (--timer == 0 && var_decay < 0.95) {
          timer = 5000;
          var_decay += 0.01;
        }
      } else if (step_size > min_step_size) {
        step_size -= step_size_dec;
      }

      conflicts++;
      if (encOn && encInComp()) encCompConflicts++;  // WMaxACDC (C41, step 3)
      nof_conflicts--;
      subconflicts++;

      if (softConflictFlag) {
        softConflicts++;
        if (countedWeight < UB) {
          assert(countedWeight + lookaheadConflictCost >= UB);
          la_softConflicts++;
        }
      }

      // Infeasible solution for current UB.
      if (decisionLevel() == 0) {
        if (confl == CRef_Lazy) lazyLevel0Unsat++;
        if (activeCores.size() > 0) {
          resetConflicts();
        }
        softConflictFlag = false;
        return l_False;
      }

      learnt_clause.clear();
      bool learntDom = false;

      if (softConflictFlag) {
        assert(confl == CRef_Undef);
        // Learn a new soft clause.
        analyzeSoftConflict(learnt_clause, backtrack_level, lbd, &learntDom);
        if (activeCores.size() > 0) {
          resetConflicts();
        }
        softConflictFlag = false;
      } else {
        if (confl == CRef_Lazy) {
          assert(activeCores.size() == 0);
          int maxLvl = 0;
          for (int i = 0; i < lazyConfl.size(); i++) {
            assert(value(lazyConfl[i]) == l_False);
            const int lv = level(var(lazyConfl[i]));
            if (lv > maxLvl) maxLvl = lv;
          }
          if (maxLvl == 0) {
            lazyLevel0Unsat++;
            return l_False;
          }
          if (maxLvl < decisionLevel()) cancelUntil(maxLvl);
        }
        // Learn a new hard clause.
        analyze(confl, learnt_clause, backtrack_level, lbd, &learntDom);
        if (activeCores.size() > 0) {
          resetConflicts();
        }
      }

      cancelUntil(backtrack_level);

      if (backtrack_level == 0 && learnt_clause.size() == 0) {
        return l_False;
      }

      lbd--;
      if (VSIDS) {
        cached = false;
        conflicts_VSIDS++;
        lbd_queue.push(lbd);
        global_lbd_sum += (lbd > 50 ? 50 : lbd);
      }

      if (learnt_clause.size() == 1) {
        // If the learnt clause is unit clause, then propagate it immediately.
        uncheckedEnqueue(learnt_clause[0]);
      } else {
        // Attach the learnt clause and add it to database.
        CRef cr = ca.alloc(learnt_clause, true);
        ca[cr].set_lbd(lbd);
        if (learntDom) ca[cr].setDomDerived(true);
        if (lbd <= core_lbd_cut) {
          learnts_core.push(cr);
          ca[cr].mark(CORE);
          ca[cr].touched() = conflicts;
        } else if (lbd <= tier2_lbd_cut) {
          learnts_tier2.push(cr);
          ca[cr].mark(TIER2);
          ca[cr].touched() = conflicts;
        } else {
          learnts_local.push(cr);
        }
        claBumpActivity(ca[cr]);
        attachClause(cr);
        uncheckedEnqueue(learnt_clause[0], cr);
#ifdef checkWrongOptValue
        assert(checkErrorsVerifyClause(cr));
#endif
      }

      if (drup_file) {
#ifdef BIN_DRUP
        binDRUP('a', learnt_clause, drup_file);
#else
        for (int i = 0; i < learnt_clause.size(); i++)
          fprintf(
              drup_file, "%i ",
              (var(learnt_clause[i]) + 1) * (-2 * sign(learnt_clause[i]) + 1));
        fprintf(drup_file, "0\n");
#endif
      }

      if (VSIDS) {
        varDecayActivity();
      }
      claDecayActivity();
      checkDomAfterBacktrack = true;
    } else {
      assert(countedWeight < UB);

      // TODO: explain this condition.
      if (qhead < trail.size()) {
        continue;
      }

      // NO CONFLICT
      bool restart = false;
      if (!VSIDS) {
        restart = nof_conflicts <= 0;
      } else if (!cached) {
        restart = (lbd_queue.full() && (lbd_queue.avg() * 0.8 >
                                        global_lbd_sum / conflicts_VSIDS)) ||
                  (nof_conflicts <= 0);
        cached = true;
      }

      // Restart and return.
      if (restart) {
        lbd_queue.clear();
        cached = false;
        // Reached bound on number of conflicts:
        progress_estimate = progressEstimate();

        cancelUntil(0);
        return l_Undef;
      }

      // Simplify the set of problem clauses:
      if (decisionLevel() == 0 && !simplify()) {
        return l_False;
      }

      // Check and do grabage collection if necessary:
      if (learnts_tier2.size() >= tier2Limit) {
        reduceDB_Tier2();
      }
      if (subconflicts >= next_L_reduce) {
        next_L_reduce = subconflicts + 15000;
        reduceDB();
      }
      if (learnts_core.size() >= coreLimit) {
        coreLimit += coreLimit / 10;
        nbClauseReduce++;
        reduceDB_core();
      }

      Lit next = lit_Undef;  // The next decision picked from VSIDS or LRB.

      // New variable decision:
      decisions++;
      next = pickBranchLit();

      if (next == lit_Undef) {
        // A better solution is found.
        feasible = true;
        assert(lookaheadConflictCost == 0);
        assert(countedWeight < UB);
        printSearchStatistics(true);

        totalPrunedLB = 0;
        totalPrunedLB2 = 0;
        savedLOOKAHEAD = LOOKAHEAD;
        savednbLKsuccess = nbLKsuccess;

        extendEquivLitValue(0, false);
        extendModel();
        extendEquivLitValue(0, true);

        UB = countedWeight;
        checkSolution();
        WithNewUB = true;

        model.growTo(nbOriginalVars, l_Undef);
        for (int i = 0; i < nbOriginalVars; i++) {
          model[i] = value(i);
        }

        const bool polished =
            encLazy && encLazyPolish && UB > 0 && lazyPolishModel() > 0;
        printObjectiveValue();

        assert(UB == 0 || falseLits.size() > 0);

        // TODO: explain this.
        if (UB == 0) {
          return l_False;
        } else {
          if (!polished && level(var(falseLits.last())) == 0) {
            infeasibleUB = UB;
          }
          if (infeasibleUB >= UB) {
            return l_False;
          }
        }

        cancelUntil(0);

        // Remove the auxiliary clauses generated by pesudo-Boolean encoding.
        if (PBC.size() > 0) {
          for (int ci = 0; ci < PBC.size(); ci++) {
            removeClause(PBC[ci]);
          }
          PBC.clear();
          CCPBadded = false;
          collectDynVars();
          watches.cleanAll();
          watches_bin.cleanAll();
          checkGarbage();
        }

        // Try to improve the current best solution with local search.
        if (verbosity >= 1) {
          printf("c Satttime wait=%d n=%d\n", satTimeWait, noSatTime);
        }
        if (satTimeWait == noSatTime || equivLits.size() > prevEquivLitsNb) {
          for (int i = 0; i < learnts_local.size(); i++) {
            if (ca[learnts_local[i]].mark() == LOCAL) {
              removeClause(learnts_local[i]);
            }
          }
          learnts_local.clear();
          watches.cleanAll();
          watches_bin.cleanAll();
          checkGarbage();

          bool lsImproved = false;

          if (sattime(1000000, &lsImproved)) {
            if (lsImproved) {
              noSatTime = 0;
              setTrailRecord();

              testedVars.clear();
              for (int v = 0; v < staticNbVars; v++) {
                if (assigns[v] == l_Undef) {
                  testedVars.push(v);
                  if (rpr[toInt(mkLit(v))] == lit_Undef) {
                    assigns[v] = !polarity[v] ? l_True : l_False;
                  }
                }
              }

              extendEquivLitValue(0, false);
              extendModel();
              extendEquivLitValue(0, true);

              model.growTo(nbOriginalVars);
              for (int v = 0; v < nbOriginalVars; v++) {
                model[v] = value(v);
              }
              if (encLazy && encLazyPolish && UB > 0 && lazyPolishModel() > 0) {
                printObjectiveValue();
              }

              cancelUntilTrailRecord();

              for (int i = 0; i < testedVars.size(); i++) {
                assigns[testedVars[i]] = l_Undef;
              }
              testedVars.clear();
            } else {
              noSatTime++;
            }
          } else {
            return l_False;
          }
          satTimeWait = 0;
        } else {
          satTimeWait++;
        }

        if (UB == 0) {
          return l_False;
        } else if (infeasibleUB >= UB) {
          return l_False;
        }

        return l_Undef;
      } else {
        newDecisionLevel();
        uncheckedEnqueue(next);
      }
    }
  }
}

/* TODO: explain this algorithm. */
double Solver::progressEstimate() const {
  double progress = 0;
  double F = 1.0 / nVars();

  for (int i = 0; i <= decisionLevel(); i++) {
    int beg = i == 0 ? 0 : trail_lim[i - 1];
    int end = i == decisionLevel() ? trail.size() : trail_lim[i];
    progress += pow(F, i) * (end - beg);
  }

  return progress / nVars();
}

/*
 Finite subsequences of the Luby-sequence:

 0: 1
 1: 1 1 2
 2: 1 1 2 1 1 2 4
 3: 1 1 2 1 1 2 4 1 1 2 1 1 2 4 8
 ...
 */
static double luby(double y, int x) {
  // Find the finite subsequence that contains index 'x', and the
  // size of that subsequence:
  int size, seq;
  for (size = 1, seq = 0; size < x + 1; seq++, size = 2 * size + 1);

  while (size - 1 != x) {
    size = (size - 1) >> 1;
    seq--;
    x = x % size;
  }

  return pow(y, seq);
}

bool Solver::uncheckedEnqueueForLK(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var v = var(p);
  // this makes a lbool object whose value is sign(p)
  assigns[v] = lbool(!sign(p));
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  trail.push_(p);
  if ((uint32_t)toInt(p) < lazyLitFlagsSz && lazyLitFlags[toInt(p)]) lazyLkTouched = true;
  LAM_PRINT(LOOKAHEAD, "  propagate %s reason %d\n", lit2str(p), from);

  if (isSoftLits(v)) {
    if (from == CRef_Undef) {
      // If there is no reason, then enqueue 'p' is a decision.
      assert(softLits[v] == p);
    } else if (softLits[v] == ~p) {
      // a soft clause is falsified
      falseLits.push(~p);
      if (weights[v] > 0) {
        // a soft conflict is found.
        if (weights[v] > falseVarWeight) {
          if (falseVar == var_Undef) {
            // Set the limit when the first falseVar is found.
            trailIndexLimit = trail.size() + trailIndexLimitDelta;
          }
          // keep the heaviest soft literal that is falsified
          falseVarWeight = weights[v];
          falseVar = v;
        }
      }
    }
  }
  // Stop propagating if we have reached the limit when a falseVar is found.
  return falseVar != var_Undef && trail.size() >= trailIndexLimit;
}

CRef Solver::propagateForLK() {
  falseVar = var_Undef;
  falseVarWeight = 0;
  CRef confl = CRef_Undef;
  int num_props = 0;
  uint64_t myTicks = 0;
  watches.cleanAll();
  watches_bin.cleanAll();
  while (qhead < trail.size()) {
    Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.
    vec<Watcher>& ws = watches[p];
    Watcher *i, *j, *end;
    num_props++;
    // First, Propagate binary clauses
    vec<Watcher>& wbin = watches_bin[p];
    myTicks += wbin.size();
    for (int k = 0; k < wbin.size(); k++) {
      Lit imp = wbin[k].blocker;
      if (value(imp) == l_False) {
        binConfl[0] = ~p;
        binConfl[1] = imp;
        binConflDom = clauseIsDom(wbin[k].cref);
        lk_ticks += myTicks;
        return CRef_Bin;
      } else if (value(imp) == l_Undef) {
        if (uncheckedEnqueueForLK(imp, wbin[k].cref)) {
          lk_ticks += myTicks;
          return CRef_Undef;
        }
      }
    }
    myTicks += ws.size();
    for (i = j = (Watcher*)ws, end = i + ws.size(); i != end;) {
      // Try to avoid inspecting the clause:
      Lit blocker = i->blocker;
      if (value(blocker) == l_True) {
        *j++ = *i++;
        continue;
      }
      // Make sure the false literal is data[1]:
      CRef cr = i->cref;
      Clause& c = ca[cr];
      Lit false_lit = ~p;
      if (c[0] == false_lit) c[0] = c[1], c[1] = false_lit;
      assert(c[1] == false_lit);
      // If 0th watch is true, then clause is already satisfied.
      // However, 0th watch is not the blocker, make it blocker using a new
      // watcher w why not simply do i->blocker=first in this case?
      Lit first = c[0];
      //  Watcher w     = Watcher(cr, first);
      if (first != blocker && value(first) == l_True) {
        i->blocker = first;
        *j++ = *i++;
        continue;
      }
      assert(c.lastPoint() >= 2);
      if (c.lastPoint() > c.size()) c.setLastPoint(2);
      for (int k = c.lastPoint(); k < c.size(); k++) {
        if (value(c[k]) == l_Undef) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          myTicks += k - c.lastPoint();
          c.setLastPoint(k + 1);
          goto NextClause;
        } else if (value(c[k]) == l_True) {
          i->blocker = c[k];
          *j++ = *i++;
          myTicks += k - c.lastPoint();
          c.setLastPoint(k);
          goto NextClause;
        }
      }
      for (int k = 2; k < c.lastPoint(); k++) {
        if (value(c[k]) == l_Undef) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          myTicks += k - 2;
          c.setLastPoint(k + 1);
          goto NextClause;
        } else if (value(c[k]) == l_True) {
          i->blocker = c[k];
          *j++ = *i++;
          myTicks += k - 2;
          c.setLastPoint(k);
          goto NextClause;
        }
      }
      myTicks += c.size() - 2;
      // Did not find watch -- clause is unit under assignment:
      i->blocker = first;
      *j++ = *i++;
      if (value(first) == l_False) {
        confl = cr;
        qhead = trail.size();
        // Copy the remaining watches:
        while (i < end) *j++ = *i++;
      } else {
        if (uncheckedEnqueueForLK(first, cr)) {
          qhead = trail.size();
          // Copy the remaining watches:
          while (i < end) *j++ = *i++;
        }
      }
    NextClause:;
    }
    ws.shrink(i - j);
  }
  lk_propagations += num_props;
  lk_ticks += myTicks;
  return confl;
}

// out_learnt stores all literals of smaller DL involved with the LA conflict,
// as well as the false var if any the list is used to unsee the literals when
// finished also, if the iset size after looking at the IG is 0, out_learnt
// contains the needed info for fixByLookahead
void Solver::lookbackResetTrail(CRef confl, Var falseVar, vec<Lit>& out_learnt,
                                int coreidx, int64_t& minISetCost, bool resDone,
                                int64_t remainingCost, bool* out_dom) {
  int pathC = 0;
  bool dom = false;
  out_learnt.clear();
  out_learnt.push();
  LocalCore& core = localCores[coreidx];
  minISetCost = INT64_MAX;

  if (confl == CRef_Bin) {
    if (level(var(binConfl[0])) <= decisionLevel() ||
        level(var(binConfl[1])) <= decisionLevel())
      printf("binConfl %d, %d, decisionLevel %d, their levels: %d, %d \n",
             toInt((binConfl[0])), toInt(binConfl[1]), decisionLevel(),
             level(var(binConfl[0])), level(var(binConfl[1])));
    assert(level(var(binConfl[0])) > decisionLevel());
    assert(level(var(binConfl[1])) > decisionLevel());
    if (binConflDom) dom = true;
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
    if (VSIDS) {
      varBumpActivity(var(binConfl[0]), .1);
      varBumpActivity(var(binConfl[0]), .1);
    }
  } else if (confl == CRef_Lazy) {
    dom = true;
    assert(falseVar == var_Undef);
    for (int i = 0; i < lazyConfl.size(); i++) {
      const Lit q = lazyConfl[i];
      const Var v = var(q);
      assert(value(q) == l_False);
      if (level(v) > 0 && !seen[v]) {
        seen[v] = 1;
        if (level(v) > decisionLevel())
          pathC++;
        else {
          out_learnt.push(q);
          core.reasons.push(q);
        }
        if (VSIDS) varBumpActivity(v, .1);
      }
    }
    assert(pathC >= 1);
  } else if (isLazyPropCRef(confl)) {
    dom = true;
    assert(falseVar != var_Undef);
    core.coreLits.push(coreLit(softLits[falseVar], weights[falseVar]));
    if (weights[falseVar] < minISetCost) minISetCost = weights[falseVar];
    assert(!seen[falseVar] && level(falseVar) > decisionLevel());
    out_learnt.push(softLits[falseVar]);
    const uint32_t ridx = lazyPropIdx(confl);
    const uint32_t beg = lazyLkReasonHead[ridx], end = lazyLkReasonHead[ridx + 1];
    assert(beg < end && lazyLkReasonLits[beg] == ~softLits[falseVar]);
    for (uint32_t i = beg + 1; i < end; i++) {
      Lit q = lazyLkReasonLits[i];
      Var v = var(q);
      assert(value(q) == l_False);
      if (level(v) > 0 && !seen[v]) {
        seen[v] = 1;
        if (level(v) > decisionLevel())
          pathC++;
        else {
          out_learnt.push(q);
          core.reasons.push(q);
        }
        if (VSIDS) varBumpActivity(v, .1);
      }
    }
  } else {
    if (clauseIsDom(confl)) dom = true;
    Clause& c = ca[confl];
    if (falseVar != var_Undef) {
      core.coreLits.push(coreLit(softLits[falseVar], weights[falseVar]));
      LAM_PRINT(LOOKAHEAD,
                "  lookbackResetTrail_1: add falseVar %s "
                "weight %" PRId64 " into core\n",
                lit2str(softLits[falseVar]), weights[falseVar]);
      fixBinClauseOrder(c);
      if (weights[falseVar] < minISetCost) minISetCost = weights[falseVar];

      assert(!seen[falseVar] && level(falseVar) > decisionLevel());
      out_learnt.push(softLits[falseVar]);
    }
    for (int i = (falseVar == var_Undef ? 0 : 1); i < c.size(); i++) {
      Lit q = c[i];
      Var v = var(q);
      LAM_PRINT(LOOKAHEAD, " see reason clause %d \n", confl);
      if (level(v) > 0) {
        if (!seen[v]) {
          assert(!seen[v]);
          seen[v] = 1;
          LAM_PRINT(LOOKAHEAD, "  lookbackResetTrail: see lit %s\n",
                    lit2str(q));
          if (level(v) > decisionLevel())
            pathC++;
          else {
            // Note that involvedLits can contain lits from other isets
            // This is not the case for out_learnt
            out_learnt.push(q);
            core.reasons.push(q);
          }
          if (VSIDS) varBumpActivity(v, .1);
        }
      }
    }
  }
  int index = trail.size() - 1;
  while (index >= trailRecord) {
    Lit p = trail[index--];
    Var v = var(p);
    if (seen[v]) {
      seen[v] = 0;
      pathC--;
      confl = reason(v);

      // We will need to keep this decrease only if confl==CRef_Undef,
      //   unless we enter the following special case, where it is accepted to
      //   use a propagated softLit (i.e. confl!=CRef_Undef) for the iset in
      //   replacement

      // If UIP is reached: pathC==0.
      // And the iset is empty until now: localCores[nbIsets].size() == 0
      // And
      //       is not the last iset (i.e. the one triggering the soft conflict):
      //       minIsetCost < remainingCost or the recently visited lit is soft,
      //       and therefore the unique soft lit to be included in the iset

      if (pathC == 0 && core.coreLits.size() == 0) {
        out_learnt[0] = ~p;
        assigns[v] = l_Undef;

        // If creating the unit iset will trigger the soft conflict, do it.
        //  This branch can be seen as a premature exit of the loop, since we
        //  already know that pathC==0
        // Otherwise, we exit with an empty iset and p will be propagated by
        // fixByLookahead Note that here p is not necessarily a manually
        // assigned softLit for LA but can be a propagated one.
        //   In this case it acts in replacement and takes it place in the iset
        if (nonLockedLit(p) && weights[v] >= remainingCost &&
            softLits[v] == p) {
          minISetCost = weights[v];
          core.coreLits.push(coreLit(p, weights[v]));
          LAM_PRINT(LOOKAHEAD,
                    "  lookbackResetTrail_2, add falseVar %s "
                    "weight %" PRId64 " into core\n",
                    lit2str(p), weights[v]);
        }
        if (isSoftLits(v)) insertSoftLitOrder(v);
        for (; index >= trailRecord; index--) {
          Lit q = trail[index];
          Var vv = var(q);
          assert(!seen[vv]);
          assigns[vv] = l_Undef;
          if (isSoftLits(vv)) insertSoftLitOrder(vv);
        }
        break;
      }
      if (confl == CRef_Undef) {  // Propagated soft literal for LA
        assert(nonLockedLit(p));
        core.coreLits.push(coreLit(p, weights[v]));
        LAM_PRINT(LOOKAHEAD,
                  "  lookbackResetTrail_3, add falseVar %s "
                  "weight %" PRId64 " into core\n",
                  lit2str(p), weights[v]);
        out_learnt.push(~p);
        if (weights[v] < minISetCost) minISetCost = weights[v];
        // If v has been unlocked, we need to see the literal 'y' that unlocked
        // its iset (for each unlocked iset), Since we need to include in the
        // new core and reasons all literals x1 .. xn that triggered x1 /\ ...
        // /\ xn ->(UP) ~y. The lookback process will then see x1 .. xn if
        // (unlockedIsetsOfVar[v].size() > 0)
        //	pathC += seeUnlockLits(v, minISetCost);
      } else if (isLazyPropCRef(confl)) {
        dom = true;
        if (isSoftLits(v)) insertSoftLitOrder(v);
        const uint32_t ridx = lazyPropIdx(confl);
        const uint32_t beg = lazyLkReasonHead[ridx], end = lazyLkReasonHead[ridx + 1];
        assert(beg < end && lazyLkReasonLits[beg] == p);
        for (uint32_t j = beg + 1; j < end; j++) {
          Lit q = lazyLkReasonLits[j];
          Var vv = var(q);
          assert(value(q) == l_False);
          if (level(vv) > 0 && !seen[vv]) {
            seen[vv] = 1;
            if (level(vv) > decisionLevel())
              pathC++;
            else {
              out_learnt.push(q);
              core.reasons.push(q);
            }
            if (VSIDS) varBumpActivity(vv, .1);
          }
        }
      } else {
        // Undo the minimum for a softLit p s.t. reason(p)!=CRef_Undef, and
        // therefore is not put in isets
        if (isSoftLits(v)) insertSoftLitOrder(v);
        if (clauseIsDom(confl)) dom = true;

        Clause& rc = ca[confl];
        if (!isSoftLits(v) || !hardened[v]) fixBinClauseOrder(rc);
        int nbSeen = 0;
        int resolventSize = pathC + out_learnt.size();
        LAM_PRINT(LOOKAHEAD, " see reason clause %d of %s \n", confl,
                  lit2str(p));
        for (int j = 1; j < rc.size(); j++) {
          Lit q = rc[j];
          Var vv = var(q);
          assert(value(q) == l_False);
          if (level(vv) > 0) {
            if (seen[vv])
              nbSeen++;
            else {
              seen[vv] = 1;
              LAM_PRINT(LOOKAHEAD, "  lookbackResetTrail: see lit %s\n",
                        lit2str(q));
              if (level(vv) > decisionLevel())
                pathC++;
              else {
                out_learnt.push(q);
                core.reasons.push(q);
              }
              if (VSIDS) varBumpActivity(vv, .1);
            }
          }
        }
        if (!resDone && nbSeen >= resolventSize) {
          assert(falseVar == var_Undef);
          reduceClause(confl, pathC, dom);
        }
      }
    } else if (nonLockedVar(v))
      insertSoftLitOrder(v);
    assigns[v] = l_Undef;
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
  falseLits.shrink(falseLits.size() - falseLitsRecord);
  if (lkPrefixActive) {
    lkCursor = 0;
    if (lkPrefixDead >= 32 && lkPrefixDead * 4 > (int)lkPrefixVar.size())
      compactLookaheadPrefix();
  }
  if (encLazy && lazyQhead > trailRecord) lazyQhead = trailRecord;
  lazyLkTouched = false;
  if (encLazyLkProp) lazyClearLkReasons();

  int lvl = 0;
  for (int i = 0; i < core.reasons.size(); i++) {
    Var v = var(core.reasons[i]);
    if (level(v) > lvl) lvl = level(v);
    seen[v] = 0;
  }
  core.level = lvl;
  assert(core.level <= decisionLevel());
  if (out_dom) *out_dom = dom;
}

void Solver::resetConflicts() {
  vec<Lit> conflLits;
  conflLits.clear();
  while (lastCores.size() > 0) {
    freeCores.push(lastCores.last());
    lastCores.pop();
  }

  for (int i = 0; i < activeCores.size(); i++) {
    LocalCore& c = localCores[activeCores[i]];
    for (int k = 0; k < c.coreLits.size(); k++) {
      Lit p = c.coreLits[k].lit;
      Var v = var(p);
      if (!seen[v]) {
        coresOfVar[v].clear();
        if (value(p) == l_False) countedWeight += weightsBckp[v] - weights[v];
        weights[v] = weightsBckp[v];
        hardenHeap.update(v);
        // Under -acdc-lk-order, update both activityLB and heap position immediately
        // after restoring weights[v] so orderHeapLookahead never violates its min-heap order.
        if (acdcLkValidHeap) {
          assert(v >= 0 && v < activityLB.size());
          double oldAct = activityLB[v];
          activityLB[v] = oldAct + (1 - oldAct) * stepSizeLB;
          if (isSoftLits(v)) orderHeapLookahead.update(v);
        }
        conflLits.push(p);
        seen[v] = 1;
      }
      assert(weights[v] == weightsBckp[v]);
    }
    // Only keep cores that did not use maxsat resolution soft clauses
    lastCores.push(activeCores[i]);
  }

  for (int i = 0; i < conflLits.size(); i++) {
    Var v = var(conflLits[i]);
    if (!acdcLkValidHeap) {
      assert(v >= 0 && v < activityLB.size());
      double oldAct = activityLB[v];
      // the two equations are equivalent, but the practical precision is
      // different activityLB[v] = stepSizeLB + (1-stepSizeLB)*oldAct;
      activityLB[v] = oldAct + (1 - oldAct) * stepSizeLB;
      insertSoftLitOrder(v);
      assert(activityLB[v] >= oldAct);
      orderHeapLookahead.increase(v);
    }
    seen[var(conflLits[i])] = 0;
  }

  activeCores.clear();
  lookaheadConflictCost = 0;
  varsInCores.clear();
  litsTobeAssigned.clear();
  coresTobeAssigned.clear();
  assignedVars.clear();

  if (countedWeight >= UB) softConflictFlag = true;

#ifndef NDEBUG
  for (int i = 0; i < allSoftLits.size(); i++)
    if (isSoftLits(var(allSoftLits[i]))) {
      if (weights[var(allSoftLits[i])] != weightsBckp[var(allSoftLits[i])])
        LAM_PRINT(LOOKAHEAD,
                  "c softlit %s, var %d, weights %" PRId64
                  ", weightsBckp %" PRId64 " \n",
                  lit2str(allSoftLits[i]), var(allSoftLits[i]),
                  weights[var(allSoftLits[i])],
                  weightsBckp[var(allSoftLits[i])]);
      assert(weights[var(allSoftLits[i])] == weightsBckp[var(allSoftLits[i])]);
    }
#endif
}

void Solver::resetConflicts_() {
  vec<Lit> conflLits;
  conflLits.clear();
  for (int i = 0; i < activeCores.size(); i++) {
    int core = activeCores[i];
    LocalCore& c = localCores[core];
    for (int k = 0; k < c.coreLits.size(); k++) {
      Lit p = c.coreLits[k].lit;
      Var v = var(p);
      if (!seen[v] && weights[v] < weightsBckp[v]) {
        coresOfVar[v].clear();
        weights[v] = weightsBckp[v];
        hardenHeap.update(v);
        // Keep orderHeapLookahead heap-valid after restoring weights[v].
        if (acdcLkValidHeap && isSoftLits(v)) orderHeapLookahead.update(v);
        conflLits.push(p);
        seen[v] = 1;
      }
      assert(weights[v] == weightsBckp[v]);
    }
    freeCores.push(core);
  }

  for (int i = 0; i < conflLits.size(); i++) {
    Var v = var(conflLits[i]);
    if (!acdcLkValidHeap) insertSoftLitOrder(v);
    seen[var(conflLits[i])] = 0;
  }

  activeCores.clear();
  lookaheadConflictCost = 0;
  varsInCores.clear();
  litsTobeAssigned.clear();
  coresTobeAssigned.clear();
  assignedVars.clear();
  for (int i = 0; i < unlockedVars.size(); i++)
    unlockCoreOfVar[unlockedVars[i]] = -1;
  unlockedVars.clear();

#ifndef NDEBUG
  for (int i = 0; i < allSoftLits.size(); i++)
    if (isSoftLits(var(allSoftLits[i])))
      assert(weights[var(allSoftLits[i])] == weightsBckp[var(allSoftLits[i])]);
#endif
}

void Solver::simplifyQuasiConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                                         int& out_lbd, bool* out_dom) {
  // Simplify conflict clause:
  int i, j;
  out_learnt.copyTo(analyze_toclear);
  if (ccmin_mode == 2) {
    uint32_t abstract_level = 0;

    /* Maintain an abstraction of levels involved in conflict. */
    for (i = 1; i < out_learnt.size(); i++)
      abstract_level |= abstractLevel(var(out_learnt[i]));

    for (i = j = 1; i < out_learnt.size(); i++)
      if (reason(var(out_learnt[i])) == CRef_Undef ||
          !litRedundant(out_learnt[i], abstract_level, out_dom))
        out_learnt[j++] = out_learnt[i];
  } else if (ccmin_mode == 1) {
    for (i = j = 1; i < out_learnt.size(); i++) {
      Var x = var(out_learnt[i]);

      if (reason(x) == CRef_Undef)
        out_learnt[j++] = out_learnt[i];
      else {
        CRef rx = reason(var(out_learnt[i]));
        Clause& c = ca[rx];
        if (isSoftLits(x) && hardened[x]) c[0] = out_learnt[i];
        bool kept = false;
        for (int k = c.size() == 2 ? 0 : 1; k < c.size(); k++)
          if (!seen[var(c[k])] && level(var(c[k])) > 0) {
            out_learnt[j++] = out_learnt[i];
            kept = true;
            break;
          }
        if (!kept && out_dom && clauseIsDom(rx)) *out_dom = true;
      }
    }
  } else
    i = j = out_learnt.size();

  max_literals += out_learnt.size();
  out_learnt.shrink(i - j);
  tot_literals += out_learnt.size();

  out_lbd = computeLBD(out_learnt);
  if (out_lbd <= tier2_lbd_cut &&
      out_learnt.size() <= 35)  // Try further minimization?
    if (binResMinimize(out_learnt, out_dom))
      out_lbd = computeLBD(out_learnt);  // Recompute LBD if minimized.

  // Find correct backtrack level:
  if (out_learnt.size() == 1)
    out_btlevel = 0;
  else {
    int max_i = 1;
    // Find the first literal assigned at the next-highest level:
    for (int i = 2; i < out_learnt.size(); i++)
      if (level(var(out_learnt[i])) > level(var(out_learnt[max_i]))) max_i = i;
    // Swap-in this literal at index 1:
    Lit p = out_learnt[max_i];
    out_learnt[max_i] = out_learnt[1];
    out_learnt[1] = p;
    out_btlevel = level(var(p));
  }

  if (VSIDS) {
    add_tmp.clear();
  }
  for (int j = 0; j < analyze_toclear.size(); j++)
    seen[var(analyze_toclear[j])] = 0;  // ('seen[]' is now cleared)
}

void Solver::analyzeQuasiSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                      int& out_lbd, bool* out_dom) {
  int pathC = 0;
  Lit p = lit_Undef;
  vec<Lit> c2;
  CRef confl;
  bool dom = false;
  // Generate conflict clause:
  out_learnt.push();  // (leave room for the asserting literal)
  int index = trail.size() - 1;
  assert(countedWeight + lookaheadConflictCost < UB);
  int debutFalse =
      falseLits_lim.size() > 0 ? falseLits_lim[0] : falseLits.size();
  int nbFalseLits = falseLits.size();
  int maxConflLevel =
      (falseLits.size() > 0) ? level(var(falseLits[nbFalseLits - 1])) : 0;

  /* Join core.reason */
  for (int i = 0; i < activeCores.size(); i++) {
    int core = activeCores[i];
    if (localCores[core].weight > 0) {
      if (localCores[core].domDerived) dom = true;
      seeReasons(falseLits, maxConflLevel, localCores[core].reasons);
    }
  }

  for (int a = nbFalseLits; a < falseLits.size(); a++)
    seen[var(falseLits[a])] = 0;

  for (int a = debutFalse; a < falseLits.size(); a++) {
    Var v = var(falseLits[a]);
    assert(level(v) > 0);
    if (!seen[v] && !redundantLit(falseLits[a])) {
      seen[v] = 1;
      if (level(v) >= maxConflLevel)
        pathC++;
      else
        out_learnt.push(falseLits[a]);
    }
  }

  falseLits.shrink(falseLits.size() - nbFalseLits);
  assert(pathC > 0 || maxConflLevel == 0);
  if (maxConflLevel == 0) {
    assert(pathC == 0);
    out_btlevel = 0;
    out_lbd = 0;
    out_learnt.clear();
    if (out_dom) *out_dom = dom;
    return;
  }
  while (pathC > 0) {
    while (!seen[var(trail[index--])]);
    p = trail[index + 1];
    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    // sign(p) returns the last bit of p. p is positive iff sign(p)= 0 or false
    // p should not be UIP if it is a negative auxi literal (i.e., if it
    // represents a false soft clause) if (pathC == 0 && !(isSoftLits(var(p)) &&
    // sign(p))) if (pathC == 0 && !(isSoftLits(var(p))))
    if (pathC == 0) break;

    bool hardenedLit = isSoftLits(p) && hardened[var(p)];
    bool fromHarden = false;
    if (hardenedLit) {
      assert(isSoftLits(p) || isSoftLits(~p));
      const bool hDom = clauseIsDom(confl);
      if (hDom) dom = true;
      Clause& c = ca[confl];
      c[0] = p;
      int lbd = computeLBD(c);
      // Virtual clause, need to be created
      if (lbd <= tier2_lbd_cut) {
        fromHarden = true;
        // Important to make a copy, since alloc may reallocate 'c'
        getClauseLits(c, c2);
        confl = ca.alloc(c2, true);
        if (hDom) ca[confl].setDomDerived(true);
        attachClause(confl);
      } else {
        for (int j = 1; j < c.size(); j++) {
          Lit q = c[j];
          Var v = var(q);
          if (level(v) > 0) {
            if (!seen[v] && !redundantLit(q)) {
              seen[v] = 1;
              if (level(v) >= maxConflLevel)
                pathC++;
              else
                out_learnt.push(q);
            }
          }
        }
      }
    }

    if (!hardenedLit || fromHarden) {
      assert(confl != CRef_Undef);  // (otherwise should be UIP)
      if (clauseIsDom(confl)) dom = true;
      Clause& c = ca[confl];
      fixBinClauseOrder(c);

      updateClauseUse(confl, fromHarden);
      assert(!fromHarden || c.mark() == CORE || c.mark() == TIER2);

      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];

        if (!seen[var(q)] && level(var(q)) > 0 && !redundantLit(q)) {
          seen[var(q)] = 1;
          if (level(var(q)) >= maxConflLevel) {
            pathC++;
          } else
            out_learnt.push(q);
        }
      }
    }
  }
  out_learnt[0] = ~p;

  simplifyQuasiConflictClause(out_learnt, out_btlevel, out_lbd, &dom);
  softLiterals += out_learnt.size();
  assert(out_btlevel > 0 || out_learnt.size() == 1);

  if (out_lbd > core_lbd_cut) getAllUIP(out_learnt, out_btlevel, out_lbd, &dom);
  if (out_dom) *out_dom = dom;
}

bool Solver::hardenFromQuasiSoftConflict() { return true; }

bool Solver::fixByLookahead(vec<Lit>& out_learnt, bool dom) {
  bool reset = false;
  int btlevel, lbd;
  nbFixedByLH++;
  for (int i = 1; i < out_learnt.size(); i++) seen[var(out_learnt[i])] = 1;
  simplifyQuasiConflictClause(out_learnt, btlevel, lbd, &dom);
  cancelUntil(btlevel);
  if (out_learnt.size() == 1)
    uncheckedEnqueue(out_learnt[0]);
  else {
    // Learnt a new clause:
    CRef cr = ca.alloc(out_learnt, true);
    ca[cr].set_lbd(lbd);
    if (dom) ca[cr].setDomDerived(true);
    if (lbd <= core_lbd_cut) {
      learnts_core.push(cr);
      ca[cr].mark(CORE);
      ca[cr].touched() = conflicts;
    } else if (lbd <= tier2_lbd_cut) {
      learnts_tier2.push(cr);
      ca[cr].mark(TIER2);
      ca[cr].touched() = conflicts;
    } else {
      learnts_local.push(cr);
    }
    claBumpActivity(ca[cr]);
    attachClause(cr);
    uncheckedEnqueue(out_learnt[0], cr);
  }
  return reset;
}

void Solver::cleanCores() {
  int i, j;
  for (i = 0, j = 0; i < lastCores.size(); i++) {
    int core = lastCores[i];
    if (localCores[core].level <= decisionLevel())
      lastCores[j++] = core;
    else
      freeCores.push(core);
  }
  lastCores.shrink(i - j);
}

/* For each soft clause of the form 1 2 3, create a new variable non decisional
 * v and add a hard equivalence v <--> 1 2 3, meaning:
 * add a hard clause (-v 1 2 3) then add 3 hard clauses (v -1), (v -2), (v -3).
 */
void Solver::addHardClausesForSoftClauses() {
  vec<Lit> lits;
  int nbUnitSoft = 0, nbNonUnitSoft = 0;
  hardSoftClauses.clear();
  nbOriginalVars = nVars();
  // WMaxACDC (C41, step 2): the constraints, before the soft literals exist
  // (as MaxACDC's hook in MaxCDCL); not in the solvers of the lexicographic
  // hardening stages. A conflict of their units at level 0 means that the
  // hard clauses have no model: ok is false, and initialization() stops.
  if ((encOn || encLazy) && !isBMOHardenMode) {
    encInit();
    if (!ok) return;
  }
  unitSoftLits.clear();
  nonUnitSoftLits.clear();
  assert(allSoftLits.size() == 0);
  allSoftLits.clear();
  int i2 = 0;
  for (int i = 0; i < softClauses.size(); i++) {
    lits.clear();
    Clause& c = ca[softClauses[i]];
    int sat = 0;
    for (int j = 0; j < c.size(); j++) {
      if (value(c[j]) == l_Undef)
        lits.push(c[j]);
      else if (value(c[j]) == l_True)
        sat = 1;
    }
    if (sat == 0) {
      if (lits.size() == 0)
        solutionCost += weightsBckp[i];
      else {
        Lit p = lits[0];
        Var v = var(p);
        // If another soft clause exists for the same literal, just accumulate
        // weights
        if (lits.size() == 1) {
          // If maintains polarity, just accumulate
          if (v < softLits.size() && softLits[v] == p)
            weights[v] += weightsBckp[i];
          // If changes polarity
          else if (v < softLits.size() && softLits[v] == ~p) {
            // If weight is not surpassed, keep polarity
            if (weights[v] > weightsBckp[i]) {
              solutionCost += weightsBckp[i];
              weights[v] -= weightsBckp[i];
            }
            // Otherwise switch polarity
            else {
              solutionCost += weights[v];
              weights[v] = weightsBckp[i] - weights[v];
              assert(toInt(p) >= 0);
              softLits[v] = p;
            }
          } else {
            declareSoftLit(p, true, weightsBckp[i]);
            nbUnitSoft++;
          }
        }
        // If no unit soft clause, or another unit soft clause exists for the
        // negated literal, introduce new softLit
        else {
          assert(lits.size() > 1);
          nbNonUnitSoft++;
          Lit p = createHardClausesFromLits(lits, weightsBckp[i]);
          allSoftLits.push(p);
          softClauses[i2++] = softClauses[i];
        }
      }
    }
  }
  int i = 0, j = 0;
  for (; i < unitSoftLits.size(); i++) {
    Lit p = unitSoftLits[i];
    Var v = var(p);
    if (weights[v] == 0) {
      softLits[v] = lit_Undef;
      nSoftLits--;
      nbUnitSoft--;
    } else {
      unitSoftLits[j++] =
          softLits[var(unitSoftLits[i])];  // The polarity might have changed
      allSoftLits.push(softLits[var(unitSoftLits[i])]);
    }
  }
  unitSoftLits.shrink(i - j);
  printf(
      "c nb soft clauses and lits: %d, %d, of which %d unit, %d nonUnit and "
      "solution cost %" PRId64 "\n",
      softClauses.size(), nbUnitSoft + nbNonUnitSoft, nbUnitSoft, nbNonUnitSoft,
      solutionCost);
  assert(nSoftLits == allSoftLits.size());
  weights.copyTo(weightsBckp);

  for (int i = 0; i < softClauses.size(); i++) {
    CRef cr = softClauses[i];
    ca[cr].mark(1);
    ca.free(cr);
  }
  softClauses.clear();
  checkGarbage();
}

void Solver::insertSoftLitOrder(Var x) {
  if (lkPrefixActive && x < (int)lkPrefixPos.size() && lkPrefixPos[x] >= 0) return;
  if (!orderHeapLookahead.inHeap(x) && (isSoftLits(x)))
    orderHeapLookahead.insert(x);
}

void Solver::removeLearntClauses() {
  for (int i = 0; i < learnts_local.size(); i++) removeClause(learnts_local[i]);
  learnts_local.clear();
  for (int i = 0; i < learnts_tier2.size(); i++) removeClause(learnts_tier2[i]);
  learnts_tier2.clear();
  for (int i = 0; i < learnts_core.size(); i++) removeClause(learnts_core[i]);

  assert(hardens.size() == 0);

  for (int i = 0; i < PBC.size(); i++) removeClause(PBC[i]);
  PBC.clear();
  CCPBadded = false;

  for (int i = 0; i < isetClauses.size(); i++) removeClause(isetClauses[i]);
  isetClauses.clear();

  learnts_core.clear();
  watches.cleanAll();
  watches_bin.cleanAll();
  checkGarbage();

  dynVars.clear();
  for (int i = nVars() - 1; i >= staticNbVars; i--) {
    decision[i] = false;
    dynVars.push(i);
  }
}

void Solver::checkSolution() {
#ifndef NDEBUG
  assert(checkSolution_() == true);
#endif
}

bool Solver::checkSolution_() {
  for (int i = 0; i < nVars(); i++) assert(!decision[i] || value(i) != l_Undef);

  int64_t weight = 0;
  for (int i = 0; i < allSoftLits.size(); i++) {
    if (isSoftLits(var(allSoftLits[i])) && value(allSoftLits[i]) == l_False) {
      weight += weightsBckp[var(allSoftLits[i])];
    }
  }
  if (weight != countedWeight) {
    printf("c error in weight, real weight: %" PRId64
           ", recorded weight: %" PRId64 "\n",
           weight, countedWeight);
    return false;
  }

  bool all_clauses_sat = true;
  for (int i = 0; i < clauses.size(); i++) {
    if (!removed(clauses[i]) && !satisfied(ca[clauses[i]], true)) {
      all_clauses_sat = false;
      printf("c clause %d non-satisfied: ", clauses[i]);
      Clause& c = ca[clauses[i]];
      for (int j = 0; j < c.size(); j++) {
        printf(" %d ", toInt(c[j]));
      }
      printf("\n");
    }
  }

  return all_clauses_sat;
}

/* For a set of literals 1 2 3, create a new soft lit x and create hard clauses
 * encoding x <-> 1 2 3 (-x 1 2 3, x -1, x -2, x -3) */
Lit Solver::createHardClausesFromLits(vec<Lit>& lits, int64_t weight) {
  Var vv = newVar(false, false);
  Lit pp = mkLit(vv);
  declareSoftLit(pp, false, weight);

  lits.push(~pp);
  CRef cr = ca.alloc(lits, false);
  clauses.push(cr);
  attachClause(cr);

  lits.pop();
  vec<Lit> ps;
  ps.clear();
  ps.push(pp);
  ps.push();  // leave a room for the second literal
  for (int ii = 0; ii < lits.size(); ii++) {
    ps[1] = ~lits[ii];
    CRef cr = ca.alloc(ps, false);
    clauses.push(cr);
    attachClause(cr);
    imply[toInt(lits[ii])] = pp;
  }
  return pp;
}

struct unitSoftLits_lt {
  vec2<Lit, vec<Lit>>& conflictLits;
  unitSoftLits_lt(vec2<Lit, vec<Lit>>& conflictLits_)
      : conflictLits(conflictLits_) {}
  bool operator()(Lit l1, Lit l2) {
    return conflictLits[l1].size() < conflictLits[l2].size();
  }
};

void Solver::partitionAMO() {
  vec<Lit> candidateLits;
  int i, j;

  assert(nSoftLits == allSoftLits.size());
  for (int i = 0; i < nSoftLits; i++) {
    Var vv = var(allSoftLits[i]);
    if (value(vv) == l_Undef) candidateLits.push(~softLits[vv]);
  }

  sort(candidateLits, LitOrderPartitionInverse(weights, conflictLits));

  // Find the partition
  for (int ii = 0; ii < candidateLits.size(); ii++) {
    Lit pii = candidateLits[ii];
    if (!seen[var(pii)]) {
      vec<Lit> visited;
      int newAmo = amos.size();
      amos.init(newAmo);
      amos[newAmo].push(pii);
      seen[var(pii)] = 1;
      vec<Lit>& mutex = conflictLits[pii];
      sort(mutex, LitOrderPartitionInverse(weights, conflictLits));
      for (i = 0; i < mutex.size(); i++) {
        visited.push(mutex[i]);
        softVarLocked[var(mutex[i])]++;
      }

      for (i = 0; i < mutex.size(); i++) {
        if (!seen[var(mutex[i])] && value(mutex[i]) == l_Undef &&
            softVarLocked[var(mutex[i])] == amos[newAmo].size()) {
          amos[newAmo].push(mutex[i]);
          seen[var(mutex[i])] = 1;
          const vec<Lit>& lits = conflictLits[mutex[i]];
          for (j = 0; j < lits.size(); j++) {
            Lit q = lits[j];
            softVarLocked[var(q)]++;
            if (softVarLocked[var(q)] == 1) visited.push(q);
          }
        }
      }
      for (i = 0; i < visited.size(); i++) softVarLocked[var(visited[i])] = 0;
    }
  }

  for (int i = 0; i < nSoftLits; i++) {
    Var vv = var(allSoftLits[i]);
    assert(value(vv) != l_Undef || seen[vv]);
    seen[vv] = 0;
  }

  printf("c amos %d, lits %d\n", amos.size(), candidateLits.size());
}

void Solver::desactivateSoftLits() {
  for (int i = 0; i < allSoftLits.size(); i++)
    softLits[var(allSoftLits[i])] = lit_Undef;
}

void Solver::activateSoftLits() {
  for (int i = 0; i < allSoftLits.size(); i++) {
    assert(toInt(allSoftLits[i]) >= 0);
    softLits[var(allSoftLits[i])] = allSoftLits[i];
  }
}

void Solver::addConflictLit(Lit p, Lit q) {
  int i;
  vec<Lit>& lits1 = conflictLits[p];
  for (i = 0; i < lits1.size(); i++)
    if (lits1[i] == q) break;
  if (i == lits1.size()) lits1.push(q);
  vec<Lit>& lits2 = conflictLits[q];
  for (i = 0; i < lits2.size(); i++)
    if (lits2[i] == p) break;
  if (i == lits2.size()) lits2.push(p);
}

// WMaxACDC (C46, step 3): the gap streams of findAMOs's sets. A stream starts from the position -1; each
// position x follows as x - previous - 1, in 7-bit groups, the high bit set on all but the last byte. The
// byte vectors grow by a quarter, so that their spare room stays small.
static inline void amoPut(std::vector<uint8_t>& v, uint32_t g) {
  if (v.size() + 5 > v.capacity()) v.reserve(std::max(v.size() + 5, v.capacity() + v.capacity() / 4 + 16));
  while (g >= 0x80) {
    v.push_back((uint8_t)(g | 0x80));
    g >>= 7;
  }
  v.push_back((uint8_t)g);
}
struct AmoCursor {  // reads a gap stream in increasing order
  const uint8_t *p, *end;
  int64_t x = -1;
  AmoCursor(const std::vector<uint8_t>& v) : p(v.data()), end(v.data() + v.size()) {}
  bool next() {  // false at the end; otherwise x is the next position
    if (p == end) return false;
    uint32_t g = 0;
    int shift = 0;
    for (;;) {
      uint8_t b = *p++;
      g |= (uint32_t)(b & 0x7f) << shift;
      if (!(b & 0x80)) break;
      shift += 7;
    }
    x += (int64_t)g + 1;
    return true;
  }
};

// WMaxACDC (C46, step 3): the set at position k as a bitmap, once its gaps would take more bytes than the bitmap.
void Solver::amoToBitmap(int k) {
  AmoSet& s = amoSets[k];
  s.bits.assign(amoWords, 0);
  for (const std::vector<uint8_t>* v : {&s.block, &s.tail}) {
    AmoCursor c(*v);
    while (c.next()) s.bits[c.x >> 6] |= (uint64_t)1 << (c.x & 63);
  }
  std::vector<uint8_t>().swap(s.block);
  std::vector<uint8_t>().swap(s.tail);
  amoBitmaps++;
}

// WMaxACDC (C46, step 3): adds j, the position of the literal being probed (findAMOs, with -acdc-encode), to the set
// of a partner its probe found, at position k. The probes run in increasing order, so j is larger than every
// position added to that tail before. Each pair is added once to each of its two sets, so a set never holds a
// position twice.
void Solver::amoAppend(int k, uint32_t j) {
  AmoSet& s = amoSets[k];
  s.count++;
  if (!s.bits.empty()) {
    s.bits[j >> 6] |= (uint64_t)1 << (j & 63);
    return;
  }
  assert(s.tail.empty() || j > s.tailLast);
  amoPut(s.tail, s.tail.empty() ? j : j - s.tailLast - 1);
  s.tailLast = j;
  // C46, step 2c: a bitmap once the set holds more than 2 amoWords positions (about 1/32 of them), where step 2's
  // arrays turned into bitmaps; the gaps alone waited until about 1/8, and the denser sets of mpe grew longer
  if (s.count > 2 * amoWords || s.block.size() + s.tail.size() > amoWords * sizeof(uint64_t)) amoToBitmap(k);
}

// WMaxACDC (C46, step 3): at the probe of the soft literal at position k, its new partners (amoNew) join its set:
// sorted, merged with the tail (the positions that earlier probes added, all smaller than k), and written as the
// block. Positions added later go to the tail again.
void Solver::amoMergeProbe(int k) {
  AmoSet& s = amoSets[k];
  std::sort(amoNew.begin(), amoNew.end());
  s.count += (uint32_t)amoNew.size();
  if (!s.bits.empty()) {
    for (uint32_t x : amoNew) s.bits[x >> 6] |= (uint64_t)1 << (x & 63);
    return;
  }
  assert(s.block.empty());  // the block is written only here, at the literal's own probe
  amoTmp.clear();
  AmoCursor c(s.tail);
  while (c.next()) amoTmp.push_back((uint32_t)c.x);
  amoMerged.resize(amoTmp.size() + amoNew.size());
  std::merge(amoTmp.begin(), amoTmp.end(), amoNew.begin(), amoNew.end(), amoMerged.begin());
  std::vector<uint8_t>().swap(s.tail);
  if (amoMerged.size() > 2 * amoWords) {  // C46, step 2c: dense, so straight to the bitmap
    s.bits.assign(amoWords, 0);
    for (uint32_t x : amoMerged) s.bits[x >> 6] |= (uint64_t)1 << (x & 63);
    amoBitmaps++;
    return;
  }
  s.block.reserve(amoMerged.size() + amoMerged.size() / 4 + 16);
  int64_t prev = -1;
  for (uint32_t x : amoMerged) {
    amoPut(s.block, (uint32_t)(x - prev - 1));
    prev = x;
  }
  if (s.block.size() > amoWords * sizeof(uint64_t)) amoToBitmap(k);
}

// WMaxACDC (C46, steps 2 and 3): calls f on every partner of the soft literal at position k, in increasing order:
// the two gap streams merged, or the bitmap.
template <class F>
void Solver::amoForEach(int k, F f) const {
  const AmoSet& s = amoSets[k];
  if (s.bits.empty()) {
    AmoCursor a(s.block), b(s.tail);
    bool ha = a.next(), hb = b.next();
    while (ha || hb) {
      if (hb && (!ha || b.x < a.x)) {
        f((uint32_t)b.x);
        hb = b.next();
      } else {
        f((uint32_t)a.x);
        ha = a.next();
      }
    }
    return;
  }
  for (size_t w = 0; w < s.bits.size(); w++)
    for (uint64_t b = s.bits[w]; b; b &= b - 1) f((uint32_t)(w * 64 + __builtin_ctzll(b)));
}

// WMaxACDC (C46, step 2): partitionAMO on findAMOs's sets (-acdc-encode). The same greedy, but the partners of
// a seed enter its sort in the order of their positions, not in the order in which the probes found them.
void Solver::partitionAMOSets() {
  vec<Lit> candidateLits;
  int i;

  assert(nSoftLits == allSoftLits.size());
  for (int i = 0; i < nSoftLits; i++) {
    Var vv = var(allSoftLits[i]);
    if (value(vv) == l_Undef) candidateLits.push(~softLits[vv]);
  }

  AmoSetOrder order(weights, amoSets, amoPos);
  sort(candidateLits, order);

  for (int ii = 0; ii < candidateLits.size(); ii++) {
    Lit pii = candidateLits[ii];
    if (!seen[var(pii)]) {
      vec<Lit> visited, mutex;
      int newAmo = amos.size();
      amos.init(newAmo);
      amos[newAmo].push(pii);
      seen[var(pii)] = 1;
      amoForEach(amoPos[var(pii)], [&](uint32_t x) { mutex.push(~allSoftLits[x]); });
      sort(mutex, order);
      for (i = 0; i < mutex.size(); i++) {
        visited.push(mutex[i]);
        softVarLocked[var(mutex[i])]++;
      }

      for (i = 0; i < mutex.size(); i++) {
        if (!seen[var(mutex[i])] && value(mutex[i]) == l_Undef &&
            softVarLocked[var(mutex[i])] == amos[newAmo].size()) {
          amos[newAmo].push(mutex[i]);
          seen[var(mutex[i])] = 1;
          amoForEach(amoPos[var(mutex[i])], [&](uint32_t x) {
            Lit q = ~allSoftLits[x];
            softVarLocked[var(q)]++;
            if (softVarLocked[var(q)] == 1) visited.push(q);
          });
        }
      }
      for (i = 0; i < visited.size(); i++) softVarLocked[var(visited[i])] = 0;
    }
  }

  for (int i = 0; i < nSoftLits; i++) {
    Var vv = var(allSoftLits[i]);
    assert(value(vv) != l_Undef || seen[vv]);
    seen[vv] = 0;
  }

  printf("c amos %d, lits %d\n", amos.size(), candidateLits.size());
}

bool Solver::findAMOs() {
  CRef confl;
  int nbConflLits = 0, nbFailedLits = 0;
  int i, j;

  const bool useAmoSets = encOn || encLazy;
  // WMaxACDC (C46, step 2): with -acdc-encode / -acdc-lazy the lists of the independent-set step are freed here,
  // since the pairs go to amoSets; without it they are emptied and kept, as in WMaxCDCL
  for (int i = 0; i < nVars(); i++) {
    conflictLits[mkLit(i, true)].clear(useAmoSets);
    conflictLits[mkLit(i, false)].clear(useAmoSets);
  }

  // WMaxACDC (C44, 22 Nov): with the constraints, a soft literal can have
  // thousands of partners (90 million pairs on mpe's random-net-50-5_network-2),
  // and addConflictLit's two scans cost time quadratic in the length of a list
  // (208 s there). Every addition puts q in conflictLits[p] and p in
  // conflictLits[q], so q is in conflictLits[p] exactly when p is in
  // conflictLits[q]; one mark per pass replaces both scans and gives the same
  // lists in the same order, so the search does not change. Only with
  // -acdc-encode / -acdc-lazy, so that the run without switches stays WMaxCDCL 2026.
  // C46, step 2: the lists are amoSets (above), and the mark is per position.
  vec<int> amoMark;
  if (useAmoSets) {
    amoWords = ((size_t)nSoftLits + 63) / 64;
    amoBitmaps = 0;
    amoSets.assign(nSoftLits, AmoSet());
    amoPos.clear();
    amoPos.growTo(nVars(), -1);
    for (int k = 0; k < nSoftLits; k++) amoPos[var(allSoftLits[k])] = k;
    amoMark.growTo(nSoftLits, -1);
  }

  const bool useLazyPre = encLazy && encLazyPreProp;
  if (useLazyPre && lazyCheck(false)) return false;
  setTrailRecord();
  vec<Lit> trueLits;
  for (i = 0; i < nSoftLits; i++) {
    Lit p = allSoftLits[i];
    if (value(p) != l_Undef) continue;
    simpleUncheckEnqueue(~p);
    confl = simplePropagateForAMO(trueLits, useLazyPre);
    if (confl != CRef_Undef || softConflictFlag) {
      cancelUntilTrailRecord();
      softConflictFlag = false;
      uncheckedEnqueue(p);
      if (propagate() != CRef_Undef || softConflictFlag ||
          (useLazyPre && lazyCheck(false))) {
        return false;
      }
      setTrailRecord();
      nbFailedLits++;
    } else {
      if (trueLits.size() > 0) {
        nbConflLits += trueLits.size();
        if (useAmoSets) {  // C46, steps 2 and 3: p is allSoftLits[i], at position i
          amoForEach(i, [&](uint32_t x) { amoMark[x] = i; });
          amoNew.clear();
          for (j = 0; j < trueLits.size(); j++) {
            const int kq = amoPos[var(trueLits[j])];
            if (amoMark[kq] == i) continue;
            amoMark[kq] = i;
            amoNew.push_back((uint32_t)kq);
            amoAppend(kq, (uint32_t)i);
          }
          if (!amoNew.empty()) amoMergeProbe(i);
        } else
          for (j = 0; j < trueLits.size(); j++)
            addConflictLit(~p, ~trueLits[j]);
      }
      cancelUntilTrailRecord();
    }
    trueLits.clear();
  }
  printf("c mutexes %d, nbFailedLits %d, \n", nbConflLits, nbFailedLits);

  if (useAmoSets) {  // C46, steps 2 and 3: the sizes printed, then the groups
    uint64_t entries = 0, bytes = 0;
    for (const AmoSet& s : amoSets) {
      entries += s.count;
      bytes += s.block.capacity() + s.tail.capacity() + s.bits.size() * sizeof(uint64_t);
    }
    printf("c amo sets: %" PRIu64 " entries, %" PRIu64 " bitmaps of %d positions, %" PRIu64 " bytes\n", entries,
           amoBitmaps, nSoftLits, bytes);
    std::vector<uint32_t>().swap(amoNew);
    std::vector<uint32_t>().swap(amoTmp);
    std::vector<uint32_t>().swap(amoMerged);
    partitionAMOSets();
    std::vector<AmoSet>().swap(amoSets);
    amoPos.clear(true);
  } else
    partitionAMO();

  conflictLits.clear(true);

  return true;
}

void Solver::simpleuncheckedEnqueueForLK(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var v = var(p);
  // this makes a lbool object whose value is sign(p)
  assigns[v] = lbool(!sign(p));
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  trail.push_(p);
}

CRef Solver::simplepropagateForLK() {
  falseVar = var_Undef;
  CRef confl = CRef_Undef;
  int num_props = 0;
  watches.cleanAll();
  watches_bin.cleanAll();
  while (qhead < trail.size()) {
    Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.
    vec<Watcher>& ws = watches[p];
    Watcher *i, *j, *end;
    num_props++;
    // First, Propagate binary clauses
    vec<Watcher>& wbin = watches_bin[p];

    for (int k = 0; k < wbin.size(); k++) {
      Lit imp = wbin[k].blocker;
      if (value(imp) == l_False) {
        binConfl[0] = ~p;
        binConfl[1] = imp;
        binConflDom = clauseIsDom(wbin[k].cref);
        return CRef_Bin;
        //	return wbin[k].cref;
      }
      if (value(imp) == l_Undef) {
        simpleuncheckedEnqueueForLK(imp, wbin[k].cref);
        if (isSoftLits(var(imp)) && value(softLits[var(imp)]) == l_False &&
            !softVarLocked[var(imp)]) {
          falseVar = var(imp);
          return CRef_Undef;
        }
      }
    }
    for (i = j = (Watcher*)ws, end = i + ws.size(); i != end;) {
      // Try to avoid inspecting the clause:
      Lit blocker = i->blocker;
      if (value(blocker) == l_True) {
        *j++ = *i++;
        continue;
      }
      // Make sure the false literal is data[1]:
      CRef cr = i->cref;
      Clause& c = ca[cr];
      Lit false_lit = ~p;
      if (c[0] == false_lit) c[0] = c[1], c[1] = false_lit;
      assert(c[1] == false_lit);
      // If 0th watch is true, then clause is already satisfied.
      // However, 0th watch is not the blocker, make it blocker using a new
      // watcher w why not simply do i->blocker=first in this case?
      Lit first = c[0];
      //  Watcher w     = Watcher(cr, first);
      if (first != blocker && value(first) == l_True) {
        i->blocker = first;
        *j++ = *i++;
        continue;
      }
      assert(c.lastPoint() >= 2);
      if (c.lastPoint() > c.size()) c.setLastPoint(2);
      for (int k = c.lastPoint(); k < c.size(); k++) {
        if (value(c[k]) != l_False) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          c.setLastPoint(k + 1);
          goto NextClause;
        }
      }
      for (int k = 2; k < c.lastPoint(); k++) {
        if (value(c[k]) != l_False) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          Watcher w = Watcher(cr, first);
          i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(w);
          c.setLastPoint(k + 1);
          goto NextClause;
        }
      }
      // Did not find watch -- clause is unit under assignment:
      i->blocker = first;
      *j++ = *i++;
      if (value(first) == l_False) {
        confl = cr;
        qhead = trail.size();
        // Copy the remaining watches:
        while (i < end) *j++ = *i++;
      } else {
        simpleuncheckedEnqueueForLK(first, cr);
        if (isSoftLits(var(first)) && value(softLits[var(first)]) == l_False &&
            !softVarLocked[var(first)]) {
          qhead = trail.size();
          // Copy the remaining watches:
          while (i < end) *j++ = *i++;
          falseVar = var(first);
        }
      }
    NextClause:;
    }
    ws.shrink(i - j);
  }
  lk_propagations += num_props;
  return confl;
}

Var Solver::pickHardenVar() {
  Var v = hardenHeap.empty() ? var_Undef : hardenHeap[0];
  while (v != var_Undef && (value(v) != l_Undef || !isSoftLits(v))) {
    hardenHeap.removeMin();
    v = hardenHeap.empty() ? var_Undef : hardenHeap[0];
  }
  return v;
}

// Return true iff some hardenning has happened
bool Solver::harden() {
  assert(lookaheadConflictCost + countedWeight < UB);

  bool first = true;
  vec<Lit> learnt_clause;
  int backtrack_level, lbd;
  int64_t lb = UB - countedWeight - lookaheadConflictCost;
  Var v = pickHardenVar();
  CRef cr = CRef_Undef;

  while (v != var_Undef && weights[v] >= lb) {
    assert(value(v) == l_Undef);
    if (first) {
      nbHardens++;
      bool hardenDom = false;
      analyzeQuasiSoftConflict(learnt_clause, backtrack_level, lbd, &hardenDom);
      if (learnt_clause.size() > 0) {
        Lit p = learnt_clause[0];
        if (level(var(p)) < decisionLevel()) cancelUntil(level(var(p)));
        assert(level(var(p)) == decisionLevel());

        vec<Lit> hCl;
        hCl.push();
        for (int i = 0; i < learnt_clause.size(); i++)
          hCl.push(learnt_clause[i]);
        cr = ca.alloc(hCl, true);
        if (hardenDom) ca[cr].setDomDerived(true);
        hardens.push(cr);
      } else {
        cancelUntil(0);
      }
      first = false;
    }
    Lit p = softLits[v];
    uncheckedEnqueue(p, cr);
    if (cr != CRef_Undef) hardened[v] = true;
    fixedByHardens++;
    v = pickHardenVar();
  }
  return !first;
}

void Solver::cleanClausesForNewVars(vec<CRef>& cs) {
  int i, j;
  for (i = j = 0; i < cs.size(); i++) {
    CRef cr = cs[i];
    Clause& c = ca[cr];
    bool sat = false;
    if (c.mark() != 1) {
      for (int ii = 0; ii < c.size(); ii++) {
        Lit p = c[ii];
        if (value(p) == l_True || dynVar(var(p))) {
          sat = true;
          break;
        }
      }
      if (sat)
        removeClause(cr);
      else
        cs[j++] = cr;
    }
  }
  cs.shrink(i - j);
}

void Solver::collectDynVars() {
  cleanClausesForNewVars(learnts_core);
  cleanClausesForNewVars(learnts_tier2);
  cleanClausesForNewVars(learnts_local);
  checkGarbage();
  dynVars.clear();
  int i;
  for (i = nVars() - 1; i >= staticNbVars; i--) {
    if (seen[i])
      seen[i] = 0;
    else if (value(i) == l_Undef) {
      dynVars.push(i);
      decision[i] = false;
    }
  }
  rebuildOrderHeap();
}

Var Solver::newAuxiVar(bool sign) {
  if (dynVars.size() > 0) {
    int v = dynVars.last();
    dynVars.pop();
    Lit p = mkLit(v);
    watches_bin[p].clear();
    watches_bin[~p].clear();
    watches[p].clear();
    watches[~p].clear();
    imply[toInt(p)] = lit_Undef;
    imply[toInt(~p)] = lit_Undef;
    decision[v] = false;
    assigns[v] = l_Undef;

    softLits[v] = lit_Undef;
    activityLB[v] = 0;
    weights[v] = 0;
    softVarLocked[v] = false;

    score[v] = 0;
    tmp_score[v] = 0;
    flip_time[v] = 0;
    tabu_sattime[v] = 0;
    assignsLS[v] = false;
    inClauses[p].clear();
    inClauses[~p].clear();
    neibors[v].clear();
    unsatSVidx[v] = -1;
    arm_n_picks[v] = 0;
    Vsoft[v] = 1;
    coresOfVar[v].clear();
    hardened[v] = false;
    unlockCoreOfVar[v] = -1;
    amosOfVar[v] = -1;

    return v;
  }
  int v = nVars();
  watches_bin.init(mkLit(v, false));
  watches_bin.init(mkLit(v, true));
  watches.init(mkLit(v, false));
  watches.init(mkLit(v, true));
  assigns.push(l_Undef);
  vardata.push(mkVarData(CRef_Undef, 0, -1));
  activity_CHB.push(0);
  activity_VSIDS.push(rnd_init_act ? drand(random_seed) * 0.00001 : 0);

  picked.push(0);
  conflicted.push(0);
  almost_conflicted.push(0);
#ifdef ANTI_EXPLORATION
  canceled.push(0);
#endif

  seen.push(0);
  seen2.push(0);
  seen2.push(0);
  polarity.push(sign);
  decision.push(false);
  trail.capacity(v + 1);
  decision[v] = false;

  var_iLevel.push(0);
  var_iLevel_tmp.push(0);
  pathCs.push(0);
  imply.push(lit_Undef);
  imply.push(lit_Undef);

  conflictLits.init(mkLit(v, false));
  conflictLits.init(mkLit(v, true));
  softLits.push(lit_Undef);
  softVarLocked.push(0);
  activityLB.push(0);
  weights.push(0);

  involved.push(0);

  nbActiveVars.push(-1);
  nbActiveVars.push(-1);

  score.push(0);
  tmp_score.push(0);
  flip_time.push(0);
  tabu_sattime.push(0);
  assignsLS.push(false);
  inClauses.init(mkLit(v, false));
  inClauses.init(mkLit(v, true));
  neibors.init(v);
  unsatSVidx.push(-1);
  arm_n_picks.push(0);
  Vsoft.push(1);
  coresOfVar.init(v);
  unlockCoreOfVar.push(-1);
  hardened.push(false);
  amosOfVar.push(-1);

  rpr.push(lit_Undef);
  rpr.push(lit_Undef);
  touched.push(0);

  litTrail.push(0);
  litTrail.push(0);

  curr_activity.push(0);
  elim_heap.insert(v);
  eliminated.push(false);
  n_occ.push(0);
  n_occ.push(0);

  return v;
}

// create clauses for q1¬x1 + q2¬x2 + ... + qn¬xn <= k
// Precondition: n>k>0
// Should be called only at the root of the search tree
void Solver::addPBConstraints() {
  vec2<int, vec<Lit>> X;
  vec2<int, vec<int64_t>> Q;
  int64_t maxCost = 0;

  counter++;
  int nbLits = 0;
  for (int i = 0; i < softLitsPBorder.size(); i++) {
    int ii = amosOfVar[var(softLitsPBorder[i])];
    if (ii == -1) {
      Lit p = softLitsPBorder[i];
      if (!isSoftLits(var(p)))  // Soft literal might have been removed
        continue;
      if (value(p) == l_Undef) {
        int64_t w = weights[var(p)];

#ifndef FLAG_NO_HARDEN
        if (w >= UB - countedWeight)
          printf("UB %" PRId64 ", var %d, countedWeight %" PRId64 ", w %" PRId64
                 " \n",
                 UB, var(p), countedWeight, w);
        assert(w < UB - countedWeight);
#endif
        if (w < UB - countedWeight) {
          maxCost += w;
          nbLits++;
          Q.init(Q.size());
          X.init(X.size());
          Q[Q.size() - 1].push(w);
          X[X.size() - 1].push(~p);
        } else
          uncheckedEnqueue(p);
      }
    } else {
      if (seen2[ii] < counter) {
        seen2[ii] = counter;
        int64_t amoMax = INT32_MIN;
        vec<Lit> x;
        for (int j = 0; j < amos[ii].size(); j++) {
          Lit p = amos[ii][j];
          if (!isSoftLits(var(p)))  // Soft literal might have been removed
            continue;
          if (value(p) == l_Undef) {
            int64_t w = weights[var(p)];
#ifndef FLAG_NO_HARDEN
            if (w >= UB - countedWeight)
              printf("UB %" PRId64 ", var %d, countedWeight %" PRId64
                     ", w %" PRId64 " \n",
                     UB, var(p), countedWeight, w);
            assert(w < UB - countedWeight);
#endif
            if (w < UB - countedWeight) {
              if (w > amoMax) amoMax = w;
              x.push(p);
            } else
              uncheckedEnqueue(~p);
          }
        }

        if (x.size() > 0) {
          nbLits += x.size();
          maxCost += amoMax;
          Q.init(Q.size());
          X.init(X.size());
          for (int k = 0; k < x.size(); k++) {
            Lit p = x[k];
            Q[Q.size() - 1].push(weights[var(p)]);
            X[X.size() - 1].push(p);
          }
        }
      }
    }
  }

  int64_t K = UB - 1 - countedWeight;
#ifndef FLAG_ALWAYS_ADDPB
  if (X.size() < 2 || K < 1 || maxCost <= K || nbLits > 5000 ||
      (nbLits > 500 && nbLits * K > 100000))
    return;
#else
  if (X.size() < 2 || K < 1 || maxCost <= K) return;
#endif

  if (K < 50) {
    addPBConstraintMDD(Q, X, K);

    if (verbosity >= 1) {
      printf("c Added PB MDD for |%d,%d| <= %" PRId64 " : %d\n", X.size(),
             nbLits, K, PBC.size());
    }

    GACPBadded = true;
    CCPBadded = true;
  } else {
    addPBConstraintGPW(Q, X, K);

    if (verbosity >= 1) {
      printf("c Added PB GGPW for |%d,%d| <= %" PRId64 " : %d\n", X.size(),
             nbLits, K, PBC.size());
    }

    CCPBadded = true;
  }

  rebuildOrderHeap();
}

void Solver::addPBConstraintMTO(vec2<int, vec<int64_t>>& coefs,
                                vec2<int, vec<Lit>>& activeSoftLits,
                                int64_t k) {
  int64_t k2 = k;
  int m = activeSoftLits.size();  // Number of variables
  int n = 0;                      // number of bits
  while (k2) {
    k2 >>= 1;
    ++n;
  }

  vec<Lit> result(n, lit_Undef);
  nLevelsMTO(coefs, activeSoftLits, 0, m, result);

  vec<Lit> ps;
  for (int i = n - 1; i >= 0; i--) {
    if (result[i] != lit_Undef) {
      ps.push(~result[i]);
      if (!nthBit(k, i)) {
        if (ps.size() == 1)
          uncheckedEnqueue(ps[0]);
        else
          addPBClause(ps);
        ps.pop();
      }
    } else if (nthBit(k, i))
      break;
  }
}

void Solver::nLevelsMTO(vec2<int, vec<int64_t>>& q, vec2<int, vec<Lit>>& x,
                        int lIndex, int m, vec<Lit>& result) {
  int n = result.size();

  // Base case, leaf
  if (m == 1) {
    vec<Lit> ps(2);
    for (int i = 0; i < n; i++) {
      bool created = false, used = false;
      for (int j = 0; j < q[lIndex].size(); j++) {
        if (nthBit(q[lIndex][j], i)) {
          if (used) {
            if (!created) {
              ps[0] = ~result[i];
              ps[1] = mkLit(newAuxiVarForPB());
              result[i] = ps[1];
              addPBClause(ps);
              created = true;
            }
            ps[0] = ~x[lIndex][j];
            ps[1] = result[i];
            addPBClause(ps);
          } else {
            result[i] = x[lIndex][j];
            used = true;
          }
        }
      }
    }
  }
  // Recursive case, branch in the binary tree
  else {
    vec<Lit> ps;
    vec<Lit> left(n, lit_Undef), right(n, lit_Undef);
    int lSize = m / 2;
    int rSize = m - m / 2;
    nLevelsMTO(q, x, lIndex, lSize, left);
    nLevelsMTO(q, x, lIndex + lSize, rSize, right);

    vec<Lit> c(n - 1, lit_Undef);  // carry

    int h = 0;
    while (h < n - 1) {
      //====When carry in is false====
      // left and not(carry) -> result
      if (left[h] != lit_Undef) {
        ps.clear();
        ps.push(~left[h]);
        ps.push(mtoCreate(c[h]));
        ps.push(mtoCreate(result[h]));
        addPBClause(ps);
      }

      // right and not(carry) -> result
      if (right[h] != lit_Undef) {
        ps.clear();
        ps.push(~right[h]);
        ps.push(mtoCreate(c[h]));
        ps.push(mtoCreate(result[h]));
        addPBClause(ps);
      }

      // left and right -> carry
      if (left[h] != lit_Undef && right[h] != lit_Undef) {
        ps.clear();
        ps.push(~left[h]);
        ps.push(~right[h]);
        ps.push(mtoCreate(c[h]));
        addPBClause(ps);
      }

      //====When carry in can exist====
      if (h > 0) {
        // carryin and not(carry) -> result
        if (c[h - 1] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(mtoCreate(c[h]));
          ps.push(mtoCreate(result[h]));
          addPBClause(ps);
        }
        // carryin and left -> carry
        if (left[h] != lit_Undef && c[h - 1] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~left[h]);
          ps.push(mtoCreate(c[h]));
          addPBClause(ps);
        }

        // carryin and right -> carry
        if (right[h] != lit_Undef && c[h - 1] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~right[h]);
          ps.push(mtoCreate(c[h]));
          addPBClause(ps);
        }

        // carryin and left and right -> result
        if (left[h] != lit_Undef && right[h] != lit_Undef &&
            c[h - 1] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~left[h]);
          ps.push(~right[h]);
          ps.push(mtoCreate(result[h]));
          addPBClause(ps);
        }
      }
      ++h;
    }

    //====Clauses of the uppermost digits====
    // left -> result
    if (left[h] != lit_Undef) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(mtoCreate(result[h]));
      addPBClause(ps);
    }

    // right -> result
    if (right[h] != lit_Undef) {
      ps.clear();
      ps.push(~right[h]);
      ps.push(mtoCreate(result[h]));
      addPBClause(ps);
    }

    // carryin -> result
    if (h > 0 && c[h - 1] != lit_Undef) {
      ps.clear();
      ps.push(~c[h - 1]);
      ps.push(mtoCreate(result[h]));
      addPBClause(ps);
    }

    // not(left) or not(right)
    if (left[h] != lit_Undef && right[h] != lit_Undef) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(~right[h]);
      addPBClause(ps);
    }

    // not(left) or not(carryin)
    if (left[h] != lit_Undef && h > 0 && c[h - 1] != lit_Undef) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(~c[h - 1]);
      addPBClause(ps);
    }

    // not(right) or not(carryin)
    if (right[h] != lit_Undef && h > 0 && c[h - 1] != lit_Undef) {
      ps.clear();
      ps.push(~right[h]);
      ps.push(~c[h - 1]);
      addPBClause(ps);
    }
  }
}

void Solver::addTotalizer(const vec<Lit>& x, vec<Lit>& y) {
  int n = x.size();
  if (n == 0) {
    y.clear();
    return;
  }
  if (n == 1) {
    x.copyTo(y);
    return;
  }

  vec2<int, vec<Lit>> tree;
  tree.init(2 * n - 2);
  // Fill tree nodes with coefficients
  for (int i = 0; i < n; i++) tree[n - 1 + i].push(x[i]);

  vec<Lit> vl;
  for (int i = n - 2; i >= 0; i--)
    addQuadraticMerge(tree[lchild(i)], tree[rchild(i)], tree[i]);

  tree[0].copyTo(y);
}

void Solver::addQuadraticMerge(const vec<Lit>& x1, const vec<Lit>& x2,
                               vec<Lit>& y) {
  y.clear();
  if (x1.size() == 0)
    x2.copyTo(y);
  else if (x2.size() == 0)
    x1.copyTo(y);
  else {
    vec<Lit> vl;
    y.growTo(x1.size() + x2.size());
    for (int i = 0; i < x1.size() + x2.size(); i++)
      y[i] = mkLit(newAuxiVarForPB());
    for (int i = 0; i < x1.size(); i++) {
      vl.clear();
      vl.push(~x1[i]);
      vl.push(y[i]);
      addPBClause(vl);
      vl.push();
      for (int j = 0; j < x2.size(); j++) {
        vl[1] = ~x2[j];
        vl[2] = y[i + j + 1];
        addPBClause(vl);
      }
    }
    vl.clear();
    vl.growTo(2);
    for (int i = 0; i < x2.size(); i++) {
      vl[0] = ~x2[i];
      vl[1] = y[i];
      addPBClause(vl);
    }
  }
}

void Solver::addPBConstraintGPW(vec2<int, vec<int64_t>>& Q,
                                vec2<int, vec<Lit>>& X, int64_t K) {
  int n = Q.size();
  K += 1;  // This encoding is for < K instead of <= K

  int64_t max = 0;
  for (int i = 0; i < Q.size(); ++i)
    for (int j = 0; j < Q[i].size(); ++j)
      if (Q[i][j] > max) max = Q[i][j];

  int64_t p = (int64_t)floor(log2(max));
  int64_t p2 = (int64_t)exp2(p);
  assert(K >= p2);
  int64_t m = K / p2;
  if (K % p2 != 0) m++;
  int64_t T = (m * p2) - K;

  vec2<int, vec<Lit>> B;  // Buckets
  B.init(p);
  vec<Lit> vl(2);

  for (int k = 0; k <= p; k++) {
    for (int i = 0; i < n; i++) {
      bool used = false;
      bool created = false;
      Lit vk;
      for (int j = 0; j < Q[i].size(); j++) {
        if (nthBit(Q[i][j], k)) {
          if (!used) {
            vk = X[i][j];
            used = true;
          } else {
            if (!created) {
              Var aux = newAuxiVarForPB();
              vl[0] = ~vk;
              vl[1] = mkLit(aux);
              addPBClause(vl);
              vk = mkLit(aux);
              created = true;
            }
            vl[0] = ~X[i][j];
            vl[1] = vk;
            addPBClause(vl);
          }
        }
      }
      if (used) B[k].push(vk);
    }
  }

  vec<Lit> S, Shalf;
  for (int i = 0; i <= p; i++) {
    S.clear();
    vec<Lit> U;
    addTotalizer(B[i], U);
    if (i == 0)
      U.copyTo(S);
    else
      addQuadraticMerge(U, Shalf, S);

    Shalf.clear();
    for (int j = nthBit(T, i) ? 0 : 1; j < S.size(); j += 2) Shalf.push(S[j]);
  }
  uncheckedEnqueue(~S[(int)m - 1]);
}

void Solver::addPBConstraintMDD(vec2<int, vec<int64_t>>& Q,
                                vec2<int, vec<Lit>>& X, int k) {
  MDDBuilder builder(Q, k);
  MDD* mdd = builder.getMDD();
  vec<Lit> asserted(mdd->id + 1, lit_Undef);

  addPBConstraintMDD(mdd, X, asserted, true);
}

// trueNode means that is either the root node, or a node connected only by
// 'else' edges to the root the auxiliary variable of these node must be true,
// hence its negation can be removed from clauses
//  I.e., trueNode is simulating unit propagation along the else path from the
//  root to True-termial
Lit Solver::addPBConstraintMDD(MDD* mdd, vec2<int, vec<Lit>>& X,
                               vec<Lit>& asserted, bool trueNode) {
  // Terminals should never be reached
  assert(mdd->layer != X.size() + 1);

  Lit p = asserted[mdd->id];
  if (p == lit_Undef) {
    if (!trueNode) {  // if not root node, otherwise root must be true
      Var v = newAuxiVarForPB();
      p = mkLit(v);
      asserted[mdd->id] = p;
    }

    assert(mdd->elsechild != MDD::MDDFalse());  // Otherwise, node collapsed
    if (mdd->elsechild != MDD::MDDTrue()) {
      Lit p2 = addPBConstraintMDD(mdd->elsechild, X, asserted, trueNode);
      if (!trueNode) {
        vec<Lit> vp;
        vp.push(p2);
        vp.push(~p);
        addPBClause(vp);
      }
    }

    vec<Lit>& x = X[mdd->layer];
    for (int i = 0; i < x.size(); i++) {
      MDD* c = mdd->children[i];
      if (c != mdd->elsechild && c != MDD::MDDTrue())  // Avoid subsumed clauses
      {
        vec<Lit> vp;
        if (!trueNode) vp.push(~p);
        vp.push(~x[i]);
        if (c != MDD::MDDFalse()) {
          Lit p2 = addPBConstraintMDD(c, X, asserted, false);
          vp.push(p2);
        }
        assert(vp.size() >= 2);
        // Otherwise, means that is both trueNode and has MDDfalse as child,
        //  which can only happen when the weight of a literal is greater than
        //  K, which should be filtered in preprocess
        addPBClause(vp);
      }
    }
  }
  return p;
}

Var Solver::newAuxiVarForPB() {
  Var v = newAuxiVar();
  activity_CHB[v] = 0;
  activity_VSIDS[v] = 0;
  assigns[v] = l_Undef;
  assert(!isSoftLits(v));
  setDecisionVar(v, true);
  return v;
}

void Solver::updateInfAndSup(int64_t& inf, int64_t& sup) {
  if (nSoftLits > 0) {
    assert(minWeight > 0);
    inf = minWeight - 1;
  }
  if (initLB >= solutionCost + fixedCostBySearch + derivedCost) {
    infeasibleUB = initLB - (solutionCost + fixedCostBySearch + derivedCost);
    printf("c provided LB: %" PRId64 "\n", infeasibleUB);
  }

  if (infeasibleUB > inf) inf = infeasibleUB;

  sup = objForSearch + 1;
}

// NOTE: assumptions passed in member-variable 'assumptions'.
lbool Solver::solve_() {
  lk_switch_phase_ = false;

  model.clear();
  usedClauses.clear();
  conflict.clear();
  if (!ok) return l_False;

  solves++;

  max_learnts = nClauses() * learntsize_factor;
  learntsize_adjust_confl = learntsize_adjust_start_confl;
  learntsize_adjust_cnt = (int)learntsize_adjust_confl;
  lbool status = l_Undef;

  /* Initialize the solver and do preprocessing. */
  if (verbosity >= 1) {
    printf("\nc ================= [ Initialization ] ==================\n");
  }
  if (!initialization()) return l_False;

  int beginning = trail.size();  // Trail size at the beginning of CDCL loop.
  falseLits.clear();

  int64_t inf = 0;  // current lower bound for UB.
  int64_t sup = 0;  // current upper bound for UB.
  updateInfAndSup(inf, sup);

  int64_t providedUB = totalCost + 1;
  countedWeight = 0;
  satisfiedWeight = 0;

  if (initUB < INT64_MAX) {
    if (initUB >= solutionCost + fixedCostBySearch + derivedCost) {
      providedUB =
          initUB - (solutionCost + fixedCostBySearch + derivedCost) + 1;
      printf("c provided UB: %" PRId64 "\n", providedUB);
    } else {
      printf("c local search UB proved optimum by preprocessing\n");
      return l_False;
    }
  } else
    printf("c no UB provided, search from scratch...\n");

  // Call SCIP solver for presolve and get the initial bound if any.
  vec<lbool> scipOptmodel;
  int64_t scipcostUB = INT64_MAX, scipcostLB = -1;
  lbool scipres =
      presolveByScip(scipOptmodel, scipcostUB, scipcostLB, providedUB);
  if (scipres == l_True) {
    if (scipOptmodel.size() == nbOriginalVars) {
      // SCIP found an optimal solution, we can directly return it.
      scipOptmodel.copyTo(model);
      UB = scipcostUB;
      feasible = true;
      printObjectiveValue();
      optimal = solutionCost + UB + fixedCostBySearch + derivedCost +
                derivedEmptyWeight;
      return l_True;
    } else {
      // Set the initial UB to the cost of the SCIP solution.
      scipcostUB++;
      if (providedUB > scipcostUB) {
        providedUB = scipcostUB;
        printf("c update provided UB to %" PRId64 " by SCIP presolve\n",
               providedUB);
      }
    }
  }

  if (verbosity >= 1) {
    printf("\nc ================== [ Search Start ] ===================\n");
  }
#ifdef FLAG_UPDOWN
  UB = providedUB;
  printf("c Starting from TOP\n");
#else
  UB = inf + 1;
  printf("c Starting from BOTTOM\n");
#endif
  printf("c start search at %" PRId64 "\n", UB);
  int nbVSIDSphase = 0, nbLRBphase = 0;
  do {
    status = l_Undef;
    add_tmp.clear();
    softConflictFlag = false;
    falseVar = var_Undef;
    fflush(stdout);

    // Search by VSIDS until a feasible solution is found.
    VSIDS = true;
    int init = 10000;  // Number of conflicts for init.
    while (status == l_Undef && init > 0 && !feasible) {
      status = search(init);
    }

    if (verbosity >= 1) {
      printf("c ends of initiationization by VSIDS at %" PRIu64
             " conflicts with init %d\n",
             conflicts, init);
    }
    VSIDS = false;

    // Interleaved search by the VSIDS and LRB phases:
    /* The phase change threshold of propagations is doubled every time the
     * VSIDS and LRB phases complete. */
    uint64_t phase_allotment = 20000000;
    int curr_restarts = 0;
    for (; status == l_Undef;) {
      uint64_t savedUP = propagations;  // Last round propagations number.
      uint64_t savedConfl = conflicts;  // Last round conflicts number.
      uint64_t savedRestarts = starts;  // Last round restarts number.

      fflush(stdout);

      while (status == l_Undef && propagations - savedUP < phase_allotment) {
        if (VSIDS) {
          int weighted = INT32_MAX;
          status = search(weighted);
        } else {
          int nof_conflicts = luby(restart_inc, curr_restarts) * restart_first;
          curr_restarts++;
          status = search(nof_conflicts);
        }
      }

      if (!lk_switch_phase_ && totalTicks() > lkSwitchLimit) {
        lk_switch_phase_ = true;
        printf("c *****Switched to noLookahead at starts %" PRIu64 "\n",
               starts);
      }

      if (VSIDS) {
        nbVSIDSphase++;
        if (verbosity >= 1) {
          printf("c VSIDS phase %d: conflicts %" PRIu64 ", phase %" PRIu64
                 ", starts %" PRIu64 ", UP %" PRIu64 "\n",
                 nbVSIDSphase, conflicts - savedConfl, phase_allotment,
                 starts - savedRestarts, propagations - savedUP);
        }
      } else {
        nbLRBphase++;
        if (verbosity >= 1) {
          printf("c LRB phase %d: conflicts %" PRIu64 ", phase %" PRIu64
                 ", starts %" PRIu64 ", UP %" PRIu64 "\n",
                 nbLRBphase, conflicts - savedConfl, phase_allotment,
                 starts - savedRestarts, propagations - savedUP);
        }
      }

      VSIDS = !VSIDS;
      if (!VSIDS) phase_allotment *= 2;

      // Do equivalent literal elimination.
      if (status == l_Undef && feasible && equivLits.size() > prevEquivLitsNb &&
          !eliminateEqLits()) {
        status = l_False;
      }
    }
    assert(status != l_Undef);

    // Get a model or unsat for current UB.
    if (status == l_False) {
      printSearchStatistics(false);
      printLowerBound();

      // Record the lower bound of the infeasible solution.
      if (infeasibleUB < UB) {
        infeasibleUB = UB;
      }

      // Stop condition1: if a feasible solution is found and the next UB is not
      // smaller than the current UB, then the current UB is optimal.
      if (feasible) {
        sup = UB;
        break;
      }

      // Restore the state before search.
      cancelUntilBeginning(beginning);
      next_C_reduce = 0;
      next_L_reduce = 0;
      next_T2_reduce = 0;
      subconflicts = 0;
      curSimplify = 1;
      nbconfbeforesimplify = 1000;
      totalPrunedLB = 0;
      totalPrunedLB2 = 0;
      savedLOOKAHEAD = LOOKAHEAD;
      savednbLKsuccess = nbLKsuccess;

      inf = UB;  // Infeasible: increase the lower bound.

      // Both endpoints fit in an int64, but their sum (or 3 * UB) need not.
      const int64_t midpoint = sup - (sup - inf) / 2;
      const int64_t step = UB < 8 ? UB : UB / 2;
      UB += std::min(step, midpoint - UB);

      // UB should not be larger than the provided UB.
      if (UB > providedUB) {
        UB = providedUB;
      }

      removeLearntClauses();
    } else if (status == l_True) {
      // When the first feasible solution is found, UB be decreased according to
      // the feasible solution cost, so the code below will not be executed.

      printSearchStatistics(true);
      checkSolution();
      feasible = true;
      totalPrunedLB = 0;
      totalPrunedLB2 = 0;
      WithNewUB = true;
      savedLOOKAHEAD = LOOKAHEAD;
      savednbLKsuccess = nbLKsuccess;

      // The total weight of falseLits in current assignment.
      sup = countedWeight;
      cancelUntil(0);

      // Here countedWeight is the total weight of false literals at level 0,
      // these failed literals will be fixed.
      fixedCostBySearch += countedWeight;

      beginning = trail.size();

      /* The core clauses will be inherited and the local and tier2 clauses will
       * be removed from clause database.  */
      for (int i = 0; i < learnts_local.size(); i++)
        removeClause(learnts_local[i]);
      learnts_local.clear();
      for (int i = 0; i < learnts_tier2.size(); i++)
        removeClause(learnts_tier2[i]);
      learnts_tier2.clear();
      watches.cleanAll();
      watches_bin.cleanAll();
      checkGarbage();

      // Adjust the upper bound of the free soft literals total weights for
      // the next search.
      sup -= countedWeight;

      // Adjust the lower bound of the free soft literals total weights for the
      // next search.
      if (inf > countedWeight) {
        inf -= countedWeight;
      } else {
        inf = 0;
      }

      // Calculate the new UB.
      UB = sup - (sup - inf) / 2;

      falseLits.clear();
      countedWeight = 0;
      satisfiedWeight = 0;
      rebuildOrderHeap();
    } else {
      printf("c error UB %" PRIu64 ", inf %" PRIu64 ", sup %" PRIu64 "\n", UB,
             inf, sup);
    }
  } while (UB > inf);

#ifdef BIN_DRUP
  if (drup_file && status == l_False) binDRUP_flush(drup_file);
#endif

  if (verbosity >= 1) {
    printf("c =======================================================\n");
    if (sup == objForSearch + 1) {
      printf("c no feasible solution, hardConflicts: %" PRIu64 "\n",
             conflicts - softConflicts);
    } else {
      printf("c initCost: %" PRId64 ", fixedBySearch: %" PRId64
             ", optimal: %" PRId64 ", maxsat: %" PRId64
             ", hardConflicts: %" PRIu64 "\n",
             solutionCost, fixedCostBySearch,
             solutionCost + sup + fixedCostBySearch + derivedCost +
                 derivedEmptyWeight,
             objForSearch - sup - derivedEmptyWeight + satCost,
             conflicts - softConflicts);
    }
  }

  cancelUntil(0);

#ifndef NDEBUG
  for (int i = 0; i < allSoftLits.size(); ++i) {
    assert(weights[i] == weightsBckp[i]);
  }
#endif

  if (feasible) {
    optimal = solutionCost + sup + fixedCostBySearch + derivedCost +
              derivedEmptyWeight;
  }

  return feasible ? l_True : l_False;
}

lbool Solver::presolveByScip(vec<lbool>& scipOptmodel, int64_t& scipcostUB,
                             int64_t& scipcostLB, int64_t providedUB) {
#ifdef FLAG_USE_SCIP
  // Check if use allow to use SCIP for presolve:
  if (scip_time_limit_ <= 0) return l_Undef;

  // Prepare the variables for SCIP:
  vec<lbool> scip_vars(nVars(), l_Undef);
  int nb_free_vars = 0;
  int64_t weight_limit = uint64_t(1) << std::numeric_limits<double>::digits - 3;
  int64_t total_weight = 0;

  // Collect soft literals.
  for (int i = 0; i < allSoftLits.size(); i++) {
    Var v = var(allSoftLits[i]);
    assert(value(v) == l_Undef);
    assert(weights[v] > 0 && weightsBckp[v] == weights[v]);
    if (scip_vars[v] == l_Undef) {
      // l_True or l_False in scip_vars means the sign of this soft literal.
      if (sign(allSoftLits[i])) {
        scip_vars[v] = l_False;
      } else {
        scip_vars[v] = l_True;
      }
      if (weights[v] > weight_limit ||
          weight_limit - weights[v] < total_weight) {
        printf("c SCIP presolve skipped: total weight exceeds limit\n");
        return l_Undef;
      }
      total_weight += weights[v];
      nb_free_vars++;
    } else {
      assert((sign(allSoftLits[i]) && scip_vars[v] == l_False) ||
             (!sign(allSoftLits[i]) && scip_vars[v] == l_True));
    }
  }
  // Collect other variables that appear in the clauses.
  for (int i = 0; i < savedClauseLits.size(); i++) {
    Lit p = savedClauseLits[i];
    if (p == lit_Undef) continue;
    Var v = var(p);
    if (scip_vars[v] == l_Undef) {
      assert(value(v) == l_Undef);
      assert(isSoftLits(v) || weights[v] == 0);
      scip_vars[v] = l_True;
      nb_free_vars++;
    }
  }

  // Check if the problem is small enough for SCIP:
  if (nb_free_vars > kMaxScipVarsLimit) return l_Undef;
  if (clauses.size() > kMaxScipConssLimit) return l_Undef;

  try {
    // Call SCIP for presolve:
    printf("c call SCIP solver...\n");
    ScipSolver scip_solver(scip_time_limit_, scip_memory_limit_, verbosity);

    scip_solver.initialize(savedClauseLits, scip_vars, weights, providedUB);
    ScipSolution scip_sol = scip_solver.solve();

    // Scip returns infeasible, then the problem is infeasible.
    if (scip_sol.status == ScipSolution::Status::INFEASIBLE) {
      printf("c SCIP presolve proves the problem is infeasible\n");
      return l_False;
    }

    // No solution is found by SCIP.
    if (scip_sol.status == ScipSolution::Status::NO_SOLUTION) {
      printf("c SCIP presolve fails to find a solution\n");
      return l_Undef;
    }

    // Backup the current assignment before extending the solution.
    vec<lbool> assigns_bckp;
    assigns.copyTo(assigns_bckp);
    assert(countedWeight == 0);

    // Copy the scip solution to the current assignment.
    assert(scip_sol.model.size() == assigns.size());
    for (int v = 0; v < assigns.size(); ++v) {
      if (scip_sol.model[v] != l_Undef) {
        assigns[v] = scip_sol.model[v];
      }
      if (decision[v] && assigns[v] == l_Undef) {
        // This may exists some auxiliary variables that are not assigned by
        // SCIP, we can assign them to l_False to make the solution complete,
        // since they are not in the objective and not decision variables, it
        // should not affect the correctness.
        assert(!isSoftLits(v) || weights[v] == 0);
        assigns[v] = l_False;
      }
    }

    // Calculate the cost of the solution returned by SCIP.
    for (int i = 0; i < allSoftLits.size(); i++) {
      if (isSoftLits(var(allSoftLits[i])) && value(allSoftLits[i]) == l_False) {
        countedWeight += weightsBckp[var(allSoftLits[i])];
      }
    }

    // Reconstruct the solution for original problem.
    extendEquivLitValue(0, false);
    extendModel();
    extendEquivLitValue(0, true);

    // Check the solution (enable in static/NDEBUG mode).
    bool checkres = checkSolution_();

    if (checkres == true) {
      // Record the solution and the bounds from SCIP.
      printf("c SCIP presolve returns a feasible solution with cost %" PRId64
             ", LB %" PRId64 "\n",
             countedWeight, scip_sol.dual_bound);
      if (scip_sol.best_obj_cost == countedWeight) {
        scipcostUB = scip_sol.best_obj_cost;
        scipcostLB = scip_sol.dual_bound;
        if (scip_sol.status == ScipSolution::Status::OPTIMAL) {
          assert(scipOptmodel.size() == 0);
          // Copy the checked optimal solution to scipOptmodel.
          printf("c SCIP presolve proves the solution is optimal\n");
          scipOptmodel.growTo(nbOriginalVars, l_Undef);
          for (int i = 0; i < nbOriginalVars; i++) {
            scipOptmodel[i] = value(i);
          }
        }
      } else {
        double rel_diff =
            std::abs((double)scip_sol.best_obj_cost - countedWeight) /
            (std::abs((double)scip_sol.best_obj_cost) + 1e-10);
        Log(verbosity, Log::Warning)
            << "c Warning: SCIP best_obj_cost is not equal to the calculated "
               "real cost due to SCIP precision issues."
            << "real_cost=" << countedWeight
            << ", SCIP_cost=" << scip_sol.best_obj_cost
            << ", diff=" << rel_diff * 100 << "%" << std::endl;
        scipcostUB = countedWeight;
        scipcostLB = -1;  // Can not trust the dual bound from SCIP when the
                          // best_obj_cost is not precise.
      }
    }

    // Restore the assignments and objective.
    countedWeight = 0;
    assigns_bckp.copyTo(assigns);

    if (checkres == false) {
      printf("c SCIP presolve returned a wrong solution.\n");
      return l_Undef;
    }

    return l_True;
  } catch (const std::exception& e) {
    printf("c SCIP presolve failed with exception: %s\n", e.what());
    return l_Undef;
  }
#else
  return l_Undef;
#endif
}

/* Garbage Collection methods: */
void Solver::relocAll(ClauseAllocator& to) {
  nbGrbgCllct++;
  // All watchers:
  watches.cleanAll();
  watches_bin.cleanAll();
  for (int v = 0; v < nVars(); v++)
    for (int s = 0; s < 2; s++) {
      Lit p = mkLit(v, s);
      vec<Watcher>& ws = watches[p];
      for (int j = 0; j < ws.size(); j++) ca.reloc(ws[j].cref, to);
      vec<Watcher>& ws_bin = watches_bin[p];
      for (int j = 0; j < ws_bin.size(); j++) ca.reloc(ws_bin[j].cref, to);
    }

  // All reasons:
  for (int i = 0; i < trail.size(); i++) {
    Var v = var(trail[i]);

    if (reason(v) != CRef_Undef && (!isSoftLits(v) || !hardened[v]) &&
        (ca[reason(v)].reloced() || locked(ca[reason(v)])))
      ca.reloc(vardata[v].reason, to);
  }

  // All learnt:
  for (int i = 0; i < learnts_core.size(); i++) ca.reloc(learnts_core[i], to);
  for (int i = 0; i < learnts_tier2.size(); i++) ca.reloc(learnts_tier2[i], to);
  for (int i = 0; i < learnts_local.size(); i++) ca.reloc(learnts_local[i], to);

  // All original:
  int i, j;
  for (i = j = 0; i < clauses.size(); i++)
    if (ca[clauses[i]].mark() != 1) {
      ca.reloc(clauses[i], to);
      clauses[j++] = clauses[i];
    }
  clauses.shrink(i - j);

  for (i = j = 0; i < softClauses.size(); i++)
    if (ca[softClauses[i]].mark() != 1) {
      ca.reloc(softClauses[i], to);
      softClauses[j++] = softClauses[i];
    }
  softClauses.shrink(i - j);

  for (i = j = 0; i < hardSoftClauses.size(); i++)
    if (ca[hardSoftClauses[i]].mark() != 1) {
      ca.reloc(hardSoftClauses[i], to);
      hardSoftClauses[j++] = hardSoftClauses[i];
    }
  hardSoftClauses.shrink(i - j);

  for (i = j = 0; i < falseSoftClauses.size(); i++)
    if (ca[falseSoftClauses[i]].mark() != 1) {
      ca.reloc(falseSoftClauses[i], to);
      falseSoftClauses[j++] = falseSoftClauses[i];
    }
  falseSoftClauses.shrink(i - j);

  for (i = 0; i < hardens.size(); i++) ca.reloc(hardens[i], to);

  for (i = 0; i < allSoftLits.size(); i++)
    if (hardened[var(allSoftLits[i])])
      ca.reloc(vardata[var(allSoftLits[i])].reason, to);

  for (i = 0, j = 0; i < PBC.size(); i++)
    if (ca[PBC[i]].mark() != 1) {
      ca.reloc(PBC[i], to);
      PBC[j++] = PBC[i];
    }
  PBC.shrink(i - j);

  for (i = 0, j = 0; i < isetClauses.size(); i++)
    if (ca[isetClauses[i]].mark() != 1) {
      ca.reloc(isetClauses[i], to);
      isetClauses[j++] = isetClauses[i];
    }
  isetClauses.shrink(i - j);

  ca.reloc(bwdsub_tmpunit, to);
}

bool Solver::toGarbageCollect() {
  return (ca.size() < 250000000 &&
          ca.wasted() > ca.size() * (garbage_frac + 0.1)) ||
         (ca.size() >= 250000000 &&
          (ca.size() < 500000000 && ca.wasted() > ca.size() * garbage_frac)) ||
         (ca.size() >= 500000000 && ca.size() < 1000000000 &&
          ca.wasted() > ca.size() * (garbage_frac - 0.1)) ||
         (ca.size() >= 1000000000 && ca.size() < 2000000000 &&
          ca.wasted() > ca.size() * (garbage_frac - 0.2)) ||
         (ca.size() >= 2000000000 &&
          ca.wasted() > ca.size() * (garbage_frac - 0.3));
}

void Solver::garbageCollect() {
  // Initialize the next region to a size corresponding to the estimated
  // utilization degree. This is not precise but should avoid some unnecessary
  // reallocations for the new region:
  ClauseAllocator to(ca.size() - ca.wasted());

  relocAll(to);
  to.moveTo(ca);
}

/* Writing CNF to DIMACS: */
// FIXME: this needs to be rewritten completely.
static Var mapVar(Var x, vec<Var>& map, Var& max) {
  if (map.size() <= x || map[x] == -1) {
    map.growTo(x + 1, -1);
    map[x] = max++;
  }
  return map[x];
}

void Solver::toDimacs(FILE* f, Clause& c, vec<Var>& map, Var& max) {
  if (satisfied(c)) return;

  for (int i = 0; i < c.size(); i++)
    if (value(c[i]) != l_False)
      fprintf(f, "%s%d ", sign(c[i]) ? "-" : "",
              mapVar(var(c[i]), map, max) + 1);
  fprintf(f, "0\n");
}

void Solver::toDimacs(const char* file, const vec<Lit>& assumps) {
  FILE* f = fopen(file, "wr");
  if (f == NULL) fprintf(stderr, "could not open file %s\n", file), exit(1);
  toDimacs(f, assumps);
  fclose(f);
}

void Solver::toDimacs(FILE* f, const vec<Lit>& assumps) {
  // Handle case when solver is in contradictory state:
  if (!ok) {
    fprintf(f, "p cnf 1 2\n1 0\n-1 0\n");
    return;
  }

  vec<Var> map;
  Var max = 0;

  // Cannot use removeClauses here because it is not safe
  // to deallocate them at this point. Could be improved.
  int cnt = 0;
  for (int i = 0; i < clauses.size(); i++)
    if (!satisfied(ca[clauses[i]])) cnt++;

  for (int i = 0; i < clauses.size(); i++)
    if (!satisfied(ca[clauses[i]])) {
      Clause& c = ca[clauses[i]];
      for (int j = 0; j < c.size(); j++)
        if (value(c[j]) != l_False) mapVar(var(c[j]), map, max);
    }

  // Assumptions are added as unit clauses:
  cnt += assumptions.size();

  fprintf(f, "p cnf %d %d\n", max, cnt);

  for (int i = 0; i < assumptions.size(); i++) {
    assert(value(assumptions[i]) != l_False);
    fprintf(f, "%s%d 0\n", sign(assumptions[i]) ? "-" : "",
            mapVar(var(assumptions[i]), map, max) + 1);
  }

  for (int i = 0; i < clauses.size(); i++)
    toDimacs(f, ca[clauses[i]], map, max);

  if (verbosity > 0)
    printf("c Wrote %d clauses with %d variables.\n", cnt, max);
}
