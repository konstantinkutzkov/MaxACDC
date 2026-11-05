#include "Solver.h"

using namespace Minisat;

void Solver::disableCore_(int coreId) {
  Core& core = cores[coreId];
  if (core.id == core.finalIds.last()) costByLA -= core.lock;
  core.disable = true;
  disabledCores.push(coreId);
  vec<Lit>& lits = core.lits;
  for (int k = lits.size() - 1; k >= 0; k--) {
    Lit p = lits[k];
    inCore[var(p)] = NON;
    if (value(p) == l_Undef) {
      addFreeLit(p);
      lastConflLits.push(p);
    }
  }
}

void Solver::disableCore(int coreId) {
  Core& finalCore = cores[getFinalCoreId(coreId)];
  costByLA -= finalCore.lock;
  vec<int>& subCoreIds = finalCore.subCoreIds;
  for (int j = 0; j < subCoreIds.size(); j++) {
    Core& core = cores[subCoreIds[j]];
    core.disable = true;
    disabledCores.push(subCoreIds[j]);
    vec<Lit>& lits = core.lits;
    for (int k = 0; k < lits.size(); k++) {
      Lit p = lits[k];
      inCore[var(p)] = NON;
      if (value(p) == l_Undef) {
        addFreeLit(p);
        lastConflLits.push(p);
      }
    }
  }
}

#define disableThreshold 3

// disable a core if it contains a falsified literal. So, the function works
// from the stack falseLits
bool Solver::disableCores(int debutFalse) {
  // if (cores.size()> 0 && cores[0].disable)
  //     printf("c %llu break\n", LOOKAHEAD);
  int savedDisabled = disabledCores.size();
  for (int i = debutFalse; i < falseLits.size(); i++) {
    Lit p = falseLits[i];
    if (inCore[var(p)] != NON && !(cores[inCore[var(p)]].disable)) {
      disableCore(inCore[var(p)]);
    }
  }
  for (int i = 0; i < trueLockedLits.size(); i++) {
    Lit p = trueLockedLits[i];
    if (inCore[var(p)] != NON && !(cores[inCore[var(p)]].disable))
      disableCore(inCore[var(p)]);
  }

  for (int i = 0; i < cores.size(); i++) {
    if (!cores[i].disable && cores[i].lits.size() > disableThreshold)
      disableCore(i);
  }

  // printf("c %d\n", trueLockedLits.size());
#ifndef NDEBUG
  checkCoreConsistency();
#endif

  int size = lastConflLits.size();
  for (int i = 0; i < size / 2; i++) {
    // Swap the elements
    Lit temp = lastConflLits[i];
    lastConflLits[i] = lastConflLits[size - 1 - i];
    lastConflLits[size - 1 - i] = temp;
  }

  return disabledCores.size() > savedDisabled;
}

void Solver::enableCore(int coreId, int level) {
  Core& core = cores[coreId];
  if (!core.disable || core.level > level)  // already enabled or level to
                                            // cancel
    return;
  // costByLA += finalCore.lock;
  vec<int>& subCoreIds = core.subCoreIds;
  for (int j = 0; j < subCoreIds.size(); j++) {
    Core& subcore = cores[subCoreIds[j]];
    if (subcore.disable) {
      subcore.disable = false;
      vec<Lit>& lits = subcore.lits;
      for (int k = 0; k < lits.size(); k++) {
        Lit p = lits[k];
        inCore[var(p)] = subcore.id;
      }
      vec<Lit>& clits = subcore.clits;
      for (int k = 0; k < clits.size(); k++) {
        Lit p = clits[k];
        litLock[var(p)] = subcore.subCoreIds.size();
      }
    }
  }
}

void Solver::cancelCore(int coreId, int level) {
  Core& finalCore = cores[getFinalCoreIdFromCoreId(coreId)];
  assert(finalCore.level > level);
  if (!finalCore.disable) {
    // costByLA -= finalCore.lock;
    vec<int>& subCoreIds = finalCore.subCoreIds;
    for (int j = 0; j < subCoreIds.size(); j++) {
      Core& core = cores[subCoreIds[j]];
      if (core.level > level) {
        core.disable = true;
        vec<Lit>& lits = core.lits;
        for (int k = 0; k < lits.size(); k++) {
          Lit p = lits[k];
          addFreeLit(p);
          inCore[var(p)] = NON;
          // conflLits.push(p);
        }
      }
    }
  }
}

/*
void Solver::cancelCore(int coreId, int level) {
    assert(cores[coreId].level > level);
    vec<int>& subCoreIds=cores[coreId].subCoreIds;
    for(int j=0; j<subCoreIds.size(); j++) {
        Core& core=cores[subCoreIds[j]];
        assert(core.finalIds.last()==coreId);
        core.finalIds.shrink(1);
    }
    vec<Lit>& lits=cores[coreId].lits;
    for(int k=0; k<lits.size(); k++) {
        Lit p=lits[k];
        addFreeLit(p);
        inCore[var(p)] = NON;
        // conflLits.push(p);
    }
}
*/

