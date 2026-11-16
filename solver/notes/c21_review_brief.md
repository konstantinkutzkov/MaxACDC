# C21: an independent review of the MaxACDC code

A brief for a reviewer who has had no part in the work. Written on 16 November 2026, at commit `377ac3a` on `main` (plus an uncommitted edit of `solver/PLAN.md` that opens this ticket). It gives the questions, where things are and the rules; it says nothing about what we think of the code, on purpose.

## What MaxACDC is

MaxACDC is a research fork of MaxCDCL 2026, an exact branch-and-bound solver for unweighted Max-SAT (soft clauses of weight 1, optional hard clauses). The fork adds pruning constraints: for each variable, a constraint that some optimal assignment satisfies, so the search may cut assignments that break it. Since the latest design they are written at the start as hard clauses through counter encodings (the switch `-acdc-encode` and its options); earlier designs are still in the code under other switches. By the project's convention every feature has a command-line switch, and with no switch the fork should behave as MaxCDCL.

The experiments currently use `-acdc-encode -acdc-max-delay=5 -acdc-budget=1 -acdc-order-delay -acdc-order-degree=-1 -acdc-gate-hard-only` (`solver/PLAN.md`, ticket C20).

## Where things are

- Repository: `/Users/konstantin.kutzkov/Desktop/Code/MaxACDC` (git, branch `main`).
- The fork: `solver/maxacdc/code` (`core/`, `simp/`, `mtl/`, `utils/`; the binary is built in `simp/`).
- The original MaxCDCL 2026, for comparison: `solver/external/maxcdcl-2026/src/MaxCDCL2026/code` (same layout; not in git). `core/Solver.cc` and `simp/Main.cc` have CRLF line endings in both trees, as in the original, so compare with `diff <(tr -d '\r' < ORIGINAL) <(tr -d '\r' < FORK)`.
- Documentation: `solver/maxacdc/FORK.md` (the fork's switches and where the code is), `solver/maxacdc/README.md`, `solver/PLAN.md` (the tickets of part 2, with a status table), `solver/notes/results.md` (measurements).
- Build: `make` in `solver/maxacdc/code/simp` (MaxCDCL's makefile, `solver/maxacdc/code/mtl/template.mk`); `make r` builds the release variant. After a change to a header, `make clean` first.
- Tests: the exactness harness `solver/tools/fuzz.py` (small random instances against brute force; the configurations it runs are in `solver/tools/fuzz_configs_maxacdc.txt`), and saved regressions in `solver/tests/regressions_maxacdc/`.
- Python tooling: `solver/tools` (runners, generators, the harness) and `solver/tools/analysis` (scripts of individual experiments).

## The questions (the user's words)

1. "Is the code clean or there are many unnecessary and obsolete code fragments."
2. "Does the code follow best practices, is it well-organized and commented."
3. "Are our changes integrated in a clean way in MaxCDCL."
4. "Are there certain simple optimizations that we can use, such as better/newer libraries (say dynamic vs static), compiler options, standard algorithmic and data structure optimizations. No need to do anything very original, just review the code critically."

## Scope

- Primary: everything the fork changes or adds against the original MaxCDCL 2026, and how it hooks into MaxCDCL's code; for question 4 also the build of the whole solver.
- Secondary, briefly: the Python tooling in `solver/tools`.
- MaxCDCL's own code is not under review, except where the fork's changes touch it or a point of question 4 concerns the whole solver.

## Rules

- Read-only: change, commit or push nothing in the repository; write only your report (below).
- Do not build inside the repository's tree and run no benchmarks: the machine is shared, and experiments use the binary in `solver/maxacdc/code/simp`. To compile or try something, copy `solver/maxacdc/code` to a temporary directory first, and keep any run there to a few seconds.
- Give file:line for every finding, and say which findings you checked (compiled, ran, counted) and which are judgments.

## The report

Write `/Users/konstantin.kutzkov/Desktop/Code/MaxACDC/solver/notes/c21_review_report.md`; if your session cannot write there, write `c21_review_report.md` in your own working directory instead and give its path in the thread. The report has:

- a summary of at most ten lines, with the most important actions;
- one section per question, findings ranked by impact; for each finding: where (file:line), what, why it matters, a suggested change, and the effort (small, medium or large);
- for question 4, an estimate of the gain where you can give one, and how to measure it;
- a list of what you did not cover.

When the report is written, say so in the thread.
