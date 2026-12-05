/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the screen mirror (5 Dec). While the computer's Screen page (web/screen.html) asks for it, the screen goes to
 * it over USB MIDI SysEx (remote.c frames it: F0 7D 4C 50 49 seq data F7, the data packed 7 in 8), so it can be shown
 * large and recorded. The link carries ~80 KB/s and a whole screen is 115 KB, so only what changed goes: the screen
 * is 30 x 30 tiles of 8 x 8 pixels, each tile's hash remembered (what the page has), and a tile whose drawing hashes
 * otherwise is queued, run-length coded:
 *
 *   a record: length (the record's bytes, these 3 included), tile (2: low, high; row-major, 30 a row), then its 64
 *             pixels left to right, top to bottom, as runs: a byte c < 0x80: c + 1 pixels of the colour that follows;
 *             c >= 0x80: c - 0x7F pixels follow, each its colour; a colour RGB565, high byte first
 *
 * The queue holds 12 KB. A tile that doesn't fit stays as the page had it and its row is marked; once the queue has
 * room again the firmware draws those rows again (mirror_stale), and the changed tiles go then. Nothing here costs
 * anything while the mirror is off. Control context (the firmware's main loop draws the screen). */
#include "mirror.h"
#include "loupe.h"

#define MR_Q 12288

static uint16_t mr_hash[MR_NTILES];      /* what the page has (0: nothing yet) */
static uint8_t mr_q[MR_Q] LP_BIG;        /* the records waiting, a ring */
static uint32_t mr_r, mr_w;              /* (byte counts; r == w empty) */
static uint32_t mr_stale_rows, mr_until;
static uint8_t mr_active;

void mirror_set(int on, uint32_t now)
{
    if (on) {
        if (!mr_active) {
            int i;
            for (i = 0; i < MR_NTILES; i++)
                mr_hash[i] = 0;
            mr_r = mr_w = 0;
            mr_stale_rows = (1u << MR_ROWS) - 1u;   /* the whole screen, from its next drawing */
        }
        mr_active = 1;
        mr_until = now + MR_KEEP_MS;
    } else {
        mr_active = 0;
        mr_r = mr_w = 0;
    }
}

int mirror_on(uint32_t now)
{
    if (mr_active && (int32_t)(now - mr_until) > 0)
        mirror_set(0, now);
    return mr_active;
}

static void q_put(uint8_t b)
{
    mr_q[mr_w % MR_Q] = b;
    mr_w++;
}

/* a tile's 64 pixels (row-major) as runs, into the queue (room checked by the caller) */
static void tile_code(const uint16_t *t)
{
    int i = 0;
    while (i < MR_T * MR_T) {
        int r = 1;
        while (i + r < MR_T * MR_T && t[i + r] == t[i] && r < 128)
            r++;
        if (r >= 2) {                            /* a run */
            q_put((uint8_t)(r - 1));
            q_put((uint8_t)(t[i] >> 8));
            q_put((uint8_t)t[i]);
            i += r;
        } else {                                 /* literals, up to the next run of two */
            int n = 1, k;
            while (i + n < MR_T * MR_T && n < 128 && !(i + n + 1 < MR_T * MR_T && t[i + n] == t[i + n + 1]))
                n++;
            q_put((uint8_t)(0x7F + n));
            for (k = 0; k < n; k++) {
                q_put((uint8_t)(t[i + k] >> 8));
                q_put((uint8_t)t[i + k]);
            }
            i += n;
        }
    }
}

void mirror_band(const uint16_t *px, int y0, int h)
{
    int ty, tx;
    if (!mr_active || y0 < 0 || y0 % MR_T || h % MR_T || y0 + h > MR_H)
        return;
    for (ty = y0 / MR_T; ty < (y0 + h) / MR_T; ty++) {
        mr_stale_rows &= ~(1u << ty);
        for (tx = 0; tx < MR_COLS; tx++) {
            uint16_t t[MR_T * MR_T];
            uint32_t hs = 2166136261u;
            int x, y, id = ty * MR_COLS + tx;
            for (y = 0; y < MR_T; y++)
                for (x = 0; x < MR_T; x++) {
                    uint16_t c = px[(ty * MR_T - y0 + y) * MR_W + tx * MR_T + x];
                    t[y * MR_T + x] = c;
                    hs = (hs ^ c) * 16777619u;
                }
            hs = ((hs >> 16) ^ hs) & 0xFFFFu;
            if (!hs)
                hs = 1;
            if (hs == mr_hash[id])
                continue;
            if (MR_Q - (mr_w - mr_r) < MR_RECMAX) {   /* no room: the page keeps the old one for now */
                mr_stale_rows |= 1u << ty;
                continue;
            }
            {
                uint32_t at = mr_w;
                q_put(0);
                q_put((uint8_t)id);
                q_put((uint8_t)(id >> 8));
                tile_code(t);
                mr_q[at % MR_Q] = (uint8_t)(mr_w - at);
            }
            mr_hash[id] = (uint16_t)hs;
        }
    }
}

int mirror_take(uint8_t *out, int max)
{
    int n = 0;
    while (mr_r != mr_w) {
        int len = mr_q[mr_r % MR_Q], k;
        if (n + len > max)
            break;
        for (k = 0; k < len; k++)
            out[n + k] = mr_q[(mr_r + (uint32_t)k) % MR_Q];
        n += len;
        mr_r += (uint32_t)len;
    }
    return n;
}

uint32_t mirror_stale(void)
{
    if (!mr_active || MR_Q - (mr_w - mr_r) < MR_Q / 2)
        return 0;
    return mr_stale_rows;
}
