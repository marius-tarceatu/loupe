/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Marius Tarceatu (Loupe) */
/* Loupe: the piano (included by synth.c after wave.inc; 17 Dec, a sound check). Modelled, not sampled, Loupe's own
 * code: a note is its strings' partials, each a sine at its own frequency fading at its own rate, set going by the
 * hammer. What the model keeps of a real piano:
 *
 *   the strings   stiff, so each partial sits a little above k x the note, more so up high; the tuning stretched as a
 *                 tuner sets one (STRETCH: how much of both). (22 Dec) No two notes alike: each partial's level a few
 *                 dB off the smooth curve, its own way for each note, and none starts in step with another (in step,
 *                 they make a train of sharp pulses: a plucked string's, not a struck one's)
 *   the hammer    felt: the harder it comes (velocity) the less its spectrum falls with frequency (soft ~20 dB a kHz,
 *                 hard ~6), so a soft note is dark and a hard one bright (HARD its felt, VEL how much velocity
 *                 matters); it strikes an eighth or so along the string, so the partials near 8, 16 are weaker
 *                 (STRIKE moves it)
 *   the decay     each note's fall is two: a quick one, then, 20 dB down (the higher partials sooner), the long aftersound (PROMPT: how much
 *                 slower it is); the low partials' strings a hair apart, so they beat (UNISON); higher partials fade
 *                 faster (BRIGHT: less so); DECAY the whole length
 *   the dampers   letting go stops the note (DAMP how fast; the bass slower); the top notes have none, as on a
 *                 piano, and ring on
 *   the board     how well the soundboard sends each pitch out: the deep bass's fundamental is weak, as on a real one
 *   the thump     the wood: the hammer's blow rings the board's and the case's own low modes for a tenth of a second
 *                 (partials as well, at their own pitches), with the action's short noise (KNOCK)
 *   the width     a note's partials are shared between two places in the stereo field (SPREAD)
 *   the lid       open (127) or closing: the highs softened (LID); TONE tilts the whole sound darker or brighter
 *
 * A note starts at once with its loudest partials and the rest join within a few ms: PN_BUILD a block for all the notes
 * together (22 Dec: all of a chord's in one block took ~20 blocks' time, and crackled).
 *
 * A track's notes share a pool of PN_POOL partials (its engine memory, as every engine's): a note takes up to PARTS,
 * fewer when soft (the quiet ones aren't started); partials that have faded give their place back, and a new note
 * in a full pool takes the quietest. The render runs from flash through a pointer and calls only inline helpers. */

#include "piano_tables.h"

static const ppage_t PAGES_PIANO[2] = {
    {"HAMMER", {
        {"HARD", "HAMMER FELT", PN_HARD, 0, 127, PF_PCT, 0},
        {"STRK", "STRIKE POINT", PN_STRIKE, 0, 127, PF_PCT, 0},
        {"DEC", "DECAY", PN_DECAY, 0, 127, PF_PCT, 0},
        {"DAMP", "DAMPERS", PN_DAMP, 0, 127, PF_PCT, 0},
        {"UNIS", "UNISON DETUNE", PN_UNISON, 0, 127, PF_PCT, 0},
        {"BRIT", "BRIGHT DECAY", PN_BRIGHT, 0, 127, PF_PCT, 0},
        {"KNCK", "KNOCK", PN_KNOCK, 0, 127, PF_PCT, 0},
        {"VEL", "VELOCITY", PN_VEL, 0, 127, PF_PCT, 0},
    }},
    {"STRINGS", {
        {"STRT", "STRETCH", PN_STRETCH, 0, 127, PF_PCT, 0},
        {"PRMT", "PROMPT DECAY", PN_PROMPT, 0, 127, PF_PCT, 0},
        {"SPRD", "STEREO SPREAD", PN_SPREAD, 0, 127, PF_PCT, 0},
        {"PART", "PARTIALS", PN_PARTS, 0, 127, PF_PCT, 0},
        {"TONE", "TONE", PN_TONE, 0, 127, PF_BIP, 0},
        {"LID", "LID (CLOSED .. OPEN)", PN_LID, 0, 127, PF_PCT, 0},
        {"TUNE", "TUNE", PN_TUNE, 0, 48, PF_ST, 0},
        {"VOL", "VOLUME", PN_VOL, 0, 127, PF_PCT, 0},
    }},
};

