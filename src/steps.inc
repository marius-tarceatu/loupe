/* SPDX-License-Identifier: GPL-3.0-only */
/* The step editor (26 Dec; PG_STEPS): the loop's notes put, taken away and changed by hand. Part of looper.c.
 * A step is a 1/16. A note is on the step nearest to where it plays (quantized and swung). Every edit is an undoable pass:
 * the notes it changes die in it and their changed copies are born in it; the same knob turned on within a second
 * goes on in its pass. LP_HAND: the notes in hand (one picked, or a step's), by their tick and note. */
#define ST_LONG 1378u            /* blocks: a second */

lp_hand_t LP_HAND;
static uint8_t st_arm, st_first, st_bars = 1;
static uint16_t st_from;              /* where picking starts with none in hand: the step the screen shows first */
static struct { uint8_t n, trk, note[LP_HAND_MAX]; } st_snd;   /* what a preview plays */

typedef struct { uint16_t tick, len; uint8_t note, vel; } snote_t;

int looper_step_of(const track_lp_t *t, int32_t etick)
{
    int n = t->len / LP_STEP;
    return n > 0 ? (int)((etick + LP_STEP / 2) / LP_STEP) % n : 0;
}

/* does a note put on step s play there (a coarse quantize would move it away) */
int looper_step_free(int i, int s)
{
    const track_lp_t *t = &LP.t[i];
    int32_t len = t->len ? t->len : LP_MAXTICKS, p = s * LP_STEP + qdelta(t, s * LP_STEP);
    return modp(p + LP_STEP / 2, len) / LP_STEP == s;
}

/* room for more: what no undo step can bring back goes (all: the loop's notes made one pass, its undo steps gone) */
static void st_tidy(int i, int all)
{
    track_lp_t *t = &LP.t[i];
    uint16_t r, w = 0;
    int low = t->cur_pass, k;                        /* the lowest pass undo can go back to */
    purge(i);
    for (k = 0; k < hn && !all; k++)
        if (hist[k].trk == i && hist[k].pass <= low)
            low = hist[k].pass - 1;
    for (r = 0; r < t->nev; r++) {
        lev_t e = t->ev[r];
        if (e.dead && e.dead <= low)
            continue;
        if (all)
            e.born = 1;
        t->ev[w++] = e;
    }
    t->nev = w;
    cursor_dirty[i] = 1;
    if (!all)
        return;
    t->cur_pass = t->max_pass = t->rec_pass = 1;
    t->nlenh = 0;
    t->sess_pass = 2;
    lp_memset(hpass[i], 1, sizeof hpass[i]);
    hist_drop_track(i);
}

/* is the last edit on this track, of this kind, still the last thing done (a step played into, a beat: however long
 * ago; a knob: within a second) */
static int st_goes_on(int i, int what)
{
    const track_lp_t *t = &LP.t[i];
    return LP_HAND.trk == i && LP_HAND.what == what && t->cur_pass == LP_HAND.pass && t->max_pass == t->cur_pass
           && hn && hist[hn - 1].trk == i && hist[hn - 1].pass == t->cur_pass
           && (what == ST_PUT || what == ST_BEAT || LP.blocks - LP_HAND.at < ST_LONG);
}

/* an edit begins: a pass of its own, or (cont) on in the last one */
static int st_begin(int i, int what, int cont)
{
    track_lp_t *t = &LP.t[i];
    int k;
    if (t->state == TS_ARMED || t->state == TS_REC)
        return 0;
    if (!looper_has_loop(t)) {                       /* a new loop, in step with the song from its start */
        int32_t len = st_bars * LP_BAR;
        if (LP.sc[i].next >= 0)
            switch_now(i);
        if (looper_has_loop(t))
            return 0;
        len = len > LP_MAXLEN ? LP_MAXLEN : len;
        reset_track(i);
        t->len = (uint16_t)len;
        t->state = TS_PLAY;
        t->wraps = 1;
        k = lead_track(i);                           /* (in phase with the longest loop playing) */
        t->anchor = k >= 0 && LP.xport != XP_STOPPED ? LP.t[k].anchor : 0;
        if (LP.xport == XP_PLAYING)
            t->anchor += floordiv(LP.gtick - t->anchor, len) * len;
        cont = 0;
    }
    t->od = 0;
    t->pend = 0;
    if (cont && st_goes_on(i, what)) {
        LP_HAND.at = LP.blocks;
        return what == ST_BEAT || t->nev + 2 * LP_HAND_MAX <= LP.sc[i].top;
    }
    for (k = 0; k < 2 && t->nev + 4 * LP_HAND_MAX > LP.sc[i].top; k++)
        st_tidy(i, k);
    LP_HAND.full = t->nev + 2 * LP_HAND_MAX > LP.sc[i].top;
    if (LP_HAND.full)
        return 0;
    begin_pass(i, 0);
    t->fresh_pass = 0;
    LP_HAND.trk = (uint8_t)i;
    LP_HAND.what = (uint8_t)what;
    LP_HAND.pass = t->cur_pass;
    LP_HAND.at = LP.blocks;
    return 1;
}