void Solver::checkCoreConsistency() {
  return;
  int myCost = 0;
  counter++;
  for (int i = 0; i < cores.size(); i++) {
    Core& core = cores[i];
    assert(i == 0 || core.level >= cores[i - 1].level);
    if (!core.disable && finalCore(core.id)) {
      int nbFalse = 0, nbTrue = 0;
      vec<int>& subCoreIds = core.subCoreIds;
      for (int j = 0; j < subCoreIds.size(); j++) {
        vec<Lit>& lits = cores[subCoreIds[j]].lits;
        for (int k = 0; k < lits.size(); k++) {
          Lit p = lits[k];
          assert(seen2[var(p)] < counter);
          // assert(value(p) != l_False);
          seen2[var(p)] = counter;
          assert(inCore[var(p)] == subCoreIds[j]);
          if (value(p) == l_False)
            nbFalse++;
          else if (value(p) == l_True)
            nbTrue++;
        }
      }
      assert(core.lock >= subCoreIds.size() - nbFalse);
      assert(core.nbTrue == nbTrue);
      myCost += core.lock;
    }
#ifdef checkWrongOptValue
    checkCoreSol(core);
#endif
  }
  assert(costByLA == myCost);
  for (int i = 0; i < allSoftLits.size(); i++) {
    assert(inCore[var(allSoftLits[i])] == NON ||
           inCore[var(allSoftLits[i])] < cores.size());
  }
}

void Solver::cancelCoresUntil(int level) {
  //   if (conflicts == 40)
  //       printf("c break\n");
  // if the level of the final core is greater than the argument "level", then
  // the changes
  // of lock and trueLits are only in the final core that do not need to be
  // restored because the final core will be removed
  for (int i = unLockVars.size() - 1; i >= unLockVars_lim[level]; i--) {
    Var x = unLockVars[i];
    // assert(inCore[x] != NON);
    if (cores[fixedInCore[x]].level <= level) {
      cores[fixedInCore[x]].lock++;
      // incrementCoreLock(getFinalCoreIdFromVar(x));
      // costByLA++;
    }
    fixedInCore[x] = NON;
  }
  unLockVars.shrink(unLockVars.size() - unLockVars_lim[level]);
  for (int j = trueLockedLits.size() - 1; j >= trueLockedLits_lim[level]; j--) {
    Var x = var(trueLockedLits[j]);
    // assert(inCore[x] != NON);
    if (cores[fixedInCore[x]].level <= level)
      cores[fixedInCore[x]].nbTrue--;  // decrementCoreNbTrue(inCore[x]);
    fixedInCore[x] = NON;
  }
  trueLockedLits.shrink(trueLockedLits.size() - trueLockedLits_lim[level]);

  for (int i = cores.size() - 1; i >= cores_lim[level]; i--) {
    assert(cores[i].level > level);
    cancelCore(i, level);
    vec<int>& subCoreIds = cores[i].subCoreIds;
    for (int j = 0; j < subCoreIds.size(); j++) {
      Core& core = cores[subCoreIds[j]];
      assert(core.finalIds.last() == i);
      core.finalIds.shrink(1);
    }
  }
  cores.shrink(cores.size() - cores_lim[level]);

  for (int i = disabledCores.size() - 1; i >= disabledCores_lim[level]; i--) {
    if (cores[disabledCores[i]].disable &&
        cores[disabledCores[i]].level <= level)
      enableCore(disabledCores[i], level);
  }
  disabledCores.shrink(disabledCores.size() - disabledCores_lim[level]);

  costByLA = costByLA_lim[level];
#ifndef NDEBUG
  checkCoreConsistency();
#endif
}

void Solver::cancelCoresUntilBeginning() {
  for (int i = cores.size() - 1; i >= 0; i--) {
    Core& finalCore = cores[cores[i].finalIds.last()];
    if (!finalCore.disable) {
      vec<int>& subCoreIds = finalCore.subCoreIds;
      for (int j = 0; j < subCoreIds.size(); j++) {
        Core& core = cores[subCoreIds[j]];
        core.disable = true;
        vec<Lit>& lits = core.lits;
        for (int k = 0; k < lits.size(); k++) {
          Lit p = lits[k];
          inCore[var(p)] = NON;
          addFreeLit(p);
          // conflLits.push(p);
        }
      }
    }
  }
  cores.shrink(cores.size());
  disabledCores.shrink(disabledCores.size());
  unLockVars.shrink_(unLockVars.size());
  trueLockedLits.shrink_(trueLockedLits.size());
  currentNbCores = 0;
  costByLA = 0;
}

Solver::Core& Solver::allocNewCore() {
  //  if (currentNbCores == cores.size())
  // if (cores.size() == 10)
  //     printf("c break\n");
  cores.push();
  Core& core = cores[cores.size() - 1];
  core.id = cores.size() - 1;
  core.finalIds.clear();
  core.finalIds.push(cores.size() - 1);
  core.lock = 0;
  core.nbTrue = 0;
  core.lk = LOOKAHEAD;
  core.confl = conflicts;
  core.dec = decisions;
  core.disable = false;
  core.level = decisionLevel();
  core.subCoreIds.shrink_(core.subCoreIds.size());
  core.subCoreIds.push(cores.size() - 1);
  core.lits.shrink_(core.lits.size());
  core.reasons.shrink_(core.reasons.size());
  core.clits.clear();
  core.unlockTime = 0;
  // core.unlockLits.shrink_(core.unlockLits.size());
  // currentNbCores++;
  return core;
}

void Solver::cancelLastCore() {
  cores.shrink(1);
  // currentNbCores--;
}