/* (22 Dec) Marius: the UPRIGHT was what the piano should sound like (its wood, its strings' beating, its shorter fall),
 * the bright ones a harpsichord. So it is the GRAND now, as it was, and the others are small steps from it: none more
 * than ~4 dB brighter above 2 kHz */
/*                               HARD STRK DEC DAMP UNIS BRIT KNCK VEL  STRT PRMT SPRD PART TONE LID TUNE VOL */
static const xpreset_t PIANO_PRESETS[] = {
    {"GRAND",         {66, 58, 44, 66, 56, 52, 84, 108,      92, 100, 40, 110, 56, 108, 24, 100}},
    {"MELLOW GRAND",  {44, 62, 52, 66, 54, 48, 84, 104,      92, 108, 48, 110, 52, 100, 24, 90}},
    {"BRIGHT GRAND",  {74, 58, 48, 68, 54, 56, 80, 110,      92, 104, 46, 116, 60, 114, 24, 96}},
    {"UPRIGHT",       {60, 52, 36, 62, 70, 48, 108, 106,     104, 88, 26, 104, 52, 98, 24, 104}},
    {"HONKY TONK",    {64, 58, 42, 70, 100, 50, 92, 104,     98, 94, 44, 104, 55, 106, 24, 92}},
};
#define PIANO_NPRESET ((int)(sizeof PIANO_PRESETS / sizeof PIANO_PRESETS[0]))

#define PN_POOL 160              /* partials a track (the most it plays at once: its cost) */
#define PN_NV 16                 /* notes a track (the partials are the real limit) */
#define PN_NONE 0xFF
#define PN_TWINS 4               /* partials 1 .. 4: a beating twin beside each (its unison strings) */
#define PN_FADE 1                /* q.rsv: fading out to make room ... */
#define PN_SIDE 2                /* ... which of the note's two places it sounds from ... */
#define PN_NEW 4                 /* ... just started: it comes in over its first block */
#define PN_TAIL 8                /* ... in its aftersound */
#define PN_BUILD 14              /* partials started a block, all notes together */
#define PN_AMIN 1000             /* a partial quieter than this (Q23 of a sine: ~ -78 dB) gives its place back */
#define PN_MODES 6               /* the wood's modes (PN_WOOD) */
#define PN_GAIN 115              /* the notes' level against the other engines */
#define PN_ROOM 40               /* partials kept free (or fading out) for the next notes */
typedef struct {
    uint32_t ph, inc;
    int32_t a;                   /* its amplitude, Q23 of a sine (Q15 << 8) */
    uint16_t k;                  /* its fall a block, Q16 */
    uint8_t next, rsv;           /* the next of its note's (or of the free ones); rsv: PN_* */
} pnp_t;
typedef struct {
    int32_t lvl;                 /* its partials' amplitudes summed at the last block (the quietest is stolen) */
    uint16_t age, kslow;         /* blocks since the strike; how much slower a partial's aftersound falls, Q15 */
    int32_t base;                /* its level (Q15-ish) ... */
    uint32_t inc0;               /* ... its first partial's step ... */
    int16_t f1, slope, sig0;     /* ... and pitch (Hz), the hammer's fall (dB x 16 a kHz), the note's (dB x 16 a s) */
    uint8_t step;                /* what it starts next (pn_start: 0 done) */
    uint8_t half;                /* struck again: this strike falls by half */
    uint16_t dk;                 /* the damper's fall a block, Q16 (0: off the string) */
    int16_t g[2][2];             /* its two places in the stereo field: left, right (Q14) */
    uint8_t note, gate, live, head;
    int16_t att, atts;           /* the felt's contact: the strike rises over ~1 ms (hard) .. 4 ms (soft), Q15 */
} pnv_t;
typedef struct {
    pnp_t q[PN_POOL];
    pnv_t v[PN_NV];
    uint8_t free, nfree, nfading, building;   /* building: notes still starting partials */
    int32_t nz, nenv, nlp, nlp2, nk, ns;   /* the action's noise: its envelope, two low-passes, ... */
} piano_part_t;

static piano_part_t *piano_of(int p);    /* synth.c: the part's engine memory */

