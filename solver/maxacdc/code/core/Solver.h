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
#include <unordered_map>  // MaxACDC (C15)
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

  // MaxACDC, C04 step 1 (solver/PLAN.md, part 2): at each bound conflict,
  // the refuted literal p and the constraint C(p) it would give, evaluated
  // right after the backjump. Counting only: with -acdc-count, the search is
  // unchanged. C(p) is computed from the original clauses, as in "MaxCDCL's
  // extended formula" of the design notes.
  bool c04Count = false;
  std::vector<std::vector<Lit>> c04Soft, c04Hard;        // original clauses, cleaned at level 0
  std::vector<std::vector<int>> c04SoftOcc, c04HardOcc;  // literal index -> clauses containing it
  uint64_t c04BoundConfl = 0, c04Aux = 0, c04Orig = 0, c04Decision = 0, c04BetaSum = 0;
  uint64_t c04Violated = 0, c04Tight = 0, c04Forced = 0, c04Loose = 0, c04CouldLater = 0;
  uint64_t c04SlackSum = 0, c04TermsSum = 0;
  void c04Init();
  void c04Observe(Lit p, bool decision, int betaSize);
  void c04Print();

  // MaxACDC, C04 step 2, first version (solver/PLAN.md, part 2): the fixed
  // orientation. With -acdc-fixed, each eligible variable v gets one preferred
  // literal l_v and the constraint C(l_v): l_v, or a weighted sum of term
  // literals at most a bound. When l_v is false, a check forces terms false or
  // reports a conflict; since C12 step 2, when l_v is open and the true terms
  // exceed the bound, a check forces l_v. Only the main search's propagation
  // (lPropagate) checks the constraints, and a check recounts the true terms,
  // since other routines assign and undo literals on the trail without
  // cancelUntil.
  bool pcOn = false;
  bool pcDump = false;   // -acdc-dump: print the constraints at the start
  bool pcArmed = false;  // set by lPropagate
  std::vector<Lit> pcPref;  // variable -> l_v, or lit_Undef without constraint
  std::vector<int> pcBound;
  std::vector<std::vector<std::pair<Lit, int>>> pcTerms;  // (term, weight)
  std::vector<std::vector<Var>> pcOcc;  // literal index -> constraints with that term
  vec<Lit> pcLits, pcClause;
  uint64_t pcConstraints = 0, pcSkipHard = 0, pcSkipFixed = 0, pcSkipNeg = 0, pcSkipNever = 0;
  uint64_t pcChecks = 0, pcForced = 0, pcConflicts = 0;
  // C12: the reason and conflict clauses of the constraints serve only the
  // conflict analysis. They are non-learned, never attached to the watch lists
  // and in none of MaxCDCL's clause lists, and they are freed when the search
  // no longer needs them. pcReasonVars[L] holds the variables of level L whose
  // reason the fork wrote; a variable, not a clause reference, because a
  // garbage collection moves the clauses and updates only the reason recorded
  // next to each set literal. pcPendingConfl holds the conflict clauses not yet
  // freed (MaxCDCL may turn one into a reason, see pcFlushConflicts).
  // -acdc-keep-reasons keeps the behaviour before C12: the clauses are learned
  // clauses of the local tier, attached and bumped, and MaxCDCL's clause
  // database management removes them.
  bool pcKeep = false;
  std::vector<std::vector<Var>> pcReasonVars;
  vec<CRef> pcPendingConfl;
  uint64_t pcFreed = 0;
  void pcInit();
  bool pcGone(Var v);
  CRef pcNewClause(vec<Lit>& ps);
  // A clause of the fork carries lastPoint 0, a value no clause of MaxCDCL has
  // (its propagation keeps lastPoint at 2 or more); relocation copies it.
  bool pcTemp(Clause& c) { return c.lastPoint() == 0; }
  void pcFileReason(Var v);
  void pcFreeClause(CRef cr);
  void pcFreeReasons(int blevel);
  void pcDropAll();
  void pcFlushConflicts();
  CRef pcCheck(Var c);
  // C12 step 2 (9 Nov): the missing direction. -acdc-one-way keeps the check
  // of C04's first version, which never forces l_v, for the comparison.
  bool pcOneWay = false;
  uint64_t pcChecksPref = 0, pcForcedPref = 0;
  std::vector<std::pair<int, int>> pcSel;  // (level, term index) of the true terms
  void pcCheckPref(Var c);
  CRef pcPropagateLit(Lit p);
  // C14, way (a): -acdc-clauses=N writes the family of every constraint that
  // has at most N clauses as permanent clauses, once, in pcInit, and the check
  // never sees that constraint. The family is the set of minimal sets of terms
  // whose weight exceeds the bound, each as a clause of l_v and the negations
  // of its terms. pcWriteFamily returns false, and writes nothing, if the
  // family has more than cap clauses or a variable of the constraint is gone.
  int pcClausesMax = 0;
  uint64_t pcAsClauses = 0, pcFamilyClauses = 0;
  bool pcWriteFamily(Lit pref, int bound, std::vector<std::pair<Lit, int>> terms, uint64_t cap);
  // MaxACDC, C17/C18 (14 Nov; solver/PLAN.md, C18, step 3): with -acdc-encode
  // (working name), every variable that is not fixed at level 0 and not gone gets
  // its constraint of Lemma 2.4' (escapes for the hard clauses that contain the
  // negation of its preferred literal, terms from soft clauses of any length),
  // written once at the start as ordinary permanent clauses in its smallest exact
  // form: a unit, one clause, the plain family, Sinz's sequential counter or the
  // generalized totalizer, with auxiliary variables. No check runs: MaxCDCL's own
  // machinery handles the clauses. C18, step 6 (15 Nov): the auxiliary variables are
  // not decision variables; when nothing else is left to decide, pickBranchLit decides
  // the open ones with the value of their role (encCompNext).
  bool encOn = false;
  bool encDump = false;  // -acdc-encode-dump: print the level-0 literals, the constraints, the clauses
  uint64_t encSkipFixed = 0, encSkipGone = 0, encUnits = 0, encPref = 0, encCounting = 0;
  uint64_t encVoidCount = 0, encVoidAlo = 0, encFormPlain = 0, encFormSeq = 0, encFormGte = 0;
  uint64_t encClauses = 0, encLits = 0, encAux = 0, encEscAux = 0, encTermAux = 0;
  uint64_t encEscPair = 0, encEscChain = 0, encUnitClauses = 0;
  // C18, step 7c (15 Nov): the rounds of encInit, the escapes tested by unit propagation, the long
  // escapes left out in the last round (refuted), and the units from refuted binary escapes
  uint64_t encRounds = 0, encEscTests = 0, encEscDead = 0, encEscUnits = 0;
  double encTime = 0;  // CPU seconds spent in encInit
  std::vector<Lit> encPendingUnits;
  void encInit();
  void encPrint();
  void encAddClause(vec<Lit>& ps);
  Lit encNewAux(bool roleTrue, char kind);
  // C18, step 7b (15 Nov): encInit writes its clauses into a buffer first (encBuffering), with
  // the auxiliary variables numbered there only (encAuxLo, encAuxLo + 1, ... in the order made;
  // encVirtRole: role value true; encVirtKind: 'e' escape, 'c' chain link, 't' term, 'k' counter).
  // encInline writes out every one that MaxCDCL's elimination would remove (encVirtGone), and
  // encFlush makes the others solver variables, contiguous from encAuxLo, and adds the clauses.
  bool encBuffering = false;
  std::vector<char> encVirtRole, encVirtKind, encVirtGone;
  std::vector<Lit> encBufLits;
  std::vector<uint64_t> encBufBeg;
  std::vector<uint32_t> encBufLen;
  std::vector<char> encBufDead;
  uint64_t encInlineEsc = 0, encInlineChain = 0, encInlineTerm = 0, encInlineCounter = 0;
  void encInline(uint64_t otherClauses, uint64_t otherVars);
  void encFlush();
  // C20 (16 Nov): -acdc-use=<file> with -acdc-encode counts the uses of each clause of ours, and
  // each clause knows the constraint it belongs to (solver/PLAN.md, C20). encCurOwner is the index in
  // encCons of the constraint whose clauses encInit writes, -1 for a clause several share (an escape
  // chain); encBufOwner follows the buffer, a resolvent of encInline takes a parent's owner, and
  // encAddClause registers each clause with useAdd. The counters only read the solver's state.
  struct EncCon {
    Lit pref;
    int bound, nTerms, weight;  // the bound and the weights after dividing by their gcd
    int form;                   // -1 one clause, 0 plain, 1 sequential counter, 2 totalizer
    int nEsc;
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
  uint64_t encGateDropped = 0;
  // C20, step 5 (16 Nov): -acdc-order-degree=<1|-1> orders the candidates, after the delay, by the mean
  // degree of their variables in the short hard clauses (2 literals weigh 1, 3 literals 1/2): 1 the highest
  // first (constraints that augment the hard clauses' propagation), -1 the lowest first (constraints on
  // variables the hard clauses leave alone); 0 off. Without hard clauses every degree is 0, so the order
  // falls back to the size and the variable's number.
  int encOrderDegree = 0;
  // C20, step 6 (16 Nov; the user: "delay=max(5, ceil(log2(#vars)))", with the examples 6 for 100 and 8 for
  // 500 variables, which are the floor): -acdc-delay-log raises the gate of -acdc-max-delay=<D> to
  // max(D, floor(log2 n)) for the n variables of the formula the constraints are computed from.
  bool encDelayLog = false;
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
  bool encIsAux(Var v) const { return encOn && v >= encAuxLo && v < encAuxLo + (Var)encAuxNeg.size(); }
  // C13 (11 Nov), step 1: -acdc-lookahead lets the lookahead use the constraints
  // (solver/PLAN.md, C13; Lemma L in notes/practical_design_notes.md). The
  // lookahead keeps running counts of the true terms of each constraint, in
  // its first phase only: counted from the assignment at the start of a call
  // (lkBegin), added to when propagateForLK takes a term off the trail
  // (lkPropagateLit), and copied back at each reset, which always cuts the
  // trail back to trailRecord. lkInit builds the data at the end of pcInit.
  // lkStart[l] .. lkStart[l + 1] delimit, in lkEntries, the entries of the
  // literal with index l: the constraints in which it is a term, and its weight
  // there. lkThr[c] is the bound of the constraint of the variable c minus its
  // largest term weight: it can act only once its count exceeds lkThr[c].
  // lkCnt and lkBase hold the running counts and their values at the start of
  // a call.
  bool pcLookahead = false;
  struct LkEntry {
    int c, w;
  };
  std::vector<int> lkStart;
  std::vector<LkEntry> lkEntries;
  std::vector<int> lkThr, lkCnt, lkBase;
  uint64_t lkConstraints = 0;
  void lkInit();
  // C13, step 2: the lookahead mode. lkActive is set at the end of lkInit. At
  // the start of the first phase of a lookahead call, lkBegin takes the counts
  // lkBase from the assignment: the weight of the true terms of each
  // constraint, or a count far below every threshold for a constraint that
  // cannot act in this call (its preferred literal is true, or it mentions a
  // gone variable). While propagateForLK takes literals off the trail,
  // lkPropagateLit adds the weight of a term to the counts lkCnt of its
  // constraints, and when a count passes lkThr, lkAct runs the rules K1-K3 of
  // Lemma L on that constraint, as the check does but with a minimal
  // explanation (lkCollect, lkChoose) that is a temporary clause. Every reset of
  // the trail cuts it back to trailRecord, so lkReset copies lkBase back and
  // frees the temporary clauses; lkEnd does so on every way out of the call.
  bool lkActive = false, lkInCall = false;
  std::vector<int> lkCons;                         // the constraints with entries
  std::vector<std::pair<Var, CRef>> lkReasons;     // the temporary reasons of the call, by variable
  vec<CRef> lkConfl;                               // the temporary conflict clauses of the call
  std::vector<std::pair<int, int>> lkSel;          // (trail index, term index) of the true terms
  std::vector<int> lkChosen;                       // the term indices of an explanation
  vec<Lit> lkLits;
  uint64_t lkActs = 0, lkForced = 0, lkConflicts = 0, lkLeaked = 0, lkSkipped = 0;
  // C13, step 3: the counters of the mode. The funnel: lkUpdates (a count was
  // updated), lkChecks (a count passed its threshold and the check ran), lkActs
  // (a rule applied), lkForced and lkConflicts (what it produced), lkExplained
  // (temporary clauses built; a conflict of two literals has none: lkBinary).
  // The outcome: lkCalls (calls of the first phase), lkContras (contradictions
  // it traced back: each a group, a fix or a unit), lkUbCuts (calls that ended
  // in a UB-cut: the lookahead showed that the upper bound at the node is not
  // above the incumbent). lkContrasUsed and lkUbCutsUsed are those in which the
  // trace-back read an explanation of the mode: lkSee sets lkUsed when it does,
  // lkBinMine marks a conflict of two literals as the mode's, lkCallUsed is
  // lkUsed of the call.
  uint64_t lkCalls = 0, lkUpdates = 0, lkChecks = 0, lkExplained = 0, lkBinary = 0;
  uint64_t lkContras = 0, lkContrasUsed = 0, lkUbCuts = 0, lkUbCutsUsed = 0;
  bool lkUsed = false, lkBinMine = false, lkCallUsed = false;
  void lkSee(Clause& c) {
    if (lkInCall && pcTemp(c)) lkUsed = true;
  }
  void lkContradiction();  // accounts one contradiction, before lkReset
  void lkUbCut();          // accounts one UB-cut
  // C13, step 7a (11 Nov): the trace of the lookahead's contradictions, for the
  // necessity test (solver/PLAN.md, C13, step 7; the format is described in
  // solver/maxacdc/FORK.md and read by tools/analysis/c13_trace.py). The solver
  // only writes: the functions read its state and change none of it
  // (core/AcdcTrace.cc).
  std::string pcTracePath;  // -acdc-trace=<file>; empty: off
  bool pcTraceOn = false;
  struct AcdcTraceState;
  AcdcTraceState* trs = nullptr;
  void traceStart();  // the header and the database D0, before the search
  void traceCall();   // the node's assignment, at the start of a call
  void traceSync();   // the clause database, before a contradiction is traced back
  // kind: 0 a group, 1 a fix (a clause learned at the first unique implication
  // point), 2 a unit (at level 0); called before lkContradiction().
  void traceContradiction(int kind, Lit assumed, const vec<Lit>& group, const vec<Lit>& learned);
  void traceClose();  // the trailer; the file is closed
  // C15, step 1 (13 Nov): the uses of the family clauses written at the start
  // (-acdc-use=<file>, with -acdc-fixed -acdc-clauses=N; solver/PLAN.md, C15).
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
    std::vector<Lit> lits; // the clause as written: l_v and the negated terms
    char removedAt;        // '-' alive, 'r' removed at the root, 's' in the search
    int rootSize;          // its size when the search starts (0: removed at the root)
    uint64_t cnt[USE_KINDS];
    uint64_t callStamp;    // the lookahead call in which it was last seen
  };
  std::vector<UseClause> useClauses;
  std::vector<int> useIdOf;          // CRef -> number + 1 (0: not a family clause)
  std::vector<int> useCallIds;       // the clauses in the contradictions of the current call
  std::vector<uint64_t> useLitTrue;  // per literal of F: the conflicts at which it is true
  uint64_t useCalls = 0, useConflicts = 0, useCuts = 0;
  bool useSearchStarted = false;
  inline int useIdOfCRef(CRef cr) const {
    return (cr != CRef_Undef && (size_t)cr < useIdOf.size()) ? useIdOf[cr] - 1 : -1;
  }
  inline void useCount(CRef cr, int kind) {  // one use of the clause cr, if it is a family clause
    int id = useIdOfCRef(cr);
    if (id < 0) return;
    UseClause& u = useClauses[id];
    u.cnt[kind]++;
    if ((kind == USE_LK_CORE1 || kind == USE_LK_CORE2) && u.callStamp != useCalls) {
      u.callStamp = useCalls;
      useCallIds.push_back(id);
    }
  }
  void useAdd(CRef cr, Lit pref, int bound, int nTerms, const vec<Lit>& ps);  // in pcWriteFamily
  void useReloc(ClauseAllocator& to);  // in relocAll
  // initialization() saves the clauses that cancelUntilBeginning rebuilds, in
  // the order of `clauses`, after each failed try: the position of each family
  // clause at the save gives its new CRef after the rebuild.
  std::vector<int> useSavedPos;
  void useSave();     // in initialization, after the save
  void useRestore();  // in cancelUntilBeginning, after the rebuild
  void useSearchStart();               // the root steps are over: mark the clauses they removed
  void useAtConflict();                // reads the assignment at a conflict of the search
  inline void useCallBegin() { useCalls++; useCallIds.clear(); }
  void useCallEnd();                   // the call ended in a conflict (a UB-cut)
  void useWrite();                     // at the end of the run, in pcPrint
  // C15 (13 Nov): a sample of the family as clauses, kept by a frequent-items
  // summary (-acdc-sample=<k>, -acdc-sample-kb=<KB>; solver/PLAN.md, C15, step
  // 3; core/AcdcSample.cc). The stream: the clauses our check creates for a
  // constraint equal to its master, and the uses of stored clauses. SpaceSaving
  // with the stream-summary structure; a clause is stored once its guaranteed
  // count reaches 2, as a learnt clause marked CORE in our own list, attached
  // and removed at decision level 0 only, and put back after a failed try.
  bool hookOn = false;  // useOn || smpOn: the clause-use hooks of the search and the lookahead
  inline void clauseUse(CRef cr, int kind) {
    if (useOn) useCount(cr, kind);
    if (smpOn && kind != USE_LK_FORCED) smpUse(cr);
  }
  int smpPercent = 0, smpCapKB = 4096;
  bool smpOn = false, smpPending = false;
  struct SmpEntry {
    uint64_t hash;
    uint32_t err;         // SpaceSaving's error: count - err occurrences are certain
    int bucket, prev, next;
    int stored;           // index into smpS, or -1
    uint32_t blockEpoch;  // not admitted again in this try (dropped at level 0)
  };
  struct SmpBucket {
    uint32_t count;
    int first, prev, next;
  };
  struct SmpStored {
    std::vector<Lit> lits;  // as created by the check (master literals)
    CRef cr;                // CRef_Undef unless attached
    int entry;              // -1 once evicted
    char state;             // 'p' to attach, 'a' attached, 'd' to delete, 'r' removed by MaxCDCL, 'f' free
    double arenaBytes;      // the attached clause's bytes in the arena (0 if not attached)
  };
  std::vector<SmpEntry> smpE;
  std::vector<SmpBucket> smpB;
  std::vector<int> smpBFree;
  int smpMinB = -1;  // the bucket of the least count
  std::unordered_map<uint64_t, int> smpMap;
  std::vector<SmpStored> smpS;
  std::vector<int> smpSFree, smpToAttach, smpToDelete;
  std::vector<int> smpIdOf;    // CRef -> stored index + 1, for attached clauses
  std::vector<char> smpMaster; // constraint -> equal to its master (C16)
  std::vector<Lit> smpTmp;
  int smpK = 0;
  uint32_t smpEpoch = 0;
  double smpBClauses = 0, smpBLits = 0, smpBBytes = 0, smpBudgetBytes = 0, smpBytesNow = 0, smpBytesPeak = 0;
  uint64_t smpEvents = 0, smpUses = 0, smpAdmitted = 0, smpAttached = 0, smpReplaced = 0, smpEvicted = 0,
           smpDeleted = 0, smpPutBack = 0, smpRootSat = 0, smpRootShort = 0, smpRootGone = 0, smpReattached = 0, smpRemovedByMaxCDCL = 0,
           smpDecays = 0, smpStoredNow = 0, smpStoredPeak = 0;
  void smpInit();           // in pcInit: B's size, the budget, the number of entries
  void smpRefreshMaster();  // after pcRebuild: which constraints equal their masters
  void smpEvent(const vec<Lit>& ps);
  void smpUse(CRef cr);
  bool smpLevel0();         // attach and delete at decision level 0
  void smpAfterElim();     // at the end of eliminate() and eliminateEqLits_
  vec<CRef> smpCRefs;
  void smpCollect(bool toSubsume);  // our clauses into the occurrence lists, as core learnt clauses
  void smpDecay();          // at each clean-up of the search: halve the counts
  void smpReloc(ClauseAllocator& to);
  void smpRestore();        // after cancelUntilBeginning's rebuild
  void smpPrint();
  int smpBucketAfter(int after, uint32_t count);
  void smpUnlinkEntry(int e);
  void smpLinkEntry(int e, int b);
  void smpIncrement(int e);
  void smpAdmit(int e);
  void smpEvict(int e);
  void smpFreeSlot(int s);
  // C08, step 1 (13 Nov): the assignment at each decision of the search, for
  // the offline test of sums of constraints (-acdc-nodes=<file>;
  // core/AcdcNodes.cc). It only writes: the search is unchanged.
  std::string nodesPath;
  bool nodesOn = false;
  FILE* nodesFile = nullptr;
  uint64_t nodesWritten = 0;
  void nodesWrite();
  void nodesClose();
  // C13, step 4 (11 Nov): the conditions of Lemma L, checked at run time with
  // -acdc-lookahead-check=N (0: off). The explanations are always checked; the
  // running counts (against a count made again) and the fixpoint (no rule
  // applies, except those the premise rule leaves out) every N-th time. A
  // violation prints a line and aborts. The checks read the state and change
  // none of it.
  int lkCheck = 0;
  uint64_t lkCheckTick = 0, lkCheckTick2 = 0, lkCheckedCounts = 0, lkCheckedExpl = 0, lkCheckedFix = 0;
  void lkRequire(bool ok, const char* what);
  bool lkPremiseExists(Var c, Lit pref, bool prefSet);  // c: the number of the constraint (C16)
  void lkCheckCounts(Lit p);
  void lkCheckExplanation(Var c, int kind, Lit implied, int need);
  void lkCheckFixpoint();
  void lkBegin();
  void lkEnd();
  void lkReset();
  void lkFlush();
  CRef lkPropagateLit(Lit p, bool further);
  CRef lkAct(Var c, bool further);
  void lkCollect(Var c);
  void lkChoose(Var c, int need);
  CRef lkAlloc();
  bool lkInCallPremise(Var c, Lit pref, bool prefSet);
  void lkEnqueue(Lit lit, CRef cr, bool further);
  void pcPrint();
  // C16 (12 Nov), -acdc-rename-map: a constraint that mentions a variable that
  // MaxCDCL has replaced by an equivalent literal (the table rpr), or has
  // eliminated by resolution, is no longer skipped as a whole. The constraints
  // that pcInit builds are kept as masters (pcPref0, pcBound0, pcTerms0: over the
  // variables of F, never changed), and pcPref, pcBound, pcTerms, pcOcc, pcAct and
  // the data of the lookahead (lkInit) hold the working copy, which pcRebuild
  // makes from the masters through the table, at level 0, after every call that
  // can change the set of live variables (pcEvent, called by eliminateEqLits_,
  // eliminate and cancelUntilBeginning). The rules and why they are sound are
  // Lemma L' in notes/practical_design_notes.md. A constraint keeps its number
  // c, the variable of its master; pcPref[c] is its current preferred literal,
  // which can be a literal of another variable, so pcAct lists the constraints by
  // the literal whose truth activates them (the negation of pcPref). Without the
  // switch none of this runs, and the counters below only count what the old
  // code does when it meets a gone variable.
  bool pcRename = false;
  std::vector<Lit> pcPref0;
  std::vector<int> pcBound0;
  std::vector<std::vector<std::pair<Lit, int>>> pcTerms0;
  std::vector<std::vector<Var>> pcAct;  // literal index p -> constraints whose preferred literal is ~p
  std::vector<int> pcW, pcTouched;      // the scratch of pcBuildOne
  // One record per call of pcEvent (both modes). masters, goneOwn, goneTerm and
  // live count the master constraints as the old code sees them (gone: replaced
  // or eliminated, a recorded equivalence included): the variable of l_v is
  // gone, a term is gone, neither. liveNew, dropOwn, dropNeg, dropNever, termsOut
  // and renamed describe the working copy that pcRebuild made: the constraints
  // in it, those dropped (the variable of l_v is eliminated, a negative bound,
  // never acts), the terms left out, and the constraints that differ from their
  // masters.
  struct PcEvent {
    uint64_t conflicts;
    int kind, masters, goneOwn, goneTerm, live, liveNew, dropOwn, dropNeg, dropNever, termsOut, renamed;
  };
  std::vector<PcEvent> pcEvents;
  uint64_t pcRebuilds = 0, pcRebuildTerms = 0;
  double pcRebuildSeconds = 0;
  // What the check and the counters of the lookahead skip because of a gone
  // variable (both modes; with the switch on they are guards that stay at 0),
  // and, summed over the calls of the lookahead, the state of its constraints.
  uint64_t pcGoneOwn = 0, pcGoneTerm = 0;
  uint64_t lkConsSum = 0, lkLiveSum = 0, lkSatSum = 0, lkOwnGoneSum = 0, lkTermGoneSum = 0;
  // C16, step 6: a constraint with a negative bound is the unit l_v. pcInit puts these units at
  // level 0 (units_init). At a rebuild, pcNewUnits are those of the working copy, which pcEvent puts
  // at level 0 (units_rebuild), finds already true (units_true) or false (units_conflict: a conflict
  // at level 0), or, after the restore, finds not true (units_missed, which must stay 0). units_gone:
  // the variables that MaxCDCL's preprocessing eliminated by resolution, which get no unit (pcInit).
  std::vector<Lit> pcNewUnits;
  uint64_t pcUnitsInit = 0, pcUnitsRebuild = 0, pcUnitsTrue = 0, pcUnitsConflict = 0, pcUnitsMissed = 0;
  uint64_t pcUnitsGone = 0;
  bool pcTranslate(Lit t, Lit& r);
  int pcBuildOne(Var c, Lit& pref, int& bound, std::vector<std::pair<Lit, int>>& terms, int& leftOut);
  void pcBuildAct();
  void pcRebuild(PcEvent& e);
  // kind: 1 after eliminateEqLits_, 2 after eliminate, 3 after the restore; false: a unit of the
  // working copy is false at level 0, or its propagation conflicts (C16, step 6)
  bool pcEvent(int kind);

  void addHardClausesForSoftClauses();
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
