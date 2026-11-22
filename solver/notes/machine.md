# The machine of the experiments

All runs of MaxACDC, WMaxACDC and their baselines (MaxCDCL 2026, WMaxCDCL 2026) since 5 November 2026 ran on this machine. The paper reports its results on it (the user, 22 Nov: "We compare on this machine the algorithms and report the results, together with tech specs of the machine").

## Hardware

| item | value |
|---|---|
| computer | Apple MacBook Pro, model identifier Mac16,6 |
| processor | Apple M4 Max (arm64), 14 cores: 10 performance and 4 efficiency |
| caches | performance cores: 192 KiB L1 instruction and 128 KiB L1 data per core, 16 MiB L2 per cluster; efficiency cores: 64 KiB L1 data per core, 4 MiB L2; cache line 128 bytes |
| memory | 36 GB unified memory; page size 16 KiB |
| firmware | 20457.41.3 |

## Software

| item | value |
|---|---|
| operating system | macOS 27.2.1 (build 26B131) |
| compiler | Apple clang 21.0.0 (clang-2100.4.1.1), target arm64-apple-darwin27.2.0, SDK 27.2 |
| flags (both solvers, `mtl/template.mk`) | `-O3 -std=c++14 -Wall -Wno-parentheses`; release build (`make r`, timed runs from 22 Nov): `-D NDEBUG -g`; default build (the gate, and every timed run before 22 Nov): `-D DEBUG -g`, asserts on |

## How runs are measured

- One process per run, under `/usr/bin/time -l` (`tools/analysis/c19_dev.py`, `run_one`). The solver stops itself at the CPU limit (`-cpu-lim`).
- CPU time is the process's user time. Peak memory is the maximum resident set size that `time -l` reports. Instructions are its "instructions retired".
- Batches run 6 processes at a time. The CPU has 10 performance cores, so each process can have one to itself. A batch starts only when the 1-minute load is under 4.
- Batches longer than about an hour run detached, with `caffeinate -i -s` tied to the batch, so the machine does not sleep.
- Both configurations of a comparison run the same binary: MaxACDC and WMaxACDC without switches follow the code path of MaxCDCL 2026 and WMaxCDCL 2026.

Collected 22 Nov 2026 with `sysctl`, `sw_vers`, `system_profiler SPHardwareDataType` and `c++ --version`.
