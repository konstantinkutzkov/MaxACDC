/************************************************************************************************
Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
Copyright (c) 2007,      Niklas Sorensson

Copyright (c) 2017, Mao Luo, Chu-Min LI, Fan Xiao: implementing a learnt clause
minimisation approach Reference: M. Luo, C.-M. Li, F. Xiao, F. Manya, and Z. L.
, “An effective learnt clause minimization approach for cdcl sat solvers,” in
IJCAI-2017, 2017, pp.703-711.

Maple_CM, Based on Maple_LCM --Copyright (c) 2018, Chu-Min LI, Mao Luo, Fan
Xiao: implementing a clause minimisation approach.

Copyright (c) 2025 Jialu Zhang: format the logging information.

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

#include <iomanip>
#include <iostream>

#include "core/PrintFlags.h"
#include "core/Solver.h"
#include "utils/System.h"

using namespace Minisat;
using namespace std;

template <typename A, typename B>
double safeDivide(A a, B b) {
  if (b == 0) {
    return 0.0;
  }
  return (double)a / (double)b;
}

void Solver::printSummaryStat() {
  const ios::fmtflags old_flags = cout.flags();
  const streamsize old_precision = cout.precision();

  double cpu_time = cpuTime();
  double mem_used = memUsedPeak();
  int dynamic_vars = nVars() - staticNbVars;

  double softConflRate = safeDivide(softConflicts, conflicts) * 100.0;
  double lk_succ_rate = safeDivide(nbLKsuccess, LOOKAHEAD) * 100.0;
  double lk_prop_rate = safeDivide(lk_propagations, propagations) * 100.0;
  double rand_dec_rate = safeDivide(rnd_decisions, decisions) * 100.0;
  double del_conf_lits_rate =
      safeDivide(max_literals - tot_literals, max_literals) * 100.0;
  double s_prop_rate = safeDivide(s_propagations, propagations) * 100.0;
  double mult_lk_succ_rate =
      safeDivide(LOOKAHEAD_MULTILOCKS_SUCCS, LOOKAHEAD_MULTILOCKS) * 100.0;

  double mult_cores_ratio =
      safeDivide(LOOKAHEAD_MULTILOCKS_MULTICORES, LOOKAHEAD_MULTILOCKS);
  double conflicts_per_sec = safeDivide(conflicts, cpu_time);
  double decisions_per_sec = safeDivide(decisions, cpu_time);
  double propagations_per_sec = safeDivide(propagations, cpu_time);
  double avg_conf_len = safeDivide(tot_literals, conflicts);
  double avg_soft_conf_len = safeDivide(softLiterals, softConflicts);
  double avg_hard_conf_len =
      safeDivide(tot_literals - softLiterals, conflicts - softConflicts);

  cout << "c nbLK: " << LOOKAHEAD << ", nbSuccLK: " << nbLKsuccess << "("
       << lk_succ_rate << "%), nbLKup: " << lk_propagations << "("
       << lk_prop_rate << "%), hardens " << nbHardens << " (fixed "
       << fixedByHardens << "), dynVars " << dynamic_vars
       << ", shorten: " << nbSavedLits << endl;

  cout << "c restarts              : " << starts << endl;
  cout << "c conflicts             : " << conflicts << " (" << conflicts_per_sec
       << " /sec)" << endl;
  cout << "c decisions             : " << decisions << " (" << rand_dec_rate
       << "% random) (" << decisions_per_sec << " /sec)" << endl;
  cout << "c propagations          : " << propagations << " ("
       << propagations_per_sec << " /sec)" << endl;
  cout << "c conflict literals     : " << tot_literals << " ("
       << del_conf_lits_rate << "% deleted)" << endl;
  cout << "c Memory used           : " << mem_used << " MB" << endl;
  cout << "c CPU time              : " << cpu_time << " s" << endl;
  cout << "c nbSimplifyAll         : " << nbSimplifyAll << endl;
  cout << "c s_propagations        : " << s_propagations << endl;
  cout << "c s_cost_ratio          : " << s_prop_rate << "%" << endl;
  cout << "c nbGrbgCllct           : " << nbGrbgCllct << endl;
  cout << "c LA cost without inference: " << nonInferenceCost << endl;
  cout << "c LA cost update        : " << updateCost << endl;
  cout << "c LA execution          : " << LOOKAHEAD << " (" << nbLKsuccess
       << " succs (" << lk_succ_rate << "%)) (" << REDO_LOOKAHEAD << " redo)"
       << endl;
  cout << "c LAM execution         : " << LOOKAHEAD_MULTILOCKS << " ("
       << LOOKAHEAD_MULTILOCKS_SUCCS << " succs (" << mult_lk_succ_rate
       << "%)) (" << LOOKAHEAD_MULTILOCKS_MULTICORES << " cores found ("
       << mult_cores_ratio << ")) (" << LOOKAHEAD_MULTILOCKS_SKIP << " skip)"
       << endl;
#ifdef analyzeRunRimes
  cout << "c SLA time              : " << SECOND_LOOKAHEAD_TIME << " s" << endl;
#endif
  cout << "c lk_ticks              : " << lk_ticks << endl;
  cout << "c lk_ticks_unlock       : " << lk_ticks_unlock << endl;
  cout << "c s_ticks               : " << s_ticks << endl;
  cout << "c ticks                 : " << ticks << endl;

#ifdef printBackWardSubsumeData
  float rate1, rate2;
  if (allsbsm == 0) {
    rate1 = 0;
    rate2 = 0;
  } else {
    rate1 = (float)(sbsmTtlg) / (allsbsm);
    rate2 = (float)(sbsmAbsFail) / (allsbsm);
  }
  cout << "c allsbsm              : " << allsbsm << ", sbsmTtlg " << sbsmTtlg
       << "(" << rate1 << "), sbsmAbsFail " << sbsmAbsFail << "(" << rate2
       << "), smeq " << smeq << ", sbsmTime " << totalsbsmTime << " s, s_ticks "
       << s_ticks << endl;
#endif
  // Skip printing formatted statistics if verbosity is 0.
  if (verbosity == 0) {
    cout.flags(old_flags);
    cout.precision(old_precision);
    return;
  }

  // Print formatted statistics for better future analysis.
  uint64_t total_ticks = totalTicks();
  cout << scientific << setprecision(4);
  cout << "c Formatted Statistics: ";
  cout << "restarts=" << starts << " ";
  cout << "conflicts=" << conflicts << " ";
  cout << "soft_conf=" << softConflicts << " ";
  cout << "soft_conf(%)=" << softConflRate << " ";
  cout << "hard_conf=" << conflicts - softConflicts << " ";
  cout << "hard_conf(%)=" << 100.0 - softConflRate << " ";
  cout << "conf_lits=" << tot_literals << " ";
  cout << "soft_lits=" << softLiterals << " ";
  cout << "hard_lits=" << tot_literals - softLiterals << " ";
  cout << "avg_conf_len=" << avg_conf_len << " ";
  cout << "avg_s_conf_len=" << avg_soft_conf_len << " ";
  cout << "avg_h_conf_len=" << avg_hard_conf_len << " ";
  cout << "decisions=" << decisions << " ";
  cout << "propagations=" << propagations << " ";
  cout << "hardens_num=" << nbHardens << " ";
  cout << "hardens_fixed=" << fixedByHardens << " ";
  cout << "dynVars=" << dynamic_vars << " ";
  cout << "CPU_time=" << cpu_time << " ";
  cout << "Mem_used=" << mem_used << " ";
  cout << "nb_simp=" << nbSimplifyAll << " ";
  cout << "s_prop=" << s_propagations << " ";
  cout << "s_prop(%)=" << s_prop_rate << " ";
  cout << "nbGrbgCllct=" << nbGrbgCllct << " ";
  cout << "LA_num=" << LOOKAHEAD << " ";
  cout << "LA_succs=" << nbLKsuccess << " ";
  cout << "LA_succ(%)=" << lk_succ_rate << " ";
  cout << "LA_redo=" << REDO_LOOKAHEAD << " ";
  cout << "LA_prop=" << lk_propagations << " ";
  cout << "LA_prop(%)=" << lk_prop_rate << " ";
  cout << "LAM_num=" << LOOKAHEAD_MULTILOCKS << " ";
  cout << "LAM_succs=" << LOOKAHEAD_MULTILOCKS_SUCCS << " ";
  cout << "LAM_succ(%)=" << mult_lk_succ_rate << " ";
  cout << "LAM_cores=" << LOOKAHEAD_MULTILOCKS_MULTICORES << " ";
  cout << "LAM_cores_rat=" << mult_cores_ratio << " ";
  cout << "LAM_skip=" << LOOKAHEAD_MULTILOCKS_SKIP << " ";
#ifdef analyzeRunRimes
  cout << "LAM_time=" << SECOND_LOOKAHEAD_TIME << " ";
#endif
  cout << "lk_ticks=" << static_cast<double>(lk_ticks) << " ";
  cout << "s_ticks=" << static_cast<double>(s_ticks) << " ";
  cout << "ticks=" << static_cast<double>(ticks) << " ";
  cout << "avg_core_weight=" << avgCoreWeight.mean() << " ";
  cout << "avg_core_size=" << avgCoreSize.mean() << " ";
  cout << "core_num=" << avgCoreSize.count() << " ";
  cout << "lk_ticks(%)=" << safeDivide(lk_ticks, total_ticks) * 100 << " ";
  cout << "lk_ticks_unlock(%)="
       << safeDivide(lk_ticks_unlock, total_ticks) * 100 << " ";
  cout << "s_ticks(%)=" << safeDivide(s_ticks, total_ticks) * 100 << " ";
  cout << "ticks(%)=" << safeDivide(ticks, total_ticks) * 100 << " ";
  cout << "total_ticks=" << total_ticks << " ";
  cout << endl;

  cout.flags(old_flags);
  cout.precision(old_precision);
}
