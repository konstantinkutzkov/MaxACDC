#!/bin/sh
# Turns the downloads of fetch.sh into instances that msolver reads, and
# generates the random families with fixed seeds. Then run manifest.py.
set -eu
cd "$(dirname "$0")"

# Borchers and Furman: the weighted files have a "p cnf" header but a weight
# before each clause, so readers take them for plain CNF. The copies in
# borchers/wcnf/ have the header "p wcnf".
for f in borchers/*varprobs/w*satprobs/*.wcnf; do
    out="borchers/wcnf/${f#borchers/}"
    mkdir -p "$(dirname "$out")"
    sed 's/^p cnf /p wcnf /' "$f" > "$out"
done

# MaxSAT Lib: the instances are gzipped WCNF (the family maxcut and the C17
# sample). The solver reads the gzipped files too.
find mse -name '*.wcnf.gz' -exec gunzip -kf {} +

# The generated families: seeds 1-10, sizes chosen on 3 Nov 2026 so that the
# failed-literal baseline (--ls --ub=failed --value=jw) needs seconds to tens
# of seconds per instance.
GEN="python3 ../solver/tools/gen.py"
family() {  # name extension generator arguments...
    name=$1 ext=$2
    shift 2
    mkdir -p "generated/$name"
    for seed in 1 2 3 4 5 6 7 8 9 10; do
        $GEN "$@" --seed "$seed" -o "generated/$name/${name}_s$seed.$ext"
    done
}
family gnp-d4 wcnf gnp --vars 160 --degree 4
family gnp-d6 wcnf gnp --vars 130 --degree 6
family gnp-d10 wcnf gnp --vars 85 --degree 10
family gnp-d16 wcnf gnp --vars 60 --degree 16
family paper-unbiased wcnf paper --vars 55 --model unbiased
family paper-biased wcnf paper --vars 50 --model biased
family paper-random_support wcnf paper --vars 70 --model random_support
family maxcut-reg3 mc maxcut --vertices 220 --graph regular --degree 3 --weights unit
family maxcut-reg4 mc maxcut --vertices 130 --graph regular --degree 4 --weights unit
family maxcut-sbm mc maxcut --vertices 140 --graph sbm --blocks 2 --p-in 0.05 --p-out 0.2 --weights unit
