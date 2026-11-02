# tools

The Python tooling for the solver. It needs only the standard library, and Python 3.10 or newer.

- `wcnf.py` reads WCNF (both formats), CNF and Max-Cut edge lists. It is independent of the C++ reader, so the tools can cross-check the solver. It also writes WCNF and evaluates assignments.
- `gen.py` generates instances from a seed:
  - random weighted partial Max-k-SAT, optionally with satisfiable (planted) hard clauses;
  - the paper's random models;
  - Max 2-SAT with random signs on G(n, p);
  - Max-Cut edge lists on G(n, p), random regular graphs and block models.
- `brute.py` computes the exact optimum by enumerating all assignments, with a bit-sliced count (up to about 22 variables).
- `check.py` checks a solver's output: the format, the hard clauses, and that the `o` line matches the `v` line. With `--brute`, it also checks against the exact optimum.

Examples, run in `solver/`:

```sh
python3 tools/gen.py maxsat --vars 18 --clauses 70 --lengths 1,2,3 --max-weight 5 --hard 0.2 --planted --seed 1 -o /tmp/a.wcnf
python3 tools/brute.py /tmp/a.wcnf
build/release/msolver /tmp/a.wcnf > /tmp/a.out; python3 tools/check.py /tmp/a.wcnf /tmp/a.out --brute
python3 -m unittest discover -s tools/tests
```

`ctest` also runs the tests (test `tools_python`). Later tickets add the exactness harness (T04) and the experiment runner (T16) here.
