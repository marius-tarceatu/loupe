/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the looper engine (see looper.h for the model). Audio context only, except the queries. */
#include "looper.h"

looper_t LP;

const uint16_t QG_TICKS[QG_COUNT] = {240, 120, 60, 160, 80};
const char *const QG_NAME[QG_COUNT] = {"1/8", "1/16", "1/32", "1/8T", "1/16T"};

#define OPEN 0x7fffffff
#define LATE_GRACE 60            /* a press up to 1/32 note after a boundary still counts as on it */
#define PREROLL (LP_BEAT / 2)    /* notes up to half a beat before a take starts land on its first tick */

static uint32_t tick_inc;        /* ticks a block, Q16 */
static int16_t hdelta[LP_NTRK][128];   /* quantize shift of each held note's note-on (for its note-off) */
static uint8_t fresh_until[LP_NTRK];   /* cycle at which fresh_pass stops mattering */
static uint8_t cursor_dirty[LP_NTRK];
static uint16_t ridx[LP_MAXEV];        /* scratch: raw-order index list (rebuild) */

/* ------------------------------------------------------------------ helpers --- */
static int32_t floordiv(int32_t a, int32_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int32_t modp(int32_t a, int32_t b) { int32_t r = a % b; return r < 0 ? r + b : r; }

static int32_t quantum(void)
{
    return LP.close_q == CQ_BEAT ? LP_BEAT : LP.close_q == CQ_HALF ? LP_BAR / 2 : LP_BAR;
}

static int32_t tpos(const track_lp_t *t, int32_t g) { return modp(g - t->anchor, t->len); }

static inline int vis(const track_lp_t *t, const lev_t *e)
{
    return e->born <= t->cur_pass && (!e->dead || e->dead > t->cur_pass);
}

static void set_bit(uint8_t *b, int n, int on)
{
    if (on)
        b[n >> 3] |= (uint8_t)(1u << (n & 7));
    else
        b[n >> 3] &= (uint8_t)~(1u << (n & 7));
}
static int get_bit(const uint8_t *b, int n) { return (b[n >> 3] >> (n & 7)) & 1; }

static uint16_t lower_bound(const track_lp_t *t, int32_t etick)
{
    uint16_t lo = 0, hi = t->nev;
    while (lo < hi) {
        uint16_t mid = (uint16_t)((lo + hi) >> 1);
        if (t->ev[mid].etick < etick)
            lo = (uint16_t)(mid + 1);
        else
            hi = mid;
    }
    return lo;
}

static uint16_t upper_bound(const track_lp_t *t, int32_t etick)
{
    uint16_t lo = 0, hi = t->nev;
    while (lo < hi) {
        uint16_t mid = (uint16_t)((lo + hi) >> 1);
        if (t->ev[mid].etick <= etick)
            lo = (uint16_t)(mid + 1);
        else
            hi = mid;
    }
    return lo;
}

/* where a note plays: quantized (to the grid, by the strength), then swung: a note on an off-beat of the grid
 * (1/16 without quantize) moves late by up to a third of the grid (a triplet feel at 127) */
static int32_t qdelta(const track_lp_t *t, int32_t tick)
{
    int32_t g = t->q_on ? QG_TICKS[t->q_grid] : 120, n, d = 0, at;
    if (t->q_on) {
        n = (tick + g / 2) / g * g;
        d = (n - tick) * t->q_str / 100;
    }
    if (t->swing) {
        at = tick + d;
        n = (at + g / 2) / g;                      /* the nearest grid line */
        if ((n & 1) && (at - n * g < g / 4) && (n * g - at < g / 4))
            d += t->swing * g / (3 * 127);
    }
    return d;
}

static void reset_track(int i)
{
    track_lp_t *t = &LP.t[i];
    uint8_t q_on = t->q_on, q_grid = t->q_grid, q_str = t->q_str, replace = t->replace, muted = t->muted;
    uint8_t swing = t->swing;
    lp_memset(t, 0, sizeof *t);
    t->swing = swing;
    t->q_on = q_on;
    t->q_grid = q_grid;
    t->q_str = q_str;
    t->replace = replace;
    t->muted = muted;
    t->close_at = OPEN;
    fresh_until[i] = 0;
    cursor_dirty[i] = 1;
}

/* ------------------------------------------------------------------ passes --- */
/* remove the redo history (events born after cur_pass, deaths after it), and flatten when the pass numbers run out */
static void begin_pass(int i)
{
    track_lp_t *t = &LP.t[i];
    uint16_t r, w = 0;
    int flatten = t->cur_pass >= 250;
    for (r = 0; r < t->nev; r++) {
        lev_t e = t->ev[r];
        if (e.born > t->cur_pass)
            continue;
        if (e.dead > t->cur_pass)
            e.dead = 0;
        if (flatten) {
            if (e.dead)
                continue;
            e.born = 1;
        }
        t->ev[w++] = e;
    }
    t->nev = w;
    if (flatten)
        t->cur_pass = 1;
    t->cur_pass++;
    t->max_pass = t->cur_pass;
    t->rec_pass = t->cur_pass;
    t->fresh_pass = t->cur_pass;
    fresh_until[i] = 0;
    for (r = 0; r < 256u; r++)
        t->touch_tick[r] = -1;
    cursor_dirty[i] = 1;
}

/* quantize: recompute every event's etick from its played tick, then sort by etick (stable) */
static void rebuild(track_lp_t *t)
{
    int16_t last[128];
    uint16_t i, j, n = t->nev;
    for (i = 0; i < n; i++)
        ridx[i] = i;
    for (i = 1; i < n; i++) {                       /* raw order (the array is nearly in it already) */
        uint16_t v = ridx[i];
        j = i;
        while (j > 0 && t->ev[ridx[j - 1]].tick > t->ev[v].tick) {
            ridx[j] = ridx[j - 1];
            j--;
        }
        ridx[j] = v;
    }
    lp_memset(last, 0, sizeof last);
    for (i = 0; i < n; i++) {                       /* seed: a note-off before its note-on wraps from the end */
        lev_t *e = &t->ev[ridx[i]];
        if (e->kind == EV_NOTEON)
            last[e->d1 & 127] = (int16_t)qdelta(t, e->tick);
    }
    for (i = 0; i < n; i++) {
        lev_t *e = &t->ev[ridx[i]];
        int32_t d = 0;
        if (e->kind == EV_NOTEON) {
            d = qdelta(t, e->tick);
            last[e->d1 & 127] = (int16_t)d;
        } else if (e->kind == EV_NOTEOFF) {
            d = last[e->d1 & 127];
        }
        e->etick = (uint16_t)modp(e->tick + d, t->len);
    }
    for (i = 1; i < n; i++) {                       /* by etick, stable */
        lev_t v = t->ev[i];
        j = i;
        while (j > 0 && t->ev[j - 1].etick > v.etick) {
            t->ev[j] = t->ev[j - 1];
            j--;
        }
        t->ev[j] = v;
    }
}

/* the first take closes: its length is known now */
static void finalize(int i)
{
    track_lp_t *t = &LP.t[i];
    uint16_t k;
    t->len = (uint16_t)(t->close_at - t->rec_start);
    t->anchor = t->close_at;                         /* position 0 = now (= rec_start + len, the same phase) */
    for (k = 0; k < t->nev; k++) {
        lev_t *e = &t->ev[k];
        e->cyc = 0;
        if (e->tick >= t->len) {                     /* played after a late close: the next cycle's start, heard live */
            e->tick = (uint16_t)(e->tick - t->len);
            if (e->tick >= t->len)
                e->tick = (uint16_t)(t->len - 1);
            e->cyc = 1;
        }
    }
    rebuild(t);
    for (k = 0; k < t->nev; k++) {
        lev_t *e = &t->ev[k];
        if ((e->kind == EV_NOTEON || e->kind == EV_NOTEOFF) && e->tick > e->etick + t->len / 2)
            e->cyc = 1;                              /* quantized forward over the end: it would sound again now */
    }
    t->state = TS_PLAY;
    t->od = 0;
    t->close_at = OPEN;
    t->wraps = 1;
    fresh_until[i] = 3;
    t->cursor = 0;
    cursor_dirty[i] = 1;
}

/* ------------------------------------------------------------- recording --- */
static void rec_event(int i, int32_t p, int kind, int d1, int d2)
{
    track_lp_t *t = &LP.t[i];
    lev_t e;
    uint16_t at, k;
    if (t->nev >= LP_MAXEV) {
        t->full = 1;
        return;
    }
    e.tick = (uint16_t)p;
    e.kind = (uint8_t)kind;
    e.d1 = (uint8_t)d1;
    e.d2 = (uint8_t)d2;
    e.born = t->rec_pass;
    e.dead = 0;
    e.cyc = 0;
    if (t->state == TS_REC || t->state == TS_ARMED) {   /* first take: in played order; quantized at the close */
        e.etick = e.tick;
        t->ev[t->nev++] = e;
        return;
    }
    {
        int32_t d = 0, diff;
        if (kind == EV_NOTEON) {
            d = qdelta(t, p);
            hdelta[i][d1 & 127] = (int16_t)d;
        } else if (kind == EV_NOTEOFF) {
            d = hdelta[i][d1 & 127];
        }
        e.etick = (uint16_t)modp(p + d, t->len);
        diff = (int32_t)e.etick - p;
        e.cyc = (uint8_t)(diff < -(int32_t)t->len / 2 ? t->wraps + 1 : t->wraps);
    }
    at = upper_bound(t, e.etick);
    for (k = t->nev; k > at; k--)
        t->ev[k] = t->ev[k - 1];
    t->ev[at] = e;
    t->nev++;
    cursor_dirty[i] = 1;
}

/* the position a live event records at, or -1 when the track isn't taking it */
static int32_t rec_pos(int i)
{
    track_lp_t *t = &LP.t[i];
    int32_t g = LP.gtick;
    if (LP.xport == XP_STOPPED)
        return -1;
    if (t->state == TS_ARMED)
        return t->rec_start - g <= PREROLL ? 0 : -1;
    if (t->state == TS_REC) {
        int32_t p = g - t->rec_start;
        return p < 0 ? 0 : p < LP_MAXLEN ? p : -1;
    }
    if (t->state == TS_PLAY && t->od) {
        if (g < t->anchor)
            return t->anchor - g <= PREROLL ? 0 : -1;
        return tpos(t, g);
    }
    return -1;
}

void looper_live(int i, int kind, int d1, int d2)
{
    track_lp_t *t = &LP.t[i];
    int32_t p = rec_pos(i);
    if (kind == EV_NOTEOFF) {
        int held = get_bit(t->held, d1 & 127);
        if (!held)
            return;
        set_bit(t->held, d1 & 127, 0);
        if (p < 0) {                                  /* the take ended while the key was down: its note-off still goes in */
            if (!t->len || t->state != TS_PLAY || LP.xport == XP_STOPPED)
                return;
            p = tpos(t, LP.gtick);
        }
        rec_event(i, p, EV_NOTEOFF, d1, 0);
        return;
    }
    if (p < 0)
        return;
    if (kind == EV_NOTEON) {
        set_bit(t->held, d1 & 127, 1);
        rec_event(i, p, kind, d1, d2);
        return;
    }
    if (kind == EV_PARAM && t->state == TS_PLAY) {   /* automation: a new move replaces the old one where it passes */
        int id = d1 & 255;
        int32_t from = t->touch_tick[id];
        uint16_t k;
        if (from < 0 || modp(p - from, t->len) > LP_BEAT / 2)
            from = p - 1;
        for (k = 0; k < t->nev; k++) {
            lev_t *e = &t->ev[k];
            if (e->kind == EV_PARAM && e->d1 == id && e->born < t->rec_pass && vis(t, e)
                && modp(e->etick - from, t->len) > 0 && modp(e->etick - from, t->len) <= modp(p - from, t->len))
                e->dead = t->rec_pass;
        }
        t->touch_tick[id] = (int16_t)p;
    }
    if (kind != EV_NOTEOFF) {                        /* thin a stream: the same tick keeps the latest value */
        uint16_t k;
        for (k = t->nev; k > 0; k--) {
            lev_t *e = &t->ev[k - 1];
            if (e->born == t->rec_pass && e->kind == kind && e->tick == p && (kind != EV_PARAM || e->d1 == d1)) {
                e->d1 = (uint8_t)d1;
                e->d2 = (uint8_t)d2;
                return;
            }
            if (t->state != TS_PLAY && k + 8 < t->nev)
                break;
        }
    }
    rec_event(i, p, kind, d1, d2);
}

/* notes still held when the transport stops get their note-off at the stop position */
static void close_held(int i)
{
    track_lp_t *t = &LP.t[i];
    int n;
    for (n = 0; n < 128; n++) {
        if (!get_bit(t->held, n))
            continue;
        set_bit(t->held, n, 0);
        if (t->state == TS_PLAY && t->len)
            rec_event(i, tpos(t, LP.gtick), EV_NOTEOFF, n, 0);
    }
}

/* ------------------------------------------------------------- playback --- */
static void fire(int i, const lev_t *e)
{
    switch (e->kind) {
    case EV_NOTEON: out_note(i, e->d1, e->d2, 1); break;
    case EV_NOTEOFF: out_note(i, e->d1, 0, 0); break;
    case EV_PARAM: out_param(i, e->d1, e->d2); break;
    case EV_BEND: out_bend(i, e->d1 | e->d2 << 7); break;
    case EV_PRESS: out_press(i, e->d1); break;
    case EV_MOD: out_mod(i, e->d1); break;
    default: break;
    }
}

/* replace mode: erase the older passes where the playhead passes while recording (not the note-offs of notes begun
 * before the punch-in: those would hang). A note-on goes with its note-off. */
static void erase_range(int i, int32_t a, int32_t b)
{
    track_lp_t *t = &LP.t[i];
    uint16_t k = lower_bound(t, a);
    for (; k < t->nev && t->ev[k].etick < b; k++) {
        lev_t *e = &t->ev[k];
        uint16_t j, c;
        if (e->born >= t->rec_pass || !vis(t, e) || e->kind == EV_NOTEOFF)
            continue;
        e->dead = t->rec_pass;
        if (e->kind != EV_NOTEON)
            continue;
        for (c = 1, j = (uint16_t)((k + 1) % t->nev); c < t->nev; c++, j = (uint16_t)((j + 1) % t->nev)) {
            lev_t *o = &t->ev[j];
            if (o->kind == EV_NOTEOFF && o->d1 == e->d1 && o->born == e->born && vis(t, o)) {
                o->dead = t->rec_pass;
                break;
            }
        }
    }
}

static void play_range(int i, int32_t a, int32_t b)   /* positions a .. b - 1 */
{
    track_lp_t *t = &LP.t[i];
    if (t->od && t->replace)
        erase_range(i, a, b);
    if (cursor_dirty[i] || (t->cursor < t->nev && t->ev[t->cursor].etick < a)
        || (t->cursor > 0 && t->ev[t->cursor - 1].etick >= a)) {
        t->cursor = lower_bound(t, a);
        cursor_dirty[i] = 0;
    }
    while (t->cursor < t->nev && t->ev[t->cursor].etick < b) {
        const lev_t *e = &t->ev[t->cursor++];
        if (!vis(t, e) || t->muted)
            continue;
        if (e->born == t->fresh_pass && e->cyc == t->wraps)
            continue;                                /* heard live in this cycle */
        fire(i, e);
    }
}

static void wrap(int i)
{
    track_lp_t *t = &LP.t[i];
    t->wraps++;
    t->cursor = 0;
    cursor_dirty[i] = 0;
    if (fresh_until[i] && t->wraps == fresh_until[i] && !t->od) {
        t->fresh_pass = 0;
        fresh_until[i] = 0;
    }
}

static void play_track(int i, int32_t g0, int32_t g1)   /* global ticks g0 .. g1 - 1 */
{
    track_lp_t *t = &LP.t[i];
    int32_t p0, span;
    if (!t->len || g1 <= t->anchor)
        return;
    if (g0 < t->anchor)
        g0 = t->anchor;
    span = g1 - g0;
    p0 = tpos(t, g0);
    while (span > 0) {
        int32_t room = t->len - p0, n = span < room ? span : room;
        play_range(i, p0, p0 + n);
        span -= n;
        p0 += n;
        if (p0 >= t->len) {
            p0 = 0;
            wrap(i);
        }
    }
    t->pos = (uint16_t)p0;
}

/* ------------------------------------------------------------ transport --- */
void looper_set_tempo(int bpm10)
{
    bpm10 = lp_clamp(bpm10, LP_BPM_MIN * 10, LP_BPM_MAX * 10);
    LP.bpm10 = (uint16_t)bpm10;
    tick_inc = (uint32_t)(((uint64_t)bpm10 * LP_PPQN * LP_BLOCK * 65536u) / (600u * (uint64_t)LP_SR));
}

void looper_init(void)
{
    int i;
    lp_memset(&LP, 0, sizeof LP);
    for (i = 0; i < LP_NTRK; i++) {
        LP.t[i].q_grid = QG_16;
        LP.t[i].q_str = 100;
        LP.t[i].q_on = i < 2;                        /* drums and percussion quantized by default */
        reset_track(i);
    }
    LP.close_q = CQ_BAR;
    LP.countin = 1;
    LP.stop_at = (int32_t)0x80000000;
    looper_set_tempo(1200);
}

static void start_transport(int countin)
{
    int i;
    LP.gtick = countin ? -LP_BAR : 0;
    LP.gfrac = 0;
    LP.xport = countin ? XP_COUNTIN : XP_PLAYING;
    LP.last_beat = floordiv(LP.gtick, LP_BEAT) - 1;
    LP.stop_at = (int32_t)0x80000000;
    for (i = 0; i < LP_NTRK; i++) {
        track_lp_t *t = &LP.t[i];
        t->anchor = 0;
        t->wraps = 0;
        t->pos = 0;
        t->cursor = 0;
        t->fresh_pass = 0;
        fresh_until[i] = 0;
        cursor_dirty[i] = 1;
    }
}

void looper_play(void)
{
    if (LP.xport == XP_STOPPED)
        start_transport(0);
}

void looper_stop(int at_bar_end)
{
    int i;
    if (LP.xport == XP_STOPPED)
        return;
    if (at_bar_end && LP.xport == XP_PLAYING) {
        LP.stop_at = (floordiv(LP.gtick, LP_BAR) + 1) * LP_BAR;
        return;
    }
    for (i = 0; i < LP_NTRK; i++) {
        track_lp_t *t = &LP.t[i];
        if (t->state == TS_ARMED || t->state == TS_REC) {
            reset_track(i);                          /* an unfinished first take is dropped */
        } else {
            close_held(i);
            t->od = 0;
        }
        out_all_off(i);
    }
    LP.xport = XP_STOPPED;
    LP.gtick = 0;
    LP.stop_at = (int32_t)0x80000000;
}

/* end whatever the track is recording: an armed take is cancelled, a first take closes on the next boundary
 * (as its record button would), an overdub stops now */
void looper_end_recording(int i)
{
    track_lp_t *t = &LP.t[i];
    if (t->state == TS_ARMED) {
        reset_track(i);
    } else if (t->state == TS_REC) {
        if (t->close_at == OPEN)
            looper_rec_button(i);
    } else if (t->state == TS_PLAY && t->od) {
        t->od = 0;
        fresh_until[i] = (uint8_t)(t->wraps + 2);
    }
}

/* one keyboard, one take: starting a recording on a track ends the others' */
static void end_others(int i)
{
    int j;
    for (j = 0; j < LP_NTRK; j++)
        if (j != i)
            looper_end_recording(j);
}

void looper_rec_button(int i)
{
    track_lp_t *t = &LP.t[i];
    int32_t g = LP.gtick, q = quantum();
    int starting = t->state == TS_EMPTY || (t->state == TS_PLAY && !t->od) || !looper_has_loop(t);
    if (starting && t->state != TS_REC && t->state != TS_ARMED)
        end_others(i);
    if (!looper_has_loop(t) && t->state == TS_PLAY)
        reset_track(i);                              /* everything undone: a new first take */
    if (LP.xport == XP_STOPPED) {
        if (t->state == TS_EMPTY) {
            reset_track(i);
            begin_pass(i);
            t->state = TS_ARMED;
            t->rec_start = 0;
        } else {
            begin_pass(i);
            t->od = 1;
        }
        LP.met_on = 1;
        start_transport(LP.countin);
        return;
    }
    switch (t->state) {
    case TS_EMPTY: {
        int32_t prev = floordiv(g, q) * q, next = prev + q;
        if (g < 0)
            prev = next = 0;                         /* during the count-in: at the downbeat */
        reset_track(i);
        begin_pass(i);
        t->rec_start = (g >= 0 && g - prev <= LATE_GRACE) ? prev : (g == prev ? prev : next);
        t->state = t->rec_start <= g ? TS_REC : TS_ARMED;
        LP.met_on = 1;
        break;
    }
    case TS_ARMED:
        reset_track(i);                              /* cancel */
        break;
    case TS_REC: {
        int32_t prev = floordiv(g, q) * q;
        int32_t at = (g - prev <= LATE_GRACE && prev > t->rec_start) ? prev : prev + q;
        if (at <= t->rec_start)
            at = t->rec_start + q;
        if (at - t->rec_start > LP_MAXLEN)
            at = t->rec_start + LP_MAXLEN;
        t->close_at = at;
        break;
    }
    case TS_PLAY:
        if (!t->od) {
            begin_pass(i);
            t->od = 1;
            LP.met_on = 1;
        } else {
            t->od = 0;
            fresh_until[i] = (uint8_t)(t->wraps + 2);
        }
        break;
    default:
        break;
    }
}

void looper_undo(int i)
{
    track_lp_t *t = &LP.t[i];
    if (t->state == TS_ARMED || t->state == TS_REC) {
        reset_track(i);
        out_all_off(i);
        return;
    }
    if (t->od) {
        t->od = 0;
        fresh_until[i] = (uint8_t)(t->wraps + 2);
    }
    if (t->cur_pass > 0) {
        t->cur_pass--;
        lp_memset(t->held, 0, sizeof t->held);
        out_all_off(i);
    }
}

void looper_redo(int i)
{
    track_lp_t *t = &LP.t[i];
    if (t->state == TS_PLAY && !t->od && t->cur_pass < t->max_pass)
        t->cur_pass++;
}

void looper_clear(int i)
{
    reset_track(i);
    out_all_off(i);
}

void looper_mute(int i, int on)
{
    LP.t[i].muted = (uint8_t)(on != 0);
    if (on)
        out_all_off(i);
}

void looper_set_swing(int i, int swing)
{
    track_lp_t *t = &LP.t[i];
    t->swing = (uint8_t)lp_clamp(swing, 0, 127);
    if (t->state == TS_PLAY && t->len) {
        rebuild(t);
        cursor_dirty[i] = 1;
    }
}

void looper_set_quant(int i, int on, int grid, int strength)
{
    track_lp_t *t = &LP.t[i];
    t->q_on = (uint8_t)(on != 0);
    t->q_grid = (uint8_t)lp_clamp(grid, 0, QG_COUNT - 1);
    t->q_str = (uint8_t)lp_clamp(strength, 0, 100);
    if (t->state == TS_PLAY && t->len) {
        rebuild(t);
        cursor_dirty[i] = 1;
        out_all_off(i);
    }
}

/* ---------------------------------------------------------------- block --- */
void looper_block(void)
{
    int32_t g0, g1, b;
    int i;
    if (LP.xport == XP_STOPPED)
        return;
    g0 = LP.gtick;
    LP.gfrac += tick_inc;
    LP.gtick += (int32_t)(LP.gfrac >> 16);
    LP.gfrac &= 0xFFFFu;
    g1 = LP.gtick;
    if (LP.xport == XP_COUNTIN && g1 >= 0)
        LP.xport = XP_PLAYING;
    /* the metronome: every beat crossed (the count-in always) */
    b = floordiv(g1, LP_BEAT);
    if (b != LP.last_beat && g1 > g0) {
        int32_t at = b * LP_BEAT;
        if (at > g0 && at <= g1) {
            if (LP.met_on || at < 0)
                out_click(modp(b, 4) == 0);
        }
        LP.last_beat = b;
    }
    if (LP.stop_at != (int32_t)0x80000000 && g1 >= LP.stop_at) {
        looper_stop(0);
        return;
    }
    for (i = 0; i < LP_NTRK; i++) {
        track_lp_t *t = &LP.t[i];
        switch (t->state) {
        case TS_ARMED:
            if (g1 >= t->rec_start)
                t->state = TS_REC;
            break;
        case TS_REC:
            if (t->close_at == OPEN && g1 - t->rec_start >= LP_MAXLEN)
                t->close_at = t->rec_start + LP_MAXLEN;       /* 8 bars: it closes by itself */
            if (t->close_at != OPEN && g1 >= t->close_at) {
                finalize(i);
                play_track(i, t->anchor, g1);
            }
            break;
        case TS_PLAY:
            play_track(i, g0, g1);
            break;
        default:
            break;
        }
    }
}

/* -------------------------------------------------------------- queries --- */
int looper_bar_beat(int *bar, int *beat)
{
    int32_t g = LP.gtick;
    if (LP.xport == XP_STOPPED)
        return 0;
    *bar = (int)floordiv(g, LP_BAR) + 1;
    *beat = (int)(modp(g, LP_BAR) / LP_BEAT) + 1;
    return 1;
}

int looper_track_bars(const track_lp_t *t)
{
    return (t->len + LP_BAR - 1) / LP_BAR;
}

int looper_visible_count(const track_lp_t *t)
{
    int n = 0;
    uint16_t k;
    for (k = 0; k < t->nev; k++)
        n += vis(t, &t->ev[k]);
    return n;
}
