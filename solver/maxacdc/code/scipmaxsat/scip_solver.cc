#include "scipmaxsat/scip_solver.h"

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>

#include "core/SolverTypes.h"
#include "scip/pub_message.h"
#include "scipmaxsat/scip_exception.h"
#include "utils/Logger.h"
#include "utils/System.h"

using namespace std;
using namespace Minisat;

inline bool areDoublesEqual(double a, double b, double tolerance = 1e-9) {
  return std::abs(a - b) < tolerance;
}

void ScipSolver::initialize(const vec<Lit>& clause_lits, const vec<char>& vars,
                            int64_t UB) {
  Log(log_level_, Log::Info)
      << "c Initializing SCIP... (version:" << SCIPversion() << ")" << endl;

  if (scip_ != nullptr) {
    clear();
  }

  // initialize scip
  SCIP_CALL_EXC(SCIPcreate(&scip_));

#ifdef TURN_OFF_SCIP_MESSAGE
  // Disable SCIP output.
  SCIP_CALL_EXC(SCIPsetMessagehdlr(scip_, NULL));
#endif

  // set time limit
  if (timelimit_ > 0 && timelimit_ < INT32_MAX) {
    Log(log_level_, Log::Info)
        << "c SCIP time limit is set to " << timelimit_ << " seconds." << endl;
    SCIP_CALL_EXC(SCIPsetRealParam(scip_, "limits/time", timelimit_));
  }

  // set the memory limit
  if (memorylimit_ > 0 && memorylimit_ < INT32_MAX) {
    Log(log_level_, Log::Info)
        << "c SCIP memory limit is set to " << memorylimit_ << " MB." << endl;
    SCIP_CALL_EXC(SCIPsetRealParam(scip_, "limits/memory", memorylimit_));
  }

  // set the output level
  if (log_level_ == 0) {
    SCIP_CALL_EXC(SCIPsetIntParam(scip_, "display/verblevel", 0));
  } else if (log_level_ == 1) {
    SCIP_CALL_EXC(SCIPsetIntParam(scip_, "display/verblevel", 2));
  }

  // load default plugins linke separators, heuristics, etc.
  SCIP_CALL_EXC(SCIPincludeDefaultPlugins(scip_));

  // disable scip output to stdout
  // SCIPmessagehdlrSetQuiet(SCIPgetMessagehdlr(scip_), TRUE);

  // create an empty problem
  SCIP_CALL_EXC(SCIPcreateProb(scip_, "maxsat", NULL, NULL, NULL, NULL, NULL,
                               NULL, NULL));

  // set the objective sense to minimize.
  SCIP_CALL_EXC(SCIPsetObjsense(scip_, SCIP_OBJSENSE_MINIMIZE));

  // set objective limit
  if (UB < INT64_MAX) {
    Log(log_level_, Log::Info)
        << "c SCIP objective limit is set to " << UB << "." << endl;
    SCIP_CALL_EXC(SCIPsetObjlimit(scip_, SCIP_Real(UB)));
  }
  SCIP_CALL_EXC(SCIPsetObjIntegral(scip_));

  // set use single thread
  SCIP_CALL_EXC(SCIPsetIntParam(scip_, "parallel/maxnthreads", 1));

  ostringstream namebuf;

  // create scip variables.
  vars_num_ = vars.size();
  obj_offset_ = 0;
  int num_soft_vars = 0;

  for (int v = 0; v < vars_num_; ++v) {
    if (vars[v] == 'U') continue;
    if (vars_map_.find(v) != vars_map_.end()) continue;

    double weight = 0.0;

    // For soft literals, [ obj = obj + w * (1 - x) ] for a positive literal
    // and [ obj = obj + w * x ] for a negative literal.
    if (vars[v] == '+' || vars[v] == '-') {
      if (vars[v] == '+') {
        obj_offset_ += 1;
        weight = -1.0;
      } else {
        weight = 1.0;
      }
      num_soft_vars++;
    } else {
      assert(vars[v] == 'D');
    }

    // Create a SCIP_VAR for the variable and add it to the problem.
    SCIP_VAR* var;
    namebuf.str("");
    namebuf << "v" << v;
    SCIP_CALL_EXC(SCIPcreateVar(scip_, &var, namebuf.str().c_str(), 0.0, 1.0,
                                weight, SCIP_VARTYPE_BINARY, TRUE, FALSE, NULL,
                                NULL, NULL, NULL, NULL));
    SCIP_CALL_EXC(SCIPaddVar(scip_, var));
    vars_map_[v] = var;
  }

  // add constraints.
  int lhs = 1;
  int cons_idx = 0;
  std::vector<double> coeffs;
  std::vector<SCIP_VAR*> svars;

  for (int i = 0; i < clause_lits.size(); ++i) {
    Lit p = clause_lits[i];
    if (p == lit_Undef) {
      // create the constraint for the current clause
      SCIP_CONS* cons;
      namebuf.str("");
      namebuf << "c" << cons_idx;
      cons_idx++;

      // create SCIP_CONS object
      SCIP_CALL_EXC(SCIPcreateConsLinear(
          scip_, &cons, namebuf.str().c_str(), svars.size(), svars.data(),
          coeffs.data(), lhs, SCIPinfinity(scip_), TRUE, TRUE, TRUE, TRUE, TRUE,
          FALSE, FALSE, FALSE, FALSE, FALSE));
      SCIP_CALL_EXC(SCIPaddCons(scip_, cons));
      constraints_.push_back(cons);

      // clear the data for the next constraint
      coeffs.clear();
      svars.clear();
      lhs = 1;
    } else {
      Var v = var(p);
      if (vars_map_.find(v) == vars_map_.end()) {
        throw std::runtime_error(
            "Variable not found in mapping: " + std::to_string(v) +
            " during constraint creation");
      }
      svars.push_back(vars_map_[v]);
      if (sign(p)) {
        coeffs.push_back(-1.0);
        lhs--;
      } else {
        coeffs.push_back(1.0);
      }
    }
  }

  Log(log_level_, Log::Info)
      << "c SCIP initialized, num_vars=" << vars_map_.size()
      << " num_soft_vars=" << num_soft_vars
      << " num_constraints=" << constraints_.size()
      << " obj_offset=" << obj_offset_ << endl;
}

