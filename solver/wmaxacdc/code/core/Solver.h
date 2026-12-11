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

#include <unordered_map>  // WMaxACDC (C51): encEscLit
#include <unordered_set>
#include <signal.h>  // WMaxACDC (C41): sig_atomic_t for stopRequested
#include <string>   // WMaxACDC (C41, step 2): the encoder's dump lines
#include <vector>   // WMaxACDC (C41, step 2): the encoder's lists

#include "core/Iset.h"
#include "core/PrintFlags.h"
#include "core/SolverTypes.h"
#include "core/Statistic.h"
#include "mtl/Alg.h"
#include "mtl/Heap.h"
#include "mtl/MDD.h"
#include "mtl/Queue.h"
#include "mtl/Vec.h"
#include "mtl/Vec2.h"
#include "utils/Options.h"

// Don't change the actual numbers.
#define LOCAL 0
#define TIER2 2
#define CORE 3

#define NON -7

namespace Minisat {

/********************* SAT TIME **************************************/

typedef int CRefLS;

class ClauseLS {
  unsigned nbTrueLit;
  unsigned criV;
  int lastSatV;
  int mostRecentV;
  int unSATidx;
  int gt0sz;

 public:
  CRef cr;

  ClauseLS(CRef cr_)
      : nbTrueLit(0),
        criV(0),
        lastSatV(-1),
        mostRecentV(-1),
        unSATidx(-1),
        gt0sz(0),
        cr(cr_) {};
  unsigned nbTrue() const { return nbTrueLit; }
  void setNbTrue(int i) { nbTrueLit = i; }
  unsigned criVar() const { return criV; }
  void setCriVar(int v) { criV = v; }
  int lastSatVar() const { return lastSatV; }
  void setLastSatVar(int v) { lastSatV = v; }
  int mostRecent() const { return mostRecentV; }
  void setMostRecent(int v) { mostRecentV = v; }
  int unSATindex() const { return unSATidx; }
  void setUnSATindex(int i) { unSATidx = i; }
  int gt0size() const { return gt0sz; }
  void setGt0size(int s) { gt0sz = s; }
};

/********************* Solver -- the main class: *********************/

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
  /********************* Constructor/Destructor: *********************/
  Solver();
  virtual ~Solver();

  /*********************  Problem specification: *********************/

  /* Add a new variable with parameters specifying variable mode. */
  Var newVar(bool polarity = false, bool dvar = true);

  /* Add a clause to the solver. */
  bool addClause(const vec<Lit>& ps);

  /* Add the empty clause, making the solver contradictory. */
  bool addEmptyClause();

  /* Add a unit clause to the solver. */
  bool addClause(Lit p);

  /* Add a binary clause to the solver. */
  bool addClause(Lit p, Lit q);

  /* Add a ternary clause to the solver. */
  bool addClause(Lit p, Lit q, Lit r);

  /* Add a clause to the solver without making superflous internal copy. Will
   * change the passed vector 'ps'. */
  bool addClause_(vec<Lit>& ps, int64_t weight = 1);

  /************************* Solving: ********************************/

  /* Removes already satisfied clauses. */
  bool simplify(bool simplifyOriginal = false);

  /* Search for a model that respects a given set of assumptions. */
  bool solve(const vec<Lit>& assumps);

  /* Search for a model that respects a given set of assumptions (With resource
   * constraints). */
  lbool solveLimited(const vec<Lit>& assumps);

  /* Search without assumptions. */
  bool solve();

  /* Search for a model that respects a single assumption. */
  bool solve(Lit p);

  /* Search for a model that respects two assumptions. */
  bool solve(Lit p, Lit q);

  /* Search for a model that respects three assumptions. */
  bool solve(Lit p, Lit q, Lit r);

  /* FALSE means solver is in a conflicting state */
  bool okay() const;

  /************ Write CNF to file in DIMACS-format. ******************/
  void toDimacs(FILE* f, const vec<Lit>& assumps);
  void toDimacs(const char* file, const vec<Lit>& assumps);
  void toDimacs(FILE* f, Clause& c, vec<Var>& map, Var& max);

  /************ Convenience versions of 'toDimacs()': ****************/
  void toDimacs(const char* file);
  void toDimacs(const char* file, Lit p);
  void toDimacs(const char* file, Lit p, Lit q);
  void toDimacs(const char* file, Lit p, Lit q, Lit r);

  /*************************** Variable mode: ************************/

  /* Declare which polarity the decision heuristic should use for a variable.
   * Requires mode 'polarity_user'. */
  void setPolarity(Var v, bool b);

  /* Declare if a variable should be eligible for selection in the decision
   * heuristic. */
  void setDecisionVar(Var v, bool b);

  /*************************** Read state: ***************************/

  /* The current assignment of a variable. */
  lbool value(Var x) const;

  /* The current assignment of a literal. */
  lbool value(Lit p) const;

  /* The value of a variable in the last model. The last call to solve must have
   * been satisfiable. */
  lbool modelValue(Var x) const;

  /* The value of a literal in the last model. The last call to solve must have
   * been satisfiable. */
  lbool modelValue(Lit p) const;

  /* The current number of assigned literals. */
  int nAssigns() const;

  /* The current number of original clauses. */
  int nClauses() const;

  /* The current number of learnt clauses. */
  int nLearnts() const;

  /* The current number of variables. */
  int nVars() const;

  int nFreeVars() const;

  /*********************  Resource contraints: ***********************/
  void setConfBudget(int64_t x);
  void setPropBudget(int64_t x);
  void budgetOff();

  /* Trigger a (potentially asynchronous) interruption of the solver. */
  void interrupt();

  /* Clear interrupt indicator flag. */
  void clearInterrupt();

  /*********************  Memory managment: **************************/
  virtual void garbageCollect();
  bool toGarbageCollect();
  void checkGarbage();

  /********** Set configuration options for SCIP integration. ***********/
  void setScipTimeLimit(int time_limit) { scip_time_limit_ = time_limit; }
  void setScipMemLimit(int mem_limit) { scip_memory_limit_ = mem_limit; }

  /**********************  Extra results: ****************************/
  /* If problem is satisfiable, this vector contains the model (if any). */
  vec<lbool> model;

  /* If problem is unsatisfiable (possibly under assumptions), this vector
   * represent the final conflict clause expressed in the assumptions. */
  vec<Lit> conflict;

  /*********************  Mode of operation: *************************/
  FILE* drup_file;

  /* Log level: (0=silent, 1=some, 2=more). */
  int verbosity;

  // [LRB]: TODO
  double step_size;

  // [LRB]: TODO
  double step_size_dec;

  // [LRB]: TODO
  double min_step_size;

  /* The left conflicts times to update 'var_decay'. */
  int timer;

  double var_decay;

  double clause_decay;

  double random_var_freq;

  double random_seed;

  /* True for VSIDS phase, False for LRB phase. */
  bool VSIDS;

  /* Controls conflict clause minimization (0=none, 1=basic, 2=deep). */
  int ccmin_mode;

  /* Controls the level of phase saving (0=none, 1=limited, 2=full). */
  int phase_saving;

  bool rnd_pol;  // Use random polarities for branching heuristics.

  /* Initialize variable activities with a small random value. */
  bool rnd_init_act;

  /* The fraction of wasted memory allowed before a garbage collection is
   * triggered. */
  double garbage_frac;

  int restart_first;  // The initial restart limit (default 100).

  /* The factor with which the restart limit is multiplied in each restart
   * (default 1.5).*/
  double restart_inc;

  /* The intitial limit for learnt clauses is a factor of the original clauses
   * (default 1 / 3). */
  double learntsize_factor;

  /* The limit for learnt clauses is multiplied with this factor each restart
   * (default 1.1). */
  double learntsize_inc;

  int learntsize_adjust_start_confl;
  double learntsize_adjust_inc;

  /*********************  Statistics: ********************************/

  uint64_t solves;           // The number of calls to 'solve_()'.
  uint64_t starts;           // The number of restarts.
  uint64_t decisions;        // The number of decisions.
  uint64_t rnd_decisions;    // The number of random decisions.
  uint64_t propagations;     // The number of propagations.
  uint64_t conflicts;        // The number of conflicts.
  uint64_t conflicts_VSIDS;  // The number of conflicts in VSIDS phase.

  /* Count the number of decision variables in the 'decision' vector. */
  uint64_t dec_vars;

  uint64_t clauses_literals;  // The number of literals in original clauses.

  uint64_t learnts_literals;  // The number of literals in learnt clauses.

  /* The number of literals in learnt clauses before simplify. */
  uint64_t max_literals;

  /* The number of literals in learnt clauses after simplify. */
  uint64_t tot_literals;

  /* [LRB] for each variable, record the current 'conflicts' value when it is
   * enqueued. Used for calculating variable's age and activity. */
  vec<uint32_t> picked;

  /* [LRB] for each variable, record the number of conflicts related to it. */
  vec<uint32_t> conflicted;

  vec<uint32_t> almost_conflicted;
#ifdef ANTI_EXPLORATION
  vec<uint32_t> canceled;
#endif

 protected:
  /*********************  Helper structures: *************************/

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

  struct VarOrderGt {
    const vec<double>& activity;
    bool operator()(Var x, Var y) const { return activity[x] < activity[y]; }
    VarOrderGt(const vec<double>& act) : activity(act) {}
  };

  struct LitOrderWeightDec {
    const vec<int64_t>& weights;
    bool operator()(Lit x, Lit y) const {
      return weights[var(x)] > weights[var(y)];
    }
    LitOrderWeightDec(const vec<int64_t>& w) : weights(w) {}
  };

  struct LitOrderWeightInc {
    const vec<int64_t>& weights;
    bool operator()(Lit x, Lit y) const {
      return weights[var(x)] < weights[var(y)];
    }
    LitOrderWeightInc(const vec<int64_t>& w) : weights(w) {}
  };

  struct VarOrderWeightDec {
    const vec<int64_t>& weights;
    const bool* totalOrder;
    bool operator()(Var x, Var y) const {
      if (weights[x] != weights[y]) return weights[x] > weights[y];
      return totalOrder != nullptr && *totalOrder && x < y;
    }
    VarOrderWeightDec(const vec<int64_t>& w, const bool* t = nullptr)
        : weights(w), totalOrder(t) {}
  };

  struct VarOrderWeightActivityDec {
    const vec<int64_t>& weights;
    const vec<double>& activity;
    const bool& totalOrder;
    bool operator()(Var x, Var y) const {
      if (weights[x] != weights[y]) return weights[x] > weights[y];
      if (activity[x] != activity[y]) return activity[x] < activity[y];
      return totalOrder && x < y;
    }
    VarOrderWeightActivityDec(const vec<int64_t>& w, const vec<double>& a,
                              const bool& t)
        : weights(w), activity(a), totalOrder(t) {}
  };

  struct LitOrderPartition {
    const vec<int64_t>& weights;
    vec2<Lit, vec<Lit>>& conflictLits;
    bool operator()(Lit x, Lit y) const {
      return (conflictLits[x].size() < conflictLits[y].size()) ||
             (conflictLits[x].size() == conflictLits[y].size() &&
              weights[var(x)] > weights[var(y)]);
    }
    LitOrderPartition(const vec<int64_t>& w, vec2<Lit, vec<Lit>>& c)
        : weights(w), conflictLits(c) {}
  };

  struct LitOrderPartitionInverse {
    const vec<int64_t>& weights;
    vec2<Lit, vec<Lit>>& conflictLits;
    bool operator()(Lit x, Lit y) const {
      return (conflictLits[x].size() > conflictLits[y].size()) ||
             (conflictLits[x].size() == conflictLits[y].size() &&
              weights[var(x)] > weights[var(y)]);
    }
    LitOrderPartitionInverse(const vec<int64_t>& w, vec2<Lit, vec<Lit>>& c)
        : weights(w), conflictLits(c) {}
  };

