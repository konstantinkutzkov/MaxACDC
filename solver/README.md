# AccuSolver

An exact solver for weighted partial Max-SAT with pruning constraints. The work plan and its tickets are in `PLAN.md`, the design notes in `notes/`.

## Build

The build needs CMake 3.21 or newer and a C++20 compiler. Run these commands in `solver/`:

```sh
cmake --preset release && cmake --build --preset release
cmake --preset debug && cmake --build --preset debug
ctest --preset debug
```

The Release build, `build/release/accusolver`, is the one for benchmarks. The Debug build adds AddressSanitizer, UndefinedBehaviorSanitizer and invariant checks. `accusolver --version` prints the build type.

## Layout

- `src/`: the solver
- `tests/`: C++ unit tests
- `tools/`: Python generators, checkers and the experiment runner
- `results/`: small CSV summaries of experiments
- `notes/`: design notes