/* 2^(c8 / 9600): c8 in 1/8 cents, Q30 (64 bits: up to many octaves) */
static inline __attribute__((always_inline)) uint64_t pn_exp2(int32_t c8)
{
    int32_t o = c8 >= 0 ? c8 / 9600 : -((-c8 + 9599) / 9600);
    int64_t z = (int64_t)((c8 - o * 9600) * 77527);           /* (frac / 9600) x ln 2, Q30 */
    int64_t r = 213044;                                         /* 1/5040 */
    r = ((r * z) >> 30) + 1491308;                              /* 1/720 */
    r = ((r * z) >> 30) + 8947849;                              /* 1/120 */
    r = ((r * z) >> 30) + 44739243;                             /* 1/24 */
    r = ((r * z) >> 30) + 178956971;                            /* 1/6 */
    r = ((r * z) >> 30) + 536870912;                            /* 1/2 */
    r = ((r * z) >> 30) + 1073741824;
    r = ((r * z) >> 30) + 1073741824;
    return o >= 0 ? (uint64_t)r << (o > 20 ? 20 : o) : (uint64_t)r >> (-o > 40 ? 40 : -o);
}

/* a table's value between its points: t[i] at x = i x step */
static inline __attribute__((always_inline)) int32_t pn_lerp(const uint16_t *t, int n, int32_t x, int32_t step)
{
    int32_t i, f;
    if (x <= 0)
        return t[0];
    i = x / step;
    if (i >= n - 1)
        return t[n - 1];
    f = x - i * step;
    return t[i] + (t[i + 1] - t[i]) * f / step;
}

/* a fall of sig (per second, Q16) as a factor a block, Q16: e^-x, x = sig / (blocks a second) (no 64-bit division:
 * the keyboard's code has none) */
static inline __attribute__((always_inline)) uint32_t pn_fall(int32_t sig)
{
    int32_t x = sig / (LP_SR / LP_BLOCK);        /* Q16 a block */
    int64_t k;
    if (x >= 40000)
        return 16384u;
    k = 65536 - x + (((int64_t)x * x) >> 17) - (int32_t)((((int64_t)x * x * x) >> 32) / 6);
    return k < 16384 ? 16384u : k > 65535 ? 65535u : (uint32_t)k;
}

static void piano_reset(int p)
{
    piano_part_t *pp = piano_of(p);
    int i;
    lp_memset(pp, 0, sizeof *pp);
    for (i = 0; i < PN_POOL; i++)
        pp->q[i].next = (uint8_t)(i + 1 < PN_POOL ? i + 1 : PN_NONE);
    pp->free = 0;
    pp->nfree = PN_POOL;
    for (i = 0; i < PN_NV; i++)
        pp->v[i].head = PN_NONE;
    pp->nz = 0x2545F491;
}

static void pn_release_list(piano_part_t *pp, uint8_t h)
{
    while (h != PN_NONE) {
        uint8_t nx = pp->q[h].next;
        if (pp->q[h].rsv & PN_FADE)
            pp->nfading--;
        pp->q[h].next = pp->free;
        pp->free = h;
        pp->nfree++;
        h = nx;
    }
}

/* dB (x 16) as a factor, Q15 (up to +18 dB) */
static inline __attribute__((always_inline)) int32_t pn_db(int32_t d16)
{
    int32_t x = 768 - (((d16 > 280 ? 280 : d16) * 680) >> 8), i, f;   /* octaves under +18 dB, Q8 */
    if (x > 18 * 256)
        return 0;
    i = (x & 255) >> 2;
    f = x & 3;
    return (int32_t)(((uint32_t)(PN_EXP[i] - (((PN_EXP[i] - PN_EXP[i + 1]) * f) >> 2)) << 3) >> (x >> 8));
}

/* a fall of dB (x 16) a second as a factor a block, Q16 */
static inline __attribute__((always_inline)) uint16_t pn_falldb(int32_t d16)
{
    uint32_t x = (uint32_t)lp_clamp(d16, 0, 90000) * 351u >> 10, xx;   /* nepers a block, Q16 */
    xx = x * x >> 16;
    x = 65536u - x + (xx >> 1) - xx * x / 393216u;
    return (uint16_t)(x > 65535u ? 65535u : x);
}

/* sqrt(1 + x), x Q20 (up to 4), Q15 */
static inline __attribute__((always_inline)) uint32_t pn_sqrt1(uint32_t x)
{
    uint32_t i = x >> 16, f = (x & 65535u) >> 2;
    if (i > 63u)
        return 2u * PN_SQRT[64];
    return 2u * PN_SQRT[i] + ((2u * (uint32_t)(PN_SQRT[i + 1] - PN_SQRT[i]) * f) >> 14);
}

/* bits of its own for each note and partial, the same each time */
static inline __attribute__((always_inline)) uint32_t pn_bits(uint32_t note, uint32_t k)
{
    uint32_t h = (note * 131u + k) * 2654435761u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    return h ^ h >> 16;
}

