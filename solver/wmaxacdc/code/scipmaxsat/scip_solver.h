#ifndef SCIP_SOLVER_H
#define SCIP_SOLVER_H

#include <scip/scip.h>
#include <scip/scipdefplugins.h>

#include <unordered_map>
#include <vector>

#include "core/SolverTypes.h"
#include "mtl/Vec.h"

namespace Minisat {

#define TURN_OFF_SCIP_MESSAGES

/* Some configurations for ScipSolver. */
constexpr int kMaxScipVarsLimit = 100000;
constexpr int kMaxScipConssLimit = 200000;
constexpr double kSCIPGapThreshold = 1e-4;

/* The solution returned by the SCIP solver. */
struct ScipSolution {
  enum class Status { UNKNOWN, NO_SOLUTION, INFEASIBLE, FEASIBLE, OPTIMAL };

  ScipSolution()
      : status(Status::UNKNOWN), best_obj_cost(0), dual_bound(0), model() {}
  ScipSolution(const ScipSolution& other) {
    status = other.status;
    best_obj_cost = other.best_obj_cost;
    dual_bound = other.dual_bound;
    other.model.copyTo(model);
  }

  ScipSolution(ScipSolution&& other) noexcept
      : status(other.status),
        best_obj_cost(other.best_obj_cost),
        dual_bound(other.dual_bound) {
    other.model.moveTo(model);
  }

  ScipSolution& operator=(const ScipSolution& other) {
    if (this != &other) {
      status = other.status;
      best_obj_cost = other.best_obj_cost;
      dual_bound = other.dual_bound;
      other.model.copyTo(model);
    }
    return *this;
  }

  ScipSolution& operator=(ScipSolution&& other) noexcept {
    if (this != &other) {
      status = other.status;
      best_obj_cost = other.best_obj_cost;
      dual_bound = other.dual_bound;
      other.model.moveTo(model);
    }
    return *this;
  }

  Status status;

  /** @brief the cost of the best solution. */
  int64_t best_obj_cost = INT64_MAX;

  /** @brief the dual bound of the solution. */
  int64_t dual_bound = 0;

  /** @brief the model of the best solution. */
  vec<lbool> model;
};

/**@class ScipSolver
 * @brief solver class for the maxsat problem using SCIP.
 */
class ScipSolver {
 public:
  /** @brief constructs the ILP model for the maxsat problem
   *
   * the constructor builds a ILP model in scip for the maxsat problem
   * @param[string] the wcnf instance file name
   */
  ScipSolver(int timelimit = INT32_MAX, int memorylimit = INT32_MAX,
             int log_level = 1)
      : scip_(nullptr),
        timelimit_(timelimit),
        memorylimit_(memorylimit),
        log_level_(log_level) {}

  /** @brief destructor this is the place to release the SCIP_VAR
   * and SCIP_CONS pointers and to free the SCIP pointer afterwards.
   */
  ~ScipSolver() { clear(); }

  /* Initializes the SCIP solver, add variables and constraints.
   * @param clause_lits: the dummped literals of the clauses, with lit_Undef as
   * separator between clauses.
   * @param vars: all the decision variables, l_Undef is not included, l_False
   * or l_True represents the sign if it is a soft literal.
   * @param weights: the weights for all the variables, for non-soft variables,
   * the weight is 0.
   * @param UB: the upper bound for the maxsat problem.
   * @throws std::runtime_error if variable identifiers are invalid or
   * constraints cannot be created.
   */
  void initialize(const vec<Lit>& clause_lits, const vec<lbool>& vars,
                  const vec<int64_t>& weights, int64_t UB=INT64_MAX);

  /* Solves the maxsat problem using SCIPsolve.
   * @return ScipSolution: the solution returned by the SCIP solver,
   * including the status, the best objective value, the dual bound and the
   * model.
   * @throws std::runtime_error if solver is not initialized or solution
   * extraction fails.
   */
  ScipSolution solve();  ///< solves the maxsat problem using SCIPsolve

  /* Solves the maxsat problem with gap monitor
   * @param check_interval: the interval in seconds to check the gap.
   * @return ScipSolution: the solution returned by the SCIP solver,
   * including the status, the best objective value, the dual bound and the
   * model.
   * @throws std::runtime_error if solver is not initialized or solution
   * extraction fails.
   */
  ScipSolution solveWithGapMonitor(int check_interval = 10);

 protected:
  void presolve();  ///< presolves the maxsat problem

  /* Returns the solving status and the solution of the maxsat problem.
   * Note that the solution is only valid after calling solve() or
   * solveWithGapMonitor().
   */
  ScipSolution getSolution();

  void clear();  ///< clear the data in the solver for the next solving task.

 private:
  /** @brief pointer to scip structure
   *
   *  SCIP organizes all the problem informations by itself, we can access them
   * by the SCIP * pointer
   */
  SCIP* scip_;

  /** @brief the number of variables from WMaxCDCL solver.
   *
   * This include both soft and hard variables, even some non-free variables
   * that are fixed to true or false by WMaxCDCL preprocessing.
   */
  int vars_num_;

  int64_t obj_offset_;

  /** @brief map from WMaxCDCL variables to SCIP variables. */
  std::unordered_map<Var, SCIP_VAR*> vars_map_;

  /** @brief constraints for clauses. */
  std::vector<SCIP_CONS*> constraints_;

  /** @brief configurations. */
  int timelimit_;
  int memorylimit_;
  int log_level_;
};

}  // namespace Minisat
#endif
