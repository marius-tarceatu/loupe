#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# The firmware's sources checked on the host (no JieLi toolchain): the platform and the core parsed as freestanding
# 32-bit C with the chip's defines, every warning on. Catches what the real build would refuse, in seconds.
set -euo pipefail
cd "$(dirname "$0")/.."
gen=$(mktemp -d)
trap 'rm -rf "$gen"' EXIT
printf '#define SMK_LDR_LEN 16u\nstatic const uint8_t SMK_LDR[SMK_LDR_LEN] = {0};\n' > "$gen/smk_ldr.h"
CK=(clang --target=i386-unknown-none -ffreestanding -fsyntax-only -Wall -Wno-unused-function
    -Wno-incompatible-library-redeclaration -Werror -DLOUPE_FIRMWARE -DBOARD_SMK37=1)
for model in "SMK-37 Elite" "SMK-37 Pro" "MKE-P37"; do
    "${CK[@]}" "-DSMK_MODEL=\"$model\"" -Ifirmware/skiff/hal -Ifirmware/skiff/src -Isrc -I"$gen" firmware/loupe_fw.c
done
"${CK[@]}" "-DSMK_MODEL=\"SMK-37 Elite\"" -DLOUPE_DIAG=1 -Ifirmware/skiff/hal -Ifirmware/skiff/src -Isrc -I"$gen" \
    firmware/loupe_fw.c
for f in app looper synth ui gfx midi session arp; do
    "${CK[@]}" -Isrc "src/$f.c"
done
echo "firmware sources: ok"