/* the wood: the soundboard's and the case's lowest modes. Hz, dB under the note at C4 and below / at C6 and above,
 * the fall in dB a second */
static const struct { int16_t hz, lo, hi, fall; } PN_WOOD[PN_MODES] = {
    {53, -24, -44, 110}, {84, -12, -31, 260}, {123, -13, -32, 210}, {177, -15, -33, 200}, {281, -28, -27, 260},
    {452, -34, -22, 340}};

/* a partial for a note, from the pool: its step, its level, its fall; it comes in over its first block */
static inline __attribute__((always_inline)) void pn_add(piano_part_t *pp, pnv_t *v, uint32_t inc, int32_t a, uint16_t k,
                                                         uint32_t ph, int side)
{
    uint8_t h = pp->free;
    pnp_t *q;
    if (h == PN_NONE)
        return;
    q = &pp->q[h];
    pp->free = q->next;
    pp->nfree--;
    q->inc = inc;
    q->a = a << 8;
    q->k = k;
    q->ph = ph;
    q->rsv = (uint8_t)(PN_NEW | (side & 1 ? PN_SIDE : 0) | (side & PN_TAIL));
    q->next = v->head;
    v->head = h;
    v->lvl += a;
}

/* a note's next partial (v->step: 1, 2 the first two; 3 .. 8 the wood; from 9 on partials 3 ...) */
static void pn_start(piano_part_t *pp, pnv_t *v, const int16_t *m, int kmax, int32_t beta, int32_t brt_q8)
{
    int note = v->note, ni = lp_clamp(note, PN_LO, PN_HI) - PN_LO, st = v->step++, k, i;
    int32_t base = v->base, f1 = v->f1, f, d, p8, a, comb, sig, floor_a, skip = 0;
    uint64_t inc64;
    uint32_t inc, bits, ph;
    if (st > 2 && st <= 2 + PN_MODES) {
        i = st - 3;
        d = note <= 60 ? PN_WOOD[i].lo * 16 : note >= 84 ? PN_WOOD[i].hi * 16
            : PN_WOOD[i].lo * 16 + (PN_WOOD[i].hi - PN_WOOD[i].lo) * (note - 60) * 2 / 3;
        a = (int32_t)(((int64_t)base * pn_db(d)) >> 15) * m[PN_KNOCK] / 50;
        if (a >= 8)
            pn_add(pp, v, ((uint32_t)PN_WOOD[i].hz * 16u + (uint32_t)(note & 7)) * 6087u, a,
                   pn_falldb(PN_WOOD[i].fall * 16), pn_bits((uint32_t)note, 200u + (uint32_t)i), (i & 1) | PN_TAIL);   /* (no tail) */
        return;
    }
    k = st <= 2 ? st : st - PN_MODES;
    if (k > kmax)
        goto done;
    bits = pn_bits((uint32_t)note, (uint32_t)k);
    if (k > 20 && f1 < 110) {                    /* five in eight under ~C3, one in two under ~C2, a little louder */
        skip = f1 < 60 ? 2 : 1;
        if ((bits >> 25 & 7u) < (skip == 2 ? 4u : 3u))
            return;
    }
    inc64 = ((uint64_t)v->inc0 * (uint32_t)k * pn_sqrt1((uint32_t)(PN_B[ni] * m[PN_STRETCH] / 64 * k * k))) >> 15;
    if (inc64 >= 1558249274u)                    /* (above 16 kHz: none) */
        goto done;
    inc = (uint32_t)inc64;
    f = (int32_t)((inc64 * LP_SR) >> 32);
    p8 = note * 800 + PN_STR8[ni] * m[PN_STRETCH] / 64 + (m[PN_TUNE] - 24) * 800 + PN_LOGK8[k];
    d = -v->slope * (f - f1) / 1000 + skip * 22;
    i = p8 / 800;
    d += i < 0 ? PN_BOARD[0] : i > 134 ? PN_BOARD[135] : PN_BOARD[i] + (PN_BOARD[i + 1] - PN_BOARD[i]) * (p8 - i * 800) / 800;
    i = (int32_t)(bits & 255u) + (int32_t)(bits >> 8 & 255u) - 255;
    d += i * (k < 3 ? 40 : k < 8 ? 88 : 160) / 256;   /* (its own: +-2.5 dB, the third to seventh +-5, then +-10) */
    if (f > (f1 > 45 ? f1 : 45) * 9 / 4)
        d -= note < 36 ? 80 + (36 - note) * 5 : 80;   /* (the first few stand out: ~5 dB, 10 at the bottom) */
    d += (m[PN_TONE] - 64) * (p8 - 57600) / 6400;    /* TONE: +-4 dB an octave about 1 kHz (x 16) */
    if (d < -52 * 16) {                          /* far under: past the hammer's reach nothing louder comes */
        if (d < -70 * 16)
            goto done;
        return;
    }
    a = (int32_t)(((int64_t)base * pn_db(d)) >> 15);
    comb = sine_i((uint32_t)beta * (uint32_t)k);
    comb = 14000 + (((comb < 0 ? -comb : comb) * 18767) >> 15);   /* (the hammer is wide: a shallow dip) */
    a = (int32_t)(((int64_t)a * comb) >> 15);
    if (m[PN_LID] < 127)                         /* LID: closing it, a gentle low-pass from ~20 down to ~2 kHz */
        a = (int32_t)(((int64_t)a * pn_lerp(PN_HAM, 121, p8 - (95 + m[PN_LID] * 40 / 127) * 800 + 48000, 800)) >> 15);
    /* only partials within ~50 dB of the note's level; fewer when many already sound (they'd hide them) */
    floor_a = base / (pp->nfree > 60 ? 300 : pp->nfree > 30 ? 120 : pp->nfree > 12 ? 60 : 24);
    if (a < (floor_a < 8 ? 8 : floor_a))
        return;
    sig = v->sig0 + ((PN_SIGF[ni] * ((f - f1) >> 2) / 250) * brt_q8 >> 8);
    sig = sig * (208 + (int32_t)(bits >> 16 & 255u) * 96 / 256) >> 8;   /* (+-19 %: its own) */
    ph = bits * 2654435769u;
    pn_add(pp, v, inc, a, pn_falldb(sig), ph, k < 5 ? k & 1 : (int)(bits >> 24 & 1u));
    if (k <= PN_TWINS && m[PN_UNISON]) {         /* the unison's other string (UNISON 30: a quarter as loud), a hair off */
        int32_t df = (int32_t)(ph >> 8 & 255u) - 128;
        df += df < 0 ? -64 : 64;                 /* (UNISON 30: 0.2 .. 0.5 Hz at C4, more up high) */
        pn_add(pp, v, inc + (uint32_t)(df * m[PN_UNISON] * (7 + f / 120)), a * m[PN_UNISON] / 128, pn_falldb(sig),
               ph + 0x50000000u, (k + 1) & 1);
    }
    return;
done:
    v->step = 0;
    pp->building--;
}

