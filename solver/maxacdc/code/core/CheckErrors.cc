#include "core/PrintFlags.h"
#include "core/Solver.h"
#include "mtl/Sort.h"
#include "utils/System.h"

using namespace Minisat;

// to Check the order of another heap, just replace activity_VSIDS by another
// heap and put the inverse of corresponding comparator of the heap
bool Solver::checkHeapOrder(int i) {
  Heap<VarOrderLt>& myHeap = order_heap_VSIDS;
  vec<double>& myData = activity_VSIDS;
  if (2 * i + 1 < myHeap.size() &&
      (myData[myHeap[i]] < myData[myHeap[2 * i + 1]] ||
       !checkHeapOrder(2 * i + 1)))
    return false;
  if (2 * i + 2 < myHeap.size() &&
      (myData[myHeap[i]] < myData[myHeap[2 * i + 2]] ||
       !checkHeapOrder(2 * i + 2)))
    return false;
  return true;
}

#define myFalse 0
#define myTrue 1
#define myNone -1

bool Solver::checkClauses(vec<CRef>& cs) {
  for (int i = 0; i < cs.size(); i++) {
    if (!removed(cs[i])) checkClauseSol(cs[i], false);
  }
  return true;
}

/* the functions below suppose a certified optimal solution exists
and check clauses and cores against this optimal solution: a clause
must be satisfied by this optimal solution and a core must contain
at least lock lits falsified by this optimal solution if its reasons
are satisfied. They work for the feasible UB wrongly pruned*/
// propagate values of original variables in an optimal solution
// to auxiliary variables occuring in cs (soft literals or dynvars)
bool Solver::propagateValue(vec<CRef>& cs) {
  bool toRepeat = false;
  do {
    toRepeat = false;
    for (int i = 0; i < cs.size(); i++) {
      Clause& c = ca[cs[i]];
      if (c.mark() == 1) continue;
      Lit p = lit_Undef;
      bool sat = false;
      bool unit = true;
      for (int j = 0; j < c.size(); j++) {
        if (myValue[var(c[j])] == myNone) {
          if (p == lit_Undef)
            p = c[j];
          else {
            unit = false;
          }
        } else if (myValue[var(c[j])] ^ sign(c[j]) == myTrue) {
          sat = true;
          break;
        }
      }
      if (!sat) {
        if (p == lit_Undef)
          return false;
        else if (unit) {
          toRepeat = true;
          myValue[var(p)] = !sign(p);
        }
      }
    }
  } while (toRepeat);
  return true;
}

bool Solver::inputSol(char const* solFile) {
  FILE* fp_in = fopen(solFile, "r");

  myValue.growTo(staticNbVars);
  if (fp_in == NULL) return false;

  char ch = getc(fp_in);
  while (ch != 'v') {
    while (ch != '\n') ch = getc(fp_in);
    ch = getc(fp_in);
  }
  ch = getc(fp_in);
  assert(ch == ' ');
  int v = 0;
  ch = getc(fp_in);
  while (ch != '\n') {
    assert(ch == '0' || ch == '1');
    if (ch == '0')
      myValue[v++] = 0;
    else
      myValue[v++] = 1;
    ch = getc(fp_in);
  }
  assert(v <= staticNbVars);
  for (; v < staticNbVars; v++) myValue[v] = myNone;

  // bool propValue=propagateValue(clauses);
  // assert(propValue);
  if (!propagateValue(clauses)) return false;
  return true;
}

template <class V>
bool Solver::checkClauseSol_(const V& c, bool checkMore) {
  bool haveDynVar = false;
  for (int j = 0; j < c.size(); j++)
    if (dynVar(var(c[j]))) {
      haveDynVar = true;
      break;
    }
  if (haveDynVar) {
    myValue.growTo(nVars());
    for (Var v = staticNbVars; v < nVars(); v++) myValue[v] = myNone;
    if (!propagateValue(cardinalityC)) return false;
  }
  bool sat = false;
  for (int j = 0; j < c.size(); j++) {
    if (myValue[var(c[j])] ^ sign(c[j]) == myTrue) {
      sat = true;
      break;
    }
  }
  if (!sat && checkMore) {
    checkClauses(clauses);
    checkClauses(learnts_core);
    checkClauses(learnts_tier2);
    checkClauses(learnts_local);
    checkClauses(isetClauses);
    checkClauses(hardens);
    checkClauses(cardinalityC);
  }
  assert(sat);
  return sat;
}

// UB should be the feasible bound pruned by the bug
// The purpose is to check how this UB is pruned in an known optimal solution
// "sol"
#define wronglyPrunedUB 4

bool Solver::checkClauseSol(CRef cr, bool checkMore) {
  if (UB < wronglyPrunedUB) return true;
  return checkClauseSol_(ca[cr], checkMore);
}

bool Solver::checkVarValSol(Lit p) {
  // return true;
  if (UB < wronglyPrunedUB) return true;
  return myValue[var(p)] ^ sign(p) == myTrue;
}

bool Solver::checkCoreSol(Core& core) {
  if (UB < wronglyPrunedUB) return true;
  vec<int>& subCoreIds = core.subCoreIds;
  bool premis = true;
  int nbFalse = 0;
  for (int k = 0; k < subCoreIds.size(); k++) {
    Core& subCore = cores[subCoreIds[k]];
    vec<Lit>& reasons = subCore.reasons;
    for (int i = 0; i < reasons.size(); i++) {
      if (myValue[var(reasons[i])] ^ sign(reasons[i]) == myTrue) {
        // reasons[i] as one premisse is false
        premis = false;
        break;
      }
    }
    if (premis) {
      vec<Lit>& lits = subCore.lits;
      for (int i = 0; i < lits.size(); i++) {
        // assert(value(lits[i])!=l_False);
        if (  // value(lits[i]) == l_Undef &&
            myValue[var(lits[i])] ^ sign(lits[i]) == myFalse)
          nbFalse++;
      }
    } else {
      nbFalse = subCoreIds.size();
      break;
    }
  }
  assert(nbFalse >= subCoreIds.size());
  return nbFalse >= subCoreIds.size();
}