/* a note-on's note-off (its pass's, the next one round the loop), -1 none */
static int st_off_of(const track_lp_t *t, int k)
{
    int c, j = k;
    for (c = 1; c < t->nev; c++) {
        const lev_t *o;
        j = j + 1 < t->nev ? j + 1 : 0;
        o = &t->ev[j];
        if (o->kind == EV_NOTEOFF && o->d1 == t->ev[k].d1 && o->born == t->ev[k].born && vis(t, o))
            return j;
    }
    return -1;
}

/* a note (its note-on: event k) out of the loop, in this pass; what it was. It stops if it sounds */
static snote_t st_take(int i, int k)
{
    track_lp_t *t = &LP.t[i];
    int f = st_off_of(t, k);
    snote_t s;
    s.tick = t->ev[k].tick;
    s.note = t->ev[k].d1;
    s.vel = t->ev[k].d2;
    s.len = LP_STEP - 1;
    t->ev[k].dead = t->cur_pass;
    if (f >= 0) {
        s.len = (uint16_t)modp((int32_t)t->ev[f].tick - s.tick, t->len);
        t->ev[f].dead = t->cur_pass;
    }
    if (pmap[i][s.note & 127]) {
        lev_t o = {0, 0, EV_NOTEOFF, 0, 0, 0, 0, 0};
        o.d1 = s.note;
        fire(i, &o);
    }
    return s;
}

static void st_put(int i, const snote_t *s)
{
    track_lp_t *t = &LP.t[i];
    int32_t len = lp_clamp(s->len, 1, t->len - 1);
    add_event(t, s->tick, EV_NOTEON, s->note, s->vel);
    add_event(t, (uint16_t)modp(s->tick + len, t->len), EV_NOTEOFF, s->note, 0);
    if (LP_HAND.n < LP_HAND_MAX) {
        LP_HAND.tick[LP_HAND.n] = s->tick;
        LP_HAND.note[LP_HAND.n++] = s->note;
    }
}

static void st_done(int i)
{
    track_lp_t *t = &LP.t[i];
    uint16_t r, w = 0;
    for (r = 0; r < t->nev; r++)                     /* (born and gone in the same pass: never there) */
        if (!(t->ev[r].dead && t->ev[r].dead == t->ev[r].born))
            t->ev[w++] = t->ev[r];
    t->nev = w;
    rebuild(t);
    cursor_dirty[i] = 1;
    LP_HAND.seq++;
}

/* the visible note-on of a note in hand, -1 gone (undone, recorded over) */
int looper_hand_ev(int h)
{
    const track_lp_t *t = &LP.t[LP_HAND.trk & 7];
    int k;
    for (k = 0; k < t->nev; k++) {
        const lev_t *e = &t->ev[k];
        if (e->kind == EV_NOTEON && e->tick == LP_HAND.tick[h] && e->d1 == LP_HAND.note[h] && vis(t, e))
            return k;
    }
    return -1;
}

static void st_hold(const lev_t *e)
{
    if (LP_HAND.n < LP_HAND_MAX) {
        LP_HAND.tick[LP_HAND.n] = e->tick;
        LP_HAND.note[LP_HAND.n++] = e->d1;
    }
}

static int st_same(int i, const lev_t *e, int note)   /* (a kit: its 16 sounds, whatever note number plays them) */
{
    return out_is_kit(i) ? ((e->d1 - note) & 15) == 0 : e->d1 == note;
}

/* the notes on step s in hand */
static void st_hold_step(int i, int s)
{
    const track_lp_t *t = &LP.t[i];
    int k;
    LP_HAND.trk = (uint8_t)i;
    LP_HAND.n = 0;
    LP_HAND.what = ST_COUNT;
    for (k = 0; k < t->nev && t->len; k++)
        if (t->ev[k].kind == EV_NOTEON && vis(t, &t->ev[k]) && looper_step_of(t, t->ev[k].etick) == s)
            st_hold(&t->ev[k]);
    LP_HAND.seq++;
}