/* the notes being started: PN_BUILD partials a block among them, first each note's lowest and its wood, then from the
 * lowest pitch up */
static void pn_build(int p, piano_part_t *pp)
{
    const int16_t *m = trk[p].p;
    int32_t beta = (int32_t)(0x80000000u / (uint32_t)(65 + m[PN_STRIKE] * 50 / 127) * 10u);   /* pi / (6.5 .. 11.5) */
    int32_t brt_q8 = (int32_t)(pn_exp2((64 - m[PN_BRIGHT]) * 9600 * 2 / 64) >> 22);
    int kmax = 12 + m[PN_PARTS] * (PN_KMAX - 12) / 127, n, j;   /* (of a bass note's upper ones, only some) */
    for (n = 0; n < PN_BUILD && pp->building; n++) {
        int32_t lo = 0x7FFFFFFF;
        pnv_t *b = 0;
        for (j = 0; j < PN_NV; j++) {
            pnv_t *v = &pp->v[j];
            int32_t key;
            if (!v->live || !v->step)
                continue;
            key = v->step <= 2 + PN_MODES ? v->step : 100 + (v->step - PN_MODES) * v->f1;
            if (key < lo) {
                lo = key;
                b = v;
            }
        }
        if (!b)
            break;
        if (pp->nfree < 2) {                     /* full: wait for the ones fading out, or do without */
            if (!pp->nfading) {
                b->step = 0;
                pp->building--;
            }
            break;
        }
        pn_start(pp, b, m, kmax, beta, brt_q8);
    }
}