/* display the solution */
ScipSolution ScipSolver::getSolution() {
  ScipSolution sol;

  if (scip_ == nullptr) {
    throw std::runtime_error(
        "SCIP solver not initialized - cannot get solution");
  }

  // get the solving status from scip
  if (SCIPgetStatus(scip_) == SCIP_STATUS_INFEASIBLE) {
    sol.status = ScipSolution::Status::INFEASIBLE;
    return sol;
  } else if (SCIPgetStatus(scip_) == SCIP_STATUS_UNKNOWN) {
    sol.status = ScipSolution::Status::UNKNOWN;
    return sol;
  } else if (SCIPgetStatus(scip_) == SCIP_STATUS_OPTIMAL) {
    sol.status = ScipSolution::Status::OPTIMAL;
  } else {
    sol.status = ScipSolution::Status::FEASIBLE;
  }

  // get the best found solution from scip
  SCIP_SOL* scip_sol = SCIPgetBestSol(scip_);

  // when SCIP did not succeed then sol is NULL
  if (scip_sol == NULL) {
    sol.status = ScipSolution::Status::NO_SOLUTION;
    return sol;
  }

  // fetch the objective value of the solution
  SCIP_Real best_obj_value = SCIPgetSolOrigObj(scip_, scip_sol);
  sol.best_obj_cost = std::lround(best_obj_value) + obj_offset_;

  // fetch the dual bound of the solution
  SCIP_Real dual_bound = SCIPgetDualbound(scip_);
  // For minimization: use floor to conservatively report dual bound
  // This ensures dual_bound_rounded <= dual_bound_actual.
  sol.dual_bound =
      static_cast<int64_t>(std::floor(dual_bound - 1e-3)) + obj_offset_;
  if (sol.dual_bound < -1) {
    sol.dual_bound = -1;
  }

  // fetch the solution values of the variables
  sol.model.growTo(vars_num_);
  for (Var v = 0; v < vars_num_; ++v) {
    if (vars_map_.find(v) == vars_map_.end()) {
      sol.model[v] = l_Undef;
      continue;
    }
    double val = SCIPgetSolVal(scip_, scip_sol, vars_map_[v]);
    if (areDoublesEqual(val, 1.0, 1e-6)) {
      sol.model[v] = l_True;
    } else if (areDoublesEqual(val, 0.0, 1e-6)) {
      sol.model[v] = l_False;
    } else {
      Log(log_level_, Log::Warning)
          << "c Warning: variable " << v
          << " has non-binary value in the solution: " << val << std::endl;
      sol.status = ScipSolution::Status::UNKNOWN;
      break;
    }
  }
  return sol;
}

