/*****************************************************************************************[Main.cc]
Copyright (c) 2003-2006, Niklas Een, Niklas Sorensson
Copyright (c) 2007,      Niklas Sorensson

Copyright (c) 2017, Mao Luo, Chu-Min LI, Fan Xiao: implementing a learnt clause
minimisation approach Reference: M. Luo, C.-M. Li, F. Xiao, F. Manya, and Z. L.
, “An effective learnt clause minimization approach for cdcl sat solvers,” in
IJCAI-2017, 2017, pp.703-711.

Maple_CM, Based on Maple_LCM --Copyright (c) 2018, Chu-Min LI, Mao Luo, Fan
Xiao: implementing a clause minimisation approach.

Copyright (c) 2021,Chu-Min Li (chu-min.li@u-picardie.fr)

A MaxSAT solver combining branch-and-bound and clause learning, implemented by
Chu-Min Li with the help of Jordi Coll Based on Maple_LCM

Reference: Chu-Min Li, Zhenxing Xu, Jordi Coll, Felip Manyà, Djamal Habet, Kun
He, Combining Clause Learning and Branch and Bound for MaxSAT, in CP-2021, to
appear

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
#include <unistd.h>  // MaxACDC (C21): write, alarm
#include <zlib.h>

#include "core/Dimacs.h"
#include "core/PrintFlags.h"
#include "simp/SimpSolver.h"
#include "simp/LowDegreeInput.h"
#include "utils/Options.h"
#include "utils/ParseUtils.h"
#include "utils/System.h"

#ifdef FLAG_MAXHS
#include "mhsiface/MHSIface.h"
#endif

#ifdef FLAG_LS
#include "satlike3.0/LSIface.h"
#endif

using namespace Minisat;

//=================================================================================================

#ifdef _MSC_VER
void printStats(Solver& solver) {
  double cpu_time = cpuTime();
  double mem_used = 0;  // memUsedPeak();
  printf("c restarts              : %-12lld (%-12lld conflicts in avg)\n",
         solver.starts,
         (solver.starts > 0 ? solver.conflicts / solver.starts : 0));
  printf("c conflicts             : %-12lld   (%.0f /sec)\n", solver.conflicts,
         solver.conflicts / cpu_time);
  printf("c decisions             : %-12lld   (%4.2f %% random) (%.0f /sec)\n",
         solver.decisions,
         (float)solver.rnd_decisions * 100 / (float)solver.decisions,
         solver.decisions / cpu_time);
  printf("c propagations          : %-12lld   (%.0f /sec)\n",
         solver.propagations, solver.propagations / cpu_time);

  printf("c conflict literals     : %-12lld   (%4.2f %% deleted)\n",
         solver.tot_literals,
         (solver.max_literals - solver.tot_literals) * 100 /
             (double)solver.max_literals);
  if (mem_used != 0) printf("Memory used           : %.2f MB\n", mem_used);
  printf("c CPU time              : %g s\n", cpu_time);
  // simplify
  printf("c nbSimplifyAll         : %d\n", solver.nbSimplifyAll);
  printf("c s_propagations        : %-12lld\n", solver.s_propagations);
  printf("c s_cost_ratio          : %4.2f%%\n",
         solver.s_propagations * 100 / (double)solver.propagations);
}
#else

void printStats(Solver& solver) {
  double softConflRate = solver.conflicts == 0 ? 0
                                               : solver.softConflicts * 100 /
                                                     (double)solver.conflicts;
  double sticksRate =
      solver.ticks == 0 ? 0 : solver.s_ticks * 100 / (double)solver.ticks;
  double lkticksRate =
      solver.ticks == 0 ? 0 : solver.lk_ticks * 100 / (double)solver.ticks;
  double cpu_time = cpuTime();
  double mem_used = memUsedPeak();
  printf("c restarts              : %" PRIu64 "\n", solver.starts);
  printf("c conflicts             : %-12" PRIu64 "   (%.0f /sec)\n",
         solver.conflicts, solver.conflicts / cpu_time);
  printf("c soft conflicts        : %-12" PRIu64 "   (%4.2lf%%)\n",
         solver.softConflicts, softConflRate);
  printf("c hard conflicts        : %-12" PRIu64 "   (%4.2lf%%)\n",
         solver.conflicts - solver.softConflicts, 100 - softConflRate);
  printf("c decisions             : %-12" PRIu64
         "   (%4.2f %% random) (%.0f /sec)\n",
         solver.decisions,
         (float)solver.rnd_decisions * 100 / (float)solver.decisions,
         solver.decisions / cpu_time);
  printf("c propagations          : %-12" PRIu64 "   (%.0f /sec)\n",
         solver.propagations, solver.propagations / cpu_time);
  printf("c conflict literals     : %-12" PRIu64 "   (%4.2f %% deleted)\n",
         solver.tot_literals,
         (solver.max_literals - solver.tot_literals) * 100 /
             (double)solver.max_literals);
  if (mem_used != 0) printf("c Memory used           : %.2f MB\n", mem_used);
  printf("c CPU time              : %g s\n", cpu_time);
  // simplify
  printf("c nbSimplifyAll         : %" PRIu64 "\n", solver.nbSimplifyAll);
  printf("c nbClsRdctn            : %d\n", solver.nbClsRdctn);
  printf("c nbGrbgCllct           : %d\n", solver.nbGrbgCllct);
  printf("c s_propagations        : %-12" PRIu64 "\n", solver.s_propagations);
  printf("c s_cost_ratio          : %4.2f%%\n",
         solver.s_propagations * 100 / (double)solver.propagations);
  printf("c ticks                 : %-12" PRIu64 "\n", solver.ticks);
  printf("c s_ticks               : %-12" PRIu64 "   (%4.2lf%% /ticks)\n",
         solver.s_ticks, sticksRate);
  printf("c lk_ticks              : %-12" PRIu64 "   (%4.2lf%% /ticks)\n",
         solver.lk_ticks, lkticksRate);
}
#endif

static Solver* solver;
// Terminate by notifying the solver and back out gracefully. This is mainly to
// have a test-case for this feature of the Solver as it may take longer than an
// immediate call to '_exit()'.
// static void SIGINT_interrupt(int signum) { solver->interrupt(); }

// Note that '_exit()' rather than 'exit()' has to be used. The reason is that
// 'exit()' calls destructors and may cause deadlocks if a malloc/free function
// happens to be running (these functions are guarded by locks for multithreaded
// use).
// MaxACDC (C21, 16 Nov; the review's Q3.2): this report ran inside the signal
// handler, where printf, the statistics and our counters (which read clauses
// that relocation may be moving, and write files) are not safe. It now runs
// from search() at the top of its loop, a safe point, through Solver::onStop;
// its output is the same as before.
static void printWarmEnd(const Solver& s, const char* reason) {
  if (s.encWarm && !s.encWarmDecided) {
    printf("c acdc-warm-end {\"checkpoint\":false,\"reason\":\"%s\"", reason);
    s.warmPrintFeatures();
    printf("}\n");
  }
}

static void interruptedExit() {
  printf("\n");
  printf("c *** INTERRUPTED ***\n");
  if (solver->verbosity > 0) {
    // printStats(*solver);
    solver->printSummaryStat();
    printf("\n");
    printf("c *** INTERRUPTED ***\n");
  }
  printWarmEnd(*solver, "interrupted");
  if (solver->encOn) solver->encPrint();     // MaxACDC (C18)
  fflush(stdout);                            // MaxACDC: _exit() does not flush
  _exit(1);
}

// MaxACDC (C21): the end of a run outside the search (parsing, preprocessing,
// the encoder), with async-signal-safe calls only and without the statistics.
// Output that stdio still holds is lost then; o and LB lines are flushed when
// printed.
static void SIGINT_now(int) {
  static const char msg[] = "\nc *** INTERRUPTED *** (outside the search; no statistics)\n";
  if (write(STDOUT_FILENO, msg, sizeof msg - 1) < 0) {
  }
  _exit(1);
}

// MaxACDC (C21): the first SIGINT, SIGXCPU or SIGTERM asks search() to stop at
// its next safe point and starts a 10-second alarm (SIGINT_now). A repeated
// SIGINT or SIGTERM ends the run at once; a repeated SIGXCPU is ignored, since
// some systems send one every second after the soft limit.
static void SIGINT_stop(int signum) {
  if (!solver->stopRequested) {
    solver->stopRequested = 1;
    alarm(10);
    return;
  }
  if (signum != SIGXCPU) SIGINT_now(signum);
}

//=================================================================================================
// Main:

int main(int argc, char** argv) {
  const double processStart = Solver::warmWallTime();
  try {
    setUsageHelp("USAGE: %s [options] <input-file>\n\n  where "
        "input may be either in plain or gzipped DIMACS.\n");
    printf("c This is MaxCDCL based on COMiniSatPS.\n");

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
        "c WARNING: for repeatability, setting FPU to use double precision\n");
#endif
    // Extra options:
    //
    IntOption verb("MAIN", "verb",
                   "Verbosity level (0=silent, 1=some, 2=more).", 1,
                   IntRange(0, 2));
    BoolOption pre("MAIN", "pre", "Completely turn on/off any preprocessing.",
                   true);
    StringOption dimacs("MAIN", "dimacs",
                        "If given, stop after preprocessing and write the "
                        "result to this file.");
    IntOption cpu_lim("MAIN", "cpu-lim",
                      "Limit on CPU time allowed in seconds.\n", INT32_MAX,
                      IntRange(0, INT32_MAX));
    IntOption mem_lim("MAIN", "mem-lim",
                      "Limit on memory usage in megabytes.\n", INT32_MAX,
                      IntRange(0, INT32_MAX));
    BoolOption drup("MAIN", "drup", "Generate DRUP UNSAT proof.", false);
    StringOption drup_file("MAIN", "drup-file", "DRUP UNSAT proof ouput file.",
                           "");
    Int64Option user_init_ub("MAIN", "init-ub", "The initial upper bound.\n",
                             INT64_MAX, Int64Range(0, INT64_MAX));
    Int64Option user_init_lb("MAIN", "init-lb", "The initial lower bound.\n", 0,
                             Int64Range(0, INT64_MAX));
    // MaxACDC switches: eager encoder, lazy conflict-only evaluator, warm checkpoint, low-degree projection, prep-only.
    BoolOption c18_encode("MAXACDC", "acdc-encode",
                          "Give every variable its constraint of Lemma 2.4' and write it "
                          "at the start as clauses in its smallest exact form (C17, C18; "
                          "working name).",
                          false);
    DoubleOption c20_budget("MAXACDC", "acdc-budget",
                            "With -acdc-encode, keep the constraints with the smallest estimated "
                            "encodings until they reach <k> times the formula's clauses; 0 keeps all (C20).",
                            0, DoubleRange(0, true, 1e9, true));
    IntOption c20_max_delay("MAXACDC", "acdc-max-delay",
                            "With -acdc-encode, keep only the constraints that can act after at most <D> literals "
                            "(counting: bound + 1 + escapes; one clause: escapes); -1 keeps all (C20).",
                            -1, IntRange(-1, INT32_MAX));
    BoolOption c20_order_delay("MAXACDC", "acdc-order-delay",
                               "With -acdc-budget, fill the budget by delay and then size, instead of by size (C20).",
                               false);
    IntOption c20_order_degree("MAXACDC", "acdc-order-degree",
                               "With -acdc-budget, order the constraints after the delay by the mean degree of their "
                               "variables in short hard clauses: 1 highest first, -1 lowest first, 0 off (C20).",
                               0, IntRange(-1, 1));
    BoolOption c20_gate_hard_only("MAXACDC", "acdc-gate-hard-only",
                                  "With -acdc-max-delay, apply the delay gate and the order by delay only when the "
                                  "formula has hard clauses (C20).",
                                  false);
    BoolOption c18_dump("MAXACDC", "acdc-encode-dump",
                        "With -acdc-encode, print the level-0 literals, the constraints "
                        "and every clause written (C18).",
                        false);
    BoolOption c33_nonstrict("MAXACDC", "acdc-nonstrict",
                             "With -acdc-encode, also give every variable the non-strict constraint of its "
                             "non-preferred literal: with the preferred literal true, setting the other must not "
                             "satisfy strictly more soft clauses (C33; working name).",
                             false);
    DoubleOption c33_nonstrict_budget("MAXACDC", "acdc-nonstrict-budget",
                                      "With -acdc-nonstrict, keep the non-strict constraints with the smallest "
                                      "estimated encodings until they reach <k> times the formula's clauses, "
                                      "apart from -acdc-budget; 0 keeps all (C33).",
                                      0, DoubleRange(0, true, 1e9, true));
    IntOption warm_action("MAXACDC", "acdc-warm",
                          "Collect dormant constraints during plain search and decide at a root restart "
                          "after a feasible incumbent: 0 off, 1 stay plain, 2 activate, 3 read stay or activate "
                          "on stdin at the checkpoint (requires an input file). Uses native preprocessing.",
                          0, IntRange(0, 3));
    BoolOption warm_fingerprint("MAXACDC", "acdc-warm-fingerprint",
                                "With -acdc-warm, scan the solver state at the checkpoint to verify matched replays.",
                                false);
    Int64Option warm_conflicts("MAXACDC", "acdc-warm-conflicts",
                               "With -acdc-warm, minimum total search conflicts before the checkpoint.",
                               0, Int64Range(0, INT64_MAX));
    BoolOption acdc_lazy("MAXACDC", "acdc-lazy",
                         "With -acdc-encode, evaluate Lemma 2.4' constraints lazily during search "
                         "without writing upfront clauses or auxiliary variables (default: "
                         "pre-lookahead checks, probe-gated lookahead, and pre-search lazy propagation).",
                         false);
    IntOption acdc_lazy_every("MAXACDC", "acdc-lazy-every",
                              "With -acdc-lazy, run the open-node lazy check every <N> open nodes "
                              "(default 1: every open node).",
                              1, IntRange(1, INT32_MAX));
    BoolOption acdc_lazy_pre_lk("MAXACDC", "acdc-lazy-pre-lk",
                                "With -acdc-lazy, check lazy constraints before lookahead (default on).",
                                true);
    BoolOption acdc_lazy_lk("MAXACDC", "acdc-lazy-lk",
                            "With -acdc-lazy, probe-gated lazy core/unit extraction inside lookahead "
                            "(default on; implies -acdc-lazy-pre-lk).",
                            true);
    BoolOption acdc_lazy_pre_prop("MAXACDC", "acdc-lazy-pre-prop",
                                  "With -acdc-lazy, zero-clause lazy unit propagation in pre-search "
                                  "incompatibility and failed-literal probing (default on).",
                                  true);
    BoolOption acdc_lazy_lift("MAXACDC", "acdc-lazy-lift",
                              "With -acdc-lazy, lift dependent Tseit2/Pure1H/PureKH objective variables "
                              "onto primary variables via Corollary 3 (default on).",
                              true);
    BoolOption acdc_lazy_swap("MAXACDC", "acdc-lazy-swap",
                              "With -acdc-lazy, add pair-swap domination constraints on binary hard mutexes "
                              "via Corollary 4 (default on).",
                              true);
    BoolOption acdc_lazy_on_conflict("MAXACDC", "acdc-lazy-on-conflict",
                                     "With -acdc-lazy, defer lazy dominance checks to backtracks from real "
                                     "conflicts so forward SAT descents run unconstrained (default on).",
                                     true);
    BoolOption acdc_lazy_polish("MAXACDC", "acdc-lazy-polish",
                                "With -acdc-lazy, greedily polish feasible models via strictly improving "
                                "single-variable Lemma 2.4' dominance flips (default on).",
                                true);
    IntOption acdc_lazy_promote("MAXACDC", "acdc-lazy-promote",
                                "With -acdc-lazy, promote a compact aux-free constraint into CNF clauses "
                                "at level 0 after <K> lazy conflicts (0 = off, default 0).",
                                0, IntRange(0, INT32_MAX));
    IntOption acdc_lazy_promote_cap("MAXACDC", "acdc-lazy-promote-cap",
                                    "With -acdc-lazy, maximum plain CNF clauses allowed when promoting a constraint "
                                    "(default 64).",
                                    64, IntRange(1, 10000));
    BoolOption acdc_lk_order("MAXACDC", "acdc-lk-order",
                             "Use deterministic (activityLB, var_id) total order on orderHeapAuxi "
                             "(implied by -acdc-lk-cache).",
                             false);
    BoolOption acdc_lk_cache("MAXACDC", "acdc-lk-cache",
                             "Cache sorted lookahead soft-variable prefix during lookahead_() to "
                             "eliminate orderHeapAuxi pop/insert churn (implies -acdc-lk-order).",
                             false);
    DoubleOption acdc_min_soft_pct("MAXACDC", "acdc-min-soft-pct",
                                   "With -acdc-encode, only enable ACDC when "
                                   "100 * input_soft_clauses / input_vars >= <p>; 0 disables the gate (default 1.0).",
                                   1.0, DoubleRange(0, true, 1e9, true));
    BoolOption low_degree("MAXACDC", "acdc-low-degree",
                          "Exactly project input variables with at most two distinct neighbors "
                          "before simplification and reconstruct their original assignments.", true);
    BoolOption c53_prep_only("MAXACDC", "acdc-prep-only",
                             "Stop when the search starts, after the line c prep {...} that gives the "
                             "preprocessing's steps (C53, step 1; for measuring the preprocessing alone).",
                             false);

#ifdef FLAG_USE_SCIP
    IntOption scip_cpu_lim("MAIN", "scip-cpu-lim",
                           "Limit on CPU time for SCIP preprocessing.\n", 200,
                           IntRange(0, INT32_MAX));
#endif

    // -no-pre disables the default pass; callers can still request projection by itself.
    const bool requestedLowDegree = std::find(argv + 1, argv + argc, std::string("-acdc-low-degree")) != argv + argc;
    bool requestedLazySub = false;
    bool requestedPromoteCap = false;
    bool requestedMinSoftPct = false;
    for (int i = 1; i < argc; i++) {
      const char* a = argv[i];
      if (a[0] == '-' && a[1] == '-') a++;
      if (strncmp(a, "-acdc-lazy-", 11) == 0 || strncmp(a, "-no-acdc-lazy-", 14) == 0)
        requestedLazySub = true;
      if (strncmp(a, "-acdc-lazy-promote-cap=", 23) == 0 || strcmp(a, "-acdc-lazy-promote-cap") == 0)
        requestedPromoteCap = true;
      if (strncmp(a, "-acdc-min-soft-pct=", 19) == 0 || strcmp(a, "-acdc-min-soft-pct") == 0)
        requestedMinSoftPct = true;
    }
    parseOptions(argc, argv, true);

    SimpSolver S;
    double initial_time = cpuTime();
    S.prepBegin("parse");  // MaxACDC (C53, step 1): the preprocessing's steps

    if (!pre) S.eliminate(true);

    S.parsing = true;
    S.verbosity = verb;
    S.encOn = c18_encode;  // MaxACDC (C18)
    S.encDump = c18_dump;
    S.encBudget = c20_budget;  // MaxACDC (C20, step 3)
    S.encMaxDelay = c20_max_delay;  // MaxACDC (C20, step 4)
    S.encOrderDelay = c20_order_delay;
    S.encOrderDegree = c20_order_degree;  // MaxACDC (C20, step 5)
    S.encGateHardOnly = c20_gate_hard_only;  // MaxACDC (C20, step 6)
    S.encNs = c33_nonstrict;  // MaxACDC (C33)
    S.encNsBudget = c33_nonstrict_budget;
    S.encWarm = warm_action;
    S.encWarmConflicts = warm_conflicts;
    S.warmFingerprint = warm_fingerprint;
    S.encWarmStartWall = processStart;
    S.encLazy = acdc_lazy;
    S.encLazyEvery = acdc_lazy_every;
    S.encLazyPromote = acdc_lazy_promote;
    S.encLazyPromoteCap = acdc_lazy_promote_cap;
    S.encLazyPreLk = S.encLazy && (acdc_lazy_pre_lk || acdc_lazy_lk);
    S.encLazyLk = S.encLazy && acdc_lazy_lk;
    S.encLazyPreProp = S.encLazy && acdc_lazy_pre_prop;
    S.encLazyLift = S.encLazy && acdc_lazy_lift;
    S.encLazySwap = S.encLazy && acdc_lazy_swap;
    S.encLazyOnConflict = S.encLazy && acdc_lazy_on_conflict;
    S.encLazyPolish = S.encLazy && acdc_lazy_polish;
    S.acdcLkCache = acdc_lk_cache;
    S.acdcLkOrder = acdc_lk_order || acdc_lk_cache;
    S.prepOnly = c53_prep_only;  // MaxACDC (C53, step 1)
    if (S.encGateHardOnly && S.encMaxDelay < 0) {
      printf("c acdc-gate-hard-only needs -acdc-max-delay\n");
      exit(1);
    }
    if ((S.encBudget > 0 || S.encMaxDelay >= 0 || S.encOrderDelay || S.encOrderDegree != 0) && !S.encOn) {
      printf("c acdc-budget, -acdc-max-delay, -acdc-order-delay and -acdc-order-degree need -acdc-encode\n");
      exit(1);
    }
    if (S.encDump && !S.encOn) {
      printf("c acdc-encode-dump needs -acdc-encode\n");
      exit(1);
    }
    if (S.encNs && !S.encOn) {  // MaxACDC (C33)
      printf("c acdc-nonstrict needs -acdc-encode\n");
      exit(1);
    }
    if (S.encNsBudget > 0 && !S.encNs) {
      printf("c acdc-nonstrict-budget needs -acdc-nonstrict\n");
      exit(1);
    }
    if (S.encWarm && (!S.encOn || requestedLowDegree || drup || strlen(drup_file))) {
      printf("c acdc-warm needs -acdc-encode and native preprocessing, without DRUP\n");
      exit(1);
    }
    if (S.encWarm == 3 && (argc < 2 || strcmp(argv[1], "-") == 0)) {
      printf("c acdc-warm=3 needs an input file; stdin receives the checkpoint action\n");
      exit(1);
    }
    if ((S.encWarmConflicts || S.warmFingerprint) && !S.encWarm) {
      printf("c acdc-warm-conflicts and acdc-warm-fingerprint need a nonzero acdc-warm mode\n");
      exit(1);
    }
    if (S.encLazy && !S.encOn) {
      printf("c acdc-lazy needs -acdc-encode\n");
      exit(1);
    }
    if (requestedMinSoftPct && !S.encOn) {
      printf("c acdc-min-soft-pct needs -acdc-encode\n");
      exit(1);
    }
    if (requestedLazySub && !S.encLazy) {
      printf("c acdc-lazy-* sub-options need -acdc-lazy\n");
      exit(1);
    }
    if (requestedPromoteCap && S.encLazyPromote == 0) {
      printf("c acdc-lazy-promote-cap needs a positive -acdc-lazy-promote\n");
      exit(1);
    }
    if (S.encLazy && (S.encWarm || drup || strlen(drup_file))) {
      printf("c acdc-lazy cannot go with -acdc-warm or DRUP\n");
      exit(1);
    }
    if (S.encLazy && (S.encBudget > 0 || S.encNsBudget > 0 || S.encOrderDelay || S.encOrderDegree != 0 || S.encDump)) {
      printf("c acdc-budget, -acdc-nonstrict-budget, -acdc-order-delay, -acdc-order-degree and -acdc-encode-dump need eager -acdc-encode (not -acdc-lazy)\n");
      exit(1);
    }
    // MaxACDC (C21): a switch that would have no effect stops the run, so that an omission on the
    // command line cannot pass for an experiment (the review's Q2.4).
    if ((S.encOrderDelay || S.encOrderDegree != 0) && !(S.encBudget > 0 || S.encNsBudget > 0)) {
      printf("c acdc-order-delay and -acdc-order-degree need -acdc-budget or -acdc-nonstrict-budget\n");
      exit(1);
    }
    if (drup || strlen(drup_file)) {
      S.drup_file = strlen(drup_file) ? fopen(drup_file, "wb") : stdout;
      if (S.drup_file == NULL) {
        S.drup_file = stdout;
        printf("c Error opening %s for write.\n", (const char*)drup_file);
      }
      printf("c DRUP proof generation: %s\n",
             S.drup_file == stdout ? "stdout" : drup_file);
    }

    solver = &S;
    // Use signal handlers that forcibly quit until the solver will be able to
    // respond to interrupts:
    S.onStop = interruptedExit;  // MaxACDC (C21): the report, at the next safe point of the search
    signal(SIGINT, SIGINT_stop);
    signal(SIGXCPU, SIGINT_stop);
    signal(SIGTERM, SIGINT_stop);  // MaxACDC: print the statistics and counts at the timeout
    signal(SIGALRM, SIGINT_now);   // MaxACDC (C21): the end of a run outside the search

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

    if (argc == 1)
      printf("c Reading from standard input... Use '--help' for help.\n");

    gzFile in = (argc == 1) ? gzdopen(0, "rb") : gzopen(argv[1], "rb");
    if (in == NULL)
      printf("c ERROR! Could not open file: %s\n",
             argc == 1 ? "<stdin>" : argv[1]),
          exit(1);

    S.initUB = user_init_ub;
    S.initLB = user_init_lb;

#ifdef FLAG_USE_SCIP
    solver->setScipTimeLimit(scip_cpu_lim);
    solver->setScipMemLimit(mem_lim);
#endif

    // 0: no solution found, 1: MHS, 2: LS, 3: maxcdcl, 4: inputUB
    int bestsol = 0;

    if (S.initUB < INT64_MAX) {
      bestsol = 4;
      printf("\no %" PRId64 "\n", S.initUB);
      fflush(stdout);  // MaxACDC: the o line must survive a SIGTERM at the timeout
    }

    printf("c initial UB: %" PRId64 "\n", S.initUB);
    printf("c initial LB: %" PRId64 "\n", S.initLB);

    lbool ret;
    if (S.initUB < INT64_MAX) S.initUB--;

    if (S.verbosity > 0) {
      printf(
          "c ============================[ Problem Statistics "
          "]=============================\n");
      printf(
          "c |                                                                 "
          "            |\n");
    }

    LowDegreeInput projection;
    const bool useProjection = (pre || requestedLowDegree) && low_degree && !S.drup_file && !S.encWarm;
    if (useProjection) {
      parse_DIMACS(in, projection);
      gzclose(in);
      S.prepEnd();
      S.prepBegin("low_degree");
      projection.project(S, argc == 1);
    } else {
      if (low_degree && S.drup_file) printf("c low-degree skipped for DRUP output\n");
      parse_DIMACS(in, S);
      if (S.encWarm) S.warmInputVars = std::max(S.nVars(), S.nbOriVars);
      gzclose(in);
    }

    if (S.encOn && (double)acdc_min_soft_pct > 0.0 && S.nVars() > 0 &&
        100.0 * (double)S.nbInputSoftClauses <
            (double)acdc_min_soft_pct * (double)S.nVars()) {
      const double softPct =
          100.0 * (double)S.nbInputSoftClauses / (double)S.nVars();
      S.encOn = false;
      S.encWarm = 0;
      S.encLazy = false;
      S.encLazyPreLk = false;
      S.encLazyLk = false;
      S.encLazyPreProp = false;
      S.encLazyLift = false;
      S.encLazySwap = false;
      S.encLazyPromote = 0;
      S.acdcLkCache = false;
      S.acdcLkOrder = false;
      if (S.verbosity > 0) {
        printf("c acdc-min-soft-pct: soft/vars = %" PRId64
               "/%d (%.4f%% < %.4g%%), falling back to plain MaxCDCL\n",
               S.nbInputSoftClauses, S.nVars(), softPct,
               (double)acdc_min_soft_pct);
      }
    }

    if (S.verbosity > 0) {
      printf("c initial UB: %" PRIu64 "\n", S.initUB);
      printf(
          "c |  Number of variables:  %12d                                     "
          "    |\n",
          S.nVars());
      printf(
          "c |  Number of clauses:    %12d                                     "
          "    |\n",
          S.nClauses());
    }

    double parsed_time = cpuTime();
    S.prepEnd();
    if (S.verbosity > 0)
      printf(
          "c |  Parse time:           %12.2f s                                 "
          "      |\n",
          parsed_time - initial_time);

    S.parsing = false;
    S.prepBegin("first_simplification");  // MaxACDC (C53, step 1)
    S.setFrozenVars();
    S.eliminate(true);
    S.prepEnd();
    double simplified_time = cpuTime();
    if (S.verbosity > 0) {
      printf(
          "c |  Simplification time:  %12.2f s                                 "
          "      |\n",
          simplified_time - parsed_time);
      printf(
          "c |                                                                 "
          "            |\n");
    }

    // The native search can restart from scratch if a supplied bound is
    // below its initial cost. A proven projection offset already closes it.
    const bool closedBound = useProjection && user_init_ub < INT64_MAX &&
                             S.solutionCost > S.initUB && !S.prepOnly;
    if (!S.okay() || closedBound) {
      if (!S.okay() && useProjection) bestsol = 0;
      if (S.verbosity > 0) {
        printf(
            "c "
            "=================================================================="
            "=============\n");
        printf("c Solved by simplification\n");
        // printStats(S);
        S.printSummaryStat();
        printf("\n");
      }
      ret = l_False;
    } else {
      vec<Lit> dummy;
      ret = S.solveLimited(dummy);
      if (S.feasible) bestsol = 3;
      //if (S.verbosity > 0) {
        // printStats(S);
#ifdef printFinalStatistics
        S.printSummaryStat();
        printf("\n");
#endif
     // }
    }

    if (useProjection && ret == l_True && S.feasible) projection.lift(S);
    printWarmEnd(S, "finished");
    if (S.encOn) S.encPrint();  // MaxACDC (C18)
    printf(bestsol > 0 ? "\ns OPTIMUM FOUND\n" : "\ns UNSATISFIABLE\n");
#ifdef FLAG_MAXHS
    if (bestsol == 1) mhs.printSol();
#endif
#ifdef FLAG_LS
    if (bestsol == 2) ls.printSol();
#endif
    if (bestsol == 3) {
      printf("\nv ");
#ifdef printFinalSolution
      for (int i = 0; i < S.nbOrignalVars; i++) {
        printf(S.model[i] == l_True ? "1" : "0");
      }
#endif
      printf("\n");
    } else if (bestsol == 4)
      printf(
          "c Could not improve the input UB. UB-1 is proved unsatisfiable\n");

    if (S.drup_file && ret == l_False) {
#ifdef BIN_DRUP
      fputc('a', S.drup_file);
      fputc(0, S.drup_file);
#else
      fprintf(S.drup_file, "0\n");
#endif
    }
    if (S.drup_file && S.drup_file != stdout) fclose(S.drup_file);

#ifndef NDEBUG
    if (ret == l_True) {
      if (useProjection && argc == 1) {
        projection.checkStdin(S);
      } else {
        gzFile myin = (argc == 1) ? gzdopen(0, "rb") : gzopen(argv[1], "rb");
        if (myin) {
          check_solution_DIMACS(myin, S);
          gzclose(myin);
        }
      }
    }
#endif

#ifdef NDEBUG
    exit(ret == l_True    ? 30
         : ret == l_False ? 20
                          : 0);  // (faster than "return", which will invoke the
                                 // destructor for 'Solver')
#else
    return (ret == l_True ? 30 : ret == l_False ? 20 : 0);
#endif
  } catch (OutOfMemoryException&) {
    printf(
        "c "
        "======================================================================"
        "=========\n");
    printf("c Out of memory\n");
    printf("\ns UNKNOWN\n");
    exit(0);
  }
}