static void piano_note(int p, int note, int vel, int on)
{
    piano_part_t *pp = piano_of(p);
    const int16_t *m = trk[p].p;
    pnv_t *v;
    int j, best = -1, ni;
    int32_t vg, base_a, dec_q8, h_q, slope;
    note = lp_clamp(note, 0, 127);
    if (!on) {                                   /* the dampers (none from F6 up) */
        int32_t sd, tdm;
        if (note >= 89)
            return;
        tdm = (int32_t)((2000 * pn_exp2(-(m[PN_DAMP] * 9600 * 464 / 100) / 127)) >> 30);   /* 2 s .. 80 ms */
        sd = 452722688 / (tdm > 40 ? tdm : 40);  /* 6.908 / T60, Q16 */
        if (note < 60)                           /* (the longer strings take longer: C2 half, A0 a fifth) */
            sd = note >= 36 ? sd - (sd / 48) * (60 - note) : sd / 2 - (sd / 50) * (36 - note);
        for (j = 0; j < PN_NV; j++) {
            v = &pp->v[j];
            if (!v->live || v->note != note || v->dk)   /* (a note struck again: its earlier strike too) */
                continue;
            v->gate = 0;
            v->dk = (uint16_t)pn_fall(sd);       /* (the render: the high partials twice as fast) */
        }
        return;
    }
    for (j = 0; j < PN_NV; j++) {                /* struck again while it rings: the hammer stops half of it */
        v = &pp->v[j];
        if (v->live && v->note == note) {
            v->gate = 0;
            v->half = 1;
        }
    }
    for (j = 0; j < PN_NV; j++)                  /* a free note, else the quietest */
        if (!pp->v[j].live) {
            best = j;
            break;
        }
    if (best < 0) {
        int32_t lo = 0x7FFFFFFF;
        for (j = 0; j < PN_NV; j++)
            if (pp->v[j].lvl < lo) {
                lo = pp->v[j].lvl;
                best = j;
            }
        v = &pp->v[best];
        if (v->step)
            pp->building--;
        for (j = 0; j < PN_NV && (j == best || pp->v[j].att < 32767); j++)
            ;
        if (j < PN_NV) {                         /* its partials fade out with another note's (no click) */
            uint8_t h;
            while ((h = v->head) != PN_NONE) {
                v->head = pp->q[h].next;
                pp->nfading += !(pp->q[h].rsv & PN_FADE);
                pp->q[h].rsv |= PN_FADE;
                pp->q[h].k = 40000;
                pp->q[h].next = pp->v[j].head;
                pp->v[j].head = h;
            }
        } else {
            pn_release_list(pp, v->head);
        }
#ifdef PN_STATS
        pn_stat_steals++;
#endif
    }
    v = &pp->v[best];
    v->head = PN_NONE;
    v->note = (uint8_t)note;
    v->gate = 1;
    v->live = 1;
    v->half = 0;
    v->dk = 0;
    v->step = 1;
    pp->building++;
    {                                            /* its two places: low notes left, high right (the player's side) */
        int32_t sp = m[PN_SPREAD], c = 0x20000000 + (note - 64) * sp / 127 * (0x0C000000 / 64), w = sp * (0x16000000 / 64);
        for (j = 0; j < 2; j++) {
            int32_t pan = lp_clamp(j ? c + w : c - w, 0x01000000, 0x3F000000);
            v->g[j][1] = (int16_t)((sine_i((uint32_t)pan) * 23170) >> 15);
            v->g[j][0] = (int16_t)((sine_i((uint32_t)pan + 0x40000000u) * 23170) >> 15);
        }
    }
    ni = lp_clamp(note, PN_LO, PN_HI) - PN_LO;
    vel = lp_clamp(vel, 1, 127);
    v->att = 0;
    v->atts = (int16_t)(32767 * 726 / (4000 + (127 - vel) * 5000 / 127));
    vg = vel_gain(vel, m[PN_VEL]);
    /* the hammer: how many dB (x 16) its spectrum falls a kHz: 32 e^(-v / 74), v the velocity (HARD: the felt) */
    h_q = 80 + (vel - 80) * m[PN_VEL] / 110;
    h_q = lp_clamp(h_q, 1, 160) * (32 + m[PN_HARD]) / 96;
    slope = (int32_t)((512 * pn_exp2(-h_q * 188)) >> 30) * PN_SLOPE[ni] >> 8;
    dec_q8 = (int32_t)(pn_exp2((64 - m[PN_DECAY]) * 9600 * 2 / 64) >> 22);   /* 1/4 .. 4 x the fall, Q8 */
    base_a = (int32_t)(((int64_t)vg * (m[PN_VOL] + 16) * PN_GAIN) >> 14);   /* the note's level, Q15-ish */
    base_a = (int32_t)(((int64_t)base_a * vel_gain(vel, m[PN_VEL] * 3 / 8)) >> 15);   /* (a grand's range: ~1.4 x ours) */
    base_a = (int32_t)(((int64_t)base_a * pn_db(PN_LEVEL[ni])) >> 15);
    v->base = v->lvl = base_a;
    v->inc0 = (uint32_t)(((uint64_t)xe_pinc(note * 16) * pn_exp2(PN_STR8[ni] * m[PN_STRETCH] / 64 + (m[PN_TUNE] - 24) * 800)) >> 30);
    v->f1 = (int16_t)(((uint64_t)v->inc0 * LP_SR) >> 32);
    v->slope = (int16_t)slope;
    v->sig0 = (int16_t)lp_clamp(PN_SIG[ni] * dec_q8 >> 8, 1, 32000);
    v->age = 0;
    v->kslow = (uint16_t)(32767 - (32767 - PN_LATE[ni] * 128) * m[PN_PROMPT] / 127);
    {                                            /* the action's noise: a few ms */
        int32_t kn = (int32_t)(((int64_t)base_a * m[PN_KNOCK]) >> 7) / 2;
        if (kn > pp->nenv)
            pp->nenv = kn;
        pp->nk = 2 + vel / 24;                   /* (a little brighter when hard) */
        pp->ns = 8;
    }
}

