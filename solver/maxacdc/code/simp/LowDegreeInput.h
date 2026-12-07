#ifndef MAXACDC_LOW_DEGREE_INPUT_H
#define MAXACDC_LOW_DEGREE_INPUT_H

#include "core/Dimacs.h"
#include "core/LowDegree.h"
#include "simp/SimpSolver.h"
#include "utils/System.h"

namespace Minisat {

// Use the ordinary DIMACS parser, including its legacy top-weight convention.
// Delay insertion until we know *all* occurrences of each variable.
class LowDegreeInput {
    int variables = 0;
    std::vector<MaxAcdcLowDegree::Clause> clauses;
    MaxAcdcLowDegree::Reduction reduction;
#ifndef NDEBUG
    std::vector<MaxAcdcLowDegree::Clause> stdinOriginal;
#endif

public:
    int instanceType = 0, nbOriVars = 0, nbOrignalVars = 0;
    int64_t totalWeight = 0, nbInputSoftClauses = 0, hardWeight = 0, UB = INT64_MAX;

    int nVars() const { return variables; }
    void newVar() { ++variables; }
    void addClause_(const vec<Lit>& lits, unsigned weight) {
        const bool hard = hardWeight > 0 && weight >= hardWeight;
        if (!hard && weight != 1) {
            fprintf(stderr, "MaxACDC expects unit soft weights. Use WMaxACDC for weighted inputs.\n");
            exit(3);
        }
        clauses.emplace_back();
        auto& clause = clauses.back();
        clause.weight = hard ? 0 : weight;
        clause.lits.reserve(lits.size());
        for (int i = 0; i < lits.size(); ++i) {
            const int id = var(lits[i]) + 1;
            clause.lits.push_back(sign(lits[i]) ? -id : id);
        }
    }

    void project(SimpSolver& s, bool fromStdin) {
        const double start = cpuTime();
        variables = std::max(variables, nbOriVars);
#ifndef NDEBUG
        if (fromStdin) stdinOriginal = clauses;
#else
        (void)fromStdin;
#endif
        reduction = MaxAcdcLowDegree::eliminate(variables, clauses);
        s.instanceType = instanceType;
        s.hardWeight = INT_MAX;
        s.totalWeight = totalWeight;
        s.nbInputSoftClauses = nbInputSoftClauses;
        s.UB = UB;
        s.nbOriVars = s.nbOrignalVars = variables;
        s.solutionCost += reduction.offset;

        // Preserve input IDs for the other preprocessing passes and observers.
        std::vector<uint8_t> removed(variables + 1, 0);
        for (const auto& step : reduction.steps) removed[step.var] = 1;
        while (s.nVars() < variables) s.newVar(true, !removed[s.nVars() + 1]);

        vec<Lit> lits;
        if (!reduction.feasible) s.addClause_(lits, s.hardWeight);
        for (auto& clause : clauses) {
            if (!s.okay()) break;
            // MaxCDCL counts occurrences of unit-weight soft clauses. Its
            // weight argument alone does not implement a weighted penalty.
            const uint64_t copies = clause.weight ? clause.weight : 1;
            for (uint64_t i = 0; i < copies && s.okay(); ++i) {
                lits.clear();  // addClause_ sorts and simplifies its argument
                for (int l : clause.lits) lits.push(mkLit(abs(l) - 1, l < 0));
                s.addClause_(lits, clause.weight ? 1 : s.hardWeight);
            }
            std::vector<int>().swap(clause.lits);
        }
        const size_t residual = clauses.size();
        std::vector<MaxAcdcLowDegree::Clause>().swap(clauses);
        printf("c low-degree {\"eliminated\":%zu,\"offset\":%" PRIu64
               ",\"feasible\":%s,\"residual_clauses\":%zu,\"cpu\":%.4f}\n",
               reduction.steps.size(), reduction.offset, reduction.feasible ? "true" : "false",
               residual, cpuTime() - start);
    }

    void lift(SimpSolver& s) const {
        std::vector<uint8_t> values(variables + 1);
        for (int v = 1; v <= variables; ++v) values[v] = s.model[v - 1] == l_True;
        reduction.reconstruct(values);
        for (int v = 1; v <= variables; ++v) s.model[v - 1] = values[v] ? l_True : l_False;
    }

#ifndef NDEBUG
    void checkStdin(const SimpSolver& s) const {
        uint64_t cost = 0;
        for (const auto& clause : stdinOriginal) {
            bool satisfied = false;
            for (int l : clause.lits)
                if ((s.model[abs(l) - 1] == l_True) == (l > 0)) { satisfied = true; break; }
            if (!satisfied) {
                assert(clause.weight != 0);
                cost += clause.weight;
            }
        }
        assert(cost == static_cast<uint64_t>(s.optimal));
    }
#endif
};

} // namespace Minisat
#endif
