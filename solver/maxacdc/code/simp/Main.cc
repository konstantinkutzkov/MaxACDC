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
  if (solver->trailOut) fflush(solver->trailOut);  // MaxACDC (C20): -acdc-conflict-trail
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
    // MaxACDC, C21 (17 Nov): the switches of the native constraints were removed (-acdc-fixed with
    // the switches that needed it, and -acdc-count); their code is at the git tag acdc-fixed-last.
    StringOption c15_use("MAXACDC", "acdc-use",
                         "With -acdc-encode, count the uses of each clause written "
                         "at the start and write them to this file at the end of the "
                         "run (C15, step 1; C20, step 1); the search is unchanged.",
                         "");
    StringOption c20_trail("MAXACDC", "acdc-conflict-trail",
                           "Write one line at every conflict of the search to this file: "
                           "its number, its kind, the upper bound, the decision level and "
                           "the values of the original variables (C20, 17 Nov); the search "
                           "is unchanged.",
                           "");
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
    BoolOption c43_orient_short("MAXACDC", "acdc-orient-short",
                                "With -acdc-encode, orient each variable by its unit and binary soft clauses only, "
                                "the rule until 21 Nov; by default every soft clause of two or more literals "
                                "counts (C43).",
                                false);
    IntOption c20_order_degree("MAXACDC", "acdc-order-degree",
                               "With -acdc-budget, order the constraints after the delay by the mean degree of their "
                               "variables in short hard clauses: 1 highest first, -1 lowest first, 0 off (C20).",
                               0, IntRange(-1, 1));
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
    BoolOption c33_nonstrict("MAXACDC", "acdc-nonstrict",
                             "With -acdc-encode, also give every variable the non-strict constraint of its "
                             "non-preferred literal: with the preferred literal true, setting the other must not "
                             "satisfy strictly more soft clauses (C33; working name).",
                             false);
    IntOption c47_measure("MAXACDC", "acdc-budget-measure",
                          "With -acdc-budget or -acdc-nonstrict-budget, the size the budget counts: 0 the estimate "
                          "before the inlining (C20); 1 the clauses and literals a constraint adds after the "
                          "inlining, each within the budget times the formula's (C47).",
                          0, IntRange(0, 1));
    BoolOption c47_dedup("MAXACDC", "acdc-dedup",
                         "With -acdc-encode, write each identical clause once (C47).", false);
    IntOption c51_esc_ticks("MAXACDC", "acdc-esc-ticks",
                            "With -acdc-encode, a safety net for the escape tests: the propagation ticks they may "
                            "spend, past which no test starts and the escape stays in its constraint (C51; MaxCDCL "
                            "bounds each of its simplifications by 10^9 ticks); 0: none.",
                            1000000000, IntRange(0, INT32_MAX));
    IntOption c51_esc_seed("MAXACDC", "acdc-esc-seed",
                           "With -acdc-encode, the seed of the escape tests' random order (C51).", 1,
                           IntRange(0, INT32_MAX));
    IntOption c51_esc_yield("MAXACDC", "acdc-esc-yield",
                            "With -acdc-encode, a phase of escape tests stops when its yield is predicted below "
                            "one result per <n> propagation ticks (C51); 0: never.",
                            10000000, IntRange(0, INT32_MAX));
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
    DoubleOption c39_trial("MAXACDC", "acdc-trial",
                           "With -acdc-encode, a trial of <seconds> of CPU in which the constraints are built "
                           "but dormant, so that MaxCDCL's search runs as without them; 0: off (C39; working name).",
                           0, DoubleRange(0, true, 1e9, true));
    BoolOption c39_observe("MAXACDC", "acdc-trial-observe",
                           "With -acdc-trial, never attach the dormant constraints (C39).", false);
    BoolOption c39_control("MAXACDC", "acdc-trial-control",
                           "With -acdc-trial-probes, also fork the control at each probe: the same lookahead without "
                           "the dormant clauses (C39).",
                           false);
    IntOption c39_probes("MAXACDC", "acdc-trial-probes",
                         "With -acdc-trial, the lookahead probes aimed at during the trial, spaced in CPU time, "
                         "each in a copy of the process; 0: none (C39).",
                         0, IntRange(0, 1000000));
    BoolOption c53_preprocess("MAXACDC", "acdc-preprocess",
                              "C53's preprocessing loop: MaxCDCL's simplifications until a whole round changes "
                              "nothing, with its rules and without its work budgets; with -acdc-encode our units "
                              "first and our other clauses after the loop (C53, steps 2 and 2b; working name).",
                              false);
    BoolOption c53_prep_audit("MAXACDC", "acdc-prep-audit",
                              "With -acdc-preprocess, repeat all enabled loop procedures when the scheduler would "
                              "stop; report which change the formula and continue until a confirmation round makes "
                              "no change.",
                              false);
    IntOption c53_prep_clauses("MAXACDC", "acdc-prep-clauses",
                               "With -acdc-preprocess and -acdc-encode, when our clauses enter the formula: 0 at "
                               "once, 1 written after the loop on the final formula, 2 held back and released "
                               "after the loop; our units come at once and the loop runs the encoder again "
                               "(C53, step 2c).",
                               2, IntRange(0, 2));
    BoolOption c53_prep_esc_long("MAXACDC", "acdc-prep-esc-long",
                                 "With -acdc-preprocess and -acdc-encode, the loop's runs of the encoder (units only) "
                                 "also test the long escapes, which can fix a literal when all are refuted (C53, "
                                 "step 2c).",
                                 true);
    IntOption c53_prep_plain("MAXACDC", "acdc-prep-plain",
                             "With -acdc-preprocess, parts of the loop as MaxCDCL runs them (a research switch, C53 "
                             "step 2c): 1 the elimination once with its budgets, 2 the shortening with its budget and "
                             "not again, 4 no encoder runs in the loop, 8 no probing in the loop, 16 the shortening "
                             "leaves our clauses as they are; a sum combines them.",
                             0, IntRange(0, 31));
    BoolOption low_degree("MAXACDC", "acdc-low-degree",
                          "Exactly project input variables with at most two distinct neighbors "
                          "before simplification and reconstruct their original assignments.", true);
    BoolOption c53_prep_only("MAXACDC", "acdc-prep-only",
                             "Stop when the search starts, after the line c prep {...} that gives the "
                             "preprocessing's steps (C53, step 1; for measuring the preprocessing alone).",
                             false);
    BoolOption c52_after("MAXACDC", "acdc-encode-after",
                         "With -acdc-encode, compute and write the constraints after MaxCDCL's own simplification, "
                         "from the problem its search solves (soft clauses read back from their definitions), and let "
                         "MaxCDCL simplify again (C52; working name).",
                         false);
    // MaxACDC, C39 part 2 (25 Nov; notes/c39_drop_design.md): the drop rule, in its observe mode for now
    const int64_t dropFirstDefault = 5000000000LL;  // about a minute at a median 80 million ticks per CPU second (the checks, 26 Nov)
    BoolOption c39_drop("MAXACDC", "acdc-drop",
                        "With -acdc-encode, drop the constraints that do not work (C39 part 2); not built yet: "
                        "use -acdc-drop-observe.",
                        false);
    BoolOption c39_drop_observe("MAXACDC", "acdc-drop-observe",
                                "With -acdc-encode, compute the drop rule's measures and decisions at its checks and "
                                "print them (c acdc-drop lines); nothing is dropped and the search is unchanged "
                                "(C39 part 2).",
                                false);
    Int64Option c39_drop_first("MAXACDC", "acdc-drop-first",
                               "With -acdc-drop-observe, MaxCDCL's propagation ticks in the search before the first "
                               "check; the next checks come at 2, 4, 8, ... times as many (C39 part 2).",
                               dropFirstDefault, Int64Range(1, INT64_MAX));
    DoubleOption c39_drop_ratio("MAXACDC", "acdc-drop-ratio",
                                "With -acdc-drop-observe, the rule drops every constraint when their share of the "
                                "conflicts is below their share of the clause reads divided by this (C39 part 2).",
                                2.0, DoubleRange(0, false, 1e9, true));

