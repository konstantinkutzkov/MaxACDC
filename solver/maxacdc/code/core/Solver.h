/****************************************************************************************[Solver.h]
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

#ifndef Minisat_Solver_h
#define Minisat_Solver_h

#define ANTI_EXPLORATION
#define BIN_DRUP

#define GLUCOSE23
// #define INT_QUEUE_AVG
// #define LOOSE_PROP_STAT

#ifdef GLUCOSE23
#define INT_QUEUE_AVG
#define LOOSE_PROP_STAT
#endif

#include "core/PrintFlags.h"
#include "core/SolverTypes.h"
#include "mtl/Alg.h"
#include "mtl/Heap.h"
#include "mtl/Vec.h"
#include "utils/Options.h"

#include <csignal>  // MaxACDC (C21): sig_atomic_t
#include <string>   // MaxACDC
#include <unordered_map>  // MaxACDC (C51): encEscLit
#include <algorithm>  // MaxACDC (C39 part 2): std::lower_bound
#include <climits>    // MaxACDC (C39 part 2): INT_MIN
#include <vector>   // MaxACDC

// Don't change the actual numbers.
#define LOCAL 0
#define TIER2 2
#define CORE 3

#define NON -7

namespace Minisat {

template <class Idx, class Vec>
class vec2 {
  vec<Vec> occs;

 public:
  void init(const Idx& idx) { occs.growTo(toInt(idx) + 1); }
  Vec& operator[](const Idx& idx) { return occs[toInt(idx)]; }
  int size() { return occs.size(); }
  void shrink_(int nelems) { occs.shrink_(nelems); }

  void clear(bool free = false) { occs.clear(free); }
};

//=================================================================================================
// Solver -- the main class:

class Solver {
 private:
  template <typename T>
  class MyQueue {
    int max_sz, q_sz;
    int ptr;
    int64_t sum;
    vec<T> q;

   public:
    MyQueue(int sz) : max_sz(sz), q_sz(0), ptr(0), sum(0) {
      assert(sz > 0);
      q.growTo(sz);
    }
    inline bool full() const { return q_sz == max_sz; }
#ifdef INT_QUEUE_AVG
    inline T avg() const {
      assert(full());
      return sum / max_sz;
    }
#else
    inline double avg() const {
      assert(full());
      return sum / (double)max_sz;
    }
#endif
    inline void clear() {
      sum = 0;
      q_sz = 0;
      ptr = 0;
    }
    void push(T e) {
      if (q_sz < max_sz)
        q_sz++;
      else
        sum -= q[ptr];
      sum += e;
      q[ptr++] = e;
      if (ptr == max_sz) ptr = 0;
    }
  };

 public:
  // Constructor/Destructor:
  //
  Solver();
  virtual ~Solver();

  // Problem specification:
  //
  Var newVar(bool polarity = false,
             bool dvar = true);  // Add a new variable with parameters
                                 // specifying variable mode.

  bool addClause(const vec<Lit>& ps);  // Add a clause to the solver.
  bool
  addEmptyClause();  // Add the empty clause, making the solver contradictory.
  bool addClause(Lit p);                // Add a unit clause to the solver.
  bool addClause(Lit p, Lit q);         // Add a binary clause to the solver.
  bool addClause(Lit p, Lit q, Lit r);  // Add a ternary clause to the solver.
  bool addClause_(vec<Lit>& ps,
                  unsigned weight = 1);  // Add a clause to the solver without
                                         // making superflous internal copy.
                                         // Will change the passed vector 'ps'.

  // Solving:
  //
  bool simplify(
      bool simplifyOriginal = false);   // Removes already satisfied clauses.
  bool solve(const vec<Lit>& assumps);  // Search for a model that respects a
                                        // given set of assumptions.
  lbool solveLimited(
      const vec<Lit>& assumps);  // Search for a model that respects a given set
                                 // of assumptions (With resource constraints).
  bool solve();                  // Search without assumptions.
  bool solve(Lit p);  // Search for a model that respects a single assumption.
  bool solve(Lit p,
             Lit q);  // Search for a model that respects two assumptions.
  bool solve(Lit p, Lit q,
             Lit r);  // Search for a model that respects three assumptions.
  bool okay() const;  // FALSE means solver is in a conflicting state

  void toDimacs(
      FILE* f, const vec<Lit>& assumps);  // Write CNF to file in DIMACS-format.
  void toDimacs(const char* file, const vec<Lit>& assumps);
  void toDimacs(FILE* f, Clause& c, vec<Var>& map, Var& max);

  // Convenience versions of 'toDimacs()':
  void toDimacs(const char* file);
  void toDimacs(const char* file, Lit p);
  void toDimacs(const char* file, Lit p, Lit q);
  void toDimacs(const char* file, Lit p, Lit q, Lit r);

  // Variable mode:
  //
  void setPolarity(
      Var v, bool b);  // Declare which polarity the decision heuristic should
                       // use for a variable. Requires mode 'polarity_user'.
  void setDecisionVar(Var v,
                      bool b);  // Declare if a variable should be eligible for
                                // selection in the decision heuristic.

  // Read state:
  //
  lbool value(Var x) const;  // The current value of a variable.
  lbool value(Lit p) const;  // The current value of a literal.
  lbool modelValue(
      Var x) const;  // The value of a variable in the last model. The last call
                     // to solve must have been satisfiable.
  lbool modelValue(
      Lit p) const;  // The value of a literal in the last model. The last call
                     // to solve must have been satisfiable.
  int nAssigns() const;  // The current number of assigned literals.
  int nClauses() const;  // The current number of original clauses.
  int nLearnts() const;  // The current number of learnt clauses.
  int nVars() const;     // The current number of variables.
  int nFreeVars() const;

  // Resource contraints:
  //
  void setConfBudget(int64_t x);
  void setPropBudget(int64_t x);
  void budgetOff();
  void interrupt();  // Trigger a (potentially asynchronous) interruption of the
                     // solver.
  void clearInterrupt();  // Clear interrupt indicator flag.

  // Memory managment:
  //
  virtual void garbageCollect();
  // void    checkGarbage(double gf);
  void checkGarbage();

  /********** Set configuration options for SCIP integration. ***********/
  void setScipTimeLimit(int time_limit) { scip_time_limit_ = time_limit; }
  void setScipMemLimit(int mem_limit) { scip_memory_limit_ = mem_limit; }

  // Extra results: (read-only member variable)
  //
  vec<lbool> model;   // If problem is satisfiable, this vector contains the
                      // model (if any).
  vec<Lit> conflict;  // If problem is unsatisfiable (possibly under
                      // assumptions), this vector represent the final conflict
                      // clause expressed in the assumptions.

  // Mode of operation:
  //
  FILE* drup_file;
  int verbosity;
  double step_size;
  double step_size_dec;
  double min_step_size;
  int timer;
  double var_decay;
  double clause_decay;
  double random_var_freq;
  double random_seed;
  bool VSIDS;
  int ccmin_mode;     // Controls conflict clause minimization (0=none, 1=basic,
                      // 2=deep).
  int phase_saving;   // Controls the level of phase saving (0=none, 1=limited,
                      // 2=full).
  bool rnd_pol;       // Use random polarities for branching heuristics.
  bool rnd_init_act;  // Initialize variable activities with a small random
                      // value.
  double garbage_frac;  // The fraction of wasted memory allowed before a
                        // garbage collection is triggered.

  int restart_first;   // The initial restart limit. (default 100)
  double restart_inc;  // The factor with which the restart limit is multiplied
                       // in each restart.                    (default 1.5)
  double learntsize_factor;  // The intitial limit for learnt clauses is a
                             // factor of the original clauses. (default 1 / 3)
  double learntsize_inc;     // The limit for learnt clauses is multiplied with
                             // this factor each restart. (default 1.1)

  int learntsize_adjust_start_confl;
  double learntsize_adjust_inc;

  // Statistics: (read-only member variable)
  //
  uint64_t solves, starts, decisions, rnd_decisions, propagations, conflicts,
      conflicts_VSIDS;
  uint64_t dec_vars, clauses_literals, learnts_literals, max_literals,
      tot_literals;

  vec<uint32_t> picked;
  vec<uint32_t> conflicted;
  vec<uint32_t> almost_conflicted;
#ifdef ANTI_EXPLORATION
  vec<uint32_t> canceled;
#endif

 protected:
  // Helper structures:
  //
  struct VarData {
    CRef reason;
    int level;
    int index;
  };
  static inline VarData mkVarData(CRef cr, int l, int i) {
    VarData d = {cr, l, i};
    return d;
  }

  struct Watcher {
    CRef cref;
    Lit blocker;
    Watcher(CRef cr, Lit p) : cref(cr), blocker(p) {}
    bool operator==(const Watcher& w) const { return cref == w.cref; }
    bool operator!=(const Watcher& w) const { return cref != w.cref; }
  };

  struct WatcherDeleted {
    const ClauseAllocator& ca;
    WatcherDeleted(const ClauseAllocator& _ca) : ca(_ca) {}
    bool operator()(const Watcher& w) const { return ca[w.cref].mark() == 1; }
  };

  struct VarOrderLt {
    const vec<double>& activity;
    bool operator()(Var x, Var y) const { return activity[x] > activity[y]; }
    VarOrderLt(const vec<double>& act) : activity(act) {}
  };

  // Solver state:
  //
  bool ok;  // If FALSE, the constraints are already unsatisfiable. No part of
            // the solver state may be used!
  vec<CRef> clauses;       // List of problem clauses.
  vec<CRef> learnts_core,  // List of learnt clauses.
      learnts_tier2, learnts_local;
  double cla_inc;  // Amount to bump next clause with.
  vec<double>
      activity_CHB,  // A heuristic measurement of the activity of a variable.
      activity_VSIDS, activity_distance;
  double var_inc;  // Amount to bump next variable with.
  OccLists<Lit, vec<Watcher>, WatcherDeleted>
      watches_bin,  // Watches for binary clauses only.
      watches;  // 'watches[lit]' is a list of constraints watching 'lit' (will
                // go there if literal becomes true).
  vec<lbool> assigns;  // The current assignments.
  vec<char> polarity;  // The preferred polarity of each variable.
  vec<char> decision;  // Declares if a variable is eligible for selection in
                       // the decision heuristic.
  vec<Lit> trail;  // Assignment stack; stores all assigments made in the order
                   // they were made.
  vec<int>
      trail_lim;  // Separator indices for different decision levels in 'trail'.
  vec<VarData> vardata;  // Stores reason and level for each variable.
  int qhead;  // Head of queue (as index into the trail -- no more explicit
              // propagation queue in MiniSat).
  int simpDB_assigns;    // Number of top-level assignments since last execution
                         // of 'simplify()'.
  int64_t simpDB_props;  // Remaining number of propagations that must be made
                         // before next execution of 'simplify()'.
  vec<Lit>
      assumptions;  // Current set of assumptions provided to solve by the user.
  Heap<VarOrderLt> order_heap_CHB,  // A priority queue of variables ordered
                                    // with respect to the variable activity.
      order_heap_VSIDS;             // order_heap_distance;
  double progress_estimate;         // Set by 'search()'.
  bool remove_satisfied;  // Indicates whether possibly inefficient linear scan
                          // for satisfied clauses should be performed in
                          // 'simplify'.

  int core_lbd_cut;
  float global_lbd_sum;
  MyQueue<int>
      lbd_queue;  // For computing moving averages of recent LBD values.

  uint64_t next_T2_reduce, next_L_reduce;

  ClauseAllocator ca;

  // Temporaries (to reduce allocation overhead). Each variable is prefixed by
  // the method in which it is used, exept 'seen' wich is used in several
  // places.
  //
  vec<char> seen;
  vec<Lit> analyze_stack;
  vec<Lit> analyze_toclear;
  vec<Lit> add_tmp;
  vec<Lit> add_oc;

  vec<uint64_t>
      seen2;  // Mostly for efficient LBD computation. 'seen2[i]' will indicate
              // if decision level or variable 'i' has been seen.
  uint64_t counter;  // Simple counter for marking purpose with 'seen2'.

  double max_learnts;
  double learntsize_adjust_confl;
  int learntsize_adjust_cnt;

  // Resource contraints:
  //
  int64_t conflict_budget;     // -1 means no budget.
  int64_t propagation_budget;  // -1 means no budget.
  bool asynch_interrupt;

  // Main internal methods:
  //
  void insertVarOrder(
      Var x);  // Insert a variable in the decision order priority queue.
  Lit pickBranchLit();      // Return the next decision variable.
  void newDecisionLevel();  // Begins a new decision level.
  void uncheckedEnqueue(
      Lit p, int assignLevel = 0,
      CRef from = CRef_Undef);  // Enqueue a literal. Assumes value of literal
                                // is undefined.
  bool enqueue(Lit p,
               CRef from = CRef_Undef);  // Test if fact 'p' contradicts current
                                         // state, enqueue otherwise.
  CRef propagate();  // Perform unit propagation. Returns possibly conflicting
                     // clause.
  void cancelUntil(int level);  // Backtrack until a certain level.
  void analyze(CRef confl, vec<Lit>& out_learnt, int& out_btlevel,
               int& out_lbd);  // (bt = backtrack)
  void analyzeFinal(
      Lit p,
      vec<Lit>& out_conflict);  // COULD THIS BE IMPLEMENTED BY THE ORDINARIY
                                // "analyze" BY SOME REASONABLE GENERALIZATION?
  bool litRedundant(
      Lit p, uint32_t abstract_levels);  // (helper method for 'analyze()')
  lbool search(int& nof_conflicts);  // Search for a given number of conflicts.
  lbool solve_();  // Main solve method (assumptions given in 'assumptions').

  /* The CPU time limit for SCIP presolving. */
  int scip_time_limit_ = 0;

  /* The memory limit for SCIP presolving. */
  int scip_memory_limit_ = INT32_MAX;

  /* Try to solve the simplified problem using SCIP.
   * @param scipOptmodel: output the optimal` model returned by SCIP if a
   * feasible or optimal solution is found.
   * @param scipcostUB: output the upper bound costs of the solution.
   * @param scipcostLB: output the lower bound costs of the solution.
   * @param providedUB: input the upper bound provided by the caller.
   * @return l_True if a feasible or optimal solution is found, l_False if the
   * problem is unsatisfiable, and l_Undef if the presolve process is not
   * performed (e.g., due to time limit) or fails.
   */
  lbool presolveByScip(vec<lbool>& scipOptmodel, int64_t& scipcostUB,
                       int64_t& scipcostLB, int64_t providedUB = INT64_MAX);

  void reduceDB(vec<CRef>& cs);  // Reduce the set of learnt clauses.
  void reduceDB_Tier2();
  void removeSatisfied(
      vec<CRef>& cs);  // Shrink 'cs' to contain only non-satisfied clauses.
  void safeRemoveSatisfied(vec<CRef>& cs, unsigned valid_mark);
  void rebuildOrderHeap();
  bool binResMinimize(
      vec<Lit>& out_learnt,
      bool handleFirst =
          true);  // Further learnt clause minimization by binary resolution.

  // Maintaining Variable/Clause activity:
  //
  void
  varDecayActivity();  // Decay all variables with the specified factor.
                       // Implemented by increasing the 'bump' value instead.
  void varBumpActivity(
      Var v,
      double mult);  // Increase a variable with the current 'bump' value.
  void
  claDecayActivity();  // Decay all clauses with the specified factor.
                       // Implemented by increasing the 'bump' value instead.
  void claBumpActivity(
      Clause& c);  // Increase a clause with the current 'bump' value.

  // Operations on clauses:
  //
  void attachClause(CRef cr);  // Attach a clause to watcher lists.
  void detachClause(CRef cr,
                    bool strict = false);  // Detach a clause to watcher lists.
  void removeClause(CRef cr);              // Detach and free a clause.
  bool locked(
      const Clause& c) const;  // Returns TRUE if a clause is a reason for some
                               // implication in the current state.
  bool satisfied(const Clause& c)
      const;  // Returns TRUE if a clause is satisfied in the current state.

  void relocAll(ClauseAllocator& to);

  // Misc:
  //
  int decisionLevel() const;  // Gives the current decisionlevel.
  uint32_t abstractLevel(Var x)
      const;  // Used to represent an abstraction of sets of decision levels.
  CRef reason(Var x) const;
  int level(Var x) const;
  double progressEstimate() const;  // DELETE THIS ?? IT'S NOT VERY USEFUL ...
  bool withinBudget() const;

  template <class V>
  int computeLBD(const V& c) {
    int lbd = 0;

    counter++;
    for (int i = 0; i < c.size(); i++) {
      int l = level(var(c[i]));
      if (l != 0 && seen2[l] != counter) {
        seen2[l] = counter;
        lbd++;
      }
    }

    return lbd;
  }

  // Static helpers:
  //

  // Returns a random float 0 <= x < 1. Seed must never be 0.
  static inline double drand(double& seed) {
    seed *= 1389796;
    int q = (int)(seed / 2147483647);
    seed -= (double)q * 2147483647;
    return seed / 2147483647;
  }

  // Returns a random integer 0 <= x < size. Seed must never be 0.
  static inline int irand(double& seed, int size) {
    return (int)(drand(seed) * size);
  }

  // simplify
  //
 public:
