#!/bin/sh
# C49, step 2 (approved on 23 Nov 2026; solver/PLAN.md, C49): the zips of the MaxSAT
# Evaluations' collection on Zenodo (record 21283148, version 2026, CC BY 4.0) that
# hold the 591 instances of C49's lists not on disk: 14 of its submission-year zips,
# 58,888,821,962 bytes (54.8 GiB). Each instance is a normalized WCNF file named by
# its hash in meta.db. Each zip is checked against the MD5 sum Zenodo gives; a
# partial file is resumed if the server allows it, else fetched again. The zips stay
# packed; solver/tools/analysis/c49_lists.py unpacks only the chosen files.
set -u
cd "$(dirname "$0")"
ZEN=https://zenodo.org/records/21283148/files
DIR=mse/collection
mkdir -p "$DIR"
failed=0

get() {  # file md5
    f="$DIR/$1"
    if [ -f "$f" ] && [ "$(md5 -q "$f")" = "$2" ]; then
        echo "present $1"
        return 0
    fi
    echo "fetching $1 ($(date '+%Y-%m-%d %H:%M:%S'))"
    if ! curl -sSfL --retry 5 --retry-delay 30 -C - -A research-client -o "$f" "$ZEN/$1?download=1"; then
        echo "resume failed for $1, fetching it again"
        rm -f "$f"
        curl -sSfL --retry 5 --retry-delay 30 -A research-client -o "$f" "$ZEN/$1?download=1" || true
    fi
    if [ -f "$f" ] && [ "$(md5 -q "$f")" = "$2" ]; then
        echo "ok $1 ($(date '+%H:%M:%S'))"
    else
        echo "MD5 MISMATCH or missing: $1"
        failed=$((failed + 1))
    fi
}

# smallest first
get 2022.zip 422b19945a17f9d05271d3e13a416be6
get 2018.zip 0f96c75a165f26859591375fb3f63d3d
get 2014.zip 00599b0a036d341040232b75e37c40c8
get 2023.zip 0b1898d34e5859baa4d1cf75791a609f
get 2015.zip ca48e582dbcd2e3384547a935b7672e9
get 2013.zip f0dd9e7e2e35f3ffb110adde569a8cf5
get 2016.zip ccc429a7dfef479e122cfcd5be0a2f3c
get 2024.zip 2d8b76a5fb5d31a4bf98017d9fca75c1
get unknown.zip e049304d4770123e4f8fbf8d65db1bd1
get 2017.zip c27903c45297da95d07e32f4fb2ab9e4
get 2021.zip 5375650f5d18c1f1331a0efe82e73307
get 2019.zip 5d67b04f4adf4947dc42a3605a02e267
get 2026.zip bbf17366f7fc95f64ab4135587a8cb03
get 2020.zip aa2540b24bd83c547a15376a28a10033

echo "done ($(date '+%Y-%m-%d %H:%M:%S')), $failed failed"
[ "$failed" -eq 0 ]