  struct SkipCoresOrder {
    const vec<int>& countL;
    const vec<int>& minL;
    bool operator()(int i, int j) const {
      return countL[i] > countL[j] ||
             (countL[i] == countL[j] && minL[i] < minL[j]);
    }
    SkipCoresOrder(const vec<int>& cL, const vec<int>& mL)
        : countL(cL), minL(mL) {}
  };

  /* A soft literal in core with the locked weights. */
  struct coreLit {
    Lit lit;         // The soft literal in the owner core.
    int64_t weight;  // The locked soft weight by the owner core.

    coreLit(Lit l, int64_t w) : lit(l), weight(w) {};
    coreLit() {};
  };

  struct CoreLitOrderWeightInc {
    bool operator()(coreLit x, coreLit y) const { return x.weight < y.weight; }
    CoreLitOrderWeightInc() {}
  };

  struct CoreLitOrderWeightDec {
    bool operator()(coreLit x, coreLit y) const { return x.weight > y.weight; }
    CoreLitOrderWeightDec() {}
  };

  struct CoreLitLessThanTrailIndex {
    const vec<VarData>& vardata;
    CoreLitLessThanTrailIndex(const vec<VarData>& vd) : vardata(vd) {}
    bool operator()(const coreLit& x, const coreLit& y) const {
      return vardata[var(x.lit)].index < vardata[var(y.lit)].index;
    }
  };

  // Helper for 'setLitWeightBeforeCancelAssignment', record the weights for the
  // soft literals to create a new core.
  struct assistantWeight {
    /* remaining weight for the soft lit in new core, eg5: rw(s1) */
    int64_t freeWeight;
    // eg5: wlock(s1, c1) + wlock(s1, c2) + xxx
    int64_t inSubcoreWeight;  // the sum of locked weights in unlocked cores.
    assistantWeight(int64_t fw, int64_t iw)
        : freeWeight(fw), inSubcoreWeight(iw) {};
    assistantWeight() : freeWeight(0), inSubcoreWeight(0) {};
    void reset() {
      freeWeight = 0;
      inSubcoreWeight = 0;
    }
    int64_t sum() {
      assert(freeWeight >= 0 && inSubcoreWeight >= 0);
      return freeWeight + inSubcoreWeight;
    }
  };

  /* A local core is a subset of soft clauses that cannot all be satisfied
   * without falsifying a hard clause at the current search tree node. */
  struct LocalCore {
    vec<coreLit> coreLits;  // The vector of soft literals in the core.

    /* The reason of this core (soft conflict). Produced by analyse the
     * unit propagate of soft literals. */
    vec<Lit> reasons;

    /* The weight of this core, equals the minimal weights of all the locked
     * soft literals. */
    int64_t weight;

    /* The total weights of all the failed soft literals in UP. The core can be
     * unlocked when falsifiedWeight >= weight. */
    int64_t falsifiedWeight;

    int level;  // The decision level when the core is created.

    /* Mark if the core is processed in conflict analysis. */
    bool seen;

    /* Mark if this core used any dominance constraint/clause (pure-H/D taint). */
    bool domDerived;

    /* Mark the index of the current trail when the core is unlocked. Will be
     * used when compute the weight of new created core. */
    int unlockedIndex;

    LocalCore()
        : coreLits(),
          reasons(),
          weight(0),
          falsifiedWeight(0),
          level(0),
          seen(false),
          domDerived(false),
          unlockedIndex(-1) {};

    /* Clear all the data in this core for recycle purpose. */
    void reset() {
      coreLits.clear();
      reasons.clear();
      weight = 0;
      falsifiedWeight = 0;
      level = 0;
      seen = false;
      domDerived = false;
      unlockedIndex = -1;
    }

    /* The size of core is the number of literals in it. */
    inline int size() const { return coreLits.size(); }
  };

  /*********************  Solver state: ******************************/

  /* If FALSE, the constraints are already unsatisfiable. No part of the solver
   * state may be used! */
  bool ok;

  // Clauses from original problem and added by preprocessing.
  vec<CRef> clauses;

  vec<CRef> learnts_core;   // List of core learnt clauses.
  vec<CRef> learnts_tier2;  // List of tier2 learnt clauses.
  vec<CRef> learnts_local;  // List of local learnt clauses.

  double cla_inc;  // Amount to bump next clause with.

  /* Conflict history base measurement for variables branching priority. */
  vec<double> activity_CHB;

  /* Variable State Independent Decaying Sum measurement for variables branching
   * priority. */
  vec<double> activity_VSIDS;

  double var_inc;  // Amount to bump next variable with.

  /* Watches for binary clauses only. */
  OccLists<Lit, vec<Watcher>, WatcherDeleted> watches_bin;

  /* 'watches[lit]' is a list of constraints watching 'lit' (will  go there if
   * literal becomes true). */
  OccLists<Lit, vec<Watcher>, WatcherDeleted> watches;

  vec<lbool> assigns;  // The current assignments vector.

  vec<char> polarity;  // The preferred polarity of each variable.

  /* Declares if a variable is eligible for selection in the decision heuristic.
   */
  vec<char> decision;

  /* Assignment stack; stores all assigments made in the order they were made.
   */
  vec<Lit> trail;

  /* Separator indices for different decision levels in 'trail'. */
  vec<int> trail_lim;

  vec<VarData> vardata;  // Stores reason and level for each variable.

  /* Head of queue (as index into the trail -- no more explicit propagation
   * queue in MiniSat). */
  int qhead;

  /* Number of top-level assignments since last execution of 'simplify()'. */
  int simpDB_assigns;

  /* Remaining number of propagations that must be made before next execution of
   * 'simplify()'. */
  int64_t simpDB_props;

  /* Current set of assumptions provided to solve by the user. */
  vec<Lit> assumptions;

  /* A priority queue of variables ordered with respect to the variable
   * activity, order_heap_distance. */
  Heap<VarOrderLt> order_heap_CHB, order_heap_VSIDS;

  double progress_estimate;  // Set by 'search()'.

  /* Indicates whether possibly inefficient linear scan for satisfied clauses
   * should be performed in 'simplify'. */
  bool remove_satisfied;

  int core_lbd_cut;
  float global_lbd_sum;

  /* For computing moving averages of recent LBD values. */
  MyQueue<int> lbd_queue;

  uint64_t next_T2_reduce, next_L_reduce;

  /* Clause memory manager and grabage collector. */
  ClauseAllocator ca;

  /* Temporaries (to reduce allocation overhead). Each variable is prefixed by
   * the method in which it is used, exept 'seen' wich is used in several
   * places. */
  vec<char> seen;

  vec<Lit> analyze_stack;

  vec<Lit> analyze_toclear;

  /* Auxiliary vector to store the literals for a clause. Remember to clear
   * before/after it. */
  vec<Lit> add_tmp;

  vec<Lit> add_oc;

  /* Mostly for efficient LBD computation. 'seen2[i]' will indicate if decision
   * level or variable 'i' has been seen. */
  vec<uint64_t> seen2;

  uint64_t counter;  // Simple counter for marking purpose with 'seen2'.

  double max_learnts;
  double learntsize_adjust_confl;
  int learntsize_adjust_cnt;

  /********************* Resource contraints : ***********************/

  int64_t conflict_budget;     // -1 means no budget.
  int64_t propagation_budget;  // -1 means no budget.
  bool asynch_interrupt;

  /********************* Main internal methods: **********************/

  /* Insert a variable in the decision order priority queue. */
  void insertVarOrder(Var x);

  /* Return the next decision variable. */
  Lit pickBranchLit();

  /* Begins a new decision level. */
  void newDecisionLevel();

  /* Enqueue a literal. Assumes value of literal is undefined. */
  void uncheckedEnqueue(Lit p, CRef from = CRef_Undef);

  /* Test if fact 'p' contradicts current state, enqueue otherwise. */
  bool enqueue(Lit p, CRef from = CRef_Undef);

  /* Perform unit propagation. Returns possibly conflicting clause. */
  CRef propagate();

  /* Backtrack until a certain level. */
  void cancelUntil(int level);

  void analyze(CRef confl, vec<Lit>& out_learnt, int& out_btlevel,
               int& out_lbd, bool* out_dom = nullptr);

  /* COULD THIS BE IMPLEMENTED BY THE ORDINARIY "analyze" BY SOME REASONABLE
   * GENERALIZATION? */
  void analyzeFinal(Lit p, vec<Lit>& out_conflict);

  /* (helper method for 'analyze()') */
  bool litRedundant(Lit p, uint32_t abstract_levels, bool* out_dom = nullptr);

  /* Search for a given number of conflicts. */
  lbool search(int& nof_conflicts);

  /* Main solve method (assumptions given in 'assumptions'). */
  lbool solve_();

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

  /* Reduce the set of learnt clauses. */
  void reduceDB();
  void reduceDB_Tier2();

  /* Shrink 'cs' to contain only non-satisfied clauses. */
  void removeSatisfied(vec<CRef>& cs);

  void safeRemoveSatisfied(vec<CRef>& cs, unsigned valid_mark);

  void rebuildOrderHeap();

  /* Further learnt clause minimization by binary resolution. */
  bool binResMinimize(vec<Lit>& out_learnt, bool* out_dom = nullptr);

  /*********** Maintaining Variable/Clause activity: *****************/

  /* Decay all variables with the specified factor. Implemented by increasing
   * the 'bump' value instead. */
  void varDecayActivity();

  /* Increase a variable with the current 'bump' value. */
  void varBumpActivity(Var v, double mult);

  /* Decay all clauses with the specified factor. Implemented by increasing the
   * 'bump' value instead. */
  void claDecayActivity();

  /* Increase a clause with the current 'bump' value. */
  void claBumpActivity(Clause& c);

  /********************* Operations on clauses: **********************/

  /* Attach a clause to watcher lists. */
  void attachClause(CRef cr);

  /* Detach a clause to watcher lists. */
  void detachClause(CRef cr, bool strict = false);

  /* Detach and free a clause. */
  void removeClause(CRef cr);

  /* Returns TRUE if a clause is a reason for some implication in the current
   * state. */
  bool locked(const Clause& c) const;

  /* Returns TRUE if a clause is satisfied in the current state. */
  bool satisfied(const Clause& c, bool checkFullAssignments = false) const;

  void relocAll(ClauseAllocator& to);

  /********************* Misc: ***************************************/

  /* Gives the current decisionlevel. */
  int decisionLevel() const;

  /* Used to represent an abstraction of sets of decision levels. */
  uint32_t abstractLevel(Var x) const;

  CRef reason(Var x) const;

  int level(Var x) const;

  int trailIndex(Var x) const;

  /* DELETE THIS ?? IT'S NOT VERY USEFUL ... */
  double progressEstimate() const;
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

  /********************* Static helpers: *****************************/

  /* Returns a random float 0 <= x < 1. Seed must never be 0. */
  static inline double drand(double& seed) {
    seed *= 1389796;
    int q = (int)(seed / 2147483647);
    seed -= (double)q * 2147483647;
    return seed / 2147483647;
  }

  /* Returns a random integer 0 <= x < size. Seed must never be 0. */
  static inline int irand(double& seed, int size) {
    return (int)(drand(seed) * size);
  }

  /********************* simplify ************************************/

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
    buf_ptr = drup_buf;
    buf_len = 0;
  }