#ifdef BIN_DRUP
  static int buf_len;
  static unsigned char drup_buf[];
  static unsigned char* buf_ptr;

  static inline void byteDRUP(Lit l) {
    unsigned int u = 2 * (var(l) + 1) + sign(l);
    do {
      *buf_ptr++ = u & 0x7f | 0x80;
      buf_len++;
      u = u >> 7;
    } while (u);
    *(buf_ptr - 1) &= 0x7f;  // End marker of this unsigned number.
  }

  template <class V>
  static inline void binDRUP(unsigned char op, const V& c, FILE* drup_file) {
    assert(op == 'a' || op == 'd');
    *buf_ptr++ = op;
    buf_len++;
    for (int i = 0; i < c.size(); i++) byteDRUP(c[i]);
    *buf_ptr++ = 0;
    buf_len++;
    if (buf_len > 1048576) binDRUP_flush(drup_file);
  }

  static inline void binDRUP_strengthen(const Clause& c, Lit l,
                                        FILE* drup_file) {
    *buf_ptr++ = 'a';
    buf_len++;
    for (int i = 0; i < c.size(); i++)
      if (c[i] != l) byteDRUP(c[i]);
    *buf_ptr++ = 0;
    buf_len++;
    if (buf_len > 1048576) binDRUP_flush(drup_file);
  }

  static inline void binDRUP_flush(FILE* drup_file) {
    fwrite(drup_buf, sizeof(unsigned char), buf_len, drup_file);
    //   fwrite_unlocked(drup_buf, sizeof(unsigned char), buf_len, drup_file);
    buf_ptr = drup_buf;
    buf_len = 0;
  }
