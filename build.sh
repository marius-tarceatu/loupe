#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Loupe's firmware build: one package for each SMK-37 model (tools/build_fw.py), in build/:
#   loupe-smk37-elite.fwsc   SMK-37 Elite
#   loupe-smk37-pro.fwsc     SMK-37 Pro (and the Starrykey 37 Play)
#   loupe-smk37-mke.fwsc     MKE-P37
#
#   ./build.sh [--release X.Y]
#
# Needs (provided by the fm1-build workflow): JIELI_TOOLCHAIN, AC79_SDK, Python 3. The browser emulator has its own
# build (tools/build_web.sh) and the host tests theirs (tools/test.sh).
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
rm -f build/*.fwsc
for model in elite pro mke; do
    python3 tools/build_fw.py --model "$model" "$@"
done
ls -l build/*.fwsc
