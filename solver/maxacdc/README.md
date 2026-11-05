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