#endif

  bool simplifyAll();
  bool simplifyLearnt(Clause& c, CRef cr, vec<Lit>& lits);
  // bool	simplifyLearnt_x(vec<CRef>& learnts_x);
  bool simplifyLearnt_core();
  bool simplifyLearnt_tier2();
  bool simplifyOriginalClauses();
  int trailRecord;
  void litsEnqueue(int cutP, Clause& c);
  void cancelUntilTrailRecord();
  bool simpleUncheckEnqueue(Lit p, CRef from = CRef_Undef);
  CRef simplePropagate();
  uint64_t nbSimplifyAll;
  uint64_t simplified_length_record, original_length_record;
  uint64_t s_propagations;

  vec<Lit> simp_learnt_clause;
  // vec<CRef> simp_reason_clause;
  void simpleAnalyze(CRef confl, vec<Lit>& out_learnt, bool True_confl,
                     bool flysbsmrslv = true);

  // in redundant
  bool removed(CRef cr);
  // adjust simplifyAll occasion
  long curSimplify;
  uint64_t nbconfbeforesimplify;
  int incSimplify;
  
  //uint64_t nbcollectfirstuip, nblearntclause, nbDoubleConflicts,
  //    nbTripleConflicts;
  vec<int> pathCs;
  CRef propagateLits(vec<Lit>& lits);
  //uint64_t previousStarts;
  //vec<Lit> involved_lits;
  //bool DISTANCE;

  vec<CRef> usedClauses;

  //  bool simplifyUsedOriginalClauses();

  void simplifyConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                              int& out_lbd, bool adjustScore = true);
  void attachSoftClause(CRef cr);
  void detachSoftClause(CRef cr, bool strict = false);
  void removeSoftClause(CRef cr);
  void removeSoftSatisfied(vec<CRef>& cs);
  void analyzeSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                           int& out_lbd);
  bool shortenSoftClauses(Lit p);
  vec<CRef> falseSoftClauses, softClauses;
  vec<int> falseSoftClauses_lim;
  uint64_t softConflicts, softLiterals;
  bool softConflictFlag;
  struct softWatcher {
    CRef cref;
    softWatcher(CRef cr) : cref(cr) {}
    bool operator==(const softWatcher& w) const { return cref == w.cref; }
    bool operator!=(const softWatcher& w) const { return cref != w.cref; }
  };

  /* struct softWatcherDeleted */
  /* { */
  /*     const ClauseAllocator& ca; */
  /*     softWatcherDeleted(const ClauseAllocator& _ca) : ca(_ca) {} */
  /*     bool operator()(const softWatcher& w) const { return ca[w.cref].mark()
   * == 1; } */
  /* }; */

  /* OccLists<Lit, vec<softWatcher>, softWatcherDeleted> softWatches; */
  int64_t hardWeight, solutionCost, totalWeight, UB = INT64_MAX;
  int weight;
  int instanceType, nbOriVars;
  int nbClauseReduce;
  void simpleAnalyzeSoftConflict(vec<Lit>& out_learnt);
  int falseSoftClausesRecord;
  bool WithNewUB;
  bool simplifyLearnt_local();

  int nbOrignalVars;

  // MaxACDC, C21 (16 Nov; the review's Q3.2): a timeout or an interrupt only
  // sets stopRequested (the signal handler in simp/Main.cc); search() calls
  // onStop at the top of its loop, a safe point, and onStop prints the report
  // and ends the run.
  volatile sig_atomic_t stopRequested = 0;
  void (*onStop)() = nullptr;

  // MaxACDC, C21 (17 Nov): the native constraints were removed (-acdc-fixed with the switches
  // that needed it, and -acdc-count; C04 to C16); their code is at the git tag acdc-fixed-last.

  // MaxACDC, C17/C18 (14 Nov; solver/PLAN.md, C18, step 3): with -acdc-encode
  // (working name), every variable that is not fixed at level 0 and not gone gets
  // its constraint of Lemma 2.4' (escapes for the hard clauses that contain the
  // negation of its preferred literal, terms from soft clauses of any length),
  // written once at the start as ordinary permanent clauses in its smallest exact
  // form: a unit, one clause, the plain family, Sinz's sequential counter or the
  // generalized totalizer, with auxiliary variables. No check runs: MaxCDCL's own
  // machinery handles the clauses. C18, step 6 (15 Nov): the auxiliary variables are
  // not decision variables; when nothing else is left to decide, pickBranchLit decides
  // the open ones with the value of their role (encCompNext). C21 (17 Nov; the review's
  // Q1.1): the functions are in core/AcdcEncode.cc, the hooks in core/Solver.cc.
  bool encOn = false;
  bool encDump = false;  // -acdc-encode-dump: print the level-0 literals, the constraints, the clauses
  uint64_t encSkipFixed = 0, encSkipGone = 0, encUnits = 0, encPref = 0, encCounting = 0;
  uint64_t encVoidCount = 0, encVoidAlo = 0, encFormPlain = 0, encFormSeq = 0, encFormGte = 0;
  uint64_t encClauses = 0, encLits = 0, encAux = 0, encEscAux = 0, encTermAux = 0;
  uint64_t encEscPair = 0, encEscChain = 0, encUnitClauses = 0;
  // C18, step 7c (15 Nov): the rounds of encInit, the escapes tested by unit propagation, the long
  // escapes left out in the last round (refuted), and the units from refuted binary escapes
  uint64_t encRounds = 0, encEscTests = 0, encEscDead = 0, encEscUnits = 0;
  // C51 (23 Nov): the escape tests' work in propagation ticks (s_ticks), with the safety net encEscTicksMax
  // (-acdc-esc-ticks; 0: none), past which no test starts; the escapes left untested by it (encEscSkipped) and
  // the longer escapes not tested since the gate drops their constraint whatever they give (encEscGated)
  uint64_t encEscTicks = 0, encEscTicksMax = 1000000000, encEscSkipped = 0, encEscGated = 0;
  // C51 (24 Nov): the seed of the tests' random order (-acdc-esc-seed), the yield below which a phase of tests
  // stops (-acdc-esc-yield, ticks per result; 0: never), the tests so left out and the phases stopped
  uint64_t encEscSeed = 1, encEscYield = 10000000, encEscStopped = 0, encEscStops = 0;
  // C51 (24 Nov): the phases switched from the random trial to the list's order (escPhase), and the escapes left out
  // as refuted in an earlier round (the records of core/AcdcEncode.cc)
  uint64_t encEscSwitches = 0, encEscCarried = 0;
  double encTime = 0;  // CPU seconds spent in encInit
  std::vector<Lit> encPendingUnits;  // the encodings' unit clauses until encInit sets them (C21: then freed)
  bool encInit();
  // C52 (27 Nov; notes/c52_design.md, option A): -acdc-encode-after. encInit runs on the problem MaxCDCL's search
  // solves, after its own simplification (initialization, after eliminate), and MaxCDCL simplifies again. That
  // problem is read by encReadInstance: the hard clauses MaxCDCL holds and, as soft clauses, the literals of
  // allSoftLits, each read back as its clause C when its definition p == C (createHardClausesFromLits) is intact.
  bool encAfter = false;
  std::vector<std::vector<Lit>> encReadSoft;  // the soft clauses read: C, or the unit soft clause p
  std::vector<CRef> encReadSkip;              // sorted: the clauses of the definitions read back (left out of H)
  std::vector<char> encReadVar;               // the soft literals read back: not variables of the problem read
  uint64_t encReadBack = 0, encReadUnit = 0, encReadChanged = 0, encReadHard = 0, encReadClauses = 0;
  void encReadInstance();
  // C53, step 1 (27 Nov; notes/c53_design.md): the preprocessing's steps, each with its CPU time, MaxCDCL's work
  // counters and the formula before and after it; one line `c prep {...}` when the search starts, in every
  // configuration (MaxCDCL alone too). The records only read: the search is the same. A snapshot counts the clauses
  // (one pass over `clauses`); its own CPU time is left out of the steps and given apart (prepOverhead).
  struct PrepSnap {
    double cpu = 0;
    uint64_t ticks = 0, sTicks = 0, lkTicks = 0, props = 0, sProps = 0, lits = 0;
    int64_t clauses = 0, vars = 0, fixed = 0, elim = 0, soft = 0, derived = 0;
    int64_t equiv = 0;  // C53, step 2c: the equivalences recorded (equivLits)
  };
  struct PrepStep {
    std::string name;  // C53, step 2b: a string, since the loop's steps are named by their round
    PrepSnap a, b;
  };
  std::vector<PrepStep> prepSteps;
  bool prepSoftMade = false;  // the soft literals exist (after addHardClausesForSoftClauses)
  bool prepOnly = false;      // -acdc-prep-only: stop when the search starts, after the line `c prep {...}`
  // C53, step 2 (27 Nov; notes/c53_design.md; the user: "yes"): -acdc-preprocess, the loop. Our units are set first
  // and our other clauses held back (encHold) until MaxCDCL's simplification is over (encReleaseHeld: a clause with an
  // eliminated variable is dropped, merged literals are substituted, fixed ones simplified). Step 2b (27 Nov; the
  // user: "We should stop the simplification loop only if all possible procedures don't yield anything ... progress
  // is any change on the formula that is allowed under the rules"): MaxCDCL's simplifications run until a whole round
  // changes nothing (prepFixpoint), with MaxCDCL's rules and without its work budgets; a change is any difference in
  // prepFingerprint. Step 2's four stops (the round cut, the literal rule, the subsumption's and the shortening's
  // yield stops) are gone.
  bool prepLoop = false;
  bool prepAudit = false;  // repeat every enabled loop procedure when the scheduler would stop
  bool encHold = false;
  std::vector<Lit> encHeldLits;
  std::vector<uint64_t> encHeldBeg;
  std::vector<uint32_t> encHeldLen;
  std::vector<int> encHeldOwner;
  uint64_t encHeldDropped = 0, encHeldSat = 0, encHeldSubst = 0, encHeldAdded = 0, encHeldUnits = 0,
           encHeldEmpty = 0;
  // C53, step 2b: the loop's change test (two formulas are the same when every field is), its rounds, the
  // elimination's calls and sweeps, and MaxCDCL's allowance at its first call (kept for the loop's later calls)
  struct PrepFp {
    int64_t fixed = 0, elim = 0, equiv = 0, clauses = 0;
    uint64_t hash = 0;
    bool operator==(const PrepFp& o) const {
      return fixed == o.fixed && elim == o.elim && equiv == o.equiv && clauses == o.clauses && hash == o.hash;
    }
  };
  PrepFp prepFingerprint();
  PrepFp prepFpViv;  // the formula as the shortening's last run left it
  // C53, step 2c (28 Nov; the user: "Aren't our constraints used from the beginning?!? ... This is what the paper is
  // all about!!!", then "work towards the goal to obtain maximum simplification"): with -acdc-encode our encoder is a
  // procedure of the loop. At the current place it sets its units and, by -acdc-prep-clauses, writes its clauses at
  // once (0), writes them after the loop on the final formula and runs the loop again (1), or holds them back and
  // releases them after the loop, then runs the loop again (2, step 2's way). In every round the loop runs it again,
  // its units only (encUnitsOnly: the rounds of encInit, nothing written), on the formula read back
  // (encReadInstance), when the formula changed since its last run.
  int prepClauses = 2;
  bool encUnitsOnly = false;
  bool encUnitsLong = true;  // -acdc-prep-esc-long: in a run of the units only, the long escapes are tested too
  // -acdc-prep-plain (C53, step 2c, a research switch): parts of the loop as MaxCDCL runs them, to find which part
  // changes the search: 1 the elimination once, as MaxCDCL's (one sweep, its budgets); 2 the shortening of clauses at
  // its place with MaxCDCL's budget and never again; 4 no runs of the encoder in the loop; 8 no probing in the loop;
  // 16 the shortening leaves our clauses as they are
  int prepPlain = 0;
  bool prepElimDone = false;
  PrepFp prepFpEnc;  // the formula as the encoder's last run in the loop left it
  PrepFp prepFpProbe;  // the formula as the probing's last run in the loop left it (failedLiteralDetection)
  uint64_t prepEncRuns = 0;
  bool prepFixpoint();
  int prepRounds = 0, prepElimCalls = 0, prepGrowLimit = -1;
  uint64_t prepElimSweeps = 0;
  // C53, step 2c: the elimination's sweeps after the first test only the variables whose clauses changed in the sweep
  // before (prepDirty, collected where MaxCDCL updates its heap and adds a resolvent); when such a sweep changes
  // nothing, a full sweep confirms the end. prepElimFull counts the full sweeps.
  bool prepDirtyOn = false;
  std::vector<char> prepDirtyMark;
  std::vector<Var> prepDirty;
  uint64_t prepElimFull = 0;
  void prepMarkDirty(Var v) {
    if ((size_t)v >= prepDirtyMark.size()) prepDirtyMark.resize((size_t)v + 1, 0);
    if (!prepDirtyMark[v]) {
      prepDirtyMark[v] = 1;
      prepDirty.push_back(v);
    }
  }
  bool elimCandidate(Var v);
  void buildElimHeapFrom(std::vector<Var>& vs);
  void encAttach(vec<Lit>& ps, int owner);
  bool encReleaseHeld();
  double prepOverhead = 0;    // CPU time of the snapshots
  PrepSnap prepSnap();
  void prepBegin(const char* name);
  void prepEnd();
  void prepPrint();
  // C21 (17 Nov; the review's Q1.1): encInit computes the constraints as a list of EncC (defined in
  // core/AcdcEncode.cc); encSelect applies C20's delay gate and budget to the list, and
  // encWriteDummies writes the inert clauses of -acdc-dummy-long.
  struct EncC;
  int64_t encDelayBase(const EncC& c) const;  // C51: a constraint's delay without its escapes
  // C46 (22 Nov): S, the soft clauses, since the constraints' long terms are indices into it
  void encSelect(std::vector<EncC>& cs, const std::vector<std::vector<Lit>>& H,
                 const std::vector<std::vector<Lit>>& S, int n, std::vector<int>& dummyLens, double budget,
                 bool ns);
  void encWriteDummies(const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S, int n,
                       const std::vector<int>& dummyLens);
  bool encGone(Var v);  // eliminated or substituted by MaxCDCL: encInit gives it no constraint
  void encPrint();
  void encAddClause(vec<Lit>& ps);
  Lit encNewAux(bool roleTrue, char kind);
  // C18, step 7b (15 Nov): encInit writes its clauses into a buffer first (encBuffering), with
  // the auxiliary variables numbered there only (encAuxLo, encAuxLo + 1, ... in the order made;
  // encVirtRole: role value true; encVirtKind: 'e' escape, 'c' chain link, 't' term, 'k' counter).
  // encInline writes out every one that MaxCDCL's elimination would remove (encVirtGone), and
  // encFlush makes the others solver variables, contiguous from encAuxLo, and adds the clauses.
  // encFlush releases the buffer and (C21, 17 Nov; the review's Q4.9) the three encVirt arrays.
  bool encBuffering = false;
  std::vector<char> encVirtRole, encVirtKind, encVirtGone;
  std::vector<Lit> encBufLits;
  std::vector<uint64_t> encBufBeg;
  std::vector<uint32_t> encBufLen;
  std::vector<char> encBufDead;
  uint64_t encInlineEsc = 0, encInlineChain = 0, encInlineTerm = 0, encInlineCounter = 0;
  // C47 step 2: c0 and a0 limit it to the buffer's clauses and auxiliary variables from there (encTrialSize)
  void encInline(uint64_t otherClauses, uint64_t otherVars, size_t c0 = 0, size_t a0 = 0);
  void encFlush();
  // C47 step 2 (23 Nov; solver/PLAN.md, C47; the user: "Yes, start C47 step 2 with the code and checks"):
  // -acdc-budget-measure=1 sizes each candidate after the inlining, by formula (bound 0 without escapes; set
  // covering's non-strict shape) or written alone into the buffer, inlined and removed again (encTrialSize),
  // orders the candidates by their literals, and keeps one while the clauses and literals it adds fit in the
  // budget times the formula's clauses and literals; a clause without auxiliary variables that a kept
  // constraint has written already (encWritten) adds nothing; 0 is C20's estimate. -acdc-dedup writes each
  // identical clause once (encFlush). Both off by default.
  int encMeasure = 0;
  bool encDedup = false;
  bool encInTrial = false;  // encTrialSize is writing a candidate: no records of -acdc-use
  uint64_t encBudgetUsedLits = 0, encNsUsedLits = 0, encDupSkipped = 0;
  uint64_t encSizedAlone = 0, encSizedFormula = 0, encTooBig = 0;
  // the escape of each hard clause and position (encWriteEscapes). C51 (24 Nov): an entry only for the clauses with
  // escapes, freed once the constraints are written; until C51 one (mostly empty) vector per hard clause, kept
  // through the search (0.24 GB on a 217 MiB exploit-synthesis file of 10.1 million hard clauses).
  std::unordered_map<int, std::vector<Lit>> encEscLit;
  // C51 (24 Nov): the clauses and variables of the chain links that encWriteEscapes no longer makes, for encInline's
  // test of the ratio of clauses to variables, which counted them until C51
  int64_t encChainExtraClauses = 0, encChainExtraVars = 0;
  struct EncWritten;
  EncWritten* encWritten = nullptr;
  EncWritten* encDirectSeen = nullptr;  // the clauses encWriteDirect has written (while encInit writes)
  std::vector<uint64_t> encSoftHash;     // the soft clauses' hashes, for encWriteDirect
  void encWriteDirect(const EncC& c, const std::vector<std::vector<Lit>>& S);
  void encWriteEscapes(const std::vector<const EncC*>& cs, const std::vector<std::vector<Lit>>& H);
  void encWriteOne(const EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S);
  void encTrialSize(const EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S,
                    uint64_t otherClauses, uint64_t otherVars, uint64_t& cl, uint64_t& lits,
                    std::vector<Lit>& freeLits, std::vector<uint32_t>& freeLen);
  // C20 (16 Nov): -acdc-use=<file> with -acdc-encode counts the uses of each clause of ours, and
  // each clause knows the constraint it belongs to (solver/PLAN.md, C20). encCurOwner is the index in
  // encCons of the constraint whose clauses encInit writes, -1 for a clause several share (an escape
  // chain); encBufOwner follows the buffer, a resolvent of encInline takes a parent's owner, and
  // encAddClause registers each clause with useAdd. The counters only read the solver's state.
  // C21 (17 Nov; the review's Q4.9): encCons, encCurOwner and encBufOwner are filled only with
  // -acdc-use (useOn), whose counters are their only readers; without it encCurOwner stays -1.
  struct EncCon {
    Lit pref;
    int bound, nTerms, weight;  // the bound and the weights after dividing by their gcd
    int form;                   // -1 one clause, 0 plain, 1 sequential counter, 2 totalizer
    int nEsc;
    bool ns;  // C33: the non-strict constraint of the non-preferred literal (an N line in the use file)
  };
  std::vector<EncCon> encCons;
  int encCurOwner = -1;
  std::vector<int> encBufOwner;
  uint64_t encFormulaHard = 0, encFormulaSoft = 0;  // the clauses the constraints are computed from
  // C20, step 3 (16 Nov): -acdc-budget=<k> keeps the constraints with the smallest encodings, as
  // estimated before writing (the chosen form, the terms, the escapes as pairs), until the estimates
  // reach k times the clauses of the formula the constraints are computed from; 0 keeps all. Leaving a
  // constraint out is safe: the optimal assignment of Lemma 3.1 satisfies any subset of them.
  double encBudget = 0;
  uint64_t encBudgetKept = 0, encBudgetDropped = 0, encBudgetUsed = 0;
  // C20, step 4 (16 Nov): a strength gate and an order. The delay of a constraint is the number of
  // literals to set before it can act: its bound (after dividing by the gcd of the weights) + 1 + its
  // escapes for a counting constraint, its escapes for one clause. -acdc-max-delay=<D> leaves out the
  // constraints with a larger delay (-1: none); -acdc-order-delay fills the budget by delay, then by the
  // estimated size, instead of by size; a constraint that does not fit is skipped (first fit).
  int encMaxDelay = -1;
  bool encOrderDelay = false;
  // C43 (21 Nov): -acdc-orient-short orients each variable by its unit and binary soft clauses only, MaxACDC's
  // rule until then; by default every soft clause of two or more literals counts (encInit)
  bool encOrientShort = false;
  uint64_t encGateDropped = 0;
  // C20, step 5 (16 Nov): -acdc-order-degree=<1|-1> orders the candidates, after the delay, by the mean
  // degree of their variables in the short hard clauses (2 literals weigh 1, 3 literals 1/2): 1 the highest
  // first (constraints that augment the hard clauses' propagation), -1 the lowest first (constraints on
  // variables the hard clauses leave alone); 0 off. Without hard clauses every degree is 0, so the order
  // falls back to the size and the variable's number.
  int encOrderDegree = 0;
  int encDelayBound = -1;  // the gate's bound in use (for the counters)
  // C20, step 6 (16 Nov; the user: "when there are no hard clauses, we will simply break ties arbitrarily. But
  // then we might be a little more generous"): -acdc-gate-hard-only applies the delay gate and the order by
  // delay only when the formula the constraints are computed from has hard clauses; without them the budget
  // is filled by size (ties by the variable's number), as -acdc-budget alone.
  bool encGateHardOnly = false;
  // C20 (16 Nov), a control for MANN_a45 (the user: "If we add the same number of clauses all with dummy
  // variables that would never fire, would we observe the same effect?"): -acdc-dummy-long writes, for
  // each one-clause constraint the delay gate leaves out, an inert clause of the same length: a hard
  // clause of the formula plus random literals over other unassigned variables (fixed pseudo-random
  // sequence). It contains a hard clause, so whatever it forces, that hard clause forces too.
  bool encDummyLong = false;
  uint64_t encDummies = 0;
  // With -acdc-dummy-model=<file> (the "v" line of an optimal solution) the inert clauses are instead L random
  // literals over distinct unassigned variables, one of them true in that solution: not implied by the
  // formula, so MaxCDCL's start keeps them (a clause containing a hard clause is removed as implied), and
  // the optimum stays the same, since that solution satisfies them.
  std::string encDummyModel;
  // C33 (19 Nov; the user: "yes, start the design", then "Yes please"): -acdc-nonstrict gives every variable,
  // besides Lemma 2.4''s strict constraint of its preferred literal l_v, the non-strict constraint of -l_v: on
  // the branch l_v = 1, setting v to -l_v must not satisfy strictly more soft clauses, unless it falsifies a
  // hard clause. The same construction with the bound one higher; exact together with any subset of the
  // strict ones (the optimum of Lemma 3.1 is optimal, so no feasible flip of it gains; notes/c33_design.md).
  // -acdc-nonstrict-budget=<k> selects them by the same gate and order within k times the formula's clauses,
  // apart from -acdc-budget; 0 keeps all. Counters: built (the last round), void, units (the fixed kind, set
  // at level 0 between rounds), kept, dropped by the budget, the budget used, dropped by the gate.
  bool encNs = false;
  double encNsBudget = 0;
  // MaxACDC, C39 (20 Nov; notes/c39_design.md): -acdc-trial=<seconds> with -acdc-trial-observe. Step 1:
  // encInit computes and writes the constraints as usual but keeps them dormant. No round sets a literal
  // at level 0 (the round's units are kept, and the constraints are those of the first round), and
  // encAddClause stores the clauses here instead of giving them to MaxCDCL. The auxiliary variables
  // are numbered from encAuxLo but not made solver variables, the escapes are not tested by propagation,
  // and the last phase of decisions is off. So MaxCDCL's search runs as without the constraints.
  double encTrial = 0;           // the trial's CPU seconds; 0: off
  bool encTrialObserve = false;  // never attach the dormant constraints (C39, steps 1 to 3)
  int encWarm = 0;  // root checkpoint: 1 stays plain, 2 activates, 3 reads a controller decision
  uint64_t encWarmConflicts = 0;
  bool warmFingerprint = false;  // optional matched-replay validation scan
  bool encWarmDecided = false;
  uint64_t warmInputWidths[2][11] = {};  // soft/hard, width 10 includes longer clauses
  int warmInputVars = 0;
  double encWarmStartWall = 0;
  double warmObservationCpu = 0;
  struct WarmObservation {
    uint64_t samples = 0, checked = 0, unknown = 0, unit = 0, broken = 0, reads = 0;
  };
  WarmObservation warmFailed, warmOpen;
  uint64_t warmBranches = 0;
  void warmSample(WarmObservation& observation);
  void warmOpenNode() {
    ++warmBranches;
    if (warmOpen.samples < 16 && warmBranches == (uint64_t(1) << warmOpen.samples)) warmSample(warmOpen);
  }
  static double warmWallTime();
  void warmPrintFeatures() const;
  uint64_t warmStateHash();
  void warmPrintCheckpoint();
  bool trialActivateAtRoot();
  void trialDiscardAtRoot();
  bool encDormant() const { return encTrial > 0 || (encWarm && !encWarmDecided); }
  std::vector<std::vector<Lit>> encDormClauses;  // the dormant clauses of two or more literals
  std::vector<Lit> encDormUnits;  // the dormant units: the first round's fixed literals, the encodings' units
  // C39, step 2: the conflict check. encInit keeps the definitions of the dormant constraints (EncT: as
  // EncC, with the rest R of each escape's hard clause). At every conflict of the trial, trialConflict
  // reads the assignment and counts the conflicts whose assignment already breaks one of them: pref false,
  // every escape false for sure (a literal of R true), and the weight of the true terms above the bound.
  // It counts by stretch: the opening's caps that failed, the cap still open, and the stretch under the
  // last upper bound after the opening. For each such conflict it records how many decision levels earlier
  // the earliest broken constraint became certain. It only reads, so the search stays MaxCDCL's.
  // trialPrint writes the line `c acdc-trial {...}` at the end of the trial or of the run.
  struct EncT {
    Lit pref;
    int bound;
    std::vector<std::pair<Lit, int>> lits;          // one-literal terms, with weights
    std::vector<std::vector<Lit>> conj, disj, esc;  // [D = 0], [E = 1], and the escapes' rests R
  };
  std::vector<EncT> encTrialCons;
  std::vector<Lit> encTrialFix;  // the first round's fixed literals: constraints "pref" with no term
  std::vector<uint32_t> trialConsBroken;  // per constraint, the conflicts whose assignment breaks it
  std::vector<uint64_t> trialSaved;       // the conflicts by levels saved, the last entry 63 or more
  bool trialOver = false, trialPrinted = false;
  uint64_t trialConfl = 0, trialBroken = 0, trialFailedConfl = 0, trialFailedBroken = 0;
  uint64_t trialCapConfl = 0, trialCapBroken = 0, trialSegConfl = 0, trialSegBroken = 0, trialReads = 0;
  int64_t trialCapUB = -1, trialSegUB = -1;
  double trialEnd = 0;  // the CPU time at which the trial ended
  void trialConflict();
  void trialPrint();
  // C39, step 3: lookahead probes in copies of the process (the user: "Can't we simply have a sample of
  // simulations for the lookahead?"). At a sample of the nodes, spaced in CPU time, trialProbeStart forks
  // just before MaxCDCL's lookahead. One copy (trialChild) attaches the dormant clauses at the node, with
  // its own auxiliary variables, propagates and runs MaxCDCL's lookahead with them; the control runs the
  // same lookahead without them. Each exits with how the node ended: 1 a dormant clause false at the node,
  // 2 closed by propagation, 3 closed by the lookahead, 0 still open. trialProbeEnd counts the probe only
  // where MaxCDCL's own lookahead then runs and leaves the node open (the control should then be open too).
  // The live search waits for the copies and stays MaxCDCL's, since a copy has its own memory. Forked after
  // the lookahead instead, the copy met the failed lookahead's cores, and MaxCDCL's analysis stopped at its
  // asserts. The counts follow the stretches of the conflict check.
  int encTrialProbes = 0;  // the probes aimed at during the trial; 0: none
  bool encTrialControl = false;  // -acdc-trial-control: also fork the control (off since the user's yes, 20 Nov)
  double trialNextProbe = 0;
  static const int TK = 5;  // [0] probes, [1] broken at the node, [2] propagation, [3] lookahead, [4] open
  // [0] with the dormant clauses, [1] the control: the same copy and lookahead without them
  uint64_t trialPFailed[2][TK] = {}, trialPCap[2][TK] = {}, trialPSeg[2][TK] = {}, trialPAll[2][TK] = {};
  int64_t trialPCapUB = -1, trialPSegUB = -1;
  uint64_t trialProbeFail = 0, trialProbeFailM[2] = {};  // probes lost; copies that failed, by kind
  uint64_t trialProbeSkip = 0;  // probes not counted: MaxCDCL closed the node itself or skipped its lookahead
  bool trialPending = false;
  int trialPendCodes[2] = {0, 0};
  uint64_t trialPendLK = 0;
  void trialProbeStart();
  void trialProbeEnd(bool open);
  // C39, step 3b (the user: "Yes, go ahead"): the subtree of each counted probe. trialProbeEnd records the
  // node's decision level and the conflict count; when MaxCDCL backtracks above that level (cancelUntil,
  // cancelUntilBeginning: trialBacktrack), the subtree is finished and its size is the conflicts spent in it.
  // trialPrint weighs each probe by that size (a subtree still open, or cut by a restart, counts so far).
  struct TrialRec {
    int level;
    uint64_t c0;
    int k;         // the outcome with the constraints: 1 to 3 closed, 4 open
    bool opening;  // taken in the opening, under the cap ub
    int64_t ub;
    int64_t size;  // -1 while the subtree is open
  };
  std::vector<TrialRec> trialRecs;
  std::vector<int> trialOpenRecs;  // the open subtrees, by increasing level
  void trialBacktrack(int level);
  int trialFork(bool attach);  // a copy that runs trialChild; its outcome, or -1
  int trialChild(bool attach);
  uint64_t encNsBuilt = 0, encNsVoid = 0, encNsUnits = 0, encNsKept = 0, encNsDropped = 0, encNsUsed = 0;
  uint64_t encNsGateDropped = 0;
  // C18, step 6: the last phase of decisions. The auxiliary variables are encAuxLo,
  // encAuxLo + 1, ..., created contiguously by encInit; encAuxNeg[i] is 1 when the role
  // value of encAuxLo + i is false. The variables before encCompCursor are assigned
  // (cancelUntil and cancelUntilBeginning reset it). encCompLevel is the decision level
  // of the first decision of the last phase, or -1.
  Var encAuxLo = 0;
  std::vector<char> encAuxNeg;
  int encCompCursor = 0;
  int encCompLevel = -1;
  uint64_t encCompDecisions = 0, encCompConflicts = 0, encCompMissed = 0;
  Lit encCompNext();
  bool encInComp() const { return encCompLevel >= 0 && decisionLevel() >= encCompLevel; }
  // C18, step 7 (15 Nov): a clause of ours (ca[cr].acdc(), set by encAddClause) longer than
  // fSbsmLimit is not a candidate of MaxCDCL's subsumption (subsumeClauses, simplesubsumeClauses):
  // neither removed nor strengthened. Counted by encSbsmSkipped.
  uint64_t encSbsmSkipped = 0;
  bool acdcSkipSbsm(CRef dr) {
    const Clause& d = ca[dr];
    if (!d.acdc() || d.size() <= fSbsmLimit) return false;
    encSbsmSkipped++;
    return true;
  }
  // C18, step 7a (15 Nov): our auxiliary variables are not candidates of MaxCDCL's elimination by
  // resolution (buildElimHeap), at the end of its initialization or during the search; the original
  // variables are candidates as before. encElimSkipped counts the candidate slots skipped, summed
  // over the calls of buildElimHeap (one per round of each elimination).
  uint64_t encElimSkipped = 0;
  bool encIsAux(Var v) const {  // C39: none in the dormant mode, where these numbers are not solver variables
    return encOn && !encDormant() && v >= encAuxLo && v < encAuxLo + (Var)encAuxNeg.size();
  }
  // C15, step 1 (13 Nov): the uses of the clauses written at the start
  // (-acdc-use=<file>, with -acdc-encode; solver/PLAN.md, C15 and C20).
  // The counters only read: the search is the same with and without them
  // (core/AcdcUse.cc). Each written clause gets a number; its CRef is kept in
  // useClauses and moved by relocAll, and MaxCDCL changes clauses in place, so
  // the number follows a clause through the root steps.
  // C20 (16 Nov): with -acdc-encode, USE_LK_FORCED counts the original literals a clause forces in
  // the lookahead and USE_LK_AUX the auxiliary ones; USE_MS_FORCED and USE_MS_AUX the same in the
  // search (uncheckedEnqueue). USE_MS stays the clause's part in the search's conflict analyses.
  enum { USE_MS = 0, USE_LK_FORCED, USE_LK_CORE1, USE_LK_CORE2, USE_LK_CUT, USE_LK_AUX, USE_MS_FORCED, USE_MS_AUX,
         USE_KINDS };
  std::string useCountPath;  // -acdc-use=<file>; empty: off
  bool useOn = false;
  struct UseClause {
    CRef cr;               // CRef_Undef once removed
    Lit pref;              // l_v
    int bound, nTerms;     // b_v and the number of terms of C(l_v)
    std::vector<Lit> lits; // the clause as written
    char removedAt;        // '-' alive, 'r' removed at the root, 's' in the search
    int rootSize;          // its size when the search starts (0: removed at the root)
    uint64_t cnt[USE_KINDS];
    uint64_t callStamp;    // the lookahead call in which it was last seen
  };
  std::vector<UseClause> useClauses;
  // C39 part 2 (25 Nov): a clause's number from its CRef through our clauses' CRefs in increasing order
  // and their numbers; until then an array over the whole clause arena (on circuit-debugging about 300 MB).
  // A clause without our flag is not looked up.
  std::vector<CRef> useMapCr;
  std::vector<int> useMapId;
  void useMapRebuild();
  std::vector<int> useCallIds;       // the clauses in the contradictions of the current call
  uint64_t useCalls = 0, useCuts = 0;
  bool useSearchStarted = false;
  inline int useIdOfCRef(CRef cr) const {
    if (cr == CRef_Undef || !ca[cr].acdc()) return -1;
    auto it = std::lower_bound(useMapCr.begin(), useMapCr.end(), cr);
    return (it != useMapCr.end() && *it == cr) ? useMapId[it - useMapCr.begin()] : -1;
  }
  inline void useCount(CRef cr, int kind) {  // one use of the clause cr, if it is a clause of ours
    int id = useIdOfCRef(cr);
    if (id < 0) return;
    UseClause& u = useClauses[id];
    u.cnt[kind]++;
    if ((kind == USE_LK_CORE1 || kind == USE_LK_CORE2) && u.callStamp != useCalls) {
      u.callStamp = useCalls;
      useCallIds.push_back(id);
    }
  }
  void useAdd(CRef cr, Lit pref, int bound, int nTerms, const vec<Lit>& ps);  // in encAddClause
  void useReloc(ClauseAllocator& to);  // in relocAll
  // initialization() saves the clauses that cancelUntilBeginning rebuilds, in
  // the order of `clauses`, after each failed try: the position of each clause
  // of ours at the save gives its new CRef after the rebuild.
  std::vector<int> useSavedPos;
  void useSave();     // in initialization, after the save
  void useRestore();  // in cancelUntilBeginning, after the rebuild
  void useSearchStart();               // the root steps are over: mark the clauses they removed
  inline void useCallBegin() { useCalls++; useCallIds.clear(); }
  void useCallEnd();                   // the call ended in a conflict (a UB-cut)
  void useWrite();                     // at the end of the run, in encPrint
  bool hookOn = false;  // = useOn: the clause-use hooks of the search and the lookahead
  inline void clauseUse(CRef cr, int kind) {
    if (useOn) useCount(cr, kind);
    if (dropOn) dropCount(cr, kind);  // C39 part 2
  }
  // C39 part 2 (25 Nov; notes/c39_drop_design.md): the measures and decisions of the drop rule.
  // -acdc-drop-observe computes them at checks on a clock of MaxCDCL's propagation ticks, prints them
  // (c acdc-drop lines) and drops nothing, so the search stays the same (core/AcdcUse.cc). A progress
  // event is a conflict of the search; a clause of ours takes part in it in the conflict's analysis or,
  // for a conflict from the lookahead's bound, in the contradictions of the call that found it. The rule
  // keeps its own table of our clauses (dropCls, 12 bytes each), not the records of -acdc-use.
  bool encOwners = false;        // the encoder records each clause's constraint (-acdc-use or -acdc-drop-observe)
  bool dropOn = false;           // the rule's measures run (-acdc-drop-observe)
  int64_t dropFirst = 0;         // -acdc-drop-first: the search's ticks before the first check
  double dropRatio = 2.0;        // -acdc-drop-ratio
  uint64_t dropMinEvents = 100;  // a check decides only with at least this many conflicts in its window
  uint64_t visAll = 0, visOurs = 0;  // clause reads in the propagation loops: all, and of our clauses
  bool dropInEv = false;         // inside a conflict's analysis in the search
  uint64_t dropEv = 0;           // that conflict's number
  uint64_t evOurs = 0, evGuard = 0, lastOursEv = 0, lastGuardEv = 0;  // conflicts with a clause of ours; with a guard
  // A clause of ours: its CRef (CRef_Undef while removed), og = 2 x its constraint's index + 1 if it
  // is a guard (it contains l_v), or -1 for a clause several constraints share, and its position in the
  // copy that initialization saves for the opening's rebuilds (-1: not saved). In increasing CRef order.
  struct DropCl {
    CRef cr;
    int og;
    int savedPos;
  };
  std::vector<DropCl> dropCls;
  std::vector<int> dropCallOg;    // the og of our clauses in the contradictions of the current lookahead call
  std::vector<int> dropPending;   // the same of a call that ended in a cut, for the conflict that follows
  std::vector<uint64_t> conCallStamp;  // per og: the call in which it was last added to dropCallOg
  uint64_t dropCallId = 0;
  bool dropCallShared = false;
  std::vector<uint64_t> conUses, conGuardUses, conStamp, conGuardStamp, conUses0, conGuardUses0;
  // C39 part 2 (26 Nov; the user: "But this accounts only for conflicts and not for unit propagations", then
  // "Yes, add the propagation share"): the original literals forced by propagation in the search and the
  // lookahead, all and by our clauses, and per constraint; auxiliary literals are cost, not use
  uint64_t forcedAll = 0, forcedOurs = 0, forcedAll0 = 0, forcedOurs0 = 0;
  std::vector<uint64_t> conForced, conForced0;
  // C39 part 2 (26 Nov; the user: "Let us rather collect features from such runs on which we can later fit a
  // model", then "Yes, add the features to the observe mode"): running totals printed at the search's start,
  // at each check and at the end (dropCounters), so that any window or ratio can be computed later: the
  // conflicts by kind (p a clause false, s the soft-conflict flag, l the lookahead's bound), and per analysis
  // the decision level of the conflict, the learnt clause's LBD and the level it backjumps to
  uint64_t dropKindP = 0, dropKindS = 0, dropKindL = 0, dropSumLevel = 0;
  uint64_t dropAnalyses = 0, dropSumLbd = 0, dropSumBt = 0, dropSolutions = 0, dropLbs = 0;
  inline void dropAnalysis(int lbd, int bt) {
    dropAnalyses++;
    dropSumLbd += (uint64_t)(lbd > 0 ? lbd : 0);
    dropSumBt += (uint64_t)(bt > 0 ? bt : 0);
  }
  void dropCounters(std::string& out);  // the running totals as a JSON object
  std::vector<int> conDroppedAt;  // the check at which the rule drops the constraint; -1: it stays
  uint64_t dropBase = 0, dropNext = 0, visAll0 = 0, visOurs0 = 0, ev0 = 0, evOurs0 = 0, evGuard0 = 0;
  int dropChecks = 0, dropAllAt = -1;
  inline uint64_t dropClock() const { return ticks + lk_ticks + s_ticks; }  // MaxCDCL's propagation work
  inline void dropVisit(const Clause& c) {
    visAll++;
    visOurs += c.acdc();
  }
  inline int dropOgOf(CRef cr) const {  // INT_MIN: not a clause of ours
    if (cr == CRef_Undef || !ca[cr].acdc()) return INT_MIN;
    auto it = std::lower_bound(dropCls.begin(), dropCls.end(), cr,
                               [](const DropCl& d, CRef c) { return d.cr < c; });
    return (it != dropCls.end() && it->cr == cr) ? it->og : INT_MIN;
  }
  inline void dropCount(CRef cr, int kind) {
    if (kind == USE_MS) {
      if (!dropInEv) return;
      const int og = dropOgOf(cr);
      if (og != INT_MIN) dropUse(og, dropEv);
    } else if (kind == USE_LK_CORE1 || kind == USE_LK_CORE2) {
      const int og = dropOgOf(cr);
      if (og == INT_MIN) return;
      if (og < 0) {
        if (!dropCallShared) dropCallOg.push_back(og);
        dropCallShared = true;
      } else if ((size_t)og < conCallStamp.size() && conCallStamp[og] != dropCallId) {
        conCallStamp[og] = dropCallId;
        dropCallOg.push_back(og);
      }
    }
  }
  inline void dropForced(Var v, CRef cr) {  // propagation forced v's literal with clause cr
    if (encIsAux(v)) return;
    forcedAll++;
    if (cr == CRef_Undef || !ca[cr].acdc()) return;
    forcedOurs++;
    const int og = dropOgOf(cr);
    if (og >= 0 && (size_t)(og >> 1) < conForced.size()) conForced[og >> 1]++;
  }
  inline void dropCallBegin() {
    dropCallId++;
    dropCallOg.clear();
    dropCallShared = false;
  }
  inline void dropCallEnd() {  // the call ended in a cut: its constraints belong to the next conflict
    dropPending.swap(dropCallOg);
    dropCallOg.clear();
  }
  void dropAdd(CRef cr, int owner, bool guard);  // in encAddClause
  void dropReloc(ClauseAllocator& to);           // in relocAll
  void dropSave();                               // in initialization, after the save
  void dropRestore();                            // in cancelUntilBeginning, after the rebuild
  void dropSearchStart();                        // the root steps are over
  void dropInit();
  void dropUse(int og, uint64_t ev);  // a clause with this og took part in conflict ev
  void dropEvent(char kind);          // the search counts a conflict of this kind (p, s or l)
  void dropCheck();                   // at level 0, once the clock has passed dropNext
  void dropPrintEnd();                // at the end of the run, in encPrint
  // C20 (17 Nov): -acdc-conflict-trail=<file> writes one line at every conflict of the search: its
  // number, its kind, the upper bound, the decision level and the value of each original variable
  // (core/AcdcUse.cc). It only reads, so the search is the same with and without it.
  FILE* trailOut = nullptr;
  void trailWrite(char kind);

  bool addHardClausesForSoftClauses();
  bool auxiVar(Var v);
  vec<Lit> falseLits;
  vec<int> falseLits_lim;
  int falseLitsRecord;
  int next_C_reduce;
  void reduceDB_core();

  // bool UBconflictFlag;
  uint64_t LOOKAHEAD, lk_propagations, nbLKsuccess, totalPrunedLB,
      totalPrunedLB2;
  Var falseVar;
  vec<CRef> hardSoftClauses;
  bool lookahead();
  bool lookahead_();
  CRef propagateForLK(bool further = false);
  bool uncheckedEnqueueForLK(Lit p, CRef from = CRef_Undef);
  //   vec<uint64_t> lookaheadCNT;
  vec<Lit> imply;
  bool redundantLit(Lit p);
  vec<Lit> lastConflLits, conflLits, initConflLits;
  //  Heap<VarOrderLt>    orderHeapAuxi;
  void insertAuxiVarOrder(Var x);
  vec<double> activityLB;
  double stepSizeLB;
  Var pickAuxiVar();
  // void bumpConflVars();
  //  vec<uint64_t> lastTested;
  vec<Lit> softLits, unitSoftLits, nonUnitSoftLits, allSoftLits;
  void removeLearntClauses();
  uint64_t subconflicts;  // to control iterative calls of search()
  int64_t objForSearch;
  int64_t fixedCostBySearch, derivedCost;
  void cancelUntilBeginning(int begnning);
  void checkSolution();
  bool checkSolution_();
  bool feasible;
  int64_t infeasibleUB;
  bool findConflictSoftLits();
  vec2<Lit, vec<Lit> > conflictLits;
  void addConflictLit(Lit p, Lit q);
  Lit createHardClausesFromLits(vec<Lit>& lits);
  int simplelookahead();

  vec<int> softVarLocked;
  // vec<int> inConflict;
  vec<int> unLockVars;
  vec<int> unLockVars_lim;
  int unLockVarsRecord;
  //  uint64_t relaxedCost;

  // void harden();
  vec<CRef> hardens;
  int hardenLevel;
  CRef lPropagate();
  unsigned int nbHardens;
  uint64_t fixedByHardens;
  vec<Var> unlockReason;
  bool constraintRelaxed;

  Var newAuxiVar(bool sign = false);
  void reduceHardens();
  int staticNbVars;
  bool dynVar(Var v);
  bool detectInitConflicts();
  vec<Var> dynVars;
  void collectDynVars();
  void cleanClausesForNewVars(vec<CRef>& cs);
  int64_t initUB, initLB;
  /* int setCounter(CRef cr);
  int countCommunLiterals(CRef cr);
  void splitClauses(vec<CRef>& cs);
  void identifyClausesToSplit(vec<CRef>& cs); */
  /*  bool softLearnt;
   vec<CRef> softLearnts, hardLearnts;
   uint64_t nbSavedLits; */

  uint64_t savedLOOKAHEAD, savednbLKsuccess;

  void copyInitConflicts(int& nbIsets);
  void simpleuncheckedEnqueueForLK(Lit p, CRef from = CRef_Undef);
  CRef simplepropagateForLK();
  void simplelookbackResetTrail(CRef confl, bool fromFalseVar);
  // vec<Var> unlockReasonForLK;
  int seeUnlockLits(Var v, int falseVar, vec<Lit>& unlockLits);
  int tier2_lbd_cut;

  int coreLimit, coreInactiveLimit, tier2Limit, tier2InactiveLimit;

  void getAllUIP(vec<Lit>& out_learnt, int& out_btlevel, int& out_lbd);

  // bool hardenEnable;

  /* Var simplePickAuxiVar(); */
  /* void moreHarden(); */

  uint64_t quasiSoftConflicts;

  void hardenFromQuasiSoftConflict(vec<Lit>& toHarden);
  void hardenFromQuasiSoftConflict();
  uint64_t fixedByQuasiConfl;
  void analyzeQuasiSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                int& out_lbd);

  // void simplifyQuasiConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
  // int& out_lbd);

  // ======================= Cardinality constraints =======================

  // return true if the current state of the solver allows to add cardinality
  bool shouldAddCardinalityConstraints(int& nbFalse);
  void addConstraint1(vec<Lit>& ps, int k);
  void addCardinalityConstraintsClauses(int k, int n);
  bool addCardinalityConstraints();
  bool addCardinalityConstraints(vec<Lit>& activeSoftLits, int k);
  // if n keeps unchanged and k decreases, reuse the last encoding
  bool reuseLastEncoding(int oldn, int k, int& oldk, int k4card);
  void cleanLastEncoding();

  // the cardinality constraint is encoded into clauses
  vec<CRef> cardinalityC;
  // return the new auxi var for encoding cardinality constraint
  Var newAuxiVarForCardinality();

  // try to keep the order of the soft lits in the original problem
  // it should have the same size as allSoftLits
  vec<Lit> allSoftLitsForCardC;
  // save the unassigned soft lits before adding cardinality constraints
  vec<Lit> activeSoftLits;
  // the order of the soft lits in activeSoftLits
  vec<int> softVarsOrd;
  // save the auxi vars for encoding cardinality constraint
  vec<Var> sinzVars;
  int getSindex(int i, int j, int n);

  Var getSinzVar(int i, int j, int k);

  void mapVars2SinzIndex(int k, int n);

  struct SinzIndex {
    int i;
    int j;
  };

  static inline SinzIndex mkSinzIndex(int i, int j) {
    SinzIndex s = {i, j};
    return s;
  }

  vec<SinzIndex> sinzVarsInd;
  // return the sinz index of the input var
  inline int getSinzOrdFromDynVar(Var v) { return v - staticNbVars; }

  // the current cardinality constraint is sum_{i=1}^n x_i <= k
  int sinzK, sinzN;
  // the difference between curK and sinzK?
  int curK;
  CRef sinzReasoningForSoftLit(Lit p);
  CRef sinzReasoningForDynLitFalse(Lit p);
  CRef sinzReasoningForDynLitTrue(Lit p);

  CRef createNattachClause(vec<Lit>& ps, bool learnt, uint32_t learntType,
                           vec<CRef>& cs);
  void addCardLits(vec<Lit>& out_learnt, int& btLevel, int& lbd);

  // ========================================================================

  int pureSoftConfl;

  vec<CRef> isetClauses;
  int lookaheadForRestart();
  int rootNbIsets;

  // void hardenForRestart(int nbIsets, int trailRecord);
  void updateIsetLock(int savedFalseLits);

  double avgAct(vec<CRef>& cs, int& nb0);

  void resetConflicts_(int nbIsets);

  void reduceClause(CRef cr, int pathC);
  int nbFlyReduced;

  void addCardinalityConstraintsMTO(vec<Lit>& activeSoftLits, int k);
  void nLevelsMTO(vec<Lit>& x, int lIndex, int m, vec<Lit>& result);

  inline bool bitIsSet(int x, int pos) { return 1 & (x >> pos); }

  void fixByLookahead(vec<Lit>& out_learnt);
  uint64_t nbFixedByLH;
  CRef LHconfl;

  void simplelookback(CRef confl, Var falseVar, vec<Lit>& lits);
  bool learnIsetClause(CRef confl, Var falseVar, vec<Lit>& ps);

  struct VarOrderGt {
    const vec<double>& activity;
    bool operator()(Var x, Var y) const { return activity[x] > activity[y]; }
    VarOrderGt(const vec<double>& act) : activity(act) {}
  };

  Heap<VarOrderGt> orderHeapAuxi;

  Lit binConfl[2];
  CRef binConflCRef;

  void updateClauseUse(CRef confl);
  bool failedLiteralDetection();
  vec<Var> testedVars;

  vec<Lit> involvedLits;
  vec<char> involved;

  void cancelUntilTrailRecord1();
  /* void cancelUntilTrailRecord2(); */

  void cancelUntilTrailRecord2(Lit p, int& nbeq, int& nbSoftEq);
  vec<Lit> rpr;
  Lit getRpr(Lit p);
  int feasibleNbEq, nbEqUse, nbSoftEq;
  // void eliminateEqLit(vec<Lit>& out_learnt, int& out_btlevel, int&
  // out_lbd);
  bool eliminateEqLit(CRef cr, Var v, Var targetV);
  bool eliminateEqLits_(int& debut);
  bool eliminateEqLits();
  bool moreEliminateEqLits();
  bool cleanClause(CRef cr);
  vec<Lit> equivLits;
  vec<Lit> tmpLits;
  vec<CRef> savedOriC;
  vec<CRef> shortens;
  bool eliminateEqLitFromOriC(CRef cr);
  void assignEquivLit(Lit q, lbool val);
  int prevEquivLitsNb, prevNbSoftEq;
  //  int64_t myDerivedCost;
  bool extendEquivLitValue(int debut, bool all);

  vec<Lit> impliedLits;

  vec<CRef> subsumptionQueue;
  // Temporaries:
  //
  CRef bwdsub_tmpunit;

  struct ClauseDeleted {
    const ClauseAllocator& ca;
    explicit ClauseDeleted(const ClauseAllocator& _ca) : ca(_ca) {}
    bool operator()(const CRef& cr) const { return ca[cr].mark() == 1; }
  };

  OccLists<Var, vec<CRef>, ClauseDeleted> occurIn;

  void removeClauseFromOccur(CRef dr, bool strict = false);
  void collectClauses(vec<CRef>& clauseSet, int learntType = CORE,
                      bool toSubsume = false);
  bool simpleStrengthenClause(CRef cr, Lit l);
  bool subsumeClauses(CRef cr, int& subsumed, int& deleted_literals);
  bool backwardSubsume();
  void purgeClauses(vec<CRef>& cs);
  bool cleanClauseAnyWhere(CRef cr);

  uint64_t optimal;

  struct LocalAct {
    CRef cr;
    double act;
    //  LocalAct(CRef cr_, double act_) : cr(cr_), act(act_) {}
  };

  inline LocalAct mkLocalAct(CRef cr_, double act_) {
    LocalAct la;
    la = {cr_, act_};
    return la;
  }

  vec<LocalAct> localActivity;
  vec<int> localIndex;
  void sortClausesByVarActs(vec<CRef>& cs, vec<double>& activity,
                            unsigned learntType);

  struct localAct_lt {
    // vec<int>& localIndex;
    vec<LocalAct>& localActivity;
    localAct_lt(vec<LocalAct>& localActivity_)
        : localActivity(localActivity_) {}
    bool operator()(int i, int j) const {
      return localActivity[i].act < localActivity[j].act;
    }
  };

  vec<Lit> savedClauseLits, savedAllSoftLitsForCardC, savedAllSoftLits;
  std::vector<char> savedClauseAcdc;  // MaxACDC (C18, step 7): per saved clause, the acdc flag
  int nbCompSoftLitPairs;

  //   inline Lit simplesubsume(const Clause& c, const Clause& d);
  inline Lit subsume(const Clause& c, const Clause& d);

  uint64_t sbsmTtlg, sbsmAbsFail, allsbsm, smeq, s_ticks, ticks, lk_ticks;
  double totalsbsmTime, totalFLtime, totalelimTime;

  bool backwardSubsumeAndEliminateEqLits();

  vec<char> savedDecision;

  // inpreprocessing variable elimination
  bool eliminate(bool checkOcc = true);
  bool eliminate_();
  bool eliminateVar(Var v, int& savedTrailSize);
  void buildElimHeap();
  /* struct ElimLt { */
  /*   const vec<int>& n_occ; */
  /*   explicit ElimLt(const vec<int>& no) : n_occ(no) {} */

  /*   // TODO: are 64-bit operations here noticably bad on 32-bit platforms?
   * Could use a saturating */
  /*   // 32-bit implementation instead then, but this will have to do for
   * now.
   */
  /*   uint64_t cost  (Var x)        const { return
   * (uint64_t)n_occ[toInt(mkLit(x))] * (uint64_t)n_occ[toInt(~mkLit(x))]; }
   */
  /*   bool operator()(Var x, Var y) const { return cost(x) < cost(y); } */
  /* }; */

  struct ElimLt {
    const vec<double>& activity;
    explicit ElimLt(const vec<double>& act) : activity(act) {}

    /* // TODO: are 64-bit operations here noticably bad on 32-bit platforms?
     * Could use a saturating */
    /* // 32-bit implementation instead then, but this will have to do for
     * now.
     */
    /* uint64_t cost  (Var x)        const { return
     * (uint64_t)n_occ[toInt(mkLit(x))] * (uint64_t)n_occ[toInt(~mkLit(x))]; }
     */
    bool operator()(Var x, Var y) const { return activity[x] < activity[y]; }
  };

  /* struct ElimLt { */
  /*   const vec<double>& activity; */
  /*   const vec<int>& n_occ; */
  /*   explicit ElimLt(const vec<double>& act, const vec<int>& no) :
   * activity(act), n_occ(no) {} */
  /*   // explicit ElimLt(const vec<double>& act) : activity(act) {} */

  /*   /\* // TODO: are 64-bit operations here noticably bad on 32-bit
   * platforms? Could use a saturating *\/ */
  /*   /\* // 32-bit implementation instead then, but this will have to do for
   * now. *\/ */
  /*   //uint64_t cost  (Var x)        const { return
   * (uint64_t)n_occ[toInt(mkLit(x))] * (uint64_t)n_occ[toInt(~mkLit(x))]; }
   * *\/
   */
  /*    bool operator()(Var x, Var y) const { return (activity[x] <
   * activity[y])
   * || */
  /* 	   (activity[x] == activity[y] && */
  /* 	    (( (uint64_t)n_occ[toInt(mkLit(x))] *
   * (uint64_t)n_occ[toInt(~mkLit(x))]) < */
  /* 	     ( (uint64_t)n_occ[toInt(mkLit(y))] *
   * (uint64_t)n_occ[toInt(~mkLit(y))]))); } */
  /*   //bool operator()(Var x, Var y) const { return (activity[x] <
   * activity[y]);} */
  /* }; */

  vec<double> curr_activity;

  vec<bool> touched, eliminated;
  vec<Var> touchedVars;
  vec<Var> eliminatedVars;
  vec<int> n_occ;
  Heap<ElimLt> elim_heap;
  // vec<Lit>           elimclauses;
  vec<uint32_t> elimclauses;
  vec<bool> frozen;
  int grow;
  int clause_limit;
  void collectOriginalClauses(vec<CRef>& clauseSet);
  static void storeElimClause(vec<Lit>& elimclauses, Var v, Clause& c);
  bool merge(const Clause& _ps, const Clause& _qs, Var v, int& size);
  bool merge(const Clause& _ps, const Clause& _qs, Var v, vec<Lit>& out_clause);
  void removeClauseForElim(CRef cr);
  static void mkElimClause(vec<uint32_t>& elimclauses, Lit x);
  static void mkElimClause(vec<uint32_t>& elimclauses, Var v, Clause& c);
  void extendModel();
  bool addClauseByResolution(vec<Lit>& ps, int lbd = 0);
  void gatherTouchedClauses();
  //    void eliminateLearntClausesContainingElimVar(vec<CRef>& learnts);
  bool isEliminated(Var v);
  void updateElimHeap(Var v);
  void checkGarbageForElimVars();
  int initTrail;

  vec<CRef> resolvents;
  bool simplifyResolvents();
  vec<int> litTrail;

  bool myAddClause_(vec<Lit>& ps, CRef& cr, int lbd = 0);

  int nbUnitResolv = 0, nbUnitViviResolv = 0, shortened = 0, nbSimplifing = 0,
      nbRemovedLits = 0, nbAllResolvs = 0;
  uint64_t saved_s_up = 0;

  int nbRemovedClausesByElim = 0, nbSavedResolv = 0, nb1stClauseSimp = 0;

  int nbLearntResolvs = 0, nb1stClauseSimpL = 0, nbSavedResolvL = 0, sbsmRslv,
      delLitRslv;

  void collectLocalClauses(vec<CRef>& clauseSet, int learntType = LOCAL);
  OccLists<Var, vec<CRef>, ClauseDeleted> occurInLocal;

  void cancelUntilRecord(int record);
  bool propagateClauseAndAnalyze0(CRef cr, Var v, vec<Lit>& propagatedLits);
  bool propagateClauseAndAnalyze1(CRef cr, Var v, vec<Lit>& propagatedLits,
                                  bool& ttlg);
  //    bool cancelAndPropagateLitClause(Lit p, CRef cr, Var v, vec<Lit>&
  //    resolvent);
  bool crossResolvents(vec<CRef>& pos, vec<CRef>& neg, Var v);

  void simpleAnalyzeForElim(CRef confl, vec<Lit>& out_learnt, bool True_confl);
  bool crossResolventsL(vec<CRef>& posL, vec<CRef>& negL, Var v);
  //   bool elimEqBackWardSubsume();
  bool isSubsumed(vec<Lit>& resolvent, bool learnt = false);
  bool isSubsumed(CRef dr);
  int realNbVars, oriNbVars;
  //   int smeq=0;
  bool simplesubsumeClauses(CRef cr, int& subsumed, int& deleted_literals);
  bool simplebackwardSubsume_(int& savedTrailSize, bool verbose = true);
  Lit simplesubsume(const Clause& c, const Clause& d);

  void simplifyLearnt(vec<Lit>& ps);

  int initNbEliminatedVars, initNbElimclauses, initNbEquivLits;
  int initFeasibleNbEq, initPrevEquivLitsNb,  // initMyDerivedCost,
      initNbSoftEq, initPrevNbSoftEq;

  int nbSatLits;
  bool initialization();

  void simpleSortClausesByVarActs(vec<CRef>& cs, vec<double>& activity,
                                  unsigned learntType);

  struct localAct_gt {
    // vec<int>& localIndex;
    vec<LocalAct>& localActivity;
    localAct_gt(vec<LocalAct>& localActivity_)
        : localActivity(localActivity_) {}
    bool operator()(int i, int j) const {
      return localActivity[i].act > localActivity[j].act;
    }
  };

  int nbOriClsLits, previousTrail;
  void checkOccV(Var v);

  Lit simplePickBranchLit();

  bool getSoftLitIncompatibilities();
  bool getIsets(vec<vec<Lit> >& isets, uint64_t lb, uint64_t& myDerivedCost);
  bool pass2end(vec<vec<Lit> >& isets, uint64_t lb, uint64_t& myDerivedCost);
  bool pass2begin(vec<vec<Lit> >& isets, uint64_t lb, uint64_t& myDerivedCost);
  bool pass2large(vec<vec<Lit> >& isets, uint64_t lb, uint64_t& myDerivedCost);
  vec<Lit> softLitsWithNonNeighbors;
  vec<Lit> softLitsWithoutNonNeighbors;

  uint64_t totalConflLits, savedConflLits;
  int totalNbConfls, savedNbConfls;
  uint64_t totalConflLitsFail, savedConflLitsFail;
  int totalNbConflsFail, savedNbConflsFail;
  int totalNbConflsL, savedNbConflsL, totalNbConflsFailL, savedNbConflsFailL;

  vec<int> litLock;
  vec<Var> unlockVar;

  struct Q {
    double yes;
    double no;
    Q(double yes_, double no_) : yes(yes_), no(no_) {}
  };
  vec<vec<Q> > Qs;

  struct Core {
    int id;
    vec<int> finalIds;
    int lock;
    int nbLits;  // include the lits of subcores
    int nbTrue;
    int level;
    int lk;
    int confl;
    int dec;
    bool disable;
    vec<int> subCoreIds;
    vec<Lit> lits;
    vec<Lit> reasons;
    vec<Lit> clits;
    int unlockTime;
  };
  vec<Core> cores;
  int currentNbCores;  // including cores in previous LA contexts

  vec<int> myconflicted;

  int skipLA, skipLAbyprba;

  int furtherLookahead(int confls2find, vec<Lit>& toHarden);
  bool propagateSoftLitForLK(Lit p, Core& core);
  int furtherLookahead2(vec<int>& isets2, int confls2find);
  int furtherLookahead3(vec<int>& isets2, int confls2find);

  vec<Lit> savedEquivLits;

  bool testCore(int coreIndex, Core& newCore);
  int nbFurtherLA, nbSuccFurtherLA;
  int64_t totalConfls2find, conflsFound;

  vec<Q> Q2s;
  int skipLA2, skipLA2byprba;

  // vec<int> finalIset, isetLock;
  vec<int> inCore, fixedInCore;
  // vec2< Var, vec<int> > isets;
  // vec2< int, vec<Lit> > isetsLits;
  void setCore(Core& newCore);
  // void removeCores(int debut);
  // void removeCores_(int debut);

  void lookbackResetTrail(CRef confl, Var falseVar, Core& core,
                          bool last = false, bool further = false);

  inline int getCoreLock(int index) {
    return cores[cores[index].finalIds.last()].lock;
  }
  inline void decrmentCoreLock(int index) {
    cores[cores[index].finalIds.last()].lock--;
  }
  inline void incrementCoreLock(int index) {
    cores[cores[index].finalIds.last()].lock++;
  }
  inline void setCoreLock(int index, int _lock) {
    cores[cores[index].finalIds.last()].lock = _lock;
  }
  inline bool unLockedSoftVarForLK(Var v) {
    return (inCore[v] == NON || litLock[v] == 0 || getCoreLock(inCore[v]) == 0);
  }
  inline int getFinalCoreIdFromVar(Var x) {
    return cores[inCore[x]].finalIds.last();
  }
  inline int getFinalCoreIdFromCoreId(int coreId) {
    return cores[coreId].finalIds.last();
  }

  inline bool simpleUnLockedSoftVar(Var v) {
    return (inCore[v] == NON || getCoreLock(inCore[v]) == 0);
  }

  inline bool unLockedSoftVar(Var v) {
    return (inCore[v] == NON || getCoreLock(inCore[v]) == 0);
  }

  inline bool finalCore(int coreId) {
    return getFinalCoreIdFromCoreId(coreId) == coreId;
  }

  inline int getLockedVarCoreForLK(Var v) {
    return cores[inCore[v]].finalIds.last();
  }

  inline int getLockedVarCore(Var v) {
    return cores[inCore[v]].finalIds.last();
  }

  inline void setCoreUnlockTime(int coreId, int moment) {
    cores[cores[coreId].finalIds.last()].unlockTime = moment;
  }

  inline int coreUnlockTime(int coreId) {
    return cores[cores[coreId].finalIds.last()].unlockTime;
  }

  inline bool coreLocked(int index) { return getCoreLock(index) > 0; }
  void restoreCoreLitLockForLK(int debut);
  // void restoreCores(int debut);

