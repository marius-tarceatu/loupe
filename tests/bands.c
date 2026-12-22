/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Marius Tarceatu (Loupe) */
/* The screen's changed boxes (firmware/band_diff.h) against a panel in memory: after every frame the panel shows
 * exactly what was drawn, whatever changed, and a small change sends little. Built and run by tools/test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "band_diff.h"
#define BH 40
#define NB 6
static uint16_t want[240 * 240], panel[240 * 240], buf[240 * BH];
static uint32_t hash[NB][BD_NX * BD_NY(BH)];
static uint16_t sw(uint16_t c) { return (uint16_t)(c >> 8 | c << 8); }
static long frame(int force)                           /* the pixels sent */
{
    long sent = 0;
    int b, y;
    for (b = 0; b < NB; b++) {
        bd_box_t x;
        memcpy(buf, want + b * BH * 240, sizeof buf);
        if (!band_diff(buf, BH, hash[b], force, &x))
            continue;
        if (x.x + x.w > 240 || x.y + x.h > BH)
            return -1;
        for (y = 0; y < x.h; y++)
            memcpy(panel + (b * BH + x.y + y) * 240 + x.x, buf + y * x.w, x.w * 2u);
        sent += (long)x.w * x.h;
    }
    return sent;
}
static int same(void)
{
    int i;
    for (i = 0; i < 240 * 240; i++)
        if (panel[i] != sw(want[i]))
            return 0;
    return 1;
}
int main(void)
{
    int f, k, i, ok = 1, fails = 0;
    long s;
    srand(5);
#define CHECK(c, m) do { if (c) printf("ok: %s\n", m); else { printf("FAIL: %s\n", m); fails++; } } while (0)
    for (i = 0; i < 240 * 240; i++)
        want[i] = (uint16_t)rand();
    memset(panel, 0x5A, sizeof panel);
    s = frame(0);
    CHECK(s == 240 * 240 && same(), "bands: the first frame goes whole");
    CHECK(frame(0) == 0, "bands: nothing changed, nothing sent");
    for (f = 0; f < 3000 && ok; f++) {                /* boxes, single pixels and rows changed anywhere */
        for (k = rand() % 4; k >= 0; k--) {
            int x = rand() % 240, y = rand() % 240, w = 1 + rand() % (f % 3 ? 30 : 240 - x), h = 1 + rand() % (f % 5 ? 12 : 90), xx, yy;
            for (yy = y; yy < y + h && yy < 240; yy++)
                for (xx = x; xx < x + w && xx < 240; xx++)
                    want[yy * 240 + xx] = (uint16_t)rand();
        }
        s = frame(0);
        ok = s >= 0 && same();
    }
    CHECK(ok, "bands: 3000 random frames, the panel always shows what was drawn");
    want[50 * 240 + 100] ^= 1;
    CHECK(frame(0) == BD_TW * BD_TH && same(), "bands: one pixel sends one tile");
    CHECK(frame(1) == 240 * 240 && same(), "bands: forced, all of it");
    printf(fails ? "BANDS FAILED\n" : "BANDS PASSED\n");
    return fails != 0;
}