static void piano_all_off(int p)
{
    piano_reset(p);
}

static int piano_voices(int p)
{
    piano_part_t *pp = piano_of(p);
    int j, n = 0;
    for (j = 0; j < PN_NV; j++)
        n += pp->v[j].live;
    return n;
}

static inline __attribute__((always_inline)) int pn_log2(uint32_t x)
{
    int n = 0;
    if (x >> 16) { n += 16; x >>= 16; }
    if (x >> 8) { n += 8; x >>= 8; }
    if (x >> 4) { n += 4; x >>= 4; }
    if (x >> 2) { n += 2; x >>= 2; }
    return n + (int)(x >> 1);
}

static void piano_render(int p, int32_t *L, int32_t *R)
{
    piano_part_t *pp = piano_of(p);
    int32_t vb[2][LP_BLOCK], i, j;
    if (pp->building)
        pn_build(p, pp);
    for (j = 0; j < PN_NV; j++) {
        pnv_t *v = &pp->v[j];
        uint8_t h, prev = PN_NONE;
        int32_t lvl = 0, half = v->half;
        uint32_t dk = v->dk;
        if (!v->live)
            continue;
        v->age += v->age < 65535;
        v->half = 0;
        lp_memset(vb, 0, sizeof vb);
        h = v->head;
        while (h != PN_NONE) {
            pnp_t *q = &pp->q[h];
            uint8_t nx = q->next;
            int32_t a0 = q->a, a1 = (int32_t)(((int64_t)a0 * q->k) >> 16), da, amp;
            int32_t *b = vb[q->rsv & PN_SIDE ? 1 : 0];
            uint32_t ph, inc;
            if (!(q->rsv & (PN_TAIL | PN_FADE)) && (uint32_t)v->age * (65535u - q->k) > 151000u) {   /* 20 dB down: its */
                q->rsv |= PN_TAIL;                                                        /* aftersound, slower */
                q->k = (uint16_t)(65535 - (((65535 - q->k) * v->kslow) >> 15));
            }
            if (dk) {                            /* the damper: twice as fast above 2 kHz */
                a1 = (int32_t)(((int64_t)a1 * dk) >> 16);
                if (q->inc > 194783000u)
                    a1 = (int32_t)(((int64_t)a1 * dk) >> 16);
            }
            a1 >>= half;
            if (q->rsv & PN_NEW) {               /* (in over its first block) */
                q->rsv &= (uint8_t)~PN_NEW;
                a0 = 0;
            }
            if (a1 < PN_AMIN || (a1 >> 8) < (v->lvl >> 10)) {   /* faded (or ~60 dB under its note): its place back */
                if (q->rsv & PN_FADE)
                    pp->nfading--;
                if (prev == PN_NONE)
                    v->head = nx;
                else
                    pp->q[prev].next = nx;
                q->next = pp->free;
                pp->free = h;
                pp->nfree++;
                h = nx;
                continue;
            }
            q->a = a1;
            lvl += a1 >> 8;
            da = (a1 - a0) >> 5;
            amp = a0;
            ph = q->ph;
            inc = q->inc;
            if ((a0 >> 5) > v->base) {           /* (within ~18 dB of its note) */
                for (i = 0; i < LP_BLOCK; i++) {
                    amp += da;
                    b[i] += (sine_i(ph) * (amp >> 8)) >> 15;
                    ph += inc;
                }
            } else {                             /* a quiet one: the sine's nearest point does (its error ~-73 dB),
                                                  * its level a step every 4 samples */
                uint32_t p2 = ph + (1u << 21);
                for (i = 0; i < LP_BLOCK; i += 4) {
                    int32_t g = (amp += 4 * da) >> 8;
                    b[i] += (SINE[p2 >> 22] * g) >> 15;
                    p2 += inc;
                    b[i + 1] += (SINE[p2 >> 22] * g) >> 15;
                    p2 += inc;
                    b[i + 2] += (SINE[p2 >> 22] * g) >> 15;
                    p2 += inc;
                    b[i + 3] += (SINE[p2 >> 22] * g) >> 15;
                    p2 += inc;
                }
                ph += inc * LP_BLOCK;
            }
            q->ph = ph;
            prev = h;
            h = nx;
        }
        v->lvl = lvl;
        if (v->head == PN_NONE) {
            if (v->step)                         /* (its partials to come) */
                v->lvl = v->base;
            else
                v->live = 0;
            continue;
        }
        if (v->att < 32767) {                    /* the strike's rise */
            int32_t a0 = v->att, a1 = a0 + v->atts > 32767 ? 32767 : a0 + v->atts;
            v->att = (int16_t)a1;
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t e = a0 + (((a1 - a0) * i) >> 5);
                vb[0][i] = (int32_t)(((int64_t)vb[0][i] * e) >> 15);
                vb[1][i] = (int32_t)(((int64_t)vb[1][i] * e) >> 15);
            }
        }
        {
            int32_t al = v->g[0][0], ar = v->g[0][1], bl = v->g[1][0], br = v->g[1][1];
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t a = vb[0][i] >> 2, b = vb[1][i] >> 2;
                L[i] += (a * al + b * bl) >> 12;
                R[i] += (a * ar + b * br) >> 12;
            }
        }
    }
    if (pp->nfree + pp->nfading < PN_ROOM) {    /* room for the next notes: the quietest few fade out in ~10 ms */
        uint8_t cnt[24];
        int32_t need = PN_ROOM - pp->nfree - pp->nfading, th, x;
        uint8_t h;
        need = need > 8 ? 8 : need;
        lp_memset(cnt, 0, sizeof cnt);
        for (j = 0; j < PN_NV; j++)              /* how many there are in each octave of level ... */
            if (pp->v[j].live)
                for (h = pp->v[j].head; h != PN_NONE; h = pp->q[h].next)
                    if (!(pp->q[h].rsv & (PN_FADE | PN_NEW)))
                        cnt[lp_clamp(pn_log2((uint32_t)pp->q[h].a), 0, 23)]++;
        for (th = 0, x = 0; th < 18 && (x += cnt[th]) < need; th++)   /* ... those under -24 dB or so at most */
            ;
        for (j = 0; j < PN_NV && need > 0; j++)
            if (pp->v[j].live)
                for (h = pp->v[j].head; h != PN_NONE && need > 0; h = pp->q[h].next) {
                    pnp_t *q = &pp->q[h];
                    if (!(q->rsv & (PN_FADE | PN_NEW)) && !(q->a >> (th + 1))) {
                        q->rsv |= PN_FADE;
                        q->k = 40000;            /* (-4.3 dB a block) */
                        pp->nfading++;
                        need--;
                    }
                }
    }
    if (pp->nenv) {                              /* the action's noise, through two low-passes */
        int32_t e = pp->nenv, lp = pp->nlp, lp2 = pp->nlp2, kk = pp->nk, s = pp->ns;
        for (i = 0; i < LP_BLOCK && e; i++) {
            int32_t nn = (int32_t)noise32(&pp->nz) >> 17, o;
            lp += ((nn - lp) * kk) >> 5;
            lp2 += ((lp - lp2) * kk) >> 5;
            o = (int32_t)(((int64_t)lp2 * e) >> 15);
            L[i] += o;
            R[i] += o;
            e -= (e >> s) + 1;
            if (e < 0)
                e = 0;
        }
        pp->nenv = e;
        pp->nlp = e ? lp : 0;
        pp->nlp2 = e ? lp2 : 0;
    }
}
