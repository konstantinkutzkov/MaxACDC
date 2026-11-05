# regressions

`tools/fuzz.py` saves an instance here when AccuSolver fails on it, after shrinking the instance. The comment lines at the top of each file name the kind of failure, the configuration, the message, and the seed and index that produced it.

Every run of `fuzz.py` replays these files first, under all configurations. A file stays here as a permanent test after the bug is fixed.