#define getVarCoreOwnLits(x) cores[inCore[x]].lits
#define getCoreOwnLits(coreId) cores[coreId].lits
#define getSubCoreIds(id) cores[id].subCoreIds
#define getFinalCoreId(id) cores[id].finalIds.last()

  inline void restoreCoreLitLock(int debut);

  bool checkHeapOrder(int i);
  bool checkClauses(vec<CRef>& cs);

  inline void restoreCoreLock(int debut);
  
  Core& allocNewCore();
  void setBeginRecords();

  void pushTrueLitAt0(Clause& c);

  template <class V>
  void purgeVec(V& ps) {
    counter++;
    int i, j;
    for (i = 0, j = 0; i < ps.size(); i++) {
      if (seen2[var(ps[i])] != counter) {
        ps[j++] = ps[i];
        seen2[var(ps[i])] = counter;
      }
    }
    ps.shrink(i - j);
  }

  void cancelLastCore();

  int costByLA;

  vec<bool> inFreeLitList;
  vec<Lit> freeLitList;
  void addFreeLit(Lit q);
  int nbClsRdctn, nbGrbgCllct;
  bool toGarbageCollect() {
    return (ca.size() < 250000000 &&
            ca.wasted() > ca.size() * (garbage_frac + 0.1)) ||
           (ca.size() >= 250000000 &&
            (ca.size() < 500000000 &&
             ca.wasted() > ca.size() * garbage_frac)) ||
           (ca.size() >= 500000000 && ca.size() < 1000000000 &&
            ca.wasted() > ca.size() * (garbage_frac - 0.1)) ||
           (ca.size() >= 1000000000 && ca.size() < 2000000000 &&
            ca.wasted() > ca.size() * (garbage_frac - 0.2)) ||
           (ca.size() >= 2000000000 &&
            ca.wasted() > ca.size() * (garbage_frac - 0.3));
  }
  inline void decrementCoreNbTrue(int coreIndex) {
    cores[cores[coreIndex].finalIds.last()].nbTrue--;
  };
  inline void incrementCoreNbTrue(int coreIndex) {
    cores[cores[coreIndex].finalIds.last()].nbTrue++;
  };
  inline void restoreCoreTrueLits(int debut);
  vec<Lit> trueLockedLits;
  vec<int> trueLockedLits_lim;
  int trueLockedLitsRecord;
  CRef propagateCores(int trueLockedLitsBeg);
  int falsifyCoreLits(Core& core);
  vec<Lit> coreConfl;
  int nbFixedByCores, nbCoreConfl;
  void getUIPs(CRef confl, Lit testedLit, vec<Lit>& uips);
  bool newFalse, switched;
  void printStats();
  vec<int> cores_lim, disabledCores, disabledCores_lim, costByLA_lim;
  bool disableCores(int debutFalse);
  void enableCore(int coreId, int level);
  void cancelCoresUntil(int level);
  void cancelCoresUntilBeginning();
  void cancelCore(int coreId, int level);
  void checkCoreConsistency();
  bool checkClauseSol(CRef cr, bool checkMore = true);
  template <class V>
  bool checkClauseSol_(const V& c, bool checkMore = true);
  bool checkVarValSol(Lit p);
  vec<int> myValue;
  bool inputSol(char const* solFile);
  bool propagateValue(vec<CRef>& cs);
  bool checkCoreSol(Core& core);
  void disableCore(int coreId);
  void disableCore_(int coreId);
  void relocClauses(vec<CRef>& cs, ClauseAllocator& to);
  uint64_t rslvLength, rslvLengthLimit;

  struct ConflictData {
    ConflictData()
        : nHighestLevel(-1),
          // nHighestLevel2(-1),
          bOnlyOneLitFromHighest(false) {}

    int nHighestLevel;
    // int nHighestLevel2;
    bool bOnlyOneLitFromHighest;
  };
  ConflictData FindConflictLevel(CRef cind);
  void reduceLearnt1w(vec<CRef>& cs);

  // vec<Lit> activeSoftLits;

  // int sinzK;
  vec<Lit> failedLits;
  bool collectAssumedLits(vec<Lit>& lits, int pathC, int endIndex);
  inline int trailIndex(Var x) const { return vardata[x].index; }
  inline void trailIndex(Var x, int i) { vardata[x].index = i; }

  struct coreLitOrd {
    // vec<int>& localIndex;
    vec<VarData>& vardata;
    coreLitOrd(vec<VarData>& vd) : vardata(vd) {}
    bool operator()(Lit p, Lit q) const {
      return vardata[var(p)].index > vardata[var(q)].index;
    }
  };

  void reduceLearnt(vec<CRef>& cs, int clauseSizeLimit = 10000,
                    int lbdLimit = 1000);
  vec<CRef> decSoftClauses, redundants, decSoftClauses2;
  void collectRedundantClauses(CRef newcr, vec<CRef>& learnts, int& nbRedn,
                               int& nbRslv);
  int nbRedn, nbRslv, nbRedn2, nbRslv2;

  struct ClauseMinusLit {
    CRef cr;
    Lit lit;
    int size;
  };
  static inline ClauseMinusLit mkClauseMinusLit(CRef cr, Lit lit, int size) {
    ClauseMinusLit cl = {cr, lit, size};
    return cl;
  }
  vec<ClauseMinusLit> clauseMinuslits;
  bool removeLitsFromclauses();
  bool removeWatchedLit(CRef cr, Lit lit);
  bool removeLitFromClause(CRef cr, Lit lit);
