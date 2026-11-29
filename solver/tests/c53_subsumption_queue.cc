// Direct regression for solver/tools/analysis/c53_queue.patch.
// In an experimental checkout, apply the patch and build with:
//   make -C solver/maxacdc/code/simp
//   c++ -std=c++14 -DDEBUG -Isolver/maxacdc/code solver/tests/c53_subsumption_queue.cc \
//     solver/maxacdc/code/core/{AcdcEncode,AcdcUse,CheckErrors,EliminateVars,ForInc,FurtherLA,Sinz,Solver}.o \
//     solver/maxacdc/code/utils/{Options,System}.o -lz -o /tmp/c53_subsumption_queue
// Run /tmp/c53_subsumption_queue. The unpatched routine misses the final root unit.
#include "core/Solver.h"
#include <cstdio>

using namespace Minisat;

struct QueueTest : Solver {
  bool run() {
    prepLoop = true;
    hardWeight = 1;
    UB = 10;
    const Lit a = mkLit(newVar()), b = mkLit(newVar()), c = mkLit(newVar());
    if (!addClause(a, b) || !addClause(~a, b, c) || !addClause(~b, c)) return false;
    occurIn.init(nVars());
    collectClauses(clauses);

    // The first clause shortens the second to (b OR c), which is the first newly
    // queued item. It must then shorten the third clause to the unit c.
    subsumptionQueue.push(clauses[0]);
    int consumed = 0;
    return simplebackwardSubsume_(consumed, false) && value(c) == l_True;
  }
};

int main() {
  QueueTest test;
  if (test.run()) return 0;
  std::fprintf(stderr, "The newly queued clause did not derive the root unit c.\n");
  return 1;
}
