# External baseline solvers (T20)

This folder holds the external solvers for T20. Git ignores everything here except this file. Each solver has its own folder with the downloaded archive and, in `src/`, its unpacked copy. All files were downloaded on 2026-11-05.

| Folder | Solver | Archive | Source | Bytes |
|---|---|---|---|---:|
| `uwrmaxsat-2026/` | UWrMaxSAT 2026, winner of both exact tracks of the 2026 evaluation | `solver-UWrMaxSAT-2026.zip` | MaxSAT Evaluation 2026, Zenodo record [21358014](https://doi.org/10.5281/zenodo.21358014) | 48,376,781 |
| `maxcdcl-2026/` | MaxCDCL 2026, branch and bound with clause learning (unweighted) | `solver-MaxCDCL2026.zip` | same | 36,250,895 |
| `wmaxcdcl-2026/` | WMaxCDCL 2026, its weighted version | `solver-WMaxCDCL2026.zip` | same | 36,953,956 |
| `evalmaxsat-2026/` | EvalMaxSAT, core-guided | `solver-EvalMaxSAT.zip` | same | 4,730,038 |
| `enmaxcdcl-cp26/` | enMaxCDCL, MaxCDCL with the bounds of the CP 2026 paper | `enMaxCDCL_CP26-df06dd9.zip` | [zjl9959/enMaxCDCL_CP26](https://github.com/zjl9959/enMaxCDCL_CP26), commit df06dd95c72000d31316cac6dc80cb2d43436fe2 | 30,841,295 |
| `biqcrunch-2.0/` | BiqCrunch 2.0, SDP-based branch and bound for Max-Cut and binary quadratic problems | `BiqCrunch2.0.tar.gz` | [BiqCrunch download page](https://biqcrunch.lipn.univ-paris13.fr/BiqCrunch/download) | 1,260,756 |
| `biqcrunch-tools/` | BiqCrunch converters, including the one for Max-Cut | `BiqCrunch-tools.tar.gz` | same | 14,079 |

The MD5 sums of the four Zenodo archives match the record. SHA-256 sums of all seven archives:

```
dd0b700121c2d642fac343b12957868ae9a84a8773c826bbd2492896ecdc58aa  uwrmaxsat-2026/solver-UWrMaxSAT-2026.zip
3c37e38d87a32cfe300f39cdac74cc065734455f9012af5eac57b13bbff864b6  maxcdcl-2026/solver-MaxCDCL2026.zip
9c58b8245f02959c52828532692136c22b6d177c26282d8567a4e00dab778fa8  wmaxcdcl-2026/solver-WMaxCDCL2026.zip
f51a8b87fc7f0faf33334a61c8a419a7787dea0547d3e2aab7e88fffdd227632  evalmaxsat-2026/solver-EvalMaxSAT.zip
2e383d668b52cd4dced90ae1c818c54a79ce6a546ba2d85818c31d3605f3acf5  enmaxcdcl-cp26/enMaxCDCL_CP26-df06dd9.zip
b302a0d3562ae9081e5ac8791d9dc9eeb365b51d1613c9c376a150702db5ac9e  biqcrunch-2.0/BiqCrunch2.0.tar.gz
9b23dee1ded2a075c48bb5891e23bd86e6eed5e4128aa63ecd85a01165d6d90c  biqcrunch-tools/BiqCrunch-tools.tar.gz
```

The archives contain no absolute paths, no `..` entries and no symbolic links.

Builds (2026-11-05, macOS 27.2 on arm64, Apple clang). The logs are in `logs/`.
- `maxcdcl-2026/`: `make` in `code/simp`, without SCIP; the binary is copied to `bin/maxcdcl`. This is the configuration MaxCDCL2026 of the evaluation. It handles only unweighted instances: on a weighted file in the 2022 format, it stops at the assertion `weight == 1`.
- `wmaxcdcl-2026/`: the same, giving `bin/wmaxcdcl` (WMaxCDCL2026).
- `enmaxcdcl-cp26/`: `make` in `codes/enMaxCDCL/simp`, giving `maxcdcl` there. The five other variants are not built.
- MaxCDCL and WMaxCDCL with SCIP (the variants S2 and S6 of the evaluation): `./tools/build_scip.sh scipoptsuite-9.2.4.tgz` once in `maxcdcl-2026/src/MaxCDCL2026`. WMaxCDCL ships the same script and tarball, so its `code/deps/scipoptsuite` is a link to that build. Then `./tools/build.sh scip` in each, which gives `bin/maxcdcl_scip` and `bin/wmaxcdcl_scip`.
- The variants O3 first run open-wbo, which is included only as a Linux binary, so they are left out.
- `uwrmaxsat-2026/`: the evaluation's `code/build_all`, with SCIP 10.0.2 built with GMP, MPFR and Boost from Homebrew; the binary is `bin/uwrmaxsat`. The archive ships a Linux `code/cadical/build/libcadical.a`, which `ar rc` would extend, so that folder is deleted first.
- `evalmaxsat-2026/`: CMake, with `-DNCLOSEFROM` for CaDiCaL and `-D_LIBCPP_ENABLE_CXX20_REMOVED_TYPE_TRAITS` for CLI11 (`std::result_of`). The binary is `code/build/main/EvalMaxSAT_bin`.
  - Its CMake build fetches SoPlex v8.0.1 (commit c69290aaa1748bc3a62d2f56837ad1615b848526) from [scipopt/soplex](https://github.com/scipopt/soplex) during configuration. It did so on the first attempts.
  - The copy is now kept in `evalmaxsat-2026/deps/soplex-v8.0.1/` and passed with `-DFETCHCONTENT_FULLY_DISCONNECTED=ON -DFETCHCONTENT_SOURCE_DIR_SOPLEX=…`, so later builds download nothing.
  - SoPlex needs Boost for `soplex::Rational`.
  - The final link uses `-static` and GNU ld's `--start-group`, which macOS does not have. So the link command of `link.txt` is run without them, and with `-lz` added. The command is in `link_macos.txt` next to it.
- `biqcrunch-2.0/`: `make ARCH= "CC=cc -std=gnu89"` in `src`, with gfortran from Homebrew. The Makefile sets `-m32` on every machine except x86_64, and the C code is C89, with implicit int and implicit declarations. Each problem folder gets a `biqcrunch` binary, for example `problems/max-cut/biqcrunch`.
- The binaries of MaxCDCL (both builds), WMaxCDCL (both builds), enMaxCDCL, UWrMaxSAT and EvalMaxSAT agree with AccuSolver on the test instances.
- A smoke run of `tools/grids/t20_baselines.toml` passed the runner's checks: one instance per set, a 10 s timeout, 171 runs.

Not included:
- ahmaxsat and MaxSatz, the branch-and-bound solvers for random and crafted instances: no public source was found.
- MADAM, an exact Max-Cut solver ([HrgaT/MADAM](https://github.com/HrgaT/MADAM)): it needs MPI, SuiteSparse and OpenBLAS.