#endif
  inline void fixBinClauseOrder(Clause& c);
  bool simplifyAll();
  bool simplifyLearnt(Clause& c, CRef cr, vec<Lit>& lits, bool* out_dom = nullptr);
  bool simplifyLearnt_core();
  bool simplifyLearnt_tier2();
  bool simplifyOriginalClauses(vec<CRef>& clauseSet);

  /* Record current trail size and data structures relate to the current
   * assignment. */
  void setTrailRecord();

  /* Resume the context state to last record point. */
  void resetTrailRecord();

  /* Withdraw the assignments by propagation and do 'resetTrailRecord'. */
  void cancelUntilTrailRecord();

  /* Same as 'cancelUntilTrailRecord' and clear the 'seen'.  */
  void cancelUntilTrailRecordUnsee();

  /* Same as 'cancelUntilTrailRecord' and update the activities of soft literals
   * in 'orderHeapLookahead'.  */
  void cancelUntilTrailRecordFillHeap();

  void simpleUncheckEnqueue(Lit p, CRef from = CRef_Undef);

  CRef simplePropagate(bool useLazy = false, int* hardEndOut = nullptr);

  CRef simplePropagateForAMO(vec<Lit>& trueLits, bool useLazy = false);

  /* [LA] lookahead context of current trail stack length. */
  int trailRecord;

  uint64_t nbSimplifyAll;

  uint64_t simplified_length_record;

  uint64_t original_length_record;

  uint64_t s_propagations;

  int nbGrbgCllct;

  vec<Lit> simp_learnt_clause;

  long curSimplify;

  uint64_t nbconfbeforesimplify;

  int incSimplify;

  vec<double> var_iLevel;

  vec<double> var_iLevel_tmp;

  uint64_t nbcollectfirstuip;

  uint64_t nblearntclause;

  uint64_t nbDoubleConflicts;

  uint64_t nbTripleConflicts;

  int uip1;

  int uip2;

  vec<int> pathCs;

  uint64_t previousStarts;

  double var_iLevel_inc;

  vec<Lit> involved_lits;

  double my_var_decay;

  vec<CRef> usedClauses;

  bool removed(CRef cr);
  void simplifyConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                              int& out_lbd, bool* out_dom = nullptr);
  void analyzeSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                           int& out_lbd, bool* out_dom = nullptr);
  void getConflictingClause(vec<Lit>& conflictClause, int& maxConflLevel);
  void getConflictingClauseSimple(vec<Lit>& conflictClause, int& maxConflLevel);
  void seeReasons(vec<Lit>& conflictClause, int& maxConflLevel,
                  vec<Lit>& reasons);
  void seeReason(vec<Lit>& conflictClause, int& maxConflLevel, Lit q);

  vec<CRef> falseSoftClauses;

  /* The database to store all the soft clauses. */
  vec<CRef> softClauses;

  vec<int> falseSoftClauses_lim;

  /* The number of soft conflicts. */
  uint64_t softConflicts;

  /* The number of literals in all the soft conflicts. */
  uint64_t softLiterals;

  /* Marked as true when learning a new soft clause. Cleared after adding the
   * newly learned clause into database. */
  bool softConflictFlag;

  struct softWatcher {
    CRef cref;
    softWatcher(CRef cr) : cref(cr) {}
    bool operator==(const softWatcher& w) const { return cref == w.cref; }
    bool operator!=(const softWatcher& w) const { return cref != w.cref; }
  };

  /* The total weight of all soft clauses (sum of weightsBckp). */
  int64_t totalWeight;
  int64_t nbInputSoftClauses = 0;

  unsigned int weight;

  int instanceType;

  int nbOriVars;

  int nbClauseReduce;

  int falseSoftClausesRecord;

  int nbOriginalVars;

  // WMaxACDC (C41, 21 Nov; as MaxACDC, C21): a timeout or an interrupt only
  // sets stopRequested (the signal handler in simp/Main.cc); search() calls
  // onStop at the top of its loop, a safe point, and onStop prints the report
  // and ends the run.
  volatile sig_atomic_t stopRequested = 0;
  void (*onStop)() = nullptr;

  // WMaxACDC (C41, step 2, 21 Nov): MaxACDC's constraints with weights, written
  // at the start as clauses (-acdc-encode). The encoder is MaxACDC's
  // (maxacdc/code/core/AcdcEncode.cc), changed for weights as tools/acdcw.py
  // is (notes/c07_design.md, sections 2 and 5); its functions are in
  // core/AcdcEncode.cc, the hook in addHardClausesForSoftClauses, after
  // nbOriginalVars = nVars(), so the auxiliary variables are numbered after
  // the original ones and stay out of the v line. In step 2 the auxiliary
  // variables are ordinary decision variables; step 3 adds MaxACDC's hooks
  // (out of elimination and subsumption, decided last, written out by
  // encInline). Weights, bounds and sums are 64-bit.
  bool encOn = false;
  bool encDump = false;  // -acdc-encode-dump: the formula, the constraints, the clauses
  double encBudget = 0, encNsBudget = 0;  // -acdc-budget, -acdc-nonstrict-budget
  int encMaxDelay = -1;  // -acdc-max-delay; -1: no gate
  bool encOrderDelay = false, encGateHardOnly = false, encNs = false;
  int encOrderDegree = 0;  // -acdc-order-degree: 1 highest first, -1 lowest, 0 off
  bool encDelayMaxacdc = false;  // -acdc-delay-maxacdc: MaxACDC's delay formula
  bool encOrientShort = false;   // C43: -acdc-orient-short, the orientation by unit and binary soft clauses only
  int encMaxTerms = 12;          // -acdc-max-terms: the cut of a wide constraint with unequal weights
  int encMaxSets = 100000;       // -acdc-max-sets: the minimal sets allowed after the cut
  uint64_t encSkipFixed = 0, encSkipGone = 0, encUnits = 0, encPref = 0, encCounting = 0;
  uint64_t encVoidCount = 0, encVoidAlo = 0, encFormPlain = 0, encFormSeq = 0, encFormGte = 0;
  uint64_t encCut = 0, encClauses = 0, encLits = 0, encAux = 0, encEscAux = 0, encTermAux = 0;
  uint64_t encEscPair = 0, encEscChain = 0, encUnitClauses = 0;
  uint64_t encRounds = 0, encEscTests = 0, encEscDead = 0, encEscUnits = 0;
  uint64_t encLiftTseit = 0, encLift1H = 0, encLiftKH = 0;
  uint64_t encSwapCons = 0, encSwapUnits = 0;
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
  uint64_t encBudgetKept = 0, encBudgetDropped = 0, encBudgetUsed = 0, encGateDropped = 0;
  uint64_t encNsBuilt = 0, encNsVoid = 0, encNsUnits = 0, encNsKept = 0, encNsDropped = 0;
  uint64_t encNsUsed = 0, encNsGateDropped = 0;
  int encDelayBound = -1;  // the gate's bound in use (-1 without hard clauses under -acdc-gate-hard-only)
  bool encRan = false;     // encInit ran (not in the lexicographic hardening stages)
  double encTime = 0;      // CPU seconds spent in encInit
  Var encAuxLo = 0;        // the auxiliary variables are encAuxLo, encAuxLo + 1, ...
  std::vector<Lit> encPendingUnits;  // the encodings' unit clauses until encInit sets them
  std::vector<char> encAuxNeg;       // per auxiliary variable: 1 if the value of its role is false
  // The buffer of encInit (as MaxACDC, C18 step 7b): the auxiliary variables
  // are numbered in it only (encVirtRole: the value of the role is true;
  // encVirtKind: 'e' escape, 'c' chain link, 't' term, 'k' counter), and
  // encFlush makes them solver variables and adds the clauses.
  bool encBuffering = false;
  std::vector<char> encVirtRole, encVirtKind;
  std::vector<Lit> encBufLits;
  std::vector<uint64_t> encBufBeg;
  std::vector<uint32_t> encBufLen;
  struct EncC {  // a weighted constraint (core/AcdcEncode.cc and core/AcdcLazy.cc)
    Lit pref;
    int64_t bound = 0;
    std::vector<std::pair<Lit, int64_t>> lits;  // one-literal terms, with weights
    std::vector<std::pair<int64_t, int>> conj, disj;  // (weight, index into encInit's soft clauses S)
    std::vector<int> esc;  // the hard clauses (-pref v R)
    bool ns = false;  // C33: the non-strict constraint of the non-preferred literal (pref is then -l_v)
    bool pureSingle = false;  // unlifted single-variable Lemma 2.4' constraint (exact for model polishing)
    int form = -1;    // encPlan: 0 plain, 1 sequential counter, 2 totalizer; -1 not planned yet
    int keep = 0;     // the terms kept, the first `keep` of order (all of them unless cut)
    bool cut = false;
    int64_t gd = 1, b = 0;   // the gcd of the kept terms' weights, and the bound divided by it
    uint64_t size = 0;       // the chosen form's clauses plus auxiliary variables
    std::vector<int> order;  // the terms, heaviest first (stable): lits, then conj, then disj
  };
  int64_t encDelayBase(const EncC& c) const;  // C51: a constraint's delay without its escapes
  void encInit();
  // C46 (22 Nov): S, the soft clauses, since the constraints' long terms are indices into it
  void encSelect(std::vector<EncC>& cs, const std::vector<std::vector<Lit>>& H,
                 const std::vector<std::vector<Lit>>& S, double budget, bool ns);
  void encPlan(EncC& c);  // the form of a counting constraint and its size (encSelect and the writer)
  bool encGone(Var v);    // eliminated or substituted: no constraint
  Lit encNewAux(bool roleTrue, char kind);
  void encAddClause(vec<Lit>& ps);
  void encFlush();
  void encPrint();
  // WMaxACDC (C41, step 3, 21 Nov): MaxACDC's hooks into the search (C18,
  // steps 6 to 7c), in WMaxCDCL's code.
  // - encInline writes out, in encInit's buffer, the auxiliary variables that
  //   WMaxCDCL's elimination would remove (encVirtGone), by its rules;
  std::vector<char> encVirtGone, encBufDead;
  uint64_t encInlineEsc = 0, encInlineChain = 0, encInlineTerm = 0, encInlineCounter = 0;
  // C47 step 2: c0 and a0 limit it to the buffer's clauses and auxiliary variables from there (encTrialSize)
  void encInline(uint64_t otherClauses, uint64_t otherVars, size_t c0 = 0, size_t a0 = 0);
  // C47 step 2 (23 Nov; solver/PLAN.md, C47; MaxACDC's): -acdc-budget-measure=1 sizes each candidate after the
  // inlining, by formula (bound 0 without escapes) or written alone into the buffer, inlined and removed again
  // (encTrialSize), orders the candidates by their literals, and keeps one while the clauses and literals it
  // adds fit in the budget times the formula's clauses and literals; a clause without auxiliary variables that
  // a kept constraint has written already (encWritten) adds nothing; 0 is the estimate. -acdc-dedup writes each
  // identical clause once (encFlush). Both off by default.
  int encMeasure = 0;
  bool encDedup = false;
  bool encInTrial = false;  // encTrialSize is writing a candidate: no dump lines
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
  void encWriteOne(EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S);
  void encTrialSize(EncC& c, const std::vector<std::vector<Lit>>& H, const std::vector<std::vector<Lit>>& S,
                    uint64_t otherClauses, uint64_t otherVars, uint64_t& cl, uint64_t& lits,
                    std::vector<Lit>& freeLits, std::vector<uint32_t>& freeLen);
  // - the auxiliary variables are not decision variables; when nothing else is
  //   left to decide, pickBranchLit decides the open ones, each with the value
  //   of its role (encCompNext). The variables before encCompCursor are
  //   assigned (cancelUntil and cancelUntilBeginning reset it); encCompLevel is
  //   the decision level of the first decision of this last phase, or -1;
  int encCompCursor = 0;
  int encCompLevel = -1;
  uint64_t encCompDecisions = 0, encCompConflicts = 0, encCompMissed = 0;
  Lit encCompNext();
  bool encInComp() const { return encCompLevel >= 0 && decisionLevel() >= encCompLevel; }
  // - a clause of ours (ca[cr].acdc()) longer than encSbsmLimit is not a
  //   candidate of the subsumption (subsumeClauses, simplesubsumeClauses):
  //   neither removed nor strengthened. MaxCDCL's fSbsmLimit was 7; WMaxCDCL
  //   has no such limit, so the constant is MaxACDC's value;
  static const int encSbsmLimit = 7;
  uint64_t encSbsmSkipped = 0;
  bool acdcSkipSbsm(CRef dr) {
    const Clause& d = ca[dr];
    if (!d.acdc() || d.size() <= encSbsmLimit) return false;
    encSbsmSkipped++;
    return true;
  }
  // - the auxiliary variables are not candidates of the elimination by
  //   resolution (buildElimHeap), except a pure one, which goes with no
  //   resolvent (MaxACDC, C18 step 7c); encElimSkipped counts the candidate
  //   slots skipped, summed over the calls of buildElimHeap;
  uint64_t encElimSkipped = 0;
  bool encIsAux(Var v) const {
    return encOn && v >= encAuxLo && v < encAuxLo + (Var)encAuxNeg.size();
  }
  // - the flag of our clauses is saved with their literals for the rebuild
  //   after a failed upper bound (saveClausesAndSoftLits, restore).
  std::vector<char> savedClauseAcdc;

  // WMaxACDC lazy constraint evaluator (core/AcdcLazy.cc): holds full
  // untruncated 64-bit weighted constraints natively (0 aux vars, 0 upfront
  // clauses), checks them lazily via 3-tier watches during search, synthesizes
  // minimal conflict clauses into lazyConfl (CRef_Lazy), and optionally
  // promotes hot compact constraints into plain clauses at level 0.
  bool encLazy = false;
  bool encLazyPreLk = false;     // -acdc-lazy-pre-lk: check lazy constraints before lookaheadQscore
  bool encLazyLk = false;        // -acdc-lazy-lk: probe-gated lazy core/unit extraction inside lookahead
  bool encLazyLkProp = false;    // -acdc-lazy-lk-prop: lazy unit propagation inside lookahead
  bool encLazyPreProp = false;   // -acdc-lazy-pre-prop: lazy unit propagation inside pre-search simplePropagate
  bool encLazyBin = false;       // -acdc-lazy-bin: emit exact 0-aux binary implicates before pre-search
  bool encLazyLift = false;      // -acdc-lazy-lift: Corollary 3 lifting of Tseit2/Pure1H/PureKH objective vars
  bool encLazySwap = false;      // -acdc-lazy-swap: Corollary 4 pair-swap domination on binary mutexes H |= (~a v ~b)
  bool encLazyOnConflict = false;    // -acdc-lazy-on-conflict: conflict-gated (dual-role) dominance checks on backtrack
  bool encLazyPolish = false;        // -acdc-lazy-polish: primal __int128 1-flip descent on feasible models via pure single-var constraints
  bool encLazySattimePure = false;   // -acdc-lazy-sattime-pure: exclude dominance-derived learnt clauses & equivalences from Satttime
  bool binConflDom = false;          // whether the current CRef_Bin conflict clause is dominance-derived
  bool acdcLkCache = false;      // -acdc-lk-cache: cache sorted lookahead prefix during moreLookahead
  bool acdcLkValidHeap = false;  // -acdc-lk-order (implied by -acdc-lk-cache): valid min-heap + deterministic (weight, activityLB, var_id) order
  inline bool clauseIsDom(CRef cr) const { return ca[cr].domDerived() || ca[cr].acdc(); }
  inline bool lazyLkActive() const {
    return encLazy && encLazyLk && !encLazyOnConflict;
  }

  // Sorted prefix cache over orderHeapLookahead during moreLookahead().
  // Parallel arrays keep the inner scan (lkPrefixVar) 4 bytes/entry in L1 cache.
  bool lkPrefixActive = false;
  bool lkHasTail = false;
  Var lkTailVar = var_Undef;
  int64_t lkTailW = 0;
  double lkTailAct = 0.0;
  int lkCursor = 0;
  int lkPrefixDead = 0;
  std::vector<Var> lkPrefixVar;
  std::vector<int64_t> lkPrefixW;
  std::vector<double> lkPrefixAct;
  std::vector<int> lkPrefixPos;  // index in lkPrefixVar, or -1 if not live
  void flushLookaheadPrefix();
  void compactLookaheadPrefix();
  int encLazyPromote = 0;       // -acdc-lazy-promote: fires before root promotion (0: off)
  int encLazyPromoteCap = 64;  // -acdc-lazy-promote-cap: max plain clauses per promoted constraint

  struct LazyMasterCon {
    Lit pref;
    int64_t bound;  // < 0: preference/unit (no terms); >= 0: weighted counting
    uint32_t litsBeg, litsEnd;
    uint32_t conjBeg, conjEnd;
    uint32_t disjBeg, disjEnd;
    uint32_t escBeg, escEnd;
    uint8_t flags;  // bit 0: non-strict, bit 1: unit, bit 2: pure single-var Lemma 2.4' (exact for polishing)
  };
  struct LazyFlatTerm {
    int64_t weight;  // positive 64-bit weight
    uint32_t data;   // toInt(lit) for kind 0; soft clause index si for kind 1/2
    uint8_t kind;    // 0: 1-lit, 1: disj [E = 1], 2: conj [D = 0]
  };
  struct LazyLiveCon {
    Lit pref;
    __int128 bound;     // -1 for preference/unit; >= 0 for weighted counting
    __int128 needSafe;  // maxW - bound >= 1 when bound >= 0; else 0
    __int128 watchW;    // weight sum of currently-watched non-true terms
    int64_t watchMaxW;  // max weight among currently-watched terms (for H1b unit forcing)
    uint32_t masterIdx;
    uint32_t escBeg, escEnd, escCur, escCur2;
    uint32_t termBeg, termEnd;
    uint32_t gen;
    uint8_t state;  // 0: pref, 1: esc, 2: terms, 3: retired
    uint8_t flags;  // bit 0: non-strict, bit 1: unit, bit 2: pure single-var Lemma 2.4' (exact for polishing)
  };
  struct LazyWatch {
    uint32_t k;
    uint32_t gen;
  };
  struct LazyTermWatch {
    uint32_t k;
    uint32_t slot;
    uint32_t gen;
  };
  struct LazyTermCand {
    int lv;
    int64_t w;
    uint8_t kind;  // 0: literal (~lit), 1: conj [D = 0] (si)
    Lit lit;
    uint32_t si;
  };
  struct LazyPromoSet {
    std::vector<Lit> lits;
    std::vector<uint64_t> off;
    std::vector<uint32_t> len;
    std::vector<uint64_t> hashes;
    std::vector<uint32_t> table;  // 1-based entry index, 0 = empty
    size_t mask = 0;
    void clear() {
      lits.clear();
      off.clear();
      len.clear();
      hashes.clear();
      table.clear();
      mask = 0;
    }
    void grow();
    bool has(const Lit* q, uint32_t n, uint64_t h) const;
    bool insert(const Lit* q, uint32_t n, uint64_t h);
  };

  vec<Lit> lazyConfl;  // synthesized conflict clause for CRef_Lazy
  std::vector<LazyMasterCon> lazyCons;
  std::vector<std::pair<Lit, int64_t>> lazyMasterLits;
  std::vector<std::pair<uint32_t, int64_t>> lazyMasterConj, lazyMasterDisj;
  std::vector<uint32_t> lazyMasterEsc;
  std::vector<uint32_t> lazyMHHead, lazyMSHead;
  std::vector<Lit> lazyMHLits, lazyMSLits;
  bool lazyHasConj = false;

  // Compiled live epoch state (rebuilt only when a variable in lazyLiveVarUsed is eliminated, or on recover).
  bool lazyNeedsRebuild = false;
  int lazyQhead = 0;
  int lazyOccVars = 0;
  int lazyMaxWatchedVar = -1;  // max Var index referenced by any live lazy watch/occurrence
  uint32_t lazyLitFlagsSz = 0;  // 0 when no live lazy watches (plain WMaxCDCL takes 1 compare)
  std::vector<uint8_t> lazyLitFlags;  // exact per-literal bitmask of non-empty live watch buckets
  std::vector<uint32_t> lazyLitEscCnt, lazyLitDisjCnt;  // active clause refcounts per literal
  bool lazyHasTermLit = false;
  bool lazyLkTouched = false;  // set when lookahead/pre-search enqueues a literal with lazyLitFlags[l] != 0
  int lazyElimSynced = -1;
  std::vector<uint8_t> lazyLiveVarUsed;  // 1 iff var is referenced by any live lazy constraint/escape/term
  uint32_t lazyEpoch = 0;
  inline bool lazyNeedsSync() {
    if (lazyNeedsRebuild || lazyOccVars < staticNbVars ||
        lazyElimSynced < 0 || eliminatedVars.size() < lazyElimSynced)
      return true;
    if (eliminatedVars.size() != lazyElimSynced) {
      for (int i = lazyElimSynced; i < eliminatedVars.size(); i++) {
        const Var v = eliminatedVars[i];
        if (v < (int)lazyLiveVarUsed.size() && lazyLiveVarUsed[v]) return true;
      }
      lazyElimSynced = eliminatedVars.size();
    }
    return false;
  }
  inline bool lazyNeedScan() {
    return !lazyCons.empty() && (lazyQhead < trail.size() || lazyNeedsSync());
  }
  std::vector<uint32_t> lazyHRepHead, lazyHRepPacked;
  std::vector<uint8_t> lazyHHasUndef;
  std::vector<uint32_t> lazySRepHead, lazySRepPacked;
  std::vector<uint8_t> lazySHasUndef;
  std::vector<uint32_t> lazyHHead, lazyHData;
  std::vector<uint32_t> lazyDisjHead, lazyDisjData;
  std::vector<LazyLiveCon> lazyLive;
  std::vector<int32_t> lazyMasterToLive;
  std::vector<uint32_t> lazyEscPool;
  std::vector<LazyFlatTerm> lazyTermPool;
  std::vector<uint8_t> lazyTermWatched;
  std::vector<std::vector<LazyWatch>> lazyWatchPref, lazyWatchEsc;
  std::vector<std::vector<LazyTermWatch>> lazyWatchTermLit, lazyWatchDisj, lazyWatchConjLit;
  std::vector<uint64_t> lazyEscActiveBits, lazyDisjActiveBits;
  uint32_t lazyEscNonEmpty = 0, lazyDisjNonEmpty = 0, lazyTermActiveCount = 0;
  uint64_t lazyWatchStale = 0, lazyWatchGcLimit = 8192;

  // On-demand promotion state (reset cleanly on cancelUntilBeginning).
  std::vector<uint32_t> lazyViolCount;
  std::vector<uint8_t> lazyPromoted;
  std::vector<uint32_t> lazyUnpromotableEpoch;
  std::vector<uint32_t> lazyPromoteQueue;
  LazyPromoSet lazyPromoSeen;

  // Scratch buffers reused across lazyCheck / conflict synthesis.
  std::vector<Lit> lazyEscLits;
  std::vector<LazyTermCand> lazyTerms;
  std::vector<uint8_t> lazyPicked;
  std::vector<uint32_t> lazyLitSeen;
  uint32_t lazyLitSeenStamp = 0;
  std::vector<std::pair<uint32_t, Lit>> lazyTmpWatchSlots;

  // Ephemeral per-probe reason arena for H1b lazy unit propagation inside lookahead.
  std::vector<Lit> lazyLkReasonLits;
  std::vector<uint32_t> lazyLkReasonHead;
  void lazyClearLkReasons() {
    lazyLkReasonLits.clear();
    lazyLkReasonHead.clear();
    lazyLkReasonHead.push_back(0);
  }

  // Telemetry counters.
  uint64_t lazyStrictCons = 0, lazyNsCons = 0, lazyUnitCons = 0;
  uint64_t lazyRebuilds = 0, lazyChecks = 0, lazyConflicts = 0;
  uint64_t lazyPrefConflicts = 0, lazyB0Conflicts = 0, lazyBposConflicts = 0;
  uint64_t lazyNsConflicts = 0, lazyLevel0Unsat = 0, lazyLitSum = 0;
  uint64_t lazyPreLkConflicts = 0, lazyLkChecks = 0, lazyLkSkipped = 0, lazyLkConflicts = 0;
  uint64_t lazyLkCores = 0, lazyLkUnits = 0;
  uint64_t lazyLkProps = 0, lazyLkPropsEsc = 0, lazyLkPropsTerm = 0;
  uint64_t lazyBinClauses = 0, lazyBinUnits = 0, lazyBinRetired = 0;
  uint64_t lazyPreProps = 0, lazyPreConfl = 0;
  uint64_t lazyWakesPref = 0, lazyWakesEsc = 0, lazyWakesTerm = 0, lazyWatchGcs = 0;
  uint64_t lazyPromotedCount = 0, lazyPromotedClauses = 0, lazyPromoteSkipped = 0;
  uint64_t lazyPromoteDups = 0, lazyRecovers = 0;
  uint64_t lazyPolishFlips = 0, lazySattimeSkipped = 0;
  int64_t lazyPolishSaved = 0;
  double lazyInitCpu = 0.0, lazyRebuildCpu = 0.0, lazyPromoteCpu = 0.0;

  void lazyInit(std::vector<EncC>& cs, std::vector<std::vector<Lit>>& H,
                std::vector<std::vector<Lit>>& S, std::vector<Lit>& fix);
  void lazyRebuild();
  void lazyResetForRecover();
  bool lazyCheck(bool inLookahead = false);
  int lazyPropagateLK(bool multilocks);
  bool lazyPropagateSimple(vec<Lit>* amoTrueLits);
  int lazyScanTrail(bool inLookahead, int propMode, bool multilocks, vec<Lit>* amoTrueLits);
  bool lazyPromoteAtRoot();
  int64_t lazyPolishModel();
  void lazyPrint() const;
  bool lazyEscUnblocked(uint32_t hi, Lit rp) const;
  bool lazyTermNonTrue(const LazyFlatTerm& t, Lit rp, Lit& watchLit) const;
  void lazyAttachTermWatch(uint32_t k, uint32_t slot, const LazyFlatTerm& t, Lit watchLit, uint32_t gen);
  void lazyPushPrefWatch(uint32_t li, LazyWatch w);
  void lazyActivateEsc(uint32_t hi);
  void lazyDeactivateEsc(uint32_t hi);
  void lazyActivateDisj(uint32_t si);
  void lazyDeactivateDisj(uint32_t si);
  int lazyTryEnterEscOrTerms(uint32_t k, uint32_t excludeEsc, uint32_t keepEsc, bool inLookahead,
                             int propMode, bool multilocks, vec<Lit>* amoTrueLits);
  int lazyWakeTerm(uint32_t k, uint32_t slot, bool inLookahead, int propMode, bool multilocks,
                   vec<Lit>* amoTrueLits);
  int lazyEmitUnit(uint32_t k, Lit imp, uint32_t skipEscIdx, uint32_t extraConjSi,
                   __int128 needCover, int propMode, bool multilocks, vec<Lit>* amoTrueLits);
  int lazyForceEscape(uint32_t k, uint32_t onlyEscIdx, int propMode, bool multilocks,
                      vec<Lit>* amoTrueLits);
  int lazyForceTerms(uint32_t k, __int128 slack, int propMode, bool multilocks,
                     vec<Lit>* amoTrueLits);
  void lazyWatchGC();
  void lazyBuildConflict(uint32_t k, bool inLookahead);
  void lazyDedupConfl();
  int analyzeWithClauseLazy(vec<Lit>& out_learnt);
  int analyzeWithClauseLazyProp(CRef confl, vec<Lit>& out_learnt, int start);
