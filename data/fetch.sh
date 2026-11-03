#!/bin/sh
# Step 1 of the downloads in README.md (approved on 3 Nov 2026): fetches each
# file into its own ignored subfolder, checks its SHA-256 sum, and unpacks it
# there. Files already present are only checked. Run prepare.sh afterwards.
set -eu
cd "$(dirname "$0")"

fetch() {  # folder file url sha256
    mkdir -p "$1"
    [ -f "$1/$2" ] || curl -sSfL --max-time 300 -o "$1/$2" "$3"
    echo "$4  $1/$2" | shasum -a 256 -c -
}

fetch biqmac/all biqmac_all.tar.gz https://biqmac.aau.at/library/tar_files/biqmac_all.tar.gz \
    887ed2a8187fff2cf941d3c6aad3953ffd9904700dd86710fc2bd09736670e5a
fetch biqmac/doc biqmaclib.pdf https://biqmac.aau.at/biqmaclib.pdf \
    a18558c054d4ae2e4a8061e47a5e0793cb26b5a85bd2cc7351082505f86dcb07
fetch mse/maxcut maxcut.zip \
    http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/unweighted/maxcut.zip \
    2378e3dd9b6b791bcdaeac3868f5f5113efd85b0e9249ac94b8be475c69056b0
# The original page is gone; "id_" asks the Wayback Machine for the file as archived.
fetch borchers satprobs.tar.gz \
    "http://web.archive.org/web/20060919222011id_/http://infohost.nmt.edu:80/~borchers/satprobs.tar.gz" \
    4b08f341a3f0428af83d6c99503dd5669c1f8bae7ff9932d12c6278c59494823

# The archives hold only regular files and folders with relative paths
# (checked on 3 Nov 2026).
tar -xzf biqmac/all/biqmac_all.tar.gz -C biqmac/all
unzip -qo mse/maxcut/maxcut.zip -d mse/maxcut
tar -xzf borchers/satprobs.tar.gz -C borchers
