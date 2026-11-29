# MaxACDC

MaxACDC is a research fork of MaxCDCL 2026, an exact solver for unweighted MaxSAT. It eliminates low-degree variables by default. With `-acdc-encode` it also derives comparison constraints that jointly preserve an optimum and adds them as hard clauses before search. [Implementation and switches](FORK.md)

## Build

```bash
cd code/simp
make      # -O3 with assertions and the final check of the model: the build of every experiment so far
make r    # release: -O3 -DNDEBUG, without assertions and without the check of the model (maxacdc_release)
```

The binary is `code/simp/maxacdc` (`code/simp/maxacdc_release` after `make r`). Every object writes its own dependency file while it compiles (`code/mtl/template.mk`), so a change to a header rebuilds every object that includes it.

## Run

```bash
code/simp/maxacdc -acdc-encode -acdc-max-delay=5 -acdc-budget=2 -acdc-order-delay -acdc-order-degree=-1 -acdc-gate-hard-only -acdc-nonstrict -acdc-nonstrict-budget=2 instance.wcnf
```

This is the ordinary MaxACDC configuration used in the recent comparisons. A bare invocation runs low-degree elimination and native MaxCDCL. To reproduce plain MaxCDCL using the fork:

```sh
code/simp/maxacdc -no-acdc-low-degree instance.wcnf
```

Adding `-no-acdc-low-degree` to the encoder command reproduces the ordinary MaxACDC configuration from before the default changed. `-no-pre` also skips input projection unless `-acdc-low-degree` is explicitly enabled. The historical timings record the settings in effect at the time of each run.

## Choosing the solver path

From the repository root, the portfolio accepts original unweighted MaxSAT inputs, including gzip, xz and standard input. Its default wall limit is 3,600 seconds including input preparation.

```sh
python3 solver/tools/portfolio.py instance.wcnf.xz
python3 solver/tools/portfolio.py --mixed-action activate instance.wcnf.xz
python3 solver/tools/portfolio.py --model solver/results/warm_selector_45s_model.json instance.wcnf.xz
```

All-soft inputs always run the ordinary MaxACDC configuration above. A mixed input begins with native MaxCDCL on the original formula. By default it collects and observes a dormant batch, then stays plain. The second command forces one-time activation at the first eligible decision-level-zero search entry after an incumbent. The same solver continues with its learned clauses, activities, incumbent and bounds. Use `--mixed-action plain` for the uninstrumented control and `--warm-conflicts N` to require at least N conflicts before a decision. With `--model`, the dispatcher evaluates the supplied tree on checkpoint observations and sends its action to the waiting solver. The archived 45-second development fit selects stay on all mixed cases. The forced actions support training and measuring subsequent fits. [Experiment design and results](../notes/solver_selection.md)

## Preprocessing order

1. **Read and project the input.** If all clauses containing a variable mention at most two distinct other variables in total, evaluate both values for each assignment of those neighbors. Replace the incident clauses by their unavoidable cost plus any unary or binary hard or soft clauses needed to preserve the remaining cost. Revisit neighbors as their degrees fall. Save a minimizing value for each feasible row so the final model and cost can be reported on the original input. This input pass runs once, including all its cascading eliminations. DRUP proof runs use the original input.
2. **Run the first native simplification.** MaxCDCL simplifies the hard clauses under the root assignments. The encoder sees the resulting hard and soft clauses.
3. **Add the MaxACDC comparison constraints.** With `-acdc-encode`, compare the cost of flipping each remaining variable while respecting the hard clauses. The encoder applies and propagates unit deductions at the root, then rebuilds its candidates. When a round yields no more units, it encodes the selected remaining constraints as hard CNF clauses, subject to the configured budgets. At this point MaxCDCL has yet to introduce the literals it uses to represent the soft-clause objective.
4. **Simplify the augmented formula, then search.** MaxCDCL introduces its soft-clause indicators, shortens clauses, detects incompatible soft literals and initial conflicts, updates the fixed cost, and performs elimination. The surviving comparison clauses participate in normal propagation and conflict analysis. Search learns conflict clauses and tightens the objective bound. Ordinary MaxACDC generates its comparison constraints during preprocessing.