#ifndef NDEBUG
  void lazyVerifyNoneViolated() const;
#endif

  void simpleAnalyzeSoftConflict(vec<Lit>& out_learnt, bool* out_dom = nullptr);

  bool simplifyLearnt_local();

  void addHardClausesForSoftClauses();

  inline bool isSoftLits(Var v);

  inline bool isSoftLits(Lit p);

  inline void getClauseLits(Clause& c, vec<Lit>& v);

  void reduceDB_core();

  vec<Lit> falseLits;  // Collection of false literals in current node.

  vec<int> falseLits_lim;

  int falseLitsRecord;

  // Record the sum of the core weights of all the detected cores by lookahead.
  int64_t lookaheadConflictCost;

  // TODO: ???
  vec<int64_t> countedWeight_lim;

  // TODO: ???
  vec<int64_t> satisfiedWeight_lim;

  int64_t nonInferenceCost;

  int64_t updateCost;

  int next_C_reduce;

  /* [RL] the number of unit propagation triggered by lookahead. */
  uint64_t lk_propagations;

  /* [RL] the sum of LB. */
  // WMaxACDC (C41, 21 Nov): double, as totalPrunedLB2 below.
  double totalPrunedLB;

  /* [RL] the sum of LB square. TODO: check overflow? */
  // WMaxACDC (C41, 21 Nov): double. As int64_t, lb * lb overflowed when the
  // bound passed 3.04e9, which weights of 1e9 reach (UndefinedBehaviorSanitizer:
  // signed integer overflow in lookahead.cc, on formulas of the weighted Max
  // 2-SAT draw). Both sums feed only the printed mean and deviation of the
  // pruned bounds (printSearchStatistics), never the search.
  double totalPrunedLB2;

  /* [AUX] the current falsied soft literal by lookahead propagation. */
  Var falseVar;

  /* [AUX] the weight of current 'falseVar'. */
  int64_t falseVarWeight;

  /* [AUX] the trail index limitation for lookahead propagation. */
  int trailIndexLimit = 0;

  /* [AUX] how many propagation steps are allowed after found the first falseVar
   * or falseCore. */
  int trailIndexLimitDelta = 100;

  /* Clear all the false var related data. */
  void clearFalseVar() {
    falseVar = var_Undef;
    falseVarWeight = 0;
  }

  /* [AUX] when the core weight decreased to 0, the core is unlocked and will be
   * recorded here. */
  int falseCore;

  /* [AUX] the initial weight of current 'falseCore'. */
  int64_t falseCoreInitWeight;

  /* [AUX] one BCP may falsify multiple cores, record them all here
   * and select the false core with the highest initial weight as the real
   * falseCore. */
  std::unordered_set<int> allFalseCores;

  /* Clear all the false cores related data. */
  void clearFalseCores() {
    falseCore = core_Undef;
    falseCoreInitWeight = 0;
    allFalseCores.clear();
  }

  /* Sort core lits by their weights and use minimal lits to unlock the core. */
  int64_t getFalseCoreInitialWeight(int core_id);

  vec<CRef> hardSoftClauses;

  vec<Lit> imply;

  /* [LA] The queue contains soft literals from recent conflicts for lookahead
   * search. Lits in this queue have higher priority than lits in the
   * 'orderHeapLookahead'. */
  Heap<VarOrderWeightDec> lastConflLits;

  /* The variable selecting queue for soft literals. The variabls in it are
   * sorted by their activities in 'activityLB'. */
  Heap<VarOrderWeightActivityDec> orderHeapLookahead;

  /* The activity for soft variables in 'orderHeapLookahead'. */
  vec<double> activityLB;

  /* Control the learning rate for Q-learning. */
  double stepSizeLB;

  uint64_t subconflicts;  // to control iterative calls of search()

  // The fixed failed soft literals at level 0.
  int64_t fixedCostBySearch;

  // The cost of soft literals deleted in independent sets.
  int64_t derivedCost;

  bool enqueueAssumptions(int& nextIdx, bool recheckNext);

  void lookbackResetTrail(CRef confl, Var falseVar, vec<Lit>& out_learnt,
                          int core, int64_t& minSetCost, bool resDone,
                          int64_t remainingCost = INT64_MAX,
                          bool* out_dom = nullptr);

  CRef propagateForLK();

  /* Put a literal in queue during lookahead propagation. Raise a soft conflict
   * if an unlocked soft literal is falsified. */
  bool uncheckedEnqueueForLK(Lit p, CRef from = CRef_Undef);

  bool redundantLit(Lit p);

  void insertSoftLitOrder(Var x);

  /* Pick a soft var for propagating in lookahead. */
  Var pickLookaheadVar();

  void removeLearntClauses();

  void cancelUntilUB();

  void checkSolution();
  bool checkSolution_();

  void checkSolutionLS();

  void addConflictLit(Lit p, Lit q);

  Lit createHardClausesFromLits(vec<Lit>& lits, int64_t weight);

  /* Propagate with harden. */
  CRef lPropagate();

  vec<int> softVarLocked;

  vec<int> unLockedVars_lim;

  int unLockedVarsRecord;

  vec<CRef> hardens;

  vec<int> hardens_lim;

  vec<bool> hardened;

  uint64_t fixedByHardens;

  int staticNbVars;

  void cleanClausesForNewVars(vec<CRef>& cs);

  int setCounter(CRef cr);

  int countCommunLiterals(CRef cr);

  void splitClauses(vec<CRef>& cs);

  void identifyClausesToSplit(vec<CRef>& cs);

  uint64_t nbSavedLits;

  /* Contains all literals belonging to the ith iset. */
  vec<LocalCore> localCores;

  /* The collection of all the variables in cores. */
  vec<Var> varsInCores;

  /* A literal can be locked by multiply cores, which are stored in here.
   * Eg: w(s1)=5; c1:{wlock(s1)=1, wlock(s2)=3}; c2:{wlock(s1)=2, wlock(s3)=2};
   * c3:{wlock(s1)=2, wlock(s4)=1}. Then the 'coresofVar[s1]={c1, c2, c3}'. */
  vec2<Var, vec<int>> coresOfVar;

  bool restoredLitFlag;

  // Do not search during BMO harden mode.
  bool isBMOHardenMode = false;

  int tier2_lbd_cut;

  int coreLimit;

  int coreInactiveLimit;

  int tier2Limit;

  int tier2InactiveLimit;

  uint64_t quasiSoftConflicts;

  uint64_t fixedByQuasiConfl;

  void cleanCores();

  void simpleuncheckedEnqueueForLK(Lit p, CRef from = CRef_Undef);

  CRef simplepropagateForLK();

  void desactivateSoftLits();

  void activateSoftLits();

  void getAllUIP(vec<Lit>& out_learnt, int& out_btlevel, int& out_lbd,
                 bool* out_dom = nullptr);

  bool hardenFromQuasiSoftConflict();

  void simplifyQuasiConflictClause(vec<Lit>& out_learnt, int& out_btlevel,
                                   int& out_lbd, bool* out_dom = nullptr);
  // ==================== Independent Set Start ====================
  vec<Lit> softLitsWithNonNeighbors;
  vec<Lit> softLitsWithoutNonNeighbors;
  bool getSoftLitIncompatibilities();
  bool getSoftLitIncompatibilities2();
  void getIsets(vec<Iset>& isets, vec<int>& isetids);
  bool getIsets2(vec<Iset>& isets, vec<int>& isetids);
  bool pass2end(vec<Iset>& isets, vec<int>& isetids);
  bool pass2begin(vec<Iset>& isets, vec<int>& isetids);
  bool pass2large(vec<Iset>& isets, vec<int>& isetids);
  void mapIsets(vec<Iset>& isets, vec<int>& isetids);
  bool findIndependentSets();
  // void partition();
  void partition2();
  void printSatisfiedLits(Lit p, int trailRecord);

  // ==================== Independent Set End ====================

  /********************* PB Constraint Start *************************/

  vec2<int, vec<Lit>> amos;

  vec<int> amosOfVar;

  vec<Var> dynVars;

  bool CCPBadded;

  bool GACPBadded;

  // Clauses for PB constraints.
  vec<CRef> PBC;

  void partitionAMO();

  bool findAMOs();

  // WMaxACDC (C46, steps 2 and 3, 22 Nov): findAMOs's pair lists with -acdc-encode. Each soft literal (by its
  // position in allSoftLits) keeps the positions of its partners as the gaps between them (step 3; step 2 kept
  // plain arrays) while these take no more bytes than a bitmap over all positions, and as that bitmap from
  // then on. With our clauses the lists held up to
  // 90 million entries on mpe's dense networks (1.2 GiB against WMaxCDCL's 0.26 GiB). partitionAMOSets reads
  // each set in the order of the positions, so its groups can differ from partitionAMO's only where the
  // sort of the partners meets ties. Without -acdc-encode, findAMOs and partitionAMO are WMaxCDCL's.
  // C46, step 3 (22 Nov): a sparse set is kept as the gaps between its sorted positions, one to five bytes each
  // (LEB128: x - previous - 1, 7 bits per byte), in two streams: `block`, the merge made at the literal's own
  // probe, and `tail`, the positions added since. The probes run in the order of the positions, so a set
  // receives the positions found by other probes in increasing order, and its own probe's partners at once.
  struct AmoSet {
    std::vector<uint8_t> block;   // sorted positions as gaps: the merge at the literal's own probe
    std::vector<uint8_t> tail;    // positions added since, increasing, as gaps
    std::vector<uint64_t> bits;   // a bitmap of amoWords words, once the gaps would take more bytes
    uint32_t tailLast = 0;        // the last position in tail, when tail is not empty
    uint32_t count = 0;
  };
  std::vector<uint32_t> amoNew, amoTmp, amoMerged;  // findAMOs's scratch: a probe's new partners, a decoded tail
  void amoAppend(int k, uint32_t j);
  void amoMergeProbe(int k);  // merges amoNew (unsorted) into the set at position k, at k's own probe
  void amoToBitmap(int k);
  struct AmoSetOrder {  // LitOrderPartitionInverse on the sets: the larger set first, then the larger weight
    const vec<int64_t>& weights;
    const std::vector<AmoSet>& sets;
    const vec<int>& pos;
    uint32_t size(Lit x) const { return sets[pos[var(x)]].count; }
    bool operator()(Lit x, Lit y) const {
      return size(x) > size(y) ||
             (size(x) == size(y) && weights[var(x)] > weights[var(y)]);
    }
    AmoSetOrder(const vec<int64_t>& w, const std::vector<AmoSet>& s, const vec<int>& p)
        : weights(w), sets(s), pos(p) {}
  };
  std::vector<AmoSet> amoSets;
  vec<int> amoPos;      // the position in allSoftLits of each soft literal's variable, -1 for the others
  size_t amoWords = 0;  // the words of a bitmap: ceil(nSoftLits / 64)
  uint64_t amoBitmaps = 0;
  template <class F>
  void amoForEach(int k, F f) const;
  void partitionAMOSets();

  Var newAuxiVar(bool sign = false);

  bool dynVar(Var v);

  void collectDynVars();

  void addPBConstraints();

  void addPBConstraintMDD(vec2<int, vec<int64_t>>& Q, vec2<int, vec<Lit>>& X,
                          int k);

  Lit addPBConstraintMDD(MDD* mdd, vec2<int, vec<Lit>>& X, vec<Lit>& asserted,
                         bool trueNode);

  void addPBConstraintGPW(vec2<int, vec<int64_t>>& Q, vec2<int, vec<Lit>>& X,
                          int64_t K);

  void addPBConstraintMTO(vec2<int, vec<int64_t>>& coefs,
                          vec2<int, vec<Lit>>& activeSoftLits, int64_t k);

  void nLevelsMTO(vec2<int, vec<int64_t>>& q, vec2<int, vec<Lit>>& x,
                  int lIndex, int m, vec<Lit>& result);

  inline Lit mtoCreate(Lit& p);

  inline bool nthBit(int64_t x, int n);

  inline void addPBClause(vec<Lit>& v);

  Var newAuxiVarForPB();

  /******************** PB Constraint End ****************************/

  /********************* Core and Lock Start *************************/

  /* Keep the cores found by lookahead, will be cleared when decision level
   * decrease. If decision level increase, cores will be reused. */
  vec<int> activeCores;

  /* If some cores form a new bigger core, these simple cores will be delted.
   * This data structure record the deleted core's id for recycle which can
   * avoid memory fragements.
   */
  vec<int> freeCores;

  /* Just like 'lastassumed', keep the core's id found by last lookahead. This
   * cores will be propagated first. */
  vec<int> lastCores;

  int totalNbConflsL;

  int savedNbConflsL;

  int totalNbConflsFailL;

  int savedNbConflsFailL;

  bool coreConflictIn0;

  /* [AUX] record the propagated (as decision) soft literals to form the new
   * core. Used to calculate the weight of the new core. eg5: s6, s1, s4 in the
   * binary tree. */
  vec<Lit> keyAssignment;

  vec<assistantWeight> keyAssignmentWeight;

  /* [AUX] keep propagated soft literals in analysis. The difference between
   * keyassignment is that newcoreLits contains unlocked soft literals.*/
  vec<coreLit> newcoreLits;

  vec<Lit> newcoreReason;

  vec<int> assignedVars;

  int64_t setInitialWeight();

  /* Calculate the core weight, locked weights, and free weight for each literal
   * in the new core. */
  void setLitWeightBeforeCancelAssignment(int coreid);

  void updateCoreAfterAssignment(int coreid);

  void updateCoresAfterAssignment();

  int pickCoreIdx();

  void resetCoresData();

  /* Recover the locked cores in 'affectedCores' when finding a conflict or
   * lookahead is finished.
   * Post-condition: for each core in 'affectedCores', the 'falsifiedWeight' and
   * 'unlockedIndex' will be reset. all the unlocked veriables will be resume
   * locked. 'affectedCores' and 'unlockedVars' will be cleared.
   */
  void recoverAffectedCoresAfterLookahead(int skipCoreId);

  /* Copy the reason literals from 'newcoreReason' and the 'reasons' of subcores
   * to the new created core. */
  void setNewcoreReason(int coreid);

  void cleanSubcores();

  void setCoreMultilock(int coreIdx);

  /********************* Core and Lock End ***************************/

  /********************* Lookahead Start *****************************/

  struct Qscore {
    double yes;
    double no;
    Qscore(double yes_, double no_) : yes(yes_), no(no_) {}
  };

  /* For different number of false soft lits in current assignment, record the
   * success and nosuccess rate of lookahead. */
  vec<Qscore> Qscores;

  /* The number of skipped lookahead by Qlearning or lb heuristic. */
  int skipLA;

  /* The number of skipped lookahead by Qlearning. */
  int skipLAbyprba;

  uint64_t LOOKAHEAD;         // The total number of lookahead.
  uint64_t nbLKsuccess;       // The number of successful lookahead.
  uint64_t savedLOOKAHEAD;    // Save 'LOOKAHEAD' for last search.
  uint64_t savednbLKsuccess;  // Save 'nbLKsuccess' for last search.

  bool redoLookahead;
  int REDO_LOOKAHEAD;

  /* Firstly, do lookahead without core unlock. If failed, then do lookahead
   * with core unlock. */
  void todoLookahead();

  /* Do lookahead with reinforcement learning.
   * Return True iff lookahead was done and some propagation was done or LB was
   * computed. */
  bool lookaheadQscore();

  /* Do basic lookahead. */
  void moreLookahead();

  void setCore(int core, int64_t coreCost);

  void resetConflicts();

  void resetConflicts_();

  /* If a soft literal in core is falsified during lookahead propagation, the
   * 'falsifiedWeight' in core will be affected. These cores will be recorded
   * here for recover core's state after can lookahead. */
  vec<int> affectedCores;

  /* Keep all the unlocked literals. */
  vec<int> unlockedVars;

  /* For each unlocked var, record the core to unlock it. eg: literal s1 is in
   * cores {c1, c2, c3}. If s1 unlocked by c1, then unlockCoreOfVar[s1] = c1. */
  vec<int> unlockCoreOfVar;

  /* [AUX] helper to create a new complex core, eg:c1 = {x1, x2, x3}, propagate
   * x4 -> Falsify(x2) -> unlock(c1) -> push c1 into subCores.
   * cores in 'affectedCores' and relate to current conflict will be put here
   * during conflict analyze.
   */
  vec<int> subCores;

  /* The flag mark we need to do the lookahead with core unlocking mechanism. */
  bool TodoSecondLookahead;

  /* The CPU time (in seconds) consumed by the 'lookaheadMultilocks'. */
  double SECOND_LOOKAHEAD_TIME;

  /* Statistic the number of lookahead with unlock mechanism. */
  uint64_t LOOKAHEAD_MULTILOCKS;

  /* Statistic the number of successful lookahead with unlock mechanism. */
  uint64_t LOOKAHEAD_MULTILOCKS_SUCCS;

  uint64_t LOOKAHEAD_MULTILOCKS_MULTICORES;

  /* Statistic the number of skipped lookahead with unlock mechanism. */
  uint64_t LOOKAHEAD_MULTILOCKS_SKIP;

  /* Return the locked weight of a var by a core.
   * [TODO][OPT]: use a hashMap to store coreLits, this can avoid O(n) search
   * complexity.
   */
  inline int64_t getCorelitWeight(int coreid, Var v) {
    for (int i = 0; i < localCores[coreid].coreLits.size(); i++)
      if (var(localCores[coreid].coreLits[i].lit) == v)
        return localCores[coreid].coreLits[i].weight;
    return -1;
  }

  inline int64_t getCoreWeight(int coreid) { return localCores[coreid].weight; }

  /* Return true if the core is unlocked. */
  inline bool unlockedCore(int coreid) {
    return localCores[coreid].falsifiedWeight >= localCores[coreid].weight;
  }

  /* Return true if a soft variable is unlocked (have available weights). */
  inline bool nonLockedVar(Var v) { return isSoftLits(v) && weights[v] > 0; }

  /* Return true if a soft variable is unlocked (have available weights). */
  inline bool nonLockedLit(Lit l) { return nonLockedVar(var(l)); }

  /* Return true if a locked soft variable is unlocked by any core.*/
  inline bool unlockedVar(Var v) {
    for (int i = 0; i < coresOfVar[v].size(); i++) {
      if (unlockedCore(coresOfVar[v][i])) {
        return true;
      }
    }
    return false;
  }

  /* Check if a clause is in hardens vector. */
  bool conflInHardens(CRef confl);

  /* Collect the unassigned literals in cores for lookahead propagation. */
  vec<Lit> litsTobeAssigned;

  /* Collect the cores id that have unassigned literals. */
  vec<int> coresTobeAssigned;

  void analyzeInAssignCoreLits(vec<Lit>& out_learnt, int coreid,
                               bool* out_dom = nullptr);
  void conflictInAssignCoreLits(int i, CRef& confl);
  bool assignmentsInAssignCoreLits();
  bool assignCoreLits(CRef& confl);
  void collectCoreLitsTobeAssigned(int coreid);

  /* Put an assumption into propagation trail, update the lock of local core if
   * the assumption is a falsfied soft literal.
   * @param p: the assumed literal.
   * @param from: the reason of the assumption. If 'p' is a decision, then
   * 'from' is 'Undef'.
   */
  bool uncheckedEnqueueForLKMultilocks(Lit p, CRef from = CRef_Undef);

  CRef propagateForLKMultilocks();
  bool enqueueAssumptionsMultilocks(vec<Lit>& allAssumed);
  Var pickSecondLookaheadVar();

  /* [LA_UnLock] count the number of falsified literals in the core to unlock v.
   * @param Var(v) the unlocked variable.
   * @param int(falseVar) the conflict variable to exclude.
   * @return (int) the number of falsified literals that caused core unlock.
   */
  int seeUnlockLits(Var v, int falseVar, bool* out_dom = nullptr);

  int analyzeWithClauseBin();
  int analyzeWithClause(CRef confl, vec<Lit>& out_learnt, int start,
                        bool* out_dom = nullptr);
  void analyzeWithConfl(CRef confl, int& pathC, vec<Lit>& out_learnt,
                        bool* out_dom = nullptr);
  void analyzeWithFalsevar(int& pathC, vec<Lit>& out_learnt,
                           bool* out_dom = nullptr);
  void analyzeWithFalsecore(int& pathC, vec<Lit>& out_learnt,
                            bool* out_dom = nullptr);
  void lookbackResetTrailMultilocks(CRef confl, vec<Lit>& out_learnt,
                                    bool resDone, int64_t remainingCost,
                                    bool* out_dom = nullptr);

  void printAroundSecondLookahead(bool before);

  /* Print the summary statistics before the program stopping. */
  void printSummaryStat();
  bool todoSecondLookahead();

  /* The lookahead with core unlocking mechanism. */
  void lookaheadMultilocks();

  /* Convert a literal to string for debug printting. */
  const char* lit2str(Lit lit);

  /* Print a local core object. */
  void printCore(int core_id, const char* msg = nullptr);

  /* Print a clause object. */
  void printClause(CRef clause_id, const char* msg = nullptr);
  /********************* Lookahead End *******************************/

  inline int lchild(int i);
  inline int rchild(int i);
  inline int parent(int i);
  void addQuadraticMerge(const vec<Lit>& x1, const vec<Lit>& x2, vec<Lit>& y);
  void addTotalizer(const vec<Lit>& x, vec<Lit>& y);
  vec<CRef> isetClauses;

  double avgAct(vec<CRef>& cs, int& nb0);

  inline void declareSoftLit(Lit p, bool unit = false, int64_t weight = 1);
  inline void removeSoftLit(Lit p);

  /************************ Harden Start *****************************/

  unsigned int nbHardens;
  Heap<VarOrderWeightDec> hardenHeap;

  bool harden();
  Var pickHardenVar();
  void analyzeQuasiSoftConflict(vec<Lit>& out_learnt, int& out_btlevel,
                                int& out_lbd, bool* out_dom = nullptr);

  /************************* Harden End ******************************/

  void reduceClause(CRef cr, int pathC, bool domRes = false);

  void simplereduceClause(CRef cr, int pathC, bool domRes = false);

  bool fixByLookahead(vec<Lit>& out_learnt, bool dom = false);

  void simplelookback(CRef confl, Var falseVar, vec<Lit>& lits,
                      vec<Lit>& out_learnt);

  void updateClauseUse(CRef confl, bool always = false);

  Lit simplePickBranchLit();

  bool failedLiteralDetection();

  int nbFlyReduced;

  int pureSoftConfl;

  uint64_t nbFixedByLH;

  /* The number of conflicts generated by lookahead. */
  uint64_t la_conflicts;

  /* The number of soft conflicts generated by lookahead. */
  uint64_t la_softConflicts;

  /* The current conflict clause returned by lookahead. */
  CRef LHconfl;

  Lit binConfl[2];

  vec<Var> testedVars;

  vec<char> involved;

  /********************* Subsumption Start ***************************/

  vec<CRef> subsumptionQueue;

  inline Lit subsume(const Clause& c, const Clause& d);

  bool subsumeClauses(CRef cr, int& subsumed, int& deleted_literals);

  bool backwardSubsume();

  bool backwardSubsumeAndEliminateEqLits();

  /********************* Subsumption End *****************************/

  /********************* Temporaries: ********************************/

  CRef bwdsub_tmpunit;  // A temporary unit clause used in backward subsumption.

  vec<int> nbActiveVars;

  vec<Lit> impliedLits;

  struct ClauseDeleted {
    const ClauseAllocator& ca;
    explicit ClauseDeleted(const ClauseAllocator& _ca) : ca(_ca) {}
    bool operator()(const CRef& cr) const { return ca[cr].mark() == 1; }
  };

  void removeClauseFromOccur(CRef dr, bool strict = false);

  void collectClauses(vec<CRef>& clauseSet, int learntType = CORE);

  bool simpleStrengthenClause(CRef cr, Lit l);

  void cancelUntilTrailRecord1(int hardEnd = -1);

  /********************* SAT TIME START ******************************/

  vec2<Var, vec<Var>> neibors;
  vec2<Lit, vec<CRefLS>> inClauses;
  vec<int> score;
  vec<double> Vsoft;
  vec<int> tmp_score;
  vec<int> flip_time;
  vec<int> tabu_sattime;
  vec<int> arm_n_picks;
  vec<CRef> unSAT;
  vec<Var> unsatSV;
  vec<int> unsatSVidx;
  vec<bool> assignsLS;
  vec<Var> decrVars;
  vec<Var> freeedVars;
  vec<Var> freeedBetterVars;
  int SEED;
  int SEED_FLAG;
  int NOISE;
  int LNOISE;
  int lastAdaptFlip;
  int lastBest;
  int AdaptLength;
  int savedTrailForSattime;
  vec<ClauseLS> clausesLS;
  int maxSattimeTime;
  int nbSattime;
  int maxNbSattime;

  int mark_redundant_clause(int cIndex, vec<int>& involved);
  void attachClauseForSattime(CRef cr);
  void attachClausesForSattime(vec<CRef>& clauses, bool skipDom = false);
  bool satisfiedAtLevel0(CRef cr);
  void clause_value();
  void getNeibors(int v);
  void getNeibors();
  int getVarScore(int v);
  int64_t softScore(int v);
  void updateDelayedReward(vec<Var>& lastArms, int64_t lastLocal,
                           int64_t currentLocal);
  int random_integer(int max);
  void modify_seed();
  void initialize();
  int diversifyForUneven(CRefLS cr, int best_v);
  int my_get_var_to_flip_in_clause(CRefLS cr);
  int my_choose_var_by_random_walk();
  void cleanDecVars(vec<Var>& vs);
  Var cleanDecVarsAndReturnBest(vec<Var>& vs);
  int choose_best_decreasing_var(vec<Var>& vs);
  int choose_decVar();
  void initNoise();
  void adaptNoveltyNoise(int flip);
  void my_satisfy_clauses(Var v, vec<CRefLS>& cs);
  void my_unsatisfy_clauses(Var v, vec<CRefLS>& cs);
  void check_implied_clauses(Var v);
  void clearInClausesLists();
  Var choose_arm(int Nsolutions);
  bool sattime(int maxsteps = 100000000, bool* improved = nullptr);

  /********************* SAT TIME END ********************************/

  bool betterThan(Var v0, Var v1);
  bool litSatisfiedLS(Lit l);
  void purgeLearnts(vec<CRef>& learnts);

  int64_t cost;

  vec<CRef> resolvents;

  void cancelUntilTrailRecord2(Lit p, int& nbeq, int& nbSoftEq, int hardEnd = -1);

  int nbEqUse;
  bool eliminateEqLit(CRef cr, Var v, Var targetV);
  bool eliminateEqLits_(int& debut, bool PBCremoved);
  bool eliminateEqLits();
  bool cleanClause(CRef cr);
  vec<CRef> shortens;

  /* The cost of the global optimal solution. */
  int64_t optimal;

  /********************* UB/LB Start *********************************/

  /* The initial upper bound from user. */
  int64_t initUB = INT64_MAX;

  /* The initial lower bound from user. */
  int64_t initLB = 0;

  /* The infeasible upper bound used to derive a lower bound.
   * Records proven infeasible costs (e.g., when a soft literal is violated at
   * level 0). Used to tighten the lower bound 'inf' during search. */
  int64_t infeasibleUB;

  /* The target value baseline for the search problem, initialized to totalCost
   * (sum of all soft clause weights). */
  int64_t objForSearch;

  // The cost of soft clauses from the original problem.
  int64_t solutionCost;

  /* Upper bound of the sum of false soft literals for current search. */
  int64_t UB;

  bool WithNewUB;

  /* Indicates whether a feasible solution is found. */
  bool feasible;

  // Control the phase of lookahead search. False: normal phase; True: restricted phase.
  bool lk_switch_phase_ = false;

  /********************** UB/LB End **********************************/

  /********************* SoftLits Start ******************************/

  /* The soft literals related to the at-most-k constraints. */
  vec<Lit> softLitsPBorder;

  /* The list of all literals, 'Lit_Undef' means non-soft literals or deleted
   * soft literals by preprocessing. */
  vec<Lit> softLits;

  /* Soft literals represent for unit soft clauses. */
  vec<Lit> unitSoftLits;

  /* Soft literals represent for non-unit soft clauses. */
  vec<Lit> nonUnitSoftLits;

  /* The list of active soft literals after preprocessing. */
  vec<Lit> allSoftLits;

  /* The number of soft literals after trim. */
  int nSoftLits;

  /* The minimum weight in 'weights' vector. */
  int64_t minWeight;

  /* The original weights for each soft variable. */
  vec<int64_t> weightsBckp;

  /* The current free (nonlocked) weights for each soft variable. */
  vec<int64_t> weights;

  /* The total weights of all failed soft literals by current assignment. */
  int64_t countedWeight;

  /* Record the total weights of all failed soft literals for recovery. */
  int64_t countedWeightRecord;

  /* The total weights of all satisfied soft literals by current assignment. */
  int64_t satisfiedWeight;

  /* Record the initial value of the 'satisfiedWeight' for preprocessing. */
  int64_t initSatisfiedWeight;

  /* Record the total weights of all satisfied soft literals for recovery. */
  int64_t satisfiedWeightRecord;

  /* The total weights of all soft literals. */
  int64_t totalCost;

  /* The total weights of all the soft literals that are fixed to 'False'. */
  int64_t fixedCost;

  /* The total weights of all the soft literals that are fixed to 'True'. */
  int64_t satCost;

  /* The weight of hard clause, equals to 'totalCost' + 1. */
  int64_t hardWeight;

  /* Begin: some statistics about core.  */
  uint64_t numCoresHardConflict = 0;

  uint64_t numCoresFalseVar = 0;

  uint64_t numCoresFalseCore = 0;

  StatisticAverage avgCoreWeight;

  StatisticAverage avgCoreSize;

  /* End: some statistics about core.  */

  /**************************** SoftLits End *************************/

  /********************* Init And Recover Start **********************/

  /* The dumped original clauses before solving. */
  vec<Lit> savedClauseLits;

  /* The soft literals for the at-most-k constraints before solving. */
  vec<Lit> savedSoftLitsPBorder;

  /* All the soft literals before solving. */
  vec<Lit> savedAllSoftLits;

  /* The equivalent literals before solving. */
  vec<Lit> savedEquivLits;

  /* The soft literal weights before solving. */
  vec<int64_t> savedWeights;

  /* The decision variables before solving. */
  vec<char> savedDecision;

  int initNbEliminatedVars;
  int initNbElimclauses;

  int initNbEquivLits;
  int initFeasibleNbEq;
  int initPrevEquivLitsNb;
  int initNbSoftEq;
  int initPrevNbSoftEq;

  vec2<Lit, vec<Lit>> conflictLits;

  // The cost of soft literals deleted by the eliminateEqLits procedure.
  int64_t derivedEmptyWeight;

  /********************* Init: *********************/

  void trimSoftLiterals(bool first);
  void trimSoftLiterals2();
  void saveClausesAndSoftLits();
  bool doPreprocessingInInitialization();
  bool doEliminationInInitialization();
  void initStatus();
  void initLookaheadAndCores();
  bool initialization();

  /********************* Recover: *********************/

  void recoverClausesAndSoftLits();
  void recoverEliminatedVariables();
  void recoverEquivlentLits();
  void resetTrailRecordBeginning(int beginning);
  void cancelUntilBeginning(int begnning);

  void updateInfAndSup(int64_t& inf, int64_t& sup);

  /********************* Init And Recover End *********************/

  /********************* Equiv Lits Start *************************/

  vec<Lit> equivLits;
  vec<Lit> rpr;

  int feasibleNbEq;
  int prevEquivLitsNb;
  int nbSoftEq;
  int prevNbSoftEq;

  Lit getRpr(Lit p);
  bool extendEquivLitValue(int debut, bool all);

  /********************* Equiv Lits End ***************************/

  /********************* Inprocessing Elimination Start ***********/

  uint64_t sbsmTtlg, sbsmAbsFail, allsbsm, smeq, s_ticks, ticks, lk_ticks,
      lk_ticks_unlock;
  vec<Var> touchedVars;
  vec<bool> touched;
  vec<int> litTrail;
  int nbUnitResolv = 0, nbUnitViviResolv = 0, shortened = 0, nbSimplifing = 0,
      nbRemovedLits = 0, nbAllResolvs = 0;
  int nbLearntResolvs = 0, nb1stClauseSimpL = 0, nbSavedResolvL = 0, sbsmRslv,
      delLitRslv;
  int nbRemovedClausesByElim = 0, nbSavedResolv = 0, nb1stClauseSimp = 0;
  int clause_limit;
  int grow;
  int nbOriClsLits;

  /* Record the trail size after preprocessing. */
  int initTrail;
  int previousTrail;

  uint64_t saved_s_up = 0;

  struct ElimLt {
    const vec<double>& activity;
    explicit ElimLt(const vec<double>& act) : activity(act) {}
    bool operator()(Var x, Var y) const { return activity[x] < activity[y]; }
  };

  vec<double> curr_activity;
  Heap<ElimLt> elim_heap;

  // Store the variables that are eliminated by subsumption.
  vec<Var> eliminatedVars;

  // Indicates whether a variable is eliminated.
  vec<bool> eliminated;

  // Store the variables that are eliminated by resolution.
  // c1: {v1, v2, v3}, c2: {v1, v4}
  //     -> elimclauses: {v1, v2, v3, len(c1)=3, v1, v4, len(c2)=2}
  vec<uint32_t> elimclauses;
  vec<int> n_occ;
  OccLists<Var, vec<CRef>, ClauseDeleted> occurIn;
  OccLists<Var, vec<CRef>, ClauseDeleted> occurInLocal;

  uint64_t totalTicks() const {
    return s_ticks + ticks + lk_ticks + lk_ticks_unlock;
  }
  bool isSubsumed(vec<Lit>& resolvent, bool learnt = false);
  void gatherTouchedClauses();
  bool myAddClause_(vec<Lit>& ps, CRef& cr, int lbd = 0);
  bool addClauseByResolution(vec<Lit>& ps, int lbd = 0);
  static void mkElimClause(vec<uint32_t>& elimclauses, Lit x);
  static void mkElimClause(vec<uint32_t>& elimclauses, Var v, Clause& c);
  void extendModel();

  void removeClauseForElim(CRef cr);
  bool merge(const Clause& _ps, const Clause& _qs, Var v, int& size);
  bool merge(const Clause& _ps, const Clause& _qs, Var v, vec<Lit>& out_clause);
  bool cleanClauseAnyWhere(CRef cr);
  void cancelUntilRecord(int record);
  void simpleAnalyzeForElim(CRef confl, vec<Lit>& out_learnt, bool True_confl);
  bool propagateClauseAndAnalyze0(CRef cr, Var v, vec<Lit>& propagatedLits);
  bool propagateClauseAndAnalyze1(CRef cr, Var v, vec<Lit>& propagatedLits,
                                  bool& ttlg);
  bool crossResolvents(vec<CRef>& pos, vec<CRef>& neg, Var v);
  bool crossResolventsL(vec<CRef>& posL, vec<CRef>& negL, Var v);
  void checkOccV(Var v);
  bool eliminateVar(Var v, int& savedTrailSize);
  bool eliminate_();
  void collectOriginalClauses(vec<CRef>& clauseSet);
  void buildElimHeap();
  void collectLocalClauses(vec<CRef>& clauseSet);
  bool eliminate(bool checkOcc = true);
  bool isSubsumed(CRef dr);
  void simplifyLearnt(Clause& c);
  bool simplifyResolvents();
  void checkGarbageForElimVars();
  bool simplesubsumeClauses(CRef cr, int& subsumed, int& deleted_literals);
  bool simplebackwardSubsume_(int& savedTrailSize, bool verbose = true);

  bool isEliminated(Var v);
  void updateElimHeap(Var v);
  Lit simplesubsume(const Clause& c, const Clause& d);

  void purgeClauses(vec<CRef>& cs);
  void simpleAnalyze(CRef confl, vec<Lit>& out_learnt, bool True_confl,
                     bool flysbsmrslv = true, bool* out_dom = nullptr);

  /********************* Inprocessing Elimination End *********************/

  /* Keep the soft literals from the cores detected by last lookahead.
   * The literals here will be propagated in the next lookahead.
   */
  vec<Lit> lastAssumed, failedLits;

  /* For checking errors in debug mode: */

  // Keep the loaded optimal solution for error checking.
  vec<int> checkErrorsOptimalSol;

  // The objective value of the loaded optimal solution.
  int64_t checkErrorsOptimalObj = INT64_MIN;

  bool checkHardenheapOrder(int i);
  bool checkClauses(vec<CRef>& cs);

  // Check clauses and cores against "checkErrorsSol".
  bool checkErrorsPropagateValue(vec<CRef>& cs);

  // Load a solution from "solFile" to "checkErrorsSol".
  bool checkErrorsLoadSolution(char const* solFile);

  // Verify if a given core is valid against "checkErrorsSol".
  bool checkErrorsVerifyCore(const LocalCore& core);

  // Verify if a clause is valid against "checkErrorsSol".
  bool checkErrorsVerifyClause(CRef cr);
  void getUIPs(CRef confl, Lit testedLit, vec<Lit>& uips);

  /********** Logs output **********/
  void printObjectiveValue();
  void printLowerBound();

  /* Print the statistics of the search process for a specific UB.
   * @param succ: whether the search is successful or not.
   */
  void printSearchStatistics(bool succ);
};