#ifdef analyzeRunRimes
  double LAtime, FLAtime, UPtime, simpTime, searchTime, searchLoopTime, lUPtime,
      rednTime, analyzeTime, softAnalyzeTime, quasiSoftAnalyzeTime,
      getAllUIPtime, simpClauseTime, elimTime2, bkwdSbsmTime;
#endif

  void getSoftConflClause(vec<Lit>& lits, int& maxConflLevel,
                          bool quasi = false);

  vec<bool> hardened;

  /* Print the summary statistics before the program stopping. */
  void printSummaryStat();
  int fSbsmLimit;
};
//=================================================================================================
// Implementation of inline methods:

inline void Solver::setBeginRecords() {
  trailRecord = trail.size();
  falseLitsRecord = falseLits.size();
  unLockVarsRecord = unLockVars.size();
  trueLockedLitsRecord = trueLockedLits.size();
}

inline void Solver::restoreCoreLitLock(int debut) {
  for (int c = unLockVars.size() - 1; c >= debut; c--) {
    Var x = unLockVars[c];
    incrementCoreLock(inCore[x]);
    vec<Lit>& lits = getVarCoreOwnLits(x);
    for (int k = 0; k < lits.size(); k++) {
      Var v = var(lits[k]);
      if (litLock[v] == 0 && unlockVar[v] == x) {
        assert(value(v) == l_Undef);
        litLock[v] = 1;
        unlockVar[v] = var_Undef;
      }
    }
    costByLA++;
  }
  unLockVars.shrink(unLockVars.size() - debut);
};

