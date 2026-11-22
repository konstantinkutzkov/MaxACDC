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

# The C17 sample (approved on 13 Nov 2026; solver/PLAN.md, C17, step 1): ten
# small unweighted families of the MaxSAT Lib master set with hard clauses.
LIB=https://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/unweighted
C17="maxclique drmx-cryptogen frb maxone routing logic-synthesis max-realizability kbtree drmx-atmostk wqueens"
fetch mse/maxclique maxclique.zip $LIB/maxclique.zip a97afce62523a0feceecffcebd73afd3da089f482de226747467716ffd31d183
fetch mse/drmx-cryptogen drmx-cryptogen.zip $LIB/drmx-cryptogen.zip 58ff5caf0a0eed77acdea215c08dbf59b3571d02817977d0bcc291d2a63f01af
fetch mse/frb frb.zip $LIB/frb.zip 8b53b8e526bd0fa0de7a4fe90a8ee6bba28f4db739469d6e0b76cf417d98646e
fetch mse/maxone maxone.zip $LIB/maxone.zip 4f690cd0583f4492c6398f9ffeecf8bfb3d4c05b5058c1f02b571f1da687ae81
fetch mse/routing routing.zip $LIB/routing.zip 9690efa4dfacb4db64ad116265eb46ad6f1cc8773eefb77f2289e7cb6dbd391f
fetch mse/logic-synthesis logic-synthesis.zip $LIB/logic-synthesis.zip 143353be2b9dd89b6d56abac22e342c65e6e7dcd4be1698b71bef231d36ed90f
fetch mse/max-realizability max-realizability.zip $LIB/max-realizability.zip 217c03444ef444b0e172f0fc2739288d25aeb942ca5e023fc873f9cf4713d9f1
fetch mse/kbtree kbtree.zip $LIB/kbtree.zip 50adf34a8decb228b61b6f80cc94af2c72d8d21468de1e20c0fbe79985d5751e
fetch mse/drmx-atmostk drmx-atmostk.zip $LIB/drmx-atmostk.zip f7b150ae43e11f61dbb334e07a597b7ecfebe2604c554206761f63aca7516ba4
fetch mse/wqueens wqueens.zip $LIB/wqueens.zip 578de2533a1df3fad35e9d4753ffb7b5e7d5621bb6898dfdb54bc9901cd3e543

# The family ramsey (approved on 14 Nov 2026; solver/PLAN.md, C18, step 2): the
# one MaxSAT Lib family besides maxcut and kbtree with non-unit soft clauses.
fetch mse/ramsey ramsey.zip $LIB/ramsey.zip 3d4d6de9eed44019d53c22a3e0fe20172b895aea70dd1f77fc2775711e15eaa4
# MQLib's instance index (approved on 20 Nov 2026; solver/PLAN.md, C35, the search
# for known instances): name, nodes, edges, source and graph metrics of each of its
# 3,506 Max-Cut instances. No instance files.
MQ=https://raw.githubusercontent.com/MQLib/MQLib/master/data
fetch mqlib/index instance_header_info.csv $MQ/instance_header_info.csv a45f3eeaf904833ee5019ad9dde7e5ae72d6f20dbe0708b56f4fa2471905603f
fetch mqlib/index metrics.csv $MQ/metrics.csv d252609e660ada731098b565a62c9d384cf66c56eb9671d3af6dc51ba5004b93

# The family generalized-ising (approved on 21 Nov 2026; solver/PLAN.md, the
# direction of 21 Nov, the census's shortlist): weighted, 21 instances with no hard
# clauses, all open in the exact tracks of 2018-2023.
WLIB=https://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/weighted
fetch mse/generalized-ising generalized-ising_wt.zip $WLIB/generalized-ising_wt.zip \
    39789c4a79b824c6f56837310646678ef895168de8bef29247c32e42d7756719

# The encoder check of the census's candidates (approved on 21 Nov 2026; solver/PLAN.md,
# the direction of 21 Nov; notes/results.md, the discovery screen's check): the
# counting-form families with few soft literals per variable. Each in its own folder;
# the weighted drmx families apart from the unweighted ones of the C17 sample.
fetch mse/set-covering set-covering.zip $LIB/set-covering.zip \
    feb036b932e416a2e063942330ee58db4e34130da972d97acc6bd078b7ef2222
fetch mse/drmx-atmostk_wt drmx-atmostk_wt.zip $WLIB/drmx-atmostk_wt.zip \
    c23cab7fa4f075a74bcf399c73d6196d2404dbce787acd6939db6aba436b94d5
fetch mse/drmx-cryptogen_wt drmx-cryptogen_wt.zip $WLIB/drmx-cryptogen_wt.zip \
    20be26580945650864d4eab5811a889799b9d9857796a9a4503880b7bf3c757a
fetch mse/qcp qcp_wt.zip $WLIB/qcp_wt.zip \
    964b848c100b0dac0c0543b43a879a92046beec6cb0b855944273545c29ff5de
fetch mse/mpe mpe_wt.zip $WLIB/mpe_wt.zip \
    c234d7213e976588da78b487681c4d3f98ec3383df63ef5cbd26a2eb40c125dd

# The archives hold only regular files and folders with relative paths
# (checked on 3 Nov 2026; the C17 sample on 13 Nov 2026; ramsey on 14 Nov 2026;
# generalized-ising on 21 Nov 2026; the five families of the encoder check on
# 21 Nov 2026).
tar -xzf biqmac/all/biqmac_all.tar.gz -C biqmac/all
unzip -qo mse/maxcut/maxcut.zip -d mse/maxcut
tar -xzf borchers/satprobs.tar.gz -C borchers
for f in $C17; do unzip -qo "mse/$f/$f.zip" -d "mse/$f"; done
unzip -qo mse/ramsey/ramsey.zip -d mse/ramsey
unzip -qo mse/generalized-ising/generalized-ising_wt.zip -d mse/generalized-ising
unzip -qo mse/set-covering/set-covering.zip -d mse/set-covering
unzip -qo mse/drmx-atmostk_wt/drmx-atmostk_wt.zip -d mse/drmx-atmostk_wt
unzip -qo mse/drmx-cryptogen_wt/drmx-cryptogen_wt.zip -d mse/drmx-cryptogen_wt
unzip -qo mse/qcp/qcp_wt.zip -d mse/qcp
unzip -qo mse/mpe/mpe_wt.zip -d mse/mpe