#ifdef FLAG_USE_SCIP
    IntOption scip_cpu_lim("MAIN", "scip-cpu-lim",
                           "Limit on CPU time for SCIP preprocessing.\n", 200,
                           IntRange(0, INT32_MAX));
#endif

    // -no-pre disables the default pass; callers can still request projection by itself.
    const bool requestedLowDegree = std::find(argv + 1, argv + argc, std::string("-acdc-low-degree")) != argv + argc;
    parseOptions(argc, argv, true);

    SimpSolver S;
    double initial_time = cpuTime();
    S.prepBegin("parse");  // MaxACDC (C53, step 1): the preprocessing's steps

    if (!pre) S.eliminate(true);

    S.parsing = true;
    S.verbosity = verb;
    S.useCountPath = (const char*)c15_use;  // MaxACDC (C15, step 1)
    S.useOn = !S.useCountPath.empty();
    if (S.useOn && !c18_encode) {
      printf("c acdc-use needs -acdc-encode\n");
      exit(1);
    }
    S.hookOn = S.useOn;
    // MaxACDC (C39 part 2, 25 Nov): the drop rule's observe mode (its own table, not the counters' records)
    if (c39_drop) {
      printf("c acdc-drop: the dropping is not built yet (C39 part 2, step 3); use -acdc-drop-observe\n");
      exit(1);
    }
    S.dropOn = c39_drop_observe;
    if (S.dropOn && !c18_encode) {
      printf("c acdc-drop-observe needs -acdc-encode\n");
      exit(1);
    }
    if (!S.dropOn && ((int64_t)c39_drop_first != dropFirstDefault || (double)c39_drop_ratio != 2.0)) {
      printf("c acdc-drop-first and -acdc-drop-ratio need -acdc-drop-observe\n");
      exit(1);
    }
    S.dropFirst = c39_drop_first;
    S.dropRatio = c39_drop_ratio;
    S.hookOn = S.useOn || S.dropOn;     // the clause-use hooks of the search and the lookahead
    S.encOwners = S.useOn || S.dropOn;  // the encoder records each clause's constraint
    if (*(const char*)c20_trail) {  // MaxACDC (C20, 17 Nov): -acdc-conflict-trail
      S.trailOut = fopen((const char*)c20_trail, "w");
      if (S.trailOut == NULL) {
        printf("c acdc-conflict-trail: cannot write %s\n", (const char*)c20_trail);
        exit(1);
      }
      setvbuf(S.trailOut, NULL, _IOFBF, 1 << 20);
    }
    S.encOn = c18_encode;  // MaxACDC (C18)
    S.encDump = c18_dump;
    S.encBudget = c20_budget;  // MaxACDC (C20, step 3)
    S.encMaxDelay = c20_max_delay;  // MaxACDC (C20, step 4)
    S.encOrderDelay = c20_order_delay;
    S.encOrientShort = c43_orient_short;  // MaxACDC (C43)
    S.encOrderDegree = c20_order_degree;  // MaxACDC (C20, step 5)
    S.encDummyLong = c20_dummy_long;  // MaxACDC (C20, a control)
    S.encDummyModel = (const char*)c20_dummy_model;
    S.encGateHardOnly = c20_gate_hard_only;  // MaxACDC (C20, step 6)
    S.encNs = c33_nonstrict;  // MaxACDC (C33)
    S.encNsBudget = c33_nonstrict_budget;
    S.encMeasure = c47_measure;  // MaxACDC (C47, step 2)
    S.encDedup = c47_dedup;
    S.encEscTicksMax = (uint64_t)(int)c51_esc_ticks;  // MaxACDC (C51)
    S.encEscSeed = (uint64_t)(int)c51_esc_seed;
    S.encEscYield = (uint64_t)(int)c51_esc_yield;
    S.encWarm = warm_action;
    S.encWarmConflicts = warm_conflicts;
    S.warmFingerprint = warm_fingerprint;
    S.encWarmStartWall = processStart;
    S.encTrial = c39_trial;  // MaxACDC (C39)
    S.encTrialObserve = c39_observe;
    S.encTrialProbes = c39_probes;
    S.encTrialControl = c39_control;
    S.encAfter = c52_after;  // MaxACDC (C52)
    S.prepOnly = c53_prep_only;  // MaxACDC (C53, step 1)
    S.prepLoop = c53_preprocess;  // MaxACDC (C53, step 2)
    S.prepAudit = c53_prep_audit;
    if (S.prepAudit && !S.prepLoop) {
      printf("c acdc-prep-audit needs -acdc-preprocess\n");
      exit(1);
    }
    S.prepClauses = c53_prep_clauses;  // MaxACDC (C53, step 2c)
    S.encUnitsLong = c53_prep_esc_long;
    S.prepPlain = c53_prep_plain;
    if (!c53_prep_esc_long && !(S.prepLoop && S.encOn)) {
      printf("c acdc-prep-esc-long needs -acdc-preprocess and -acdc-encode\n");
      exit(1);
    }
    if (c53_prep_clauses != 2 && !(S.prepLoop && S.encOn)) {
      printf("c acdc-prep-clauses needs -acdc-preprocess and -acdc-encode\n");
      exit(1);
    }
    if (S.prepLoop) {  // MaxACDC (C53, step 2c): the escape tests run to their end too (no yield stop, no net)
      S.encEscYield = 0;
      S.encEscTicksMax = 0;
    }
    if (S.prepLoop && S.encAfter) {
      printf("c acdc-preprocess and -acdc-encode-after cannot go together\n");
      exit(1);
    }
    if (S.prepLoop && S.encTrial > 0) {
      printf("c acdc-preprocess and -acdc-trial cannot go together\n");
      exit(1);
    }
    if (S.encAfter && !S.encOn) {
      printf("c acdc-encode-after needs -acdc-encode\n");
      exit(1);
    }
    if (S.encAfter && S.encTrial > 0) {  // the dormant trial builds its constraints at the old place
      printf("c acdc-encode-after and -acdc-trial cannot go together\n");
      exit(1);
    }
    if (S.encGateHardOnly && S.encMaxDelay < 0) {
      printf("c acdc-gate-hard-only needs -acdc-max-delay\n");
      exit(1);
    }
    if (S.encDummyLong && S.encMaxDelay < 0) {
      printf("c acdc-dummy-long needs -acdc-max-delay\n");
      exit(1);
    }
    if ((S.encBudget > 0 || S.encMaxDelay >= 0 || S.encOrderDelay || S.encOrderDegree != 0) && !S.encOn) {
      printf("c acdc-budget, -acdc-max-delay, -acdc-order-delay and -acdc-order-degree need -acdc-encode\n");
      exit(1);
    }
    if (S.encOrientShort && !S.encOn) {
      printf("c acdc-orient-short needs -acdc-encode\n");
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
    if (S.encMeasure != 0 && !(S.encBudget > 0 || S.encNsBudget > 0)) {  // MaxACDC (C47)
      printf("c acdc-budget-measure needs -acdc-budget or -acdc-nonstrict-budget\n");
      exit(1);
    }
    if (S.encDedup && !S.encOn) {
      printf("c acdc-dedup needs -acdc-encode\n");
      exit(1);
    }
    if (S.encWarm && (!S.encOn || S.encAfter || S.prepLoop || requestedLowDegree || S.encTrial > 0 ||
                      S.encDummyLong || S.useOn || S.dropOn || drup || strlen(drup_file))) {
      printf("c acdc-warm needs -acdc-encode and native preprocessing, without dummy clauses, trials, use/drop instrumentation or DRUP\n");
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
    if (S.encTrial > 0 && !S.encOn) {  // MaxACDC (C39)
      printf("c acdc-trial needs -acdc-encode\n");
      exit(1);
    }
    if (S.encTrialObserve && !(S.encTrial > 0)) {
      printf("c acdc-trial-observe needs -acdc-trial\n");
      exit(1);
    }
    if (S.encTrialProbes > 0 && !(S.encTrial > 0)) {
      printf("c acdc-trial-probes needs -acdc-trial\n");
      exit(1);
    }
    if (S.encTrialControl && S.encTrialProbes <= 0) {
      printf("c acdc-trial-control needs -acdc-trial-probes\n");
      exit(1);
    }
    if (S.encTrial > 0 && !S.encTrialObserve) {  // C39, steps 1 to 3: nothing is attached yet
      printf("c acdc-trial attaches nothing yet (C39, step 4): add -acdc-trial-observe\n");
      exit(1);
    }
    if (S.encTrial > 0 && S.dropOn) {  // C39 part 2: the drop rule judges the constraints given to MaxCDCL
      printf("c acdc-trial and -acdc-drop-observe cannot go together\n");
      exit(1);
    }
    if (S.encTrial > 0 && S.useOn) {  // the counters of -acdc-use need the clauses given to MaxCDCL
      printf("c acdc-trial and -acdc-use cannot go together\n");
      exit(1);
    }
    // MaxACDC (C21): a switch that would have no effect stops the run, so that an omission on the
    // command line cannot pass for an experiment (the review's Q2.4).
    if (!S.encDummyModel.empty() && !S.encDummyLong) {
      printf("c acdc-dummy-model needs -acdc-dummy-long\n");
      exit(1);
    }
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
