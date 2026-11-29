# WMaxACDC

## Preprocessing

Build the project fork with `make -C code/simp` (assertions and final model check)
or `make -C code/simp r` (release). Run from this directory, for example:

```sh
code/simp/wmaxacdc -acdc-encode instance.wcnf.gz
```

Low-degree elimination is enabled by default, including when the encoder is off.
Use `-no-acdc-low-degree` to disable it. `-no-pre` also skips it unless
`-acdc-low-degree` is explicitly enabled. It projects a variable when its
incident hard and soft clauses together contain at most two distinct other
variables. The preprocessing records the best extension for each assignment
of those neighbors, the unavoidable cost, and any residual hard or weighted
constraints. Elimination continues as neighbors become eligible. Objective
values, supplied bounds and the final model refer to the original input.
The `c low-degree` line reports the eliminated variable count, offset,
feasibility and CPU seconds spent reducing the clauses.

For lexicographically weighted instances, WMaxACDC also uses the reduced
formula in its temporary weight-layer hardening trials. The final weighted
solver first simplifies the hard clauses. With `-acdc-encode`, it then
propagates the encoder's root units and installs the selected comparison
constraints as hard clauses before creating the soft-clause indicators.
The temporary hardening trials skip this encoding. Native preprocessing
and search operate on the resulting formula.

The weight sums must fit below `INT64_MAX` for the solver's exclusive bound.
If encoding the residual penalties would exceed that limit, the solver uses
the original formula. With `-drup` it uses the original formula so the proof
refers to that input.

## Upstream WMaxCDCL build instructions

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

2. Build WMaxCDCL:

```bash
# For debug mode.
./tools/build.sh debug-scip

# For dynamically linked release mode.
./tools/build.sh scip

# For statically linked release mode (only supported by Linux platform).
./tools/build.sh static-scip
```

## Usage

The executable binaries (`$binary_name`) are in the `bin` folder, such as `wmaxcdcl_static`, `wmaxcdcl_static_scip`, and so on.

```bash
# Get help info:
./bin/$binary_name --help

# Solve a maxsat instance:
./bin/$binary_name [options] <instance_file>
```

## References

1. Chu-Min Li, Zhenxing Xu, Jordi Coll, Felip Manyà, Djamal Habet, Kun He, Combining Clause Learning and Branch and Bound for MaxSAT, in CP-2021, volume 210 of LIPIcs, pages 38:1–38:18, Dagstuhl, Germany, 2021.

2. Li C-M, Xu Z, Coll J, Manyà F, Habet D, He K. Boosting branch-and-bound MaxSAT solvers with clause learning. AI Communications: The European Journal on Artificial Intelligence. 2022;35(2):131-151. doi:10.3233/AIC-210178.
  
3. Shuolin Li, Chu Min Li, Jordi Coll, Djamal Habet, Felip Many`a, and Kun He. Wmaxcdcl in maxsat evaluation 2024. MaxSAT Evaluation 2024 Solver and Benchmark Descriptions, pages 17–18, 2024.

4. Shuolin Li, Chu-Min Li, Jordi Coll, Djamal Habet, and Felip Manyà. Improving the lower bound in branch-and-bound algorithms for maxsat. AAAI’25/IAAI’25/EAAI’25. AAAI Press, 2025.

5. Jordi Coll, Chu-Min Li, Shuolin Li, Djamal Habet, and Felip Many`a. Solving weighted maximum satisfiability with branch and bound and clause learning. Computers & Operations Research, 183:107195, 2025.

6. Jialu Zhang, Chu-Min Li, Sami Cherif, and Shuolin Li. Weight-aware branch-and-bound for weighted maximum satisfiability. 2026. To appear in proceedings of IJCAI-26.
