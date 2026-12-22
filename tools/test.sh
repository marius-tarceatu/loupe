#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Marius Tarceatu (Loupe)
# Host tests: the real core on a computer, scripted (tests/host.c), with the address and undefined-behaviour checks.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
CC="${CC:-gcc}"
"$CC" -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Isrc src/*.c tests/host.c -lm -o build/host
python3 tools/gen_setups.py --check          # (16 Dec) src/setups_data.h is what setups/ makes
./build/host
# (22 Dec) the pads' scan: smk_input.h's own lines, without the registers around them
{ sed -n '/^static uint32_t smk_curve(/,/^}/p; /^FM1_INLINE uint8_t smk_vel7/p; /^#define SMK_PAD_ON /,/^static void smk__analog/p' \
    firmware/skiff/hal/smk_input.h | sed '$d'; } > build/pads_cut.h
"$CC" -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-variable -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Ibuild -Ifirmware/skiff/hal tests/pads.c -o build/pads
./build/pads
# (22 Dec) the screen's changed boxes, against a panel in memory
"$CC" -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -Ifirmware tests/bands.c -o build/bands
./build/bands
# the Library page's link against the same core (build/host --remote-sim)
if command -v node >/dev/null 2>&1; then
    node tests/library_test.mjs
fi
