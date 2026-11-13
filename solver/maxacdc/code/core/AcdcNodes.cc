// MaxACDC, C08 step 1 (13 Nov): at each decision of the search, the assignment
// of the original variables, for the offline test of sums of constraints
// (-acdc-nodes=<file>; solver/PLAN.md, C08; tools/analysis/c08_sums.py).
//
// One line per node, written just before the decision (after propagation, with
// no conflict from the lookahead): "N conflicts level UB lit ... 0", the literals
// of the original variables that are true. A variable replaced by an equivalent
// literal takes its representative's value; one eliminated by resolution is left
// out (open). At most kNodesMax lines per run. The functions only read the
// solver's state, so the search is the same with and without the file.

#include <cinttypes>
#include <cstdio>

#include "core/Solver.h"

using namespace Minisat;

static const uint64_t kNodesMax = 50000;

void Solver::nodesWrite() {
  if (nodesWritten >= kNodesMax) return;
  if (nodesFile == nullptr) {
    nodesFile = fopen(nodesPath.c_str(), "w");
    if (nodesFile == nullptr) {
      printf("c acdc-nodes: cannot write %s\n", nodesPath.c_str());
      nodesOn = false;
      return;
    }
    fprintf(nodesFile, "# acdc-nodes 1 (MaxACDC, C08 step 1): N conflicts level UB | the true literals of the original variables, 0\n");
  }
  nodesWritten++;
  fprintf(nodesFile, "N %" PRIu64 " %d %" PRId64, conflicts, decisionLevel(), UB);
  for (Var v = 0; v < nbOrignalVars; v++) {
    Lit p = mkLit(v);
    lbool val;
    if (isEliminated(v)) {
      if (rpr[toInt(p)] == lit_Undef || isEliminated(var(getRpr(p)))) continue;
      val = value(getRpr(p));
    } else
      val = value(p);
    if (val == l_True)
      fprintf(nodesFile, " %d", v + 1);
    else if (val == l_False)
      fprintf(nodesFile, " %d", -(v + 1));
  }
  fprintf(nodesFile, " 0\n");
}

void Solver::nodesClose() {
  if (nodesFile != nullptr) {
    fclose(nodesFile);
    nodesFile = nullptr;
  }
  if (nodesWritten > 0) printf("c acdc-nodes {\"written\": %" PRIu64 "}\n", nodesWritten);
}
