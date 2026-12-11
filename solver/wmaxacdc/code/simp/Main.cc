/*****************************************************************************************[Main.cc]
Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
Copyright (c) 2007,      Niklas Sorensson

Copyright (c) 2017, Mao Luo, Chu-Min LI, Fan Xiao: implementing a learnt clause
minimisation approach Reference: M. Luo, C.-M. Li, F. Xiao, F. Manya, and Z. L.
, “An effective learnt clause minimization approach for cdcl sat solvers,” in
IJCAI-2017, 2017, pp.703-711.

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

#include <algorithm>
#include <string>
#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>  // WMaxACDC (C41): write() and alarm() in the signal handlers
#include <zlib.h>

#include <iostream>

#include "core/Dimacs.h"
#include "core/PrintFlags.h"
#include "simp/BLO.h"
#include "simp/LowDegreeInput.h"
#include "simp/SimpSolver.h"
#include "utils/Logger.h"
#include "utils/Options.h"
#include "utils/ParseUtils.h"
#include "utils/System.h"

using namespace Minisat;
using namespace std;

static Solver* kBaseSolver;

// WMaxACDC (C41, step 2): the encoder's switches, as MaxACDC's, read in main
// and given to every solver by initialSolver.
struct EncSettings {
  bool on = false, lazy = false, lazyPreLk = false, lazyLk = false, lazyLkProp = false;
  bool lazyPreProp = false, lazyBin = false, lazyLift = false, lazySwap = false, lkOrder = false, lkCache = false;
  bool lazyOnConflict = false, lazyPolish = false, lazySattimePure = false;
  bool dump = false, orderDelay = false, gateHardOnly = false;
  bool ns = false, delayMaxacdc = false, orientShort = false;
  double budget = 0, nsBudget = 0;
  int maxDelay = -1, orderDegree = 0, maxTerms = 12;
  int lazyPromote = 0, lazyPromoteCap = 64;
  int measure = 0;     // C47 step 2: -acdc-budget-measure
  bool dedup = false;  // C47 step 2: -acdc-dedup
  int escTicks = 1000000000;  // C51: -acdc-esc-ticks
  double minSoftPct = 1.0;    // -acdc-min-soft-pct: minimum 100 * S / V to enable ACDC
};
static EncSettings kEnc;

static void disableAcdcSettings(SimpSolver& solver) {
  kEnc.on = false;
  kEnc.lazy = false;
  kEnc.lazyPreLk = false;
  kEnc.lazyLk = false;
  kEnc.lazyLkProp = false;
  kEnc.lazyPreProp = false;
  kEnc.lazyBin = false;
  kEnc.lazyLift = false;
  kEnc.lazySwap = false;
  kEnc.lazyOnConflict = false;
  kEnc.lazyPolish = false;
  kEnc.lazySattimePure = false;
  kEnc.lkOrder = false;
  kEnc.lkCache = false;
  kEnc.lazyPromote = 0;
  solver.encOn = false;
  solver.encLazy = false;
  solver.encLazyPreLk = false;
  solver.encLazyLk = false;
  solver.encLazyLkProp = false;
  solver.encLazyPreProp = false;
  solver.encLazyBin = false;
  solver.encLazyLift = false;
  solver.encLazySwap = false;
  solver.encLazyOnConflict = false;
  solver.encLazyPolish = false;
  solver.encLazySattimePure = false;
  solver.acdcLkCache = false;
  solver.acdcLkValidHeap = false;
  solver.encLazyPromote = 0;
}
// Terminate by notifying the solver and back out gracefully. This is mainly to
// have a test-case for this feature of the Solver as it may take longer than an
// immediate call to '_exit()'.
// static void SIGINT_interrupt(int signum) { kBaseSolver->interrupt(); }

// Note that '_exit()' rather than 'exit()' has to be used. The reason is that
// 'exit()' calls destructors and may cause deadlocks if a malloc/free function
// happens to be running (these functions are guarded by locks for multithreaded
// use).
// WMaxACDC (C41, 21 Nov; as MaxACDC, C21): this report ran inside the signal
// handler, where printf and the statistics are not safe. It now runs from
// search() at the top of its loop, a safe point, through Solver::onStop. Its
// output is the same as before, and it is flushed, since _exit() does not
// flush.
static void interruptedExit() {
  printf("\n");
  printf("c *** INTERRUPTED ***\n");
  printf("\nc =======================================================\n");
  kBaseSolver->printSummaryStat();
  printf("\n");
  printf("c *** INTERRUPTED ***\n");
  if (kBaseSolver->encRan) {
    if (kBaseSolver->encLazy)
      kBaseSolver->lazyPrint();
    else
      kBaseSolver->encPrint();  // WMaxACDC (C41, step 2)
  }
  fflush(stdout);
  _exit(1);
}

// WMaxACDC (C41; as MaxACDC, C21): the end of a run outside the search
// (parsing, preprocessing, the local search, the root steps), with
// async-signal-safe calls only and without the statistics. Output that stdio
// still holds is lost then; o and LB lines are flushed when printed.
static void SIGINT_now(int) {
  static const char msg[] =
      "\nc *** INTERRUPTED *** (outside the search; no statistics)\n";
  if (write(STDOUT_FILENO, msg, sizeof msg - 1) < 0) {
  }
  _exit(1);
}

// WMaxACDC (C41; as MaxACDC, C21): the first SIGINT, SIGXCPU or SIGTERM asks
// search() to stop at its next safe point and starts a 10-second alarm
// (SIGINT_now). A repeated SIGINT or SIGTERM ends the run at once; a repeated
// SIGXCPU is ignored, since some systems send one every second after the soft
// limit. Between the solvers of the lexicographic stages there is no solver to
// ask, and the run ends at once.
static void SIGINT_stop(int signum) {
  if (kBaseSolver == nullptr) SIGINT_now(signum);
  if (!kBaseSolver->stopRequested) {
    kBaseSolver->stopRequested = 1;
    alarm(10);
    return;
  }
  if (signum != SIGXCPU) SIGINT_now(signum);
}

void initialSolver(SimpSolver& solver, bool pre, int verb, bool drup = false,
                   const char* drup_file = nullptr,
                   WeightType user_init_ub = INT64_MAX,
                   WeightType user_init_lb = 0) {
  // Set some solver options:
  solver.onStop = interruptedExit;  // WMaxACDC (C41): the report, at the next safe point of the search
  kBaseSolver = &solver;
  solver.verbosity = verb;
  // WMaxACDC (C41, step 2): the encoder's switches
  solver.encOn = kEnc.on;
  solver.encLazy = kEnc.lazy;
  solver.encLazyPreLk = kEnc.lazyPreLk;
  solver.encLazyLk = kEnc.lazyLk || kEnc.lazyLkProp;
  solver.encLazyLkProp = kEnc.lazyLkProp;
  solver.encLazyPreProp = kEnc.lazyPreProp;
  solver.encLazyBin = kEnc.lazyBin;
  solver.encLazyLift = kEnc.lazyLift;
  solver.encLazySwap = kEnc.lazySwap;
  solver.encLazyOnConflict = kEnc.lazyOnConflict;
  solver.encLazyPolish = kEnc.lazyPolish;
  solver.encLazySattimePure = kEnc.lazySattimePure;
  solver.acdcLkCache = kEnc.lkCache;
  solver.acdcLkValidHeap = kEnc.lkCache || kEnc.lkOrder;
  solver.encLazyPromote = kEnc.lazyPromote;
  solver.encLazyPromoteCap = kEnc.lazyPromoteCap;
  solver.encDump = kEnc.dump;
  solver.encBudget = kEnc.budget;
  solver.encMaxDelay = kEnc.maxDelay;
  solver.encOrderDelay = kEnc.orderDelay;
  solver.encOrderDegree = kEnc.orderDegree;
  solver.encGateHardOnly = kEnc.gateHardOnly;
  solver.encNs = kEnc.ns;
  solver.encNsBudget = kEnc.nsBudget;
  solver.encDelayMaxacdc = kEnc.delayMaxacdc;
  solver.encOrientShort = kEnc.orientShort;
  solver.encMaxTerms = kEnc.maxTerms;
  solver.encMeasure = kEnc.measure;  // C47 step 2
  solver.encDedup = kEnc.dedup;
  solver.encEscTicksMax = (uint64_t)kEnc.escTicks;  // C51

  if (!pre) {
    solver.eliminate(true);
  }

  solver.parsing = true;
  if (drup && strlen(drup_file)) {
    solver.drup_file = strlen(drup_file) ? fopen(drup_file, "wb") : stdout;
    if (solver.drup_file == NULL) {
      solver.drup_file = stdout;
      printf("c Error opening %s for write.\n", (const char*)drup_file);
    }
    printf("c DRUP proof generation: %s\n",
           solver.drup_file == stdout ? "stdout" : drup_file);
  }

  solver.initUB = user_init_ub;
  solver.initLB = user_init_lb;
  Log(verb, Log::Info) << "c initial UB: " << solver.initUB << std::endl;
  Log(verb, Log::Info) << "c initial LB: " << solver.initLB << std::endl;

  if (solver.initUB < INT64_MAX) {
    solver.initUB--;
  }
}

enum ResultType { UNKNOWN = 0, UNSAT = 2, OPTIMUM = 3 };

void parseInstance(SimpSolver& solver, Parser<SimpSolver>* parser) {
#ifdef analyzeRunRimes
  double initial_time = cpuTime();
#endif

  if (!parser->isOK()) {
    printf("c ERROR! Could not open input file.\n");
    printf("\ns UNKNOWN\n");
    exit(0);
  }

  parser->parse_DIMACS();
  parser->closeFile();

  // Print statistics of the original instance:
  if (solver.verbosity > 0) {
    printf("\nc ================== [ Problem Statistics ] =============\n");
    printf("c Number of variables:  %12d\n", solver.nVars());
    printf("c Number of clauses:    %12d\n", solver.nClauses());
  }

#ifdef analyzeRunRimes
  double parsed_time = cpuTime();
  if (solver.verbosity > 0) {
    printf("c Parse time:           %12.2f s\n", parsed_time - initial_time);
  }
#endif
}

ResultType simpleSolve(SimpSolver& solver) {
#ifdef analyzeRunRimes
  double parsed_time = cpuTime();
#endif
  // Perform simplification:
  solver.parsing = false;
  solver.setFrozenVars();
  solver.eliminate(true);
#ifdef analyzeRunRimes
  double simplified_time = cpuTime();
  if (solver.verbosity > 0) {
    printf("c Simplification time:  %12.2f s\n\n",
           simplified_time - parsed_time);
  }
#endif
  if (!solver.okay()) {
    // Instance is solved during simplification:
    printf("c======================================================\n");
    printf("c Solved by simplification\n");
    solver.printSummaryStat();
    printf("\n");
    return UNSAT;
  }

  // Search for a model by calling the solver:
  vec<Lit> dummy;
  lbool ret = solver.solveLimited(dummy);
  solver.printSummaryStat();
  printf("\n");
  if (solver.encRan) {
    if (solver.encLazy)
      solver.lazyPrint();
    else
      solver.encPrint();  // WMaxACDC (C41, step 2)
  }
  if (ret == l_False) {
    return UNSAT;
  } else if (solver.feasible && ret == l_True) {
    return OPTIMUM;
  }

  return UNKNOWN;
}

SimpSolver* createSolverInstance() {
  SimpSolver* solver = new SimpSolver();
  if (solver == NULL) {
    printf("c ERROR! Could not create solver object.\n");
    exit(1);
  }
  return solver;
}

SimpSolver* checkOrCreateBLOInstance(SimpSolver* solver, const char* inst_file,
                                     bool pre, int verb, bool drup,
                                     const char* drup_file,
                                     WeightType user_init_ub,
                                     WeightType user_init_lb,
                                     const LowDegreeInput* projected) {
  vec<WeightType> bmo_layers;
  if (solver->isBMOInstance(bmo_layers)) {
    printf("c Detected instance is a BMO instance with %d layers.\n",
           bmo_layers.size());
    vec<WeightType> harden_weights;
    WeightType min_harden_weight = INT64_MAX;
    // Try to harden from the largest weight to the second smallest weight.
    for (int i = 0; i < bmo_layers.size() - 1; i++) {
      assert(bmo_layers[i] > 0);
      WeightType cur_weight = bmo_layers[i];

      Log(verb, Log::Info) << "c Try to harden layer " << i + 1
                           << " with min_harden_weight " << cur_weight << "."
                           << std::endl;

      kBaseSolver = nullptr;  // WMaxACDC (C41): no solver to ask until the next one exists
      delete solver;
      solver = createSolverInstance();
      initialSolver(*solver, pre, 0);
      solver->isBMOHardenMode = true;
      if (projected) {
        projected->install(*solver, cur_weight, true);
      } else {
        BMOParser<SimpSolver> bmo_parser(*solver, inst_file, cur_weight, true);
        parseInstance(*solver, &bmo_parser);
      }
      ResultType result = simpleSolve(*solver);
      if (result == UNSAT) {
        Log(verb, Log::Info)
            << "c UNSAT after hardening layer " << i + 1 << "." << std::endl;
        break;
      } else if (result == OPTIMUM) {
        Log(verb, Log::Info)
            << "c Successfully hardened layer " << i + 1 << "." << std::endl;
        if (min_harden_weight > cur_weight) {
          min_harden_weight = cur_weight;
        }
      } else {
        Log(verb, Log::Info)
            << "c UNKNOWN after hardening layer " << i + 1 << "." << std::endl;
        printf("\ns UNKNOWN\n");
        exit(0);
      }
    }
    Log(verb, Log::Info) << "c Finish HARDENING, min_harden_weight "
                         << min_harden_weight << "." << std::endl;
    // Recreate the solver with all the hardened weights.
    kBaseSolver = nullptr;  // WMaxACDC (C41): no solver to ask until the next one exists
    delete solver;
    solver = createSolverInstance();
    initialSolver(*solver, pre, verb, drup, drup_file, user_init_ub,
                  user_init_lb);

    if (projected) {
      projected->install(*solver, min_harden_weight);
    } else {
      BMOParser<SimpSolver> bmo_parser(*solver, inst_file, min_harden_weight);
      parseInstance(*solver, &bmo_parser);
    }
  }
  return solver;
}

void printResults(SimpSolver& solver, ResultType result) {
  if (result == OPTIMUM) {
    printf("\ns OPTIMUM FOUND\n");
    printf("v ");
#ifdef printFinalSolution
    for (int i = 0; i < solver.nbOriginalVars; i++) {
      printf(solver.model[i] == l_True ? "1" : "0");
    }
#endif
    printf("\n");
  } else if (result == UNSAT) {
    if (solver.initUB < INT64_MAX) {
      // For the input UB, we assume the previous solution is printed.
      printf(
          "c Could not improve the input UB. UB-1 is proved unsatisfiable\n");
      printf("\ns OPTIMUM FOUND\n");
    } else {
      printf("\ns UNSATISFIABLE\n");
    }
  } else {
    printf("\ns UNKNOWN\n");
  }

  if (solver.drup_file && result == UNSAT) {
#ifdef BIN_DRUP
    solver.binDRUP_flush(solver.drup_file);
    fputc('a', solver.drup_file);
    fputc(0, solver.drup_file);
#else
    fprintf(solver.drup_file, "0\n");
#endif
  }
  if (solver.drup_file && solver.drup_file != stdout) {
    fclose(solver.drup_file);
  }
}

int getReturnCode(SimpSolver& solver, ResultType result) {
  if (result == OPTIMUM) {
    return 30;
  } else if (result == UNSAT) {
    if (solver.initUB < INT64_MAX) {
      // Could not improve the input UB.
      return 30;
    } else {
      return 20;
    }
  } else if (result == UNKNOWN) {
    return 0;
  } else {
    return 0;
  }
}

void setResourceLimit(IntOption cpu_lim, IntOption mem_lim) {
  // Use signal handlers that forcibly quit until the solver will be able to
  // respond to interrupts:
  // WMaxACDC (C41; as MaxACDC, C21): the stop at a safe point, and the alarm
  // that ends a run outside the search.
  signal(SIGINT, SIGINT_stop);
  signal(SIGXCPU, SIGINT_stop);
  signal(SIGTERM, SIGINT_stop);
  signal(SIGALRM, SIGINT_now);
  // WMaxACDC (C41): SIGABRT keeps its default action. WMaxCDCL sent it to the
  // report of an interrupt, so a failed assertion (the default build checks
  // the final model) printed "c *** INTERRUPTED ***" and exited with 1, which
  // a runner reads as a timeout. Now it ends the run as a crash.

  // Set limit on CPU-time:
  if (cpu_lim != INT32_MAX) {
    rlimit rl;
    getrlimit(RLIMIT_CPU, &rl);
    if (rl.rlim_max == RLIM_INFINITY || (rlim_t)cpu_lim < rl.rlim_max) {
      rl.rlim_cur = cpu_lim;
      if (setrlimit(RLIMIT_CPU, &rl) == -1)
        printf("c WARNING! Could not set resource limit: CPU-time.\n");
    }
  }

  // Set limit on virtual memory:
  if (mem_lim != INT32_MAX) {
    rlim_t new_mem_lim = (rlim_t)mem_lim * 1024 * 1024;
    rlimit rl;
    getrlimit(RLIMIT_AS, &rl);
    if (rl.rlim_max == RLIM_INFINITY || new_mem_lim < rl.rlim_max) {
      rl.rlim_cur = new_mem_lim;
      if (setrlimit(RLIMIT_AS, &rl) == -1)
        printf("c WARNING! Could not set resource limit: Virtual memory.\n");
    }
  }
}

//=================================================================================================
// Main:

int main(int argc, char** argv) {
  try {
    setUsageHelp(
        "USAGE: %s [options] <input-file> \n\n  where input may be either in "
        "plain or gzipped DIMACS.\n");
    printf("c This is the WMaxCDCL solver.\n");

#ifdef GIT_COMMIT_HASH
    // Print the build information:
    printf("c Git Commit Hash:%s\n", GIT_COMMIT_HASH);
    printf("c Git Branch:%s\n", GIT_BRANCH);
    printf("c Build Date:%s\n", BUILD_DATE);
#endif

#if defined(__linux__)
    fpu_control_t oldcw, newcw;
    _FPU_GETCW(oldcw);
    newcw = (oldcw & ~_FPU_EXTENDED) | _FPU_DOUBLE;
    _FPU_SETCW(newcw);
    printf(
        "c WARNING: for repeatability, setting FPU to use double "
        "precision\n");
#endif

    // Extra options:
    IntOption verb("MAIN", "verb",
                   "Verbosity level (0=silent, 1=some, 2=more).", 1,
                   IntRange(0, 2));
    BoolOption pre("MAIN", "pre", "Completely turn on/off any preprocessing.",
                   true);
    BoolOption low_degree("WMAXACDC", "acdc-low-degree",
                         "Exactly eliminate variables with at most two distinct neighbors before weighted search.",
                         true);
    IntOption cpu_lim("MAIN", "cpu-lim",
                      "Limit on CPU time allowed in seconds.\n", INT32_MAX,
                      IntRange(0, INT32_MAX));
    IntOption mem_lim("MAIN", "mem-lim",
                      "Limit on memory usage in megabytes.\n", INT32_MAX,
                      IntRange(0, INT32_MAX));
    Int64Option user_init_ub("MAIN", "init-ub", "The initial upper bound.\n",
                             INT64_MAX, Int64Range(0, INT64_MAX));
    Int64Option user_init_lb("MAIN", "init-lb", "The initial lower bound.\n", 0,
                             Int64Range(0, INT64_MAX));
    BoolOption drup("MAIN", "drup", "Generate DRUP UNSAT proof.", false);
    StringOption drup_file("MAIN", "drup-file", "DRUP UNSAT proof ouput file.",
                           "");
#ifdef FLAG_USE_SCIP
    IntOption scip_cpu_lim("MAIN", "scip-cpu-lim",
                           "Limit on CPU time for SCIP preprocessing.\n", 600,
                           IntRange(0, INT32_MAX));
#endif

    // WMaxACDC (C41, step 2): the encoder's switches, as MaxACDC's
    // (maxacdc/FORK.md), with weights; and three of its own.
    BoolOption acdc_encode("WMAXACDC", "acdc-encode",
                           "Give every variable its constraint of Lemma 2.4' with weights and "
                           "write it at the start as clauses (C41).",
                           false);
    BoolOption acdc_lazy("WMAXACDC", "acdc-lazy",
                         "Evaluate weighted Lemma 2.4' constraints lazily during search "
                         "without writing upfront clauses or auxiliary variables (default: "
                         "pre-lookahead checks, probe-gated lookahead, and pre-search lazy propagation).",
                         false);
    BoolOption acdc_lazy_pre_lk("WMAXACDC", "acdc-lazy-pre-lk",
                                "With -acdc-lazy, check lazy constraints before lookaheadQscore (default on).",
                                true);
    BoolOption acdc_lazy_lk("WMAXACDC", "acdc-lazy-lk",
                            "With -acdc-lazy, probe-gated lazy core/unit extraction inside lookahead "
                            "(default on; implies -acdc-lazy-pre-lk).",
                            true);
    BoolOption acdc_lazy_lk_prop("WMAXACDC", "acdc-lazy-lk-prop",
                                 "With -acdc-lazy, enable lazy unit propagation inside lookahead "
                                 "(default off; implies -acdc-lazy-lk and -acdc-lazy-pre-lk).",
                                 false);
    BoolOption acdc_lazy_pre_prop("WMAXACDC", "acdc-lazy-pre-prop",
                                  "With -acdc-lazy, enable zero-clause lazy unit propagation inside pre-search "
                                  "findAMOs and failedLiteralDetection (default on).",
                                  true);
    BoolOption acdc_lazy_bin("WMAXACDC", "acdc-lazy-bin",
                             "With -acdc-lazy, emit exact 0-aux binary implicates before pre-search "
                             "and peel covered terms/constraints from lazy evaluation (default off).",
                             false);
    BoolOption acdc_lazy_lift("WMAXACDC", "acdc-lazy-lift",
                              "With -acdc-lazy, lift dependent Tseit2/Pure1H/PureKH objective variables "
                              "onto primary variables via Corollary 3 (default on).",
                              true);
    BoolOption acdc_lazy_swap("WMAXACDC", "acdc-lazy-swap",
                              "With -acdc-lazy, add pair-swap domination constraints on binary hard mutexes "
                              "via Corollary 4 (default on).",
                              true);
    BoolOption acdc_lazy_on_conflict("WMAXACDC", "acdc-lazy-on-conflict",
                                     "With -acdc-lazy, gate lazy dominance checks to post-conflict backtracks "
                                     "(dual-role mode, default on).",
                                     true);
    BoolOption acdc_lazy_polish("WMAXACDC", "acdc-lazy-polish",
                                "With -acdc-lazy, polish feasible models via strictly improving 1-flip descent "
                                "on pure single-variable Lemma 2.4' constraints (default on).",
                                true);
    BoolOption acdc_lazy_sattime_pure("WMAXACDC", "acdc-lazy-sattime-pure",
                                      "With -acdc-lazy, exclude dominance-derived learnt clauses and equivalences "
                                      "from Satttime local search (default on).",
                                      true);
    BoolOption acdc_lk_order("WMAXACDC", "acdc-lk-order",
                             "Maintain valid min-heap invariant and deterministic total-order "
                             "tie-breaking (weight, activityLB, var_id) on lookahead heaps "
                             "(implied by -acdc-lk-cache).",
                             false);
    BoolOption acdc_lk_cache("WMAXACDC", "acdc-lk-cache",
                             "Cache sorted lookahead soft-variable prefix during moreLookahead to "
                             "eliminate orderHeapLookahead pop/insert churn (implies -acdc-lk-order).",
                             false);
    IntOption acdc_lazy_promote("WMAXACDC", "acdc-lazy-promote",
                                "With -acdc-lazy, promote a constraint into plain clauses at level 0 "
                                "after <K> lazy conflicts (0: off).",
                                0, IntRange(0, INT32_MAX));
    IntOption acdc_lazy_promote_cap("WMAXACDC", "acdc-lazy-promote-cap",
                                    "With -acdc-lazy-promote, maximum plain clauses per promoted constraint.",
                                    64, IntRange(1, INT32_MAX));
    BoolOption acdc_dump("WMAXACDC", "acdc-encode-dump",
                         "With eager -acdc-encode, print the formula the constraints are computed "
                         "from, the constraints and every clause written (C41).",
                         false);
    DoubleOption acdc_budget("WMAXACDC", "acdc-budget",
                             "With eager -acdc-encode, keep the constraints with the smallest estimated "
                             "encodings until they reach <k> times the formula's clauses; 0 keeps "
                             "all (C41, as MaxACDC's C20).",
                             0, DoubleRange(0, true, 1e9, true));
    IntOption acdc_max_delay("WMAXACDC", "acdc-max-delay",
                             "With -acdc-encode or -acdc-lazy, keep only the constraints that can act "
                             "after at most <D> literals: the fewest terms whose weight exceeds the "
                             "bound, plus the escapes (hitting-set gated in lazy mode); -1 keeps all.",
                             -1, IntRange(-1, INT32_MAX));
    BoolOption acdc_order_delay("WMAXACDC", "acdc-order-delay",
                                "With -acdc-budget, fill the budget by delay and then size, "
                                "instead of by size (C41, as MaxACDC's C20).",
                                false);
    IntOption acdc_order_degree("WMAXACDC", "acdc-order-degree",
                                "With -acdc-budget, order the constraints after the delay by the "
                                "mean degree of their variables in short hard clauses: 1 highest "
                                "first, -1 lowest first, 0 off (C41, as MaxACDC's C20).",
                                0, IntRange(-1, 1));
    BoolOption acdc_gate_hard_only("WMAXACDC", "acdc-gate-hard-only",
                                   "With -acdc-max-delay, apply the delay gate only when the "
                                   "formula has hard clauses (C41, as MaxACDC's C20).",
                                   false);
    BoolOption acdc_nonstrict("WMAXACDC", "acdc-nonstrict",
                              "With -acdc-encode or -acdc-lazy, also give every variable the non-strict "
                              "constraint of its non-preferred literal (C41, as MaxACDC's C33).",
                              false);
    DoubleOption acdc_nonstrict_budget("WMAXACDC", "acdc-nonstrict-budget",
                                       "With eager -acdc-encode -acdc-nonstrict, keep the non-strict "
                                       "constraints with the smallest estimated encodings until they "
                                       "reach <k> times the formula's clauses, apart from -acdc-budget; "
                                       "0 keeps all (C41, as MaxACDC's C33).",
                                       0, DoubleRange(0, true, 1e9, true));
    BoolOption acdc_delay_maxacdc("WMAXACDC", "acdc-delay-maxacdc",
                                  "With -acdc-max-delay, MaxACDC's delay: floor(bound / gcd of the "
                                  "one-literal weights) + 1 plus the escapes, the same for equal "
                                  "weights (C41).",
                                  false);
    BoolOption acdc_orient_short("WMAXACDC", "acdc-orient-short",
                                 "With -acdc-encode or -acdc-lazy, orient each variable by its unit and "
                                 "binary soft clauses only; by default every soft clause of two or more "
                                 "literals counts (C43, as MaxACDC).",
                                 false);
    IntOption acdc_max_terms("WMAXACDC", "acdc-max-terms",
                             "With eager -acdc-encode, a constraint with unequal weights and more terms "
                             "keeps its <n> heaviest, with the same bound, and the plain form "
                             "(C41, as tools/acdcw.py).",
                             12, IntRange(1, INT32_MAX));

    IntOption acdc_budget_measure("WMAXACDC", "acdc-budget-measure",
                                  "With -acdc-budget or -acdc-nonstrict-budget, the size the budget "
                                  "counts: 0 the estimate before the inlining (C41); 1 the clauses and "
                                  "literals a constraint adds after the inlining, each within the "
                                  "budget times the formula's (C47, as MaxACDC).",
                                  0, IntRange(0, 1));
    BoolOption acdc_dedup("WMAXACDC", "acdc-dedup",
                          "With eager -acdc-encode, write each identical clause once (C47, as MaxACDC).", false);
    IntOption acdc_esc_ticks("WMAXACDC", "acdc-esc-ticks",
                             "With eager -acdc-encode, a safety net for the escape tests: the propagation "
                             "ticks they may spend, past which no test starts and the escape stays in its "
                             "constraint (C51); 0: none.",
                             1000000000, IntRange(0, INT32_MAX));
    DoubleOption acdc_min_soft_pct("WMAXACDC", "acdc-min-soft-pct",
                                   "With -acdc-encode or -acdc-lazy, only enable ACDC when "
                                   "100 * input_soft_clauses / input_vars >= <p>; 0 disables the gate (default 1.0).",
                                   1.0, DoubleRange(0, true, 1e9, true));

    // -no-pre disables the default pass; callers can still request projection by itself.
    const bool requestedLowDegree = std::find(argv + 1, argv + argc, std::string("-acdc-low-degree")) != argv + argc;
    bool requestedLazySub = false;
    bool requestedPromoteCap = false;
    bool requestedEscTicks = false;
    bool requestedMinSoftPct = false;
    for (int i = 1; i < argc; i++) {
      const char* a = argv[i];
      if (a[0] == '-' && a[1] == '-') a++;
      if (strncmp(a, "-acdc-lazy-", 11) == 0 || strncmp(a, "-no-acdc-lazy-", 14) == 0)
        requestedLazySub = true;
      if (strncmp(a, "-acdc-lazy-promote-cap=", 23) == 0 || strcmp(a, "-acdc-lazy-promote-cap") == 0)
        requestedPromoteCap = true;
      if (strncmp(a, "-acdc-esc-ticks=", 16) == 0 || strcmp(a, "-acdc-esc-ticks") == 0)
        requestedEscTicks = true;
      if (strncmp(a, "-acdc-min-soft-pct=", 19) == 0 || strcmp(a, "-acdc-min-soft-pct") == 0)
        requestedMinSoftPct = true;
    }
    parseOptions(argc, argv, true);

    // WMaxACDC (C41, step 2): a switch that would have no effect stops the
    // run, as in MaxACDC (C21).
    kEnc.on = acdc_encode;
    kEnc.lazy = acdc_lazy;
    kEnc.lkOrder = acdc_lk_order;
    kEnc.lkCache = acdc_lk_cache;
    if (kEnc.lazy) {
      kEnc.lazyPreLk = acdc_lazy_pre_lk;
      kEnc.lazyLk = acdc_lazy_lk;
      kEnc.lazyLkProp = acdc_lazy_lk_prop;
      kEnc.lazyPreProp = acdc_lazy_pre_prop;
      kEnc.lazyBin = acdc_lazy_bin;
      kEnc.lazyLift = acdc_lazy_lift;
      kEnc.lazySwap = acdc_lazy_swap;
      kEnc.lazyOnConflict = acdc_lazy_on_conflict;
      kEnc.lazyPolish = acdc_lazy_polish;
      kEnc.lazySattimePure = acdc_lazy_sattime_pure;
      kEnc.lazyPromote = acdc_lazy_promote;
      kEnc.lazyPromoteCap = acdc_lazy_promote_cap;
    } else {
      kEnc.lazyPreLk = false;
      kEnc.lazyLk = false;
      kEnc.lazyLkProp = false;
      kEnc.lazyPreProp = false;
      kEnc.lazyBin = false;
      kEnc.lazyLift = false;
      kEnc.lazySwap = false;
      kEnc.lazyOnConflict = false;
      kEnc.lazyPolish = false;
      kEnc.lazySattimePure = false;
      kEnc.lazyPromote = 0;
      kEnc.lazyPromoteCap = 64;
    }
    kEnc.dump = acdc_dump;
    kEnc.budget = acdc_budget;
    kEnc.maxDelay = acdc_max_delay;
    kEnc.orderDelay = acdc_order_delay;
    kEnc.orderDegree = acdc_order_degree;
    kEnc.gateHardOnly = acdc_gate_hard_only;
    kEnc.ns = acdc_nonstrict;
    kEnc.nsBudget = acdc_nonstrict_budget;
    kEnc.delayMaxacdc = acdc_delay_maxacdc;
    kEnc.orientShort = acdc_orient_short;
    kEnc.maxTerms = acdc_max_terms;
    kEnc.measure = acdc_budget_measure;  // C47 step 2
    kEnc.dedup = acdc_dedup;
    kEnc.escTicks = acdc_esc_ticks;  // C51
    kEnc.minSoftPct = acdc_min_soft_pct;
    {
      const bool active = kEnc.on || kEnc.lazy;
      const char* bad = nullptr;
      if (kEnc.on && kEnc.lazy)
        bad = "acdc-encode and acdc-lazy cannot be used together";
      else if (requestedLazySub && !kEnc.lazy)
        bad = "acdc-lazy-* switches need -acdc-lazy";
      else if (requestedPromoteCap && kEnc.lazyPromote == 0)
        bad = "acdc-lazy-promote-cap needs a positive -acdc-lazy-promote";
      else if ((kEnc.dump || kEnc.budget > 0 || kEnc.nsBudget > 0 || kEnc.orderDelay ||
                kEnc.orderDegree != 0 || kEnc.measure != 0 || kEnc.maxTerms != 12 ||
                kEnc.dedup || requestedEscTicks) && !kEnc.on)
        bad = "acdc-encode-dump, acdc-budget, acdc-nonstrict-budget, acdc-order-delay, "
              "acdc-order-degree, acdc-budget-measure, acdc-max-terms, acdc-dedup and "
              "acdc-esc-ticks need eager -acdc-encode";
      else if ((kEnc.maxDelay >= 0 || kEnc.ns || kEnc.delayMaxacdc || kEnc.orientShort ||
                requestedMinSoftPct) && !active)
        bad = "the switches of the encoder need -acdc-encode or -acdc-lazy";
      else if (kEnc.gateHardOnly && kEnc.maxDelay < 0)
        bad = "acdc-gate-hard-only needs -acdc-max-delay";
      else if (kEnc.delayMaxacdc && kEnc.maxDelay < 0)
        bad = "acdc-delay-maxacdc needs -acdc-max-delay";
      else if ((kEnc.orderDelay || kEnc.orderDegree != 0) && kEnc.budget <= 0 &&
               kEnc.nsBudget <= 0)
        bad = "acdc-order-delay and -acdc-order-degree need -acdc-budget or "
              "-acdc-nonstrict-budget";
      else if (kEnc.nsBudget > 0 && !kEnc.ns)
        bad = "acdc-nonstrict-budget needs -acdc-nonstrict";
      else if (kEnc.measure != 0 && kEnc.budget <= 0 && kEnc.nsBudget <= 0)  // C47 step 2
        bad = "acdc-budget-measure needs -acdc-budget or -acdc-nonstrict-budget";
      if (bad) {
        printf("c %s\n", bad);
        exit(1);
      }
    }

    // The only left argument should be the input file:
    if (argc == 1) {
      printUsageAndExit(argc, argv, false);
    }
    const char* inst_file = argv[1];
    setResourceLimit(cpu_lim, mem_lim);

    SimpSolver* solver = createSolverInstance();
    initialSolver(*solver, pre, verb, drup, drup_file, user_init_ub,
                  user_init_lb);
    LowDegreeInput projection;
    // A DRUP proof would otherwise describe a different input formula.
    if (low_degree && drup) printf("c low-degree: using the original formula for DRUP.\n");
    const bool projected = (pre || requestedLowDegree) && low_degree && !drup && projection.prepare(*solver, inst_file);
    if (projected) {
      projection.install(*solver);
    } else {
      Parser<SimpSolver> parser(*solver, inst_file);
      parseInstance(*solver, &parser);
    }
    if ((kEnc.on || kEnc.lazy) && kEnc.minSoftPct > 0.0 && solver->nVars() > 0 &&
        100.0 * (double)solver->nbInputSoftClauses <
            kEnc.minSoftPct * (double)solver->nVars()) {
      const double softPct =
          100.0 * (double)solver->nbInputSoftClauses / (double)solver->nVars();
      disableAcdcSettings(*solver);
      if (solver->verbosity > 0) {
        printf("c acdc-min-soft-pct: soft/vars = %" PRId64
               "/%d (%.4f%% < %.4g%%), falling back to plain WMaxCDCL\n",
               solver->nbInputSoftClauses, solver->nVars(), softPct,
               kEnc.minSoftPct);
      }
    }
    const bool cutoffAtInput = projected && solver->initUB < solver->solutionCost;
    if (!cutoffAtInput && (!projected || solver->okay()))
      solver = checkOrCreateBLOInstance(solver, inst_file, pre, verb, drup,
                                        drup_file, user_init_ub, user_init_lb,
                                        projected ? &projection : nullptr);
    projection.releaseClauses();
#ifdef FLAG_USE_SCIP
    solver->setScipTimeLimit(scip_cpu_lim);
    solver->setScipMemLimit(mem_lim);
#endif
    ResultType result;
    if (cutoffAtInput) {
      result = UNSAT;  // No solution strictly improves the supplied incumbent.
    } else if (projected && projection.empty()) {
      result = OPTIMUM;
      solver->optimal = solver->solutionCost;
      printf("o %" PRId64 "\n", solver->optimal);
    } else {
      result = simpleSolve(*solver);
    }
    if (projected && result == OPTIMUM) projection.lift(*solver);
    printResults(*solver, result);

#ifndef NDEBUG
    // Check the model:
    if (result == OPTIMUM) {
      gzFile myin = gzopen(inst_file, "rb");
      check_solution_DIMACS(myin, *solver);
      gzclose(myin);
    }
#endif

#ifdef NDEBUG
    // exit is faster than "return", which will invoke the destructor functions.
    exit(getReturnCode(*solver, result));
#else
    int retCode = getReturnCode(*solver, result);
    if (solver != NULL) {
      delete solver;
    }
    return retCode;
#endif
  } catch (OutOfMemoryException&) {
    printf("\nc ===============================================\n");
    printf("c Out of memory\n");
    printf("\ns UNKNOWN\n");
    exit(0);
  }
}