The low-degree replacement preserves the best extension cost for *every* assignment of its neighbors. The comparison constraints can discard a tied optimum. A feasible flip to the preferred value can rule out the other value when it improves or ties the cost. In the ordinary configuration, the reverse comparison requires a strict improvement to rule out the preferred value. These choices preserve at least one common optimum. [Dominance argument](../notes/c33_design.md)

### Optional unweighted schedules

| Schedule | When comparison constraints enter the formula |
|---|---|
| Ordinary `-acdc-encode` | Root units immediately, then the selected hard clauses before native soft-clause processing. |
| `-acdc-encode-after` with the encoder | Run native preprocessing first, compute the constraints on that simplified formula, then run native elimination again. |
| C53 with `-acdc-prep-clauses=0` | Insert units and the selected non-unit clauses early, then run the simplification loop. |
| C53 with `-acdc-prep-clauses=1` | Apply units early. After the first loop, compute the full encoding on the simplified formula, insert it and simplify again. |
| C53 with `-acdc-prep-clauses=2` | Compute constraints early and apply units immediately. Hold the non-unit clauses through the first loop, release those still applicable and simplify again. This is the default placement **within C53**. |

Enable C53 with `-acdc-preprocess`, together with `-acdc-encode` to add comparison constraints. The loop revisits elimination, clause shortening, unit deductions from the encoder and probing as the formula changes. Encoder revisits within a loop add units only. WMaxACDC shares the input projection and ordinary early encoder placement. [Weighted solver](../wmaxacdc/README.md)

The fork reads unweighted instances and exits with 30 for an optimum and 20 when the hard clauses are unsatisfiable. The encoder settings used in the experiments are documented in `solver/PLAN.md`.

## Tests

From `solver/`, the exactness harness runs the solver against brute force on small random instances, after the saved regressions and the known failures of `tests/regressions_maxacdc/`:

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --config=-acdc-encode --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000 --seed 1 --jobs 8
```

Add `--max2sat` for the Max 2-SAT draw, and pass `--configs tools/fuzz_configs_maxacdc.txt` instead of `--config` for every configuration of the gate.

---

The rest of this file is MaxCDCL's own README. Its build script (`tools/build.sh`) and the `bin` folder are not part of the fork.

# MaxCDCL

## Build without SCIP

```bash
# For debug mode.
./tools/build.sh -d

# For dynamically linked release mode.
./tools/build.sh

# For statically linked release mode (only supported by Linux platform).
./tools/build.sh -rs
```

## Build with SCIP

1. Build SCIP library:

```bash
# Please make sure "cmake" tool is installed.
./tools/build_scip.sh scipoptsuite-9.2.4.tgz
```

2. Build MaxCDCL:

```bash
# For debug mode.
./tools/build.sh debug-scip

# For dynamically linked release mode.
./tools/build.sh scip

# For statically linked release mode (only supported by Linux platform).
./tools/build.sh static-scip
```

## Usage

The executable binaries are in the `bin` folder.

```bash
# Get help info:
./bin/$binary_name --help

# Solve a maxsat instance:
./bin/$binary_name [options] <instance_file>
```

## References

1. Chu-Min Li, Zhenxing Xu, Jordi Coll, Felip Manyà, Djamal Habet, Kun He, Combining Clause Learning and Branch and Bound for MaxSAT, in CP-2021, volume 210 of LIPIcs, pages 38:1–38:18, Dagstuhl, Germany, 2021.

2. Li C-M, Xu Z, Coll J, Manyà F, Habet D, He K. Boosting branch-and-bound MaxSAT solvers with clause learning. AI Communications: The European Journal on Artificial Intelligence. 2022;35(2):131-151. doi:10.3233/AIC-210178.

3. Chu Min Li, Shuolin Li, Jordi Coll, Djamal Habet, Felip Manyà, and Kun He. Maxcdcl in maxsat evaluation 2024. MaxSAT Evaluation 2024 Solver and Benchmark Descriptions, pages 15–16, 2024.

4. Shuolin Li, Chu-Min Li, Jordi Coll, Djamal Habet, and Felip Manyà. Improving the lower bound in branch-and-bound algorithms for maxsat. AAAI’25/IAAI’25/EAAI’25. AAAI Press, 2025.

5. Jialu Zhang, Chu-Min Li, Sami Cherif, and Shuolin Li. Enhanced lower bound computation in branch-and-bound for maxsat. 2026. To appear in CP 2026.