/* the next note, or the one before, in the order they play (and up in pitch), in hand alone; a kit: of one sound */
static void st_pick(int i, int dir, int note)
{
    const track_lp_t *t = &LP.t[i];
    int k, h = LP_HAND.trk == i && LP_HAND.n ? looper_hand_ev(0) : -1, best = -1, wrap = -1;
    int32_t at = h >= 0 ? t->ev[h].etick * 128 + t->ev[h].d1 : ((int32_t)st_from * LP_STEP - LP_STEP / 2) * 128 - (dir > 0);
    int32_t bv = 0, wv = 0;
    for (k = 0; k < t->nev; k++) {
        const lev_t *e = &t->ev[k];
        int32_t v = e->etick * 128 + e->d1;
        if (e->kind != EV_NOTEON || !vis(t, e) || (note < 128 && !st_same(i, e, note)))
            continue;
        if ((dir > 0 ? v > at : v < at) && (best < 0 || (dir > 0 ? v < bv : v > bv)))
            best = k, bv = v;
        if (wrap < 0 || (dir > 0 ? v < wv : v > wv))
            wrap = k, wv = v;
    }
    if (best < 0)
        best = wrap;
    LP_HAND.trk = (uint8_t)i;
    LP_HAND.n = 0;
    LP_HAND.what = ST_COUNT;
    if (best >= 0)
        st_hold(&t->ev[best]);
    LP_HAND.seq++;
}

/* the notes in hand changed: ST_PITCH, ST_MOVE (a step at a time, over the places that are taken), ST_LEN (half steps)
 * or ST_VEL, by d */
static void st_change(int i, int what, int d)
{
    track_lp_t *t = &LP.t[i];
    snote_t s[LP_HAND_MAX];
    uint8_t occ[LP_HAND_MAX][32], at[LP_HAND_MAX];   /* what is taken: steps (moving), pitches (on the note's step) */
    int n = 0, h, k, by, bad = 1, dir = d > 0 ? 1 : -1, all = t->len / LP_STEP;
    if (LP_HAND.trk != i || !LP_HAND.n || !d || all < 1 || (what == ST_PITCH && out_is_kit(i)))
        return;
    for (h = 0; h < LP_HAND.n; h++)
        bad &= looper_hand_ev(h) < 0;
    if (bad || !st_begin(i, what, 1))
        return;
    for (h = 0; h < LP_HAND.n; h++)
        if ((k = looper_hand_ev(h)) >= 0) {
            at[n] = (uint8_t)looper_step_of(t, t->ev[k].etick);
            s[n++] = st_take(i, k);
        }
    if (what == ST_PITCH || what == ST_MOVE) {
        lp_memset(occ, 0, sizeof occ);
        for (k = 0; k < t->nev; k++) {
            const lev_t *e = &t->ev[k];
            int st;
            if (e->kind != EV_NOTEON || !vis(t, e))
                continue;
            st = looper_step_of(t, e->etick) & 255;
            for (h = 0; h < n; h++) {
                if (what == ST_MOVE && st_same(i, e, s[h].note))
                    set_bit(occ[h], st, 1);
                else if (what == ST_PITCH && st == at[h])
                    set_bit(occ[h], e->d1 & 127, 1);
            }
        }
        for (by = dir, bad = 1; by > -256 && by < 256 && bad; by += dir) {
            bad = 0;
            for (h = 0; h < n && bad < 2; h++) {
                int to = what == ST_PITCH ? s[h].note + by : (int)modp(at[h] + by, all);
                if (what == ST_PITCH && (to < 0 || to > 127))
                    bad = 2;                         /* (no more pitches that way) */
                else
                    bad |= get_bit(occ[h], to) || (what == ST_MOVE && !looper_step_free(i, to));
            }
            if (bad)
                continue;
            for (h = 0; h < n; h++) {
                if (what == ST_PITCH)
                    s[h].note = (uint8_t)(s[h].note + by);
                else                                 /* (whole steps: as early or late as it was played) */
                    s[h].tick = (uint16_t)modp((int32_t)s[h].tick + by * LP_STEP, t->len);
            }
            break;
        }
    }
    LP_HAND.n = 0;
    for (h = 0; h < n; h++) {
        if (what == ST_LEN)
            s[h].len = (uint16_t)(lp_clamp((s[h].len + 1 + LP_STEP / 4) / (LP_STEP / 2) + d, 1, t->len / (LP_STEP / 2))
                                  * (LP_STEP / 2) - 1);
        else if (what == ST_VEL)
            s[h].vel = (uint8_t)lp_clamp(s[h].vel + d, 1, 127);
        st_put(i, &s[h]);
    }
    st_done(i);
}

/* the notes on step s taken away (note: that one alone, -1 all); how many */
static int st_wipe(int i, int s, int note)
{
    track_lp_t *t = &LP.t[i];
    int k, n = 0;
    for (k = 0; k < t->nev; k++)
        if (t->ev[k].kind == EV_NOTEON && vis(t, &t->ev[k]) && looper_step_of(t, t->ev[k].etick) == s
            && (note < 0 || st_same(i, &t->ev[k], note))) {
            st_take(i, k);
            n++;
        }
    return n;
}