inline void Solver::restoreCoreLock(int debut) {
  for (int c = unLockVars.size() - 1; c >= debut; c--) {
    Var x = unLockVars[c];
    incrementCoreLock(inCore[x]);
    costByLA++;
    setCoreUnlockTime(inCore[x], 0);
  }
  unLockVars.shrink(unLockVars.size() - debut);
};

inline void Solver::restoreCoreTrueLits(int debut) {
  for (int c = trueLockedLits.size() - 1; c >= debut; c--) {
    Var x = var(trueLockedLits[c]);
    decrementCoreNbTrue(inCore[x]);
  }
  trueLockedLits.shrink(trueLockedLits.size() - debut);
};

inline Lit Solver::simplesubsume(const Clause& c, const Clause& d) {
  allsbsm++;
  if ((c.size() > d.size()) || ((c.abstraction() & ~d.abstraction()) != 0))
    return lit_Error;
  Lit ret = lit_Undef;
  counter++;
  for (int i = 0; i < d.size(); i++) seen2[toInt(d[i])] = counter;

  rslvLength += d.size();
  for (int i = 0; i < c.size(); i++) {
    if (seen2[toInt(~c[i])] == counter) {
      if (ret == lit_Undef)
        ret = c[i];
      else {
        sbsmTtlg++;
        rslvLength += i;
        return lit_Error;
      }
    } else if (seen2[toInt(c[i])] != counter) {
      sbsmAbsFail++;
      rslvLength += i;
      return lit_Error;
    }
  }
  rslvLength += c.size();
  return ret;
}

