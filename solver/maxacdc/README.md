# MaxACDC

MaxACDC is a research fork of MaxCDCL 2026, an exact solver for unweighted Max-SAT. It adds pruning constraints: for each variable, a constraint that some optimal assignment satisfies, written at the start as hard clauses through counter encodings. With no switch it runs as MaxCDCL. The switches, the design and where the code is: [FORK.md](FORK.md); the tickets and the measurements: `solver/PLAN.md` and `solver/notes/results.md`.

## Build

```bash
cd code/simp
make      # -O3 with assertions and the final check of the model: the build of every experiment so far
make r    # release: -O3 -DNDEBUG, without assertions and without the check of the model (maxacdc_release)
```

The binary is `code/simp/maxacdc` (`code/simp/maxacdc_release` after `make r`). Every object writes its own dependency file while it compiles (`code/mtl/template.mk`), so a change to a header rebuilds every object that includes it.

## Run

```bash
code/simp/maxacdc -acdc-encode -acdc-max-delay=5 -acdc-budget=1 -acdc-order-delay -acdc-order-degree=-1 -acdc-gate-hard-only instance.wcnf
```

These are the switches of the current experiments (`solver/PLAN.md`, C20). The fork reads unweighted instances only, and exits with 30 for an optimum and 20 when the hard clauses are unsatisfiable. A switch that would have no effect, for lack of the switch it needs, stops the run with a message.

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
