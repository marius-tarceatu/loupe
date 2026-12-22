/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Marius Tarceatu (Loupe) */
/* What of a drawn band the panel doesn't show yet (22 Dec: "can't keep up in faster tempos"). The panel takes 12 MHz:
 * a whole band is 12.8 ms, the whole screen 77 ms, and a changed band was sent whole. Now each band is hashed in tiles
 * (24 x 20 pixels) and only the box around the tiles that changed goes: a beat's number is about a quarter of it.
 * No hardware in here: tests/bands.c runs it against a panel in memory. */
#ifndef BAND_DIFF_H
#define BAND_DIFF_H
#include <stdint.h>

#define BD_W 240
#define BD_TW 24                 /* a tile */
#define BD_TH 20
#define BD_NX (BD_W / BD_TW)
#define BD_NY(band_h) ((band_h) / BD_TH)

typedef struct { uint16_t x, y, w, h; } bd_box_t;     /* (y: within the band) */

/* the band p (BD_W x band_h) against its tiles' hashes (as the panel has them; they are brought up to date): its pixels
 * made high byte first, as the panel takes them, and the box that changed packed at p's start, row after row. 0:
 * nothing changed. force: all of it */
static int band_diff(uint16_t *p, int band_h, uint32_t *hash, int force, bd_box_t *b)
{
    int tx, ty, x, y, x0 = BD_NX, x1 = -1, y0 = 99, y1 = -1;
    for (ty = 0; ty < BD_NY(band_h); ty++) {
        uint32_t h[BD_NX];
        uint16_t *q = p + ty * BD_TH * BD_W;
        for (tx = 0; tx < BD_NX; tx++)
            h[tx] = 2166136261u;
        for (y = 0; y < BD_TH; y++)
            for (tx = 0; tx < BD_NX; tx++) {
                uint32_t v = h[tx];
                for (x = 0; x < BD_TW; x++, q++) {
                    uint16_t c = *q;
                    *q = (uint16_t)(c >> 8 | c << 8);
                    v = (v ^ c) * 16777619u;
                }
                h[tx] = v;
            }
        for (tx = 0; tx < BD_NX; tx++) {
            uint32_t v = h[tx] | 1u;                  /* (0: unknown) */
            if (!force && v == hash[ty * BD_NX + tx])
                continue;
            hash[ty * BD_NX + tx] = v;
            x0 = tx < x0 ? tx : x0;
            x1 = tx > x1 ? tx : x1;
            y0 = ty < y0 ? ty : y0;
            y1 = ty;
        }
    }
    if (x1 < 0)
        return 0;
    b->x = (uint16_t)(x0 * BD_TW);
    b->y = (uint16_t)(y0 * BD_TH);
    b->w = (uint16_t)((x1 - x0 + 1) * BD_TW);
    b->h = (uint16_t)((y1 - y0 + 1) * BD_TH);
    if (b->w < BD_W || b->y) {                        /* packed: never past what is still to be read */
        uint16_t *d = p;
        for (y = 0; y < b->h; y++) {
            const uint16_t *s = p + (b->y + y) * BD_W + b->x;
            for (x = 0; x < b->w; x++)
                *d++ = *s++;
        }
    }
    return 1;
}

#endif
