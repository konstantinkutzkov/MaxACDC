#!/bin/bash
# The gate of both solvers' encoders, run before every change to them is accepted (C51, 24 Nov; the user: "Yes, start
# with the three items"). Until C51 each change kept its own copy under results/raw/<label>/gate.sh, which git
# ignores; this is the tracked one. The debug builds (maxacdc/code/simp/maxacdc, wmaxacdc/code/simp/wmaxacdc) must be
# built from the code under test.
#   - the fuzzers, both solvers, two seeds, random instances and Max 2-SAT (tools/fuzz.py: every configuration of
#     tools/fuzz_configs_*.txt against the optimum of a reference);
#   - MaxACDC's encoder tests (tools/analysis/c18_encode_test.py: the constraints, the assignments and the escapes left
#     out, by brute force) and WMaxACDC's (tools/analysis/c41_encoder_check.py);
#   - the unit tests (tools/tests);
#   - the checks on real files (tools/analysis/c51_realgate.py: records, switches, chains and counting forms, which the
#     small formulas above do not reach), against the reference builds in results/raw/gate_ref/.
# Run it with: bash tools/gate.sh > <log> 2>&1; a failure shows as "failures: n" with n > 0, FAILED, differs, or a
# nonzero "== exit".
cd "$(dirname "$0")/.."  # the solver folder
P=/opt/homebrew/bin/python3
run() { echo "== $* ($(date +%T))"; "$@"; echo "== exit $? ($(date +%T))"; }
M="--solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000 --jobs 6"
W="--solver wmaxacdc/code/simp/wmaxacdc --configs tools/fuzz_configs_wmaxacdc.txt --exit-codes 20,30 --save-dir tests/regressions_wmaxacdc --count 1000 --jobs 6"
DEF="-acdc-encode -acdc-max-delay=5 -acdc-budget=2 -acdc-order-delay -acdc-order-degree=-1 -acdc-gate-hard-only -acdc-nonstrict -acdc-nonstrict-budget=2"
for s in 1 2; do run $P tools/fuzz.py $M --seed $s; run $P tools/fuzz.py $M --max2sat --seed $s; done
run $P -I tools/analysis/c18_encode_test.py --count 300 --seed 1
run $P -I tools/analysis/c18_encode_test.py --count 150 --seed 1 --long
run $P -I tools/analysis/c18_encode_test.py --count 300 --seed 1 --nonstrict
run $P -I tools/analysis/c18_encode_test.py --count 300 --seed 1 --orient-short
run $P -I tools/analysis/c18_encode_test.py --count 300 --seed 1 --dedup
run $P -I tools/analysis/c18_encode_test.py --count 150 --seed 1 --long --nonstrict --dedup
for s in 1 2; do run $P tools/fuzz.py $W --seed $s; run $P tools/fuzz.py $W --max2sat --seed $s; done
run $P -I tools/analysis/c41_encoder_check.py ising --jobs 6
run $P -I tools/analysis/c41_encoder_check.py random --count 400 --seed 1
run $P -I tools/analysis/c41_encoder_check.py brute --count 300 --seed 1
run $P -I tools/analysis/c41_encoder_check.py brute --count 300 --seed 1 --config "$DEF -acdc-budget-measure=1 -acdc-dedup"
run $P -I tools/analysis/c41_encoder_check.py brute --count 300 --seed 2 --config "-acdc-encode -acdc-budget=0.3 -acdc-nonstrict -acdc-nonstrict-budget=0.3 -acdc-budget-measure=1 -acdc-dedup"
run $P -I tools/analysis/c41_encoder_check.py brute --count 150 --seed 1 --long --config "$DEF -acdc-budget-measure=1 -acdc-dedup"
# as in C46's gate: the unit-weight comparison with the current MaxACDC, and with -acdc-orient-short
run $P -I tools/analysis/c41_encoder_check.py maxacdc --maxacdc maxacdc/code/simp/maxacdc
run $P -I tools/analysis/c41_encoder_check.py maxacdc --orient-short
run $P -m unittest discover -s tools/tests
run $P -I tools/analysis/c51_realgate.py run --jobs 6
echo "gate ended ($(date '+%Y-%m-%d %H:%M:%S'))"