/********************* Inprocessing Elimination Start *********************/

inline bool Solver::isEliminated(Var v) { return eliminated[v]; }

inline void Solver::updateElimHeap(Var v) {
  if (elim_heap.inHeap(v)) elim_heap.update(v);
}

inline Lit Solver::simplesubsume(const Clause& c, const Clause& d) {
  allsbsm++;
  if ((c.size() > d.size()) || ((c.abstraction() & ~d.abstraction()) != 0))
    return lit_Error;
  Lit ret = lit_Undef;
  counter++;
  for (int i = 0; i < d.size(); i++) seen2[toInt(d[i])] = counter;

  for (int i = 0; i < c.size(); i++) {
    if (seen2[toInt(~c[i])] == counter) {
      if (ret == lit_Undef)
        ret = c[i];
      else {
        sbsmTtlg++;
        return lit_Error;
      }
    } else if (seen2[toInt(c[i])] != counter) {
      sbsmAbsFail++;
      return lit_Error;
    }
  }
  return ret;
}

/********************* Inprocessing Elimination End *********************/

/********************* Implementation of inline methods: ****************/

inline int Solver::lchild(int i) { return 2 * i + 1; }

inline int Solver::rchild(int i) { return 2 * i + 2; }

inline int Solver::parent(int i) { return (i - 1) / 2; }

