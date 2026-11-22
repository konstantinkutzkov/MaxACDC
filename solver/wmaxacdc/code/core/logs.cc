#include "core/Solver.h"
#include "utils/System.h"

namespace Minisat {

void Solver::printObjectiveValue() {
  // In BMO harden mode, the objective value is not the real solution cost.
  if (isBMOHardenMode) return;
  printf("\no %" PRId64 "\n", solutionCost + UB + fixedCostBySearch +
                                derivedCost + derivedEmptyWeight);
  // WMaxACDC (C41; as MaxACDC): flushed when printed. Through a pipe stdout is
  // fully buffered, so the times of the o lines were wrong, and a run that
  // ended with _exit() lost the ones still in the buffer.
  fflush(stdout);

  // Print more detailed information for debugging.
  if (verbosity >= 1) {
    printf(
        "c solutionCost, UB, fixedCostBySearch, derivedCost, "
        "derivedEmptyWeight: (%" PRId64 ", %" PRId64 ", %" PRId64 ", %" PRId64
        ", %" PRId64 ")\n",
        solutionCost, UB, fixedCostBySearch, derivedCost, derivedEmptyWeight);
  }
}

void Solver::printLowerBound() {
  // In BMO harden mode, the objective value is not the real solution cost.
  if (isBMOHardenMode) return;
  printf("\nc LB %" PRId64 "\n", solutionCost + UB + fixedCostBySearch +
                                derivedCost + derivedEmptyWeight);
  fflush(stdout);  // WMaxACDC (C41; as MaxACDC): flushed when printed, as the o lines
}

void Solver::printSearchStatistics(bool succ) {
  if (verbosity == 0) return;

#ifdef analyzeRunRimes
  printf("c Solve timestamp %12.2f s\n", cpuTime());
#endif

  int nbFixeds = trail_lim.size() == 0 ? 0 : trail_lim[0];
  int nbFalses = falseLits_lim.size() == 0 ? 0 : falseLits_lim[0];

  float meanLB = 0, dev = 0, succRate = 0;
  if (nbLKsuccess > savednbLKsuccess) {
    meanLB = (float)totalPrunedLB / (nbLKsuccess - savednbLKsuccess);
    dev = sqrt((float)totalPrunedLB2 / (nbLKsuccess - savednbLKsuccess) -
               meanLB * meanLB);
  }
  if (LOOKAHEAD > savedLOOKAHEAD) {
    succRate =
        (float)(nbLKsuccess - savednbLKsuccess) / (LOOKAHEAD - savedLOOKAHEAD);
  }

  if (succ) {
    printf("c UB=%" PRId64 " succs, sol=%" PRId64 ", confls=%" PRIu64
           ", hconfls=%" PRIu64
           ", core %d, tier2 %d, local %d, %d softclsunsat (%d L0), %d "
           "fixedVars L0, softCnfl %d, nbFlyRd %d, nbFixedLH %" PRIu64
           ", derivedEmpty %" PRId64 "\n",
           UB, countedWeight, conflicts, conflicts - softConflicts,
           learnts_core.size(), learnts_tier2.size(), learnts_local.size(),
           falseLits.size(), nbFalses, nbFixeds, pureSoftConfl, nbFlyReduced,
           nbFixedByLH, derivedEmptyWeight);

    printf("c nbHardens %d (fixed %" PRIu64 "), shorten: %" PRIu64
           ", prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
           ", lk: %" PRIu64 "\n",
           nbHardens, fixedByHardens, nbSavedLits, meanLB, dev, succRate,
           nbLKsuccess - savednbLKsuccess, LOOKAHEAD - savedLOOKAHEAD);

    printf("c shorten: %" PRIu64 ", quasiC: %" PRIu64 " (fixed: %" PRIu64
           "), fsblEq %d, nbEqUse %d\n\n",
           nbSavedLits, quasiSoftConflicts, fixedByQuasiConfl, feasibleNbEq,
           nbEqUse);
  } else {
    printf("c UB=%" PRId64 " fails, cnfls=%" PRIu64 ", hcnfls=%" PRIu64
           ", lacnfls=%" PRIu64 ", lascnfls=%" PRIu64
           ", core %d, tier2 %d, local %d, quasiC: %" PRIu64 " (fixed: %" PRIu64
           "), derivedEmpty %" PRId64 "\n",
           UB + derivedEmptyWeight, conflicts, conflicts - softConflicts,
           la_conflicts, la_softConflicts, learnts_core.size(),
           learnts_tier2.size(), learnts_local.size(), quasiSoftConflicts,
           fixedByQuasiConfl, derivedEmptyWeight);

    printf("c prunedLB %4.2f, dev %4.2f, succRate %4.2f, nbSucc %" PRIu64
           ", nbHardens %d (fixed %" PRIu64 "), lk: %" PRIu64
           ", shorten: %" PRIu64 ", pureSo %d, nbFlyRd %d, nbFixedLH %" PRIu64
           "\n\n",
           meanLB, dev, succRate, nbLKsuccess - savednbLKsuccess, nbHardens,
           fixedByHardens, LOOKAHEAD - savedLOOKAHEAD, nbSavedLits,
           pureSoftConfl, nbFlyReduced, nbFixedByLH);
  }
}

}  // namespace Minisat