inline Lit Solver::subsume(const Clause& c, const Clause& d) {
  if ((c.size() > d.size()) || ((c.abstraction() & ~d.abstraction()) != 0))
    return lit_Error;
  Lit ret = lit_Undef;

  allsbsm++;
  counter++;
  for (int i = 0; i < d.size(); i++) seen2[toInt(d[i])] = counter;
  rslvLength += d.size();

  for (int i = 0; i < c.size(); i++) {
    if (seen2[toInt(~c[i])] == counter) {
      if (ret == lit_Undef)
        ret = c[i];
      else {
        sbsmTtlg++;
        rslvLength += i;
        if (d.size() == 2) {
          assert(c.size() == 2);
          Lit p = getRpr(d[0]);
          Lit q = getRpr(d[1]);
          if (var(p) != var(q)) {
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
            smeq++;
            feasibleNbEq++;
            rpr[toInt(q)] = ~p;
            rpr[toInt(~q)] = p;
            if (auxiVar(var(p)) && auxiVar(var(q))) nbSoftEq++;
            // printf("c smeq\n");
            // if (auxiVar(var(p)) && auxiVar(var(q)))
            //  myNbSoftEq++;

            /* if (drup_file) { */
            /*   vec<Lit> lits; */
            /*   lits.push(p); lits.push(q); */
            /*   writeClause2drup('a', lits, drup_file); */
            /*   lits[0] = ~p; lits[1] = ~q; */
            /*   writeClause2drup('a', lits, drup_file); */
            /* } */

            /* if (drup_file && (p != d[0] || q != d[1])) { */
            /*   vec<Lit> lits1, lits2; */
            /*   lits1.push(~q), lits1.push(~p);  lits2.push(q), lits2.push(p);
             */
            /*   writeClause2drup('a', lits1, drup_file); */
            /*   writeClause2drup('a', lits2, drup_file); */
            /* } */

            /* 	if (equivLits.size() == 2798) */
            /* 	  printf("&&&&&&&& "); */

            equivLits.push(q);
          }
        }
        return lit_Error;
      }
    } else if (seen2[toInt(c[i])] != counter) {
      sbsmAbsFail++;
      rslvLength += i;
      return lit_Error;
    }
  }
  rslvLength += c.size();
  return ret;
}

