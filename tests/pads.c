/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Marius Tarceatu (Loupe)
 * (22 Dec) the pads' scan (firmware/skiff/hal/smk_input.h: the part tools/test.sh cuts out into pads_cut.h) on the
 * host: a graze is silent, a press that grows is a hit, a hit is as hard as it was. A sample each 2.4 ms */
#include <stdint.h>
#include <stdio.h>
#define FM1_INLINE static inline
#include "smk_pads.h"
static uint16_t smk_trim_pad[SMK_NPAD][5];
#define SMK_KEY_F3 5u
static struct {
    uint32_t notes, knotes, pnotes, notes_pressed;
    uint8_t key_vel[37], pad_st[SMK_NPAD], pad_low[SMK_NPAD], pad_hold[SMK_NPAD], pad_press[SMK_NPAD];
    uint16_t pad_raw[SMK_NPAD], pad_base[SMK_NPAD], pad_peak[SMK_NPAD];
} fm1_in;
#include "pads_cut.h"

static int fails, hits, offs, vel;
static void feed(uint32_t pad, const int *raw, int n)
{
    int i;
    int32_t v;
    hits = offs = vel = 0;
    for (i = 0; i < n; i++) {
        smk__pad(pad, (uint32_t)raw[i]);
        while ((v = smk_padq_take()) >= 0) {
            if (v & 255) {
                hits++;
                vel = v & 255;
            } else {
                offs++;
            }
        }
    }
    for (i = 0; i < 30; i++)                         /* (let go, and the lock after) */
        smk__pad(pad, 48);
    while ((v = smk_padq_take()) >= 0)
        offs += !(v & 255);
}
#define CHECK(c, m) do { int ok_ = (c); printf("%s: pads: %s (hits %d, offs %d, velocity %d)\n", ok_ ? "ok" : "FAIL", m, \
                                               hits, offs, vel); fails += !ok_; } while (0)

int main(void)
{
    static const uint16_t P[5] = {50, 550, 720, 850, 950};
    static const int graze[] = {60, 110, 160, 200, 190, 150, 90}, soft[] = {120, 300, 420, 430, 400, 300, 200},
                     hard[] = {300, 700, 860, 840, 700, 500, 300},
                     grow[] = {80, 100, 130, 160, 200, 260, 330, 400, 460, 500, 500, 480, 300},
                     wobble[] = {100, 200, 340, 370, 350, 340, 375, 350, 330, 380, 350, 330, 300, 200, 100};
    int i, j;
    for (i = 0; i < (int)SMK_NPAD; i++) {
        fm1_in.pad_base[i] = 50;
        for (j = 0; j < 5; j++)
            smk_trim_pad[i][j] = P[j];
    }
    smk_pad_steps = 1;
#define FEED(p, a) feed(p, a, (int)(sizeof a / sizeof a[0]))
    FEED(3, graze);
    CHECK(hits == 1 && offs == 1, "from 1, as before: a graze plays");
    smk_pad_min = 20;
    FEED(3, graze);
    CHECK(!hits && !offs, "from 20: a graze is silent");
    FEED(3, soft);
    CHECK(hits == 1 && offs == 1 && vel >= 20 && vel < 32, "from 20: a soft hit plays, soft");
    FEED(3, hard);
    CHECK(hits == 1 && offs == 1 && vel > 90, "from 20: a hard hit, as hard as it was");
    FEED(3, grow);
    CHECK(hits == 1 && offs == 1 && vel >= 20, "from 20: a press that grows plays once it is there");
    FEED(3, wobble);
    CHECK(hits == 1 && offs == 1, "from 20: a press that wobbles at the threshold is one hit");
    smk_pad_min = 40;
    FEED(3, soft);
    CHECK(!hits && !offs, "from 40: the soft hit is silent");
    printf("PADS %s\n", fails ? "FAILED" : "PASSED");
    return fails != 0;
}
