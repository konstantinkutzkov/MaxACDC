#include "Solver.h"
#define myFalse 0
#define myTrue 1
#define myNone -1

bool Solver::checkClauses(vec<CRef>& cs) {
  vec<int> myValue;
  myValue.growTo(nVars());

  for (int i = 0; i < nVars(); i++)
    if (value(i) == l_True)
      myValue[i] = myTrue;
    else if (value(i) == l_False)
      myValue[i] = myFalse;
    else
      myValue[i] = myNone;

  myValue[216399] = myTrue;
  myValue[188037] = myTrue;
  myValue[90431] = myTrue;
  myValue[76210] = myTrue;
  myValue[178269] = myTrue;
  myValue[202808] = myTrue;
  myValue[113833] = myTrue;
  myValue[135397] = myTrue;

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
            break;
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

bool Solver::checkHardenheapOrder(int i) {
  Heap<VarOrderWeightDec>& myHeap = hardenHeap;
  if (2 * i + 1 < myHeap.size() &&
      (weights[myHeap[i]] < weights[myHeap[2 * i + 1]] ||
       !checkHardenheapOrder(2 * i + 1)))
    return false;
  if (2 * i + 2 < myHeap.size() &&
      (weights[myHeap[i]] < weights[myHeap[2 * i + 2]] ||
       !checkHardenheapOrder(2 * i + 2)))
    return false;
  return true;
}

/* the functions below suppose a certified optimal solution is exists
and check clauses and cores against this optimal solution: a clause
must be satisfied by this optimal solution and a core must contain
at least lock lits falsified by this optimal solution if its reasons
are satisfied */
// propagate values of original variables in an optimal solution
// to auxiliary variables occuring in cs (soft literals or dynvars)
bool Solver::checkErrorsPropagateValue(vec<CRef>& cs) {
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
        if (checkErrorsOptimalSol[var(c[j])] == myNone) {
          if (p == lit_Undef)
            p = c[j];
          else {
            unit = false;
          }
        } else if (checkErrorsOptimalSol[var(c[j])] ^ sign(c[j]) == myTrue) {
          sat = true;
          break;
        }
      }
      if (!sat) {
        if (p == lit_Undef)
          return false;
        else if (unit) {
          toRepeat = true;
          checkErrorsOptimalSol[var(p)] = !sign(p);
        }
      }
    }
  } while (toRepeat);
  return true;
}

bool Solver::checkErrorsLoadSolution(char const* solFile) {
  FILE* fp_in = fopen(solFile, "r");

  checkErrorsOptimalSol.growTo(staticNbVars);
  if (fp_in == NULL) return false;

  char ch = getc(fp_in);

  // Parse the optimal objective value.
  while (ch != 'o') {
    while (ch != '\n') ch = getc(fp_in);
    ch = getc(fp_in);
  }

  ch = getc(fp_in);
  assert(ch == ' ');

  checkErrorsOptimalObj = 0;
  ch = getc(fp_in);
  while (ch != '\n') {
    assert(ch >= '0' && ch <= '9');
    checkErrorsOptimalObj = checkErrorsOptimalObj * 10 + (ch - '0');
    ch = getc(fp_in);
  }
  assert(checkErrorsOptimalObj >= 0);

  // Parse the optimal solution.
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
      checkErrorsOptimalSol[v++] = 0;
    else
      checkErrorsOptimalSol[v++] = 1;
    ch = getc(fp_in);
  }
  assert(v <= staticNbVars);
  for (; v < staticNbVars; v++) {
    checkErrorsOptimalSol[v] = myNone;
  }
  fclose(fp_in);

  // bool propValue=propagateValue(clauses);
  // assert(propValue);
  if (!checkErrorsPropagateValue(clauses)) return false;
  return true;
}

bool Solver::checkErrorsVerifyCore(const LocalCore& core) {
  if (UB != checkErrorsOptimalObj + 1) {
    return true;
  }
  bool premis = true;
  int64_t falseWeight = 0;
  const vec<Lit>& reasons = core.reasons;
  for (int i = 0; i < reasons.size(); i++) {
    if (checkErrorsOptimalSol[var(reasons[i])] ^ sign(reasons[i]) == myTrue) {
      premis = false;
      break;
    }
  }
  if (premis) {
    const vec<coreLit>& coreLits = core.coreLits;
    for (int i = 0; i < coreLits.size(); i++) {
      if (checkErrorsOptimalSol[var(coreLits[i].lit)] ^
          sign(coreLits[i].lit) == myFalse) {
        falseWeight += coreLits[i].weight;
      }
    }
    return falseWeight >= core.weight;
  }
  return true;
}

bool Solver::checkErrorsVerifyClause(CRef cr) {
  if (UB != checkErrorsOptimalObj + 1) {
    return true;
  }
  Clause& c = ca[cr];
  bool haveDynVar = false;
  for (int j = 0; j < c.size(); j++)
    if (dynVar(var(c[j]))) {
      haveDynVar = true;
      break;
    }
  if (haveDynVar) {
    checkErrorsOptimalSol.growTo(nVars());
    for (Var v = staticNbVars; v < nVars(); v++) {
      checkErrorsOptimalSol[v] = myNone;
    }
    if (!checkErrorsPropagateValue(PBC)) {
      return false;
    }
  }
  bool sat = false;
  for (int j = 0; j < c.size(); j++) {
    if (checkErrorsOptimalSol[var(c[j])] ^ sign(c[j]) == myTrue) {
      sat = true;
      break;
    }
  }
  return sat;
}