inline bool Solver::nthBit(int64_t x, int n) { return (x >> n) & 1; }

inline Lit Solver::mtoCreate(Lit& p) {
  if (p == lit_Undef) p = mkLit(newAuxiVarForPB());
  return p;
}

// For binary clauses, we don't rearrange literals in propagate(), so check and
// make sure the first is an implied lit.
inline void Solver::fixBinClauseOrder(Clause& c) {
  if (c.size() == 2 && value(c[0]) == l_False) {
    assert(value(c[1]) == l_True);
    Lit tmp = c[0];
    c[0] = c[1], c[1] = tmp;
  }
}

inline void Solver::getClauseLits(Clause& c, vec<Lit>& v) {
  v.clear();
  v.growTo(c.size());
  for (int i = 0; i < c.size(); i++) v[i] = c[i];
}

inline void Solver::addPBClause(vec<Lit>& v) {
  assert(v.size() > 1);
  CRef cr = ca.alloc(v, true);
  PBC.push(cr);
  attachClause(cr);
  ca[cr].mark(CORE);
}

inline bool Solver::dynVar(Var v) { return v >= staticNbVars; }

inline bool Solver::isSoftLits(Var v) {
  if (softLits[v] == lit_Undef)
    return false;
  else
    return true;
}

inline bool Solver::isSoftLits(Lit p) { return softLits[var(p)] == p; }