static int st_has(int i, int s, int note)
{
    const track_lp_t *t = &LP.t[i];
    int k;
    for (k = 0; k < t->nev; k++)
        if (t->ev[k].kind == EV_NOTEON && vis(t, &t->ev[k]) && looper_step_of(t, t->ev[k].etick) == s
            && (note < 0 || st_same(i, &t->ev[k], note)))
            return 1;
    return 0;
}

#include "beats.inc"

void looper_step(int i, int what, int b, int c)
{
    track_lp_t *t = &LP.t[i];
    snote_t s;
    int k;
    switch (what) {
    case ST_BARS: st_bars = (uint8_t)lp_clamp(b, 1, LP_MAXBARS); break;
    case ST_FROM:                                    /* nothing in hand: picking starts at step b */
        st_from = (uint8_t)b;
        LP_HAND.trk = (uint8_t)i;
        LP_HAND.n = 0;
        LP_HAND.what = ST_COUNT;
        break;
    case ST_PICK: st_pick(i, b - 128, c); break;
    case ST_ARM:                                     /* step b: what is on it in hand, the next notes played go there */
        st_arm = (uint8_t)b;
        st_first = 1;
        st_hold_step(i, b);
        break;
    case ST_TAP:                                     /* note c on step b: put, or taken away */
        s.tick = (uint16_t)(b * LP_STEP);
        s.note = (uint8_t)c;
        s.vel = 100;
        s.len = LP_STEP - 1;
        k = looper_has_loop(t) && st_has(i, b, c);
        if (!st_begin(i, what, 0))
            break;
        LP_HAND.n = 0;
        if (k)
            st_wipe(i, b, c);
        else
            st_put(i, &s);
        st_done(i);
        break;
    case ST_PUT:                                     /* note b, velocity c played into the armed step */
        s.tick = (uint16_t)(st_arm * LP_STEP);
        s.note = (uint8_t)lp_clamp(b - t->transpose, 0, 127);
        s.vel = (uint8_t)lp_clamp(c, 1, 127);
        s.len = LP_STEP - 1;
        if (!st_begin(i, what, !st_first))
            break;
        if (st_first) {
            LP_HAND.n = 0;
            st_wipe(i, st_arm, -1);
        }
        st_first = 0;
        if (!st_has(i, st_arm, s.note))
            st_put(i, &s);
        st_done(i);
        break;
    case ST_WIPE:
        if (looper_has_loop(t) && st_has(i, b, -1) && st_begin(i, what, 0)) {
            LP_HAND.n = 0;
            st_wipe(i, b, -1);
            st_done(i);
        }
        break;
    case ST_PREVIEW:                                 /* the notes in hand heard while the loops are stopped: b on, off */
        for (k = 0; k < st_snd.n; k++)
            out_note(st_snd.trk, st_snd.note[k], 0, 0);
        st_snd.n = 0;
        st_snd.trk = (uint8_t)i;
        for (k = 0; b && LP_HAND.trk == i && k < LP_HAND.n; k++) {
            int e = looper_hand_ev(k), n;
            if (e < 0)
                continue;
            n = lp_clamp(t->ev[e].d1 + t->transpose, 0, 127);
            st_snd.note[st_snd.n++] = (uint8_t)n;
            out_note(i, n, t->ev[e].d2, 1);
        }
        break;
    case ST_BEAT:                                    /* beat c - 1; c 0: the next one there is room for, or the one before (b) */
        if (c) {
            LP_HAND.full = (uint8_t)!st_beat(i, c - 1);
            break;
        }
        c = looper_beat_on(i, 0);
        for (k = 0; k < NBEATS; k++)
            if (st_beat(i, c = beat_step(i, c, b - 128)))
                break;
        LP_HAND.full = k == NBEATS;
        break;
    default:
        st_change(i, what, b - 128);
        break;
    }
}

/* the steps from `from` on with a note (bits; at most 16); a kit: of this sound (note 128: any) */
uint32_t looper_step_mask(int i, int from, int note)
{
    const track_lp_t *t = &LP.t[i];
    int k, s, nev = t->nev;
    uint32_t m = 0;
    if (!looper_has_loop(t) || t->state != TS_PLAY)
        return 0;
    for (k = 0; k < nev && k < LP_MAXEV; k++) {
        const lev_t *e = &t->ev[k];
        if (e->kind != EV_NOTEON || !vis(t, e) || (note < 128 && !st_same(i, e, note)))
            continue;
        s = looper_step_of(t, e->etick) - from;
        if (s >= 0 && s < 16)
            m |= 1u << s;
    }
    return m;
}
