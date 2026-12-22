#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Marius Tarceatu (Loupe)
"""Loupe's piano tables (src/piano_tables.h): a piano's shape by note, worked out once here so a note's start needs
no logarithms on the keyboard. (22 Dec) The curves are drawn through measurements of a grand's A0, C2, C3, C4 and C6
at four velocities: each partial's pitch, level and fall. By note (A0 .. C8):

  PN_B       the strings' stiffness B, x 2^20: partial k is at k f sqrt(1 + B k^2)
  PN_STR8    the tuning's stretch (as a tuner sets a piano: the bass a little flat, the treble a little sharp)
  PN_SIG     how fast the note falls at first, dB a second x 16 ...
  PN_SIGF    ... and how much faster for each kHz a partial lies higher, x 16
  PN_SLOPE   how fast the hammer's spectrum falls with frequency there, against C4's (Q8)
  PN_LEVEL   the note's level against C4's, dB x 16
  PN_LATE    the aftersound's fall against the first one's (Q8)
by pitch:
  PN_BOARD   the soundboard (weak in the deep bass, warm below ~600 Hz), dB x 16 by semitone (MIDI 0 .. 135)
  PN_LOGK8   1200 log2(k), 1/8 cents: partial k's place above the note
  PN_EXP     2^(-i / 64) (Q15), PN_SQRT  sqrt(1 + i / 16) (Q14): a partial's start needs no long sums
  PN_HAM     the lid's low-pass, 12 dB an octave above its corner, by cents from it (Q15)

  python3 tools/gen_piano.py      (writes src/piano_tables.h)
"""
import math
import os

LO, HI, KMAX = 21, 108, 96
OUT = os.path.join(os.path.dirname(__file__), "..", "src", "piano_tables.h")


def curve(pts, x, log=False):
    if x <= pts[0][0]:
        return pts[0][1]
    for (a, u), (b, v) in zip(pts, pts[1:]):
        if x <= b:
            t = (x - a) / (b - a)
            return u * (v / u) ** t if log else u + (v - u) * t
    return pts[-1][1]


def B(n):
    return curve([(21, 1.3e-4), (28, 8e-5), (36, 6.2e-5), (43, 7e-5), (48, 9.5e-5), (60, 3.1e-4), (72, 8.8e-4),
                  (84, 2.55e-3), (96, 7e-3), (108, 1.6e-2)], n, True)


def stretch_cents(n):
    return 0.018 * (n - 60) ** 2 if n > 60 else -0.0083 * (60 - n) ** 2


SIG = [(21, 5.5), (33, 7.5), (48, 8.5), (60, 11.5), (69, 17), (76, 29), (84, 55), (96, 72), (108, 105)]
SIGF = [(21, 3), (36, 2.5), (48, 7), (60, 8.5), (72, 11), (84, 17), (108, 24)]
SLOPE = [(21, 1.62), (36, 1.42), (48, 1.12), (60, 1.05), (72, 1.25), (84, 1.7), (108, 1.5)]
LEVEL = [(21, -5), (36, -2), (48, -0.5), (60, 0), (72, 4), (84, 6), (108, 5)]
LATE = [(21, 0.85), (48, 0.78), (60, 0.5), (72, 0.25), (84, 0.16), (108, 0.12)]
BOARD = [(20, -38), (27.5, -32), (41, -20), (55, -11), (65, -3), (80, 0), (520, 0), (850, -4), (1500, -2), (3000, -1), (6000, -1),
         (12000, -4), (20000, -14)]


def board_db(f):
    return curve([(math.log(a), b) for a, b in BOARD], math.log(f))


def main():
    rows = []
    rows.append("/* SPDX-License-Identifier: GPL-3.0-only */")
    rows.append("/* Copyright (C) 2026 Marius Tarceatu (Loupe) */")
    rows.append("/* Loupe's piano tables: written by tools/gen_piano.py (do not edit) */")
    rows.append(f"#define PN_LO {LO}")
    rows.append(f"#define PN_HI {HI}")
    rows.append(f"#define PN_KMAX {KMAX}")

    def table(ty, name, size, v, per=16):
        rows.append(f"static const {ty} {name}[{size}] = {{")
        for i in range(0, len(v), per):
            rows.append("    " + ", ".join(str(x) for x in v[i:i + per]) + ",")
        rows.append("};")

    keys = range(LO, HI + 1)
    table("uint16_t", "PN_B", 88, [round(B(n) * 2 ** 20) for n in keys])
    table("int16_t", "PN_STR8", 88, [round(stretch_cents(n) * 8) for n in keys])
    table("uint16_t", "PN_SIG", 88, [round(curve(SIG, n, True) * 16) for n in keys])
    table("uint16_t", "PN_SIGF", 88, [round(curve(SIGF, n) * 16) for n in keys])
    table("uint16_t", "PN_SLOPE", 88, [round(curve(SLOPE, n) * 256) for n in keys])
    table("int8_t", "PN_LEVEL", 88, [round(curve(LEVEL, n) * 16) for n in keys])
    table("uint8_t", "PN_LATE", 88, [round(curve(LATE, n) * 256) for n in keys])
    table("uint16_t", "PN_LOGK8", "PN_KMAX + 1", [0] + [round(1200 * math.log2(k) * 8) for k in range(1, KMAX + 1)])
    table("uint16_t", "PN_HAM", 121, [round(32767 / (1 + 2 ** (d / 600.0))) for d in range(-6000, 6001, 100)])
    table("uint16_t", "PN_EXP", 65, [round(32768 * 2 ** (-i / 64)) for i in range(65)])
    table("uint16_t", "PN_SQRT", 65, [round(32768 * math.sqrt(1 + i / 16) / 2) for i in range(65)])
    table("int16_t", "PN_BOARD", 136, [round(board_db(440 * 2 ** ((m - 69) / 12)) * 16) for m in range(0, 136)])
    with open(OUT, "w") as f:
        f.write("\n".join(rows) + "\n")
    print("wrote", OUT)


if __name__ == "__main__":
    main()
