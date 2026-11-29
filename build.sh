#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Loupe build script.
#
# Stage 0 (now): pipeline test. Fetches the SMK-37 base at a pinned commit and builds it for the
# chosen model, to prove the toolchain and packaging work. The result is NOT Loupe and is not
# meant to be installed.
#
#   MODEL=elite ./build.sh      (default elite; also pro, mke)
#
# Needs (provided by the fm1-build workflow): JIELI_TOOLCHAIN, AC79_SDK, Python 3 with Pillow.
set -euo pipefail
cd "$(dirname "$0")"

BASE_REPO="https://github.com/illuminus5/skiff"
BASE_COMMIT="392c1dfab4d8d2700e0d24f1ef61cc071d2529ab"   # Skiff 2.7.2 (SMK-37 layer by genkigenki, on Felucca)
MODEL="${MODEL:-elite}"

python3 -m pip install --quiet fonttools >/dev/null 2>&1 || true

rm -rf base
git init -q base
git -C base fetch --quiet --depth 1 "$BASE_REPO" "$BASE_COMMIT"
git -C base checkout --quiet FETCH_HEAD

(cd base && BOARD=smk37 MODEL="$MODEL" ./build.sh)

if [ "$MODEL" = pro ]; then src="base/build/skiff-smk37.fwsc"; else src="base/build/skiff-smk37-$MODEL.fwsc"; fi
mkdir -p build
cp "$src" "build/loupe-pipeline-test-smk37-$MODEL.fwsc"
ls -l build/
