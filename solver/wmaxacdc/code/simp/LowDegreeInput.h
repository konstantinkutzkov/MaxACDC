#ifndef WMaxACDC_LowDegreeInput_h
#define WMaxACDC_LowDegreeInput_h

#include "../../../maxacdc/code/core/LowDegree.h"
#include "core/Dimacs.h"
#include "simp/SimpSolver.h"
#include "utils/System.h"
#include <algorithm>
#include <vector>

namespace Minisat {

// Parse the original objective before any bound-conditional clause hardening.
// BMO may build several solvers; each must read the same projected objective.
class LowDegreeInput {
  typedef MaxAcdcLowDegree::Clause Clause;
  std::vector<Clause> clauses;
  std::vector<int> originalId;  // dense residual index -> one-based input variable
  int originalVars = 0;
  int64_t originalWeight = 0;
  MaxAcdcLowDegree::Reduction reduction;

  class Reader : public Parser<SimpSolver> {
    LowDegreeInput& input;
    void onParseMetaData(WeightType) override {}
    void onFinishedParsing() override {}
    void onDeclaredVars(int n) override { input.originalVars = n; }
    void onParseVar(int v) override { input.originalVars = std::max(input.originalVars, v + 1); }
    int parsedVars() const override { return input.originalVars; }
    void append(const vec<Lit>& src, uint64_t weight) {
      input.clauses.emplace_back();
      Clause& c = input.clauses.back();
      c.weight = weight;
      c.lits.reserve(src.size());
      for (int i = 0; i < src.size(); ++i)
        c.lits.push_back(sign(src[i]) ? -(var(src[i]) + 1) : var(src[i]) + 1);
    }
    void onParseHardClause(vec<Lit>& src, int64_t) override { append(src, 0); }
    void onParseSoftClause(vec<Lit>& src, int64_t weight) override {
      if (weight <= 0 || input.originalWeight >= INT64_MAX - weight) {
        fprintf(stderr, "Input objective exceeds the representable exclusive cost bound or has invalid weight.\n");
        exit(3);
      }
      input.originalWeight += weight;
      append(src, weight);
    }
   public:
    Reader(SimpSolver& solver, const char* file, LowDegreeInput& input)
        : Parser<SimpSolver>(solver, file), input(input) {}
  };

 public:
  bool prepare(SimpSolver& solver, const char* file) {
    Reader reader(solver, file, *this);
    if (!reader.isOK()) {
      printf("c ERROR! Could not open input file.\n\ns UNKNOWN\n");
      exit(0);
    }
    reader.parse_DIMACS();
    reader.closeFile();
    const double start = cpuTime();
    reduction = MaxAcdcLowDegree::eliminate(originalVars, clauses);

    // A projected table may have several mutually exclusive penalties. Their
    // sum is an overestimate, but the solver's own intermediate sums must fit.
    uint64_t weightSum = reduction.offset;
    if (reduction.feasible) {
      for (const Clause& c : clauses) {
        if (c.weight >= uint64_t(INT64_MAX) - weightSum) {
          printf("c low-degree: residual weight sum exceeds the native range; using original formula.\n");
          releaseClauses();
          return false;
        }
        weightSum += c.weight;
      }
    }
    printf("c low-degree {\"eliminated\":%zu,\"offset\":%" PRIu64
           ",\"feasible\":%s,\"cpu\":%.6f}\n",
           reduction.steps.size(), reduction.offset, reduction.feasible ? "true" : "false", cpuTime() - start);
    if (!reduction.feasible) return true;

    std::vector<int> dense(size_t(originalVars) + 1, 0);
    for (const Clause& c : clauses)
      for (int lit : c.lits) dense[abs(lit)] = 1;
    for (int i = 1; i <= originalVars; ++i) {
      if (!dense[i]) continue;
      originalId.push_back(i);
      dense[i] = int(originalId.size());
    }
    for (Clause& c : clauses)
      for (int& lit : c.lits) lit = lit < 0 ? -dense[-lit] : dense[lit];
    return true;
  }

  void install(SimpSolver& solver, int64_t hardenAt = INT64_MAX, bool skipSoft = false) const {
    solver.instanceType = 1;
    solver.hardWeight = INT64_MAX;
    solver.UB = originalWeight + 1;
    solver.solutionCost = reduction.offset;
    solver.totalWeight = 0;
    solver.nbInputSoftClauses = 0;
    vec<Lit> lits;
    if (!reduction.feasible) {
      solver.addClause_(lits, INT64_MAX);
      return;
    }
    for (size_t i = 0; i < originalId.size(); ++i) solver.newVar();
    solver.nbOriVars = solver.nbOriginalVars = solver.nVars();
    for (const Clause& c : clauses) {
      const bool hard = c.weight == 0 || c.weight >= uint64_t(hardenAt);
      if (!hard && skipSoft) continue;
      if (!hard) {
        solver.nbInputSoftClauses++;
        solver.totalWeight += c.weight;
      }
      lits.clear();
      for (int lit : c.lits) lits.push(mkLit(abs(lit) - 1, lit < 0));
      if (!solver.addClause_(lits, hard ? INT64_MAX : int64_t(c.weight))) break;
    }
  }

  bool empty() const { return reduction.feasible && originalId.empty(); }
  void releaseClauses() { std::vector<Clause>().swap(clauses); }

  void lift(SimpSolver& solver) const {
    std::vector<uint8_t> vals(size_t(originalVars) + 1, 0);
    for (size_t i = 0; i < originalId.size(); ++i) vals[originalId[i]] = solver.model[i] == l_True;
    reduction.reconstruct(vals);
    solver.model.growTo(originalVars, l_False);
    for (int i = 0; i < originalVars; ++i) solver.model[i] = vals[i + 1] ? l_True : l_False;
    solver.nbOriginalVars = originalVars;
    solver.totalWeight = originalWeight;
  }
};

}  // namespace Minisat

#endif