inline void Solver::updateElimHeap(Var v) {
  if (prepDirtyOn) prepMarkDirty(v);  // MaxACDC (C53, step 2c): its clauses changed, for the next sweep
  // if (!frozen[v] && !isEliminated(v) && value(v) == l_Undef)
  if (elim_heap.inHeap(v))  // || (!auxiVar(v) && !isEliminated(v) && value(v)
                            // == l_Undef && !dynVar(v)))
    elim_heap.update(v);
}

inline bool Solver::isEliminated(Var v) { return eliminated[v]; }

inline bool Solver::dynVar(Var v) { return v >= staticNbVars; }

inline bool Solver::auxiVar(Var v) {
  return softLits[v] != lit_Undef;
}  //{return v >= nbOrignalVars;}

inline CRef Solver::reason(Var x) const { return vardata[x].reason; }
inline int Solver::level(Var x) const { return vardata[x].level; }

inline void Solver::insertVarOrder(Var x) {
  //  Heap<VarOrderLt>& order_heap =  DISTANCE ? order_heap_distance : (VSIDS ?
  //  order_heap_VSIDS : order_heap_CHB);
  Heap<VarOrderLt>& order_heap = VSIDS ? order_heap_VSIDS : order_heap_CHB;
  if (!order_heap.inHeap(x) && decision[x]) order_heap.insert(x);
}

inline void Solver::varDecayActivity() { var_inc *= (1 / var_decay); }

inline void Solver::varBumpActivity(Var v, double mult) {
  if ((activity_VSIDS[v] += var_inc * mult) > 1e100) {
    // Rescale:
    for (int i = 0; i < nVars(); i++) activity_VSIDS[i] *= 1e-100;
    var_inc *= 1e-100;
  }

  // Update order_heap with respect to new activity:
  if (order_heap_VSIDS.inHeap(v)) order_heap_VSIDS.decrease(v);
}

inline void Solver::claDecayActivity() { cla_inc *= (1 / clause_decay); }
inline void Solver::claBumpActivity(Clause& c) {
  if ((c.activity() += cla_inc) > 1e20) {
    // Rescale:
    for (int i = 0; i < learnts_local.size(); i++)
      ca[learnts_local[i]].activity() *= 1e-20;

    for (int i = 0; i < learnts_core.size(); i++)
      ca[learnts_core[i]].activity() *= 1e-20;

    for (int i = 0; i < learnts_tier2.size(); i++)
      ca[learnts_tier2[i]].activity() *= 1e-20;

    for (int i = 0; i < cardinalityC.size(); i++)
      ca[cardinalityC[i]].activity() *= 1e-20;

    for (int i = 0; i < isetClauses.size(); i++)
      ca[isetClauses[i]].activity() *= 1e-20;

    for (int i = 0; i < hardens.size(); i++) ca[hardens[i]].activity() *= 1e-20;

    cla_inc *= 1e-20;
  }
}

inline void Solver::checkGarbage(void) {
  if (toGarbageCollect()) garbageCollect();
  // return checkGarbage(garbage_frac);
}
// inline void Solver::checkGarbage(double gf){
//     if (ca.wasted() > ca.size() * gf)
//         garbageCollect(); }

// NOTE: enqueue does not set the ok flag! (only public methods do)
inline bool Solver::enqueue(Lit p, CRef from) {
  return value(p) != l_Undef
             ? value(p) != l_False
             : (uncheckedEnqueue(p, decisionLevel(), from), true);
}
inline bool Solver::addClause(const vec<Lit>& ps) {
  ps.copyTo(add_tmp);
  return addClause_(add_tmp);
}
inline bool Solver::addEmptyClause() {
  add_tmp.clear();
  return addClause_(add_tmp);
}
inline bool Solver::addClause(Lit p) {
  add_tmp.clear();
  add_tmp.push(p);
  return addClause_(add_tmp);
}
inline bool Solver::addClause(Lit p, Lit q) {
  add_tmp.clear();
  add_tmp.push(p);
  add_tmp.push(q);
  return addClause_(add_tmp);
}
inline bool Solver::addClause(Lit p, Lit q, Lit r) {
  add_tmp.clear();
  add_tmp.push(p);
  add_tmp.push(q);
  add_tmp.push(r);
  return addClause_(add_tmp);
}
inline bool Solver::locked(const Clause& c) const {
  int i = c.size() != 2 ? 0 : (value(c[0]) == l_True ? 0 : 1);
  return value(c[i]) == l_True && reason(var(c[i])) != CRef_Undef &&
         ca.lea(reason(var(c[i]))) == &c;
}
inline void Solver::newDecisionLevel() { trail_lim.push(trail.size()); }

inline int Solver::decisionLevel() const { return trail_lim.size(); }
inline uint32_t Solver::abstractLevel(Var x) const {
  return 1 << (level(x) & 31);
}
inline lbool Solver::value(Var x) const { return assigns[x]; }
inline lbool Solver::value(Lit p) const { return assigns[var(p)] ^ sign(p); }
inline lbool Solver::modelValue(Var x) const { return model[x]; }
inline lbool Solver::modelValue(Lit p) const { return model[var(p)] ^ sign(p); }
inline int Solver::nAssigns() const { return trail.size(); }
inline int Solver::nClauses() const { return clauses.size(); }
inline int Solver::nLearnts() const {
  return learnts_core.size() + learnts_tier2.size() + learnts_local.size();
}
inline int Solver::nVars() const { return vardata.size(); }
inline int Solver::nFreeVars() const {
  return (int)dec_vars - (trail_lim.size() == 0 ? trail.size() : trail_lim[0]);
}
inline void Solver::setPolarity(Var v, bool b) { polarity[v] = b; }
inline void Solver::setDecisionVar(Var v, bool b) {
  if (b && !decision[v])
    dec_vars++;
  else if (!b && decision[v])
    dec_vars--;

  decision[v] = b;
  if (b) {
    if (!order_heap_CHB.inHeap(v)) order_heap_CHB.insert(v);
    if (!order_heap_VSIDS.inHeap(v)) order_heap_VSIDS.insert(v);
    //	order_heap_distance.insert(v);
  }
  if (!orderHeapAuxi.inHeap(v)) orderHeapAuxi.insert(v);
}
inline void Solver::setConfBudget(int64_t x) {
  conflict_budget = conflicts + x;
}
inline void Solver::setPropBudget(int64_t x) {
  propagation_budget = propagations + x;
}
inline void Solver::interrupt() { asynch_interrupt = true; }
inline void Solver::clearInterrupt() { asynch_interrupt = false; }
inline void Solver::budgetOff() { conflict_budget = propagation_budget = -1; }
inline bool Solver::withinBudget() const {
  return !asynch_interrupt &&
         (conflict_budget < 0 || conflicts < (uint64_t)conflict_budget) &&
         (propagation_budget < 0 ||
          propagations < (uint64_t)propagation_budget);
}

// FIXME: after the introduction of asynchronous interrruptions the
// solve-versions that return a pure bool do not give a safe interface. Either
// interrupts must be possible to turn off here, or all calls to solve must
// return an 'lbool'. I'm not yet sure which I prefer.
inline bool Solver::solve() {
  budgetOff();
  assumptions.clear();
  return solve_() == l_True;
}
inline bool Solver::solve(Lit p) {
  budgetOff();
  assumptions.clear();
  assumptions.push(p);
  return solve_() == l_True;
}
inline bool Solver::solve(Lit p, Lit q) {
  budgetOff();
  assumptions.clear();
  assumptions.push(p);
  assumptions.push(q);
  return solve_() == l_True;
}
inline bool Solver::solve(Lit p, Lit q, Lit r) {
  budgetOff();
  assumptions.clear();
  assumptions.push(p);
  assumptions.push(q);
  assumptions.push(r);
  return solve_() == l_True;
}
inline bool Solver::solve(const vec<Lit>& assumps) {
  budgetOff();
  assumps.copyTo(assumptions);
  return solve_() == l_True;
}
inline lbool Solver::solveLimited(const vec<Lit>& assumps) {
  assumps.copyTo(assumptions);
  return solve_();
}
inline bool Solver::okay() const { return ok; }

inline void Solver::toDimacs(const char* file) {
  vec<Lit> as;
  toDimacs(file, as);
}
inline void Solver::toDimacs(const char* file, Lit p) {
  vec<Lit> as;
  as.push(p);
  toDimacs(file, as);
}
inline void Solver::toDimacs(const char* file, Lit p, Lit q) {
  vec<Lit> as;
  as.push(p);
  as.push(q);
  toDimacs(file, as);
}
inline void Solver::toDimacs(const char* file, Lit p, Lit q, Lit r) {
  vec<Lit> as;
  as.push(p);
  as.push(q);
  as.push(r);
  toDimacs(file, as);
}

//=================================================================================================
// Debug etc:

//=================================================================================================
}  // namespace Minisat

#endif