inline void Solver::declareSoftLit(Lit p, bool unit, int64_t weight) {
  Var v = var(p);
  if (unit)
    unitSoftLits.push(p);
  else
    nonUnitSoftLits.push(p);
  ++nSoftLits;
  assert(toInt(p) >= 0);
  softLits[v] = p;
  activityLB[v] = 0;
  weights[v] = weight;
  orderHeapLookahead.insert(var(p));
}

inline void Solver::removeSoftLit(Lit p) {
  softLits[var(p)] = lit_Undef;
  --nSoftLits;
  weights[var(p)] = 0;
  weightsBckp[var(p)] = 0;
  hardened[var(p)] = false;
}

inline CRef Solver::reason(Var x) const { return vardata[x].reason; }
inline int Solver::level(Var x) const { return vardata[x].level; }
inline int Solver::trailIndex(Var x) const { return vardata[x].index; }

inline void Solver::insertVarOrder(Var x) {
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

    for (int i = 0; i < PBC.size(); i++) ca[PBC[i]].activity() *= 1e-20;

    for (int i = 0; i < isetClauses.size(); i++)
      ca[isetClauses[i]].activity() *= 1e-20;

    cla_inc *= 1e-20;
  }
}

inline void Solver::checkGarbage(void) {
  if (toGarbageCollect()) garbageCollect();
}

// NOTE: enqueue does not set the ok flag! (only public methods do)
inline bool Solver::enqueue(Lit p, CRef from) {
  return value(p) != l_Undef ? value(p) != l_False
                             : (uncheckedEnqueue(p, from), true);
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
inline void Solver::newDecisionLevel() {
  trail_lim.push(trail.size());
  falseLits_lim.push(falseLits.size());
  countedWeight_lim.push(countedWeight);
  satisfiedWeight_lim.push(satisfiedWeight);
  hardens_lim.push(hardens.size());
}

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
  if (b && !decision[v]) {
    dec_vars++;  // Set decision variable.
  } else if (!b && decision[v]) {
    dec_vars--;  // Unset decision variable.
  }

  decision[v] = b;
  if (b) {
    if (!order_heap_CHB.inHeap(v)) {
      order_heap_CHB.insert(v);
    }
    if (!order_heap_VSIDS.inHeap(v)) {
      order_heap_VSIDS.insert(v);
    }
  }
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

}  // namespace Minisat

#endif
