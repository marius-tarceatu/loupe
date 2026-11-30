#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Build the browser emulator into build/web/ (index.html, emu.js, worklet.js, loupe.wasm).
# Needs clang with the wasm32 target and wasm-ld (lld). No Emscripten: the core is freestanding C.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=build/web
mkdir -p "$OUT"
CLANG="${CLANG:-clang}"
"$CLANG" --target=wasm32 -O2 -nostdlib -ffreestanding -DLOUPE_FREESTANDING -mbulk-memory \
    -Wall -Wno-unused-function -Isrc \
    -Wl,--no-entry -Wl,-z,stack-size=131072 -Wl,--initial-memory=4194304 \
    -o "$OUT/loupe.wasm" src/app.c src/looper.c src/synth.c src/ui.c src/gfx.c src/midi.c src/session.c src/arp.c web/wasm.c
cp web/index.html web/emu.js web/worklet.js web/style.css "$OUT/"
VERSION="$(git rev-parse --short HEAD 2>/dev/null || echo dev)"
sed -i "s/__VERSION__/$VERSION/g" "$OUT/index.html"
ls -l "$OUT"
