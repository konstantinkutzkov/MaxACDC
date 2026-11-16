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

Copyright (c) 2021,Chu-Min Li (chu-min.li@u-picardie.fr)

A MaxSAT solver combining branch-and-bound and clause learning, implemented by
Chu-Min Li with the help of Jordi Coll Based on Maple_LCM

Reference: Chu-Min Li, Zhenxing Xu, Jordi Coll, Felip Manyà, Djamal Habet, Kun
He, Combining Clause Learning and Branch and Bound for MaxSAT, in CP-2021, to
appear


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
// lits involved
// in disjoint inconsistent sets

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

/* Based on MaxCDCL1.1-involv+falseLit-imply+optUP+impLitbis */

/* It is MaxCDCL1.3+act+unfeasible+ */

/* It is new4MaxCDCL1.4+sbsm-+-+tier2bis+smp3 */

/* it is newMaxCDCL1.5+sbsmvivi+elimOcc+viveActOrd+lb25mn+esa- */

/* This is newMaxCDCL2023 */

/* This is new3MaxCDCL2.0+newIsets+invAct (with UBconflictflag removed*/

/* It is MaxCDCL2.1-dynVarEq2+clean, cleaning also conflLits LRB score */

/* It is MaxCDCL2.2bis+, with information on cores (MaxCDCL2.2bisTry) */

/* It is MaxCDCL2.3+litLock3++adptRestart003+prbaLevel2+subst+coef+thres+vsdslrb
 */

/* It is MaxCDCL2.4+la3+MAB+inc2clean */

/* it is MaxCDCL2.5+hrdnList+bis00bisbis+isetcls+grbg+core */

/* It is new4MaxCDCL2.6+flUIP */

/* It is MaxCDCL2024 */

/* It is MaxCDCL3+switch100y+inc4inv+prpgCores+prepro */

/* it is MaxCDCL4FinalIds2+ticks+local+elimVars--+50 */

/* It is newMaxCDCL5+elim+posneg1bisLim200--cleangc+fluips */

/* It is newMaxCDCL6-totalizer+sinz200-bksm1m+incSinzbis2 */

/* It is MaxCDCL7-halflocal: remove half local learnts after finding each
  solution remove all local learnt for equivalent literal substitution
*/

/* It is new2MaxCDCL8+chrnbck3-local1w1klbd+ */

/* It is new2MaxCDCL9+vivesbsm0-+viviUIP3+isetCls2bis2+binres*/

/* it is new2MaxCDCL10+incCard3bis2+softHardClsLBD7+rslt5+lastSol */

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
#include <unistd.h>

#include <algorithm>
#include <functional>  // MaxACDC, C18
#include <limits>
#include <map>            // MaxACDC, C18
#include <tuple>          // MaxACDC, C20
#include <unordered_set>  // MaxACDC, C18

#include "core/PrintFlags.h"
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
    :

      // Parameters (user settable):
      //
      drup_file(NULL),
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
      restart_inc(opt_restart_inc)

      // Parameters (the rest):
      //
      ,
      learntsize_factor((double)1 / (double)3),
      learntsize_inc(1.1)

      // Parameters (experimental):
      //
      ,
      learntsize_adjust_start_confl(100),
      learntsize_adjust_inc(1.5)

      // Statistics: (formerly in 'SolverStats')
      //
      ,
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
      tot_literals(0)

      ,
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
      remove_satisfied(false)

      ,
      core_lbd_cut(5),
      global_lbd_sum(0),
      lbd_queue(50),
      next_T2_reduce(10000),
      next_L_reduce(15000)

      ,
      counter(0)

      // Resource constraints:
      //
      ,
      conflict_budget(-1),
      propagation_budget(-1),
      asynch_interrupt(false)

      // simplfiy
      ,
      nbSimplifyAll(0),
      s_propagations(0)

      // simplifyAll adjust occasion
      ,
      curSimplify(1),
      nbconfbeforesimplify(1000),
      incSimplify(1000),
      softConflicts(0),
      softConflictFlag(false)
      //, softWatches        (softWatcherDeleted(ca))
      ,
      solutionCost(0),
      totalWeight(0),
      nbClauseReduce(0)

      ,
      feasible(false)

      ,
      tier2_lbd_cut(7),
      coreLimit(50000),
      coreInactiveLimit(100000),
      tier2Limit(7000),
      tier2InactiveLimit(30000)

      //, hardenEnable (false)
      ,
      quasiSoftConflicts(0),
      fixedByQuasiConfl(0)

      ,
      pureSoftConfl(0),
      nbFlyReduced(0),
      nbFixedByLH(0)

      ,
      orderHeapAuxi(VarOrderGt(activityLB))

      ,
      feasibleNbEq(0),
      nbEqUse(0),
      nbSoftEq(0),
      prevEquivLitsNb(0),
      prevNbSoftEq(0)
      // , myDerivedCost (0)
      ,
      occurIn(ClauseDeleted(ca)),
      nbCompSoftLitPairs(0),
      sbsmTtlg(0),
      sbsmAbsFail(0),
      allsbsm(0),
      smeq(0),
      s_ticks(0),
      ticks(0),
      lk_ticks(0),
      totalsbsmTime(0),
      totalFLtime(0),
      totalelimTime(0)

      ,
      elim_heap(ElimLt(curr_activity))
      //, elim_heap     (ElimLt(curr_activity, n_occ))
      ,
      grow(0),
      clause_limit(20)

      ,
      nbUnitResolv(0),
      nbUnitViviResolv(0),
      shortened(0),
      nbSimplifing(0),
      nbRemovedLits(0),
      nbAllResolvs(0)

      ,
      saved_s_up(0),
      nbRemovedClausesByElim(0),
      nbSavedResolv(0),
      nb1stClauseSimp(0),
      nbLearntResolvs(0),
      nb1stClauseSimpL(0),
      nbSavedResolvL(0),
      sbsmRslv(0),
      delLitRslv(0)

      ,
      occurInLocal(ClauseDeleted(ca)),
      totalConflLits(0),
      savedConflLits(0),
      totalNbConfls(0),
      savedNbConfls(0),
      totalConflLitsFail(0),
      savedConflLitsFail(0),
      totalNbConflsFail(0),
      savedNbConflsFail(0),
      totalNbConflsL(0),
      savedNbConflsL(0),
      totalNbConflsFailL(0),
      savedNbConflsFailL(0),

      currentNbCores(0),

      skipLA(0),
      skipLAbyprba(0),
      nbFurtherLA(0),
      nbSuccFurtherLA(0),
      totalConfls2find(0),
      conflsFound(0),
      skipLA2(0),
      costByLA(0),
      nbClsRdctn(0),
      nbGrbgCllct(0),
      nbFixedByCores(0),
      nbCoreConfl(0),
      rslvLength(0),
      rslvLengthLimit(20000000000),
      nbRedn(0),
      nbRslv(0),
      nbRedn2(0),
      nbRslv2(0),
      fSbsmLimit(7)

{
  vec<Lit> dummy(1, lit_Undef);
  bwdsub_tmpunit = ca.alloc(dummy);
}

Solver::~Solver() {}

// simplify All
//
CRef Solver::simplePropagate() {
  if (falseLits.size() + costByLA >=
      UB) {  // no need to propagate if a soft conflict occurs
    softConflictFlag = true;
    return CRef_Undef;
  }
  CRef confl = CRef_Undef;
  int num_props = 0, myTicks = 0;
  softConflictFlag = false;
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
        s_ticks += myTicks;
        return CRef_Bin;
      }
      if (value(imp) == l_Undef) {
        if (!simpleUncheckEnqueue(imp, wbin[k].cref)) {
          if (falseLits.size() + costByLA >= UB) {
            softConflictFlag = true;
            return confl;
          }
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
      if (first != blocker) {
        i->blocker = first;
        if (value(first) == l_True) {
          *j++ = *i++;
          continue;
        }
      }
      assert(c.lastPoint() >= 2);
      if (c.lastPoint() > c.size()) c.setLastPoint(2);
      for (int k = c.lastPoint(); k < c.size(); k++) {
        if (value(c[k]) == l_Undef) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          //  Watcher w = Watcher(cr, first); i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(*i++);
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
          //   Watcher w = Watcher(cr, first); i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(*i++);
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
      //	i->blocker = first;
      *j++ = *i++;
      if (value(first) == l_False) {
        confl = cr;
        qhead = trail.size();
        // Copy the remaining watches:
        while (i < end) *j++ = *i++;
      } else {
        if (!simpleUncheckEnqueue(first, cr)) {
          if (falseLits.size() + costByLA >= UB) {
            qhead = trail.size();
            // Copy the remaining watches:
            while (i < end) *j++ = *i++;
          }
        }
      }
    NextClause:;
    }
    ws.shrink(i - j);
    if (sinzVars.size() > 0 && dynVar(var(p)) && confl == CRef_Undef &&
        falseLits.size() + costByLA < UB) {
      Var v = var(p);
      if ((value(v) == l_True &&
           (confl = sinzReasoningForDynLitTrue(mkLit(v))) != CRef_Undef) ||
          (value(v) == l_False &&
           (confl = sinzReasoningForDynLitFalse(mkLit(v))) != CRef_Undef)) {
        // if (UB==14)
        //   printf("c break by SinzVar\n");
        // printf("c ****purConflWithCard By dynVar in simple UP\n");
        break;
      }
    }
    // if (confl == CRef_Undef)
    // 	if (shortenSoftClauses(p))
    // 	  break;
  }
  s_propagations += num_props;
  s_ticks += myTicks;

  if (confl == CRef_Undef && falseLits.size() + costByLA >= UB)
    softConflictFlag = true;

  return confl;
}

// the soft lits in the locked isets falsified by the main UP must not counted
// two times:
//  in falseLits.size() and in isets
// So, they are counted in falseLits.size() but not in isets by using
// rootNbIsets--. But they are used to decrease the lock of the isets by calling
// decrmentIsetLock(iset)
void Solver::updateIsetLock(int savedFalseLits) {
  return;
  for (int i = savedFalseLits; i < falseLits.size(); i++) {
    Lit p = falseLits[i];
    if (inCore[var(p)] != NON) {
      int core = getLockedVarCoreForLK(var(p));
      if (litLock[var(p)] > 0 && getCoreLock(core) > 0) {
        decrmentCoreLock(core);
        rootNbIsets--;
      }
      vec<Lit>& lits = cores[inCore[var(p)]].lits;
      for (int k = 0; k < lits.size(); k++) {
        Var v = var(lits[k]);
        if (litLock[v] == 1 && value(lits[k]) == l_Undef) litLock[v] = 0;
      }
    }
  }
}

bool Solver::simpleUncheckEnqueue(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var v = var(p);
  assigns[v] =
      lbool(!sign(p));  // this makes a lbool object whose value is sign(p)
  // vardata[x] = mkVarData(from, decisionLevel());
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  vardata[v].index = trail.size();
  trail.push_(p);

  if (auxiVar(v) &&
      value(softLits[v]) == l_False) {  // a soft clause is falsified
    assert(softLits[v] == ~p);
    falseLits.push(softLits[v]);
    if (!unLockedSoftVar(v)) {
      int coreId = getLockedVarCoreForLK(v);
      decrmentCoreLock(coreId);
      unLockVars.push(v);
      // decrmentLitLock(v);
      costByLA--;
      if (!coreLocked(inCore[v])) setCoreUnlockTime(inCore[v], trailIndex(v));
    } else
      return false;
  }
  return true;
  // if (var(p) == 44845 && trail.size() == 21508 && decisionLevel() == 0 &&
  // starts==6)
  //   printf("**********\n");
}

void Solver::cancelUntilTrailRecord() {
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Var x = var(trail[c]);
    assigns[x] = l_Undef;
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
  falseLits.shrink(falseLits.size() - falseLitsRecord);

  restoreCoreLock(unLockVarsRecord);
}

void Solver::litsEnqueue(int cutP, Clause& c) {
  for (int i = cutP; i < c.size(); i++) {
    simpleUncheckEnqueue(~c[i]);
  }
}

bool Solver::removed(CRef cr) { return ca[cr].mark() == 1; }

void Solver::simpleAnalyze(CRef confl, vec<Lit>& out_learnt, bool True_confl,
                           bool flysbsmrslv) {
  int pathC = 0;
  Lit p;  // = lit_Undef;
  int index = trail.size() - 1;
  failedLits.clear();

  if (confl == CRef_Bin) {
    // assert(level(var(binConfl[0])) > 0);
    // assert(level(var(binConfl[1])) > 0);
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
  } else {
    Clause& c = ca[confl];            // c can be binary clause
    if (True_confl && c.size() == 2)  // && value(c[0]) == l_False) {
      pushTrueLitAt0(c);
    // 	assert(value(c[1]) == l_True);
    // 	Lit tmp = c[0];
    // 	c[0] = c[1], c[1] = tmp;
    // }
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
      // reason_clause.push(confl);
      Clause& c = ca[confl];
      // Special case for binary clauses
      // The first one has to be SAT
      if (c.size() == 2 && value(c[0]) == l_False) {
        assert(value(c[1]) == l_True);
        Lit tmp = c[0];
        c[0] = c[1], c[1] = tmp;
      }
      int nbSeen = 0, nbNotSeen = 0;
      int resolventSize = pathC + out_learnt.size();
      // if True_confl==true, then choose p begin with the 1th index of c;
      for (int j = 1; j < c.size(); j++) {
        Lit q = c[j];
        Var v = var(q);
        if (level(v) > 0) {
          if (seen[v])
            nbSeen++;
          else {
            nbNotSeen++;
            seen[v] = 1;
            pathC++;
          }
        }
      }
      assert(resolventSize == pathC + out_learnt.size() - nbNotSeen);
      if (flysbsmrslv && p == c[0] && nbSeen >= resolventSize &&
          !hardened[var(p)])
        reduceClause(confl, pathC);
      // printf("b\n");
    } else {
      out_learnt.push(~p);  // seen[var(p)] = 1;
    }
  }
  // for(int i=0; i<out_learnt.size(); i++)
  //   seen[var(out_learnt[i])] = 0;
}

void Solver::simpleAnalyzeSoftConflict(vec<Lit>& out_learnt) {
  int pathC = 0;
  Lit p;
  CRef confl;
  int index = trail.size() - 1;
  failedLits.clear();

  for (int a = falseLitsRecord; a < falseLits.size(); a++) {
    Var v = var(falseLits[a]);
    if (!seen[v] && level(v) > 0 &&
        (inCore[v] == NON ||
         (!coreLocked(
             inCore[v])))) {  // && trailIndex(v)>coreUnlockTime(inCore[v]) ) ))
                              // {
      seen[v] = 1;
      pathC++;
      /*  if (inCore[v] != NON) {
         assert(unlockVar[v] == var_Undef);
           int coreId=getLockedVarCoreForLK(v);
           vec<int>& myInconfls = getSubCoreIds(coreId);
           for(int i=0; i<myInconfls.size(); i++) {
             vec<Lit>& lits = getCoreOwnLits(myInconfls[i]);
             for(int j=0; j<lits.size(); j++) {
                     if (value(lits[j]) == l_False && !seen[var(lits[j])] &&
       level(var(lits[j])) > 0) { seen[var(lits[j])] = 1; pathC++;
                     }
             }
           }
         else {
           Var x=unlockVar[v];
           if (!seen[x]) {
             assert(level(x) > 0);
             assert(inCore[x] == inCore[v] && value(softLits[x]) == l_False);
             seen[x] = 1; pathC++;
           }
         }
       } */
    }
  }

  // if (pathC < UB)
  //   printf("pathC %d, falseLits: %d, isets %d, UB %" PRIu64"\n",
  // 	     pathC, falseLits.size(), rootNbIsets, UB);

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
    // if (pathC + out_learnt.size() == 0 && confl != CRef_Undef)
    // 	printf("b\n");
    if (confl == CRef_Undef)
      out_learnt.push(~p);
    else {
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
}

bool Solver::simplifyLearnt(Clause& c, CRef cr, vec<Lit>& lits) {
  setBeginRecords();
  failedLits.clear();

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
    // detachClause(cr, true);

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
        simpleUncheckEnqueue(~lits[i]);
        lits[j++] = lits[i];
        confl = simplePropagate();
        if (confl != CRef_Undef || softConflictFlag) {
          break;
        }
      } else {
        if (value(lits[i]) == l_True) {
          // printf("///@@@ uncheckedEnqueue:index = %d. l_True\n", i);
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
        simpleAnalyzeSoftConflict(simp_learnt_clause);
        softConflictFlag = false;
      } else {
        if (True_confl == true) {
          assert(implied != lit_Undef);
          simp_learnt_clause.push(implied);
        }
        simpleAnalyze(confl, simp_learnt_clause, True_confl);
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
    }
    cancelUntilTrailRecord();

    simplified_length_record += lits.size();
    return true;
  }
}

void Solver::simpleSortClausesByVarActs(vec<CRef>& cs, vec<double>& activity,
                                        unsigned learntType) {
  localActivity.shrink_(localActivity.size());
  localIndex.shrink_(localIndex.size());
  for (int i = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.mark() == learntType) {
      assert(c.size() > 1);
      double minAct = 1e101;
      bool satisfiedAt0 = false;
      for (int j = 0; j < c.size(); j++) {
        Lit p = c[j];
        if (value(p) == l_True && level(var(p)) == 0) {
          satisfiedAt0 = true;
          removeClause(cs[i]);
          break;  // satisfied at level 0
        }
        if (value(p) == l_Undef || level(var(p)) > 0) {
          if (minAct > activity[var(p)]) {
            minAct = activity[var(p)];
          }
        }
      }
      if (!satisfiedAt0) {
        localIndex.push(localActivity.size());
        assert(c.lbd() > 0);
        localActivity.push(mkLocalAct(cs[i], minAct));
      }
    }
  }
  sort(localIndex, localAct_gt(localActivity));

  cs.shrink_(cs.size());
  for (int i = 0; i < localIndex.size(); i++) {
    cs.push(localActivity[localIndex[i]].cr);
  }

#ifndef NDEBUG
  double myMinAct = 0;  // myMinAct3=0;
  for (int i = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    assert(c.mark() == learntType);
    assert(c.size() > 1);
    double minAct = 1e101;
    for (int j = 0; j < c.size(); j++) {
      Lit p = c[j];
      if (value(p) == l_Undef || level(var(p)) > 0) {
        if (minAct > activity[var(p)]) {
          minAct = activity[var(p)];
        }
      }
    }
    if (i > 0) {
      assert(myMinAct >= minAct);
      assert(localActivity[localIndex[i - 1]].act >=
             localActivity[localIndex[i]].act);
    }
    myMinAct = minAct;
  }
#endif
  //  sort(learnts_local, reduceDB_lt(ca));
}

#define simplifyTicksLimit 1000000000

bool Solver::simplifyLearnt_core() {
#ifdef printVivificationData
  int learnts_core_size_before = learnts_core.size();
  int nbSimplified = 0, nbSimplifing = 0, nbShortened = 0;
  double begTime = cpuTime();
#endif
  int ci, cj;
  vec<Lit> lits;
  uint64_t saved_s_ticks = s_ticks;

  simpleSortClausesByVarActs(learnts_core,
                             (VSIDS ? activity_VSIDS : activity_CHB), CORE);

  for (ci = 0, cj = 0; ci < learnts_core.size(); ci++) {
    CRef cr = learnts_core[ci];
    Clause& d = ca[cr];

    if (removed(cr))
      continue;
    else if ((d.simplified() && !WithNewUB) ||
             d.touched() + coreInactiveLimit < conflicts || d.activity() == 0 ||
             s_ticks - saved_s_ticks > simplifyTicksLimit) {
      learnts_core[cj++] = learnts_core[ci];
#ifdef printVivificationData
      nbSimplified++;
#endif
    } else {
      int initSize = d.size();
      nbSimplifing++;
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < d.size(); i++) add_oc.push(d[i]);
      }
      if (simplifyLearnt(d, cr, lits)) {
        if (drup_file && add_oc.size() != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
//                    binDRUP('d', add_oc, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");

//                      fprintf(drup_file, "d ");
//                     for (int i = 0; i < add_oc.size(); i++)
//                         fprintf(drup_file, "%i ", (var(add_oc[i]) + 1) * (-2
//                         * sign(add_oc[i]) + 1));
//                     fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        // both c and d are for ca[cr], but ca can be deplaced by simplifyLearnt
        // when encoding cardinality clauses. So, need to re-define reference to
        // ca[cr]
        Clause& c = ca[cr];
        if (lits.size() == 1) {
          int savedFalseLits = falseLits.size();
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
          updateIsetLock(savedFalseLits);
        } else {
          if (initSize > lits.size()) {
#ifdef printVivificationData
            nbShortened++;
#endif
            detachClause(cr, true);
            for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
            c.shrink(c.size() - lits.size());
            attachClause(cr);
            c.calcAbstraction();
            // nblevels = computeLBD(c);
            // if (nblevels < c.lbd()){
            // printf("lbd-before: %d, lbd-after: %d\n", c.lbd(), nblevels);
            //    c.set_lbd(nblevels);
            //}
          }
          learnts_core[cj++] = learnts_core[ci];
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
      "c nbL_core %d / %d, nbSmplfed: %d, nbSmpfin: %d, of which nbShrtn: %d, "
      "ticks %" PRIu64 "(%" PRIu64 "), time %4.2lf\n",
      learnts_core_size_before, learnts_core.size(), nbSimplified, nbSimplifing,
      nbShortened, s_ticks - saved_s_ticks, s_ticks, cpuTime() - begTime);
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
  int learnts_tier2_size_before = learnts_tier2.size();
  int nbSimplified = 0, nbSimplifing = 0, nbShortened = 0;
  double begTime = cpuTime();
#endif
  //    unsigned int nblevels;
  vec<Lit> lits;
  uint64_t saved_s_ticks = s_ticks;

  int ci, cj;
  // int limit;
  // if (learnts_tier2.size() > tier2Limit/2)
  //   //   limit = 0;
  //   {
  //   sort(learnts_tier2, reduceTIER2_lt(ca));
  //   // limit = learnts_tier2.size() - (tier2Limit/2);
  //   }

  simpleSortClausesByVarActs(learnts_tier2,
                             (VSIDS ? activity_VSIDS : activity_CHB), TIER2);

  for (ci = 0, cj = 0; ci < learnts_tier2.size(); ci++) {
    CRef cr = learnts_tier2[ci];
    Clause& d = ca[cr];

    if (removed(cr) || d.mark() != TIER2)
      continue;
    else if ((d.simplified() && !WithNewUB) || d.activity() == 0 ||
             s_ticks - saved_s_ticks > simplifyTicksLimit) {
      learnts_tier2[cj++] = learnts_tier2[ci];
#ifdef printVivificationData
      nbSimplified++;
#endif
    } else {
      int initSize = d.size();
      nbSimplifing++;
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < d.size(); i++) add_oc.push(d[i]);
      }
      if (simplifyLearnt(d, cr, lits)) {
        if (drup_file && add_oc.size() != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
//                    binDRUP('d', add_oc, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");

//                      fprintf(drup_file, "d ");
//                     for (int i = 0; i < add_oc.size(); i++)
//                         fprintf(drup_file, "%i ", (var(add_oc[i]) + 1) * (-2
//                         * sign(add_oc[i]) + 1));
//                     fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        // both c and d are for ca[cr], but ca can be deplaced by simplifyLearnt
        // when encoding cardinality clauses. So, need to re-define reference to
        // ca[cr]
        Clause& c = ca[cr];
        if (lits.size() == 1) {
          int savedFalseLits = falseLits.size();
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
          updateIsetLock(savedFalseLits);
        } else {
          if (initSize > lits.size()) {
#ifdef printVivificationData
            nbShortened++;
#endif
            detachClause(cr, true);
            for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
            c.shrink(c.size() - lits.size());
            attachClause(cr);
            c.calcAbstraction();
            // int nblevels = computeLBD(c);
            // if (nblevels < c.lbd()){
            //      //printf("lbd-before: %d, lbd-after: %d\n", c.lbd(),
            //      nblevels);
            //   c.set_lbd(nblevels);
            //}

            // if (c.lbd() <= core_lbd_cut){
            //     learnts_core.push(cr);
            //     c.mark(CORE);
            // }
            // else
            if (c.size() < c.lbd()) {
              c.set_lbd(c.size());
              if (c.lbd() <= core_lbd_cut) {
                learnts_core.push(cr);
                c.mark(CORE);
              } else
                learnts_tier2[cj++] = learnts_tier2[ci];
            } else
              learnts_tier2[cj++] = learnts_tier2[ci];
          } else
            learnts_tier2[cj++] = learnts_tier2[ci];
          c.setSimplified(3);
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
      "c nbL_tier2 %d / %d (core %d), nbSmpfed: %d, nbSmpfing: %d, of which "
      "nbShrtnd: %d, ticks %" PRIu64 "(%" PRIu64 "), time %4.2lf\n",
      learnts_tier2_size_before, learnts_tier2.size(), learnts_core.size(),
      nbSimplified, nbSimplifing, nbShortened, s_ticks - saved_s_ticks, s_ticks,
      cpuTime() - begTime);
#endif
  return true;
}

#define maxNbTestedVars 500

void Solver::cancelUntilTrailRecord1() {
  counter++;
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Var x = var(trail[c]);
    assigns[x] = l_Undef;
    seen2[toInt(trail[c])] = counter;
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
  falseLits.shrink(falseLits.size() - falseLitsRecord);

  restoreCoreLock(unLockVarsRecord);
}

Lit Solver::getRpr(Lit p) {
  while (rpr[toInt(p)] != lit_Undef) p = rpr[toInt(p)];
  assert(rpr[toInt(p)] == lit_Undef);
  return p;
}

void Solver::cancelUntilTrailRecord2(Lit p, int& nbeq, int& myNbSoftEq) {
  impliedLits.clear();
  p = getRpr(p);
  for (int c = trail.size() - 1; c >= trailRecord; c--) {
    Lit l = trail[c];
    assigns[var(l)] = l_Undef;
    if (seen2[toInt(l)] == counter)
      impliedLits.push(l);
    else if (seen2[toInt(~l)] == counter && !dynVar(var(l)) &&
             !dynVar(var(p))) {
      // p implies ~l and ~p implies l
      Lit q = getRpr(~l);
      if (p != q) {
        assert(rpr[toInt(p)] == lit_Undef && rpr[toInt(q)] == lit_Undef);
        assert(rpr[toInt(~p)] == lit_Undef && rpr[toInt(~q)] == lit_Undef);
        if (auxiVar(var(q)) && !auxiVar(var(p))) {
          Lit r = p;
          p = q;
          q = r;
        }
        if (dynVar(var(p)) && !dynVar(var(q))) {
          Lit r = p;
          p = q;
          q = r;
        }
        rpr[toInt(q)] = p;
        rpr[toInt(~q)] = ~p;
        nbeq++;
        equivLits.push(q);
        if (auxiVar(var(p)) && auxiVar(var(q))) myNbSoftEq++;
      }
    }
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
  falseLits.shrink(falseLits.size() - falseLitsRecord);

  restoreCoreLock(unLockVarsRecord);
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
      if (!seen[v] && level(v) > 0 &&
          (inCore[v] == NON ||
           (!coreLocked(
               inCore[v])))) {  // && trailIndex(v)>coreUnlockTime(inCore[v]) )
                                // )) {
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
    else {
      assert(confl != CRef_Undef);
      Clause& c = ca[confl];
      if (c.size() == 2) pushTrueLitAt0(c);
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
  if (uips.size() > 2 && confl == CRef_Undef)
    printf("c %d uips in fl by softConfl******\n", uips.size());
}

bool Solver::failedLiteralDetection() {
  int maxNoFail = 0, nbeq = 0, myNbSoftEq = 0;
  CRef confl;
  bool res = true;
  uint64_t saved_s_ticks = s_ticks;

#ifdef printFailLiteralDetectionData
  int initTrail = trail.size(), nbI = 0, nbFailedLits = 0, nbTested = 0;
  double begTime = cpuTime();
  uint64_t saved_s_up = s_propagations;
#endif

  setBeginRecords();
  // while ((maxNoFail <= maxNbTestedVars)) { // && (s_ticks - saved_s_ticks <
  // simplifyTicksLimit)) {
  while ((maxNoFail < 1) || (maxNoFail <= maxNbTestedVars &&
                             (s_ticks - saved_s_ticks < rslvLengthLimit))) {
    Lit p = simplePickBranchLit();
    if (p == lit_Undef) break;
    // assert(!order_heap_VSIDS.inHeap(194));
    // if (nbTested == 617)
    //   printf("sdfse ");

    // if (watches_bin[p].size() > 0 || watches_bin[~p].size() > 0) {
    //   nbTested++;
    //   if (watches_bin[p].size() < watches_bin[~p].size())
    // 	p = ~p;
    //   assert(watches_bin[p].size() > 0);
    //   if (watches_bin[p].size() > 0) {
    if (dynVar(var(p))) {
      testedVars.push(var(p));
      continue;
    }
#ifdef printFailLiteralDetectionData
    nbTested++;
#endif
    simpleUncheckEnqueue(p);
    confl = simplePropagate();
    if (confl != CRef_Undef || softConflictFlag) {
      vec<Lit> uips;
      // if (confl != CRef_Undef)
      getUIPs(confl, p, uips);
      maxNoFail = 0;
      cancelUntilTrailRecord();
      softConflictFlag = false;
      int savedFalseLits = falseLits.size();
      //      if (confl != CRef_Undef)
      for (int i = uips.size() - 1; i >= 0; i--) uncheckedEnqueue(~uips[i]);
      //      else
      //        uncheckedEnqueue(~p);
      assert(value(p) == l_False);
      assert(decisionLevel() == 0);
      if (propagate() != CRef_Undef || softConflictFlag == true) {
        res = false;
        break;
      }
      updateIsetLock(savedFalseLits);
      setBeginRecords();
#ifdef printFailLiteralDetectionData
      nbFailedLits++;
#endif
    } else {
      cancelUntilTrailRecord1();
      simpleUncheckEnqueue(~p);
      confl = simplePropagate();
      if (confl != CRef_Undef || softConflictFlag) {
        vec<Lit> uips;
        // if (confl != CRef_Undef)
        getUIPs(confl, ~p, uips);
        maxNoFail = 0;
        cancelUntilTrailRecord();
        softConflictFlag = false;
        int savedFalseLits = falseLits.size();
        //       if (confl != CRef_Undef)
        for (int i = uips.size() - 1; i >= 0; i--) uncheckedEnqueue(~uips[i]);
        //        else
        //	        uncheckedEnqueue(p);
        assert(value(p) == l_True);
        if (propagate() != CRef_Undef || softConflictFlag == true) {
          res = false;
          break;
        }
        updateIsetLock(savedFalseLits);
        setBeginRecords();
//	trailRecord = trail.size();  falseLitsRecord = falseLits.size();
#ifdef printFailLiteralDetectionData
        nbFailedLits++;
#endif
      } else {
        cancelUntilTrailRecord2(p, nbeq, myNbSoftEq);
        if (impliedLits.size() > 0) {
#ifdef printFailLiteralDetectionData
          nbI += impliedLits.size();
#endif
          maxNoFail = 0;
          int savedFalseLits = falseLits.size();
          for (int i = 0; i < impliedLits.size(); i++)
            uncheckedEnqueue(impliedLits[i]);
          if (propagate() != CRef_Undef || softConflictFlag == true) {
            res = false;
            break;
          }
          updateIsetLock(savedFalseLits);
          setBeginRecords();
          // trailRecord = trail.size();  falseLitsRecord = falseLits.size();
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
  if (nbTested > 0) {
    printf(
        "c FLits %d, nbI %d, fixedByFL %d, ttFixed %d, nbTested: %d, confl "
        "%" PRIu64 ", nbeq %d, nbSoftEq %d\n",
        nbFailedLits, nbI, trail.size() - initTrail, trail.size(), nbTested,
        conflicts, nbeq, myNbSoftEq);
    printf("c Flit cost: ticks %" PRIu64 "(avg %" PRIu64 ", perUP %" PRIu64
           "), s_UP %" PRIu64 "(avg %" PRIu64 "), time %4.2lf\n",
           s_ticks - saved_s_ticks, (s_ticks - saved_s_ticks) / nbTested,
           (s_ticks - saved_s_ticks) / (s_propagations - saved_s_up),
           s_propagations - saved_s_up,
           (s_propagations - saved_s_up) / nbTested, cpuTime() - begTime);
  } else
    printf("c no Flit tested\n");
#endif

  feasibleNbEq += nbeq;
  nbSoftEq += myNbSoftEq;

  return res;
}

bool Solver::cleanClause(CRef cr) {
  if (removed(cr)) return false;
  bool sat = false, false_lit = false;
  Clause& c = ca[cr];
  for (int i = 0; i < c.size(); i++) {
    if (level(var(c[i])) == 0) {
      if (value(c[i]) == l_True) {
        sat = true;
        break;
      } else if (value(c[i]) == l_False) {
        false_lit = true;
      }
    }
  }
  if (sat) {
    removeClause(cr);
    return false;
  } else {
    if (false_lit) {
      int li, lj;
      for (li = lj = 0; li < c.size(); li++) {
        if (level(var(c[li])) > 0 || value(c[li]) != l_False) {
          c[lj++] = c[li];
        } else
          assert(li > 1);
      }
      detachClause(cr, true);
      c.shrink(li - lj);
      attachClause(cr);
      c.calcAbstraction();
    }
    return true;
  }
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
      // ok = false;
      return false;
    }
    c.mark(1);
    ca.free(cr);
  } else {
    attachClause(cr);
    //    c.calcAbstraction();
    if (p2 == lit_Undef)  // cr was not in the list of targetV
      occurIn[targetV].push(cr);
  }
  return true;
}

bool Solver::extendEquivLitValue(int debut, bool all) {
  // bool toRepeat;
  //  do {
  //  toRepeat=false;
  for (int i = equivLits.size() - 1; i >= debut; i--) {
    Lit p = equivLits[i];
    Lit targetP = getRpr(p);
    if (!eliminated[var(targetP)] || all) {
      //	assert(value(targetP) != l_Undef);
      //	assert(!eliminated[var(targetP)] || value(p) == l_Undef);
      //	assert(value(p) == l_Undef || value(p) == value(targetP));
      //	if (value(p) == l_Undef) {
      if (value(targetP) == l_True) {
        assert(eliminated[var(p)] || value(p) != l_False);
        //  trail.push(p);
        assigns[var(p)] = lbool(!sign(p));
      } else if (value(targetP) == l_False) {
        assert(eliminated[var(p)] || value(p) != l_True);
        // trail.push(~p);
        assigns[var(p)] = lbool(sign(p));
      }
      //	}
    }
  }
  return true;
}

bool Solver::eliminateEqLits_(int& debut) {
  int nb = 0, savedNbEqUse = nbEqUse, rmSoft = 0, eqSoft = 0;
  bool toRepeat;
  do {
    toRepeat = false;
    for (int i = equivLits.size() - 1; i >= debut; i--) {
      Lit p = equivLits[i];
      Lit targetP = getRpr(p);
      if (value(p) == l_Undef && value(targetP) != l_Undef) {
        toRepeat = true;
        printf("c eqLits not both assigned\n");
        if (value(targetP) == l_True)
          uncheckedEnqueue(p);
        else
          uncheckedEnqueue(~p);
        if (propagate() != CRef_Undef || softConflictFlag == true) {
          // ok = false;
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
          // ok = false;
          return false;
        }
      }
    }
  } while (toRepeat);

  int mydebut = debut;

  do {
    toRepeat = false;
    for (int i = mydebut; i < equivLits.size(); i++) {
      Lit p = equivLits[i];
      Var v = var(p);

      if (eliminated[v]) continue;

      Lit targetP = getRpr(p);
      Var targetV = var(targetP);
      if (value(v) != l_Undef) {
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
      } else {
        //   printf("equiv %d: %d %d\n", i, v, targetV);
        if (value(targetP) != l_Undef && !eliminated[v]) {
          if (value(targetP) == l_True) {
            uncheckedEnqueue(p);
            // if (drup_file){
            //   vec<Lit> lits; lits.push(p); writeClause2drup('a', lits,
            //   drup_file);
            //}
          } else {
            uncheckedEnqueue(~p);
            // if (drup_file){
            //   vec<Lit> lits; lits.push(~p); writeClause2drup('a', lits,
            //   drup_file);
            //}
          }
          if (propagate() != CRef_Undef || softConflictFlag) {
            // ok = false;
            return false;
          }
          continue;
        }

        if (auxiVar(v) && auxiVar(targetV)) {
          if (sign(p) ^ sign(softLits[v]) != sign(targetP) ^
              sign(softLits[targetV])) {
            softLits[v] = lit_Undef;
            softLits[targetV] = lit_Undef;
            UB--;
            infeasibleUB--;
            nbCompSoftLitPairs++;
            rmSoft++;
            setDecisionVar(targetV, true);
            setDecisionVar(v, true);
            toRepeat = true;
            mydebut = 0;
            //  printf("reasoning %d: %d %d\n", i, v, targetV);
          } else {
            eqSoft++;
            continue;
          }
        } else if (auxiVar(v) && !auxiVar(targetV)) {
          rpr[toInt(targetP)] = p;
          rpr[toInt(~targetP)] = ~p;
          rpr[toInt(p)] = lit_Undef;
          rpr[toInt(~p)] = lit_Undef;

          assert(equivLits[i] == p);
          // for(int j = i+1; j<equivLits.size(); j++)
          //   equivLits[j-1] = equivLits[j];
          // equivLits[equivLits.size() - 1] = targetP;

          equivLits[i] = targetP;

          Lit tmpP = p;
          p = targetP;
          targetP = tmpP;
          Var tmpV = v;
          v = targetV;
          targetV = tmpV;

          // i--;
          // continue;
        }
        assert(targetP == getRpr(p));
        assert(~targetP == getRpr(~p));
        assert(targetV == var(targetP));
        assert(v == var(p));

        vec<CRef>& cs = occurIn.lookup(v);
        assert(!auxiVar(v) || auxiVar(targetV));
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
        //     setDecisionVar(v, false);
        if (decision[v]) {
          setDecisionVar(v, false);
          if (!decision[targetV]) {
            setDecisionVar(targetV, true);
            // insertAuxiVarOrder(targetV);
            insertVarOrder(targetV);
          }
        }
        eliminatedVars.push(v);
        eliminated[v] = true;
        nb += cs.size();
      }
    }
  } while (toRepeat);

  if (verbosity >= 1) {
    printf(
        "c %d clauses modified by %d eqLits (debut %d, total %d) with %d eqUse "
        "and %d rmSoft, %d eqSoft\n",
        nb, equivLits.size() - debut, debut, equivLits.size(),
        nbEqUse - savedNbEqUse, rmSoft, eqSoft);
  }
  debut = equivLits.size();
  prevNbSoftEq = nbSoftEq;

  if (rmSoft > 0) {
    cancelCoresUntilBeginning();
    int i, j;
    for (i = 0, j = 0; i < allSoftLits.size(); i++)
      if (auxiVar(var(allSoftLits[i]))) allSoftLits[j++] = allSoftLits[i];

    allSoftLits.shrink(allSoftLits.size() - j);

    for (i = 0, j = 0; i < freeLitList.size(); i++) {
      Lit p = freeLitList[i];
      if (auxiVar(var(p)))
        freeLitList[j++] = p;
      else {
        assert(inFreeLitList[var(p)]);
        inFreeLitList[var(p)] = false;
      }
    }
    freeLitList.shrink(freeLitList.size() - j);

    for (i = 0, j = 0; i < allSoftLitsForCardC.size(); i++)
      if (auxiVar(var(allSoftLitsForCardC[i])))
        allSoftLitsForCardC[j++] = allSoftLitsForCardC[i];

    allSoftLitsForCardC.shrink(allSoftLitsForCardC.size() - j);

    for (i = 0, j = 0; i < conflLits.size(); i++)
      if (auxiVar(var(conflLits[i]))) conflLits[j++] = conflLits[i];
    conflLits.shrink(conflLits.size() - j);

    assert(decisionLevel() == 0);

    if (UB == falseLits.size() + 1) {
      hardenFromQuasiSoftConflict();
      if (propagate() != CRef_Undef) return false;
    }
  }
  if (smpOn) smpAfterElim();  // C15: the sample
  if (!pcEvent(1)) return false;  // MaxACDC (C16; step 6: a unit that is false at level 0)
  return true;
}

bool Solver::eliminateEqLits() {
  bool toDo;

  if (!backwardSubsume()) return false;

  toDo = false;
  if (equivLits.size() - prevEquivLitsNb > nbSoftEq - prevNbSoftEq) toDo = true;
  if (!toDo)
    for (int i = prevEquivLitsNb; i < equivLits.size(); i++) {
      Lit p = equivLits[i];
      Var v = var(p);
      if (value(v) == l_Undef && auxiVar(v)) {
        Lit targetP = getRpr(p);
        Var targetV = var(targetP);
        if (value(targetV) == l_Undef && auxiVar(targetV) &&
            (sign(p) ^ sign(softLits[v]) != sign(targetP) ^
             sign(softLits[targetV]))) {
          toDo = true;
          break;
        }
      }
    }
  if (!toDo) {
    return true;
  }

  collectClauses(learnts_local, LOCAL);
  collectClauses(isetClauses, LOCAL);
  collectClauses(hardens, LOCAL);
  //  collectClauses(cardinalityC, CORE);

  if (!eliminateEqLits_(prevEquivLitsNb)) return false;

  return true;
}

bool Solver::moreEliminateEqLits() {
  bool toDo = false, inference = false;
  for (int i = prevEquivLitsNb; i < equivLits.size(); i++) {
    Lit p = equivLits[i];
    Var v = var(p);
    if (value(v) == l_Undef && auxiVar(v)) {
      Lit targetP = getRpr(p);
      Var targetV = var(targetP);
      if (value(targetV) == l_Undef && auxiVar(targetV) &&
          (sign(p) ^ sign(softLits[v]) != sign(targetP) ^
           sign(softLits[targetV]))) {
        toDo = true;
        inference = true;
        break;
      }
    }
  }
  if (!toDo && equivLits.size() - prevEquivLitsNb > nbSoftEq - prevNbSoftEq)
    toDo = true;

  if (!toDo) return true;

  bool PBCremoved = false;
  if (inference && cardinalityC.size() > 0) {
    for (int ci = 0; ci < cardinalityC.size(); ci++)
      removeClause(cardinalityC[ci]);
    cardinalityC.clear();
    collectDynVars();
    watches.cleanAll();
    watches_bin.cleanAll();
    checkGarbage();
    PBCremoved = true;
  }
  occurIn.init(nVars());
  for (int i = 0; i < nVars(); i++) occurIn[i].clear();

#ifdef printElimVarsData
  printf(
      "c original clauses %d, learnts_core %d, learnts_tier2 %d, learnts_local "
      "%d\n",
      clauses.size(), learnts_core.size(), learnts_tier2.size(),
      learnts_local.size());
#endif
  collectClauses(clauses);
  collectClauses(learnts_core, CORE);
  if (smpOn) smpCollect(false);  // C15: the sample
  collectClauses(learnts_tier2, TIER2);

  collectClauses(learnts_local, LOCAL);
  collectClauses(isetClauses, LOCAL);
  collectClauses(hardens, LOCAL);

  if (!eliminateEqLits_(prevEquivLitsNb)) return false;

  if (PBCremoved) addCardinalityConstraints();

  return true;
}

void Solver::removeClauseFromOccur(CRef dr, bool strict) {
  Clause& d = ca[dr];
  if (strict)
    for (int i = 0; i < d.size(); i++) {
      remove(occurIn[var(d[i])], dr);
      if (!d.learnt()) {
        n_occ[toInt(d[i])]--;
        updateElimHeap(var(d[i]));
      }
    }
  else
    for (int i = 0; i < d.size(); i++) {
      occurIn.smudge(var(d[i]));
      if (!d.learnt()) {
        n_occ[toInt(d[i])]--;
        updateElimHeap(var(d[i]));
      }
    }
}

void Solver::purgeClauses(vec<CRef>& cs) {
  int j, k;
  for (j = 0, k = 0; j < cs.size(); j++) {
    CRef cr = cs[j];
    if (!removed(cr)) cs[k++] = cr;
  }
  cs.shrink(j - k);
}

void Solver::collectClauses(vec<CRef>& clauseSet, int learntType,
                            bool toSubsume) {
  int i, j;
  // if (starts == 12)
  //   printf("sdfsqd ");
  for (i = 0, j = 0; i < clauseSet.size(); i++) {
    CRef cr = clauseSet[i];
    if (removed(cr)) continue;
    Clause& c = ca[cr];
    if (c.learnt() && c.mark() != (uint32_t)learntType) continue;
    if (cleanClause(cr)) {
      if (c.learnt())
        for (int k = 0; k < c.size(); k++) {
          occurIn[var(c[k])].push(cr);
        }
      else {
        for (int k = 0; k < c.size(); k++) {
          occurIn[var(c[k])].push(cr);
          n_occ[toInt(c[k])]++;
        }
        nbOriClsLits += c.size();
      }
      clauseSet[j++] = cr;
      // subsumptionQueue.insert(cr);
      // if (toSubsume && (c.learnt() || c.size()==2))
      if (toSubsume && c.size() <= fSbsmLimit) subsumptionQueue.push(cr);
    }
  }
  clauseSet.shrink(i - j);
}

bool Solver::simpleStrengthenClause(CRef cr, Lit l) {
  Clause& c = ca[cr];
  assert(decisionLevel() == 0);

  if (c.size() == 2) {
    removeClause(cr);
    removeClauseFromOccur(cr);
    c.strengthen(l);
  } else {
    if (drup_file) {
#ifdef BIN_DRUP
      binDRUP('d', c, drup_file);
#else
      fprintf(drup_file, "d ");
      for (int i = 0; i < c.size(); i++)
        fprintf(drup_file, "%i ", (var(c[i]) + 1) * (-2 * sign(c[i]) + 1));
      fprintf(drup_file, "0\n");
#endif
    }
    detachClause(cr, true);
    c.strengthen(l);
    remove(occurIn[var(l)], cr);
    if ((value(c[0]) == l_False && level(var(c[0])) == 0) ||
        (value(c[1]) == l_False && level(var(c[1])) == 0)) {
      int i, j;
      for (i = 0, j = 0; i < c.size(); i++)
        if (value(c[i]) != l_False || level(var(c[i])) > 0)
          c[j++] = c[i];
        else
          remove(occurIn[var(c[i])], cr);
      c.shrink(i - j);
    }
    if (c.size() > 1) {
      attachClause(cr);
      // FIX: this is too inefficient but would be nice to have (properly
      // implemented) if (!find(subsumptionQueue, &c))
      // subsumptionQueue.insert(cr);
      if (c.size() <= fSbsmLimit) subsumptionQueue.push(cr);
    } else if (c.size() == 0)
      return false;
    else if (c.size() == 1) {  // && value(c[0]) == l_True && level(var(c[0])) == 0) {
      c.mark(1);
      ca.free(cr);
      removeClauseFromOccur(cr);
    }
  }
  return c.size() == 1
             ? enqueue(c[0]) && (propagate() == CRef_Undef && !softConflictFlag)
             : true;
}

bool Solver::subsumeClauses(CRef cr, int& subsumed, int& deleted_literals) {
  Clause& c = ca[cr];
  assert(c.size() > 1 ||
         value(c[0]) == l_True);  // Unit-clauses should have been propagated
                                  // before this point.
  // Find best variable to scan:
  Var best = var(c[0]);
  for (int i = 1; i < c.size(); i++)
    if (occurIn[var(c[i])].size() < occurIn[best].size()) best = var(c[i]);

  // Search all candidates:
  vec<CRef>& _cs = occurIn.lookup(best);
  CRef* cs = (CRef*)_cs;
  for (int j = 0; j < _cs.size(); j++) {
    assert(!removed(cr));
    CRef dr = cs[j];
    if (dr != cr && !removed(dr) && !acdcSkipSbsm(dr)) {  // MaxACDC (C18, step 7)
      Clause& d = ca[dr];
      Lit l = subsume(c, d);  // c.subsumes(d);
      if (l == lit_Undef) {
        if (c.learnt() && !d.learnt()) {
          if (c.size() < d.size()) {
            nbOriClsLits -= (d.size() - c.size());
            detachClause(dr, true);
            removeClauseFromOccur(dr, true);
            for (int k = 0; k < c.size(); k++) {
              d[k] = c[k];
              vec<CRef>& cls = occurIn[var(d[k])];
              int m;
              for (m = 0; m < cls.size(); m++)
                if (cls[m] == cr) {
                  cls[m] = dr;
                  break;
                }
              assert(m < cls.size());
            }
            d.shrink(d.size() - c.size());
            d.setAbs(c.abstraction());
            d.setSimplified(c.simplified());
            d.set_lbd(c.lbd());
            d.setLastPoint(c.lastPoint());
            attachClause(dr);
          } else
            removeClauseFromOccur(cr);
          subsumed++;
          removeClause(cr);
          if (ca[dr].size() <= fSbsmLimit) subsumptionQueue.push(dr);
          return true;
        } else {
          if (!d.learnt()) nbOriClsLits -= d.size();
          subsumed++, removeClause(dr);
          removeClauseFromOccur(dr);
        }
      } else if (l != lit_Error) {
        if (!d.learnt()) nbOriClsLits--;
        deleted_literals++;
        if (!simpleStrengthenClause(dr, ~l)) return false;
        // Did current candidate get deleted from cs? Then check candidate at
        // index j again:
        if (var(l) == best) j--;
      }
    }
  }
  return true;
}

#define sbsmFailLimit 5000000

struct clauseSize_lt {
  ClauseAllocator& ca;
  clauseSize_lt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) { return ca[x].size() < ca[y].size(); }
};

bool Solver::backwardSubsume() {
#ifdef analyzeRunRimes
  double debutBkwdSbsmTime = cpuTime();
#endif

  int savedTrail = trail.size();  // savedOriginal;
  int subsumed = 0, deleted_literals = 0;

#ifdef printBackWardSubsumeData
  uint64_t sbsmTtlg0 = sbsmTtlg, sbsmAbsFail0 = sbsmAbsFail, allsbsm0 = allsbsm,
           smeq0 = smeq;
  double sbsmTime = cpuTime();
  int mySavedTrail = trail.size(), nbSubsumes = 0;
#endif
  uint64_t mysbsmAbsFail0 = sbsmAbsFail, savedrslvLength = rslvLength;

  subsumptionQueue.clear();
  //  int nv = cardinalityC.size() > 0 ? nVars() : staticNbVars;
  occurIn.init(nVars());
  for (int i = 0; i < nVars(); i++) occurIn[i].clear();

#ifdef printBackWardSubsumeData
  printf(
      "c original clauses %d, learnts_core %d, learnts_tier2 %d, learnts_local "
      "%d\n",
      clauses.size(), learnts_core.size(), learnts_tier2.size(),
      learnts_local.size());
#endif
  collectClauses(clauses, 0, true);

  if (clauses.size() > 1000000) {
    subsumptionQueue.clear();
    if (clauses.size() < 10000000)
      for (int i = 0; i < clauses.size(); i++) {
        CRef cr = clauses[i];
        if (ca[cr].size() == 2) subsumptionQueue.push(cr);
      }
  }

  collectClauses(learnts_core, CORE, true);
  if (smpOn) smpCollect(true);  // C15: the sample
  collectClauses(learnts_tier2, TIER2, true);
  collectClauses(cardinalityC, CORE, true);
  //  collectClauses(learnts_local, LOCAL, true);
  //  savedOriginal = clauses.size();

  sort(subsumptionQueue, clauseSize_lt(ca));
  int initQueueSize = subsumptionQueue.size();
  assert(decisionLevel() == 0);
  while (subsumptionQueue.size() > 0 || savedTrail < trail.size()) {
    // Check top-level assignments by creating a dummy clause and placing it in
    // the queue:
    if (subsumptionQueue.size() == 0 && savedTrail < trail.size()) {
      Lit l = trail[savedTrail++];
      ca[bwdsub_tmpunit][0] = l;
      ca[bwdsub_tmpunit].calcAbstraction();
      // subsumptionQueue.insert(bwdsub_tmpunit);
      subsumptionQueue.push(bwdsub_tmpunit);
    }

    for (int i = 0; i < subsumptionQueue.size(); i++) {
      if (i == initQueueSize) {
#ifdef printBackWardSubsumeData
        printf(
            "c initQueue %d, %d subsumed, %d deleted literals, %d fixed vars "
            "(%d)\n",
            initQueueSize, subsumed, deleted_literals,
            trail.size() - mySavedTrail, trail.size());
        //	mySavedTrail=trail.size();
        printf("c subsumption queue grows to %d\n", subsumptionQueue.size());
#endif
        initQueueSize = subsumptionQueue.size();
        int j, k;
        for (j = 0, k = i; k < subsumptionQueue.size(); k++)
          subsumptionQueue[j++] = subsumptionQueue[k];
        subsumptionQueue.shrink(k - j);
        i = -1;
        continue;
      }

      CRef cr = subsumptionQueue[i];  // subsumptionQueue.peek();
                                      // subsumptionQueue.pop();
      if (removed(cr)) continue;
#ifdef printBackWardSubsumeData
      nbSubsumes++;
#endif
      if (!subsumeClauses(cr, subsumed, deleted_literals)) {
        printf("c a conflict is found during backwardSubsumptionCheck\n");
        occurIn.cleanAll();
#ifdef analyzeRunRimes
        bkwdSbsmTime += cpuTime() - debutBkwdSbsmTime;
#endif
        return false;
      }
      if (sbsmAbsFail - mysbsmAbsFail0 > sbsmFailLimit ||
          rslvLength - savedrslvLength > rslvLengthLimit)
        break;
    }
    subsumptionQueue.clear();
    mysbsmAbsFail0 = sbsmFailLimit;
  }
#ifdef printBackWardSubsumeData
  printf(
      "c %d subsumptions, %5d subsumed, %5d deleted literals, %5d fixed vars\n",
      nbSubsumes, subsumed, deleted_literals, trail.size() - mySavedTrail);
#endif
  occurIn.cleanAll();

#ifdef printBackWardSubsumeData
  float rate1, rate2;
  if (allsbsm == allsbsm0) {
    rate1 = 0;
    rate2 = 0;
  } else {
    rate1 = (float)(sbsmTtlg - sbsmTtlg0) / (allsbsm - allsbsm0);
    rate2 = (float)(sbsmAbsFail - sbsmAbsFail0) / (allsbsm - allsbsm0);
  }
  printf("c allsbsm %" PRIu64 "(%" PRIu64 "), sbsmTtlg %" PRIu64 "(%" PRIu64
         ", %5.4f), sbsmAbsFail %" PRIu64 "(%" PRIu64 ", %5.4f), smeq %" PRIu64
         "(%" PRIu64 ")\n",
         allsbsm - allsbsm0, allsbsm, sbsmTtlg - sbsmTtlg0, sbsmTtlg, rate1,
         sbsmAbsFail - sbsmAbsFail0, sbsmAbsFail, rate2, smeq - smeq0, smeq);
  double thissbsmtime = cpuTime() - sbsmTime;
  printf("c sbsmTime %5.2lfs, rslvLenght %" PRIu64 "\n", thissbsmtime,
         rslvLength - savedrslvLength);
  totalsbsmTime += thissbsmtime;
#endif
#ifdef analyzeRunRimes
  bkwdSbsmTime += cpuTime() - debutBkwdSbsmTime;
#endif
  return true;
}

bool Solver::simplifyAll() {
#ifdef analyzeRunRimes
  double debutTime = cpuTime();
#endif
  ////
  simplified_length_record = original_length_record = 0;

  if (!ok || propagate() != CRef_Undef) return false;  // ok = false;

  if (!failedLiteralDetection()) {
#ifdef analyzeRunRimes
    simpTime += cpuTime() - debutTime;
#endif
    return false;
  }

  if (!simplifyLearnt_core()) {
#ifdef analyzeRunRimes
    simpTime += cpuTime() - debutTime;
#endif
    return false;
  }  // ok = false;
  if (!simplifyLearnt_tier2()) {
#ifdef analyzeRunRimes
    simpTime += cpuTime() - debutTime;
#endif
    return false;
  }  // ok = false;
  // if (!simplifyLearnt_local()) return false; //ok = false;
  // if (!simplifyLearnt_x(learnts_local)) false //return ok = false;
  // if (!simplifyUsedOriginalClauses()) false; //return ok = false;

  // if (WithNewUB)
  //   collectDynVars();

  WithNewUB = false;

#ifdef printReduceDBdata
  printf("c isetclauses size before reduction %d\n", isetClauses.size());
#endif

  reduceDB(isetClauses);

#ifdef printReduceDBdata
  printf("c isetclauses size after reduction %d\n", isetClauses.size());
#endif

  checkGarbage();

  ////
  // printf("c size_reduce_ratio     : %4.2f%%\n",
  //        original_length_record == 0 ? 0 : (original_length_record -
  //        simplified_length_record) * 100 / (double)original_length_record);
#ifdef analyzeRunRimes
  simpTime += cpuTime() - debutTime;
#endif
  return true;
}

struct clauseSize_gt {
  ClauseAllocator& ca;
  clauseSize_gt(ClauseAllocator& ca_) : ca(ca_) {}
  bool operator()(CRef x, CRef y) const { return ca[x].size() > ca[y].size(); }
};

#define simpLimit 100000000
#define tolerance 100

bool Solver::simplifyOriginalClauses() {
  int last_shorten = 0;
  vec<Lit> lits;

#ifdef printVivificationData
  int nbRemoved = 0, nbOriginalClauses_before = clauses.size(), nbShortened = 0,
      nbShortening = 0;
  int savedTrail = trail.size();
#endif

  int ci, cj;

  // sort(clauses, clauseSize_gt(ca));
  printf("c total nb of literals: %" PRIu64 "\n", clauses_literals);
  // if (clauses.size()> simpLimit) {
  //   printf("c too many original clauses (> %d), no original clause
  //   minimization \n",
  // 	     simpLimit);
  //   return true;
  // }

#ifdef printVivificationData
  double begin_simp_time = cpuTime();
#endif
  for (ci = 0, cj = 0; ci < clauses.size(); ci++) {
    CRef cr = clauses[ci];
    Clause& d = ca[cr];
    if (removed(cr)) continue;
    // if (ci - last_shorten > tolerance)
    //    clauses[cj++] = clauses[ci];
    // else
    if (s_propagations > simpLimit && ci - last_shorten > tolerance)
      clauses[cj++] = clauses[ci];
    else {
      if (drup_file) {
        add_oc.clear();
        for (int i = 0; i < d.size(); i++) add_oc.push(d[i]);
      }

      if (simplifyLearnt(d, cr, lits)) {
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
        // both c and d are for ca[cr], but ca can be deplaced by simplifyLearnt
        // when encoding cardinality clauses. So, need to re-define reference to
        // ca[cr]
        Clause& c = ca[cr];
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
          c.calcAbstraction();
          assert(c == ca[cr]);
          clauses[cj++] = clauses[ci];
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
  clauses.shrink(ci - cj);

#ifdef printVivificationData
  double avg;
  if (nbShortened > 0)
    avg = ((double)nbRemoved) / nbShortened;
  else
    avg = 0;
  printf(
      "c nbOriginalClauses before/after: %d / %d, nbShortening: %d, "
      "nbShortened: %d, avg nbLits removed: %4.2lf\n",
      nbOriginalClauses_before, clauses.size(), nbShortening, nbShortened, avg);
  printf("c Original clause minimization time: %5.2lfs, number UPs: %" PRIu64
         ", fixed %d\n",
         cpuTime() - begin_simp_time, s_propagations,
         trail.size() - savedTrail);
#endif

  return true;
}

//=================================================================================================
// Minor methods:

// Creates a new SAT variable in the solver. If 'decision' is cleared, variable
// will not be used as a decision variable (NOTE! This has effects on the
// meaning of a SATISFIABLE result).
//
Var Solver::newVar(bool sign, bool dvar) {
  int v = nVars();
  watches_bin.init(mkLit(v, false));
  watches_bin.init(mkLit(v, true));
  watches.init(mkLit(v, false));
  watches.init(mkLit(v, true));
  assigns.push(l_Undef);
  vardata.push(mkVarData(CRef_Undef, 0, 0));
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

  pathCs.push(0);

  imply.push(lit_Undef);
  imply.push(lit_Undef);

  activityLB.push(0);
  //  lastTested.push(0);
  softLits.push(lit_Undef);

  conflictLits.init(mkLit(v, false));
  conflictLits.init(mkLit(v, true));

  softVarLocked.push(0);
  //  inConflict.push(NON);
  unlockReason.push(var_Undef);

  inCore.push(NON);
  fixedInCore.push(NON);

  //  unlockReasonForLK.push(var_Undef);

  setDecisionVar(v, dvar);
  // testedVars.push(0);
  involved.push(0);

  rpr.push(lit_Undef);
  rpr.push(lit_Undef);

  savedDecision.push(false);

  eliminated.push(false);
  litTrail.push(0);
  litTrail.push(0);
  occurInLocal.init(v);

  n_occ.push(0);
  n_occ.push(0);
  elim_heap.insert(v);
  touched.push(0);

  curr_activity.push(0);

  litLock.push(0);
  unlockVar.push(var_Undef);

  myconflicted.push(0);
  inFreeLitList.push(false);

  hardened.push(false);

  return v;
}

bool Solver::addClause_(vec<Lit>& ps, unsigned weight) {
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
    if (hardWeight > 0 && weight >= hardWeight)
      return ok = false;
    else
      solutionCost += weight;
  } else if (hardWeight > 0 && weight >= hardWeight) {
    if (ps.size() == 1) {
      uncheckedEnqueue(ps[0]);
      return ok = (propagate() == CRef_Undef);
    } else {
      CRef cr = ca.alloc(ps, false);
      clauses.push(cr);
      attachClause(cr);
      //      weighVarInClauses(cr, weight);
      // if (ps.size()>maxOriClauseLength) maxOriClauseLength=ps.size();
      //      }
    }
  } else {
    CRef cr = ca.alloc(ps, false);
    softClauses.push(cr);
    //   attachSoftClause(cr);
    //  weights.push(weight);
  }
  return true;
}

// void Solver::attachSoftClause(CRef cr) {
//   const Clause& c = ca[cr];
//   OccLists<Lit, vec<softWatcher>, softWatcherDeleted>& ws = softWatches;
//   ws[~c[0]].push(softWatcher(cr));
//   softLiterals += c.size();
// }

// void Solver::detachSoftClause(CRef cr, bool strict) {
//     const Clause& c = ca[cr];
//     OccLists<Lit, vec<softWatcher>, softWatcherDeleted>& ws = softWatches;

//     if (strict){
//       remove(ws[~c[0]], softWatcher(cr));
//     }else{
//         // Lazy detaching: (NOTE! Must clean all watcher lists before garbage
//         collecting this clause) ws.smudge(~c[0]);
//     }
//     softLiterals -= c.size();
// }

// void Solver::removeSoftClause(CRef cr) {
//     Clause& c = ca[cr];

//     detachSoftClause(cr);
//     c.mark(1);
//     ca.free(cr);
// }

// void Solver::removeSoftSatisfied(vec<CRef>& cs)
// {
//     int i, j;
//     for (i = j = 0; i < cs.size(); i++){
//         Clause& c = ca[cs[i]];
//         if(c.mark()!=1){
//             if (satisfied(c))
//                 removeSoftClause(cs[i]);
//             else
//                 cs[j++] = cs[i];
//         }
//     }
//     cs.shrink(i - j);
// }

void Solver::attachClause(CRef cr) {
  const Clause& c = ca[cr];
  assert(c.size() > 1);
  OccLists<Lit, vec<Watcher>, WatcherDeleted>& ws =
      c.size() == 2 ? watches_bin : watches;
  ws[~c[0]].push(Watcher(cr, c[1]));
  ws[~c[1]].push(Watcher(cr, c[0]));
  if (c.learnt())
    learnts_literals += c.size();
  else
    clauses_literals += c.size();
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

bool Solver::satisfied(const Clause& c) const {
  for (int i = 0; i < c.size(); i++)
    if (value(c[i]) == l_True) return true;
  return false;
}

// Revert to the state at given level (keeping all assignment at 'level' but not
// beyond).
//
void Solver::cancelUntil(int blevel) {
  add_tmp.clear();
  if (decisionLevel() > blevel) {
    for (int c = trail.size() - 1; c >= trail_lim[blevel]; c--) {
      Var x = var(trail[c]);
      if (!VSIDS) {
        uint32_t age = conflicts - picked[x];
        if (age > 0) {
          uint32_t nbconfls =
              conflicted[x] + almost_conflicted[x] + (myconflicted[x] / 10);
          if (nbconfls > age) nbconfls = age;
          double adjusted_reward = ((double)(nbconfls)) / ((double)age);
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
      if (level(x) <= blevel)
        add_tmp.push(trail[c]);
      else {
        hardened[x] = false;
        if (phase_saving > 1 || (phase_saving == 1) && c > trail_lim.last())
          polarity[x] = sign(trail[c]);
        //   insertAuxiVarOrder(x);
        insertVarOrder(x);
        if (auxiVar(x) && !inFreeLitList[x]) {
          freeLitList.push(softLits[x]);
          inFreeLitList[x] = true;
        }
      }
    }
    qhead = trail_lim[blevel];
    trail.shrink(trail.size() - trail_lim[blevel]);
    trail_lim.shrink(trail_lim.size() - blevel);
    falseLits.shrink(falseLits.size() - falseLits_lim[blevel]);
    falseLits_lim.shrink(falseLits_lim.size() - blevel);

    cancelCoresUntil(blevel);
    unLockVars_lim.shrink(unLockVars_lim.size() - blevel);
    trueLockedLits_lim.shrink(trueLockedLits_lim.size() - blevel);
    cores_lim.shrink(cores_lim.size() - blevel);
    disabledCores_lim.shrink(disabledCores_lim.size() - blevel);
    costByLA_lim.shrink(costByLA_lim.size() - blevel);

    for (int i = add_tmp.size() - 1; i >= 0; i--) {
      Var x = var(add_tmp[i]);
      uncheckedEnqueue(add_tmp[i], level(x), reason(x));
    }
    if (pcOn) pcFreeReasons(blevel);  // MaxACDC (C12): the reasons of the undone literals
    if (encOn) {  // MaxACDC (C18, step 6): the last phase of decisions
      encCompCursor = 0;
      if (encCompLevel > blevel) encCompLevel = -1;
    }
  }
}

//=================================================================================================
// Major methods:

Lit Solver::pickBranchLit() {
  Var next = var_Undef;
  Heap<VarOrderLt>& order_heap = VSIDS ? order_heap_VSIDS : order_heap_CHB;

  // Activity based decision:
  while (next == var_Undef || value(next) != l_Undef ||
         (!decision[next] && !auxiVar(next)))
    if (order_heap.empty()) {
      for (int i = 0; i < savedAllSoftLits.size(); i++) {
        Lit p = savedAllSoftLits[i];
        if (auxiVar(var(p)) && value(p) == l_Undef &&
            !order_heap.inHeap(var(p)))
          order_heap.insert(var(p));
      }
      if (order_heap.empty()) {
        // MaxACDC (C18, step 6): then our open auxiliary variables, each
        // with the value of its role; lit_Undef only when none is left.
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
          if (order_heap_CHB.inHeap(v)) order_heap_CHB.increase(v);
          canceled[v] = conflicts;
          v = order_heap_CHB[0];
          age = conflicts - canceled[v];
        }
      }
#endif
      next = order_heap.removeMin();
    }

  // if (dynVar(next))
  //   printf("a");

  return mkLit(next, polarity[next]);
}

void Solver::reduceClause(CRef cr, int pathC) {
  // MaxACDC (C12): a temporary clause of the constraints is neither attached
  // nor kept, so it is not strengthened.
  if (pcOn && pcTemp(ca[cr])) return;
  nbFlyReduced++;
  Clause& c = ca[cr];
  assert(value(c[0]) == l_True);
  // if (feasible || c.learnt()) {
  if (pathC == 1) {
    clauseMinuslits.push(mkClauseMinusLit(cr, c[0], c.size()));
    // if (c.learnt())
    // 	removeClause(cr);
    // the clause learnt from the conflict will take the place of cr
    return;
  }
  detachClause(cr, true);
  int max_i = 2;
  // Find the first literal assigned at the next-highest level:
  for (int i = 3; i < c.size(); i++)
    if (level(var(c[i])) >= level(var(c[max_i]))) max_i = i;
  // here c must contain at least 3 literals assigned at level(var(c[1])): c[0],
  // c[1] and c[max_i], otherwise pathC==1, where c[0] is satisfied
  assert(level(var(c[1])) == level(var(c[max_i])));
  // put this literal at index 0:
  c[0] = c[max_i];

  for (int i = max_i + 1; i < c.size(); i++) c[i - 1] = c[i];
  c.shrink(1);
  attachClause(cr);
#ifdef checkWrongOptValue
  checkClauseSol(cr);
#endif
  //}
}

// c must be an asserting binary clause used in conflict analyze
void Solver::pushTrueLitAt0(Clause& c) {
  // For binary clauses, we don't rearrange literals in propagate(),
  // so check and make sure the first is an implied lit.
  if (value(c[0]) == l_False) {
    assert(value(c[1]) == l_True);
    Lit tmp = c[0];
    c[0] = c[1], c[1] = tmp;
  }
}

void Solver::updateClauseUse(CRef confl) {
  Clause& c = ca[confl];
  int lbd = computeLBD(c);
  if (lbd < c.lbd()) {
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
    //   else if (c.mark() == LOCAL)
    claBumpActivity(c);
  }
  // else {
  //     if (c.used()==0 && c.simplified()==0) {
  //         // if (c.used()==0 && c.lbd() <= lbdLimitForOriCls) {
  //         usedClauses.push(confl);
  //         c.setUsed(1);
  //     }
  // }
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
                     int& out_lbd) {
#ifdef analyzeRunRimes
  double debutAnalyzeTime = cpuTime();
#endif
  int pathC = 0, maxLevel;
  // Lit p; //     = lit_Undef;
  Lit p = lit_Undef;

  // Generate conflict clause:
  //
  out_learnt.push();  // (leave room for the asserting literal)
  int index = trail.size() - 1;
  if (confl == CRef_Bin) {
    // assert(level(var(binConfl[0])) == decisionLevel());
    // assert(level(var(binConfl[1])) == decisionLevel());
    assert(level(var(binConfl[0])) == level(var(binConfl[1])));
    if (hookOn) clauseUse(binConflCRef, USE_MS);  // C15, step 1
    maxLevel = level(var(binConfl[0]));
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
  } else if (confl == CRef_Core) {
    maxLevel = level(var(coreConfl[0]));
    for (int i = 1; i < coreConfl.size(); i++)
      if (level(var(coreConfl[i])) > maxLevel)
        maxLevel = level(var(coreConfl[i]));
    for (int i = 0; i < coreConfl.size(); i++) {
      Var v = var(coreConfl[i]);
      if (level(v) > 0 && seen[v] == 0) {
        if (VSIDS) {
          varBumpActivity(v, .5);
          add_tmp.push(coreConfl[i]);
        } else
          conflicted[v]++;
        seen[v] = 1;
        if (level(v) >= maxLevel)
          pathC++;
        else
          out_learnt.push(coreConfl[i]);
      }
    }
  } else {
    updateClauseUse(confl);
    if (hookOn) clauseUse(confl, USE_MS);  // C15, step 1
    Clause& c = ca[confl];
    maxLevel = level(var(c[0]));
    for (int i = 0; i < c.size(); i++) {
      Var v = var(c[i]);
      if (level(v) > 0 && seen[v] == 0) {
        if (VSIDS) {
          varBumpActivity(v, .5);
          add_tmp.push(c[i]);
        } else
          conflicted[v]++;
        seen[v] = 1;
        if (level(v) >= maxLevel)
          pathC++;
        else
          out_learnt.push(c[i]);
      }
    }
  }
  while (pathC > 0) {
    // Select next clause to look at:
    do {
      while (!seen[var(trail[index--])]);
      p = trail[index + 1];
    } while (level(var(p)) < maxLevel);

    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC > 0)
      assert(confl != CRef_Undef);  // (otherwise should be UIP)
    else
      break;
    Clause& c = ca[confl];
    if (c.size() == 2)
      pushTrueLitAt0(c);
    else
      updateClauseUse(confl);
    if (hookOn) clauseUse(confl, USE_MS);  // C15, step 1

    int nbSeen = 0, nbNotSeen = 0;
    int resolventSize = pathC + out_learnt.size() - 1;
    for (int j = 1; j < c.size(); j++) {
      Lit q = c[j];
      Var v = var(q);
      if (level(v) > 0) {
        if (seen[v])
          nbSeen++;
        else /*if (!redundantLit(q))*/ {
          nbNotSeen++;
          if (VSIDS) {
            varBumpActivity(v, .5);
            add_tmp.push(q);
          } else
            conflicted[v]++;
          seen[v] = 1;
          if (level(v) >= maxLevel) {
            pathC++;
          } else
            out_learnt.push(q);
        }
      }
    }
    assert(resolventSize == pathC + out_learnt.size() - 1 - nbNotSeen);
    if (nbSeen >= resolventSize && p == c[0] && !hardened[var(p)])
      reduceClause(confl, pathC);  // printf("a\n");
  }
  out_learnt[0] = ~p;

  simplifyConflictClause(out_learnt, out_btlevel, out_lbd);
#ifdef analyzeRunRimes
  analyzeTime += cpuTime() - debutAnalyzeTime;
#endif
}

// Try further learnt clause minimization by means of binary clause resolution.
bool Solver::binResMinimize(vec<Lit>& out_learnt, bool handleFirst) {
  // Preparation: remember which false variables we have in 'out_learnt'.
  counter++;
  for (int i = 1; i < out_learnt.size(); i++)
    seen2[var(out_learnt[i])] = counter;

  int to_remove = 0, limit = out_learnt.size() / 2;
  for (int j = 1; j < limit; j++) {
    Lit p = out_learnt[j];
    // if (seen2[var(p)] == counter) {
    // Get the list of binary clauses containing 'p'.
    const vec<Watcher>& ws = watches_bin[~p];

    for (int i = 0; i < ws.size(); i++) {
      Lit the_other = ws[i].blocker;
      // Does 'the_other' appear negatively in 'out_learnt'?
      if (value(the_other) == l_True &&
          (seen2[var(the_other)] == counter ||
           (seen2[var(the_other)] > counter && seen2[var(p)] >= counter))) {
        to_remove++;
        seen2[var(the_other)] =
            counter - 1;  // Remember to remove this variable.
        if (seen2[var(p)] == counter) seen2[var(p)] = counter + 1;
      }
    }
    //}
  }
  if (handleFirst) {
    const vec<Watcher>& ws = watches_bin[~out_learnt[0]];
    for (int i = 0; i < ws.size(); i++) {
      Lit the_other = ws[i].blocker;
      // Does 'the_other' appear negatively in 'out_learnt'?
      if (seen2[var(the_other)] >= counter && value(the_other) == l_True) {
        to_remove++;
        seen2[var(the_other)] =
            counter - 1;  // Remember to remove this variable.
      }
    }
  }
  // Shrink.
  if (to_remove > 0) {
    int last = out_learnt.size() - 1;
    for (int i = 1; i < out_learnt.size() - to_remove; i++)
      if (seen2[var(out_learnt[i])] < counter)
        out_learnt[i--] = out_learnt[last--];
    out_learnt.shrink(to_remove);
    counter++;
  }
  return to_remove != 0;
}

// Check if 'p' can be removed. 'abstract_levels' is used to abort early if the
// algorithm is visiting literals at levels that cannot be removed later.
bool Solver::litRedundant(Lit p, uint32_t abstract_levels) {
  analyze_stack.clear();
  analyze_stack.push(p);
  int top = analyze_toclear.size();
  while (analyze_stack.size() > 0) {
    assert(reason(var(analyze_stack.last())) != CRef_Undef);
    Clause& c = ca[reason(var(analyze_stack.last()))];
    analyze_stack.pop();

    // Special handling for binary clauses like in 'analyze()'.
    if (c.size() == 2 && value(c[0]) == l_False) {
      assert(value(c[1]) == l_True);
      Lit tmp = c[0];
      c[0] = c[1], c[1] = tmp;
    }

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
        for (int j = c.size() == 2 ? 0 : 1; j < c.size(); j++)
          if (level(var(c[j])) > 0) seen[var(c[j])] = 1;
      }
      seen[x] = 0;
    }
  }
  seen[var(p)] = 0;
}

void Solver::addFreeLit(Lit q) {
  if (value(q) == l_Undef && !inFreeLitList[var(q)]) {
    freeLitList.push(q);
    inFreeLitList[var(q)] = true;
  }
}

void Solver::uncheckedEnqueue(Lit p, int assignLevel, CRef from) {
  assert(value(p) == l_Undef);
  if (useOn && from != CRef_Undef) useCount(from, encIsAux(var(p)) ? USE_MS_AUX : USE_MS_FORCED);  // C20
  /*
    if (from !=CRef_Undef) {
      Clause& c=ca[from];
      if (c.size()==2) {
        assert(p==c[0] || p==c[1]);
        if (value(c[0]) == l_False)
          assert(p==c[1] && assignLevel==level(var(c[0])));
        else assert(p==c[0] && value(c[1]) == l_False &&
    assignLevel==level(var(c[1])));
      }
      else {
        assert(p==c[0]);
        for(int i=1; i<c.size(); i++)
          assert(assignLevel >= level(var(c[i])));
      }
    }
  */
  // if (toInt(p)==81054 && trail.size()==28113)
  //   printf("c break\n");

  Var x = var(p);
  if (!VSIDS) {
    picked[x] = conflicts;
    conflicted[x] = 0;
    almost_conflicted[x] = 0;
    myconflicted[x] = 0;
#ifdef ANTI_EXPLORATION
    uint32_t age = conflicts - canceled[var(p)];
    if (age > 0) {
      double decay = pow(0.95, age);
      activity_CHB[var(p)] *= decay;
      if (order_heap_CHB.inHeap(var(p))) order_heap_CHB.increase(var(p));
    }
#endif
  }
  assigns[x] = lbool(!sign(p));
  vardata[x] = mkVarData(from, assignLevel, trail.size());
  trail.push_(p);
  if (auxiVar(x)) {
    if (value(softLits[x]) == l_False) {  // a soft clause is falsified
      assert(softLits[x] == ~p);
      falseLits.push(softLits[x]);
      if (!simpleUnLockedSoftVar(x)) {
        decrmentCoreLock(getLockedVarCore(x));
        // decrmentLitLock(x);
        unLockVars.push(x);
        fixedInCore[x] = getFinalCoreIdFromVar(x);
        costByLA--;
        assert(costByLA >= 0);
        if (simpleUnLockedSoftVar(x)) {
          int coreIndex = getLockedVarCore(x);
          vec<int>& myCoreIds = cores[coreIndex].subCoreIds;
          for (int k = 0; k < myCoreIds.size(); k++) {
            int subCoreIndex = myCoreIds[k];
            vec<Lit>& lits = cores[subCoreIndex].lits;
            for (int i = 0; i < lits.size(); i++) addFreeLit(lits[i]);
          }
        }
      }
    }
  }
}

int Solver::falsifyCoreLits(Core& core) {
  vec<int>& subCoreIds = core.subCoreIds;
  vec<Lit> out_learnt, toFalsify;
  out_learnt.push();  // leave space for lit to falsify
  int nbTrue = 0;
  // counter++;
  for (int j = 0; j < subCoreIds.size(); j++) {
    vec<Lit>& lits = getCoreOwnLits(subCoreIds[j]);
    for (int i = 0; i < lits.size(); i++) {
      //  assert(seen2[var(lits[i])]!=counter);
      //  seen2[var(lits[i])]=counter;
      if (value(lits[i]) == l_True) {
        nbTrue++;
        if (level(var(lits[i])) > 0 && !seen[var(lits[i])]) {
          out_learnt.push(~lits[i]);
          seen[var(lits[i])] = 1;
        }
      } else if (value(lits[i]) == l_Undef)
        toFalsify.push(lits[i]);
    }
  }
  assert(core.nbTrue == nbTrue && toFalsify.size() > 0);
  for (int j = 0; j < subCoreIds.size(); j++) {
    Core& subCore = cores[subCoreIds[j]];
    vec<Lit>& reasons = subCore.reasons;
    for (int i = 0; i < reasons.size(); i++) {
      Lit p = reasons[i];
      assert(value(p) == l_False);
      if (!seen[var(p)]) {
        seen[var(p)] = 1;
        out_learnt.push(p);
      }
    }
  }
  int btlevel, lbd;
  if (out_learnt.size() > 1) {
    out_learnt[0] = out_learnt[1];
    // for(int i=1; i<out_learnt.size(); i++)
    //   seen[var(out_learnt[i])]=1;
    simplifyConflictClause(out_learnt, btlevel, lbd, false);
  } else {
    btlevel = 0;
    lbd = 0;
  }
  // cancelUntil(btlevel);
#ifdef printBackLevel
  if (decisionLevel() > btlevel)
    printf("c ????????propagateCores %d %d\n", decisionLevel(), btlevel);
#endif
  for (int i = 0; i < toFalsify.size(); i++) {
    Lit p = ~toFalsify[i];
    out_learnt[0] = p;
    CRef cr = CRef_Undef;
    if (out_learnt.size() > 1) {
      cr = ca.alloc(out_learnt, true);
#ifdef checkWrongOptValue
      assert(checkClauseSol(cr));
#endif
      hardens.push(cr);
      attachClause(cr);
    }
    // else assert(decisionLevel() == 0);
    uncheckedEnqueue(p, btlevel, cr);
  }
  return toFalsify.size();
}

CRef Solver::propagateCores(int trueLockedLitsBeg) {
  vec<int> fixedCores;
  // counter++;
  for (int i = trueLockedLitsBeg; i < trueLockedLits.size(); i++) {
    int coreIndex = getLockedVarCore(var(trueLockedLits[i]));
    // if (seen2[coreIndex] == counter)
    //   continue;
    // seen2[coreIndex] = counter;
    Core& core = cores[coreIndex];
    if (core.nbTrue + core.subCoreIds.size() > core.nbLits) {
      assert(core.lock > 0);
      coreConfl.clear();
      vec<int>& subCoreIds = getSubCoreIds(coreIndex);
      int nbTrue = 0;
      for (int j = 0; j < subCoreIds.size(); j++) {
        vec<Lit>& lits = getCoreOwnLits(subCoreIds[j]);
        for (int i = 0; i < lits.size(); i++) {
          if (value(lits[i]) == l_True) {
            nbTrue++;
            // if (coreConfl.size() + core.subCoreIds.size() <= core.nbLits)
            coreConfl.push(~lits[i]);
          }
        }
        vec<Lit>& reasons = cores[subCoreIds[j]].reasons;
        for (int i = 0; i < reasons.size(); i++) coreConfl.push(reasons[i]);
      }
      assert(nbTrue == core.nbTrue);
      nbCoreConfl++;
      // printf("c coreConfl %d, level %d\n", ++nbCoreConfl, decisionLevel());
      return CRef_Core;
    } else if (core.nbTrue + core.subCoreIds.size() == core.nbLits &&
               core.lock > 0)
      fixedCores.push(coreIndex);
  }
  int savedLevel = decisionLevel();
  for (int i = 0; i < fixedCores.size(); i++) {
    int j, coreIndex = fixedCores[i];
    for (j = 0; j < i && coreIndex != fixedCores[j]; j++);
    if (j >= i)  // coreIndex not occur before
      nbFixedByCores += falsifyCoreLits(cores[coreIndex]);
    if (decisionLevel() < savedLevel) break;
  }
  // printf("c fix %d, nbFixed %d, nbCore2Fix %d, level %d\n", ++nb, nbFixed,
  // fixedCores.size(), decisionLevel());
  return CRef_Undef;
}

/*_________________________________________________________________________________________________
 |
 |  propagate : [void]  ->  [Clause*]
 |
 |  Description:
 |    Propagates all enqueued facts. If a conflict arises, the conflicting
 clause is returned, |    otherwise CRef_Undef.
 |
 |    Post-conditions:
 |      * the propagation queue is empty, even if there was a conflict.
 |________________________________________________________________________________________________@*/
CRef Solver::propagate() {
#ifdef analyzeRunRimes
  double debutTime = cpuTime();
#endif
  // if (falseLits.size() >= UB) { // no need to propagate if a soft conflict
  // occurs
  //   softConflictFlag=true;
  //   return CRef_Undef;
  // }
  softConflictFlag = false;
  CRef confl = CRef_Undef;
  int num_props = 0, myTicks = 0, nbfalse=0;
  bool cardDone = false;
  //   Lit conflLit = lit_Undef;
  watches.cleanAll();
  watches_bin.cleanAll();

  do {
    int trueLockedLitsBeg = trueLockedLits.size();
    while (qhead < trail.size()) {
      Lit p = trail[qhead++];  // 'p' is enqueued fact to propagate.

      Var x = var(p);
      if (auxiVar(x) && inCore[x] != NON && value(softLits[x]) == l_True) {
        trueLockedLits.push(p);
        fixedInCore[x] = getFinalCoreIdFromVar(x);
        incrementCoreNbTrue(inCore[x]);
      }

      int currLevel = level(var(p));

      // if (p == conflLit)
      //   break;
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
          confl = CRef_Bin;
          binConflCRef = ws_bin[k].cref;
#ifdef analyzeRunRimes
          UPtime += cpuTime() - debutTime;
#endif
          ticks += myTicks;
          return confl;
          // confl = ws_bin[k].cref;
#ifdef LOOSE_PROP_STAT
#else
          goto ExitProp;
#endif
        } else if (value(the_other) == l_Undef) {
          uncheckedEnqueue(the_other, currLevel, ws_bin[k].cref);
          // if (falseLits.size() >= UB && conflLit == lit_Undef) {
          //   assert(auxiVar(var(the_other)));
          //   conflLit = the_other;

          // 		  softConflictFlag = true;
          // #ifdef LOOSE_PROP_STAT
          // 		  return confl;
          // #else
          // 		  goto ExitProp;
          // #endif
          //	}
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
        //  Watcher w     = Watcher(cr, first);
        if (first != blocker) {
          i->blocker = first;
          if (value(first) == l_True) {
            *j++ = *i++;
            continue;
          }
        }

        // Look for new watch:
        assert(c.lastPoint() >= 2);
        if (c.lastPoint() > c.size()) c.setLastPoint(2);
        for (int k = c.lastPoint(); k < c.size(); k++) {
          if (value(c[k]) == l_Undef) {
            // watcher i is abandonned using i++, because cr watches now ~c[k]
            // instead of p the blocker is first in the watcher. However, the
            // blocker in the corresponding watcher in ~first is not c[1]
            //	Watcher w = Watcher(cr, first); i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(*i++);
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
            //	Watcher w = Watcher(cr, first); i++;
            c[1] = c[k];
            c[k] = false_lit;
            watches[~c[1]].push(*i++);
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
        //   i->blocker=first;
        *j++ = *i++;
        if (value(first) == l_False) {
          confl = cr;
          qhead = trail.size();
          // Copy the remaining watches:
          while (i < end) *j++ = *i++;
        } else {
          if (currLevel == decisionLevel())
            uncheckedEnqueue(first, currLevel, cr);
          else {
            int nMaxLevel = currLevel;
            int nMaxInd = 1;
            // pass over all the literals in the clause and find the one with
            // the biggest level
            for (int nInd = 2; nInd < c.size(); ++nInd) {
              int nLevel = level(var(c[nInd]));
              if (nLevel > nMaxLevel) {
                nMaxLevel = nLevel;
                nMaxInd = nInd;
              }
            }
            if (nMaxInd != 1) {
              std::swap(c[1], c[nMaxInd]);
              j--;  // undo last watch
              watches[~c[1]].push(Watcher(cr, first));
            }
            uncheckedEnqueue(first, nMaxLevel, cr);
          }
          // if (falseLits.size() >= UB && conflLit == lit_Undef) {
          //   assert(auxiVar(var(first)));
          //   conflLit = first;

          // qhead = trail.size();
          // // Copy the remaining watches:
          // while (i < end)
          //   *j++ = *i++;
          // softConflictFlag = true;
          //	}
        }
      NextClause:;
      }
      ws.shrink(i - j);
      if (confl == CRef_Undef and sinzVars.size() > 0) {
        Var v = var(p);
        if (dynVar(v) &&
            ((value(v) == l_True &&
              (confl = sinzReasoningForDynLitTrue(mkLit(v))) != CRef_Undef) ||
             (value(v) == l_False &&
              (confl = sinzReasoningForDynLitFalse(mkLit(v))) != CRef_Undef))) {
          // if (UB==14)
          //   printf("c break by SinzVar\n");
          // printf("c ****purConflWithCard By dynVar\n");
          break;
        }
      }
      if (confl == CRef_Undef && pcArmed &&
          (confl = pcPropagateLit(p)) != CRef_Undef)
        break;  // MaxACDC: a violated constraint of the fixed orientation
      // if (confl == CRef_Undef)
      //   if (shortenSoftClauses(p))
      //     break;
    }
    if ((!cardDone || (nbfalse<UB && nbfalse < falseLits.size())) && confl == CRef_Undef && falseLits.size() >= UB - 1 &&
        sinzVars.size() > 0) {
      int limit = falseLits.size();
      //int limit=(falseLits.size() == UB-1) ? falseLits.size() : UB;
      for (int i = nbfalse; i < limit; i++) {
        if (softVarsOrd[var(falseLits[i])] != -1 &&
            (confl = sinzReasoningForSoftLit(falseLits[i])) != CRef_Undef) {
          softConflictFlag = false;
          break;
        }
      }
      nbfalse=falseLits.size();
      cardDone = true;
    }
    if (qhead == trail.size() && confl == CRef_Undef &&
        falseLits.size() + costByLA >= UB) {
      // printf("*****softConflByUP\n");
      softConflictFlag = true;
    }
    if (qhead == trail.size() && confl == CRef_Undef && !softConflictFlag)
      confl = propagateCores(trueLockedLitsBeg);
  } while (qhead < trail.size() && confl == CRef_Undef && !softConflictFlag);
#ifndef LOOSE_PROP_STAT
ExitProp:;
#endif
  propagations += num_props;
  simpDB_props -= num_props;
  ticks += myTicks;
#ifdef analyzeRunRimes
  UPtime += cpuTime() - debutTime;
#endif
  return confl;
}

bool Solver::redundantLit(Lit p) {
  Lit q = imply[toInt(p)];
  return q != lit_Undef && value(q) == l_False && seen[var(q)];
}

void Solver::getAllUIP(vec<Lit>& out_learnt, int& out_btlevel, int& out_lbd) {
#ifdef analyzeRunRimes
  double debutGetAllUIPtime = cpuTime();
#endif
  assert(out_learnt.size() > 2);
  vec<Lit> uips;
  uips.clear();
  uips.push(out_learnt[0]);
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
  // for(int i=trail_lim[level(var(out_learnt[1]))] - 1; i>=limit; i--) {
  for (int i = trail.size() - 1; i >= limit; i--) {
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
        Clause& c = ca[reason(v)];
        if (c.size() == 2) pushTrueLitAt0(c);
        int j;
        for (j = 1; j < c.size(); j++) {
          Lit q = c[j];
          Var v1 = var(q);
          if (!seen[v1] && level(v1) > 0 &&
              seen2[level(v1)] != counter)  //&& !redundantLit(q)
            break;                          // new level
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
          for (j = 1; j < c.size(); j++) {
            Lit q = c[j];
            Var v1 = var(q);
            if (!seen[v1] && level(v1) > 0) {  // && !redundantLit(q)){
              assert(level(v1) < pathCs.size() && minLevel <= level(v1));
              // if (minLevel>level(v1)) {
              // 	minLevel=level(v1); limit=trail_lim[minLevel-1];
              // }
              seen[v1] = 1;
              pathCs[level(v1)]++;
            }
          }
        }
      }
    }
  }
  if (uips.size() + lbd < out_learnt.size()) {
    // #ifndef NDEBUG
    //     int myLevel = decisionLevel() +1;
    // #endif
    out_learnt.clear();
    int maxLevel = 0, max_i = -1;
    for (int i = 0; i < uips.size(); i++) {
      out_learnt.push(uips[i]);
      if (i > 0 && level(var(uips[i])) > maxLevel) {
        maxLevel = level(var(uips[i]));
        max_i = i;
      }
      // #ifndef NDEBUG
      //       assert(myLevel >= level(var(uips[i])));
      //       myLevel = level(var(uips[i]));
      // #endif
    }
    if (max_i > 1) std::swap(out_learnt[1], out_learnt[max_i]);
    //   out_lbd = out_learnt.size();
    out_btlevel = maxLevel;  // level(var(out_learnt[1]));
  }
#ifdef analyzeRunRimes
  getAllUIPtime += cpuTime() - debutGetAllUIPtime;
#endif
}

void Solver::getSoftConflClause(vec<Lit>& lits, int& maxConflLevel,
                                bool quasi) {
  lits.clear();

  for (int i = 0; i < falseLits.size(); i++) {
    Var v = var(falseLits[i]);
    if (unLockedSoftVar(v) || !quasi) {
      if (level(v) > maxConflLevel) {
        maxConflLevel = level(v);
      }
      if (level(v) > 0) {
        lits.push(falseLits[i]);
        seen[v] = 1;
      }
    }
  }
  for (int j = 0; j < cores.size(); j++) {
    Core& core = cores[j];
    if (core.disable || (getCoreLock(j) == 0 && quasi)) continue;
    assert(core.level <= decisionLevel());
    vec<Lit>& reasons = core.reasons;
    for (int i = 0; i < reasons.size(); i++) {
      Lit q = reasons[i];
      Var v = var(q);
      assert(level(v) > 0 && level(v) <= decisionLevel() &&
             value(q) == l_False);
      if (!seen[v]) {
        seen[v] = 1;
        lits.push(q);
        if (level(v) > maxConflLevel) maxConflLevel = level(v);
      }
    }
  }
  // for(int a=0; a<lits.size(); a++)
  //   seen[var(lits[a])] = 0;
}

void Solver::analyzeSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                 int& out_lbd) {
#ifdef analyzeRunRimes
  double debutSoftAnalyzeTime = cpuTime();
#endif
  int pathC = 0, maxConflLevel = 0;
  Lit p = lit_Undef;
  CRef confl;
  vec<Lit> lits;

  if (falseLits.size() >= UB) pureSoftConfl++;
  // Generate conflict clause:
  //
  assert(costByLA + falseLits.size() >= UB);
  getSoftConflClause(lits, maxConflLevel, false);
  out_learnt.push();  // (leave room for the asserting literal)
  int index = trail.size() - 1;

  for (int a = 0; a < lits.size(); a++) {
    Var v = var(lits[a]);
    // if (!seen[v] && level(v) > 0) { // && !redundantLit(falseLits[a])) {
    //  seen[v] = 1;
    if (VSIDS) {
      varBumpActivity(v, .5);
      add_tmp.push(lits[a]);
    } else
      conflicted[v]++;
    if (level(v) >= maxConflLevel)
      pathC++;
    else
      out_learnt.push(lits[a]);
    //}
  }
  assert(pathC > 0 || maxConflLevel == 0);
  if (maxConflLevel == 0) {
    // printf("c ***** soft conflict at level 0\n");
    assert(pathC == 0);  // && UBconflictFlag);
    // UBconflictFlag=false;
    softConflictFlag = false;
    falseVar = var_Undef;
    out_btlevel = 0;
    out_lbd = 0;
    out_learnt.clear();
    return;
  }
  while (pathC > 0) {
    do {
      while (!seen[var(trail[index--])]);
      p = trail[index + 1];
    } while (level(var(p)) < maxConflLevel);

    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC == 0) break;

    assert(confl != CRef_Undef);  // (otherwise should be UIP)
    Clause& c = ca[confl];
    if (c.size() == 2)
      pushTrueLitAt0(c);
    else
      updateClauseUse(confl);
    if (hookOn) clauseUse(confl, USE_MS);  // C15, step 1

    int nbSeen = 0, nbNotSeen = 0;
    int resolventSize = pathC + out_learnt.size() - 1;
    for (int j = 1; j < c.size(); j++) {
      Lit q = c[j];
      Var v = var(q);
      if (level(v) > 0) {
        if (seen[v])
          nbSeen++;
        else {
          // if (level(v) > 0 && !seen[v] && !redundantLit(q)) {
          nbNotSeen++;
          if (VSIDS) {
            varBumpActivity(v, .5);
            add_tmp.push(q);
          } else
            conflicted[v]++;
          seen[v] = 1;
          if (level(v) >= maxConflLevel) {
            pathC++;
          } else
            out_learnt.push(q);
        }
      }
    }
    assert(resolventSize == pathC + out_learnt.size() - 1 - nbNotSeen);
    if (nbSeen >= resolventSize && p == c[0] && !hardened[var(p)]) {
      reduceClause(confl, pathC);  // printf("b\n");
    }
  }
  out_learnt[0] = ~p;

  simplifyConflictClause(out_learnt, out_btlevel, out_lbd);
  assert(out_btlevel > 0 || out_learnt.size() == 1);
  if (out_lbd > core_lbd_cut) getAllUIP(out_learnt, out_btlevel, out_lbd);
  softConflictFlag = false;
  falseVar = var_Undef;
  addCardLits(out_learnt, out_btlevel, out_lbd);
#ifdef analyzeRunRimes
  softAnalyzeTime += cpuTime() - debutSoftAnalyzeTime;
#endif
}

void Solver::simplifyConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                                    int& out_lbd, bool adjustScore) {
#ifdef analyzeRunRimes
  double debutSimpClauseTime = cpuTime();
#endif
  // if (out_learnt.size() >10000)
  //   printf("c out_learnt size %d\n", out_learnt.size());
  bool falsifyCoreLit;
  if (out_learnt.size() > 1 && out_learnt[0] == out_learnt[1])
    falsifyCoreLit = true;
  else
    falsifyCoreLit = false;
  // Simplify conflict clause:
  int i, j;
  out_learnt.copyTo(analyze_toclear);
  if (out_learnt.size() < 1000) {
    uint32_t abstract_level = 0;
    for (i = 1; i < out_learnt.size(); i++)
      abstract_level |=
          abstractLevel(var(out_learnt[i]));  // (maintain an abstraction of
                                              // levels involved in conflict)

    for (i = j = 1; i < out_learnt.size(); i++)
      if (reason(var(out_learnt[i])) == CRef_Undef ||
          !litRedundant(out_learnt[i], abstract_level))
        out_learnt[j++] = out_learnt[i];
  } else if (out_learnt.size() < 10000) {
    for (i = j = 1; i < out_learnt.size(); i++) {
      Var x = var(out_learnt[i]);
      if (reason(x) == CRef_Undef)
        out_learnt[j++] = out_learnt[i];
      else {
        Clause& c = ca[reason(var(out_learnt[i]))];
        for (int k = c.size() == 2 ? 0 : 1; k < c.size(); k++)
          if (!seen[var(c[k])] && level(var(c[k])) > 0) {
            out_learnt[j++] = out_learnt[i];
            break;
          }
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
    if (binResMinimize(out_learnt, !falsifyCoreLit))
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
  if (!adjustScore)
    add_tmp.clear();
  else if (VSIDS) {
    for (int i = 0; i < add_tmp.size(); i++) {
      Var v = var(add_tmp[i]);
      if (level(v) >= out_btlevel - 1) varBumpActivity(v, 1);
    }
    add_tmp.clear();
  } else {
    seen[var(out_learnt[0])] = true;
    for (int i = out_learnt.size() - 1; i >= 0; i--) {
      Var v = var(out_learnt[i]);
      CRef rea = reason(v);
      if (rea != CRef_Undef) {
        const Clause& reaC = ca[rea];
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
  for (int j = 0; j < analyze_toclear.size(); j++)
    seen[var(analyze_toclear[j])] = 0;  // ('seen[]' is now cleared)
#ifdef analyzeRunRimes
  simpClauseTime += cpuTime() - debutSimpClauseTime;
#endif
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
    // if (ca[x].touched() > ca[y].touched()) return true;
    // if (ca[x].touched() < ca[y].touched()) return false;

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
    Clause& d = ca[cr];

    if (removed(cr))
      continue;
    else if ((d.simplified() && !WithNewUB) || d.activity() == 0) {
      learnts_local[cj++] = learnts_local[ci];
      ////
      // if (c.used() == 0)
#ifdef printReduceDBdata
      nbSimplified++;
#endif
    } else {
      ////
      nbSimplifing++;
      // if (drup_file){
      //     add_oc.clear();
      //     for (int i = 0; i < c.size(); i++) add_oc.push(c[i]); }
      int oriLength = d.size();
      if (simplifyLearnt(d, cr, lits)) {
        if (drup_file && oriLength != lits.size()) {
#ifdef BIN_DRUP
          binDRUP('a', lits, drup_file);
//                    binDRUP('d', add_oc, drup_file);
#else
          for (int i = 0; i < lits.size(); i++)
            fprintf(drup_file, "%i ",
                    (var(lits[i]) + 1) * (-2 * sign(lits[i]) + 1));
          fprintf(drup_file, "0\n");

//                      fprintf(drup_file, "d ");
//                     for (int i = 0; i < add_oc.size(); i++)
//                         fprintf(drup_file, "%i ", (var(add_oc[i]) + 1) * (-2
//                         * sign(add_oc[i]) + 1));
//                     fprintf(drup_file, "0\n");
#endif
        }
        if (lits.size() == 0) return false;
        // both c and d are for ca[cr], but ca can be deplaced by simplifyLearnt
        // when encoding cardinality clauses. So, need to re-define reference to
        // ca[cr]
        Clause& c = ca[cr];
        if (lits.size() == 1) {
          int savedFalseLits = falseLits.size();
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
          updateIsetLock(savedFalseLits);
        } else {
#ifdef printReduceDBdata
          if (c.size() > lits.size()) nbShortened++;
#endif
          detachClause(cr, true);
          for (int i = 0; i < lits.size(); i++) c[i] = lits[i];
          c.shrink(c.size() - lits.size());
          attachClause(cr);

          nblevels = computeLBD(c);
          if (nblevels < c.lbd()) {
            // printf("lbd-before: %d, lbd-after: %d\n", c.lbd(), nblevels);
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

#define uselessLBDthrshld 1000

void Solver::sortClausesByVarActs(vec<CRef>& cs, vec<double>& activity,
                                  unsigned learntType) {
  localActivity.shrink_(localActivity.size());
  localIndex.shrink_(localIndex.size());
  for (int i = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.mark() == learntType) {
      assert(c.size() > 1);
      double minAct, minAct2;  // minAct3=1e100;
      bool satisfiedAt0 = false;
      if (c.lbd() > uselessLBDthrshld) {
        minAct = 0;
        minAct2 = 0;
      } else {
        minAct = 1e100, minAct2 = 1e100;  // minAct3=1e100;
        for (int j = 0; j < c.size(); j++) {
          Lit p = c[j];
          if (value(p) == l_True && level(var(p)) == 0) {
            satisfiedAt0 = true;
            removeClause(cs[i]);
            break;  // satisfied at level 0
          }
          if (value(p) == l_Undef || level(var(p)) > 0) {
            if (minAct > activity[var(p)]) {
              //   minAct3 = minAct2;
              minAct2 = minAct;
              minAct = activity[var(p)];
            } else if (minAct2 > activity[var(p)]) {
              //   minAct3 = minAct2;
              minAct2 = activity[var(p)];
            }
            //	  else if  (minAct3 > activity[var(p)])
            //  minAct3 = activity[var(p)];
          }
        }
      }
      assert(minAct <= minAct2);
      if (!satisfiedAt0) {
        localIndex.push(localActivity.size());
        assert(c.lbd() > 0);
        //	localActivity.push(mkLocalAct(cs[i], (lbdCoef*c.lbd()) +
        //(minAct*1000) + minAct2));
        localActivity.push(
            mkLocalAct(cs[i], ((minAct * 1000) + minAct2) / c.lbd() / c.lbd()));
      }
      //  localActivity[i].cr=cs[i];  localActivity[i] = minAct;
    }
  }
  sort(localIndex, localAct_lt(localActivity));

  cs.shrink_(cs.size());
  for (int i = 0; i < localIndex.size(); i++) {
    cs.push(localActivity[localIndex[i]].cr);
  }

#ifndef NDEBUG
  double myMinAct = 0, myMinAct2 = 0, mylbd = 2147483647.0;  // myMinAct3=0;
  for (int i = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    assert(c.mark() == learntType);
    assert(c.size() > 1);
    double minAct, minAct2;  // minAct3=1e100;
    // double minAct = activity[var(c[0])], minAct2=activity[var(c[1])];
    if (c.lbd() > uselessLBDthrshld) {
      minAct = 0;
      minAct2 = 0;
    } else {
      minAct = 1e100, minAct2 = 1e100;  // minAct3=1e100;
      for (int j = 0; j < c.size(); j++) {
        Lit p = c[j];
        if (value(p) == l_Undef || level(var(p)) > 0) {
          if (minAct > activity[var(p)]) {
            //  minAct3 = minAct2;
            minAct2 = minAct;
            minAct = activity[var(p)];
          } else if (minAct2 > activity[var(p)]) {
            // minAct3 = minAct2;
            minAct2 = activity[var(p)];
          }
          //	else if  (minAct3 > activity[var(p)])
          //  minAct3 = activity[var(p)];
        }
      }
    }
    assert(minAct <= minAct2);
    // assert((lbdCoef*mylbd) + (myMinAct*1000)+myMinAct2 <= (lbdCoef*c.lbd()) +
    // (minAct*1000) + minAct2);// + 0.1*minAct3);
    assert(((myMinAct * 1000) + myMinAct2) / mylbd / mylbd <=
           ((minAct * 1000) + minAct2) / c.lbd() / c.lbd());  // + 0.1*minAct3);
    myMinAct = minAct;
    myMinAct2 = minAct2;
    mylbd = c.lbd();  // myMinAct3 = minAct3;

    if (i > 0)
      assert(localActivity[localIndex[i - 1]].act <=
             localActivity[localIndex[i]].act);
  }
#endif
  //  sort(learnts_local, reduceDB_lt(ca));
}

void Solver::reduceLearnt1w(vec<CRef>& cs) {
  int i, j;
  for (i = 0, j = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.size() > 10000 && c.lbd() > 1000 && !locked(c)) {
      // printf("c remove local1w, size %d, ldb %d, localSize %d, level %d,
      // starts %d\n",
      //        c.size(), c.lbd(), learnts_local.size(), decisionLevel(),
      //        (int)starts);
      removeClause(cs[i]);
    } else
      cs[j++] = cs[i];
  }
  cs.shrink(i - j);
  checkGarbage();
}

void Solver::reduceDB(vec<CRef>& cs) {
  int i, j;
  sortClausesByVarActs(cs, (VSIDS ? activity_VSIDS : activity_CHB), LOCAL);

  int limit = cs.size() / 2;
#ifdef printReduceDBdata
  int totalLocalSize = 0, removedSize = 0;
#endif
  for (i = j = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
#ifdef printReduceDBdata
    totalLocalSize += c.size();
#endif
    if (c.mark() == LOCAL)
      if ((!locked(c)) && c.removable() &&
          ((c.lbd() > uselessLBDthrshld) || (i < limit))) {
#ifdef printReduceDBdata
        removedSize += c.size();
#endif
        removeClause(cs[i]);
      } else {
        if (!c.removable()) limit++;
        c.removable(true);
        cs[j++] = cs[i];
      }
  }
  cs.shrink(i - j);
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
  nbClsRdctn++;
}

void Solver::reduceDB_Tier2() {
  sort(learnts_tier2, reduceTIER2_lt(ca));
  int i, j;
  int limit = learnts_tier2.size() / 2;

  //  printf("\n conflicts: %" PRIu64", tier2: %d, \n", conflicts,
  //  learnts_tier2.size());
  for (i = j = 0; i < learnts_tier2.size(); i++) {
    Clause& c = ca[learnts_tier2[i]];
    if (c.mark() == TIER2) {
      assert(c.lbd() > 2);
      if (i < limit) {
        learnts_local.push(learnts_tier2[i]);
        c.mark(LOCAL);
        // c.removable(true);
        c.activity() = 0;
        claBumpActivity(c);

        //	printf("i: %d, lbd: %d, touched: %u \n ", i, c.lbd(),
        // c.touched());
      } else
        learnts_tier2[j++] = learnts_tier2[i];
    }
  }
  learnts_tier2.shrink(i - j);

  // printf("\ntier2: %d, last: %u, lastlbd: %d, core_lbd_cut: %d, core: %d\n",
  // 	  learnts_tier2.size(), ca[learnts_tier2.last()].touched(),
  // 	  ca[learnts_tier2.last()].lbd(), core_lbd_cut, learnts_core.size());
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

  //  printf("\n conflicts: %" PRIu64", core: %d, \n", conflicts,
  //  learnts_core.size());
  for (i = j = 0; i < learnts_core.size(); i++) {
    Clause& c = ca[learnts_core[i]];
#ifdef printReduceDBdata
    totalLocalSize += c.size();
#endif
    if (c.mark() == CORE)
      if (i < limit && c.lbd() > 2 &&
          c.touched() + coreInactiveLimit < conflicts) {
        learnts_tier2.push(learnts_core[i]);
        c.mark(TIER2);
#ifdef printReduceDBdata
        removedSize += c.size();
#endif
        //  printf("i: %d, lbd: %d, touched: %u\n", i, c.lbd(), c.touched());
      } else {
        // if (!c.removable()) limit++;
        // c.removable(true);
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

void Solver::rebuildOrderHeap() {
  vec<Var> vs;
  for (Var v = 0; v < nVars(); v++)
    if (decision[v] && value(v) == l_Undef) vs.push(v);

  order_heap_CHB.build(vs);
  order_heap_VSIDS.build(vs);

  vs.clear();
  for (Var v = 0; v < nVars(); v++)
    if (value(v) == l_Undef && auxiVar(v)) vs.push(v);
  orderHeapAuxi.build(vs);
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
  //  removeSoftSatisfied(softClauses);
  checkGarbage();
  rebuildOrderHeap();

  simpDB_assigns = nAssigns();
  simpDB_props =
      clauses_literals + learnts_literals;  // (shouldn't depend on stats
                                            // really, but it will do for now)

  return true;
}

void Solver::hardenFromQuasiSoftConflict() {
  vec<Lit> toHarden;
  for (int i = 0; i < freeLitList.size(); i++) {
    Lit p = freeLitList[i];
    if (value(p) == l_Undef && simpleUnLockedSoftVar(var(p))) toHarden.push(p);
    inFreeLitList[var(p)] = false;
  }
  freeLitList.clear();
  if (toHarden.size() > 0) hardenFromQuasiSoftConflict(toHarden);
}

CRef Solver::lPropagate() {
#ifdef analyzeRunRimes
  double debutlUPtime = cpuTime();
#endif
  // if (decisions > 6325)
  //   printf("break");
  pcArmed = pcOn;  // MaxACDC: only this propagation checks the constraints
  CRef confl = propagate();
  if (confl != CRef_Undef || softConflictFlag) {
#ifdef analyzeRunRimes
    lUPtime += cpuTime() - debutlUPtime;
#endif
    pcArmed = false;
    return confl;
  }
  // to optimize in order not to traverse all softlits all time
  while (UB > 1 && UB == falseLits.size() + costByLA + 1 &&
         confl == CRef_Undef) {
    // hardenLevel = decisionLevel();
    // int savedTrail=trail.size();
    hardenFromQuasiSoftConflict();
    if (qhead == trail.size()) break;
    confl = propagate();
  }
  // else if (decisionLevel() < hardenLevel)
  //   hardenLevel = INT32_MAX;
#ifdef analyzeRunRimes
  lUPtime += cpuTime() - debutlUPtime;
#endif
  pcArmed = false;
  return confl;
}

bool Solver::collectAssumedLits(vec<Lit>& lits, int pathC, int endIndex) {
  CRef confl;
  while (endIndex >= trailRecord) {
    Lit p = trail[endIndex--];
    Var v = var(p);
    if (seen[v]) {
      seen[v] = 0;
      pathC--;
      confl = reason(v);
      if (pathC == 0 && lits.size() == 0) {
        lits.push(~p);
        for (endIndex = trail.size() - 1; endIndex >= trailRecord; endIndex--) {
          Lit q = trail[endIndex];
          Var vv = var(q);
          assert(!seen[vv]);
          assigns[vv] = l_Undef;
          if (auxiVar(vv)) insertAuxiVarOrder(vv);
        }
        qhead = trailRecord;
        trail.shrink(trail.size() - trailRecord);
        return false;
      }
      if (confl == CRef_Undef) {
        lits.push(~p);
      } else {
        Clause& rc = ca[confl];
        lkSee(rc);  // C13
        // Special case for binary clauses: the first one has to be SAT
        if (rc.size() == 2) pushTrueLitAt0(rc);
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
  assert(pathC == 0);
  return true;
}

void Solver::simplelookback(CRef confl, Var falseVar, vec<Lit>& lits) {
  int pathC, index;
  Var myVar = var_Undef;
  // if (LOOKAHEAD==146)
  //   printf("c break\n");
  lits.clear();
  if (confl != CRef_Undef) {
    if (confl == CRef_Bin) {
      assert(level(var(binConfl[0])) > decisionLevel());
      assert(level(var(binConfl[1])) > decisionLevel());
      seen[var(binConfl[0])] = 1;
      seen[var(binConfl[1])] = 1;
      pathC = 2;
      if (lkBinMine) lkUsed = true;  // C13
    } else {
      pathC = 0;
      Clause& c = ca[confl];
      lkSee(c);  // C13
      if (c.size() == 2) pushTrueLitAt0(c);
      for (int i = 0; i < c.size(); i++) {
        Lit q = c[i];
        Var v = var(q);
        if (level(v) > 0 && !seen[v]) {
          seen[v] = 1;
          if (level(v) > decisionLevel()) pathC++;
        }
      }
    }
    if (!collectAssumedLits(lits, pathC, trail.size() - 1)) return;
  }
  if (falseVar != var_Undef) {
    // cancel assignments above the first soft conflict falseVar
    int index2 = trail.size() - 1;
    Var vv = var(trail[index2]);
    while (vv != falseVar) {
      assigns[vv] = l_Undef;
      if (auxiVar(vv)) insertAuxiVarOrder(vv);
      vv = var(trail[--index2]);
    }
    trail.shrink(trail.size() - index2 - 1);
  }
  for (int i = trailRecord; i < trail.size(); i++) {
    Var v = var(trail[i]);
    if (auxiVar(v) && value(softLits[v]) == l_False) {
      myVar = v;
      index = i;
      break;
    }
  }
  if (myVar != var_Undef) {
    vec<Lit> lits2;
    seen[myVar] = 1;
    pathC = 1;
    lits2.push(~softLits[myVar]);
    pathC = 1;
    collectAssumedLits(lits2, pathC, index);
    if (lits2.size() < lits.size() || lits.size() == 0) {
      lits2.copyTo(lits);
    }
  }
}

bool Solver::learnIsetClause(CRef confl, Var falseVar, vec<Lit>& ps) {
  assert(ps.size() == 0);
  simplelookback(confl, falseVar, ps);
  if (ps.size() == 1) {
    // printf("c ****unit iset %d\n", var(ps[0]));
    return false;  // no iset clause is added
  }
  int nbSeen = 0, csize;
  counter++;
  if (confl == CRef_Bin) {
    csize = 2;
    seen2[toInt(binConfl[0])] = counter;
    seen2[toInt(binConfl[1])] = counter;
  } else {
    if (confl == CRef_Undef) {
      assert(falseVar != var_Undef);
      confl = reason(falseVar);
    }
    Clause& c = ca[confl];
    csize = c.size();
    if (csize <= ps.size()) {
      for (int i = 0; i < c.size(); i++) seen2[toInt(c[i])] = counter;
    }
  }
  // check if ps contains c
  for (int i = 0; i < ps.size(); i++)
    if (seen2[toInt(ps[i])] == counter) nbSeen++;
  if (nbSeen < csize) {
    assert(ps.size() > 1);
    CRef cr = ca.alloc(ps, true);
#ifdef checkWrongOptValue
    assert(checkClauseSol(cr));
#endif
    isetClauses.push(cr);
    attachClause(cr);
  }
  return true;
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

bool Solver::backwardSubsumeAndEliminateEqLits() {
  if (!backwardSubsume()) return false;
  bool toDo = false;  // inference=false;
  if (equivLits.size() - prevEquivLitsNb > nbSoftEq - prevNbSoftEq)
    toDo = true;
  else
    for (int i = prevEquivLitsNb; i < equivLits.size(); i++) {
      Lit p = equivLits[i];
      Var v = var(p);
      if (value(v) == l_Undef && auxiVar(v)) {
        Lit targetP = getRpr(p);
        Var targetV = var(targetP);
        if (value(targetV) == l_Undef && auxiVar(targetV) &&
            (sign(p) ^ sign(softLits[v]) != sign(targetP) ^
             sign(softLits[targetV]))) {
          toDo = true;  // inference=true;
          break;
        }
      }
    }
  if (!toDo) return true;

#ifdef printBackWardSubsumeData
  printf(
      "c original clauses %d, learnts_core %d, learnts_tier2 %d, learnts_local "
      "%d\n",
      clauses.size(), learnts_core.size(), learnts_tier2.size(),
      learnts_local.size());
#endif

  collectClauses(learnts_local, LOCAL);
  collectClauses(isetClauses, LOCAL);
  collectClauses(hardens, LOCAL);
  // collectClauses(cardinalityC, CORE);

  if (!eliminateEqLits_(prevEquivLitsNb)) return false;
  return true;
}

void Solver::printStats() {
  if (verbosity == 0) return;

  static uint64_t oldTicks = 0, oldlkticks = 0, oldsticks = 0, oldConfls = 0,
                  oldSoftConfl = 0;
  static uint64_t oldlk = 0, savednbLKsucc = 0, savedtotalPrunedLB = 0,
                  savedtotalPrunedLB2;

  float ratio =
      conflicts == oldConfls
          ? 0
          : (double)(softConflicts - oldSoftConfl) / (conflicts - oldConfls);
  double ratioTick = (ticks == oldTicks)
                         ? 0
                         : (double)(lk_ticks - oldlkticks) / (ticks - oldTicks);
  double ratioTick2 = (ticks == 0) ? 0 : (double)(lk_ticks) / (ticks);
  double ratioTick3 = (ticks == oldTicks)
                          ? 0
                          : (double)(s_ticks - oldsticks) / (ticks - oldTicks);
  double ratioTick4 = (ticks == 0) ? 0 : (double)(s_ticks) / (ticks);
  printf("\nc****statistics at starts  %" PRIu64 "...\n", starts);

  printf("c confl %" PRIu64 ", softConfl %" PRIu64
         "(%3.2f), ticks %5.2lfM (tt %5.3lfM)\n",
         conflicts - oldConfls, softConflicts - oldSoftConfl, ratio,
         (ticks - oldTicks) / 1000000.0, ticks / 1000000.0);

  printf(
      "c lkticks %5.2lfM(%5.2lf (tt %5.2lf)), tt %5.3lfM), s_ticks "
      "%5.2lfM(%5.2lf (tt %5.2lf)), tt %5.3lfM)\n",
      (lk_ticks - oldlkticks) / 1000000.0, ratioTick, ratioTick2,
      lk_ticks / 1000000.0, (s_ticks - oldsticks) / 1000000.0, ratioTick3,
      ratioTick4, s_ticks / 1000000.0);

  printf("c UB %" PRIu64
         ", nbFixdVars %d, nbEqLits %d, nbCompL %d, nbFalseSoft %d, coreCls "
         "%d, tier2Cls %d, localCls %d\n",
         UB, trail.size(), equivLits.size(), nbCompSoftLitPairs,
         falseLits.size(), learnts_core.size(), learnts_tier2.size(),
         learnts_local.size());
  float meanLB = 0, dev = 0, succRate = 0;
  if (nbLKsuccess > savednbLKsucc) {
    meanLB = (float)(totalPrunedLB - savedtotalPrunedLB) /
             (nbLKsuccess - savednbLKsucc);
    dev = sqrt((float)(totalPrunedLB2 - savedtotalPrunedLB2) /
                   (nbLKsuccess - savednbLKsucc) -
               meanLB * meanLB);
  }
  if (LOOKAHEAD > oldlk)
    succRate = (float)(nbLKsuccess - savednbLKsucc) / (LOOKAHEAD - oldlk);
  printf("c nbHardens %d (fixed %" PRIu64 "), lk %" PRIu64
         ", prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
         ", lk: %" PRIu64 "\n\n",
         nbHardens, fixedByHardens, LOOKAHEAD - oldlk, meanLB, dev, succRate,
         nbLKsuccess - savednbLKsucc, LOOKAHEAD - oldlk);

  oldConfls = conflicts;
  oldSoftConfl = softConflicts;
  oldTicks = ticks;
  oldlkticks = lk_ticks;
  oldsticks = s_ticks;
  oldlk = LOOKAHEAD;
  savednbLKsucc = nbLKsuccess;
  savedtotalPrunedLB = totalPrunedLB;
  savedtotalPrunedLB2 = totalPrunedLB2;
}

inline Solver::ConflictData Solver::FindConflictLevel(CRef cind) {
  ConflictData data;

  if (cind == CRef_Bin) {
    Var x = var(binConfl[0]), y = var(binConfl[1]);
    if (level(x) == level(y)) {
      data.nHighestLevel = level(x);
      return data;
    }
    if (level(x) > level(y)) {
      data.nHighestLevel = level(x);
      data.bOnlyOneLitFromHighest = true;
    } else {
      data.nHighestLevel = level(y);
      data.bOnlyOneLitFromHighest = true;
    }
    return data;
  } else if (cind == CRef_Core) {
    int maxLevel = level(var(coreConfl[0]));  // max_i=0;
    for (int i = 1; i < coreConfl.size(); i++)
      if (level(var(coreConfl[i])) > maxLevel) {
        maxLevel = level(var(coreConfl[i]));
        //  max_i=i;
      }
    data.nHighestLevel = maxLevel;
    // if (max_i>0)
    //   std::swap(coreConfl[0], coreConfl[max_i]);
    return data;
  }

  Clause& conflCls = ca[cind];
  data.nHighestLevel = level(var(conflCls[0]));
  if (data.nHighestLevel == decisionLevel() &&
      level(var(conflCls[1])) == decisionLevel()) {
    return data;
  }
  int highestId = 0;
  data.bOnlyOneLitFromHighest = true;
  // find the largest decision level in the clause
  for (int nLitId = 1; nLitId < conflCls.size(); ++nLitId) {
    int nLevel = level(var(conflCls[nLitId]));
    if (nLevel > data.nHighestLevel) {
      highestId = nLitId;
      data.nHighestLevel = nLevel;
      data.bOnlyOneLitFromHighest = true;
    } else if (nLevel == data.nHighestLevel &&
               data.bOnlyOneLitFromHighest == true) {
      data.bOnlyOneLitFromHighest = false;
    }
  }

  if (highestId != 0) {
    std::swap(conflCls[0], conflCls[highestId]);
    if (highestId > 1) {
      OccLists<Lit, vec<Watcher>, WatcherDeleted>& ws =
          conflCls.size() == 2 ? watches_bin : watches;
      // ws.smudge(~conflCls[highestId]);
      remove(ws[~conflCls[highestId]], Watcher(cind, conflCls[1]));
      ws[~conflCls[0]].push(Watcher(cind, conflCls[1]));
    }
  }
  int level2 = level(var(conflCls[1])), level2i = 1;
  for (int i = 2; i < conflCls.size(); i++)
    if (level2 < level(var(conflCls[i]))) {
      level2 = level(var(conflCls[i]));
      level2i = i;
    }
  if (level2i > 1) {
    std::swap(conflCls[1], conflCls[level2i]);
    remove(watches[~conflCls[level2i]], Watcher(cind, conflCls[0]));
    watches[~conflCls[1]].push(Watcher(cind, conflCls[0]));
  }
  return data;
}

void Solver::reduceLearnt(vec<CRef>& cs, int clauseSizeLimit, int lbdLimit) {
  int i, j;
  for (i = 0, j = 0; i < cs.size(); i++) {
    Clause& c = ca[cs[i]];
    if (c.size() > clauseSizeLimit && c.lbd() > lbdLimit &&
        (decisionLevel() == 0 || !locked(c))) {
      // printf("c remove local1w, size %d, ldb %d, localSize %d, level %d,
      // starts %d\n",
      //        c.size(), c.lbd(), learnts_local.size(), decisionLevel(),
      //        (int)starts);
      removeClause(cs[i]);
    } else
      cs[j++] = cs[i];
  }
  cs.shrink(i - j);
  // checkGarbage();
}

bool Solver::removeLitFromClause(CRef cr, Lit lit) {
  Clause& c = ca[cr];
  int i;
  for (i = 0; i < c.size(); i++) {
    if (c[i] == lit) {
      c[i] = c.last();
      c.shrink(1);
      break;
    }
  }
  c.calcAbstraction();
  if (i > 1) {
    return true;
  }
  if (value(c[0]) == l_False || value(c[1]) == l_False) {
    for (i = 2; i < c.size(); i++) {
      if (value(c[i]) != l_False) {
        if (value(c[0]) == l_False) {
          Lit p = c[0];
          c[0] = c[i];
          c[i] = p;
        } else if (value(c[1]) == l_False) {
          Lit p = c[1];
          c[1] = c[i];
          c[i] = p;
          break;
        } else
          break;
      }
    }
  }
  if (value(c[0]) != l_False && value(c[1]) != l_False) {
    return true;
  } else if (value(c[0]) == l_False && value(c[1]) != l_False) {
    Lit p = c[0];
    c[0] = c[1];
    c[1] = p;
  }
  assert(value(c[1]) == l_False);
  if (value(c[0]) != l_False) {
    int max_i = 1, maxLevel = level(var(c[1]));
    for (int i = 2; i < c.size(); i++)
      if (level(var(c[i])) > maxLevel) {
        max_i = i;
        maxLevel = level(var(c[i]));
      }
    if (max_i != 1) {
      Lit p = c[1];
      c[1] = c[max_i];
      c[max_i] = p;
    }
    if (value(c[0]) == l_Undef)
      uncheckedEnqueue(c[0], maxLevel, cr);
    else {
      if (level(var(c[0])) > maxLevel) {
        vardata[var(c[0])].level = maxLevel;
        vardata[var(c[0])].reason = cr;
      }
    }
    return true;
  } else {
    int max_i = 0, maxLevel = level(var(c[0]));
    for (int i = 1; i < c.size(); i++)
      if (level(var(c[i])) > maxLevel) {
        max_i = i;
        maxLevel = level(var(c[i]));
      }
    if (max_i != 0) {
      Lit p = c[0];
      c[0] = c[max_i];
      c[max_i] = p;
    }
    max_i = 1, maxLevel = level(var(c[1]));
    for (int i = 2; i < c.size(); i++)
      if (level(var(c[i])) > maxLevel) {
        max_i = i;
        maxLevel = level(var(c[i]));
      }
    if (max_i != 1) {
      Lit p = c[1];
      c[1] = c[max_i];
      c[max_i] = p;
    }
    cancelUntil(level(var(c[0])) - 1);
    if (value(c[1]) == l_False) uncheckedEnqueue(c[0], level(var(c[1])), cr);
    return false;
  }
}

bool Solver::removeWatchedLit(CRef cr, Lit lit) {
  detachClause(cr, true);
  bool res = removeLitFromClause(cr, lit);
  attachClause(cr);
  return res;
}

void Solver::collectRedundantClauses(CRef newcr, vec<CRef>& learnts,
                                     int& nbRedn, int& nbRslv) {
  int i, j;
  if (learnts.size() == 0) {
    learnts.push(newcr);
    return;
  }
  Clause& c = ca[newcr];
  if (c.size() > ca[learnts.last()].size()) {
    learnts.clear();
    learnts.push(newcr);
    return;
  }
  reduceLearnt(redundants, 0, 0);
  for (i = j = 0; i < learnts.size(); i++) {
    if (!removed(learnts[i])) {
      Clause& d = ca[learnts[i]];
      Lit res = simplesubsume(c, d);
      if (res == lit_Undef) {
        // printClause(ca[newcr]);
        // printClause(ca[learnts[i]]);
        // printf("\n");
        if (!locked(d))
          removeClause(learnts[i]);
        else
          redundants.push(learnts[i]);
        nbRedn++;
      } else {
        if (res != lit_Error && d.lbd() <= tier2_lbd_cut) {
          if (d.size() == ca[newcr].size()) {
            // int savedSize=ca[newcr].size(), savedLevel=decisionLevel();
            removeLitFromClause(newcr, res);
            if (!locked(d))
              removeClause(learnts[i]);
            else
              redundants.push(learnts[i]);
            // printf("c *******perfect resolution********OriSize %d, now size
            // %d, OriLevel %d, decLevel %d\n",
            //   savedSize, ca[newcr].size(), savedLevel, decisionLevel());
          } else {
            learnts[j++] = learnts[i];
            Lit invRes = ~res;
            if (d[0] != invRes && d[1] != invRes) {
              int ii, jj;
              for (ii = 2, jj = 2; ii < d.size(); ii++)
                if (d[ii] != invRes) d[jj++] = d[ii];
              assert(ii > jj);
              detachClause(learnts[i], true);
              d.shrink(ii - jj);
              attachClause(learnts[i]);
              d.calcAbstraction();
              nbRslv++;
            } else if (!locked(d) || d[0] != invRes) {
              removeWatchedLit(learnts[i], invRes);
            } else
              clauseMinuslits.push(
                  mkClauseMinusLit(learnts[i], invRes, d.size()));
          }
        } else
          learnts[j++] = learnts[i];
      }
    }
  }
  learnts.shrink(i - j);
  learnts.push(newcr);
  return;
}

bool Solver::removeLitsFromclauses() {
  for (int i = 0; i < clauseMinuslits.size(); i++) {
    CRef cr = clauseMinuslits[i].cr;
    Lit lit = clauseMinuslits[i].lit;
    if (removed(cr) || value(lit) != l_Undef) continue;
    Clause& d = ca[cr];
    if (d.size() < clauseMinuslits[i].size) {
      // printf("c *****clause %d already reduced Ori %d now %d....\n",
      //   (int)cr, clauseMinuslits[i].size, d.size());
      continue;
    }
    bool satisfied = false;
    for (int ii = 0; ii < d.size(); ii++) {
      if (value(d[ii]) == l_True) {
        satisfied = true;
        break;
      }
    }
    if (satisfied) {
      removeClause(cr);
      continue;
    }
    detachClause(cr, true);
    int ii, jj;
    for (ii = 0, jj = 0; ii < d.size(); ii++) {
      if (value(d[ii]) == l_Undef && d[ii] != lit) d[jj++] = d[ii];
    }
    d.shrink(ii - jj);
    if (ii > jj) nbRslv++;
#ifdef checkWrongOptValue
    checkClauseSol(cr);
#endif
    if (d.size() == 1) {
      uncheckedEnqueue(d[0]);
      d.mark(1);
      if (propagate() != CRef_Undef || softConflictFlag) {
        clauseMinuslits.clear();
        return false;
      }
    } else {
      d.calcAbstraction();
      attachClause(cr);
    }
  }
  clauseMinuslits.clear();
  watches.cleanAll();
  watches_bin.cleanAll();
  return true;
}

/*_________________________________________________________________________________________________
 |
 |  search : (nof_conflicts : int) (params : const SearchParams&)  ->  [lbool]
 |
 |  Description:
 |    Search for a model the specified number of conflicts.
 |
 |  Output:
 |    'l_True' if a partial assigment that is consistent with respect to the
 clauseset is found. If |    all variables are decision variables, this means
 that the clause set is satisfiable. 'l_False' |    if the clause set is
 unsatisfiable. 'l_Undef' if the bound on number of conflicts is reached.
 |________________________________________________________________________________________________@*/
lbool Solver::search(int& nof_conflicts) {
#ifdef analyzeRunRimes
  double debutSearchTime = cpuTime();
#endif
#ifdef printElimVarsData
  static int nbElimByVars = 0;
#endif
  static int64_t prevUB = 0;

  if (prevUB < UB) previousTrail = initTrail;
  if (prevUB != UB) prevUB = UB;

  assert(ok);
  int backtrack_level;
  int lbd;  // savedRootNbIsets;
  vec<Lit> learnt_clause;
  bool cached = false;
  //    static uint64_t prevUB=0;
  starts++;

  // reduceLearnt1w(learnts_local);
  // reduceLearnt1w(hardens);

  reduceLearnt(learnts_local);
  reduceLearnt(hardens);
  reduceLearnt(redundants, 0, 0);
  checkGarbage();

  if (propagate() != CRef_Undef || softConflictFlag || costByLA >= UB) {
#ifdef analyzeRunRimes
    searchTime += cpuTime() - debutSearchTime;
#endif
    return l_False;
  }
  if (trail.size() - previousTrail >
      (staticNbVars - initTrail - eliminatedVars.size()) / 100) {
    // if (nbFixedStaticVars - previousTrail >
    // (nVars()-trail.size()-eliminatedVars.size())/100) {
#ifdef printElimVarsData
    ++nbElimByVars;
    printf(
        "\nc nbElimByVars %d, totalFixedVars %d, nbFixedVarsSince %d, starts "
        "%" PRIu64 ", conflicts %" PRIu64 ", VSIDS %d\n",
        nbElimByVars, trail.size(), trail.size() - previousTrail, starts,
        conflicts, VSIDS);
#endif
    cancelCoresUntilBeginning();
    if (!eliminate(false)) {
#ifdef analyzeRunRimes
      searchTime += cpuTime() - debutSearchTime;
#endif
      return l_False;
    }
    previousTrail = trail.size();
  }
  if (!addCardinalityConstraints()) {
#ifdef analyzeRunRimes
    searchTime += cpuTime() - debutSearchTime;
#endif
    return l_False;
  }

  if (!removeLitsFromclauses()) {
#ifdef analyzeRunRimes
    searchTime += cpuTime() - debutSearchTime;
#endif
    return l_False;
  }

  // #ifndef NDEBUG
  counter++;
  int ii, jj;
  for (ii = 0, jj = 0; ii < freeLitList.size(); ii++) {
    Lit p = freeLitList[ii];
    assert(inFreeLitList[var(p)] && seen2[var(p)] != counter);
    if (value(p) == l_Undef && auxiVar(var(p)) &&
        simpleUnLockedSoftVar(var(p))) {
      freeLitList[jj++] = p;
    } else
      inFreeLitList[var(p)] = false;
    seen2[var(p)] = counter;
  }
  freeLitList.shrink(ii - jj);
  int nbFreeLits = 0;
  for (ii = 0; ii < allSoftLits.size(); ii++) {
    Lit p = allSoftLits[ii];
    if (value(p) == l_Undef && auxiVar(var(p)) &&
        simpleUnLockedSoftVar(var(p))) {
      nbFreeLits++;
      assert(inFreeLitList[var(p)]);
    }
  }
  assert(freeLitList.size() == nbFreeLits);
  // #endif

  // simplify, rootNbIsets can be decreased in the clause simplification
  //
  if (subconflicts >= curSimplify * nbconfbeforesimplify) {
    cancelCoresUntilBeginning();
    if (!eliminate() || lPropagate() != CRef_Undef || !lookahead()) {
#ifdef analyzeRunRimes
      searchTime += cpuTime() - debutSearchTime;
#endif
      return l_False;
    }
    bool toSimplify;
    if (qhead < trail.size())
      toSimplify = false;
    else
      toSimplify = true;

    if (qhead < trail.size() &&
        (propagate() != CRef_Undef || softConflictFlag)) {
      cancelCoresUntilBeginning();
#ifdef analyzeRunRimes
      searchTime += cpuTime() - debutSearchTime;
#endif
      return l_False;
    }
    if (toSimplify) {
      nbSimplifyAll++;
      if (!simplifyAll()) {
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
#endif
        return l_False;
      }
      curSimplify = (subconflicts / nbconfbeforesimplify) + 1;
      nbconfbeforesimplify += incSimplify;
    }
  }

  hardenLevel = INT32_MAX;
#ifdef printIntermediateStatistics
  if (starts % 500 == 0) printStats();
#endif

  if (feasible && !VSIDS) {
    for (Var v = 0; v < model.size(); v++) {
      polarity[v] = (model[v] == l_False);
    }
  }

  double coef = 0.8;
  int myConflicts = 0;
#ifdef analyzeRunRimes
  double debuteSearchLoopTime = cpuTime();
#endif

  for (;;) {
    if (stopRequested && onStop) onStop();  // MaxACDC (C21): a timeout or an interrupt ends the run here
    /* //for(int j=0; j<nVars(); j++) {
       vec<Watcher>&  ws  = watches[toLit(206)];
       for(int i=0; i<ws.size(); i++)
         assert(toInt(ca[ws[i].cref][0])==207 || toInt(ca[ws[i].cref][1])==207);
     */
    // if (decisions==1028 && conflicts==101)
    //    printf("c break\n");

    CRef confl = lPropagate();
    // MaxACDC (C18, step 6): no lookahead in the last phase of decisions, where
    // every soft literal is assigned and the lookahead has nothing to bound.
    if (confl != CRef_Undef || softConflictFlag ||
        (!(encOn && encInComp()) && !lookahead())) {
      if (confl == CRef_Undef && !softConflictFlag) {
        assert(LHconfl != CRef_Undef);
        confl = LHconfl;
      }
      // CONFLICT
      if (VSIDS) {
        if (--timer == 0 && var_decay < 0.95) timer = 5000, var_decay += 0.01;
      } else if (step_size > min_step_size)
        step_size -= step_size_dec;
      conflicts++;
      if (encOn && encInComp()) encCompConflicts++;  // MaxACDC (C18, step 6)
      if (useOn && !encOn) useAtConflict();  // C15, step 1 (C20: not needed with -acdc-encode)
      nof_conflicts--;
      subconflicts++;
      myConflicts++;

      // if (conflicts==102 && decisions==1028)
      //   printf("c break\n");

      if (myConflicts % 100 == 0) coef += 0.001;
      if (decisionLevel() == 0) {
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
        searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
        return l_False;
      }
      learnt_clause.clear();
      bool softClauseAdded = false;
      Lit c04P = lit_Undef;  // MaxACDC: the literal the bound conflict refutes
      bool c04PDecision = false;
      if (softConflictFlag) {
        softConflicts++;
        analyzeSoftConflict(learnt_clause, backtrack_level, lbd);
        if (c04Count && learnt_clause.size() > 0) {
          c04P = ~learnt_clause[0];
          c04PDecision = reason(var(c04P)) == CRef_Undef;
        }
        softConflictFlag = false;
        softClauseAdded = true;
      } else {
        ConflictData data = FindConflictLevel(confl);
        if (data.nHighestLevel == 0) {
#ifdef analyzeRunRimes
          searchTime += cpuTime() - debutSearchTime;
          searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
          return l_False;
        }
        if (data.bOnlyOneLitFromHighest) {
          cancelUntil(data.nHighestLevel - 1);
          if (confl == CRef_Bin) {
            if (level(var(binConfl[0])) > level(var(binConfl[1])))
              uncheckedEnqueue(
                  binConfl[0], level(var(binConfl[1])),
                  (binConflCRef == CRef_Undef ? reason(var(binConfl[1]))
                                              : binConflCRef));
            else
              uncheckedEnqueue(
                  binConfl[1], level(var(binConfl[0])),
                  (binConflCRef == CRef_Undef ? reason(var(binConfl[0]))
                                              : binConflCRef));
          } else
            uncheckedEnqueue(ca[confl][0], level(var(ca[confl][1])), confl);
          if (pcOn) pcFlushConflicts();  // MaxACDC (C12): the conflict clause may now be a reason
          continue;
        }
        analyze(confl, learnt_clause, backtrack_level, lbd);
      }
      cancelUntil(backtrack_level);
      if (pcOn) pcFlushConflicts();  // MaxACDC (C12): the conflict has been analyzed
      // if (conflicts==5619)
      //   printf("c break\n");
      if (backtrack_level == 0 && learnt_clause.size() == 0) {
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
        searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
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
        uncheckedEnqueue(learnt_clause[0]);
#ifdef checkWrongOptValue
        checkVarValSol(learnt_clause[0]);
#endif
      } else {
        CRef cr = ca.alloc(learnt_clause, true);
#ifdef checkWrongOptValue
        assert(checkClauseSol(cr));
#endif
        ca[cr].set_lbd(lbd);
        if (lbd <= tier2_lbd_cut) {
#ifdef analyzeRunRimes
          double debutRednTime = cpuTime();
#endif
          if (softClauseAdded)
            collectRedundantClauses(cr, decSoftClauses, nbRedn, nbRslv);
          else
            collectRedundantClauses(cr, decSoftClauses2, nbRedn2, nbRslv2);
#ifdef analyzeRunRimes
          rednTime += cpuTime() - debutRednTime;
#endif
        }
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
        if (value(ca[cr][1]) == l_False && value(ca[cr][0]) == l_Undef)
          uncheckedEnqueue(ca[cr][0], level(var(ca[cr][1])), cr);
      }
      if (c04P != lit_Undef)
        c04Observe(c04P, c04PDecision, learnt_clause.size() - 1);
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
      if (VSIDS) varDecayActivity();
      claDecayActivity();
    } else {
      if (qhead < trail.size()) continue;
      // NO CONFLICT
      bool restart = false;
      if (!VSIDS)
        restart = nof_conflicts <= 0;
      else if (!cached) {
        restart = (lbd_queue.full() && (lbd_queue.avg() * coef >
                                        global_lbd_sum / conflicts_VSIDS)) ||
                  (nof_conflicts <= 0);
        cached = true;
      }
      if (restart /*|| !withinBudget()*/) {
        lbd_queue.clear();
        cached = false;
        // Reached bound on number of conflicts:
        progress_estimate = progressEstimate();
        cancelUntil(0);
        if (lPropagate() != CRef_Undef || softConflictFlag || costByLA >= UB) {
#ifdef analyzeRunRimes
          searchTime += cpuTime() - debutSearchTime;
          searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
          return l_False;
        }
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
        searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
        return l_Undef;
      }
      if (smpOn && smpPending && decisionLevel() == 0) smpLevel0();  // C15: the sample
      // Simplify the set of problem clauses:
      if (decisionLevel() == 0 && !simplify()) {
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
        searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
        return l_False;
      }
      if (learnts_tier2.size() >= tier2Limit) {
        // next_T2_reduce = subconflicts + 10000;
        //	next_T2_reduce = conflicts + 10000 + 300*nbClauseReduce;;
        reduceDB_Tier2();
      }
      if (subconflicts >= next_L_reduce) {
        next_L_reduce = subconflicts + 15000;
        // next_L_reduce = conflicts + 15000+300*nbClauseReduce;
        // nbClauseReduce++;
        reduceDB(learnts_local);
        reduceDB(hardens);
        reduceLearnt(redundants, 0, 0);
        if (smpOn) smpDecay();  // C15: the sample
      }
      if (learnts_core.size() >= coreLimit) {
        // next_L_reduce = conflicts + 15000;
        coreLimit += coreLimit / 10;
        nbClauseReduce++;
        reduceDB_core();
      }
      Lit next = lit_Undef;
      decisions++;
      next = pickBranchLit();
      if (next == lit_Undef) {
        // better solution found
        feasible = true;
        assert(falseLits.size() < UB);
        int nbFixeds = trail_lim.size() == 0 ? 0 : trail_lim[0];
        int nbFalses = falseLits_lim.size() == 0 ? 0 : falseLits_lim[0];
        float meanLB = 0, dev = 0, succRate = 0;
        if (nbLKsuccess > savednbLKsuccess) {
          meanLB = (float)totalPrunedLB / (nbLKsuccess - savednbLKsuccess);
          dev = sqrt((float)totalPrunedLB2 / (nbLKsuccess - savednbLKsuccess) -
                     meanLB * meanLB);
        }
        if (LOOKAHEAD > savedLOOKAHEAD)
          succRate = (float)(nbLKsuccess - savednbLKsuccess) /
                     (LOOKAHEAD - savedLOOKAHEAD);

        if (verbosity >= 1) {
          printf("c UB=%" PRIu64 " succs, confls=%" PRIu64 ", hconfls=%" PRIu64
                 ", core %d, tier2 %d, local %d,  %d soft cls unsat (%d at "
                 "L0), %d "
                 "fixed vars at L0, softCnfl %d, nbFlyRd %d, nbFixedLH %" PRIu64
                 ", nbCompL %d\n",
                 UB, conflicts, conflicts - softConflicts, learnts_core.size(),
                 learnts_tier2.size(), learnts_local.size(), falseLits.size(),
                 nbFalses, nbFixeds, pureSoftConfl, nbFlyReduced, nbFixedByLH,
                 nbCompSoftLitPairs);
          printf("c nbHardens %d (fixed %" PRIu64
                 "), prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
                 ", lk: %" PRIu64 "\n",
                 nbHardens, fixedByHardens, meanLB, dev, succRate,
                 nbLKsuccess - savednbLKsuccess, LOOKAHEAD - savedLOOKAHEAD);
          printf("c quasiC: %" PRIu64 " (fixed: %" PRIu64
                 "), fsblEq %d, nbEqUse %d, nbSoftEq %d\n\n",
                 quasiSoftConflicts, fixedByQuasiConfl,  // myDerivedCost,
                 feasibleNbEq, nbEqUse, nbSoftEq);
          printf(
              "\nc ttl#Cnfls %d, avgL %4.2lf, ttl#CnflFl %d, avgLFl %4.2lf(ttl "
              "%" PRIu64
              "), ttl#CnflsL %d(%4.3lf), ttl#CnflsFlL %d(%4.3lf)\n\n",
              totalNbConfls - savedNbConfls,
              (totalNbConfls == savedNbConfls)
                  ? 0
                  : ((double)(totalConflLits - savedConflLits)) /
                        (totalNbConfls - savedNbConfls),
              totalNbConflsFail - savedNbConflsFail,
              (totalNbConflsFail == savedNbConflsFail)
                  ? 0
                  : ((double)(totalConflLitsFail - savedConflLitsFail)) /
                        (totalNbConflsFail - savedNbConflsFail),
              (totalConflLitsFail - savedConflLitsFail),
              totalNbConflsL - savedNbConflsL,
              totalNbConfls == savedNbConfls
                  ? 0
                  : (double)(totalNbConflsL - savedNbConflsL) /
                        (totalNbConfls - savedNbConfls),
              totalNbConflsFailL - savedNbConflsFailL,
              totalNbConflsFail == savedNbConflsFail
                  ? 0
                  : (double)(totalNbConflsFailL - savedNbConflsFailL) /
                        (totalNbConflsFail - savedNbConflsFail));
        }

        savedConflLits = totalConflLits;
        savedNbConfls = totalNbConfls;
        savedConflLitsFail = totalConflLitsFail;
        savedNbConflsFail = totalNbConflsFail;
        savedNbConflsL = totalNbConflsL;
        savedNbConflsFailL = totalNbConflsFailL;
        totalPrunedLB = 0;
        totalPrunedLB2 = 0;
        savedLOOKAHEAD = LOOKAHEAD;
        savednbLKsuccess = nbLKsuccess;

        extendEquivLitValue(0, false);
        extendModel();
        extendEquivLitValue(0, true);
        UB = falseLits.size();
        //  printf("\no %"
        //  PRIu64"\n",UB+solutionCost+fixedCostBySearch+derivedCost +
        //  relaxedCost+nbCompSoftLitPairs);
        printf("\no %" PRIu64 "\n", UB + solutionCost + fixedCostBySearch +
                                      derivedCost + nbCompSoftLitPairs);
        fflush(stdout);  // MaxACDC: the o line must survive a SIGTERM at the timeout
        checkSolution();
        WithNewUB = true;
        model.growTo(nVars());
        for (int i = 0; i < nVars(); i++) model[i] = value(i);
        if (UB == 0) {
#ifdef analyzeRunRimes
          searchTime += cpuTime() - debutSearchTime;
          searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
          return l_True;
        } else if (infeasibleUB >= UB) {
#ifdef analyzeRunRimes
          searchTime += cpuTime() - debutSearchTime;
          searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
          return l_False;
        }
        cancelUntil(0);
        // MaxACDC: with the constraints, a new solution can leave UB = 1 here;
        // harden the free soft literals, as solve_() does before a try with
        // UB = 1, since lookahead_() expects them all assigned then.
        if (pcOn && UB == 1) hardenFromQuasiSoftConflict();
        if (lPropagate() != CRef_Undef || softConflictFlag || costByLA >= UB) {
#ifdef analyzeRunRimes
          searchTime += cpuTime() - debutSearchTime;
          searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
          return l_False;
        }

        reduceDB(learnts_local);
        reduceLearnt(redundants, 0, 0);

        for (int ci = 0; ci < hardens.size(); ci++) removeClause(hardens[ci]);
        hardens.clear();
        watches.cleanAll();
        watches_bin.cleanAll();
        checkGarbage();

        bool toDo = false;
        if (nbSoftEq - prevNbSoftEq < equivLits.size() - prevEquivLitsNb)
          toDo = true;
        else if (nbSoftEq - prevNbSoftEq ==
                 equivLits.size() - prevEquivLitsNb) {
          for (int i = prevEquivLitsNb; i < equivLits.size(); i++) {
            Lit p = equivLits[i];
            Var v = var(p);
            if (value(v) == l_Undef && auxiVar(v)) {
              Lit targetP = getRpr(p);
              Var targetV = var(targetP);
              if (value(targetV) == l_Undef && auxiVar(targetV) &&
                  (sign(p) ^ sign(softLits[v]) != sign(targetP) ^
                   sign(softLits[targetV]))) {
                toDo = true;
                break;
              }
            }
          }
        }
        if (toDo) {
          // equivLits.size() > prevEquivLitsNb &&
          //   nbSoftEq-prevNbSoftEq < equivLits.size() - prevEquivLitsNb) {
          for (int i = 0; i < learnts_local.size(); i++)
            if (ca[learnts_local[i]].mark() == LOCAL)
              removeClause(learnts_local[i]);
          learnts_local.clear();
          watches.cleanAll();
          watches_bin.cleanAll();
          checkGarbage();
          if (!eliminateEqLits()) {
#ifdef analyzeRunRimes
            searchTime += cpuTime() - debutSearchTime;
            searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
            return l_False;
          }
          prevNbSoftEq = nbSoftEq;
        }
#ifdef analyzeRunRimes
        searchTime += cpuTime() - debutSearchTime;
        searchLoopTime += cpuTime() - debuteSearchLoopTime;
#endif
        return l_Undef;
      } else {
        // Increase decision level and enqueue 'next'
        falseLits_lim.push(falseLits.size());
        unLockVars_lim.push(unLockVars.size());
        trueLockedLits_lim.push(trueLockedLits.size());
        cores_lim.push(cores.size());
        disabledCores_lim.push(disabledCores.size());
        costByLA_lim.push(costByLA);
        if (nodesOn) nodesWrite();  // C08, step 1
        newDecisionLevel();
        uncheckedEnqueue(next, decisionLevel());
        // printf("c %" PRIu64" %d %lf\n", decisions, toInt(next),
        // activity_VSIDS[var(next)]);
      }
    }
  }
}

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
  if (hookOn && from != CRef_Undef) {
    if (useOn && encIsAux(var(p)))
      useCount(from, USE_LK_AUX);  // C20: an auxiliary variable's value
    else
      clauseUse(from, USE_LK_FORCED);  // C15, step 1
  }
  Var v = var(p);
  assigns[v] =
      lbool(!sign(p));  // this makes a lbool object whose value is sign(p)
  // vardata[x] = mkVarData(from, decisionLevel());
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  vardata[v].index = trail.size();
  trail.push_(p);

  if (auxiVar(v) &&
      value(softLits[v]) == l_False) {  // a soft clause is falsified
    if (unLockedSoftVarForLK(v))
      return false;
    else {
      int iset = getLockedVarCoreForLK(v);
      decrmentCoreLock(iset);
      unLockVars.push(v);
      if (getCoreLock(iset) == 0) {
        vec<int>& confls = getSubCoreIds(iset);
        assert(iset == getFinalCoreId(iset));
        assert(iset < cores.size() && iset >= 0);
        for (int j = 0; j < confls.size(); j++) {
          vec<Lit>& lits = getCoreOwnLits(confls[j]);
          for (int i = lits.size() - 1; i >= 0; i--) {
            if (value(lits[i]) == l_Undef) insertAuxiVarOrder(var(lits[i]));
          }
        }
      }

      vec<Lit>& lits = getVarCoreOwnLits(v);
      for (int i = lits.size() - 1; i >= 0; i--) {
        if (litLock[var(lits[i])] == 1 && value(lits[i]) == l_Undef) {
          litLock[var(lits[i])] = 0;
          insertAuxiVarOrder(var(lits[i]));
          unlockVar[var(lits[i])] = v;
        }
      }
    }
  }
  return true;
}

#define falseVarLimit 2000
CRef Solver::propagateForLK(bool further) {
  falseVar = var_Undef;
  CRef confl = CRef_Undef;
  int num_props = 0, myTicks = 0;  // debutFalseVar=0;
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
        binConflCRef = wbin[k].cref;
        lk_ticks += myTicks;
        return CRef_Bin;
      }
      if (value(imp) == l_Undef) {
        if (!uncheckedEnqueueForLK(imp, wbin[k].cref)) {
          if (falseVar == var_Undef) {
            falseVar = var(imp);  // debutFalseVar=num_props;
          }
          if (decisionLevel() > 0 || further) {
            lk_ticks += myTicks;
            return CRef_Undef;
          }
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
      if (c[0] == false_lit) {
        c[0] = c[1];
        c[1] = false_lit;
      }
      assert(c[1] == false_lit);
      // If 0th watch is true, then clause is already satisfied.
      // However, 0th watch is not the blocker, make it blocker using a new
      // watcher w why not simply do i->blocker=first in this case?
      Lit first = c[0];
      //  Watcher w     = Watcher(cr, first);
      if (first != blocker) {
        i->blocker = first;
        if (value(first) == l_True) {
          *j++ = *i++;
          continue;
        }
      }
      assert(c.lastPoint() >= 2);
      if (c.lastPoint() > c.size()) c.setLastPoint(2);
      for (int k = c.lastPoint(); k < c.size(); k++) {
        if (value(c[k]) == l_Undef) {
          // watcher i is abandonned using i++, because cr watches now ~c[k]
          // instead of p the blocker is first in the watcher. However, the
          // blocker in the corresponding watcher in ~first is not c[1]
          //  Watcher w = Watcher(cr, first); i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(*i++);
          c.setLastPoint(k + 1);
          myTicks += k - c.lastPoint();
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
          //   Watcher w = Watcher(cr, first); i++;
          c[1] = c[k];
          c[k] = false_lit;
          watches[~c[1]].push(*i++);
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
      //	i->blocker = first;
      *j++ = *i++;
      if (value(first) == l_False) {
        confl = cr;
        qhead = trail.size();
        // Copy the remaining watches:
        while (i < end) *j++ = *i++;
      } else {
        if (!uncheckedEnqueueForLK(first, cr)) {
          if (decisionLevel() > 0 || further) {
            qhead = trail.size();
            // Copy the remaining watches:
            while (i < end) *j++ = *i++;
          }
          if (falseVar == var_Undef) {
            falseVar = var(first);  // debutFalseVar=num_props;
          }
        }
      }
    NextClause:;
    }
    ws.shrink(i - j);
    if (lkInCall && confl == CRef_Undef && falseVar == var_Undef) {  // C13: the constraints
      CRef lc = lkPropagateLit(p, further);
      if (lc != CRef_Undef) {
        confl = lc;
        qhead = trail.size();
      }
    }
    /*
    if (sinzVars.size()>0 && dynVar(var(p)) && confl == CRef_Undef
        && (falseVar==var_Undef || (decisionLevel()==0 && !further))) {
      Var v=var(p);
      if ((value(v)==l_True &&
    (confl=sinzReasoningForDynLitTrue(mkLit(v)))!=CRef_Undef)
          || (value(v)==l_False &&
    (confl=sinzReasoningForDynLitFalse(mkLit(v)))!=CRef_Undef)) {
        //if (UB==14)
        //  printf("c break by SinzVar\n");
        printf("c ****purConflWithCard By dynVar in LK\n");
        break;
      }
    }
      */
    // if (confl == CRef_Undef)
    // 	if (shortenSoftClauses(p))
    // 	  break;
  }
  if (lkCheck && lkInCall && confl == CRef_Undef && falseVar == var_Undef && ++lkCheckTick2 % lkCheck == 0)
    lkCheckFixpoint();  // C13, step 4
  lk_propagations += num_props;
  lk_ticks += myTicks;
  return confl;
}

// the unlockvar, v, should be assigned false before x.
int Solver::seeUnlockLits(Var x, int falseVar, vec<Lit>& unlockLits) {
  int nbfalse = 0, mynbfalse = 0;
  if (unlockVar[x] == var_Undef) {
    int iset = getLockedVarCoreForLK(x);
    vec<int>& myInconfls = getSubCoreIds(iset);  // isets[iset];
    for (int i = 0; i < myInconfls.size(); i++) {
      vec<Lit>& lits =
          getCoreOwnLits(myInconfls[i]);  // isetsLits[myInconfls[i]];
      for (int j = 0; j < lits.size(); j++) {
        Var v = var(lits[j]);
        if (value(lits[j]) == l_False && level(v) > decisionLevel() &&
            falseVar != v) {
          mynbfalse++;
          if (!seen[v]) {
            // if (inCore[v] != NON)
            nbfalse++;
            assert(seen2[v] != counter);
            seen2[v] = counter;
            unlockLits.push(lits[j]);
            seen[v] = 2;
          } else if (seen[v] == 1) {
            assert(seen2[v] != counter);
            seen2[v] = counter;
            unlockLits.push(lits[j]);
            seen[v] = 2;
          }
        }
      }
    }
    assert(mynbfalse == 0 || mynbfalse == myInconfls.size());
  } else {
    Var v = unlockVar[x];
    if (!seen[v]) {
      assert(level(v) > decisionLevel());
      assert(inCore[x] == inCore[v] && value(softLits[v]) == l_False);
      nbfalse = 1;
      seen[v] = 2;
      assert(seen2[v] != counter);
      seen2[v] = counter;
      unlockLits.push(softLits[v]);
    } else if (seen[v] == 1) {
      seen[v] = 2;
      assert(seen2[v] != counter);
      seen2[v] = counter;
      unlockLits.push(softLits[v]);
    }
  }
  return nbfalse;
}

void Solver::lookbackResetTrail(CRef confl, Var falseVar, Core& core, bool last,
                                bool further) {
  int pathC = 0, debut;
  // out_learnt.clear();
  // out_learnt.push();

  // if all literals in reasons are true, then UP will produce a hard conflict,
  // or lits is a core
  vec<Lit> lits;  //=core.lits;
  vec<Lit>& reasons = core.reasons;
  counter++;

  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) > decisionLevel());
    assert(level(var(binConfl[1])) > decisionLevel());
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
    pathC = 2;
    if (lkBinMine) lkUsed = true;  // C13
    if (hookOn) clauseUse(binConflCRef, further ? USE_LK_CORE2 : USE_LK_CORE1);  // C15, step 1
    debut = 0;
    if (VSIDS) {
      varBumpActivity(var(binConfl[0]), .1);
      varBumpActivity(var(binConfl[0]), .1);
    }
  } else {
    Clause& c = ca[confl];
    lkSee(c);  // C13
    if (hookOn) clauseUse(confl, further ? USE_LK_CORE2 : USE_LK_CORE1);  // C15, step 1
    if (falseVar == var_Undef)
      debut = 0;
    else {
      lits.push(softLits[falseVar]);
      if (c.size() == 2) pushTrueLitAt0(c);
      if (inCore[falseVar] != NON)
        pathC += seeUnlockLits(falseVar, falseVar, lits);
      assert(!seen[falseVar] && level(falseVar) > decisionLevel());
      // out_learnt.push(softLits[falseVar]);
      debut = 1;
    }
    for (int i = debut; i < c.size(); i++) {
      Lit q = c[i];
      Var v = var(q);
      if (level(v) > 0) {
        if (!seen[v]) {
          seen[v] = 1;
          if (level(v) > decisionLevel())
            pathC++;
          else {
            // out_learnt.push(q);
            reasons.push(q);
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
      if (pathC == 0 && lits.size() == 0 &&
          (!last || (auxiVar(v) && inCore[v] == NON && p == softLits[v]))) {
        // printf("y %u %d %d\n", confl, (auxiVar(v) ? toInt(value(softLits[v]))
        // : -7), out_learnt.size()); out_learnt[0] = ~p;
        assigns[v] = l_Undef;
        if (last && auxiVar(v) && inCore[v] == NON && p == softLits[v])
          lits.push(p);
        else
          reasons.push(~p);
        if (auxiVar(v)) insertAuxiVarOrder(v);
        for (; index >= trailRecord; index--) {
          Lit q = trail[index];
          Var vv = var(q);
          assert(!seen[vv]);
          assigns[vv] = l_Undef;
          if (auxiVar(vv)) insertAuxiVarOrder(vv);
        }
        break;
      }
      if (confl == CRef_Undef) {
        lits.push(p);  // out_learnt.push(~p);
        if (inCore[v] != NON) pathC += seeUnlockLits(v, falseVar, lits);
      } else {
        if (auxiVar(v)) insertAuxiVarOrder(v);
        Clause& rc = ca[confl];
        lkSee(rc);  // C13
        if (hookOn) clauseUse(confl, further ? USE_LK_CORE2 : USE_LK_CORE1);  // C15, step 1
        // Special case for binary clauses: the first one has to be SAT
        if (rc.size() == 2) pushTrueLitAt0(rc);
        int nbSeen = 0;
        int resolventSize = pathC + reasons.size() + lits.size();
        for (int j = 1; j < rc.size(); j++) {
          Lit q = rc[j];
          Var vv = var(q);
          if (level(vv) > 0) {
            if (seen[vv])
              nbSeen++;
            else {
              seen[vv] = 1;
              if (level(vv) > decisionLevel())
                pathC++;
              else {
                // out_learnt.push(q);
                reasons.push(q);
              }
              if (VSIDS) varBumpActivity(vv, .1);
            }
          }
        }
        if (falseVar == var_Undef && nbSeen >= resolventSize && p == rc[0] &&
            !hardened[var(p)]) {
          reduceClause(confl, pathC);
        }
      }
    } else if (auxiVar(v))
      insertAuxiVarOrder(v);
    assigns[v] = l_Undef;
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
  for (int i = 0; i < reasons.size(); i++) seen[var(reasons[i])] = 0;
  sort(lits, coreLitOrd(vardata));
  for (int i = 1; i < lits.size(); i++)
    assert(trailIndex(var(lits[i - 1])) > trailIndex(var(lits[i])));
  for (int i = 0; i < lits.size(); i++) core.lits.push(lits[i]);
}

Var Solver::pickAuxiVar() {
  Var v = var_Undef;
  while (lastConflLits.size() > 0) {
    Var vv = var(lastConflLits[lastConflLits.size() - 1]);
    lastConflLits.shrink_(1);
    if (auxiVar(vv) && value(vv) == l_Undef && unLockedSoftVarForLK(vv))
      return vv;
  }
  while (v == var_Undef || !auxiVar(v) || value(v) != l_Undef ||
         !unLockedSoftVarForLK(v)) {
    if (orderHeapAuxi.empty())
      return var_Undef;
    else {
      v = orderHeapAuxi.removeMin();
    }
  }
  return v;
}

void Solver::restoreCoreLitLockForLK(int debut) {
  for (int c = unLockVars.size() - 1; c >= debut; c--) {
    Var x = unLockVars[c];
    incrementCoreLock(inCore[x]);
    vec<Lit>& lits = cores[inCore[x]].lits;
    for (int k = 0; k < lits.size(); k++) {
      Var v = var(lits[k]);
      if (litLock[v] == 0) {
        litLock[v] = 1;
        unlockVar[v] = var_Undef;
      }
    }
  }
  unLockVars.shrink(unLockVars.size() - debut);
}

void Solver::setCore(Core& newCore) {
  restoreCoreLitLockForLK(unLockVarsRecord);
  int i, j, newlock = 1;
  vec<int>& newSubCoreIds = newCore.subCoreIds;
  counter++;
  if (newCore.id >= 2 * nVars()) seen2.growTo(newCore.id + 1);
  seen2[newCore.id] = counter;
  vec<Lit>& newlits = newCore.lits;  // new inconsistent set of soft lits
  vec<Lit>& cnewlits = newCore.clits;
  // vec<Lit>& unlockLits = newCore.unlockLits;
  int nbLits = 0, nbTrue = 0;
  for (i = 0, j = 0; i < newlits.size(); i++) {
    Lit p = newlits[i];
    if (inCore[var(p)] == NON) {
      newlits[j++] = p;  // we only keep the new involved lits in the set
      inCore[var(p)] = newCore.id;
      litLock[var(p)] = 1;
    } else {
      litLock[var(p)]++;
      cnewlits.push(p);
      // unlockLits.push(p);
      int coreIndex = getLockedVarCoreForLK(var(p));
      if (seen2[coreIndex] != counter) {
        nbLits += cores[coreIndex].nbLits;
        newlock += getCoreLock(coreIndex);
        nbTrue += cores[coreIndex].nbTrue;
#ifndef NDEBUG
        int myNbLits = 0;
#endif
        vec<int>& myCoreIds = cores[coreIndex].subCoreIds;
        assert(myCoreIds.size() == getCoreLock(coreIndex));
        for (int k = 0; k < myCoreIds.size(); k++) {
          int subCoreIndex = myCoreIds[k];
          assert(seen2[subCoreIndex] != counter);
          seen2[subCoreIndex] = counter;
          newSubCoreIds.push(subCoreIndex);
          cores[subCoreIndex].finalIds.push(newCore.id);
#ifndef NDEBUG
          myNbLits += cores[subCoreIndex].lits.size();
#endif
        }
        assert(seen2[coreIndex] == counter);
#ifndef NDEBUG
        assert(myNbLits == cores[coreIndex].nbLits);
#endif
      }
    }
  }
  newlits.shrink(i - j);
  newCore.lock = newlock;
  newCore.nbLits = nbLits + newlits.size();
  newCore.nbTrue = nbTrue;
  assert(newlock == newSubCoreIds.size());
  if (newlock > 1 && decisionLevel() > 0) totalNbConflsL++;
#ifdef checkWrongOptValue
  checkCoreSol(newCore);
#endif
}

void Solver::analyzeQuasiSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                      int& out_lbd) {
  /* for(int i=0; i<trail.size(); i++)
     assert(!seen[var(trail[i])]);
   if (nbHardens==64301)
     printf("c break\n");
 */
#ifdef analyzeRunRimes
  double debutQuasiSoftAnalyzeTime = cpuTime();
#endif
  int pathC = 0, maxConflLevel = 0;
  Lit p = lit_Undef;
  CRef confl;
  vec<Lit> lits;
  // Generate conflict clause:
  //
  assert(costByLA + falseLits.size() == UB - 1);
  getSoftConflClause(lits, maxConflLevel, true);
  out_learnt.push();  // (leave room for the asserting literal)
  int index = trail.size() - 1;

  for (int a = 0; a < lits.size(); a++) {
    Var v = var(lits[a]);
    if (level(v) >= maxConflLevel)
      pathC++;
    else
      out_learnt.push(lits[a]);
  }

  assert(pathC > 0 || maxConflLevel == 0);
  if (maxConflLevel == 0) {
    // printf("c ***** top quasi confl at level %d*****\n", decisionLevel());
    assert(pathC == 0);
    softConflictFlag = false;
    falseVar = var_Undef;
    out_btlevel = 0;
    out_lbd = 0;
    out_learnt.clear();
    return;
  }
  while (pathC > 0) {
    do {
      while (!seen[var(trail[index--])]);
      p = trail[index + 1];
    } while (level(var(p)) < maxConflLevel);

    confl = reason(var(p));
    seen[var(p)] = 0;
    pathC--;
    if (pathC == 0) break;
    assert(confl != CRef_Undef);  // (otherwise should be UIP)
    Clause& c = ca[confl];
    if (c.size() == 2)
      pushTrueLitAt0(c);
    else
      updateClauseUse(confl);
    if (hookOn) clauseUse(confl, USE_MS);  // C15, step 1
    for (int j = 1; j < c.size(); j++) {
      Lit q = c[j];

      if (!seen[var(q)] && level(var(q)) > 0) {  // && !redundantLit(q)){
        // if (VSIDS){
        // 	varBumpActivity(var(q), .5);
        // 	add_tmp.push(q);
        // }else
        // 	conflicted[var(q)]++;
        seen[var(q)] = 1;
        if (level(var(q)) >= maxConflLevel) {
          pathC++;
        } else
          out_learnt.push(q);
      }
    }
  }
  out_learnt[0] = ~p;
  if (out_learnt.size() > 1)
    simplifyConflictClause(out_learnt, out_btlevel, out_lbd, false);
  else {
    out_btlevel = level(var(~p));
    out_lbd = 1;
  }
  //  simplifyConflictClause(out_learnt, out_btlevel, out_lbd, false);
  assert(out_btlevel > 0 || out_learnt.size() == 1);

  if (out_lbd > core_lbd_cut) getAllUIP(out_learnt, out_btlevel, out_lbd);
  softConflictFlag = false;
  falseVar = var_Undef;
  addCardLits(out_learnt, out_btlevel, out_lbd);
#ifdef analyzeRunRimes
  quasiSoftAnalyzeTime += cpuTime() - debutQuasiSoftAnalyzeTime;
#endif
}

void Solver::hardenFromQuasiSoftConflict(vec<Lit>& toHarden) {
  if (toHarden.size() == 0) return;
  // hardenEnable = true;
  softConflictFlag = true;
  nbHardens++;
  vec<Lit> learnt_clause;
  int backtrack_level, lbd;
  // learnt_clause.clear();
  analyzeQuasiSoftConflict(learnt_clause, backtrack_level, lbd);
#ifdef printBackLevel
  if (decisionLevel() > level(var(learnt_clause[0])))
    printf("c ????????hardening... %d, %d\n", decisionLevel(), backtrack_level);
#endif
  // if (learnt_clause.size() > 0) {
  //   Lit p = learnt_clause[0];
  //   if (level(var(p)) < decisionLevel()) {
  //     cancelUntil(level(var(p)));
  //   }
  //   assert(level(var(p)) == decisionLevel());
  // }
  // else {
  //   cancelUntil(0);
  // }
  softConflictFlag = false;

  if (learnt_clause.size() == 0)
    for (int i = 0; i < toHarden.size(); i++) {
      Lit p = toHarden[i];
#ifdef checkWrongOptValue
      assert(checkVarValSol(p));
#endif
      uncheckedEnqueue(p);
      fixedByHardens++;
      fixedByQuasiConfl++;
    }
  else {
    reduceHardens();
    vec<Lit> ps;
    ps.push();
    counter++;
    for (int i = 0; i < learnt_clause.size(); i++) {
      Lit p = learnt_clause[i];
      ps.push(p);
      seen2[var(p)] = counter;
    }
    int assignLevel = level(var(learnt_clause[0]));
    if (lbd <= tier2_lbd_cut * 2 && toHarden.size() < 1000)
      for (int i = 0; i < toHarden.size(); i++) {
        Lit p = toHarden[i];
        ps[0] = p;
        CRef cr;
        cr = ca.alloc(ps, true);
#ifdef checkWrongOptValue
        assert(checkClauseSol(cr));
#endif
        ca[cr].set_lbd(lbd);
        hardens.push(cr);
        attachClause(cr);
        uncheckedEnqueue(p, assignLevel, cr);
        fixedByHardens++;
        fixedByQuasiConfl++;
      }
    else {
      ps[0] = toHarden[0];
      CRef cr = ca.alloc(ps, true);
      ca[cr].set_lbd(lbd);
      hardens.push(cr);
      attachClause(cr);
#ifdef checkWrongOptValue
      assert(checkClauseSol(cr));
#endif
      for (int i = 0; i < toHarden.size(); i++) {
        Lit p = toHarden[i];
        uncheckedEnqueue(p, assignLevel, cr);
        fixedByHardens++;
        fixedByQuasiConfl++;
        hardened[var(p)] = true;
      }
    }
  }
}

void Solver::fixByLookahead(vec<Lit>& out_learnt) {
  int btlevel, lbd;
  nbFixedByLH++;
  for (int i = 1; i < out_learnt.size(); i++) seen[var(out_learnt[i])] = 1;
  simplifyConflictClause(out_learnt, btlevel, lbd, false);
  // cancelUntil(btlevel);
#ifdef printBackLevel
  if (decisionLevel() > btlevel)
    printf("c ????????fixedByLA %d %d\n", decisionLevel(), btlevel);
#endif
  if (out_learnt.size() == 1) {
#ifdef checkWrongOptValue
    checkVarValSol(out_learnt[0]);
#endif
    uncheckedEnqueue(out_learnt[0]);
  } else {
    CRef cr = ca.alloc(out_learnt, true);
#ifdef checkWrongOptValue
    assert(checkClauseSol(cr));
#endif
    ca[cr].set_lbd(lbd);
    learnts_local.push(cr);
    /*
    if (lbd <= core_lbd_cut){
      learnts_core.push(cr);
      ca[cr].mark(CORE);
      ca[cr].touched() = conflicts;
    }else if (lbd <= tier2_lbd_cut){
      learnts_tier2.push(cr);
      ca[cr].mark(TIER2);
      ca[cr].touched() = conflicts;
    }else{
      learnts_local.push(cr); }
      */
    claBumpActivity(ca[cr]);
    attachClause(cr);
    uncheckedEnqueue(out_learnt[0], btlevel, cr);
  }
}

// #define printTestedVar

bool Solver::lookahead() {
  bool redo;
  // int savedLevel = decisionLevel();
  do {
    if (!lookahead_()) {
      if (useOn) useCallEnd();  // C15, step 1: the call ended in a conflict
      return false;
    }
    if (qhead < trail.size()) {
      // if (savedLevel == 0)
      //   printf("c €€€€€€€€€€€€decisionLevel %d\n", decisionLevel());
      softConflictFlag = false;
      CRef confl = lPropagate();
      if (confl != CRef_Undef || softConflictFlag == true) {
        if (confl != CRef_Undef) LHconfl = confl;
        return false;
      }
      redo = true;
    } else
      redo = false;
  } while (redo);
  return true;
}

// #define halfTime 200

// static bool switch_mode = false;
// static void SIGALRM_switch(int signum) { switch_mode = true; }

// C13: begins the counts of a lookahead call, and ends them on every way out of it.
struct LkGuard {
  Solver& s;
  explicit LkGuard(Solver& s_) : s(s_) { s.lkBegin(); }
  ~LkGuard() { s.lkEnd(); }
};

bool Solver::lookahead_() {
#ifdef analyzeRunRimes
  double debutLAtime = cpuTime();
#endif
  if (useOn) useCallBegin();  // C15, step 1

  static int thres = 2;
  static uint64_t prevConflicts = 0;
  static int64_t prevUB = 0;
  static double coef = 1;
  static int myLH = 0;
  static int mySucc = 0;
  static bool earlyExited = false;

  LHconfl = CRef_Undef;
  if (UB != prevUB) {
    if (UB > prevUB)
      for (int i = 0; i < Qs.size(); i++) {
        vec<Q>& qs = Qs[i];
        for (int j = 0; j < qs.size(); j++) qs[j].no /= 2;
      }
    prevUB = UB;
  }
  int lb = UB - falseLits.size();
  if (lb == 0) {
    softConflictFlag = true;
#ifdef analyzeRunRimes
    LAtime += cpuTime() - debutLAtime;
#endif
    return false;
  }
  if (lb == 1) {
#ifndef NDEBUG
    for (int i = 0; i < allSoftLits.size(); i++)
      assert(value(allSoftLits[i]) != l_Undef);
#endif
#ifdef analyzeRunRimes
    LAtime += cpuTime() - debutLAtime;
#endif
    return true;
  }

  bool toDo;
  int myLevel = decisionLevel() > 100 ? 100 : decisionLevel();
  Qs.growTo(lb + 1);
  Qs[lb].growTo(myLevel + 1, Q(0, 0));

  Q& q = Qs[lb][myLevel];

  bool restricted =
      switched && UB > 1 && ((double)softConflicts) / conflicts < 0.1;

  if (conflicts > prevConflicts) {
    if (!restricted && (earlyExited || drand(random_seed) < stepSizeLB / 2)) {
      toDo = true;
      earlyExited = false;
    } else {
      if (myLH > 20) {
        int rate = (mySucc * 100) / myLH;
        if (rate > 75) {
          coef += 0.1;
          //  printf("succRate %d, coef %5.2f\n", rate, coef);
        } else if (rate < 60 && coef > 0.5) {
          coef -= 0.1;
          //  printf("succRate %d, coef %5.2f\n", rate, coef);
        }
      }
      toDo = (drand(random_seed) < (1 - (q.no - coef * q.yes)));

      if (!toDo) skipLAbyprba++;
    }
    prevConflicts = conflicts;
  } else if (earlyExited || (!restricted && lb <= thres)) {
    toDo = true;
    earlyExited = false;
  } else
    toDo = false;
  if (LOOKAHEAD == nbLKsuccess) toDo = true;
  if (!toDo) {
    skipLA++;
#ifdef analyzeRunRimes
    LAtime += cpuTime() - debutLAtime;
#endif
    return true;
  }
  if (stepSizeLB > 0.04) stepSizeLB -= 0.00001;
  int nbConfl = 0;
  softConflictFlag = false;
  falseVar = var_Undef;
  LOOKAHEAD++;
  // printf("**** inCore[68]: %d LOOKAHEAD %" PRIu64", currentNbCores %d\n",
  //         inCore[68], LOOKAHEAD, currentNbCores);
  lastConflLits.clear();
  for (int i = conflLits.size() - 1; i >= 0; i--)
    if (conflLits[i] != lit_Undef) lastConflLits.push(conflLits[i]);

  assert(initConflLits.size() == 0);
#ifdef printTestedVar
  printf("\n\nc **********lookahead: %" PRIu64
         ", lb: %d, NbFalseLits: %d, thres: %d, UB: %" PRIu64 "\n",
         LOOKAHEAD, lb, falseLits.size(), thres, UB);
#endif

  int saved = totalNbConflsL;

  myLH += 2;

  disableCores(0);
  vec<Var> vs;
  vec<double>& act = VSIDS ? activity_VSIDS : activity_CHB;
  int ii, jj;
  for (ii = 0, jj = 0; ii < freeLitList.size(); ii++) {
    Var v = var(freeLitList[ii]);
    // assert(simpleUnLockedSoftVar(v));
    if (value(v) == l_Undef && auxiVar(v) && simpleUnLockedSoftVar(v)) {
      vs.push(v);
      activityLB[v] = act[v];
      freeLitList[jj++] = freeLitList[ii];
    } else {
      assert(inFreeLitList[v]);
      inFreeLitList[v] = false;
    }
  }
  freeLitList.shrink(freeLitList.size() - jj);
  orderHeapAuxi.build(vs);

  setBeginRecords();
  LkGuard lkGuard(*this);  // C13
  while (1) {
    Var v = pickAuxiVar();
    if (v == var_Undef) break;
#ifdef printTestedVar
    printf("c %d %10.9lf ", v, activityLB[v]);
#endif
    uncheckedEnqueueForLK(softLits[v]);
    CRef confl = propagateForLK();
    if (confl != CRef_Undef || falseVar != var_Undef) {
      if (pcTraceOn) traceSync();  // C13, step 7a
      if (decisionLevel() == 0) {
        vec<Lit> ps;
        if (!learnIsetClause(confl, falseVar, ps)) {
          assert(ps.size() == 1);
          if (pcTraceOn) {  // C13, step 7a
            vec<Lit> none;
            traceContradiction(2, softLits[v], none, ps);
          }
          lkContradiction();  // C13
          restoreCoreLitLockForLK(unLockVarsRecord);
          // cntxt.coresEnd = currentNbCores; cntxt.costByLA=nbConfl;
          costByLA += nbConfl;
          softConflictFlag = false;
          falseVar = var_Undef;
          nbConfl = 0;
#ifdef checkWrongOptValue
          checkVarValSol(ps[0]);
#endif
          uncheckedEnqueue(ps[0]);
          earlyExited = true;
          totalNbConflsL = saved;
#ifdef analyzeRunRimes
          LAtime += cpuTime() - debutLAtime;
#endif
          return true;
        }
      }
      Core& core = allocNewCore();
      nbConfl++;
      if (falseVar != var_Undef) confl = CRef_Undef;
      if (confl != CRef_Undef) {
        lookbackResetTrail(confl, var_Undef, core, nbConfl == lb);
        if (pcTraceOn) {  // C13, step 7a
          vec<Lit> learned;
          const bool fix = core.lits.size() == 0 && lb > nbConfl;  // as the branch below
          if (fix) {
            learned.push(core.reasons.last());
            for (int i = 0; i < core.reasons.size() - 1; i++) learned.push(core.reasons[i]);
          }
          traceContradiction(fix ? 1 : 0, softLits[v], core.lits, learned);
        }
        lkContradiction();  // C13
        lkReset();  // C13
        if (core.lits.size() == 0 && lb > nbConfl) {
          // assert(decisionLevel() > 0);
          vec<Lit>& reasons = core.reasons;
          vec<Lit> out_learnt;
          out_learnt.push(reasons.last());
          for (int i = 0; i < reasons.size() - 1; i++)
            out_learnt.push(reasons[i]);
          restoreCoreLitLockForLK(unLockVarsRecord);
          cores.shrink(1);
          // currentNbCores--; //a core is not derived from this conflict
          // cntxt.coresEnd = currentNbCores; cntxt.costByLA=nbConfl-1;
          costByLA += nbConfl - 1;
          //  saveConflLits(cntxt);
          // cancelLastContext(true);
          // if (LOOKAHEAD >= 1669)
          //   printf("break ");
          int savedLevel = decisionLevel();
          softConflictFlag = false;
          falseVar = var_Undef;
          nbConfl = 0;
          fixByLookahead(out_learnt);
          if (savedLevel == 0)  // decisionLevel())
            earlyExited = true;
          totalNbConflsL = saved;
#ifdef analyzeRunRimes
          LAtime += cpuTime() - debutLAtime;
#endif
          return true;
        }
        setCore(core);
#ifdef printTestedVar
        printf("£ %d\n", nbConfl);
#endif
      } else if (falseVar != var_Undef) {  // printf("\n");
        lookbackResetTrail(reason(falseVar), falseVar, core, false);
        if (pcTraceOn) {  // C13, step 7a
          vec<Lit> none;
          traceContradiction(0, softLits[v], core.lits, none);
        }
        lkContradiction();  // C13
        lkReset();  // C13
#ifdef printTestedVar
        printf("$ %d %d\n", falseVar, nbConfl);
#endif
        setCore(core);
        falseVar = var_Undef;
      }
      if (lb == nbConfl + costByLA) {
        // cntxt.coresEnd = currentNbCores;
        // saveConflLits(cntxt);
        // cntxt.costByLA=nbConfl;
        costByLA += nbConfl;
        softConflictFlag = true;
        nbLKsuccess++;
        lkUbCut();  // C13
        totalPrunedLB += lb;
        totalPrunedLB2 += lb * lb;
        totalConflLits += conflLits.size();
        totalNbConfls += nbConfl;

        q.yes += stepSizeLB * (1 - q.yes);
        q.no *= (1 - stepSizeLB);

        mySucc += 2;
#ifdef analyzeRunRimes
        LAtime += cpuTime() - debutLAtime;
#endif
        return false;
      }
    }
  }
  vec<Lit> toHarden;
  for (int i = trailRecord; i < trail.size(); i++) {
    Var v = var(trail[i]);
    assigns[v] = l_Undef;
    if (auxiVar(v)) {
      insertAuxiVarOrder(v);
      if (inCore[v] == NON) toHarden.push(softLits[v]);
    }
  }
  trail.shrink(trail.size() - trailRecord);
  qhead = trailRecord;
  lkEnd();  // C13: the second phase, furtherLookahead (FurtherLA.cc), calls propagateForLK too, with resets of its own, and does not use the constraints
  restoreCoreLitLockForLK(unLockVarsRecord);

  nbConfl += furtherLookahead(lb - nbConfl - costByLA, toHarden);

  costByLA += nbConfl;

  if (lb == costByLA) {
    softConflictFlag = true;
    nbLKsuccess++;
    lkUbCut();  // C13
    totalPrunedLB += lb;
    totalPrunedLB2 += lb * lb;
    totalConflLits += conflLits.size();
    totalNbConfls += nbConfl;
    q.yes += stepSizeLB * (1 - q.yes);
    q.no *= (1 - stepSizeLB);

    mySucc += 2;
#ifdef analyzeRunRimes
    LAtime += cpuTime() - debutLAtime;
#endif
    return false;
  }
  if (costByLA == lb - 1) {
    mySucc += 1;
    quasiSoftConflicts++;
    hardenFromQuasiSoftConflict(toHarden);
    if (qhead < trail.size()) {
      q.yes += stepSizeLB * (1 - q.yes) / 2;
      q.no *= (1 - stepSizeLB / 2);
    } else {
      q.no += stepSizeLB * (1 - q.no);
      q.yes *= (1 - stepSizeLB);
    }
  } else {
    totalConflLitsFail += conflLits.size();
    totalNbConflsFail += nbConfl;
    totalNbConflsFailL += totalNbConflsL - saved;
    totalNbConflsL = saved;

    q.no += stepSizeLB * (1 - q.no);
    q.yes *= (1 - stepSizeLB);
  }

  int rate = (mySucc * 100) / myLH;
  if (rate > 75)
    thres = lb;
  else if (rate > 50)
    thres = lb - 1;
  else
    thres = (lb + nbConfl) / 2;

  //  thres = lb-1; //(lb+nbConfl)/2;
  prevConflicts = conflicts;
#ifdef analyzeRunRimes
  LAtime += cpuTime() - debutLAtime;
#endif
  return true;
}

// for each soft clause of the form 1 2 3, create a new variable non decisional
// v and add a hard equivalence v <--> 1 2 3, meaning: add a hard clause -v 1 2
// 3
//    then add 3 hard clauses v -1, v -2, v -3
void Solver::addHardClausesForSoftClauses() {
  vec<Lit> lits;
  int nbNonUnitSoft = 0;
  hardSoftClauses.clear();
  nbOrignalVars = nVars();
  if (c04Count) c04Init();  // MaxACDC: before the soft literals are added
  if (pcOn) pcInit();       // MaxACDC: likewise
  if (encOn) encInit();     // MaxACDC, C18: likewise
  unitSoftLits.clear();
  nonUnitSoftLits.clear();
  allSoftLits.clear();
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
        solutionCost += 1;
      else if (lits.size() == 1) {  //&& softLits[var(lits[0])] == lit_Undef) {
        // softLits[var(lits[0])] = lits[0]; nbUnitSoft++;
        unitSoftLits.push(lits[0]);
        allSoftLits.push(lits[0]);
      } else {
        nbNonUnitSoft++;
        Lit p = createHardClausesFromLits(lits);
        allSoftLits.push(p);
        nonUnitSoftLits.push(p);
      }
    }
  }
  printf("c nb soft clauses: %d, of which %d unit, %d nonUnit and %" PRIu64
         " empty\n",
         softClauses.size(), unitSoftLits.size(), nbNonUnitSoft, solutionCost);

  int nbCompPairs = 0, i, j, k;
  for (i = 0, k = 0; i < unitSoftLits.size(); i++) {
    Lit p = unitSoftLits[i];
    if (p != lit_Undef) {
      bool comp = false;
      for (j = i + 1; j < unitSoftLits.size(); j++) {
        if (p == ~unitSoftLits[j]) {
          solutionCost++;
          nbCompPairs++;  // nbUnitSoft-=2;
          unitSoftLits[j] = lit_Undef;
          comp = true;
          unitSoftLits[i] = lit_Undef;
          break;
        }
      }
      if (!comp) {
        if (softLits[var(p)] == lit_Undef) {
          unitSoftLits[k++] = p;
          softLits[var(p)] = p;  // allSoftLits.push(p);
        } else {
          // nbNonUnitSoft++;
          lits.clear();
          lits.push(p);
          Lit q = createHardClausesFromLits(lits);
          unitSoftLits[k++] = q;
          allSoftLits.push(q);
        }
      }
    }
  }
  unitSoftLits.shrink(i - k);
  // if(nbCompPairs>0) {
  // int i, j;
  printf("c nbCompPairs: %d\n", nbCompPairs);
  for (i = 0; i < unitSoftLits.size(); i++)
    if (unitSoftLits[i] == lit_Undef ||
        softLits[var(unitSoftLits[i])] == lit_Undef)
      printf("c *****preproce error****\n");
  // unitSoftLits[j++]=unitSoftLits[i];
  // unitSoftLits.shrink(i-j);
  counter++;
  for (i = 0, j = 0; i < allSoftLits.size(); i++)
    if (softLits[var(allSoftLits[i])] != lit_Undef &&
        seen2[var(allSoftLits[i])] != counter) {
      allSoftLits[j++] = softLits[var(allSoftLits[i])];
      seen2[var(allSoftLits[i])] = counter;
    }
  allSoftLits.shrink(i - j);
  // }
  objForSearch = unitSoftLits.size() + nbNonUnitSoft;
  assert(objForSearch == allSoftLits.size());
  rebuildOrderHeap();
  allSoftLits.copyTo(allSoftLitsForCardC);

  for (int i = 0; i < softClauses.size(); i++) {
    CRef cr = softClauses[i];
    ca[cr].mark(1);
    ca.free(cr);
  }
  softClauses.clear();
  checkGarbage();
}

void Solver::insertAuxiVarOrder(Var x) {
  if (!orderHeapAuxi.inHeap(x) && (auxiVar(x))) orderHeapAuxi.insert(x);
}

void Solver::removeLearntClauses() {
  for (int i = 0; i < involvedLits.size(); i++) {
    involved[var(involvedLits[i])] = 0;
  }
  involvedLits.clear();
  for (int i = 0; i < learnts_local.size(); i++) removeClause(learnts_local[i]);
  learnts_local.clear();
  for (int i = 0; i < learnts_tier2.size(); i++) removeClause(learnts_tier2[i]);
  learnts_tier2.clear();
  for (int i = 0; i < learnts_core.size(); i++) removeClause(learnts_core[i]);

  for (int i = 0; i < hardens.size(); i++) removeClause(hardens[i]);
  hardens.clear();

  for (int i = 0; i < cardinalityC.size(); i++) removeClause(cardinalityC[i]);
  cardinalityC.clear();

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

void Solver::cancelUntilBeginning(int begnning) {
  if (pcOn) pcDropAll();  // MaxACDC (C12): the reset clears every reason and rebuilds the clauses
  if (encOn) {            // MaxACDC (C18, step 6): the last phase of decisions
    encCompCursor = 0;
    encCompLevel = -1;
  }
  for (int c = trail.size() - 1; c >= begnning; c--) {
    Var x = var(trail[c]);
    if (!VSIDS) {
      uint32_t age = conflicts - picked[x];
      if (age > 0) {
        uint32_t nbconfls =
            conflicted[x] + almost_conflicted[x] + (myconflicted[x] / 10);
        if (nbconfls > age) nbconfls = age;

        double adjusted_reward = ((double)(nbconfls)) / ((double)age);
        //	double adjusted_reward = ((double) (conflicted[x] +
        // almost_conflicted[x])) / ((double) age);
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
    hardened[x] = false;
    if (phase_saving > 1 || (phase_saving == 1) && c > trail_lim.last())
      polarity[x] = sign(trail[c]);
    //  insertAuxiVarOrder(x);
    insertVarOrder(x);
    seen[x] = 0;
  }
  // for(int c=begnning; c<trail_lim[0]; c++)
  //   seen[var(trail[c])] = 0;
  qhead = begnning;
  trail.shrink(trail.size() - begnning);
  trail_lim.shrink(trail_lim.size());
  falseLits.shrink(falseLits.size());
  falseLits_lim.shrink(falseLits_lim.size());

  for (int i = initNbEliminatedVars; i < eliminatedVars.size(); i++)
    eliminated[eliminatedVars[i]] = false;
  eliminatedVars.shrink(eliminatedVars.size() - initNbEliminatedVars);
  elimclauses.shrink(elimclauses.size() - initNbElimclauses);

  for (Var v = 0; v < staticNbVars; v++) decision[v] = savedDecision[v];

  for (int i = equivLits.size() - 1; i >= 0; i--) {
    Lit p = equivLits[i];
    assert(rpr[toInt(~p)] == ~rpr[toInt(p)]);
    rpr[toInt(p)] = lit_Undef;
    rpr[toInt(~p)] = lit_Undef;
  }
  equivLits.shrink(equivLits.size());

  for (int i = 0; i < savedEquivLits.size(); i += 2) {
    Lit p = savedEquivLits[i];
    rpr[toInt(p)] = savedEquivLits[i + 1];
    rpr[toInt(~p)] = ~savedEquivLits[i + 1];
    equivLits.push(p);
  }
  assert(equivLits.size() == initNbEquivLits);
  pcEvent(3);  // MaxACDC (C16): the restore of the replacements and eliminations (it adds no unit: step 6)

  feasibleNbEq = initFeasibleNbEq;
  prevEquivLitsNb = initPrevEquivLitsNb;
  // myDerivedCost=initMyDerivedCost;
  nbSoftEq = initNbSoftEq;
  prevNbSoftEq = initPrevNbSoftEq;

  for (Var v = 0; v < nVars(); v++) {
    assert(!decision[v] || !eliminated[v]);

    Lit p = mkLit(v);
    watches[p].clear();
    watches[~p].clear();
    watches_bin[p].clear();
    watches_bin[~p].clear();
    involved[v] = 0;
    seen[v] = 0;
    vardata[v].reason = CRef_Undef;
    hardened[v] = false;
  }

  involvedLits.clear();

  // reconstitute the original clauses
  clauses.clear();
  ClauseAllocator to(ca.size() - ca.wasted());
  vec<Lit> lits;
  for (int i = 0; i < savedClauseLits.size(); i++) {
    Lit p = savedClauseLits[i];
    if (p == lit_Undef) {
      CRef cr = to.alloc(lits, false);
      // MaxACDC (C18, step 7): the flag of our clauses, saved with their literals
      if (savedClauseAcdc[clauses.size()]) to[cr].setAcdc(true);
      clauses.push(cr);
      lits.clear();
    } else {
      lits.push(p);
      assert(value(p) == l_Undef);
    }
  }
  vec<Lit> dummy(1, lit_Undef);
  bwdsub_tmpunit = to.alloc(dummy);

  to.moveTo(ca);
  if (useOn) useRestore();  // C15, step 1
  if (smpOn) smpRestore();  // C15: the sample
  for (int i = 0; i < clauses.size(); i++) attachClause(clauses[i]);

  learnts_local.clear();
  learnts_tier2.clear();
  hardens.clear();
  cardinalityC.clear();
  learnts_core.clear();
  isetClauses.clear();
  dynVars.clear();
  decSoftClauses.clear();
  redundants.clear();
  clauseMinuslits.clear();
  decSoftClauses2.clear();
  for (int i = nVars() - 1; i >= staticNbVars; i--) {
    decision[i] = false;
    dynVars.push(i);
  }

  allSoftLitsForCardC.clear();
  for (int i = 0; i < savedAllSoftLitsForCardC.size(); i++) {
    Lit p = savedAllSoftLitsForCardC[i];
    softLits[var(p)] = p;
    allSoftLitsForCardC.push(p);
  }
  int nbFreeLit = 0;
  for (int i = 0; i < nVars(); i++) {
    if (inFreeLitList[i]) nbFreeLit++;
    inFreeLitList[i] = false;
  }
  assert(nbFreeLit == freeLitList.size());
  freeLitList.clear();
  allSoftLits.clear();
  for (int i = 0; i < savedAllSoftLits.size(); i++) {
    Lit p = savedAllSoftLits[i];
    softLits[var(p)] = p;
    allSoftLits.push(p);
    inFreeLitList[var(p)] = true;
    freeLitList.push(p);
  }
  UB += nbCompSoftLitPairs;
  infeasibleUB += nbCompSoftLitPairs;
  nbCompSoftLitPairs = 0;

  cancelCoresUntilBeginning();
  unLockVars_lim.shrink(unLockVars_lim.size());
  trueLockedLits_lim.shrink(trueLockedLits_lim.size());
  cores_lim.shrink(cores_lim.size());
  disabledCores_lim.shrink(disabledCores_lim.size());
  costByLA_lim.clear();
  rebuildOrderHeap();
}

void Solver::checkSolution() {
#ifndef NDEBUG
  assert(checkSolution_() == true);
#endif
}

bool Solver::checkSolution_() {
  int nbFalse = 0;
  for (Var v = 0; v < nVars(); v++)
    if (auxiVar(v) && value(softLits[v]) == l_False) nbFalse++;
  // if (nbFalse != falseLits.size()+fixedCostBySearch + relaxedCost)
  //   printf("c **** error nb of false soft clauses real nbfalse: %d, recorded
  //   falseLits: %" PRIu64"****\n",
  // 	   nbFalse, falseLits.size()+fixedCostBySearch+relaxedCost);

  if (nbFalse != falseLits.size() + fixedCostBySearch) {
    printf(
        "c **** error nb of false soft clauses real nbfalse: %d, recorded "
        "falseLits: %" PRIu64 "****\n",
        nbFalse, falseLits.size() + fixedCostBySearch);
    for (int i = 0; i < falseLits.size(); i++)
      printf("%d %d %d, ", toInt(falseLits[i]), toInt(value(falseLits[i])),
             auxiVar(var(falseLits[i])));
    return false;
  }

  // printf("c there are %d hard clauses\n", clauses.size());
  bool all_clauses_sat = true;
  for (int i = 0; i < clauses.size(); i++) {
    if (!removed(clauses[i]) && !satisfied(ca[clauses[i]])) {
      all_clauses_sat = false;
      printf("c clause %d non-satisfied: ", i);
      Clause& c = ca[clauses[i]];
      for (int j = 0; j < c.size(); j++) printf(" %d ", toInt(c[j]));
      printf("\n");
    }
  }
  return all_clauses_sat;
}

// For a set of literals 1 2 3, create a new soft lit x and create
//  hard clauses encoding x <-> 1 2 3 (-x 1 2 3, x -1, x -2, x -3)
Lit Solver::createHardClausesFromLits(vec<Lit>& lits) {
  for (int i = 0; i < lits.size(); i++) setDecisionVar(var(lits[i]), true);

  Var vv = newVar(false, false);
  Lit pp = mkLit(vv);
  softLits[vv] = pp;
  // nonUnitSoftLits.push(pp);
  lits.push(~pp);
  CRef cr = ca.alloc(lits, false);
  clauses.push(cr);
  attachClause(cr);
  //   hardSoftClauses.push(cr);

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
  vec2<Lit, vec<Lit> >& conflictLits;
  unitSoftLits_lt(vec2<Lit, vec<Lit> >& conflictLits_)
      : conflictLits(conflictLits_) {}
  bool operator()(Lit l1, Lit l2) {
    return conflictLits[l1].size() < conflictLits[l2].size();
  }
};

bool Solver::getSoftLitIncompatibilities() {
  CRef confl;
  int i, j;
#ifdef printIncompatibilities
  int initTrail = trail.size(), nbConflLits = 0, nbFailedLits = 0,
      nbConfLits2 = 0;
#endif

  setBeginRecords();
  // falseLitsRecord = falseLits.size(); trailRecord = trail.size();
  rootNbIsets = 0;
  for (i = 0; i < allSoftLits.size(); i++) {
    conflictLits[allSoftLits[i]].clear();
  }
  for (i = 0; i < allSoftLits.size(); i++) {
    Lit p = allSoftLits[i];
    if (value(p) != l_Undef) continue;
    simpleUncheckEnqueue(p);
    confl = simplePropagate();
    if (confl != CRef_Undef || softConflictFlag) {
      cancelUntilTrailRecord();
      softConflictFlag = false;
      uncheckedEnqueue(~p);
      if (propagate() != CRef_Undef || softConflictFlag == true) {
        return false;
      }
      setBeginRecords();
      // trailRecord = trail.size();   falseLitsRecord = falseLits.size();
#ifdef printIncompatibilities
      nbFailedLits++;
#endif
    } else {
      if (falseLits.size() > 0) {
#ifdef printIncompatibilities
        nbConflLits += falseLits.size() - falseLitsRecord;
#endif
        for (j = 0; j < falseLits.size(); j++) addConflictLit(p, falseLits[j]);
      }
      /*
      int savedTrailRecord=trailRecord, savedFalseLitsRecord=falseLitsRecord;
      for(j=0; j<softSoftLits.size(); j++) {
        Lit q = softSoftLits[j];
        if (value(q) == l_Undef) {
          trailRecord = trail.size();
          falseLitsRecord=falseLits.size();
          simpleUncheckEnqueue(q);
          CRef confl1 = simplePropagate();
          cancelUntilTrailRecord(); softConflictFlag=false;
          if (confl1 != CRef_Undef || softConflictFlag) {
            lits.push(q); nbConfLits2++;
          }
        }
      }
      trailRecord = savedTrailRecord; falseLitsRecord = savedFalseLitsRecord;
      */
      cancelUntilTrailRecord();
    }
  }
  softLitsWithNonNeighbors.clear();
  softLitsWithoutNonNeighbors.clear();
  for (i = 0; i < allSoftLits.size(); i++) {
    if (conflictLits[allSoftLits[i]].size() > 0)
      softLitsWithNonNeighbors.push(allSoftLits[i]);
    else
      softLitsWithoutNonNeighbors.push(allSoftLits[i]);
  }
#ifdef printIncompatibilities
  printf(
      "c conflLits %d, conflLits2 %d, nbFailedLits %d, fixedVarsBypreproc %d, "
      "totalFixedVars %d\n",
      nbConflLits, nbConfLits2, nbFailedLits, trail.size() - initTrail,
      trail.size());
#endif
  return true;
}

// we can use the conflicted and picked arrays because we only modifies these
// arrays for free lits
bool Solver::getIsets(vec<vec<Lit> >& isets, uint64_t lb,
                      uint64_t& myDerivedCost) {
  vec<Lit> iset, workingSet;
#ifdef printIncompatibilities
  int totalSize = 0;
  int initEnd0;
#endif
  isets.clear();
  myDerivedCost = 0;
  for (int i = 0; i < softLitsWithNonNeighbors.size(); i++) {
    Lit p = softLitsWithNonNeighbors[i];
    if (value(p) == l_Undef && conflictLits[p].size() > 0) {
      conflicted[var(p)] = 0;
      picked[var(p)] = 0;
      workingSet.push(p);
    }
  }
#ifdef printIncompatibilities
  initEnd0 = workingSet.size();
#endif
  while (workingSet.size() > 0) {
    int begin = 0, end = workingSet.size(), isetSize = 0,
        initEnd = workingSet.size();
    isets.push();
    isetSize = 0;
    vec<Lit>& iset = isets.last();
    while (begin < end) {
      int min = allSoftLits.size();
      Lit minLit = lit_Undef;
      for (int i = begin; i < end;
           i++) {  // choose the soft lit with least nonneibors
        Lit p = workingSet[i];
        assert(picked[var(p)] == 0 && value(p) == l_Undef);
        int nbNonNeibors = 0;
        vec<Lit>& nonNeibors = conflictLits[p];
        for (int j = 0; j < nonNeibors.size(); j++) {
          Lit q = nonNeibors[j];
          if (picked[var(q)] == 0 && value(q) == l_Undef) nbNonNeibors++;
        }
        if (nbNonNeibors < min) {
          minLit = p;
          min = nbNonNeibors;  // conflictLits[minLit].size();
        }
      }
      assert(minLit != lit_Undef);
      iset.push(minLit);
      picked[var(minLit)] = true;
      vec<Lit>& nonNeibors = conflictLits[minLit];
      for (int i = 0; i < nonNeibors.size(); i++) {
        Lit p = nonNeibors[i];
        if (picked[var(p)] == 0 && conflicted[var(p)] == (uint32_t)isetSize &&
            value(p) == l_Undef) {
          conflicted[var(p)]++;
          workingSet.push(p);
        }
      }
      begin = end;
      end = workingSet.size();
      isetSize++;
    }
#ifdef printIncompatibilities
    totalSize += iset.size();
#endif
    myDerivedCost += iset.size() - 1;
    if (myDerivedCost >= lb) {
#ifdef printIncompatibilities
      printf("c derived cost %" PRIu64 " cut search (lb %" PRIu64
             ") in getIsets\n",
             myDerivedCost, lb);
#endif
      return false;
    }
    int i, j;
    for (i = 0, j = 0; i < initEnd; i++) {
      Lit p = workingSet[i];
      if (picked[var(p)] == 0) workingSet[j++] = p;
      conflicted[var(p)] = 0;
    }  // remove picked lits from workingSet
    workingSet.shrink(workingSet.size() - j);
  }
#ifdef printIncompatibilities
  printf(
      "c %d isets by partition with total size %d among the %d soft lits with "
      "nonNeibors\n",
      isets.size(), totalSize, initEnd0);

  // if (isets.size() == totalSize && initEnd0 > 0)
  //   printf("dsfds ");
#endif
  return true;
}

struct iset_lt {
  vec<vec<Lit> >& isets;
  iset_lt(vec<vec<Lit> >& isets_) : isets(isets_) {}
  bool operator()(int i, int j) { return isets[i].size() < isets[j].size(); }
};

bool Solver::pass2large(vec<vec<Lit> >& isets, uint64_t lb,
                        uint64_t& myDerivedCost) {
  vec<Lit> workingSet;
  vec<int> isetIndices;
  for (int i = 0; i < isets.size(); i++) isetIndices.push(i);
  sort(isetIndices, iset_lt(isets));
  for (int i = isetIndices.size() - 1; i >= 0; i--)
    assert(i == isetIndices.size() - 1 ||
           isets[isetIndices[i]].size() <= isets[isetIndices[i + 1]].size());
  for (int i = isetIndices.size() - 1; i >= 0; i--) {
    vec<Lit>& iset = isets[isetIndices[i]];
    if (iset.size() == 0) continue;
    // find commun nonNeibors of iset
    for (int j = 0; j < iset.size(); j++) {
      vec<Lit>& nonNeibors = conflictLits[iset[j]];
      for (int b = 0; b < nonNeibors.size(); b++) {
        Lit p = nonNeibors[b];
        if (value(p) == l_Undef) {
          if (conflicted[var(p)] == 0) workingSet.push(p);
          conflicted[var(p)]++;
        }
      }
    }
    for (int k = 0; k < i; k++) {
      vec<Lit>& lits = isets[isetIndices[k]];
      if (lits.size() == 0) continue;
      for (int a = 0; a < lits.size();) {
        if (conflicted[var(lits[a])] == (uint32_t)iset.size()) {
          Lit p = lits[a];
          iset.push(p);  // the iset size is increased by 1
          lits[a] = lits.last();
          lits.shrink(1);  // p is removed from lits
          vec<Lit>& nonNeibors = conflictLits[p];
          for (int b = 0; b < nonNeibors.size(); b++) {
            Lit q = nonNeibors[b];
            if (value(q) == l_Undef) {
              if (conflicted[var(q)] == 0) workingSet.push(q);
              conflicted[var(q)]++;
            }
          }
        } else
          a++;
      }
      if (lits.size() == 0) {
#ifdef printIncompatibilities
        printf("c iset %d becomes empty in pass to large\n", isetIndices[k]);
#endif
        if (++myDerivedCost >= lb) {
#ifdef printIncompatibilities
          printf("c derived cost %" PRIu64 " cut search (lb %" PRIu64
                 ") in pass2large\n",
                 myDerivedCost, lb);
#endif
          return false;
        }
      }
    }
    for (int b = 0; b < workingSet.size(); b++)
      conflicted[var(workingSet[b])] = 0;
    workingSet.clear();
  }
  return true;
}

bool Solver::pass2end(vec<vec<Lit> >& isets, uint64_t lb,
                      uint64_t& myDerivedCost) {
  vec<Lit> workingSet;
  for (int i = isets.size() - 1; i >= 0; i--) {
    vec<Lit>& iset = isets[i];
    if (iset.size() == 0) continue;
    // find commun nonNeibors of iset
    for (int j = 0; j < iset.size(); j++) {
      vec<Lit>& nonNeibors = conflictLits[iset[j]];
      for (int b = 0; b < nonNeibors.size(); b++) {
        Lit p = nonNeibors[b];
        if (value(p) == l_Undef) {
          if (conflicted[var(p)] == 0) workingSet.push(p);
          conflicted[var(p)]++;
        }
      }
    }
    // for(int k=i-1; k>=0; k--) {
    for (int k = 0; k < i; k++) {
      vec<Lit>& lits = isets[k];
      if (lits.size() == 0) continue;
      for (int a = 0; a < lits.size();) {
        if (conflicted[var(lits[a])] == (uint32_t)iset.size()) {
          Lit p = lits[a];
          iset.push(p);  // the iset size is increased by 1
          lits[a] = lits.last();
          lits.shrink(1);  // p is removed from lits
          vec<Lit>& nonNeibors = conflictLits[p];
          for (int b = 0; b < nonNeibors.size(); b++) {
            Lit q = nonNeibors[b];
            if (value(q) == l_Undef) {
              if (conflicted[var(q)] == 0) workingSet.push(q);
              conflicted[var(q)]++;
            }
          }
        } else
          a++;
      }
      if (lits.size() == 0) {
#ifdef printIncompatibilities
        printf("c iset %d becomes empty in pass to end\n", k);
#endif
        if (++myDerivedCost >= lb) {
#ifdef printIncompatibilities
          printf("c derived cost %" PRIu64 " cut search (lb %" PRIu64
                 ") in pass2end\n",
                 myDerivedCost, lb);
#endif
          return false;
        }
      }
    }
    for (int b = 0; b < workingSet.size(); b++)
      conflicted[var(workingSet[b])] = 0;
    workingSet.clear();
  }
  return true;
}

bool Solver::pass2begin(vec<vec<Lit> >& isets, uint64_t lb,
                        uint64_t& myDerivedCost) {
  vec<Lit> workingSet;
  for (int i = 0; i < isets.size(); i++) {
    vec<Lit>& iset = isets[i];
    if (iset.size() == 0) continue;
    // find commun nonNeibors of iset
    for (int j = 0; j < iset.size(); j++) {
      vec<Lit>& nonNeibors = conflictLits[iset[j]];
      for (int b = 0; b < nonNeibors.size(); b++) {
        Lit p = nonNeibors[b];
        if (value(p) == l_Undef) {
          if (conflicted[var(p)] == 0) workingSet.push(p);
          conflicted[var(p)]++;
        }
      }
    }
    for (int k = i + 1; k < isets.size(); k++) {
      // for(int k=isets.size()-1; k>i; k--) {
      vec<Lit>& lits = isets[k];
      if (lits.size() == 0) continue;
      for (int a = 0; a < lits.size();) {
        if (conflicted[var(lits[a])] == (uint32_t)iset.size()) {
          Lit p = lits[a];
          iset.push(p);  // the iset size is increased by 1
          lits[a] = lits.last();
          lits.shrink(1);  // p is removed from lits
          vec<Lit>& nonNeibors = conflictLits[p];
          for (int b = 0; b < nonNeibors.size(); b++) {
            Lit q = nonNeibors[b];
            if (value(q) == l_Undef) {
              if (conflicted[var(q)] == 0) workingSet.push(q);
              conflicted[var(q)]++;
            }
          }
        } else
          a++;
      }
      if (lits.size() == 0) {
#ifdef printIncompatibilities
        printf("c iset %d becomes empty in pass to begin\n", k);
#endif
        if (++myDerivedCost >= lb) {
#ifdef printIncompatibilities
          printf("c derived cost %" PRIu64 " cut search (lb %" PRIu64
                 ") in pass2begin\n",
                 myDerivedCost, lb);
#endif
          return false;
        }
      }
    }
    for (int b = 0; b < workingSet.size(); b++)
      conflicted[var(workingSet[b])] = 0;
    workingSet.clear();
  }
  return true;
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

bool Solver::findConflictSoftLits() {
  if (!getSoftLitIncompatibilities()) return false;
  //  return true;
  vec<vec<Lit> > isets;
  uint64_t lb = UB, myDerivedCost = 0;
#ifdef printIncompatibilities
  int finalNbIset = 0, finalNbUnitIset = 0;
#endif
  getIsets(isets, lb, myDerivedCost);
  pass2end(isets, lb, myDerivedCost);
  pass2begin(isets, lb, myDerivedCost);
  pass2large(isets, lb, myDerivedCost);
  for (int i = 0; i < isets.size(); i++) {
    vec<Lit>& iset = isets[i];
    if (iset.size() == 0) continue;
#ifdef printIncompatibilities
    finalNbIset++;
    if (iset.size() == 1) finalNbUnitIset++;
#endif
    if (iset.size() > 1) {
      Lit pp = createHardClausesFromLits(iset);
      nonUnitSoftLits.push(pp);
      for (int k = 0; k < iset.size(); k++) softLits[var(iset[k])] = lit_Undef;
      derivedCost += iset.size() - 1;
    }
  }
#ifdef printIncompatibilities
  printf(
      "c finally, there are %d isets (nb unitIsets: %d) with derived cost "
      "%" PRIu64 "\n",
      finalNbIset, finalNbUnitIset, derivedCost);
#endif
  int i, j;
  for (i = 0, j = 0; i < unitSoftLits.size(); i++)
    if (softLits[var(unitSoftLits[i])] != lit_Undef)
      unitSoftLits[j++] = unitSoftLits[i];
  unitSoftLits.shrink(i - j);

  for (i = 0, j = 0; i < nonUnitSoftLits.size(); i++)
    if (softLits[var(nonUnitSoftLits[i])] != lit_Undef)
      nonUnitSoftLits[j++] = nonUnitSoftLits[i];
  nonUnitSoftLits.shrink(i - j);

  for (i = 0, j = 0; i < allSoftLits.size(); i++)
    if (softLits[var(allSoftLits[i])] != lit_Undef)
      allSoftLits[j++] = allSoftLits[i];
  allSoftLits.shrink(i - j);
  return true;
}

void Solver::simpleuncheckedEnqueueForLK(Lit p, CRef from) {
  assert(value(p) == l_Undef);
  Var v = var(p);
  assigns[v] =
      lbool(!sign(p));  // this makes a lbool object whose value is sign(p)
  // vardata[x] = mkVarData(from, decisionLevel());
  vardata[v].reason = from;
  vardata[v].level = decisionLevel() + 1;
  vardata[v].index = trail.size();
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
        return CRef_Bin;
      }
      if (value(imp) == l_Undef) {
        simpleuncheckedEnqueueForLK(imp, wbin[k].cref);
        if (auxiVar(var(imp)) && value(softLits[var(imp)]) == l_False &&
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
        if (auxiVar(var(first)) && value(softLits[var(first)]) == l_False &&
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

void Solver::simplelookbackResetTrail(CRef confl, bool fromFalseVar) {
  if (confl == CRef_Bin) {
    assert(level(var(binConfl[0])) > decisionLevel());
    assert(level(var(binConfl[1])) > decisionLevel());
    seen[var(binConfl[0])] = 1;
    seen[var(binConfl[1])] = 1;
  } else {
    Clause& c = ca[confl];
    // if (!c.involved()) {
    //   involvedClauses.push(confl);
    //   c.setInvolved(1);
    // }
    if (fromFalseVar && c.size() == 2 && value(c[0]) == l_False) {
      // Special case for binary clauses: the first one has to be SAT
      assert(value(c[1]) == l_True);
      Lit tmp = c[0];
      c[0] = c[1];
      c[1] = tmp;
    }
    for (int i = (fromFalseVar ? 1 : 0); i < c.size(); i++) {
      Lit q = c[i];
      Var v = var(q);
      if (!seen[v] && level(v) > decisionLevel()) seen[v] = 1;
    }
  }
  int index = trail.size() - 1;
  while (index >= trailRecord) {
    Lit p = trail[index--];
    Var v = var(p);
    if (seen[v]) {
      seen[v] = 0;
      confl = reason(v);
      if (confl == CRef_Undef) {
        conflLits.push(p);
        softVarLocked[v] = 1;
      } else {
        if (auxiVar(v)) insertAuxiVarOrder(v);
        Clause& rc = ca[confl];
        if (rc.size() == 2) pushTrueLitAt0(rc);
        for (int j = 1; j < rc.size(); j++) {
          Lit q = rc[j];
          Var vv = var(q);
          if (!seen[vv] && level(vv) > decisionLevel()) {
            seen[vv] = 1;
          }
        }
      }
    } else if (auxiVar(v))
      insertAuxiVarOrder(v);
    assigns[v] = l_Undef;
  }
  qhead = trailRecord;
  trail.shrink(trail.size() - trailRecord);
}

bool Solver::detectInitConflicts() {
  vec<Lit> ps;
  //  int baseLevel = decisionLevel();
  int nbConfl = 0, nbLits = 0;
  trailRecord = trail.size();
  // UBconflictFlag=false;
  softConflictFlag = false;
  falseVar = var_Undef;
  LOOKAHEAD++;  // newDecisionLevel();
  lastConflLits.clear();
  conflLits.clear();
  int i, point = 0;
  bool flag = true;
  do {
    if (flag)
      for (i = 0; i < nonUnitSoftLits.size(); i++) {
        Lit p = nonUnitSoftLits[i];
        if (value(p) == l_Undef && !softVarLocked[var(p)])
          simpleuncheckedEnqueueForLK(softLits[var(p)]);
      }
    flag = false;
    conflLits.clear();
    for (i = point; i < unitSoftLits.size(); i++) {
      Lit p = unitSoftLits[i];
      if (value(p) == l_Undef && !softVarLocked[var(p)]) {
        simpleuncheckedEnqueueForLK(softLits[var(p)]);
        CRef confl = simplepropagateForLK();
        if (confl != CRef_Undef) {
          simplelookbackResetTrail(confl, false);
          nbConfl++;
          flag = true;
          point = i;
          break;
        } else if (falseVar != var_Undef) {
          simplelookbackResetTrail(reason(falseVar), true);
          nbConfl++;
          softVarLocked[falseVar] = 1;
          conflLits.push(softLits[falseVar]);
          falseVar = var_Undef;
          flag = true;
          point = i;
          break;
        }
      }
    }
    if (flag) {
      ps.clear();
      for (int i = 0; i < conflLits.size(); i++) {
        Lit p = conflLits[i];
        softVarLocked[var(p)] = 0;
        ps.push(~p);
      }
      if (ps.size() == 1) {
        uncheckedEnqueue(ps[0]);
        if (propagate() != CRef_Undef || softConflictFlag == true) return false;
      } else {
        CRef cr = ca.alloc(ps, false);
        clauses.push(cr);
        attachClause(cr);
      }
      softVarLocked[var(conflLits[0])] = 1;
      lastConflLits.push(conflLits[0]);
      nbLits += ps.size();
    }
    if (i == unitSoftLits.size() && point > 0) point = 0;
  } while (point > 0 || i < unitSoftLits.size());

  for (int i = 0; i < lastConflLits.size(); i++)
    softVarLocked[var(lastConflLits[i])] = 0;
  lastConflLits.clear();
  assert(involvedLits.size() == 0);
  for (int i = trailRecord; i < trail.size(); i++) {
    Var v = var(trail[i]);
    assigns[v] = l_Undef;
  }
  trail.shrink(trail.size() - trailRecord);
  qhead = trailRecord;
  // trail_lim.shrink(1);
  printf("c %d conflict sets found with length %d\n", nbConfl, nbLits);
  return true;
}

void Solver::reduceHardens() {
  int ii, jj;
  for (ii = 0, jj = 0; ii < hardens.size(); ii++) {
    Clause& c = ca[hardens[ii]];
    if (locked(c))
      hardens[jj++] = hardens[ii];
    else if (c.mark() == LOCAL)
      removeClause(hardens[ii]);
  }
  hardens.shrink(ii - jj);
  checkGarbage();
}

/*
void Solver::harden() {
  int nbfixed=0;
  nbHardens++;
  hardenLevel = decisionLevel();
  if (falseLits.size() == 0 || level(var(falseLits.last())) == 0) {
    for(int i=0; i<allSoftLits.size(); i++) {
      Lit p = allSoftLits[i];
      if (value(p) == l_Undef && !softVarLocked[var(p)]) {
              uncheckedEnqueue(p); fixedByHardens++;
      }
    }
  }
  else {
    assert(UB == falseLits.size() + 1);
    if (level(var(falseLits.last())) < decisionLevel())
      for(int i=0; i<allSoftLits.size(); i++) {
              Lit p = allSoftLits[i];
              if (value(p) == l_Undef && !softVarLocked[var(p)]) {
                cancelUntil(level(var(falseLits.last())));
                break;
              }
      }
    reduceHardens();
    vec<Lit> ps;
    ps.clear();
    ps.push();
    int nbFalseLits=falseLits.size();
    counter++;
    for(int i=nbFalseLits-1; i>=0; i--) {
      Var v=var(falseLits[i]);
      if (level(v) > 0) {
              ps.push(falseLits[i]); seen2[v] = counter;
      }
    }
    assert(ps.size() > 1);
    for(int i=0; i<allSoftLits.size(); i++) {
      Lit p = allSoftLits[i];
      if (value(p) == l_Undef && !softVarLocked[var(p)]) {
              ps[0] = p;
              CRef cr;
              cr =ca.alloc(ps, true);
              hardens.push(cr);
              attachClause(cr);
              uncheckedEnqueue(p, cr);
              fixedByHardens++; nbfixed++;
      }
    }
  }
}
*/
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
  assert(decisionLevel() == 0);

  cleanClausesForNewVars(learnts_core);
  cleanClausesForNewVars(learnts_tier2);
  cleanClausesForNewVars(learnts_local);
  cleanClausesForNewVars(hardens);
  cleanClausesForNewVars(isetClauses);

  checkGarbage();
  dynVars.clear();
  for (int i = nVars() - 1; i >= staticNbVars; i--) {
    //  decision[i] = true;
    if (seen[i]) seen[i] = 0;
    assigns[i] = l_Undef;
    dynVars.push(i);
    setDecisionVar(i, false);
  }
  int i, j;
  for (i = 0, j = 0; i < equivLits.size(); i++) {
    Lit p = equivLits[i];
    if (var(p) < staticNbVars && var(rpr[toInt(p)]) < staticNbVars)
      equivLits[j++] = p;
    else {
      rpr[toInt(p)] = lit_Undef;
      rpr[toInt(~p)] = lit_Undef;
    }
  }
  equivLits.shrink(i - j);

  for (i = 0, j = 0; i < eliminatedVars.size(); i++) {
    if (eliminatedVars[i] < staticNbVars)
      eliminatedVars[j++] = eliminatedVars[i];
    else
      eliminated[eliminatedVars[i]] = false;
  }
  eliminatedVars.shrink(i - j);

  for (i = 0, j = 0; i < trail.size(); i++) {
    if (var(trail[i]) < staticNbVars)
      trail[j++] = trail[i];
    else
      assert(value(trail[i]) == l_Undef);
  }
  trail.shrink(i - j);
  qhead = trail.size();

  rebuildOrderHeap();
}

// void Solver::collectDynVars() {

//   assert(decisionLevel() == 0);

//   cleanClausesForNewVars(learnts_core);
//   cleanClausesForNewVars(learnts_tier2);
//   cleanClausesForNewVars(learnts_local);
//   cleanClausesForNewVars(hardens);
//   cleanClausesForNewVars(isetClauses);

//   checkGarbage();
//   dynVars.clear();
//   for(int i=nVars() - 1; i>=staticNbVars; i--) {
//     //  decision[i] = true;
//     if (seen[i])
//       seen[i] = 0;
//     assigns[i] = l_Undef;
//     dynVars.push(i);
//     setDecisionVar(i, false);
//   }
//   int i, j;
//   for(i=0, j=0; i<equivLits.size(); i++) {
//     Lit p=equivLits[i];
//     if (var(p) < staticNbVars &&  var(rpr[toInt(p)]) < staticNbVars)
//       equivLits[j++] = p;
//     else rpr[toInt(p)] = lit_Undef;
//   }
//   equivLits.shrink(i-j);

//   for(i=0, j=0; i<trail.size(); i++) {
//     if (var(trail[i]) < staticNbVars)
//       trail[j++] = trail[i];
//     else assert(value(trail[i]) == l_Undef);
//   }
//   trail.shrink(i-j);
//   qhead = trail.size();

//   rebuildOrderHeap();
// }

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
    hardened[v] = false;
    return v;
  }
  int v = nVars();
  watches_bin.init(mkLit(v, false));
  watches_bin.init(mkLit(v, true));
  watches.init(mkLit(v, false));
  watches.init(mkLit(v, true));
  assigns.push(l_Undef);
  vardata.push(mkVarData(CRef_Undef, 0, 0));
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
  //  setDecisionVar(v, dvar);
  decision[v] = false;
  pathCs.push(0);

  imply.push(lit_Undef);
  imply.push(lit_Undef);

  activityLB.push(0);
  softLits.push(lit_Undef);

  conflictLits.init(mkLit(v, false));
  conflictLits.init(mkLit(v, true));

  softVarLocked.push(0);
  unlockReason.push(var_Undef);

  inCore.push(NON);
  fixedInCore.push(NON);

  involved.push(0);

  rpr.push(lit_Undef);
  rpr.push(lit_Undef);

  eliminated.push(false);
  litTrail.push(0);
  litTrail.push(0);
  //  occurInLocal.init(v);

  n_occ.push(0);
  n_occ.push(0);
  elim_heap.insert(v);
  touched.push(0);

  curr_activity.push(0);

  litLock.push(0);
  unlockVar.push(var_Undef);

  myconflicted.push(0);
  inFreeLitList.push(false);
  hardened.push(false);

  return v;
}

void Solver::addCardinalityConstraintsMTO(vec<Lit>& activeSoftLits, int k) {
  int k2 = k;
  int m = activeSoftLits.size();  // Number of variables
  int n = 0;                      // number of bits
  while (k2) {
    k2 >>= 1;
    ++n;
  }

  vec<Lit> result(n, lit_Undef);
  nLevelsMTO(activeSoftLits, 0, m, result);

  vec<Lit> ps;
  CRef cr;

  for (int i = n - 1; i >= 0; i--) {
    ps.push(~result[i]);
    if (!bitIsSet(k, i)) {
      if (ps.size() == 1)
        uncheckedEnqueue(ps[0]);
      else {
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);
      }
      ps.pop();
    }
  }
}

void Solver::nLevelsMTO(vec<Lit>& x, int lIndex, int m, vec<Lit>& result) {
  int n = result.size();

  // Base case, leaf
  if (m == 1) {
    result[0] = x[lIndex];
  }

  // Recursive case, branch in the binary tree
  else {
    vec<Lit> ps;
    CRef cr;

    vec<Lit> left(n, lit_Undef), right(n, lit_Undef);
    int lSize = m / 2;
    int rSize = m - m / 2;
    nLevelsMTO(x, lIndex, lSize, left);
    nLevelsMTO(x, lIndex + lSize, rSize, right);

    vec<Lit> c(n - 1, lit_Undef);  // carry

    int h = 0;
    Var v;
    while (h < n - 1) {
      v = newAuxiVarForCardinality();
      c[h] = mkLit(v);
      v = newAuxiVarForCardinality();
      result[h] = mkLit(v);

      //====When carry in is false====
      // left and not(carry) -> result
      if (left[h] != lit_Undef) {
        ps.clear();
        ps.push(~left[h]);
        ps.push(c[h]);
        ps.push(result[h]);
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);
      }

      // right and not(carry) -> result
      if (right[h] != lit_Undef) {
        ps.clear();
        ps.push(~right[h]);
        ps.push(c[h]);
        ps.push(result[h]);
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);
      }

      // left and right -> carry
      if (left[h] != lit_Undef && right[h] != lit_Undef) {
        ps.clear();
        ps.push(~left[h]);
        ps.push(~right[h]);
        ps.push(c[h]);
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);
      }

      //====When carry in is true====
      if (h > 0) {
        // carryin and not(carry) -> result
        ps.clear();
        ps.push(~c[h - 1]);
        ps.push(c[h]);
        ps.push(result[h]);
        cr = ca.alloc(ps, true);
        cardinalityC.push(cr);
        attachClause(cr);
        ca[cr].mark(CORE);

        // carryin and left -> carry
        if (left[h] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~left[h]);
          ps.push(c[h]);
          cr = ca.alloc(ps, true);
          cardinalityC.push(cr);
          attachClause(cr);
          ca[cr].mark(CORE);
        }

        // carryin and right -> carry
        if (right[h] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~right[h]);
          ps.push(c[h]);
          cr = ca.alloc(ps, true);
          cardinalityC.push(cr);
          attachClause(cr);
          ca[cr].mark(CORE);
        }

        // carryin and left and right -> result
        if (left[h] != lit_Undef && right[h] != lit_Undef) {
          ps.clear();
          ps.push(~c[h - 1]);
          ps.push(~left[h]);
          ps.push(~right[h]);
          ps.push(result[h]);
          cr = ca.alloc(ps, true);
          cardinalityC.push(cr);
          attachClause(cr);
          ca[cr].mark(CORE);
        }
      }

      ++h;

      // If all bits processed, break
      if (right[h] == lit_Undef && right[h] == lit_Undef) break;
    }

    v = newAuxiVarForCardinality();
    result[h] = mkLit(v);

    //====Clauses of the uppermost digits====
    // left -> result
    if (left[h] != lit_Undef) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(result[h]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    // right -> result
    if (right[h] != lit_Undef) {
      ps.clear();
      ps.push(~right[h]);
      ps.push(result[h]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    // carryin -> result
    if (h > 0) {
      ps.clear();
      ps.push(~c[h - 1]);
      ps.push(result[h]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    // not(left) or not(right)
    if (left[h] != lit_Undef && right[h] != lit_Undef) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(~right[h]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    // not(left) or not(carryin)
    if (left[h] != lit_Undef && h > 0) {
      ps.clear();
      ps.push(~left[h]);
      ps.push(~c[h - 1]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }

    // not(right) or not(carryin)
    if (right[h] != lit_Undef && h > 0) {
      ps.clear();
      ps.push(~right[h]);
      ps.push(~c[h - 1]);
      cr = ca.alloc(ps, true);
      cardinalityC.push(cr);
      attachClause(cr);
      ca[cr].mark(CORE);
    }
  }
}

bool Solver::initialization() {
  addHardClausesForSoftClauses();

  add_tmp.clear();
  softConflictFlag = false;
  next_C_reduce = 0;
  softConflictFlag = false;
  falseVar = var_Undef;
  LOOKAHEAD = 0;
  involvedLits.clear();
  lk_propagations = 0;
  nbLKsuccess = 0;
  stepSizeLB = 0.4;
  subconflicts = 0;
  totalPrunedLB = 0;
  totalPrunedLB2 = 0;
  derivedCost = 0;
  feasible = false;
  infeasibleUB = 0;
  nbHardens = 0;
  fixedByHardens = 0;
  constraintRelaxed = false;
  savedLOOKAHEAD = 0;
  savednbLKsuccess = 0;
  rootNbIsets = 0;
#ifdef analyzeRunRimes
  LAtime = 0;
  UPtime = 0;
  simpTime = 0;
  searchTime = 0;
  searchLoopTime = 0;
  getAllUIPtime = 0;
  lUPtime = 0;
  analyzeTime = 0;
  softAnalyzeTime = 0;
  rednTime = 0;
  quasiSoftAnalyzeTime = 0;
  simpClauseTime = 0;
  elimTime2 = 0;
  bkwdSbsmTime = 0;
  FLAtime = 0;
#endif

  WithNewUB = false;

  if (!simplifyOriginalClauses()) {
#ifdef BIN_DRUP
    if (drup_file) binDRUP_flush(drup_file);
#endif
    return false;  // l_False;
  }

  if (!findConflictSoftLits()) {
    printf("c problem solved by preprocessing\n");
    return false;  // l_False;
  }

  if (!detectInitConflicts()) {
    printf("c problem solved by preprocessing2\n");
    return false;  // l_False;
  }
  int fixedCost = 0, i, j;
  nbSatLits = 0;

  allSoftLits.clear();
  for (i = 0, j = 0; i < unitSoftLits.size(); i++) {
    Lit p = unitSoftLits[i];
    if (value(p) == l_Undef) {
      unitSoftLits[j++] = p;
      allSoftLits.push(p);
    } else if (value(p) == l_False)
      fixedCost++;
    else
      nbSatLits++;
  }
  unitSoftLits.shrink(i - j);
  for (i = 0, j = 0; i < nonUnitSoftLits.size(); i++) {
    Lit p = nonUnitSoftLits[i];
    if (value(p) == l_Undef) {
      nonUnitSoftLits[j++] = p;
      allSoftLits.push(p);
    } else if (value(p) == l_False)
      fixedCost++;
    else
      nbSatLits++;
  }
  nonUnitSoftLits.shrink(i - j);
  assert(unitSoftLits.size() + nonUnitSoftLits.size() == allSoftLits.size());

  fixedCostBySearch = fixedCost;  // relaxedCost = initNbConlf;

  if (verbosity >= 1) {
    printf("c fixedCostBySearch %" PRIu64
           ", nbSatSoftLits %d, derivedCost %" PRIu64
           ",ttlFixedVars %d(%d), objForSearch: %d\n\n",
           fixedCostBySearch, nbSatLits, derivedCost, trail.size(), nVars(),
           allSoftLits.size());
  }

  counter++;
  for (i = 0, j = 0; i < allSoftLitsForCardC.size(); i++) {
    Lit p = allSoftLitsForCardC[i];
    if (value(p) == l_Undef) {
      Lit q = imply[toInt(p)];
      if (softLits[var(p)] == p && seen2[var(p)] < counter) {
        allSoftLitsForCardC[j++] = p;
        seen2[var(p)] = counter;
      } else if (softLits[var(p)] == lit_Undef && q != lit_Undef &&
                 seen2[var(q)] < counter) {
        allSoftLitsForCardC[j++] = q;
        seen2[var(q)] = counter;
      }
    }
  }
  allSoftLitsForCardC.shrink(i - j);
  assert(allSoftLitsForCardC.size() == allSoftLits.size());

  UB = allSoftLits.size() + 1;
  int savedTrail = trail.size();
  printf(
      "c variable elimination before search: fixedVars %d(over %d), clauses "
      "%d, softLits %d\n",
      trail.size(), nVars(), clauses.size(), allSoftLits.size());

  staticNbVars = nVars();
  falseLits.clear();
  initTrail = trail.size();

#ifdef checkWrongOptValue
  assert(inputSol("sol"));
#endif

  if (!eliminate()) return false;  // l_False;

  if (savedTrail < trail.size()) {
    for (i = 0, j = 0; i < allSoftLits.size(); i++)
      if (value(allSoftLits[i]) == l_Undef && auxiVar(var(allSoftLits[i])))
        allSoftLits[j++] = allSoftLits[i];
      else if (value(allSoftLits[i]) == l_False)
        fixedCostBySearch++;
      else
        nbSatLits++;
    allSoftLits.shrink(i - j);

    for (i = 0, j = 0; i < allSoftLitsForCardC.size(); i++)
      if (value(allSoftLitsForCardC[i]) == l_Undef &&
          auxiVar(var(allSoftLitsForCardC[i])))
        allSoftLitsForCardC[j++] = allSoftLitsForCardC[i];
    allSoftLitsForCardC.shrink(i - j);
    assert(allSoftLits.size() == allSoftLitsForCardC.size());

    for (i = 0, j = 0; i < unitSoftLits.size(); i++)
      if (value(unitSoftLits[i]) == l_Undef && auxiVar(var(unitSoftLits[i])))
        unitSoftLits[j++] = unitSoftLits[i];
    unitSoftLits.shrink(i - j);

    for (i = 0, j = 0; i < nonUnitSoftLits.size(); i++)
      if (value(nonUnitSoftLits[i]) == l_Undef &&
          auxiVar(var(nonUnitSoftLits[i])))
        nonUnitSoftLits[j++] = nonUnitSoftLits[i];
    nonUnitSoftLits.shrink(i - j);
    assert(unitSoftLits.size() + nonUnitSoftLits.size() == allSoftLits.size());
  }
  derivedCost += nbCompSoftLitPairs;
  nbCompSoftLitPairs = 0;
  infeasibleUB = 0;

  hardenLevel = INT32_MAX;
  objForSearch = allSoftLits.size();
  falseLits.shrink(falseLits.size());

  // save the original context before solving, of which the purpose is to
  // restore this context after proving an unfeasible UB
  int ii, jj;
  for (ii = 0, jj = 0; ii < clauses.size(); ii++) {
    CRef cr = clauses[ii];
    if (!removed(cr)) {
      Clause& c = ca[cr];
      if (!satisfied(c)) {
        clauses[jj++] = cr;
        for (int j = 0; j < c.size(); j++)
          if (value(c[j]) == l_Undef) savedClauseLits.push(c[j]);
        savedClauseLits.push(lit_Undef);
        savedClauseAcdc.push_back(c.acdc());  // MaxACDC (C18, step 7): our flag, per saved clause
      } else
        removeClause(cr);
    }
  }
  clauses.shrink(ii - jj);
  if (useOn) useSave();  // C15, step 1
  for (ii = 0; ii < allSoftLitsForCardC.size(); ii++) {
    Lit p = allSoftLitsForCardC[ii];
    assert(p == softLits[var(p)]);
    savedAllSoftLitsForCardC.push(p);
  }
  for (ii = 0; ii < allSoftLits.size(); ii++) {
    Lit p = allSoftLits[ii];
    assert(p == softLits[var(p)]);
    savedAllSoftLits.push(p);
    inFreeLitList[var(p)] = true;
    freeLitList.push(p);
  }
  for (int v = 0; v < nVars(); v++) savedDecision[v] = decision[v];

  // assert(eliminatedVars.size()==0 && elimclauses.size()==0);
  initTrail = trail.size();
  initNbEliminatedVars = eliminatedVars.size();
  initNbElimclauses = elimclauses.size();
  initNbEquivLits = equivLits.size();

  initFeasibleNbEq = feasibleNbEq;
  initPrevEquivLitsNb = prevEquivLitsNb;
  //  initMyDerivedCost=myDerivedCost;
  initNbSoftEq = nbSoftEq;
  initPrevNbSoftEq = prevNbSoftEq;

  for (int i = 0; i < equivLits.size(); i++) {
    Lit p = equivLits[i];
    savedEquivLits.push(p);
    savedEquivLits.push(rpr[toInt(p)]);
  }

  return true;
}

#define switchLimit 10000000000

// NOTE: assumptions passed in member-variable 'assumptions'.
lbool Solver::solve_() {
  switched = false;
  // signal(SIGALRM, SIGALRM_switch);
  // alarm(halfTime);

  model.clear();
  usedClauses.clear();
  conflict.clear();
  if (!ok) return l_False;

  solves++;

  max_learnts = nClauses() * learntsize_factor;
  learntsize_adjust_confl = learntsize_adjust_start_confl;
  learntsize_adjust_cnt = (int)learntsize_adjust_confl;
  lbool status = l_Undef;

  if (verbosity >= 1) {
    printf(
        "c ============================[ Search Statistics "
        "]==============================\n");
    printf(
        "c | Conflicts |          ORIGINAL         |          LEARNT          "
        "| Progress |\n");
    printf(
        "c |           |    Vars  Clauses Literals |    Limit  Clauses Lit/Cl "
        "|          |\n");
    printf(
        "c "
        "======================================================================"
        "=========\n");
  }

  if (!initialization()) return l_False;

  int64_t inf = 0,
          sup = objForSearch + 1;  // make sure UB=objForSearch+1 is tested
  int beginning = trail.size();
  if (useOn) useSearchStart();  // C15, step 1

  if (initLB >= solutionCost + fixedCostBySearch + derivedCost) {
    infeasibleUB = initLB - (solutionCost + fixedCostBySearch + derivedCost);
    printf("c provided LB: %" PRIu64 "\n", infeasibleUB);
  }

  if (infeasibleUB > inf) inf = infeasibleUB;

  int64_t providedUB = INT32_MAX;

  if (initUB < INT32_MAX) {
    if (initUB >= solutionCost + fixedCostBySearch + derivedCost) {
      providedUB =
          initUB - (solutionCost + fixedCostBySearch + derivedCost) + 1;
      printf("c provided UB: %" PRIu64 "\n", providedUB);
    } else {
      printf("c provided UB is invalide: initUB %" PRIu64 ", solCost %" PRIu64
             ", costbySearch %" PRIu64 ", derivedCost %" PRIu64 "\n",
             initUB, solutionCost, fixedCostBySearch,
             derivedCost);  //, relaxedCost);
      printf("c search from scratch...\n");
    }
  } else
    printf("c no UB provided, search from scratch...\n");

  // Call SCIP solver for presolve and get the initial bound if any.
  vec<lbool> scipOptmodel;
  int64_t scipcostUB = INT64_MAX, scipcostLB = -1;
  lbool scipres =
      presolveByScip(scipOptmodel, scipcostUB, scipcostLB, providedUB);
  if (scipres == l_True) {
    if (scipOptmodel.size() == nbOrignalVars) {
      // SCIP found an optimal solution, we can directly return it.
      scipOptmodel.copyTo(model);
      UB = scipcostUB;
      feasible = true;
      printf("\no %" PRIu64 "\n", UB + solutionCost + fixedCostBySearch +
                                    derivedCost + nbCompSoftLitPairs);
      fflush(stdout);  // MaxACDC: as above
      optimal = solutionCost + UB + fixedCostBySearch + derivedCost +
                nbCompSoftLitPairs;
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
    printf("\nc fixedCostBySearch %" PRIu64
           ", nbSatSoftLits %d, derivedCost %" PRIu64
           ",ttlFixedVars %d(%d), objForSearch: %d\n",
           fixedCostBySearch, nbSatLits, derivedCost, trail.size(), nVars(),
           allSoftLits.size());
    printf("c starting search with %d original clauses and %d softLits...\n\n",
           clauses.size(), allSoftLits.size());
  }

  UB = 1;
  while (UB < inf + 1) UB = 2 * UB;
  if (UB > (inf + sup + 1) / 2) UB = (inf + sup + 1) / 2;
  if (UB > providedUB) UB = providedUB;

  if (pcTraceOn) traceStart();  // C13, step 7a: D0, before the first search
  int nbVSIDSphase = 0, nbLRBphase = 0;
  do {
    status = l_Undef;
    add_tmp.clear();
    softConflictFlag = false;
    softConflictFlag = false;
    falseVar = var_Undef;
    fflush(stdout);
    assert(decisionLevel() == 0);
    if (UB == 1) hardenFromQuasiSoftConflict();
    // harden();

    VSIDS = true;
    int init = 10000;
    while (status == l_Undef && init > 0 &&
           !feasible /* && !feasible && !switch_mode && withinBudget()*/)
      status = search(init);

    if (verbosity >= 1) {
      printf("c ends of initiationization by VSIDS at %" PRIu64
             " conflicts with init %d\n\n",
             conflicts, init);
    }
    //  if (!switch_mode)
    VSIDS = false;

    // Search:
    uint64_t phase_allotment = 1000000000;
    int curr_restarts = 0;
    for (; status == l_Undef;) {
      //	uint64_t budget = phase_allotment;
      uint64_t savedUP = propagations;
      uint64_t savedConfl = conflicts;
      uint64_t savedRestarts = starts;
      uint64_t savedTicks = ticks + s_ticks + lk_ticks;

      fflush(stdout);

      bool toDo = true;

      while (status == l_Undef &&
             ticks + s_ticks + lk_ticks - savedTicks < phase_allotment) {
        if (VSIDS) {
          int weighted = INT32_MAX;
          status = search(weighted);
        } else {
          int nof_conflicts = luby(restart_inc, curr_restarts) * restart_first;
          curr_restarts++;
          status = search(nof_conflicts);
        }
        if (toDo && status == l_Undef && equivLits.size() > prevEquivLitsNb &&
            cardinalityC.size() == 0 &&
            ticks + s_ticks + lk_ticks - savedTicks >= phase_allotment / 2) {
          toDo = false;
          if (!moreEliminateEqLits()) status = l_False;
        }
      }

      if (!switched && s_ticks + ticks + lk_ticks > switchLimit) {
        switched = true;
        printf("c *****Switched to noLookahead at starts %" PRIu64 "\n", starts);
        printStats();
      }

      if (VSIDS) {
        nbVSIDSphase++;
        if (verbosity >= 1) {
          printf("c VSIDS phase %d: conflicts %" PRIu64 ", phase %" PRIu64
                 ", starts %" PRIu64 "(%" PRIu64 "), UP %" PRIu64
                 ", ticks %" PRIu64 "\n",
                 nbVSIDSphase, conflicts - savedConfl, phase_allotment,
                 starts - savedRestarts, starts, propagations - savedUP,
                 ticks + s_ticks + lk_ticks - savedTicks);
        }
      } else {
        nbLRBphase++;
        if (verbosity >= 1) {
          printf("c LRB phase %d: conflicts %" PRIu64 ", phase %" PRIu64
                 ", starts %" PRIu64 "(%" PRIu64 "), UP %" PRIu64
                 ", ticks %" PRIu64 "\n",
                 nbLRBphase, conflicts - savedConfl, phase_allotment,
                 starts - savedRestarts, starts, propagations - savedUP,
                 ticks + s_ticks + lk_ticks - savedTicks);
        }
      }
      /*
            for (int i=0; i < learnts_local.size(); i++)
        if (ca[learnts_local[i]].mark() == LOCAL)
          removeClause(learnts_local[i]);
      learnts_local.clear();
      watches.cleanAll();
      watches_bin.cleanAll();
      checkGarbage();
            */
      VSIDS = !VSIDS;
      if (!VSIDS) phase_allotment *= 2;
      if (status == l_Undef && equivLits.size() > prevEquivLitsNb &&
          cardinalityC.size() == 0 && !moreEliminateEqLits())
        status = l_False;
    }
    assert(status != l_Undef);
    float meanLB = 0, dev = 0, succRate = 0;
    if (nbLKsuccess > savednbLKsuccess) {
      meanLB = (float)totalPrunedLB / (nbLKsuccess - savednbLKsuccess);
      dev = sqrt((float)totalPrunedLB2 / (nbLKsuccess - savednbLKsuccess) -
                 meanLB * meanLB);
    }
    if (LOOKAHEAD > savedLOOKAHEAD)
      succRate = (float)(nbLKsuccess - savednbLKsuccess) /
                 (LOOKAHEAD - savedLOOKAHEAD);
    if (status == l_False) {
      if (verbosity >= 1) {
        printf("c UB=%" PRIu64 " fails, cnfls=%" PRIu64 ", hcnfls=%" PRIu64
               ", core %d, tier2 %d, local %d, quasiC: %" PRIu64
               " (fixed: %" PRIu64 "), nbCompL %d\n",
               UB, conflicts, conflicts - softConflicts, learnts_core.size(),
               learnts_tier2.size(), learnts_local.size(), quasiSoftConflicts,
               fixedByQuasiConfl, nbCompSoftLitPairs);
        printf("c prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
               ", nbHardens %d (fixed %" PRIu64 "), lk: %" PRIu64
               ", pureSo %d, nbFlyRd %d, nbFixedLH %" PRIu64 "\n",
               meanLB, dev, succRate, nbLKsuccess - savednbLKsuccess, nbHardens,
               fixedByHardens, LOOKAHEAD - savedLOOKAHEAD, pureSoftConfl,
               nbFlyReduced, nbFixedByLH);
        printf(
            "\nc ttl#Cnfls %d, avgL %4.2lf, ttl#CnflFl %d, avgLFl %4.2lf(ttl "
            "%" PRIu64 "), ttl#CnflsL %d(%4.3lf), ttl#CnflsFlL %d(%4.3lf)\n\n",
            totalNbConfls - savedNbConfls,
            (totalNbConfls == savedNbConfls)
                ? 0
                : ((double)(totalConflLits - savedConflLits)) /
                      (totalNbConfls - savedNbConfls),
            totalNbConflsFail - savedNbConflsFail,
            (totalNbConflsFail == savedNbConflsFail)
                ? 0
                : ((double)(totalConflLitsFail - savedConflLitsFail)) /
                      (totalNbConflsFail - savedNbConflsFail),
            (totalConflLitsFail - savedConflLitsFail),
            totalNbConflsL - savedNbConflsL,
            totalNbConfls == savedNbConfls
                ? 0
                : (double)(totalNbConflsL - savedNbConflsL) /
                      (totalNbConfls - savedNbConfls),
            totalNbConflsFailL - savedNbConflsFailL,
            totalNbConflsFail == savedNbConflsFail
                ? 0
                : (double)(totalNbConflsFailL - savedNbConflsFailL) /
                      (totalNbConflsFail - savedNbConflsFail));
      }
      // Print the lower bound (new for MSE26).
      printf("\nc LB %" PRIu64 "\n", UB + solutionCost + fixedCostBySearch +
                                       derivedCost + nbCompSoftLitPairs);
      fflush(stdout);  // MaxACDC (C21): the lower bound reaches the output at once, as the o lines do

      savedConflLits = totalConflLits;
      savedNbConfls = totalNbConfls;
      savedConflLitsFail = totalConflLitsFail;
      savedNbConflsFail = totalNbConflsFail;
      savedNbConflsL = totalNbConflsL;
      savedNbConflsFailL = totalNbConflsFailL;

      if (infeasibleUB < UB) infeasibleUB = UB;
      if (feasible) {
        sup = UB;
        break;
      }
      cancelUntilBeginning(beginning);
      //	printf("c derivedCost %" PRIu64", softLits %d, sup %"
      // PRIu64"\n", derivedCost, allSoftLits.size(), sup);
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
      inf = UB;
      if (2 * UB < (inf + sup + 1) / 2)
        UB = 2 * UB;
      else
        UB = (inf + sup + 1) / 2;
      if (UB > providedUB) UB = providedUB;
    } else if (status == l_True) {
      int nbFixeds = trail_lim.size() == 0 ? 0 : trail_lim[0];
      int nbFalses = falseLits_lim.size() == 0 ? 0 : falseLits_lim[0];
      printf(
          "c UB=%" PRIu64 " succ, confls=%" PRIu64 " and hconfls=%" PRIu64
          " with %d soft clauses unsat (%d at level 0) and %d fixed vars at "
          "level 0,  prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
          "\n",
          UB, conflicts, conflicts - softConflicts, falseLits.size(), nbFalses,
          nbFixeds, meanLB, dev, succRate, nbLKsuccess);

      assert(totalNbConflsFail == savedNbConflsFail ||
             ((double)(totalConflLitsFail - savedConflLitsFail)) /
                     (totalNbConflsFail - savedNbConflsFail) >
                 0);

      printf(
          "\nc ttl#Cnfls %d, avgL %4.2lf, ttl#CnflFl %d, avgLFl %4.2lf(ttl "
          "%" PRIu64 "), ttl#CnflsL %d(%4.3lf), ttl#CnflsFlL %d(%4.3lf)\n\n",
          totalNbConfls - savedNbConfls,
          (totalNbConfls == savedNbConfls)
              ? 0
              : ((double)(totalConflLits - savedConflLits)) /
                    (totalNbConfls - savedNbConfls),
          totalNbConflsFail - savedNbConflsFail,
          (totalNbConflsFail == savedNbConflsFail)
              ? 0
              : ((double)(totalConflLitsFail - savedConflLitsFail)) /
                    (totalNbConflsFail - savedNbConflsFail),
          (totalConflLitsFail - savedConflLitsFail),
          totalNbConflsL - savedNbConflsL,
          totalNbConfls == savedNbConfls
              ? 0
              : (double)(totalNbConflsL - savedNbConflsL) /
                    (totalNbConfls - savedNbConfls),
          totalNbConflsFailL - savedNbConflsFailL,
          totalNbConflsFail == savedNbConflsFail
              ? 0
              : (double)(totalNbConflsFailL - savedNbConflsFailL) /
                    (totalNbConflsFail - savedNbConflsFail));
      savedConflLits = totalConflLits;
      savedNbConfls = totalNbConfls;
      savedConflLitsFail = totalConflLitsFail;
      savedNbConflsFail = totalNbConflsFail;
      savedNbConflsL = totalNbConflsL;
      savedNbConflsFailL = totalNbConflsFailL;

      // assert(UB > falseLits.size());
      checkSolution();
      feasible = true;
      totalPrunedLB = 0;
      totalPrunedLB2 = 0;
      WithNewUB = true;  // curSimplify = 1; nbconfbeforesimplify=1000;
      savedLOOKAHEAD = LOOKAHEAD;
      savednbLKsuccess = nbLKsuccess;
      sup = falseLits.size();
      cancelUntil(0);
      fixedCostBySearch += falseLits.size();
      beginning = trail.size();
      for (int i = 0; i < learnts_local.size(); i++)
        removeClause(learnts_local[i]);
      learnts_local.clear();
      for (int i = 0; i < learnts_tier2.size(); i++)
        removeClause(learnts_tier2[i]);
      learnts_tier2.clear();
      watches.cleanAll();
      watches_bin.cleanAll();
      checkGarbage();
      rebuildOrderHeap();
    } else
      printf("c error UB %" PRIu64 ", inf %" PRIu64 ", sup %" PRIu64 "\n", UB,
             inf, sup);
  } while (UB > inf);

#ifdef BIN_DRUP
  if (drup_file && status == l_False) binDRUP_flush(drup_file);
#endif

  if (verbosity >= 1) {
    printf("c ===================================================\n");
    if (sup == objForSearch + 1)
      printf("c no feasible solution, hardConflicts: %" PRIu64 "\n",
             conflicts - softConflicts);
    else
      printf("c initCost: %" PRIu64 ", fixedBySearch: %" PRIu64
             ", optimal: %" PRIu64 ", maxsat: %" PRIu64
             ", hardConflicts: %" PRIu64 "\n",
             solutionCost, fixedCostBySearch,
             solutionCost + sup + fixedCostBySearch + derivedCost +
                 nbCompSoftLitPairs,
             objForSearch - sup - nbCompSoftLitPairs + nbSatLits,
             conflicts - softConflicts);

    printf("c nbLK: %" PRIu64 ", nbSuccLK: %" PRIu64
           "(%4.2f%%), nbLKup: %" PRIu64 "(%4.2f%%), hardens %u (fixed %" PRIu64
           "), dynVars %d\n",
           LOOKAHEAD, nbLKsuccess, 100.0 * nbLKsuccess / LOOKAHEAD,
           lk_propagations, 100.0 * lk_propagations / propagations, nbHardens,
           fixedByHardens, nVars() - staticNbVars);
  }

  if (feasible)
    optimal = solutionCost + sup + fixedCostBySearch + derivedCost +
              nbCompSoftLitPairs;
  //	 optimal = solutionCost+sup+fixedCostBySearch+derivedCost +
  // relaxedCost+nbCompSoftLitPairs;

  if (verbosity >= 1) {
    printf(
        "c ttl nbCnfls %d, avgL %4.2lf, ttlnbCnflFl %d, avgLFl %4.2lf, ttl "
        "nbCnflsL %d(%4.2lf), ttlNbCnflsFlL %d(%4.3lf)\n",
        totalNbConfls,
        (totalNbConfls == 0) ? 0 : (double)totalConflLits / totalNbConfls,
        totalNbConflsFail,
        (totalNbConflsFail == 0)
            ? 0
            : (double)totalConflLitsFail / totalNbConflsFail,
        totalNbConflsL,
        (totalNbConfls == 0) ? 0 : (double)totalNbConflsL / totalNbConfls,
        totalNbConflsFailL,
        (totalNbConflsFail == 0)
            ? 0
            : (double)totalNbConflsFailL / totalNbConflsFail);

    double avgC2f =
        nbFurtherLA == 0 ? 0 : ((double)totalConfls2find) / nbFurtherLA;
    double avgCF =
        nbSuccFurtherLA == 0 ? 0 : ((double)conflsFound) / nbSuccFurtherLA;

    printf(
        "c #skip %d, #skipBypr %d, skipLA2 %d, #FurtherLA %d, #SuccFurtherLA "
        "%d, "
        "avgConfls2find %4.2lf, avgcConflsFound %4.2lf\n",
        skipLA, skipLAbyprba, skipLA2, nbFurtherLA, nbSuccFurtherLA, avgC2f,
        avgCF);
    printf(
        "c coreFixedVar %d, coreConfl %d, nbRedn %d, nbRslv %d, nbRedn2 %d, "
        "nbRslv2 %d\n",
        nbFixedByCores, nbCoreConfl, nbRedn, nbRslv, nbRedn2, nbRslv2);
  }

#ifdef analyzeRunRimes
  printf(
      "c LAtime %5.1lf (FLAtime %5.1lf), UPtime %5.1lf, simpTime %5.1lf, "
      "searchTime %5.1lf (loopTime: %5.1lf)\n",
      LAtime, FLAtime, UPtime, simpTime, searchTime, searchLoopTime);
  printf(
      "c lUPtime %5.1lf, analyzeTime %5.1lf, softAnalyzeTime %5.1lf, rednTime "
      "%5.1lf, quasiSoftAnalyzeTime %5.1lf\n",
      lUPtime, analyzeTime, softAnalyzeTime, rednTime, quasiSoftAnalyzeTime);
  printf(
      "c  getAllUIPtime %5.1lf, simpClauseTime %5.1lf, elimTime2 %5.1lf, "
      "bkwdSbsmTime %5.1lf\n",
      getAllUIPtime, simpClauseTime, elimTime2, bkwdSbsmTime);
#endif

#ifdef printBackWardSubsumeData
  float rate1, rate2;
  if (allsbsm == 0) {
    rate1 = 0;
    rate2 = 0;
  } else {
    rate1 = (float)(sbsmTtlg) / (allsbsm);
    rate2 = (float)(sbsmAbsFail) / (allsbsm);
  }
  printf("c allsbsm %" PRIu64 ", sbsmTtlg %" PRIu64
         "(%5.4f), sbsmAbsFail %" PRIu64 "(%5.4f), smeq %" PRIu64
         ", sbsmTime %5.2lfs, s_ticks %" PRIu64 "\n",
         allsbsm, sbsmTtlg, rate1, sbsmAbsFail, rate2, smeq, totalsbsmTime,
         s_ticks);
#endif

  // printf("v ");
  // for (int i = 0; i < nVars(); i++)
  //   if (model[i] == l_True)
  // 	printf("%d ", 2*i);
  //   else if (model[i] == l_False)
  // 	printf("%d ", 2*i+1);
  //   // if (model[i] != l_Undef)
  //   // 	printf("%s%s%d", (i==0)?"":" ", (model[i]==l_True)?"":"-", i+1);
  // printf(" 0\n");

  cancelUntil(0);

  return feasible ? l_True : status;
}

//=================================================================================================
// Writing CNF to DIMACS:
//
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

//=================================================================================================
// Garbage Collection methods:

void Solver::relocClauses(vec<CRef>& cs, ClauseAllocator& to) {
  int i, j;
  for (i = j = 0; i < cs.size(); i++)
    if (ca[cs[i]].mark() != 1) {
      ca.reloc(cs[i], to);
      cs[j++] = cs[i];
    }
  cs.shrink(i - j);
}

lbool Solver::presolveByScip(vec<lbool>& scipOptmodel, int64_t& scipcostUB,
                             int64_t& scipcostLB, int64_t providedUB) {
#ifdef FLAG_USE_SCIP
  // Check if use allow to use SCIP for presolve:
  if (scip_time_limit_ <= 0) return l_Undef;

  // Prepare the variables for SCIP:
  // 'U' unused variable, 'D' decision variable, '+' positive soft literal,
  // '-' negative soft literal.
  vec<char> scip_vars(nVars(), 'U');
  int nb_free_vars = 0;

  // Collect soft literals.
  for (int i = 0; i < allSoftLits.size(); i++) {
    Var v = var(allSoftLits[i]);
    assert(value(v) == l_Undef);
    if (scip_vars[v] == 'U') {
      // l_True or l_False in scip_vars means the sign of this soft literal.
      if (sign(allSoftLits[i])) {
        scip_vars[v] = '-';
      } else {
        scip_vars[v] = '+';
      }
      nb_free_vars++;
    } else {
      assert((sign(allSoftLits[i]) && scip_vars[v] == '-') ||
             (!sign(allSoftLits[i]) && scip_vars[v] == '+'));
    }
  }
  // Collect other decision variables that appear in the clauses.
  for (int i = 0; i < savedClauseLits.size(); i++) {
    Lit p = savedClauseLits[i];
    if (p == lit_Undef) continue;
    Var v = var(p);
    if (scip_vars[v] == 'U') {
      assert(value(v) == l_Undef);
      scip_vars[v] = 'D';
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
    scip_solver.initialize(savedClauseLits, scip_vars, providedUB);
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
        assert(softLits[v] == lit_Undef);
        assigns[v] = l_False;
      }
    }

    // Reconstruct the solution for original problem.
    extendEquivLitValue(0, false);
    extendModel();
    extendEquivLitValue(0, true);

    // Update falseLits according to the new assignment.
    assert(falseLits.size() == 0);
    for (int i = 0; i < allSoftLits.size(); i++) {
      Lit p = allSoftLits[i];
      if (softLits[var(p)] != lit_Undef && value(p) == l_False) {
        falseLits.push(p);
      }
    }

    // Check the solution (enable in static/NDEBUG mode).
    bool checkres = checkSolution_();

    if (checkres == true) {
      // Record the solution and the bounds from SCIP.
      Log(verbosity, Log::Info)
          << "c SCIP presolve returns a feasible solution with cost "
          << falseLits.size() << ", LB " << scip_sol.dual_bound << std::endl;
      if (scip_sol.best_obj_cost == falseLits.size()) {
        scipcostUB = scip_sol.best_obj_cost;
        scipcostLB = scip_sol.dual_bound;
        if (scip_sol.status == ScipSolution::Status::OPTIMAL) {
          assert(scipOptmodel.size() == 0);
          // Copy the checked optimal solution to scipOptmodel.
          printf("c SCIP presolve proves the solution is optimal\n");
          scipOptmodel.growTo(nbOrignalVars, l_Undef);
          for (int i = 0; i < nbOrignalVars; i++) {
            scipOptmodel[i] = value(i);
          }
        }
      } else {
        double rel_diff =
            std::abs((double)scip_sol.best_obj_cost - falseLits.size()) /
            (std::abs((double)scip_sol.best_obj_cost) + 1e-10);
        Log(verbosity, Log::Warning)
            << "c Warning: SCIP best_obj_cost is not equal to the calculated "
               "real cost due to SCIP precision issues."
            << "real_cost=" << falseLits.size()
            << ", SCIP_cost=" << scip_sol.best_obj_cost
            << ", diff=" << rel_diff * 100 << "%" << std::endl;
        scipcostUB = falseLits.size();
        scipcostLB = -1;  // Can not trust the dual bound from SCIP when the
                          // best_obj_cost is not precise.
      }
    }

    // Restore the assignments and objective.
    falseLits.shrink(falseLits.size());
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

void Solver::relocAll(ClauseAllocator& to) {
  if (pcOn) pcFlushConflicts();  // MaxACDC (C12): before any clause is moved
  lkFlush();                     // C13: likewise
  nbGrbgCllct++;
  // All watchers:
  //
  // for (int i = 0; i < watches.size(); i++)
  watches.cleanAll();
  watches_bin.cleanAll();
  for (int v = 0; v < nVars(); v++)
    for (int s = 0; s < 2; s++) {
      int a, b;
      Lit p = mkLit(v, s);
      // printf(" >>> RELOCING: %s%d\n", sign(p)?"-":"", var(p)+1);
      vec<Watcher>& ws = watches[p];
      for (a = b = 0; a < ws.size(); a++)
        if (ca[ws[a].cref].mark() != 1) {
          ca.reloc(ws[a].cref, to);
          ws[b++] = ws[a];
        }
      ws.shrink(a - b);
      vec<Watcher>& ws_bin = watches_bin[p];
      for (a = b = 0; a < ws_bin.size(); a++)
        if (ca[ws_bin[a].cref].mark() != 1) {
          ca.reloc(ws_bin[a].cref, to);
          ws_bin[b++] = ws_bin[a];
        }
      ws_bin.shrink(a - b);
    }

  // All reasons:
  //
  for (int i = 0; i < trail.size(); i++) {
    Var v = var(trail[i]);
    if (reason(v) != CRef_Undef && level(v) == 0)
      vardata[v].reason = CRef_Undef;

    if (reason(v) != CRef_Undef &&
        (ca[reason(v)].reloced() || locked(ca[reason(v)])))
      ca.reloc(vardata[v].reason, to);
  }

  // All learnt:
  //

  relocClauses(learnts_core, to);
  relocClauses(learnts_tier2, to);
  relocClauses(learnts_local, to);
  relocClauses(clauses, to);
  if (useOn) useReloc(to);  // C15, step 1
  if (smpOn) smpReloc(to);  // C15: the sample
  relocClauses(softClauses, to);
  relocClauses(hardSoftClauses, to);
  relocClauses(falseSoftClauses, to);
  relocClauses(hardens, to);
  relocClauses(cardinalityC, to);
  relocClauses(isetClauses, to);
  relocClauses(decSoftClauses, to);
  relocClauses(decSoftClauses2, to);
  relocClauses(redundants, to);

  ca.reloc(bwdsub_tmpunit, to);

  int ii, jj;
  for (ii = 0, jj = 0; ii < clauseMinuslits.size(); ii++)
    if (!removed(clauseMinuslits[ii].cr)) {
      ca.reloc(clauseMinuslits[ii].cr, to);
      clauseMinuslits[jj++] = clauseMinuslits[ii];
    }
  clauseMinuslits.shrink(ii - jj);

  /*
    // All learnt:
    //
    for (int i = 0; i < learnts_core.size(); i++)
        ca.reloc(learnts_core[i], to);
    for (int i = 0; i < learnts_tier2.size(); i++)
        ca.reloc(learnts_tier2[i], to);
    for (int i = 0; i < learnts_local.size(); i++)
        ca.reloc(learnts_local[i], to);

    // All original:
    //
    int i, j;
    for (i = j = 0; i < clauses.size(); i++)
        if (ca[clauses[i]].mark() != 1){
            ca.reloc(clauses[i], to);
            clauses[j++] = clauses[i]; }
    clauses.shrink(i - j);

    for (i = j = 0; i < softClauses.size(); i++)
        if (ca[softClauses[i]].mark() != 1){
            ca.reloc(softClauses[i], to);
            softClauses[j++] = softClauses[i]; }
    softClauses.shrink(i - j);

    for (i = j = 0; i < hardSoftClauses.size(); i++)
        if (ca[hardSoftClauses[i]].mark() != 1){
            ca.reloc(hardSoftClauses[i], to);
            hardSoftClauses[j++] = hardSoftClauses[i]; }
    hardSoftClauses.shrink(i - j);

    for (i = j = 0; i < falseSoftClauses.size(); i++)
        if (ca[falseSoftClauses[i]].mark() != 1){
            ca.reloc(falseSoftClauses[i], to);
            falseSoftClauses[j++] = falseSoftClauses[i]; }
    falseSoftClauses.shrink(i - j);

    for(i=0, j=0; i<hardens.size(); i++)
      if (ca[hardens[i]].mark() != 1){
        ca.reloc(hardens[i], to);
        hardens[j++] = hardens[i];
      }
    hardens.shrink(i - j);

    for(i=0, j=0; i<cardinalityC.size(); i++)
      if (ca[cardinalityC[i]].mark() != 1){
        ca.reloc(cardinalityC[i], to);
        cardinalityC[j++] = cardinalityC[i];
      }
    cardinalityC.shrink(i - j);

    for(i=0, j=0; i<isetClauses.size(); i++)
      if (ca[isetClauses[i]].mark() != 1){
        ca.reloc(isetClauses[i], to);
        isetClauses[j++] = isetClauses[i];
      }
    isetClauses.shrink(i - j);

    ca.reloc(bwdsub_tmpunit, to);
    */

  // printf("c **** garbage collection done ****\n");
}

void Solver::garbageCollect() {
  // Initialize the next region to a size corresponding to the estimated
  // utilization degree. This is not precise but should avoid some unnecessary
  // reallocations for the new region:
  ClauseAllocator to(ca.size() - ca.wasted());
  relocAll(to);
  // if (verbosity >= 2)
  // printf("c |  Garbage collection:   %12d bytes => %12d bytes |\n",
  //        ca.size()*ClauseAllocator::Unit_Size,
  //        to.size()*ClauseAllocator::Unit_Size);
  to.moveTo(ca);
}

//=================================================================================================
// MaxACDC, C04 step 1: counting the constraints of bound conflicts (solver/PLAN.md, part 2).
// Nothing here changes the search.

void Solver::c04Init() {
  // The original soft and hard clauses: satisfied at level 0 dropped, false
  // literals removed. They form the formula F of the design notes' "MaxCDCL's
  // extended formula"; MaxCDCL's soft literals are not yet created.
  std::vector<Lit> lits;
  auto clean = [&](const Clause& c) {
    lits.clear();
    for (int j = 0; j < c.size(); j++) {
      if (value(c[j]) == l_True) return false;
      if (value(c[j]) == l_Undef) lits.push_back(c[j]);
    }
    return !lits.empty();
  };
  for (int i = 0; i < softClauses.size(); i++)
    if (clean(ca[softClauses[i]])) c04Soft.push_back(lits);
  for (int i = 0; i < clauses.size(); i++)
    if (clean(ca[clauses[i]])) c04Hard.push_back(lits);
  c04SoftOcc.assign(2 * nVars(), std::vector<int>());
  c04HardOcc.assign(2 * nVars(), std::vector<int>());
  for (int i = 0; i < (int)c04Soft.size(); i++)
    for (Lit l : c04Soft[i]) c04SoftOcc[toInt(l)].push_back(i);
  for (int i = 0; i < (int)c04Hard.size(); i++)
    for (Lit l : c04Hard[i]) c04HardOcc[toInt(l)].push_back(i);
}

void Solver::c04Observe(Lit p, bool decision, int betaSize) {
  // Called right after the backjump of a bound conflict that refutes beta and
  // p, where the learned clause forces not p. The constraint would be
  //   sum over soft (p v D) of [D = 0] + sum over soft (-p v E) of [E = 1]
  //     <= d(-p) - d1(p) - 1 + (d(p) + 1) * #{hard (-p v R) : R = 0}.
  c04BoundConfl++;
  if (var(p) >= nbOrignalVars) {  // a soft literal of MaxCDCL: no constraint
    c04Aux++;
    return;
  }
  c04Orig++;
  if (decision) c04Decision++;
  c04BetaSum += betaSize;
  int64_t dP = 0, dNP = 0, d1P = 0, sure = 0, open = 0, blocked = 0, blockOpen = 0;
  for (int i : c04SoftOcc[toInt(p)]) {
    const std::vector<Lit>& c = c04Soft[i];
    dP++;
    if (c.size() == 1) {
      d1P++;
      continue;
    }
    bool t = false, u = false;  // a literal of D true, unassigned
    for (Lit l : c)
      if (l != p) {
        if (value(l) == l_True) t = true;
        else if (value(l) == l_Undef) u = true;
      }
    if (!t) (u ? open : sure)++;
  }
  for (int i : c04SoftOcc[toInt(~p)]) {
    const std::vector<Lit>& c = c04Soft[i];
    dNP++;
    if (c.size() == 1) continue;
    bool t = false, u = false;  // a literal of E true, unassigned
    for (Lit l : c)
      if (l != ~p) {
        if (value(l) == l_True) t = true;
        else if (value(l) == l_Undef) u = true;
      }
    if (t) sure++;
    else if (u) open++;
  }
  for (int i : c04HardOcc[toInt(~p)]) {
    bool t = false, u = false;  // a literal of R true, unassigned
    for (Lit l : c04Hard[i])
      if (l != ~p) {
        if (value(l) == l_True) t = true;
        else if (value(l) == l_Undef) u = true;
      }
    if (!t) (u ? blockOpen : blocked)++;
  }
  int64_t bound = dNP - d1P - 1 + (dP + 1) * blocked;
  c04TermsSum += sure + open;
  if (sure > bound)
    c04Violated++;  // the branch would be pruned at once
  else if (sure == bound && open > 0 && blockOpen == 0) {
    c04Tight++;  // every open term would be forced to 0
    c04Forced += open;
  } else {
    c04Loose++;
    c04SlackSum += bound - sure;
    if (bound - sure < open || blockOpen > 0) c04CouldLater++;
  }
}

void Solver::c04Print() {
  printf("c acdc-count {\"conflicts\": %" PRIu64 ", \"bound_conflicts\": %" PRIu64 ", \"aux\": %" PRIu64
         ", \"original\": %" PRIu64 ", \"decision\": %" PRIu64 ", \"beta_sum\": %" PRIu64
         ", \"violated\": %" PRIu64 ", \"tight\": %" PRIu64 ", \"forced\": %" PRIu64
         ", \"loose\": %" PRIu64 ", \"slack_sum\": %" PRIu64 ", \"could_later\": %" PRIu64
         ", \"terms_sum\": %" PRIu64 ", \"soft_clauses\": %zu, \"hard_clauses\": %zu}\n",
         conflicts, c04BoundConfl, c04Aux, c04Orig, c04Decision, c04BetaSum, c04Violated,
         c04Tight, c04Forced, c04Loose, c04SlackSum, c04CouldLater, c04TermsSum,
         c04Soft.size(), c04Hard.size());
  fflush(stdout);
}

//=================================================================================================
// MaxACDC, C04 step 2, first version: the constraints of the fixed orientation
// (solver/PLAN.md, part 2, "The default: fixed orientation").

// C14, way (a): a ceiling on the clauses that -acdc-clauses writes in all,
// so that a large N cannot fill the memory; a constraint that would pass it
// keeps the check.
#define PC_FAMILY_CEILING 3000000ULL

void Solver::pcInit() {
  // For each variable v, the paper's preferred literal l_v, by the sign of the
  // effective gap g_v = d2(v) - d2(-v) + 2 (d1(v) - d1(-v)), and the constraint
  //   C(l_v):  sum over soft (l_v v u) of -u + sum over soft (-l_v v w) of w
  //              <= d(-l_v) - d1(l_v) - 1,
  // with equal terms merged into weights and complementary terms cancelled:
  // u + -u always counts 1, so it lowers the bound by 1. A variable gets no
  // constraint if it occurs in a hard clause or in a soft clause of more than
  // two literals: then no flip is blocked and every term is a literal. Called
  // before MaxCDCL adds its soft literals, so clauses holds the hard clauses
  // of the input.
  //   The clauses are first reduced by the level-0 literals: a satisfied
  // clause drops out, false and repeated literals are removed, and a
  // tautology drops out. MaxCDCL keeps some clauses only partly reduced at
  // this point, so without this the formula behind the gaps and terms would
  // depend on the order in which it read the clauses (found in C04, step 3).
  int n = nVars();
  pcPref.assign(n, lit_Undef);
  pcBound.assign(n, 0);
  pcTerms.assign(n, std::vector<std::pair<Lit, int>>());
  pcOcc.assign(2 * n, std::vector<Var>());
  std::vector<char> skip(n, 0);
  std::vector<int> d1(2 * n, 0), d2(2 * n, 0);
  std::vector<std::vector<Lit>> nb(2 * n);  // literal -> the other literals of its binary soft clauses
  std::vector<Lit> lits;
  auto reduce = [&](Clause& c) {  // false if the clause drops out
    lits.clear();
    for (int j = 0; j < c.size(); j++) {
      if (value(c[j]) == l_True) return false;
      if (value(c[j]) == l_Undef) lits.push_back(c[j]);
    }
    std::sort(lits.begin(), lits.end());
    lits.erase(std::unique(lits.begin(), lits.end()), lits.end());
    for (size_t j = 1; j < lits.size(); j++)
      if (lits[j] == ~lits[j - 1]) return false;  // sorted: x and -x are neighbors
    return true;
  };
  for (int i = 0; i < clauses.size(); i++)
    if (reduce(ca[clauses[i]]))
      for (Lit l : lits) skip[var(l)] = 1;
  for (int i = 0; i < softClauses.size(); i++) {
    if (!reduce(ca[softClauses[i]])) continue;
    if (lits.size() == 1)
      d1[toInt(lits[0])]++;
    else if (lits.size() == 2) {
      d2[toInt(lits[0])]++;
      d2[toInt(lits[1])]++;
      nb[toInt(lits[0])].push_back(lits[1]);
      nb[toInt(lits[1])].push_back(lits[0]);
    } else
      for (Lit l : lits)
        if (!skip[var(l)]) skip[var(l)] = 3;
  }
  // A variable already assigned at level 0 is skipped too: MaxCDCL may have
  // removed, as satisfied, a hard clause that blocks its flip. This runs in
  // initialization(), before solve_() records its beginning, so these values
  // stay for the whole run.
  for (Var v = 0; v < n; v++)
    if (!skip[v] && value(v) != l_Undef) skip[v] = 2;
  // With -acdc-dump, every variable's constraint, or why it has none, is
  // printed (C04, step 3: tools/analysis/c04_recompute.py recomputes them).
  auto dimacs = [](Lit l) { return (var(l) + 1) * (sign(l) ? -1 : 1); };
  if (pcDump) {
    printf("c acdc-dump level0");
    for (Var v = 0; v < n; v++)
      if (value(v) != l_Undef) printf(" %d", value(v) == l_True ? v + 1 : -(v + 1));
    printf(" 0\n");
    // Variables MaxCDCL has already eliminated or substituted; their hard
    // clauses are gone, replaced by resolvents.
    printf("c acdc-dump gone");
    for (Var v = 0; v < n; v++)
      if (pcGone(v)) printf(" %d", v + 1);
    printf(" 0\n");
  }
  std::vector<int> w(2 * n, 0);  // the weights of the terms of one constraint
  std::vector<int> touched;
  std::vector<std::pair<Lit, int>> terms;
  std::vector<Lit> units;  // C16, step 6: the constraints with a negative bound
  for (Var v = 0; v < n; v++) {
    if (skip[v]) {
      (skip[v] == 2 ? pcSkipFixed : pcSkipHard)++;
      if (pcDump)
        printf("c acdc-dump var %d %s\n", v + 1,
               skip[v] == 1 ? "hard" : skip[v] == 3 ? "long" : "fixed");
      continue;
    }
    Lit x = mkLit(v);
    int g = d2[toInt(x)] - d2[toInt(~x)] + 2 * (d1[toInt(x)] - d1[toInt(~x)]);
    Lit pref = g >= 0 ? x : ~x;
    int bound = d1[toInt(~pref)] + d2[toInt(~pref)] - d1[toInt(pref)] - 1;
    touched.clear();
    for (Lit u : nb[toInt(pref)])
      if (w[toInt(~u)]++ == 0) touched.push_back(toInt(~u));
    for (Lit u : nb[toInt(~pref)])
      if (w[toInt(u)]++ == 0) touched.push_back(toInt(u));
    for (int t : touched) {
      int m = std::min(w[t], w[t ^ 1]);
      w[t] -= m;
      w[t ^ 1] -= m;
      bound -= m;
    }
    terms.clear();
    int total = 0;
    for (int t : touched) {
      if (w[t] > 0) terms.push_back(std::make_pair(toLit(t), w[t]));
      total += w[t];
      w[t] = 0;
    }
    const char* status = bound < 0 ? "negative" : total <= bound ? "never" : "constraint";
    if (pcDump) {
      printf("c acdc-dump var %d %s pref %d bound %d terms", v + 1, status, dimacs(pref), bound);
      for (size_t i = 0; i < terms.size(); i++)
        printf(" %d:%d", dimacs(terms[i].first), terms[i].second);
      printf(" 0\n");
    }
    if (bound < 0) {  // l_v = 0 is never allowed: the unit l_v, put at level 0 after the loop (C16, step 6)
      pcSkipNeg++;
      units.push_back(pref);
      continue;
    }
    if (total <= bound) {  // it can never force a literal or be violated
      pcSkipNever++;
      continue;
    }
    pcConstraints++;
    // C14, way (a): a small family is written as permanent clauses, and the
    // check never sees this constraint (no entry in pcPref and pcOcc).
    if (pcClausesMax > 0 && pcFamilyClauses < PC_FAMILY_CEILING &&
        pcWriteFamily(pref, bound, terms,
                      std::min<uint64_t>((uint64_t)pcClausesMax, PC_FAMILY_CEILING - pcFamilyClauses))) {
      pcAsClauses++;
      continue;
    }
    pcPref[v] = pref;
    pcBound[v] = bound;
    for (size_t i = 0; i < terms.size(); i++)
      pcOcc[toInt(terms[i].first)].push_back(v);
    pcTerms[v] = terms;
  }
  // C16, step 6: the units, at level 0, as MaxCDCL puts a learned unit. Their variables are in no hard
  // clause and unassigned (pcSkipHard, pcSkipFixed), and addHardClausesForSoftClauses encodes the soft
  // clauses after pcInit, on the formula that these literals reduce, as for MaxCDCL's own level-0
  // literals. They lie below the point to which the reset after a failed bound try returns (beginning,
  // in solve_), so they stay: they hold in every try (Lemma 3.1 of the design notes).
  // A variable that MaxCDCL's preprocessing has eliminated by resolution gets no unit: the variables of
  // soft clauses are frozen there (setFrozenVars), so it has no soft clause, which alone makes its bound
  // -1, and its hard clauses are gone, so the flip argument does not hold for it (units_gone; the gate
  // found it, 12 Nov). A variable replaced by an equivalent literal gives the unit of that literal.
  for (size_t i = 0; i < units.size(); i++) {
    Lit u = units[i];
    if (isEliminated(var(u))) {
      if (rpr[toInt(u)] == lit_Undef || isEliminated(var(getRpr(u)))) {
        pcUnitsGone++;
        continue;
      }
      u = getRpr(u);
    }
    if (value(u) == l_True) continue;
    if (value(u) == l_False) {  // cannot happen: the optimal assignment of Lemma 3.1 satisfies the unit
      pcUnitsConflict++;
      assert(false && "C16 step 6: a unit of pcInit is false at level 0");
      continue;
    }
    uncheckedEnqueue(u);
    pcUnitsInit++;
  }
  // They are propagated at once, as simplifyOriginalClauses propagates the units it finds: the family
  // clauses of -acdc-clauses are attached already, and the vivification that follows assumes that no
  // watched literal is false at level 0 (the gate found it, 12 Nov). The optimal assignment of Lemma 3.1
  // satisfies the units, the families and the hard clauses, so there is no conflict. The soft conflict
  // that propagate() can report here is MaxCDCL's test of the bound, UB, which still holds the parser's
  // total weight: it fires when there is no soft clause (UB = 0), means nothing before the soft literals
  // exist, and is cleared (the gate found it, 12 Nov).
  if (pcUnitsInit > 0) {
    CRef confl = propagate();
    assert(confl == CRef_Undef);
    (void)confl;
    softConflictFlag = false;
  }
  if (smpOn) smpInit();  // C15: the sample
  if (pcRename) {  // C16: the masters; the arrays hold the working copy, which equals them at the start
    pcPref0 = pcPref;
    pcBound0 = pcBound;
    pcTerms0 = pcTerms;
    pcBuildAct();
  }
  if (pcLookahead) lkInit();  // C13, step 1
  if (pcDump) fflush(stdout);
}

// C13, step 1 (11 Nov): the data of the lookahead's running counts, built from
// the constraints that pcInit registered (a constraint written as clauses, or
// one that never acts, has no entry in pcPref). lkBegin and lkPropagateLit read
// it (Solver.h). The data is checked against the lists that the check uses.
void Solver::lkInit() {
  int n = (int)pcPref.size();
  // C16: with -acdc-rename-map a term can be a literal of a variable beyond those of F (a soft literal).
  const int nl = pcRename ? 2 * nVars() : 2 * n;
  lkStart.assign(nl + 1, 0);
  lkThr.assign(n, 0);
  lkCnt.assign(n, 0);
  lkBase.assign(n, 0);
  lkConstraints = 0;
  lkCons.clear();
  lkActive = false;
  for (int c = 0; c < n; c++) {
    if (pcPref[c] == lit_Undef) continue;
    lkConstraints++;
    lkCons.push_back(c);
    int maxw = 0;
    for (size_t i = 0; i < pcTerms[c].size(); i++) {
      lkStart[toInt(pcTerms[c][i].first) + 1]++;
      if (pcTerms[c][i].second > maxw) maxw = pcTerms[c][i].second;
    }
    lkThr[c] = pcBound[c] - maxw;
  }
  for (int l = 0; l < nl; l++) lkStart[l + 1] += lkStart[l];
  lkEntries.assign(lkStart[nl], LkEntry{0, 0});
  std::vector<int> next(lkStart.begin(), lkStart.end() - 1);
  for (int c = 0; c < n; c++) {
    if (pcPref[c] == lit_Undef) continue;
    for (size_t i = 0; i < pcTerms[c].size(); i++) {
      int at = next[toInt(pcTerms[c][i].first)]++;
      lkEntries[at].c = c;
      lkEntries[at].w = pcTerms[c][i].second;
    }
  }
  // The data must agree with pcOcc and pcTerms: the same constraints in the
  // same order for each literal, the same weights, and the thresholds.
  bool ok = (int)lkEntries.size() == lkStart[nl];
  for (int l = 0; l < nl && ok; l++) {
    ok = lkStart[l + 1] - lkStart[l] == (int)pcOcc[l].size();
    for (int k = lkStart[l]; ok && k < lkStart[l + 1]; k++) {
      int c = lkEntries[k].c, w = 0;
      ok = c == (int)pcOcc[l][k - lkStart[l]];
      for (size_t i = 0; ok && i < pcTerms[c].size(); i++)
        if (toInt(pcTerms[c][i].first) == l) w = pcTerms[c][i].second;
      ok = ok && w > 0 && w == lkEntries[k].w;
    }
  }
  for (int c = 0; c < n && ok; c++) {
    if (pcPref[c] == lit_Undef) continue;
    int maxw = 0;
    for (size_t i = 0; i < pcTerms[c].size(); i++) maxw = std::max(maxw, pcTerms[c][i].second);
    ok = lkThr[c] == pcBound[c] - maxw;
  }
  if (!ok) {
    fprintf(stderr, "c acdc-lookahead: the data does not agree with the constraints\n");
    exit(1);
  }
  lkActive = true;
}

// C13, step 2 (11 Nov): the lookahead mode; see Solver.h, solver/PLAN.md (C13)
// and Lemma L in notes/practical_design_notes.md. A count far below every
// threshold marks a constraint that cannot act in a call.
static const int LK_DEAD = -(1 << 28);

void Solver::lkBegin() {
  if (!lkActive) return;
  lkInCall = true;
  lkCalls++;
  lkUsed = lkBinMine = lkCallUsed = false;
  lkConsSum += lkCons.size();  // C16: the state of the constraints at the calls, by reason
  for (size_t k = 0; k < lkCons.size(); k++) {
    int c = lkCons[k];
    const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
    bool dead = false;
    if (value(pcPref[c]) == l_True) {
      dead = true;
      lkSatSum++;
    } else if (pcGone(var(pcPref[c]))) {
      dead = true;
      lkOwnGoneSum++;
    }
    int sum = 0;
    for (size_t i = 0; i < terms.size() && !dead; i++) {
      if (pcGone(var(terms[i].first))) {
        dead = true;
        lkTermGoneSum++;
      } else if (value(terms[i].first) == l_True)
        sum += terms[i].second;
    }
    if (!dead) lkLiveSum++;
    lkBase[c] = dead ? LK_DEAD : sum;
  }
  lkCnt = lkBase;
  if (pcTraceOn) traceCall();  // C13, step 7a
}

void Solver::lkEnd() {
  if (!lkActive) return;
  lkReset();
  lkInCall = false;
  // The counters of step 3 hold at every end of a call.
  assert(lkExplained + lkBinary == lkForced + lkConflicts);
  assert(lkContrasUsed <= lkContras && lkUbCutsUsed <= lkUbCuts && lkUbCuts <= lkCalls);
  assert(lkUbCuts == nbLKsuccess);
}

void Solver::lkReset() {
  // The trail has been cut back to trailRecord, so the counts are those of the
  // start of the call; and the analysis that read the temporary clauses of the
  // call is over, so they can go.
  lkCnt = lkBase;
  lkFlush();
  for (size_t i = 0; i < lkReasons.size(); i++) {
    Var v = lkReasons[i].first;
    CRef cr = lkReasons[i].second;
    // Not expected: the literal is still set, with this clause as its reason.
    // The clause is left, so that none is freed that is still used. A variable
    // that has been set again, by a unit that the lookahead learned, has
    // another reason now, and the clause can go.
    if (value(v) != l_Undef && vardata[v].reason == cr) {
      lkLeaked++;
      assert(false);
      continue;
    }
    pcFreeClause(cr);
    if (vardata[v].reason == cr) vardata[v].reason = CRef_Undef;
  }
  lkReasons.clear();
}

void Solver::lkFlush() {
  // The conflict clauses of the call, which no variable refers to. Called by
  // lkReset, and before every garbage collection.
  for (int i = 0; i < lkConfl.size(); i++) pcFreeClause(lkConfl[i]);
  lkConfl.clear();
}

void Solver::lkContradiction() {
  // A contradiction of the first phase has been traced back: it used a
  // constraint if the trace-back read an explanation of the mode (lkSee).
  if (!lkActive) return;
  lkContras++;
  if (lkUsed) {
    lkContrasUsed++;
    lkCallUsed = true;
    // Only an explanation of the call can have been read.
    assert(lkReasons.size() > 0 || lkConfl.size() > 0 || lkBinMine);
  }
  lkUsed = lkBinMine = false;
}

void Solver::lkUbCut() {
  // A call ended in a UB-cut: the upper bound at the node is not above the incumbent.
  if (!lkActive) return;
  lkUbCuts++;
  if (lkCallUsed) lkUbCutsUsed++;
}

bool Solver::lkPremiseExists(Var c, Lit pref, bool prefSet) {
  // C16: c is the number of the constraint, not the variable of its preferred literal, which with
  // -acdc-rename-map can be a variable of another number (a soft literal, say).
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  if (prefSet && level(var(pref)) > decisionLevel()) return true;
  for (size_t k = 0; k < lkChosen.size(); k++)
    if (level(var(terms[lkChosen[k]].first)) > decisionLevel()) return true;
  return false;
}

bool Solver::lkInCallPremise(Var c, Lit pref, bool prefSet) {
  // An inference of the lookahead needs a premise that belongs to the lookahead:
  // a literal assigned after the node began. Without one, it is a consequence of
  // the node alone, which the main search would have drawn, and the analysis of
  // the lookahead, which traces every conflict back to the literals it assumed,
  // does not expect it. Skipping it is sound.
  if (lkPremiseExists(c, pref, prefSet)) return true;
  lkSkipped++;
  return false;
}

// C13, step 4 (11 Nov): the checks of Lemma L's conditions; see Solver.h.
void Solver::lkRequire(bool ok, const char* what) {
  if (ok) return;
  printf("c LKCHECK FAILED: %s (call %llu, decision level %d)\n", what, (unsigned long long)lkCalls, decisionLevel());
  fflush(stdout);
  abort();
}

void Solver::lkCheckCounts(Lit p) {
  // The running counts are those of the true terms that were facts of the node, and of the
  // literals of the call taken off the trail so far, before p, which is being taken off now.
  lkCheckedCounts++;
  const int idx = trailIndex(var(p));
  for (size_t k = 0; k < lkCons.size(); k++) {
    int c = lkCons[k];
    if (lkBase[c] == LK_DEAD) continue;
    const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
    int fresh = 0;
    for (size_t i = 0; i < terms.size(); i++) {
      if (value(terms[i].first) != l_True) continue;
      Var tv = var(terms[i].first);
      // A fact of the node is in the count from the start, a literal of the call once it has been taken off the
      // trail. The trail index of a fact of the node is not always up to date, so the level decides for those.
      if (level(tv) <= decisionLevel() || trailIndex(tv) < idx) fresh += terms[i].second;
    }
    lkRequire(lkCnt[c] == fresh, "a running count differs from a count made again");
  }
}

void Solver::lkCheckExplanation(Var c, int kind, Lit implied, int need) {
  // The conditions of Lemma L for the explanation in lkChosen. kind 1: K1, a term
  // is forced false (implied is its negation); 2: K2, a conflict; 3: K3, the
  // preferred literal is forced.
  lkCheckedExpl++;
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  Lit pref = pcPref[c];
  lkRequire(!pcGone(var(pref)), "the constraint of a variable that is gone is used");
  // An original variable can be a soft literal itself (a unit soft clause), so auxiVar() does not tell a dummy
  // variable p_c from one of F; the dummy variables are those made after the original ones.
  // C16, Lemma L': with -acdc-rename-map the literals of a working constraint are literals of live, static
  // variables, which can be soft literals or p_c, and the working copy is a fresh translation of its master.
  if (pcRename)
    lkRequire(!dynVar(var(pref)), "the preferred literal is a dynamic variable");
  else
    lkRequire(var(pref) < nbOrignalVars, "the preferred literal is not a literal of F");
  for (size_t i = 0; i < terms.size(); i++) {
    Var tv = var(terms[i].first);
    lkRequire(!pcGone(tv), "a term is a variable that is gone");
    if (pcRename)
      lkRequire(!dynVar(tv), "a term is a dynamic variable");
    else
      lkRequire(tv < nbOrignalVars, "a term is not a literal of F");
  }
  if (pcRename) {
    Lit fp = lit_Undef;
    int fb = 0, fl = 0;
    std::vector<std::pair<Lit, int>> ft;
    int why = pcBuildOne(c, fp, fb, ft, fl);
    lkRequire(why == 0 && fp == pref && fb == pcBound[c] && ft == terms,
              "the working copy differs from a fresh translation of its master");
  }
  int sum = 0;
  for (size_t k = 0; k < lkChosen.size(); k++) {
    for (size_t j = 0; j < k; j++) lkRequire(lkChosen[j] != lkChosen[k], "a term is chosen twice");
    lkRequire(value(terms[lkChosen[k]].first) == l_True, "a term of the explanation is not true");
    sum += terms[lkChosen[k]].second;
  }
  lkRequire(sum > need, "the explanation does not exceed the bound");
  for (size_t k = 0; k < lkChosen.size(); k++)
    lkRequire(sum - terms[lkChosen[k]].second <= need, "the explanation is not minimal");
  if (kind == 3) {
    lkRequire(value(pref) == l_Undef, "K3 on a preferred literal that is set");
  } else {
    lkRequire(value(pref) == l_False, "K1 or K2 on a preferred literal that is not false");
    if (kind == 1) lkRequire(value(implied) == l_Undef, "K1 forces a literal that is set");
  }
  if (kind == 2 && lkChosen.size() == 1)
    lkRequire(level(var(pref)) > decisionLevel() && level(var(terms[lkChosen[0]].first)) > decisionLevel(),
              "a conflict of two literals that has a fact of the node");
  else
    lkRequire(lkPremiseExists(c, pref, kind != 3), "an inference without a premise from the call");
}

void Solver::lkCheckFixpoint() {
  // At the end of a propagation with no conflict, no rule applies, except those
  // that the premise rule leaves out (and a conflict of two literals with a fact
  // of the node). This also checks the thresholds that decide when a rule is tried.
  lkCheckedFix++;
  for (size_t k = 0; k < lkCons.size(); k++) {
    int c = lkCons[k];
    if (lkBase[c] == LK_DEAD) continue;
    Lit pref = pcPref[c];
    lbool pv = value(pref);
    if (pv == l_True) continue;
    const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
    int bound = pcBound[c], W = 0;
    for (size_t i = 0; i < terms.size(); i++)
      if (value(terms[i].first) == l_True) W += terms[i].second;
    if (W > bound) {  // K3 (the preferred literal is open) or K2 (it is false)
      lkCollect(c);
      lkChoose(c, bound);
      if (pv == l_False && lkChosen.size() == 1) {
        Lit a = pref, b = ~terms[lkChosen[0]].first;
        lkRequire(level(var(a)) <= decisionLevel() || level(var(b)) <= decisionLevel(), "K2 applies at the fixpoint");
      } else {
        lkRequire(!lkPremiseExists(c, pref, pv == l_False), pv == l_False ? "K2 applies at the fixpoint" : "K3 applies at the fixpoint");
      }
    } else if (pv == l_False) {  // K1
      int slack = bound - W;
      bool collected = false;
      for (size_t i = 0; i < terms.size(); i++) {
        if (terms[i].second <= slack || value(terms[i].first) != l_Undef) continue;
        if (!collected) lkCollect(c);
        collected = true;
        lkChoose(c, bound - terms[i].second);
        lkRequire(!lkPremiseExists(c, pref, true), "K1 applies at the fixpoint");
      }
    }
  }
}

CRef Solver::lkAlloc() {
  lkExplained++;
  CRef cr = ca.alloc(lkLits, false);
  ca[cr].setLastPoint(0);  // tagged as a temporary clause of the fork (pcTemp)
  return cr;
}

void Solver::lkEnqueue(Lit lit, CRef cr, bool further) {
  // As propagateForLK does for a literal that a clause forces.
  if (!uncheckedEnqueueForLK(lit, cr)) {  // a soft clause is falsified
    if (decisionLevel() > 0 || further) qhead = trail.size();
    if (falseVar == var_Undef) falseVar = var(lit);
  }
}

void Solver::lkCollect(Var c) {
  // The true terms of c, the earliest on the trail first.
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  lkSel.clear();
  for (size_t i = 0; i < terms.size(); i++)
    if (value(terms[i].first) == l_True)
      lkSel.push_back(std::make_pair(trailIndex(var(terms[i].first)), (int)i));
  std::sort(lkSel.begin(), lkSel.end());
}

void Solver::lkChoose(Var c, int need) {
  // lkChosen: a minimal set of the true terms of c whose weight exceeds need.
  // Terms are taken earliest first until the weight exceeds need, and then the
  // latest ones that are not needed are dropped, so that no term is left that
  // could go.
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  lkChosen.clear();
  int sum = 0;
  for (size_t k = 0; k < lkSel.size() && sum <= need; k++) {
    lkChosen.push_back(lkSel[k].second);
    sum += terms[lkSel[k].second].second;
  }
  for (int k = (int)lkChosen.size() - 1; k >= 0; k--) {
    int w = terms[lkChosen[k]].second;
    if (sum - w > need) {
      sum -= w;
      lkChosen.erase(lkChosen.begin() + k);
    }
  }
  assert(sum > need);
}

CRef Solver::lkAct(Var c, bool further) {
  // The rules of Lemma L on the constraint of c, under the lookahead's
  // assignment: K1, a term that no longer fits is forced false; K2, a conflict;
  // K3, the preferred literal is forced. The weights are counted again from the
  // assignment, so a wrong count can only miss or repeat a try.
  lkChecks++;
  Lit pref = pcPref[c];
  lbool pv = value(pref);
  if (pv == l_True) return CRef_Undef;
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  int bound = pcBound[c], W = 0, maxOpen = 0;
  for (size_t i = 0; i < terms.size(); i++) {
    lbool val = value(terms[i].first);
    if (val == l_True)
      W += terms[i].second;
    else if (val == l_Undef && terms[i].second > maxOpen)
      maxOpen = terms[i].second;
  }
  if (W <= bound && (pv == l_Undef || bound - W >= maxOpen)) return CRef_Undef;
  lkActs++;
  lkCollect(c);
  if (pv == l_Undef) {  // K3
    lkChoose(c, bound);
    if (!lkInCallPremise(c, pref, false)) return CRef_Undef;
    if (lkCheck) lkCheckExplanation(c, 3, pref, bound);
    lkLits.clear();
    lkLits.push(pref);
    for (size_t k = 0; k < lkChosen.size(); k++) lkLits.push(~terms[lkChosen[k]].first);
    CRef cr = lkAlloc();
    lkReasons.push_back(std::make_pair(var(pref), cr));
    lkForced++;
    lkEnqueue(pref, cr, further);
    return CRef_Undef;
  }
  if (W > bound) {  // K2
    lkChoose(c, bound);
    if (lkChosen.size() == 1) {
      // A conflict of two literals is a binary conflict for the analysis, which
      // wants both literals to belong to the lookahead and reads no clause. If
      // one is a fact of the node, the conflict is skipped: that is sound, and
      // it cannot happen where the main check works in both directions.
      Lit a = pref, b = ~terms[lkChosen[0]].first;
      if (level(var(a)) <= decisionLevel() || level(var(b)) <= decisionLevel()) return CRef_Undef;
      if (lkCheck) lkCheckExplanation(c, 2, pref, bound);
      binConfl[0] = a;
      binConfl[1] = b;
      binConflCRef = CRef_Undef;
      lkConflicts++;
      lkBinary++;
      lkBinMine = true;  // the trace-back reads no clause for it
      return CRef_Bin;
    }
    if (!lkInCallPremise(c, pref, true)) return CRef_Undef;
    if (lkCheck) lkCheckExplanation(c, 2, pref, bound);
    lkLits.clear();
    lkLits.push(pref);
    for (size_t k = 0; k < lkChosen.size(); k++) lkLits.push(~terms[lkChosen[k]].first);
    CRef cr = lkAlloc();
    lkConfl.push(cr);
    lkConflicts++;
    return cr;
  }
  int slack = bound - W;  // K1
  for (size_t i = 0; i < terms.size(); i++) {
    Lit t = terms[i].first;
    int w = terms[i].second;
    if (w <= slack || value(t) != l_Undef) continue;
    lkChoose(c, bound - w);
    if (!lkInCallPremise(c, pref, true)) continue;
    if (lkCheck) lkCheckExplanation(c, 1, ~t, bound - w);
    lkLits.clear();
    lkLits.push(~t);
    lkLits.push(pref);
    for (size_t k = 0; k < lkChosen.size(); k++) lkLits.push(~terms[lkChosen[k]].first);
    CRef cr = lkAlloc();
    lkReasons.push_back(std::make_pair(var(t), cr));
    lkForced++;
    lkEnqueue(~t, cr, further);
    if (falseVar != var_Undef && (decisionLevel() > 0 || further)) break;
  }
  return CRef_Undef;
}

CRef Solver::lkPropagateLit(Lit p, bool further) {
  // p has just been taken off the trail by propagateForLK. Add its weight to
  // the counts of the constraints it is a term of, and try those whose count
  // has passed its threshold; and try the constraint whose preferred literal
  // p has just made false.
  if (lkCheck && ++lkCheckTick % lkCheck == 0) lkCheckCounts(p);  // C13, step 4
  int l = toInt(p);
  if (l + 1 < (int)lkStart.size()) {
    const int k0 = lkStart[l], k1 = lkStart[l + 1];
    int k = k0;
    for (; k < k1; k++) {
      int c = lkEntries[k].c;
      int cnt = (lkCnt[c] += lkEntries[k].w);
      if (cnt <= lkThr[c]) continue;
      lbool pv = value(pcPref[c]);
      if (pv == l_True || (pv == l_Undef && cnt <= pcBound[c])) continue;
      CRef cr = lkAct(c, further);
      if (cr != CRef_Undef) {
        lkUpdates += k - k0 + 1;
        return cr;
      }
      if (falseVar != var_Undef && (decisionLevel() > 0 || further)) {
        lkUpdates += k - k0 + 1;
        return CRef_Undef;
      }
    }
    lkUpdates += k1 - k0;
  }
  if (pcRename) {  // C16: the constraints that p activates, found by the literal
    if (toInt(p) < (int)pcAct.size()) {
      const std::vector<Var>& act = pcAct[toInt(p)];
      for (size_t i = 0; i < act.size(); i++) {
        Var c = act[i];
        if (lkCnt[c] <= lkThr[c]) continue;
        CRef cr = lkAct(c, further);
        if (cr != CRef_Undef) return cr;
        if (falseVar != var_Undef && (decisionLevel() > 0 || further)) return CRef_Undef;
      }
    }
    return CRef_Undef;
  }
  Var v = var(p);
  if (v < (Var)pcPref.size() && pcPref[v] == ~p && lkCnt[v] > lkThr[v]) return lkAct(v, further);
  return CRef_Undef;
}

bool Solver::pcGone(Var v) {
  // Eliminated or substituted by MaxCDCL's simplification: the search does not
  // assign such a variable, so a constraint that mentions it is skipped.
  // C16: with -acdc-rename-map no constraint of the working copy mentions such a
  // variable, so this is a guard (pcGoneOwn and pcGoneTerm count its hits), and
  // an equivalence that is recorded but not yet used to replace the variable is
  // no loss: the search never reads the table (Lemma L').
  if (pcRename) return isEliminated(v);
  return isEliminated(v) || rpr[toInt(mkLit(v))] != lit_Undef;
}

// C16 (12 Nov), -acdc-rename-map; see Solver.h and Lemma L' in
// notes/practical_design_notes.md. The literal that stands for t now: t itself
// while its variable is live (an equivalence that is recorded but not yet used to
// replace the variable changes nothing: the search never reads rpr), else its
// representative. False if there is none: the variable was eliminated by
// resolution, or the representative is gone or a dynamic variable.
bool Solver::pcTranslate(Lit t, Lit& r) {
  if (!isEliminated(var(t))) {
    r = t;
    return true;
  }
  if (rpr[toInt(t)] == lit_Undef) return false;
  Lit s = getRpr(t);
  if (isEliminated(var(s)) || dynVar(var(s))) return false;
  r = s;
  return true;
}

// The working constraint of the master c: 0 if there is one (pref, bound and terms
// are set), else 1 (the variable of l_v is gone), 2 (the bound is negative: the
// constraint says that l_v is true) or 3 (it can never act). leftOut counts the
// terms left out because their variable is gone. The steps are those of Lemma L':
// terms that become one literal merge, complementary terms cancel and lower the
// bound (as in pcInit), a term equal to l_v is dropped, a term equal to its
// negation is dropped and lowers the bound. The terms keep the order of the
// master (the first appearance of each literal), so that a constraint without
// any change is its master.
int Solver::pcBuildOne(Var c, Lit& pref, int& bound, std::vector<std::pair<Lit, int>>& terms, int& leftOut) {
  leftOut = 0;
  if (!pcTranslate(pcPref0[c], pref)) return 1;
  bound = pcBound0[c];
  if ((int)pcW.size() < 2 * nVars()) pcW.resize(2 * nVars(), 0);
  pcTouched.clear();
  const std::vector<std::pair<Lit, int>>& master = pcTerms0[c];
  for (size_t i = 0; i < master.size(); i++) {
    Lit r;
    if (!pcTranslate(master[i].first, r)) {
      leftOut++;
      continue;
    }
    int l = toInt(r);
    if (pcW[l] == 0) pcTouched.push_back(l);
    pcW[l] += master[i].second;
  }
  for (size_t i = 0; i < pcTouched.size(); i++) {
    int l = pcTouched[i];
    int m = std::min(pcW[l], pcW[l ^ 1]);
    pcW[l] -= m;
    pcW[l ^ 1] -= m;
    bound -= m;
  }
  const int lp = toInt(pref);
  pcW[lp] = 0;
  bound -= pcW[lp ^ 1];
  pcW[lp ^ 1] = 0;
  terms.clear();
  int total = 0;
  for (size_t i = 0; i < pcTouched.size(); i++) {
    int l = pcTouched[i];
    if (pcW[l] > 0) {
      terms.push_back(std::make_pair(toLit(l), pcW[l]));
      total += pcW[l];
    }
    pcW[l] = 0;
  }
  if (bound < 0) return 2;
  if (total <= bound) return 3;
  return 0;
}

// pcAct[p]: the constraints whose preferred literal is ~p, which p makes false.
void Solver::pcBuildAct() {
  int nl = 2 * nVars();
  if ((int)pcAct.size() < nl) pcAct.resize(nl);
  for (size_t l = 0; l < pcAct.size(); l++) pcAct[l].clear();
  for (Var c = 0; c < (Var)pcPref.size(); c++)
    if (pcPref[c] != lit_Undef) pcAct[toInt(~pcPref[c])].push_back(c);
}

// The working copy of the constraints, from the masters, through the table; and
// the lists and the data of the lookahead that are built from it. Level 0, and
// not inside a call of the lookahead.
void Solver::pcRebuild(PcEvent& e) {
  double t0 = cpuTime();
  pcNewUnits.clear();
  int nC = (int)pcPref0.size();
  Lit pref = lit_Undef;
  int bound = 0, leftOut = 0;
  std::vector<std::pair<Lit, int>> terms;
  for (Var c = 0; c < nC; c++) {
    if (pcPref0[c] == lit_Undef) continue;
    int why = pcBuildOne(c, pref, bound, terms, leftOut);
    pcRebuildTerms += pcTerms0[c].size();
    e.termsOut += leftOut;
    if (why == 0) {
      if (pref != pcPref0[c] || bound != pcBound0[c] || terms != pcTerms0[c]) e.renamed++;
      pcPref[c] = pref;
      pcBound[c] = bound;
      pcTerms[c] = terms;
      e.liveNew++;
    } else {
      pcPref[c] = lit_Undef;
      pcBound[c] = 0;
      pcTerms[c].clear();
      (why == 1 ? e.dropOwn : why == 2 ? e.dropNeg : e.dropNever)++;
      if (why == 2) pcNewUnits.push_back(pref);  // C16, step 6: the unit l', put at level 0 by pcEvent
    }
  }
  int nl = 2 * nVars();
  if ((int)pcOcc.size() < nl) pcOcc.resize(nl);
  for (size_t l = 0; l < pcOcc.size(); l++) pcOcc[l].clear();
  for (Var c = 0; c < nC; c++)
    if (pcPref[c] != lit_Undef)
      for (size_t i = 0; i < pcTerms[c].size(); i++) pcOcc[toInt(pcTerms[c][i].first)].push_back(c);
  pcBuildAct();
  if (pcLookahead) lkInit();
  if (smpOn) smpRefreshMaster();  // C15: the sample
  pcRebuilds++;
  pcRebuildSeconds += cpuTime() - t0;
}

// Called where the set of live variables can have changed. It records the event,
// in both modes, and with -acdc-rename-map it rebuilds the working copy.
bool Solver::pcEvent(int kind) {
  if (!pcOn) return true;
  const std::vector<Lit>& mp = pcRename ? pcPref0 : pcPref;
  const std::vector<std::vector<std::pair<Lit, int>>>& mt = pcRename ? pcTerms0 : pcTerms;
  if (mp.empty()) return true;  // pcInit has not run yet
  if (pcRename) assert(decisionLevel() == 0 && !lkInCall);
  PcEvent e{};
  e.conflicts = conflicts;
  e.kind = kind;
  for (Var c = 0; c < (Var)mp.size(); c++) {
    if (mp[c] == lit_Undef) continue;
    e.masters++;
    // the old code's view: replaced or eliminated, a recorded equivalence included
    if (isEliminated(var(mp[c])) || rpr[toInt(mp[c])] != lit_Undef) {
      e.goneOwn++;
      continue;
    }
    bool gone = false;
    for (size_t i = 0; i < mt[c].size() && !gone; i++)
      gone = isEliminated(var(mt[c][i].first)) || rpr[toInt(mt[c][i].first)] != lit_Undef;
    if (gone)
      e.goneTerm++;
    else
      e.live++;
  }
  if (pcRename)
    pcRebuild(e);
  else
    e.liveNew = e.live;
  pcEvents.push_back(e);
  // C16, step 6: the units of the working constraints whose bound is negative. They hold while the
  // replacements they come from hold. A rebuild during a try puts them above the point to which the
  // reset after a failed try returns, so the reset undoes them with those replacements; they are
  // propagated as eliminateEqLits_ propagates its own changes. A unit that is false is a conflict at
  // level 0, which ends the try. After the restore (kind 3) the units of the restored state are on
  // the trail already, and nothing is added inside the reset.
  if (!pcRename || pcNewUnits.empty()) return true;
  bool added = false;
  for (size_t i = 0; i < pcNewUnits.size(); i++) {
    Lit u = pcNewUnits[i];
    if (value(u) == l_True) {
      pcUnitsTrue++;
    } else if (kind == 3) {
      pcUnitsMissed++;
      assert(false && "C16 step 6: a unit of the restored state is not on the trail");
    } else if (value(u) == l_False) {
      pcUnitsConflict++;
      return false;
    } else {
      uncheckedEnqueue(u);
      pcUnitsRebuild++;
      added = true;
    }
  }
  return !added || propagate() == CRef_Undef;
}

// C14, way (a): the minimal sets of terms whose weight exceeds the bound. The
// terms are sorted by weight, descending, and a set is built term by term in
// that order and recorded as soon as its weight exceeds the bound. So the term
// that completes a set is its lightest, and every proper subset weighs at most
// the bound; and every minimal set is found, since all its prefixes weigh at
// most the bound. suffix[j] is the weight of the terms j, j + 1, ... Each set
// is recorded as its size and its indices. The search stops once it has seen
// more than cap sets.
static void pcCovers(const std::vector<int>& w, const std::vector<int>& suffix, int bound, int from,
                     int sum, std::vector<int>& chosen, std::vector<int>& out, uint64_t& count,
                     uint64_t cap) {
  for (int j = from; j < (int)w.size() && count <= cap; j++) {
    if (sum + suffix[j] <= bound) return;  // the terms left cannot exceed the bound
    chosen.push_back(j);
    if (sum + w[j] > bound) {
      count++;
      if (count <= cap) {
        out.push_back((int)chosen.size());
        out.insert(out.end(), chosen.begin(), chosen.end());
      }
    } else
      pcCovers(w, suffix, bound, j + 1, sum + w[j], chosen, out, count, cap);
    chosen.pop_back();
  }
}

bool Solver::pcWriteFamily(Lit pref, int bound, std::vector<std::pair<Lit, int>> terms,
                           uint64_t cap) {
  // C(l_v): if l_v is false, the true terms weigh at most the bound. Its
  // clauses: l_v and the negations of a minimal set of terms that weighs more
  // than the bound, as the check's own reason clauses are. They are ordinary
  // hard clauses, written as MaxCDCL writes its soft-literal clauses.
  if (pcGone(var(pref))) return false;
  for (size_t i = 0; i < terms.size(); i++)
    if (pcGone(var(terms[i].first))) return false;
  std::stable_sort(terms.begin(), terms.end(),
                   [](const std::pair<Lit, int>& a, const std::pair<Lit, int>& b) {
                     return a.second > b.second;
                   });
  std::vector<int> w(terms.size()), suffix(terms.size() + 1, 0);
  for (size_t i = 0; i < terms.size(); i++) w[i] = terms[i].second;
  for (int i = (int)terms.size() - 1; i >= 0; i--) suffix[i] = suffix[i + 1] + w[i];
  std::vector<int> chosen, out;
  uint64_t count = 0;
  pcCovers(w, suffix, bound, 0, 0, chosen, out, count, cap);
  if (count > cap) return false;
  vec<Lit> ps;
  for (size_t at = 0; at < out.size();) {
    int k = out[at++];
    ps.clear();
    ps.push(pref);
    for (int i = 0; i < k; i++) ps.push(~terms[out[at++]].first);
    CRef cr = ca.alloc(ps, false);
    clauses.push(cr);
    attachClause(cr);
    if (useOn) useAdd(cr, pref, bound, (int)terms.size(), ps);  // C15, step 1
  }
  pcFamilyClauses += count;
  return true;
}

//=================================================================================================
// MaxACDC, C17/C18 (14 Nov): every variable's constraint as clauses, with -acdc-encode (working
// name). solver/PLAN.md, C18, step 3; the forms and their sizes in notes/c18_encodings.md, and
// tools/analysis/c18_sizes.py counts the same forms.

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
  std::vector<int> resOwner;  // C20: the owner of each resolvent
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
              resOwner.push_back(encBufOwner[cp] >= 0 ? encBufOwner[cp] : encBufOwner[cn]);  // C20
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
        encBufOwner.push_back(resOwner[ri]);  // C20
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
    encCurOwner = encBufOwner[c];  // C20
    encAddClause(ps);
  }
  encCurOwner = -1;  // C20
  std::vector<int>().swap(encBufOwner);
  std::vector<Lit>().swap(encBufLits);
  std::vector<uint64_t>().swap(encBufBeg);
  std::vector<uint32_t>().swap(encBufLen);
  std::vector<char>().swap(encBufDead);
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
    encBufOwner.push_back(encCurOwner);  // C20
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
// a depth-first search that adds terms in that order and stops a set as soon as it exceeds the bound
// (as pcCovers). At most cap sets are kept; count goes up to cap + 1.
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
// encInit's order), cut at K, as encInit's gte with write false; a node returns its output values.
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

  struct EncC {
    Lit pref;
    int bound;
    std::vector<std::pair<Lit, int>> lits;     // one-literal terms, with weights
    std::vector<std::vector<Lit>> conj, disj;  // [D = 0] (every literal of D false), [E = 1] (one true)
    std::vector<int> esc;                      // the hard clauses (-pref v R)
  };
  std::vector<EncC> cs;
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
      if (s.size() == 2) {
        d2[toInt(s[0])]++;
        d2[toInt(s[1])]++;
      }
    }
    cs.clear();
    dumpLines.clear();
    encSkipFixed = encSkipGone = encVoidCount = encVoidAlo = 0;
    uint64_t deadRound = 0;
    std::vector<Lit> fix;  // the units of this round
    for (Var v = 0; v < n; v++) {
      if (value(v) != l_Undef) {
        encSkipFixed++;
        continue;
      }
      if (pcGone(v)) {
        encSkipGone++;
        if (encDump) {
          snprintf(line, sizeof line, "c acdc-enc var %d gone\n", v + 1);
          dumpLines += line;
        }
        continue;
      }
      Lit x = mkLit(v);
      int g = d2[toInt(x)] - d2[toInt(~x)] + 2 * (d1[toInt(x)] - d1[toInt(~x)]);
      EncC c;
      c.pref = g >= 0 ? x : ~x;
      int d1pos = 0, dneg = 0;
      std::map<int, int> w;  // literal index -> weight of the one-literal term
      for (int i : socc[toInt(c.pref)]) {
        const std::vector<Lit>& s = S[i];
        if (s.size() == 1)
          d1pos++;
        else if (s.size() == 2)
          w[toInt(~(s[0] == c.pref ? s[1] : s[0]))]++;  // [D = 0] for D = (u) is the literal -u
        else {
          std::vector<Lit> D;
          for (Lit l : s)
            if (l != c.pref) D.push_back(l);
          c.conj.push_back(D);
        }
      }
      for (int i : socc[toInt(~c.pref)]) {
        const std::vector<Lit>& s = S[i];
        dneg++;
        if (s.size() == 2)
          w[toInt(s[0] == ~c.pref ? s[1] : s[0])]++;  // [E = 1] for E = (e) is the literal e
        else if (s.size() > 2) {
          std::vector<Lit> E;
          for (Lit l : s)
            if (l != ~c.pref) E.push_back(l);
          c.disj.push_back(E);
        }
      }
      int bound = dneg - d1pos - 1;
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
        encVoidCount++;
        if (encDump) {
          snprintf(line, sizeof line, "c acdc-enc var %d void_count\n", v + 1);
          dumpLines += line;
        }
        continue;
      }
      // C18, step 7c: the escapes that unit propagation refutes are left out
      if (!c.esc.empty()) {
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
              snprintf(line, sizeof line, "c acdc-enc dead %d", v + 1);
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
        encUnits++;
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
          encVoidAlo++;
          if (encDump) {
            snprintf(line, sizeof line, "c acdc-enc var %d void_alo\n", v + 1);
            dumpLines += line;
          }
          continue;
        }
      }
      if (encDump) {
        snprintf(line, sizeof line, "c acdc-enc var %d %s pref %d bound %d\n", v + 1, kind, dimacs(c.pref), bound);
        dumpLines += line;
      }
      cs.push_back(c);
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
  if (encBudget > 0 || encMaxDelay >= 0) {  // C20, steps 3 and 4: the delay gate, then the budget
    const uint64_t capPlain = 1000000;  // PLAIN_CAP below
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
      for (auto& E : c.disj) {
        terms += 1 + E.size();  // a variable and one clause per literal of E
        w.push_back(1);
      }
      int gd = 0;
      for (int x : w) gd = encGcd(gd, x);
      for (int& x : w) x /= gd;
      const int b = c.bound / gd;
      std::stable_sort(w.begin(), w.end(), [](int a, int q) { return a > q; });
      bool unit = true;
      for (int x : w) unit = unit && x == 1;
      const long nIn = (long)w.size();
      const uint64_t plain = encPlainCount(w, b, capPlain);
      uint64_t gcl = 1, gaux = 0;
      encGteNode(w, b + 1, 0, (int)w.size(), true, gcl, gaux);
      uint64_t best = gcl + gaux;
      if (unit && b >= 1) {
        const uint64_t sq = (uint64_t)(2 * nIn * b + nIn - 3L * b - 1) + (uint64_t)b * (uint64_t)(nIn - 1);
        if (sq < best) best = sq;
      }
      if (plain <= capPlain && plain <= best) best = plain;
      return best + terms + esc;
    };
    auto delay = [&](const EncC& c) -> int {  // the literals to set before c can act
      if (c.bound < 0) return (int)c.esc.size();
      int gd = 0;
      for (auto& t : c.lits) gd = encGcd(gd, t.second);
      if (!c.conj.empty() || !c.disj.empty()) gd = encGcd(gd, 1);
      return c.bound / gd + 1 + (int)c.esc.size();
    };
    encDelayBound = encMaxDelay;  // C20, step 6: with -acdc-delay-log, at least floor(log2 n)
    if (encDelayLog && encDelayBound >= 0 && n > 1)
      encDelayBound = std::max(encDelayBound, (int)std::floor(std::log2((double)n)));
    const bool gateOn = !(encGateHardOnly && H.empty());  // C20, step 6: without hard clauses, no gate
    if (!gateOn) encDelayBound = -1;
    std::vector<double> hdeg;  // C20, step 5: the weighted degree of each variable in the short hard clauses
    if (encOrderDegree != 0) {
      hdeg.assign(nVars(), 0.0);
      for (auto& h : H)
        if (h.size() == 2 || h.size() == 3)
          for (Lit l : h) hdeg[var(l)] += 1.0 / (double)(h.size() - 1);
    }
    auto degreeKey = [&](const EncC& c) -> int64_t {  // the mean over l_v and the terms' literals, as a key
      if (encOrderDegree == 0) return 0;
      double s = 0;
      int k = 0;
      auto add = [&](Lit l) {
        s += hdeg[var(l)];
        k++;
      };
      add(c.pref);
      for (auto& t : c.lits) add(t.first);
      for (auto& D : c.conj)
        for (Lit l : D) add(l);
      for (auto& E : c.disj)
        for (Lit l : E) add(l);
      const int64_t v = (int64_t)llround(1000.0 * s / k);
      return encOrderDegree > 0 ? -v : v;
    };
    const double cap = encBudget * (double)(H.size() + S.size());
    std::vector<std::tuple<int64_t, int64_t, uint64_t, size_t>> order;  // (delay, degree, size, index)
    std::vector<uint64_t> est(cs.size(), 0);
    std::vector<char> keep(cs.size(), 0);
    for (size_t i = 0; i < cs.size(); i++) {
      const int d = delay(cs[i]);
      if (encDelayBound >= 0 && d > encDelayBound) {
        encGateDropped++;
        if (encDummyLong && cs[i].bound < 0) dummyLens.push_back(1 + (int)cs[i].esc.size());
        continue;
      }
      est[i] = estimate(cs[i]);  // C21: only for the constraints the gate keeps; it has no side effects
      order.push_back(std::make_tuple(encOrderDelay && gateOn ? (int64_t)d : (int64_t)0, degreeKey(cs[i]), est[i], i));
    }
    std::sort(order.begin(), order.end());
    uint64_t used = 0;
    for (auto& o : order) {
      const size_t i = std::get<3>(o);
      if (encBudget > 0 && (double)(used + est[i]) > cap) {
        encBudgetDropped++;
        continue;  // first fit: try the next one (in an order by size alone, none of the later ones fits)
      }
      keep[i] = 1;
      used += est[i];
    }
    std::vector<EncC> kept;
    for (size_t i = 0; i < cs.size(); i++)
      if (keep[i]) kept.push_back(cs[i]);
    encBudgetKept = kept.size();
    encBudgetUsed = used;
    cs.swap(kept);
  }
  encBuffering = true;  // C18, step 7b: the clauses go to a buffer until encInline and encFlush

  // The escapes from hard clauses of three or more literals: "every literal of the clause but -l
  // false", one auxiliary literal per pair, or through prefix and suffix chains shared by the
  // clause, whichever is smaller for that clause (c18_sizes.py, chain_cost).
  std::vector<std::vector<Lit>> escLit(H.size());
  {
    std::vector<std::vector<int>> pos(H.size());
    std::vector<std::vector<int>> ownerAt(H.size());  // C20: the constraint of each escape position
    for (auto& c : cs)
      for (int i : c.esc)
        if (H[i].size() >= 3) {
          const int p = (int)(std::find(H[i].begin(), H[i].end(), ~c.pref) - H[i].begin());
          pos[i].push_back(p);
          if (ownerAt[i].empty()) ownerAt[i].assign(H[i].size(), -1);
          ownerAt[i][p] = (int)(&c - &cs[0]);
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
          encCurOwner = ownerAt[i][p];  // C20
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
          encCurOwner = ownerAt[i][p];  // C20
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
  // the root reduced to its output K (c18_sizes.py, gte_build). With write, the auxiliary variables
  // are created and the clauses written, and the root's output is returned.
  std::function<Lit(const std::vector<std::pair<Lit, int>>&, int, bool, uint64_t&, uint64_t&)> gte =
      [&](const std::vector<std::pair<Lit, int>>& in, int b, bool write, uint64_t& ncl,
          uint64_t& naux) -> Lit {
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
          if (it == out.end()) {
            naux++;
            it = out.emplace(val, write ? encNewAux(false, 'k') : lit_Undef).first;
          }
          ncl++;
          if (write) {
            vec<Lit> ps;
            if (a.first) ps.push(~a.second);
            if (c.first) ps.push(~c.second);
            ps.push(it->second);
            encAddClause(ps);
          }
        }
      return out;
    };
    std::map<int, Lit> root = node(0, (int)in.size(), true);
    auto it = root.find(K);
    return it == root.end() ? lit_Undef : it->second;
  };

  // The constraints: a guard G = (l, escapes); then the one clause G, or a counting form with G.
  const uint64_t PLAIN_CAP = 1000000;
  for (auto& c : cs) {
    encCurOwner = (int)encCons.size();  // C20: the clauses written below belong to this constraint
    encCons.push_back(EncCon{c.pref, c.bound, 0, 0, -1, (int)c.esc.size()});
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
    for (auto& D : c.conj) {  // t, true once every literal of D is false
      Lit t = encNewAux(false, 't');  // term: upward
      encTermAux++;
      vec<Lit> ps;
      ps.push(t);
      for (Lit d : D) ps.push(d);
      encAddClause(ps);
      in.push_back(std::make_pair(t, 1));
    }
    for (auto& E : c.disj) {  // t, true once a literal of E is true
      Lit t = encNewAux(false, 't');  // term: upward
      encTermAux++;
      for (Lit e : E) {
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
    bool unit = true;
    for (auto& t : in) {
      wd.push_back(t.second);
      unit = unit && t.second == 1;
    }
    const long nIn = (long)in.size();
    const uint64_t plain = encPlainCount(wd, b, PLAIN_CAP);
    uint64_t gcl = 1, gaux = 0;  // the guard clause
    gte(in, b, false, gcl, gaux);
    const bool seqOk = unit && b >= 1;
    const uint64_t scl = seqOk ? (uint64_t)(2 * nIn * b + nIn - 3L * b - 1) : 0;
    const uint64_t saux = seqOk ? (uint64_t)b * (uint64_t)(nIn - 1) : 0;
    int form = 2;  // 0 plain, 1 sequential counter, 2 totalizer
    uint64_t best = gcl + gaux;
    if (seqOk && scl + saux < best) {
      form = 1;
      best = scl + saux;
    }
    if (plain <= PLAIN_CAP && plain <= best) form = 0;
    {  // C20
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
      uint64_t ncl = 0, naux = 0;
      Lit o = gte(in, b, true, ncl, naux);
      assert(o != lit_Undef);
      vec<Lit> ps;
      G.copyTo(ps);
      ps.push(~o);
      encAddClause(ps);
    }
  }

  encCurOwner = -1;  // C20
  if (encDummyLong && !dummyLens.empty()) {  // C20 (debug): inert clauses in place of the gated-out constraints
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

  // The units at level 0, propagated at once (as pcInit's units, C16 step 6): the fixed preferred
  // literals and the unit clauses of the encodings. The optimal assignment of Lemma 3.1 satisfies
  // them, the encodings and the hard clauses, so there is no conflict; the soft conflict that
  // propagate() may report here is MaxCDCL's bound test before the soft literals exist (see pcInit).
  units.insert(units.end(), encPendingUnits.begin(), encPendingUnits.end());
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

void Solver::encPrint() {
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
         ", \"delay_bound\": %d, \"dummies\": %" PRIu64
         ", \"time\": %.3f}\n",
         encUnits, encPref, encCounting, encVoidCount, encVoidAlo, encSkipFixed, encSkipGone, encFormPlain,
         encFormSeq, encFormGte, encClauses, encLits, encAux, encEscAux, encTermAux, encEscPair, encEscChain,
         encUnitClauses, encCompDecisions, encCompConflicts, encCompMissed, encSbsmSkipped, encElimSkipped,
         encInlineEsc, encInlineChain, encInlineTerm, encInlineCounter, encRounds, encEscTests, encEscDead,
         encEscUnits, encBudget, encBudgetKept, encBudgetDropped, encBudgetUsed, encMaxDelay, (int)encOrderDelay, encGateDropped,
         encOrderDegree, encDelayBound, encDummies, encTime);
  fflush(stdout);
  if (useOn && !pcOn) useWrite();  // C20: the uses of our clauses
}

CRef Solver::pcNewClause(vec<Lit>& ps) {
  // C12: a reason or conflict clause of a constraint, only for the conflict
  // analysis. Non-learned, so MaxCDCL never moves it into a clause list or
  // bumps it; never attached, so it never propagates; in no clause list.
  // pcFreeReasons, pcFlushConflicts and pcDropAll free it. Tagged (pcTemp) so
  // that the conflict analysis does not strengthen it in place (reduceClause).
  if (pcKeep) {
    // -acdc-keep-reasons: as before C12, a learned clause of the local tier.
    CRef cr = ca.alloc(ps, true);
    ca[cr].set_lbd(computeLBD(ps));
    learnts_local.push(cr);
    claBumpActivity(ca[cr]);
    attachClause(cr);
    return cr;
  }
  CRef cr = ca.alloc(ps, false);
  ca[cr].setLastPoint(0);
  return cr;
}

void Solver::pcFileReason(Var v) {
  // v is set, with a reason clause of the fork: file it under v's level.
  int lev = level(v);
  if ((int)pcReasonVars.size() <= lev) pcReasonVars.resize(lev + 1);
  pcReasonVars[lev].push_back(v);
}

void Solver::pcFreeClause(CRef cr) {
  assert(!ca[cr].learnt());
  ca[cr].mark(1);
  ca.free(cr);
  pcFreed++;
}

void Solver::pcFreeReasons(int blevel) {
  // C12, after cancelUntil(blevel): the variables filed above blevel are no
  // longer set (cancelUntil puts back only literals of level at most blevel),
  // so their reasons go. The reason is read from MaxCDCL's record next to the
  // variable, which a garbage collection keeps up to date, and empties at
  // level 0.
  for (int L = (int)pcReasonVars.size() - 1; L > blevel; L--) {
    std::vector<Var>& vs = pcReasonVars[L];
    for (size_t i = 0; i < vs.size(); i++) {
      Var v = vs[i];
      if (value(v) != l_Undef) {  // not expected: keep it under its level
        assert(false);
        if (level(v) <= blevel) pcReasonVars[level(v)].push_back(v);
        continue;
      }
      CRef cr = vardata[v].reason;
      if (cr != CRef_Undef) {
        pcFreeClause(cr);
        vardata[v].reason = CRef_Undef;
      }
    }
    vs.clear();
  }
}

void Solver::pcFlushConflicts() {
  // C12: the conflict clauses of the constraints whose conflict has been
  // handled. MaxCDCL may have turned one into a reason (FindConflictLevel: a
  // single literal at the highest level is forced at a lower level with the
  // clause as its reason); that one is filed like a reason, the others are
  // freed. Called by search() after each handled conflict and before every
  // garbage collection (relocAll), so no conflict clause of the fork is ever
  // moved while it is only referenced here.
  for (int i = 0; i < pcPendingConfl.size(); i++) {
    CRef cr = pcPendingConfl[i];
    Clause& c = ca[cr];
    if (locked(c)) {
      int k = c.size() != 2 ? 0 : (value(c[0]) == l_True ? 0 : 1);
      pcFileReason(var(c[k]));
    } else
      pcFreeClause(cr);
  }
  pcPendingConfl.clear();
}

void Solver::pcDropAll() {
  // C12, at the start of cancelUntilBeginning, which then clears every reason
  // and rebuilds the clause memory: free every clause of the fork.
  for (size_t L = 0; L < pcReasonVars.size(); L++) {
    for (size_t i = 0; i < pcReasonVars[L].size(); i++) {
      Var v = pcReasonVars[L][i];
      CRef cr = vardata[v].reason;
      if (cr != CRef_Undef) {
        pcFreeClause(cr);
        vardata[v].reason = CRef_Undef;
      }
    }
    pcReasonVars[L].clear();
  }
  for (int i = 0; i < pcPendingConfl.size(); i++) pcFreeClause(pcPendingConfl[i]);
  pcPendingConfl.clear();
}

CRef Solver::pcCheck(Var c) {
  // C(l_c) is active: l_c is false. Recount its true terms. If they exceed
  // the bound, return a conflict clause; otherwise force to false every open
  // term whose weight exceeds the slack. The clause consists of l_c and the
  // negations of all true terms, plus the forced literal.
  Lit pref = pcPref[c];
  if (pcGone(var(pref))) {
    pcGoneOwn++;
    return CRef_Undef;
  }
  pcChecks++;
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  int count = 0, maxOpen = 0;
  for (size_t i = 0; i < terms.size(); i++) {
    if (pcGone(var(terms[i].first))) {
      pcGoneTerm++;
      return CRef_Undef;
    }
    lbool val = value(terms[i].first);
    if (val == l_True)
      count += terms[i].second;
    else if (val == l_Undef && terms[i].second > maxOpen)
      maxOpen = terms[i].second;
  }
  int slack = pcBound[c] - count;
  if (slack >= maxOpen) return CRef_Undef;
  pcLits.clear();
  pcLits.push(pref);
  for (size_t i = 0; i < terms.size(); i++)
    if (value(terms[i].first) == l_True) pcLits.push(~terms[i].first);
  if (slack < 0) {
    // The two literals of the highest levels first, for the watches and for
    // FindConflictLevel.
    for (int k = 0; k < 2; k++) {
      int best = k;
      for (int i = k + 1; i < pcLits.size(); i++)
        if (level(var(pcLits[i])) > level(var(pcLits[best]))) best = i;
      std::swap(pcLits[k], pcLits[best]);
    }
    pcConflicts++;
    CRef cr = pcNewClause(pcLits);
    if (smpOn && smpMaster[c]) smpEvent(pcLits);  // C15: the sample
    if (!pcKeep) pcPendingConfl.push(cr);
    return cr;
  }
  // The literal of the highest level first: it becomes the reason's second
  // watch, and the forced literal gets its level.
  int best = 0;
  for (int i = 1; i < pcLits.size(); i++)
    if (level(var(pcLits[i])) > level(var(pcLits[best]))) best = i;
  std::swap(pcLits[0], pcLits[best]);
  int lev = level(var(pcLits[0]));
  for (size_t i = 0; i < terms.size(); i++) {
    Lit t = terms[i].first;
    if (terms[i].second <= slack || value(t) != l_Undef) continue;
    pcClause.clear();
    pcClause.push(~t);
    for (int j = 0; j < pcLits.size(); j++) pcClause.push(pcLits[j]);
    CRef cr = pcNewClause(pcClause);
    if (smpOn && smpMaster[c]) smpEvent(pcClause);  // C15: the sample
    uncheckedEnqueue(~t, lev, cr);
    if (!pcKeep) pcFileReason(var(t));
    pcForced++;
  }
  return CRef_Undef;
}

CRef Solver::pcPropagateLit(Lit p) {
  // p has just been propagated: check the constraint that p activates, and
  // the active constraints in which p is a term.
  Var v = var(p);
  if (pcRename) {  // C16: the constraints that p activates, found by the literal
    if (toInt(p) < (int)pcAct.size()) {
      const std::vector<Var>& act = pcAct[toInt(p)];
      for (size_t i = 0; i < act.size(); i++) {
        CRef cr = pcCheck(act[i]);
        if (cr != CRef_Undef) return cr;
      }
    }
  } else if (v < (Var)pcPref.size() && pcPref[v] == ~p) {
    CRef cr = pcCheck(v);
    if (cr != CRef_Undef) return cr;
  }
  if (toInt(p) < (int)pcOcc.size()) {
    const std::vector<Var>& occ = pcOcc[toInt(p)];
    for (size_t i = 0; i < occ.size(); i++) {
      lbool pv = value(pcPref[occ[i]]);
      if (pv == l_False) {
        CRef cr = pcCheck(occ[i]);
        if (cr != CRef_Undef) return cr;
      } else if (pv == l_Undef && !pcOneWay)
        pcCheckPref(occ[i]);  // C12 step 2: the missing direction
    }
  }
  return CRef_Undef;
}

void Solver::pcCheckPref(Var c) {
  // C12 step 2 (9 Nov): l_c is open and a term has just become true. If the
  // true terms exceed the bound, C(l_c) forces l_c. The reason is l_c and the
  // negations of true terms, taken by increasing level until their weight
  // exceeds the bound, so l_c gets the lowest level its causes allow; with
  // equal weights these are bound + 1 terms.
  Lit pref = pcPref[c];
  if (pcGone(var(pref))) {
    pcGoneOwn++;
    return;
  }
  pcChecksPref++;
  const std::vector<std::pair<Lit, int>>& terms = pcTerms[c];
  int count = 0;
  pcSel.clear();
  for (size_t i = 0; i < terms.size(); i++) {
    if (pcGone(var(terms[i].first))) {
      pcGoneTerm++;
      return;
    }
    if (value(terms[i].first) == l_True) {
      count += terms[i].second;
      pcSel.push_back(std::make_pair(level(var(terms[i].first)), (int)i));
    }
  }
  if (count <= pcBound[c]) return;
  std::sort(pcSel.begin(), pcSel.end());
  pcClause.clear();
  pcClause.push(pref);
  int sum = 0;
  for (size_t k = 0; k < pcSel.size() && sum <= pcBound[c]; k++) {
    pcClause.push(~terms[pcSel[k].second].first);
    sum += terms[pcSel[k].second].second;
  }
  // The last term taken has the highest level: it becomes the reason's second
  // watch, and l_c gets its level.
  std::swap(pcClause[1], pcClause[pcClause.size() - 1]);
  int lev = level(var(pcClause[1]));
  CRef cr = pcNewClause(pcClause);
  if (smpOn && smpMaster[c]) smpEvent(pcClause);  // C15: the sample
  uncheckedEnqueue(pref, lev, cr);
  if (!pcKeep) pcFileReason(var(pref));
  pcForcedPref++;
}

void Solver::pcPrint() {
  printf("c acdc-fixed {\"constraints\": %" PRIu64 ", \"skip_hard_or_long\": %" PRIu64
         ", \"skip_fixed\": %" PRIu64 ", \"skip_negative_bound\": %" PRIu64
         ", \"skip_never_acts\": %" PRIu64 ", \"checks\": %" PRIu64 ", \"forced\": %" PRIu64
         ", \"conflicts\": %" PRIu64 ", \"search_conflicts\": %" PRIu64
         ", \"reasons_freed\": %" PRIu64 ", \"checks_pref\": %" PRIu64
         ", \"forced_pref\": %" PRIu64 ", \"as_clauses\": %" PRIu64
         ", \"family_clauses\": %" PRIu64 ", \"lk_constraints\": %" PRIu64
         ", \"lk_entries\": %zu, \"lk_acts\": %" PRIu64 ", \"lk_forced\": %" PRIu64
         ", \"lk_conflicts\": %" PRIu64 ", \"lk_leaked\": %" PRIu64 ", \"lk_skipped\": %" PRIu64
         ", \"lk_calls\": %" PRIu64 ", \"lk_updates\": %" PRIu64 ", \"lk_checks\": %" PRIu64
         ", \"lk_explained\": %" PRIu64 ", \"lk_binary\": %" PRIu64 ", \"lk_contras\": %" PRIu64
         ", \"lk_contras_used\": %" PRIu64 ", \"lk_ub_cuts\": %" PRIu64 ", \"lk_ub_cuts_used\": %" PRIu64
         ", \"lk_check_counts\": %" PRIu64 ", \"lk_check_explanations\": %" PRIu64 ", \"lk_check_fixpoints\": %" PRIu64 ", \"units_init\": %" PRIu64 ", \"units_gone\": %" PRIu64 "}\n",
         pcConstraints, pcSkipHard, pcSkipFixed, pcSkipNeg, pcSkipNever, pcChecks, pcForced,
         pcConflicts, conflicts, pcFreed, pcChecksPref, pcForcedPref, pcAsClauses,
         pcFamilyClauses, lkConstraints, lkEntries.size(), lkActs, lkForced, lkConflicts,
         lkLeaked, lkSkipped, lkCalls, lkUpdates, lkChecks, lkExplained, lkBinary, lkContras,
         lkContrasUsed, lkUbCuts, lkUbCutsUsed, lkCheckedCounts, lkCheckedExpl, lkCheckedFix, pcUnitsInit, pcUnitsGone);
  // C16: what the constraints lose to MaxCDCL's replacements and eliminations, and the rebuilds. An event is
  // [conflicts, kind, masters, goneOwn, goneTerm, live, liveNew, dropOwn, dropNeg, dropNever, termsOut, renamed].
  printf("c acdc-rename {\"rename_map\": %d, \"check_gone_own\": %" PRIu64 ", \"check_gone_term\": %" PRIu64
         ", \"lk_cons_sum\": %" PRIu64 ", \"lk_live_sum\": %" PRIu64 ", \"lk_satisfied_sum\": %" PRIu64
         ", \"lk_gone_own_sum\": %" PRIu64 ", \"lk_gone_term_sum\": %" PRIu64 ", \"rebuilds\": %" PRIu64
         ", \"rebuild_terms\": %" PRIu64 ", \"rebuild_seconds\": %.6f, \"units_rebuild\": %" PRIu64
         ", \"units_true\": %" PRIu64 ", \"units_conflict\": %" PRIu64 ", \"units_missed\": %" PRIu64
         ", \"events_total\": %zu, \"events\": [",
         (int)pcRename, pcGoneOwn, pcGoneTerm, lkConsSum, lkLiveSum, lkSatSum, lkOwnGoneSum, lkTermGoneSum,
         pcRebuilds, pcRebuildTerms, pcRebuildSeconds, pcUnitsRebuild, pcUnitsTrue, pcUnitsConflict,
         pcUnitsMissed, pcEvents.size());
  for (size_t i = 0; i < pcEvents.size() && i < 100; i++) {
    const PcEvent& e = pcEvents[i];
    printf("%s[%" PRIu64 ", %d, %d, %d, %d, %d, %d, %d, %d, %d, %d, %d]", i ? ", " : "", e.conflicts, e.kind,
           e.masters, e.goneOwn, e.goneTerm, e.live, e.liveNew, e.dropOwn, e.dropNeg, e.dropNever, e.termsOut,
           e.renamed);
  }
  printf("]}\n");
  fflush(stdout);
  if (useOn) useWrite();  // C15, step 1
  if (smpOn) smpPrint();  // C15: the sample
  nodesClose();  // C08, step 1
  traceClose();  // C13, step 7a
}
