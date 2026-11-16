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

#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>  // MaxACDC (C21): write, alarm
#include <zlib.h>

#include "core/Dimacs.h"
#include "core/PrintFlags.h"
#include "simp/SimpSolver.h"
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
static void interruptedExit() {
  printf("\n");
  printf("c *** INTERRUPTED ***\n");
  if (solver->verbosity > 0) {
    // printStats(*solver);
    solver->printSummaryStat();
    printf("\n");
    printf("c *** INTERRUPTED ***\n");
  }
  if (solver->c04Count) solver->c04Print();  // MaxACDC
  if (solver->pcOn) solver->pcPrint();       // MaxACDC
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
    BoolOption c04_count("MAXACDC", "acdc-count",
                         "Count the refuted literals of bound conflicts and the "
                         "constraints C(p) they would give (C04, step 1); the "
                         "search is unchanged.",
                         false);
    BoolOption c04_fixed("MAXACDC", "acdc-fixed",
                         "Add the pruning constraints of the fixed orientation: "
                         "one per variable, oriented by the sign of the gap "
                         "(C04, step 2, first version).",
                         false);
    BoolOption c04_dump("MAXACDC", "acdc-dump",
                        "With -acdc-fixed, print every variable's constraint, "
                        "or why it has none, at the start (C04, step 3).",
                        false);
    BoolOption c12_keep("MAXACDC", "acdc-keep-reasons",
                        "With -acdc-fixed, keep the reason and conflict clauses "
                        "of the constraints as learned clauses of the local "
                        "tier, as before C12, instead of freeing them.",
                        false);
    BoolOption c12_oneway("MAXACDC", "acdc-one-way",
                          "With -acdc-fixed, check a constraint only once its "
                          "preferred literal is false, as before C12 step 2: "
                          "the check never forces the preferred literal.",
                          false);
    IntOption c14_clauses("MAXACDC", "acdc-clauses",
                          "With -acdc-fixed, write the family of every "
                          "constraint that has at most this many clauses as "
                          "permanent clauses, and let the check skip it (C14, "
                          "way (a)). 0: off.",
                          0, IntRange(0, INT32_MAX));
    BoolOption c13_lookahead("MAXACDC", "acdc-lookahead",
                             "With -acdc-fixed, let the first phase of the "
                             "lookahead use the constraints, with running "
                             "counts of their true terms (C13).",
                             false);
    IntOption c13_check("MAXACDC", "acdc-lookahead-check",
                        "With -acdc-fixed and -acdc-lookahead, check at run time "
                        "the conditions of Lemma L: the explanations always, the "
                        "running counts and the fixpoint every N-th time (C13, "
                        "step 4). A violation aborts. 0: off.",
                        0, IntRange(0, INT32_MAX));
    StringOption c13_trace("MAXACDC", "acdc-trace",
                           "With -acdc-fixed and -acdc-lookahead, write a trace "
                           "of the lookahead's contradictions to this file "
                           "(gzip), for the necessity test (C13, step 7); the "
                           "search is unchanged.",
                           "");
    BoolOption c16_rename("MAXACDC", "acdc-rename-map",
                          "With -acdc-fixed, keep the constraints that mention a "
                          "variable that MaxCDCL has replaced by an equivalent "
                          "literal or eliminated: rebuild them from their masters "
                          "through MaxCDCL's table instead of skipping them (C16).",
                          false);
    StringOption c15_use("MAXACDC", "acdc-use",
                         "With -acdc-encode, or with -acdc-fixed and -acdc-clauses, "
                         "count the uses of each clause written at the start and "
                         "write them to this file at the end of the run (C15, step "
                         "1; C20, step 1); the search is unchanged.",
                         "");
    IntOption c15_sample("MAXACDC", "acdc-sample",
                         "With -acdc-fixed, keep the clauses that our check creates "
                         "most often, chosen by a frequent-items summary "
                         "(SpaceSaving), within this percent of the memory of the "
                         "whole family as clauses (C15). 0: off.",
                         0, IntRange(0, 100));
    IntOption c15_sample_kb("MAXACDC", "acdc-sample-kb",
                            "With -acdc-sample, the cap on the sample's memory, in "
                            "KB (C15).",
                            4096, IntRange(1, INT32_MAX));
    StringOption c08_nodes("MAXACDC", "acdc-nodes",
                           "With -acdc-fixed, write the assignment of the original "
                           "variables at each decision of the search (up to 50,000), "
                           "for the offline test of sums of constraints (C08, step "
                           "1); the search is unchanged.",
                           "");
    BoolOption c18_encode("MAXACDC", "acdc-encode",
                          "Give every variable its constraint of Lemma 2.4' and write it "
                          "at the start as clauses in its smallest exact form (C17, C18; "
                          "working name). Not with -acdc-fixed.",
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
    BoolOption c20_delay_log("MAXACDC", "acdc-delay-log",
                             "With -acdc-max-delay=<D>, use max(D, floor(log2 of the variables)) as the gate (C20).",
                             false);
    BoolOption c20_dummy_long("MAXACDC", "acdc-dummy-long",
                              "Debug (C20): in place of each one-clause constraint the delay gate leaves out, an "
                              "inert clause of the same length (a hard clause plus random literals).",
                              false);
    StringOption c20_dummy_model("MAXACDC", "acdc-dummy-model",
                                 "Debug (C20), with -acdc-dummy-long: the 'v' line of an optimal solution; the inert "
                                 "clauses are then random literals, one of them true in it.",
                                 "");
    BoolOption c20_gate_hard_only("MAXACDC", "acdc-gate-hard-only",
                                  "With -acdc-max-delay, apply the delay gate and the order by delay only when the "
                                  "formula has hard clauses (C20).",
                                  false);
    BoolOption c18_dump("MAXACDC", "acdc-encode-dump",
                        "With -acdc-encode, print the level-0 literals, the constraints "
                        "and every clause written (C18).",
                        false);

#ifdef FLAG_USE_SCIP
    IntOption scip_cpu_lim("MAIN", "scip-cpu-lim",
                           "Limit on CPU time for SCIP preprocessing.\n", 200,
                           IntRange(0, INT32_MAX));
#endif

    parseOptions(argc, argv, true);

    SimpSolver S;
    double initial_time = cpuTime();

    if (!pre) S.eliminate(true);

    S.parsing = true;
    S.verbosity = verb;
    S.c04Count = c04_count;
    S.pcOn = c04_fixed;
    S.pcDump = c04_dump;
    S.pcKeep = c12_keep;
    S.pcOneWay = c12_oneway;
    S.pcClausesMax = c14_clauses;
    S.pcLookahead = c13_lookahead;
    S.pcRename = c16_rename;  // MaxACDC (C16)
    if (S.pcRename && !c04_fixed) {
      printf("c acdc-rename-map needs -acdc-fixed\n");
      exit(1);
    }
    S.lkCheck = c13_check;  // MaxACDC (C13, step 4)
    if (S.lkCheck > 0 && !(c04_fixed && c13_lookahead)) {
      printf("c acdc-lookahead-check needs -acdc-fixed and -acdc-lookahead\n");
      exit(1);
    }
    S.pcTracePath = (const char*)c13_trace;  // MaxACDC (C13, step 7a)
    S.pcTraceOn = !S.pcTracePath.empty();
    if (S.pcTraceOn && !(c04_fixed && c13_lookahead)) {
      printf("c acdc-trace needs -acdc-fixed and -acdc-lookahead\n");
      exit(1);
    }
    S.useCountPath = (const char*)c15_use;  // MaxACDC (C15, step 1)
    S.useOn = !S.useCountPath.empty();
    if (S.useOn && !((c04_fixed && c14_clauses > 0) || c18_encode)) {  // C20: also with -acdc-encode
      printf("c acdc-use needs -acdc-fixed and -acdc-clauses, or -acdc-encode\n");
      exit(1);
    }
    S.smpPercent = c15_sample;  // MaxACDC (C15)
    S.smpCapKB = c15_sample_kb;
    S.smpOn = S.smpPercent > 0;
    if (S.smpOn && !c04_fixed) {
      printf("c acdc-sample needs -acdc-fixed\n");
      exit(1);
    }
    if (S.smpOn && c14_clauses > 0) {
      printf("c acdc-sample does not go with -acdc-clauses\n");
      exit(1);
    }
    S.hookOn = S.useOn || S.smpOn;
    S.nodesPath = (const char*)c08_nodes;  // MaxACDC (C08, step 1)
    S.nodesOn = !S.nodesPath.empty();
    if (S.nodesOn && !c04_fixed) {
      printf("c acdc-nodes needs -acdc-fixed\n");
      exit(1);
    }
    S.encOn = c18_encode;  // MaxACDC (C18)
    S.encDump = c18_dump;
    S.encBudget = c20_budget;  // MaxACDC (C20, step 3)
    S.encMaxDelay = c20_max_delay;  // MaxACDC (C20, step 4)
    S.encOrderDelay = c20_order_delay;
    S.encOrderDegree = c20_order_degree;  // MaxACDC (C20, step 5)
    S.encDelayLog = c20_delay_log;  // MaxACDC (C20, step 6)
    S.encDummyLong = c20_dummy_long;  // MaxACDC (C20, a control)
    S.encDummyModel = (const char*)c20_dummy_model;
    S.encGateHardOnly = c20_gate_hard_only;  // MaxACDC (C20, step 6)
    if (S.encGateHardOnly && S.encMaxDelay < 0) {
      printf("c acdc-gate-hard-only needs -acdc-max-delay\n");
      exit(1);
    }
    if (S.encDummyLong && S.encMaxDelay < 0) {
      printf("c acdc-dummy-long needs -acdc-max-delay\n");
      exit(1);
    }
    if (S.encDelayLog && S.encMaxDelay < 0) {
      printf("c acdc-delay-log needs -acdc-max-delay\n");
      exit(1);
    }
    if ((S.encBudget > 0 || S.encMaxDelay >= 0 || S.encOrderDelay || S.encOrderDegree != 0) && !S.encOn) {
      printf("c acdc-budget, -acdc-max-delay, -acdc-order-delay and -acdc-order-degree need -acdc-encode\n");
      exit(1);
    }
    if (S.encOn && c04_fixed) {
      printf("c acdc-encode cannot be combined with -acdc-fixed\n");
      exit(1);
    }
    if (S.encDump && !S.encOn) {
      printf("c acdc-encode-dump needs -acdc-encode\n");
      exit(1);
    }
    // MaxACDC (C21): a switch that would have no effect stops the run, so that an omission on the
    // command line cannot pass for an experiment (the review's Q2.4).
    if (!c04_fixed && (c04_dump || c12_keep || c12_oneway || c14_clauses > 0 || c13_lookahead)) {
      printf("c acdc-dump, -acdc-keep-reasons, -acdc-one-way, -acdc-clauses and -acdc-lookahead need -acdc-fixed\n");
      exit(1);
    }
    if (c15_sample_kb != 4096 && !S.smpOn) {  // 4096: the option's default
      printf("c acdc-sample-kb needs -acdc-sample\n");
      exit(1);
    }
    if (!S.encDummyModel.empty() && !S.encDummyLong) {
      printf("c acdc-dummy-model needs -acdc-dummy-long\n");
      exit(1);
    }
    if ((S.encOrderDelay || S.encOrderDegree != 0) && !(S.encBudget > 0)) {
      printf("c acdc-order-delay and -acdc-order-degree need -acdc-budget\n");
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

    parse_DIMACS(in, S);
    gzclose(in);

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
    if (S.verbosity > 0)
      printf(
          "c |  Parse time:           %12.2f s                                 "
          "      |\n",
          parsed_time - initial_time);

    S.parsing = false;
    S.setFrozenVars();
    S.eliminate(true);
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

    if (!S.okay()) {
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

    if (S.c04Count) S.c04Print();  // MaxACDC
    if (S.pcOn) S.pcPrint();       // MaxACDC
    if (S.encOn) S.encPrint();     // MaxACDC (C18)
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
      gzFile myin = (argc == 1) ? gzdopen(0, "rb") : gzopen(argv[1], "rb");
      check_solution_DIMACS(myin, S);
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