void ScipSolver::clear() {
  try {
    // since the SCIPcreateVar captures all variables, we have to release them
    // now
    for (std::unordered_map<Var, SCIP_VAR*>::iterator it = vars_map_.begin();
         it != vars_map_.end(); ++it) {
      if (it->first < 0 || it->first >= vars_num_) {
        throw std::runtime_error(
            "Variable identifier out of bounds during cleanup: " +
            std::to_string(it->first) + " (expected [0, " +
            std::to_string(vars_num_) + "))");
      }
      SCIP_CALL_EXC(SCIPreleaseVar(scip_, &it->second));
    }
    vars_map_.clear();
    vars_num_ = 0;
    obj_offset_ = 0;

    // the same for the constraints
    for (vector<SCIP_CONS*>::size_type i = 0; i < constraints_.size(); ++i) {
      SCIP_CALL_EXC(SCIPreleaseCons(scip_, &constraints_[i]));
    }
    constraints_.clear();

    // after releasing all vars and cons we can free the scip problem
    SCIP_CALL_EXC(SCIPfree(&scip_));
  } catch (SCIPException const& exp) {
    // catch SCIP errors
    Log(log_level_, Log::Error) << "c SCIP Error: " << exp.what() << std::endl;
    abort();
  } catch (std::exception const& exp) {
    // catch standard exceptions (including std::runtime_error)
    Log(log_level_, Log::Error)
        << "c Exception during cleanup: " << exp.what() << std::endl;
    abort();
  }
}

void ScipSolver::presolve(void) {
  if (scip_ == nullptr) {
    throw std::runtime_error("SCIP solver not initialized - cannot presolve");
  }

  // this tells scip to start the presolving process
  Log(log_level_, Log::Info) << "c SCIP presolving..." << endl;
  double start_time = Minisat::cpuTime();
  SCIP_CALL_EXC(SCIPpresolve(scip_));
  Log(log_level_, Log::Info) << "c SCIP presolving finished, costtime: "
                             << Minisat::cpuTime() - start_time << "s" << endl;
  // SCIP_CALL_ABORT(SCIPwriteTransProblem(_scip, "temp.cip", "cip", FALSE));
}

/* solve the maxsat problem */
ScipSolution ScipSolver::solve(void) {
  if (scip_ == nullptr) {
    throw std::runtime_error("SCIP solver not initialized - cannot solve");
  }

  // this tells scip to start the solution process
  Log(log_level_, Log::Info) << "c SCIP solving..." << endl;
  double start_time = Minisat::cpuTime();
  SCIP_CALL_EXC(SCIPsolve(scip_));
  Log(log_level_, Log::Info) << "c SCIP solving finished, costtime: "
                             << Minisat::cpuTime() - start_time << "s" << endl;
  return getSolution();
}

ScipSolution ScipSolver::solveWithGapMonitor(int check_interval) {
  // Do presolving first.
  presolve();
  if (SCIPgetStage(scip_) != SCIP_STAGE_PRESOLVED) {
    Log(log_level_, Log::Warning)
        << "c Error: SCIP is not in presolved stage." << endl;
    ScipSolution sol;
    return sol;
  }
  // this tells scip to start the solution process
  Log(log_level_, Log::Info)
      << "c SCIP solving with gap monitor, check_interval=" << check_interval
      << endl;
  double solving_time = SCIPgetSolvingTime(scip_);
  double last_gap = -1.0;
  bool last_gap_is_infinity = false;

  while (solving_time + check_interval < timelimit_) {
    // this tells scip to start the solution process
    SCIP_CALL_EXC(
        SCIPsetRealParam(scip_, "limits/time", solving_time + check_interval));
    SCIP_CALL_EXC(SCIPsolve(scip_));

    if (SCIPgetStatus(scip_) != SCIP_STATUS_TIMELIMIT) {
      Log(log_level_, Log::Info)
          << "c stop SCIP solving with gap monitor, solving_time(s)="
          << solving_time << endl;
      break;
    }

    double currentGap = SCIPgetGap(scip_);
    solving_time = SCIPgetSolvingTime(scip_);

    if (SCIPisInfinity(scip_, currentGap)) {
      Log(log_level_, Log::Debug)
          << "c SCIP solving with gap monitor: cur_time(s)=" << solving_time
          << " gap=inf" << std::endl;
      if (!last_gap_is_infinity) {
        last_gap_is_infinity = true;
      }
    } else {
      Log(log_level_, Log::Debug)
          << "c SCIPSolveWithGapMonitor: cur_time(s)=" << solving_time
          << " gap=" << currentGap << std::endl;
      if (last_gap < 0 || last_gap - currentGap > kSCIPGapThreshold) {
        // Gap improved significantly
        last_gap = currentGap;
      }
    }
  }
  return getSolution();
}
