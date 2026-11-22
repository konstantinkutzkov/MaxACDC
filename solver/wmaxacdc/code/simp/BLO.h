/****************************************************************************************[BLO.h]
This file includes the Boolean lexicographic optimization (BLO) related
functions, which were implemented by Jialu Zhang (jialu.zhang@u-picardie.fr).
Reference:
[1] J. Marques-Silva, J. Argelich, A. Graça, and I. Lynce, “Boolean
lexicographic optimization: algorithms & applications,” Ann Math Artif Intell,
vol. 62, no. 3–4, pp. 317–343, July 2011, doi: 10.1007/s10472-011-9233-2.
************************************************************************************************

MiniSat -- Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
        Copyright (c) 2007-2010, Niklas Sorensson

Chanseok Oh's MiniSat Patch Series -- Copyright (c) 2015, Chanseok Oh

Maple_LCM, Based on MapleCOMSPS_DRUP --Copyright (c) 2017, Mao Luo, Chu-Min LI,
Fan Xiao: implementing a learnt clause minimisation approach Reference: M. Luo,
C.-M. Li, F. Xiao, F. Manya, and Z. L. , “An effective learnt clause
minimization approach for cdcl sat solvers,” in IJCAI-2017, 2017, pp.703-711.

Maple_CM, Based on Maple_LCM --Copyright (c) 2018, Chu-Min LI, Mao Luo, Fan
Xiao: implementing a clause minimisation approach.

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

#ifndef Minisat_BLO_H
#define Minisat_BLO_H

#include <stdio.h>

#include "core/Dimacs.h"
#include "core/SolverTypes.h"
#include "utils/ParseUtils.h"

namespace Minisat {

template <class Solver>
class BMOParser : public Parser<Solver> {
 protected:
  bool skip_soft_;                // Discard soft clauses when parsing.
  WeightType min_harden_weight_;  // Weights larger than or equal to this value
                                  // will be hardened.
  int max_var_id_ = INT32_MIN;

 public:
  BMOParser(Solver& solver, const char* inst_file, WeightType min_harden_weight,
            bool skip_soft = false)
      : Parser<Solver>(solver, inst_file),
        skip_soft_(skip_soft),
        min_harden_weight_(min_harden_weight) {}
  ~BMOParser() {}

 protected:
  virtual void onParseVar(int var) override {
    if (var > max_var_id_) max_var_id_ = var;
  }

  virtual void onParseHardClause(vec<Lit>& lits, int64_t weight) override {
    createVarsInSolver();
    this->solver_.addClause_(lits, weight);
  }

  virtual void onParseSoftClause(vec<Lit>& lits, int64_t weight) override {
    if (weight >= min_harden_weight_) {
      // Harden the soft clause if its weight is larger than or equal to the
      // minimum harden weight.
      createVarsInSolver();
      this->solver_.addClause_(lits, INT64_MAX);
    } else if (!skip_soft_) {
      // Only add the soft clause if we want to solve the instance as
      createVarsInSolver();
      this->solver_.addClause_(lits, weight);
      this->solver_.totalWeight += weight;
    }
  }

 private:
  void createVarsInSolver() {
    while (max_var_id_ >= this->solver_.nVars()) {
      this->solver_.newVar();
    }
    max_var_id_ = INT32_MIN;
  }
};

}  // namespace Minisat

#endif  // Minisat_BLO_H
