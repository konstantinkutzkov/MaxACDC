/****************************************************************************************[Dimacs.h]
Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
Copyright (c) 2007-2010, Niklas Sorensson

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
**************************************************************************************************/

#ifndef Minisat_Dimacs_h
#define Minisat_Dimacs_h

#include <stdio.h>

#include "core/SolverTypes.h"
#include "utils/ParseUtils.h"

namespace Minisat {

template <class B>
static uint64_t readWcnfWeight(B& in) {
  skipWhitespace(in);
  if (*in == '+') ++in;
  if (*in < '0' || *in > '9') {
    fprintf(stderr, "Expected a nonnegative WCNF weight.\n");
    exit(3);
  }
  uint64_t value = 0;
  while (*in >= '0' && *in <= '9') {
    const unsigned digit = *in - '0';
    if (value > (UINT64_MAX - digit) / 10) {
      fprintf(stderr, "WCNF weight exceeds the 64-bit input range.\n");
      exit(3);
    }
    value = value * 10 + digit;
    ++in;
  }
  return value;
}

// The optional top weight must be on the header line, including for CRLF input.
template <class B>
static uint64_t readWcnfTop(B& in) {
  while (*in == ' ' || *in == '\t') ++in;
  if (*in == '\r' || *in == '\n' || *in == EOF) return 0;
  return readWcnfWeight(in);
}

// The native unweighted API uses unsigned clause weights. Compare the original
// 64-bit values first. Only the hard marker needs an internal representation.
static inline unsigned nativeWcnfTop(uint64_t top) {
  return top > UINT_MAX ? UINT_MAX : static_cast<unsigned>(top);
}

template <class B>
static unsigned readUnweightedClauseWeight(B& in, uint64_t top) {
  const uint64_t weight = readWcnfWeight(in);
  if (top && weight >= top) return nativeWcnfTop(top);
  if (weight != 1) {
    fprintf(stderr, "Expected a unit-weight soft clause in unweighted WCNF.\n");
    exit(3);
  }
  return 1;
}

//=================================================================================================
// DIMACS Parser:

template <class B, class Solver>
static void readClause(B& in, Solver& S, vec<Lit>& lits, uint64_t top, unsigned& weight) {
  int parsed_lit, var;
  lits.clear();
  if (S.instanceType != 0)
    weight = readUnweightedClauseWeight(in, top);
  else
    weight = 1;
  for (;;) {
    parsed_lit = parseInt(in);
    if (parsed_lit == 0) break;
    var = abs(parsed_lit) - 1;
    while (var >= S.nVars()) S.newVar();
    lits.push((parsed_lit > 0) ? mkLit(var) : ~mkLit(var));
  }
}

template <class B, class Solver>
static void readClause_new(B& in, Solver& S, vec<Lit>& lits) {
  int parsed_lit, var;
  lits.clear();
  for (;;) {
    parsed_lit = parseInt(in);
    if (parsed_lit == 0) break;
    var = abs(parsed_lit) - 1;
    while (var >= S.nVars()) S.newVar();
    lits.push((parsed_lit > 0) ? mkLit(var) : ~mkLit(var));
  }
}

// The search treats UB as exclusive. Before there is a model, cost equal
// to the sum of all soft weights must still be feasible, including zero.
static inline void addInputSoftWeight(int64_t& total, unsigned weight) {
  if (total >= INT64_MAX - (int64_t)weight) {
    fprintf(stderr, "Input objective exceeds representable exclusive cost bound.\n");
    exit(3);
  }
  total += weight;
}

// Format pre-2022
template <class B, class Solver>
static void parse_DIMACS_old(B& in, Solver& S) {
  vec<Lit> lits;
  uint64_t top = 0;
  int vars = 0;
  int clauses = 0;
  int cnt = 0;
  assert(*in == 'p');
  if (eagerMatch(in, "p cnf")) {
    vars = parseInt(in);
    clauses = parseInt(in);
    S.hardWeight = 0;
    S.instanceType = 0;
    S.nbOriVars = vars;
    S.totalWeight = 0;
    S.nbInputSoftClauses = 0;
  } else if (eagerMatch(in, "wcnf")) {
    vars = parseInt(in);
    clauses = parseInt(in);
    top = readWcnfTop(in);
    S.hardWeight = nativeWcnfTop(top);
    S.instanceType = 1;
    S.nbOriVars = vars;
    S.nbOrignalVars = vars;
    S.UB = S.hardWeight == 0 ? INT64_MAX : S.hardWeight;
    S.totalWeight = 0;
    S.nbInputSoftClauses = 0;
  } else
    printf("PARSE ERROR! Unexpected char: %c\n", *in), exit(3);
  while (true) {
    skipWhitespace(in);
    if (*in == EOF)
      break;
    else if (*in == 'c' || *in == 'p')
      skipLine(in);
    else {
      cnt++;
      unsigned weight;
      readClause(in, S, lits, top, weight);
      S.addClause_(lits, weight);
      if (S.hardWeight == 0 ||
          weight < S.hardWeight) {  // if this is a soft clause
        S.nbInputSoftClauses++;
        addInputSoftWeight(S.totalWeight, weight);  // if hardWeight==0, all clauses are soft
      }
    }
  }
  if (S.instanceType == 1 && S.hardWeight == 0) S.UB = S.totalWeight + 1;
  if (vars != S.nVars())
    fprintf(stderr,
            "WARNING! DIMACS header mismatch: wrong number of variables.\n");
  if (cnt != clauses)
    fprintf(stderr,
            "WARNING! DIMACS header mismatch: wrong number of clauses.\n");
}

// Format post-2022
// Line p wcnf x y z is not prent
// Hard clauses start with h
template <class B, class Solver>
static void parse_DIMACS_new(B& in, Solver& S) {
  vec<Lit> lits;
  //   int vars = 0;
  // int clauses = 0;
  // int cnt = 0;
  S.instanceType = 0;
  S.totalWeight = 0;
  S.nbInputSoftClauses = 0;
  S.hardWeight = INT_MAX;

  for (;;) {
    skipWhitespace(in);
    if (*in == EOF)
      break;
    else if (*in == 'c')
      skipLine(in);
    else {
      // cnt++;
      unsigned weight;
      if (*in == 'h') {
        S.instanceType = 1;
        weight = S.hardWeight;
        ++in;
      } else {
        weight = parseInt(in);
        assert(weight == 1);
        S.nbInputSoftClauses++;
        addInputSoftWeight(S.totalWeight, weight);
      }
      skipWhitespace(in);
      readClause_new(in, S, lits);
      assert(weight > 0);
      S.addClause_(lits, weight);
    }
  }
  S.UB = S.totalWeight + 1;
  S.nbOriVars = S.nVars();
  S.nbOrignalVars = S.nVars();
}

// Inserts problem into solver.
//
template <class Solver>
static void parse_DIMACS(gzFile input_stream, Solver& S) {
  StreamBuffer in(input_stream);
  for (;;) {
    skipWhitespace(in);
    if (*in == EOF)
      break;
    else if (*in == 'p') {
      parse_DIMACS_old(in, S);
      break;
    } else if (*in == 'h' || *in == '-' || (*in >= '0' && *in <= '9')) {
      parse_DIMACS_new(in, S);
      break;
    } else if (*in == 'c')
      skipLine(in);
  }
}

//=================================================================================================

template <class B, class Solver>
static void simple_readClause(B& in, Solver& S, vec<Lit>& lits) {
  int parsed_lit, var;
  lits.clear();
  for (;;) {
    parsed_lit = parseInt(in);
    if (parsed_lit == 0) break;
    var = abs(parsed_lit) - 1;
    lits.push((parsed_lit > 0) ? mkLit(var) : ~mkLit(var));
  }
}

//=================================================================================================
template <class B, class Solver>
static void check_solution_DIMACS_main(B& in, Solver& S) {
  int vars = 0;
  int clauses = 0;
  int cnt = 0, unsatcnt = 0;
  unsigned cost = 0;
  bool newFormat = true;
  uint64_t top = 0;
  S.hardWeight = INT_MAX;
  S.instanceType = 1;
  for (;;) {
    skipWhitespace(in);
    if (*in == EOF)
      break;
    else if (*in == 'p') {
      if (eagerMatch(in, "p cnf")) {
        vars = parseInt(in);
        clauses = parseInt(in);
        S.hardWeight = 0;
        S.instanceType = 0;
        newFormat = false;
      } else if (eagerMatch(in, "wcnf")) {
        vars = parseInt(in);
        clauses = parseInt(in);
        top = readWcnfTop(in);
        S.hardWeight = nativeWcnfTop(top);
        S.instanceType = 1;
        newFormat = false;
      } else {
        printf("c PARSE ERROR! Unexpected char: %c\n", *in), exit(3);
      }
    } else if (*in == 'c' || *in == 'p')
      skipLine(in);
    else {
      cnt++;
      int parsed_lit, var;
      bool ok = false;
      unsigned weight;
      vec<Lit> lits;
      if (S.instanceType != 0) {
        skipWhitespace(in);
        if (newFormat && *in == 'h') {
          weight = S.hardWeight;
          ++in;
        } else if (!newFormat) {
          weight = readUnweightedClauseWeight(in, top);
        } else
          weight = parseInt(in);
      } else
        weight = 1;
      lits.clear();
      for (;;) {
        parsed_lit = parseInt(in);
        if (parsed_lit == 0) break;  //{printf("\n"); break;}
        var = abs(parsed_lit) - 1;
        lits.push((parsed_lit > 0) ? mkLit(var) : ~mkLit(var));
        // printf("%d ", parsed_lit);
        if ((parsed_lit > 0 && S.model[var] == l_True) ||
            (parsed_lit < 0 && S.model[var] == l_False))
          ok = true;
      }
      if (!ok) {
        if (S.instanceType == 0)
          cost += weight;
        else if (S.hardWeight > 0 && weight >= S.hardWeight) {
          printf("c hard clause %d is not satisfied\n", cnt);
          unsatcnt++;
          for (int i = 0; i < lits.size(); i++) printf("%d ", toInt(lits[i]));
          printf("\n");
          break;
        } else
          cost += weight;
      }
    }
  }
  if (!newFormat && cnt != clauses)
    printf(
        "c WARNING! DIMACS header mismatch: wrong number of clauses. %d %d "
        "%d\n",
        cnt, clauses, vars);
  else if (unsatcnt == 0) {
    if (cost == S.optimal)
      printf(
          "c solution checked against the original DIMACS file with correct "
          "cost %u over the total cost %" PRIu64 "\n",
          cost, S.totalWeight);
    else {
      printf(
          "c solution checked against the original DIMACS file with wrong "
          "cost\n");
      printf("c real cost : %u, solution cost : %" PRIu64 "\n", cost,
             S.solutionCost);
      assert(cost == S.optimal);
    }
  } else {
    printf("c solution infeasible with %d unsat hard clauses\n", unsatcnt);
    assert(unsatcnt == 0);
  }
}

template <class Solver>
static void check_solution_DIMACS(gzFile input_stream, Solver& S) {
  StreamBuffer in(input_stream);
  check_solution_DIMACS_main(in, S);
}

//=================================================================================================
}  // namespace Minisat

#endif
