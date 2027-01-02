/* SPDX-License-Identifier: GPL-3.0-only */
/* Ready-made beats (28 Dec, Marius; the STEPS page, knob 6): written for Loupe. Each is two bars of 1/16 steps, a line a sound
 * (its slot in the kits, or in PERC): X an accent, x a hit, + and o softer, - soft, a comma barely touched, . nothing.
 * bpm: where it feels right.
 * Part of looper.c (steps.inc). A beat is for one time signature: the knob offers the ones for the song's */
enum { BK = 0, BS, BC, BH, BO, BL, BM, BT_, BR, BB, BV, BA, BX, BK2, BS2, BF };      /* the kits' roles */
enum { PCL = 0, PCH, PBL, PBH, PTL, PTH, PCB, PCV, PWB, PSH, PTB, PTR, PSP, PAL, PAH, PCP };   /* PERC's sounds */
#define BEAT_LINES 7
typedef struct {
    const char *name;
    uint8_t bpm, hand, num, den;     /* hand: for PERC */
    struct { uint8_t slot; const char *p; } l[BEAT_LINES];
} beat_t;

static const beat_t BEATS[] = {
    /* ---- 4/4, the drum kits */
    {"ROCK", 120, 0, 4, 4, {
        {BK, "X.......X.x....." "X.....x.X......."},
        {BS, "....X.......X..." "....X.......X..."},
        {BH, "X.o.+.-.x.o.+.-." "X.o.+.-.x.o.+..."},
        {BO, "................" "..............x."}}},
    {"POP", 112, 0, 4, 4, {
        {BK, "X.....x.X......." "X.....x.X.x....."},
        {BS, "....X.......X..." "....X.......X..."},
        {BC, "....o.......o..." "....o.......o..."},
        {BH, "X.-.x.-.X.-.x.-." "X.-.x.-.X.-.x.o."},
        {BA, "--o---o---o---o-" "--o---o---o---o-"}}},
    {"BALLAD", 72, 0, 4, 4, {
        {BK, "X......xX......." "X......xX..x...."},
        {BS, "....X.......X..." "....X.......X..."},
        {BH, "x.-.+.o.x.-.+.o." "x.-.+.o.x.-.+..."},
        {BO, "................" "..............o."}}},
    {"FUNK", 104, 0, 4, 4, {
        {BK, "X..x......x..x.." "X..x...x..x....."},
        {BS, "....X..-.-..X..-" "....X..-.-..X.-."},
        {BH, "X.-.x.o.X.-.x.o." "X.-.x.o.X.-.x..."},
        {BO, "................" "..............x."}}},
    {"SOUL", 116, 0, 4, 4, {
        {BK, "X.....x.X.....x." "X.....x.X..x...."},
        {BS, "X...X...X...X..." "X...X...X...X.oo"},
        {BA, "x.o.x.o.x.o.x.o." "x.o.x.o.x.o.x.o."}}},
    {"BREAKBEAT", 132, 0, 4, 4, {
        {BK, "X.....x...X....." "X..x......X..x.."},
        {BS, "....X..-.-..X..." "....X..-.-....X."},
        {BH, "X.o.x.-.X.o.x.-." "X.-.x.o.X.-.x.o."},
        {BX, "x..............." "................"}}},
    {"DISCO", 118, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BS, "....X.......X..." "....X.......X.oo"},
        {BH, "+,-.+,-.+,-.+,-." "+,-.+,-.+,-.+,-."},
        {BO, "..x...x...x...x." "..x...x...x...x."}}},
    {"HOUSE", 124, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BC, "....X.......X..." "....X.......X..."},
        {BO, "..x...x...x...x." "..x...x...x...x."},
        {BH, "+..,o..-+..,o..-" "+..,o..-+..,o.,-"},
        {BR, "................" "...o......o....."}}},
    {"TECHNO", 132, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BO, "..x...x...x...x." "..x...x...x...x."},
        {BH, "o,.-o,.-o,.-o,.-" "o,.-o,.-o,.-o,.-"},
        {BC, "................" "............x..."},
        {BR, "...o..o....o..o." "...o..o....o...."}}},
    {"2-STEP", 132, 0, 4, 4, {
        {BK, "X.........x....." "X......x..x....."},
        {BS, "....X.......X..." "....X.......X..-"},
        {BH, "..X...+,..x...o." "..X..,+...x,..o."},
        {BR, ".......o........" ".....o.....o...."}}},
    {"DRUM + BASS", 172, 0, 4, 4, {
        {BK, "X.........X....." "X.........X..x.."},
        {BS, "....X.......X..." "....X..-.-..X..."},
        {BH, "X.-.x.-.+.o.x.-." "X.-.x.-.+.o.x.o."}}},
    {"HIP-HOP", 90, 0, 4, 4, {
        {BK, "X..x......X....." "X..x...x..X....."},
        {BS, "....X.......X..." "....X.......X..-"},
        {BH, "X.-.+.o.x.-.+.-." "X.-.+.o.x.-.+..."},
        {BO, "................" "..............o."}}},
    {"TRAP", 140, 0, 4, 4, {
        {BK, "X......x..x....." "X..x......x..x.."},
        {BC, "........X......." "........X......."},
        {BH, "X.o.+.o.X.,-x.o." "X.,-x.o.X.o.,-+X"},
        {BO, "................" "......x........."}}},
    {"80S POP", 118, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BS, "....X.......X..." "....X.......X..."},
        {BC, "....x.......x..." "....x.......x..."},
        {BH, "X,-,x,-,X,-,x,-," "X,-,x,-,X,-,...."},
        {BT_, "................" ".............x.."},
        {BM, "................" "..............x."},
        {BL, "................" "...............x"}}},
    {"METAL", 160, 0, 4, 4, {
        {BK, "X.X.X.X.X.X.X.X." "X.X.X.X.X.XXX.X."},
        {BS, "....X.......X..." "....X.......X..."},
        {BO, "X...+...x...+..." "X...+...x...+..."},
        {BX, "X..............." "................"}}},
    {"COUNTRY", 110, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BS, "--X---X---X---X-" "--X---X---X---Xo"},
        {BH, "....o.......o..." "....o.......o..."}}},
    {"REGGAE", 76, 0, 4, 4, {
        {BK, "....X.......X..." "....X.......X..."},
        {BR, "....X.......X..." "....X.....o.X..."},
        {BH, "X.-,x.-,X.-,x.-," "X.-,x.-,X.-,x..."},
        {BO, "................" "..............o."}}},
    {"REGGAETON", 95, 0, 4, 4, {
        {BK, "X...X...X...X..." "X...X...X...X..."},
        {BS, "...x..x....x..x." "...x..x....x..x."},
        {BH, "X.-.+.-.X.-.+.-." "X.-.+.-.X.-.+.o."}}},
    {"AFROBEAT", 110, 0, 4, 4, {
        {BK, "x.....x...x....." "x...x.....x.x..."},
        {BS, "....x..-..-.x..-" "-...x..-..-.x..."},
        {BH, "x.+,X.o-x.+,X.o-" "x.+,X.o-x.+,X.o."},
        {BO, "................" "..............x."}}},
    {"BOSSA NOVA", 130, 0, 4, 4, {
        {BR, "x.....x.....x..." "....x.....x....."},
        {BK, "x.....o.x.....o." "x.....o.x.....o."},
        {BH, "x.-.o.-.+.-.o.-." "x.-.o.-.+.-.o.-."}}},
    {"SAMBA", 100, 0, 4, 4, {
        {BK, "o..xX..xo..xX..x" "o..xX..xo..xX..x"},
        {BR, "x.x.xx.x.x.x.xx." "x.x.xx.x.x.x.x.x"},
        {BA, "x.-xx.-xx.-xx.-x" "x.-xx.-xx.-xx.-x"}}},
    {"SURF", 160, 0, 4, 4, {
        {BK, "X.......X......." "X.......X.x....."},
        {BS, "....X.X.....X..." "....X.X.....X..."},
        {BH, "X.o.x.o.X.o.x.o." "X.o.x.o.X.o.x.o."}}},
    /* ---- 4/4, PERC */
    {"SHAKER", 110, 1, 4, 4, {
        {PSH, "x,-,x,-,x,-,x,-," "x,-,x,-,x,-,x,-,"},
        {PTB, "....x.......x..." "....x.......x..."}}},
    {"TUMBAO", 100, 1, 4, 4, {
        {PCH, "-.-.X.-.-.-....." "-.-.X.-.-.-....."},
        {PCL, "............x.x." "......x.....x.x."},
        {PSH, "x.-.x.-.x.-.x.-." "x.-.x.-.x.-.x.-."}}},
    {"SON CLAVE", 180, 1, 4, 4, {
        {PCV, "x.....x.....x..." "....x...x......."},
        {PCB, "x...o...x...o..." "x...o...x...o..."},
        {PSH, "x.-.x.-.x.-.x.-." "x.-.x.-.x.-.x.-."}}},
    {"BONGOS", 108, 1, 4, 4, {
        {PBH, "X.o.x.o.X.o.x..." "X.o.x.oox.o.x..."},
        {PBL, "..............x." "..............xx"},
        {PSH, "o,-,o,-,o,-,o,-," "o,-,o,-,o,-,o,-,"}}},
    {"TAMBOURINE", 118, 1, 4, 4, {
        {PTB, "o.o.X.o.o.o.X.o." "o.o.X.o.o.o.X.oo"},
        {PCB, "x...x...x...x..." "x...x...x...x..."}}},
    {"SAMBA BELLS", 100, 1, 4, 4, {
        {PAH, "x.x....x.x......" "..x..x...x......"},
        {PAL, "....xx.....x.x.." "x......x....x.x."},
        {PSH, "x,,xx,,xx,,xx,,x" "x,,xx,,xx,,xx,,x"},
        {PTB, "....o.......o..." "....o.......o..."}}},
    {"CONGA + WOOD", 104, 1, 4, 4, {
        {PCL, "x.....x...x....." "x.....x...x..x.."},
        {PCH, "...o....x...x.o." "...o....x...x..."},
        {PWB, "..x..x....x..x.." "..x..x....x....."},
        {PSH, "o.-.o.-.o.-.o.-." "o.-.o.-.o.-.o.-."}}},
    /* ---- the other time signatures */
    {"WALTZ", 100, 0, 3, 4, {
        {BK, "X..........." "X.......o..."},
        {BS, "....o...o..." "....o...o..."},
        {BH, "x...X.-.+..." "x...X.-.+.-."}}},
    {"ROCK IN 3", 110, 0, 3, 4, {
        {BK, "X.....x....." "X.....x...x."},
        {BS, "....X...X..." "....X...X..."},
        {BH, "X.-.+.o.+.-." "X.-.+.o.+.-."}}},
    {"SHAKER IN 3", 100, 1, 3, 4, {
        {PSH, "x,-,x,-,x,-," "x,-,x,-,x,-,"},
        {PCL, "x..........." "x.........o."},
        {PCH, "....o...o..." "....o...o..."}}},
    {"SLOW 6/8", 90, 0, 6, 8, {
        {BK, "X..........." "X.......x.x."},
        {BS, "......X....." "......X....."},
        {BH, "X.-.o.x.-.o." "X.-.o.x.-.o."}}},
    {"6/8 ROLL", 160, 0, 6, 8, {
        {BK, "X...x......." "X...x.....x."},
        {BS, "......X....-" "......X..-.-"},
        {BH, "X.-.o.x.-.o." "X.-.o.x.-.o."}}},
    {"AFRO BELL", 150, 1, 6, 8, {
        {PAH, "x.x.xx.x.x.x" "x.x.xx.x.x.x"},
        {PCL, "x.....x....." "x.....x...x."},
        {PCH, "...o.o...o.o" "...o.o...o.."},
        {PSH, "x..-..x..-.." "x..-..x..-.."}}},
    {"SLOW BLUES", 90, 0, 12, 8, {
        {BK, "X...........X.........x." "X.........x.X..........."},
        {BS, "......X...........X....." "......X...........X...o."},
        {BH, "X.-.o.x.-.o.X.-.o.x.-.o." "X.-.o.x.-.o.X.-.o.x.-.o."}}},
    {"SHUFFLE", 180, 0, 12, 8, {
        {BK, "X...........X...x......." "X...x.......X...x......."},
        {BS, "......X...........X....." "......X...........X...o."},
        {BH, "X...-.+...o.X...-.+...o." "X...-.+...o.X...-.+...o."}}},
    {"12/8 CONGAS", 150, 1, 12, 8, {
        {PCH, "x.....o...x...x...o....." "x.....o...x...x...o...o."},
        {PCL, "....x.......x.......x.x." "....x.......x.......x.x."},
        {PSH, "x.-.-.x.-.-.x.-.-.x.-.-." "x.-.-.x.-.-.x.-.-.x.-.-."}}},
    {"FIVE", 120, 0, 5, 4, {
        {BK, "X.....x.....X......." "X.....x.....X...x..."},
        {BS, "....X...X.......X..." "....X...X.......X..."},
        {BH, "X.-.+.o.x.-.+.o.x.-." "X.-.+.o.x.-.+.o.x.-."}}},
    {"SHAKER IN 5", 120, 1, 5, 4, {
        {PSH, "x,-,x,-,x,-,x,-,x,-," "x,-,x,-,x,-,x,-,x,-,"},
        {PCL, "x...........x......." "x...........x.....o."},
        {PCH, "....o...o.......o..." "....o...o.......o..."}}},
    {"ROCK IN 7", 150, 0, 7, 8, {
        {BK, "X.......X....." "X.....x.X....."},
        {BS, "....X.......X." "....X.......X."},
        {BH, "X.-.x.-.X.-.o." "X.-.x.-.X.-.o."}}},
    {"DANCE IN 7", 140, 0, 7, 8, {
        {BK, "X...X...X..x.." "X...X...X....."},
        {BC, "....x.......x." "....x.......x."},
        {BO, "..x...x...x..." "..x...x...x..."},
        {BA, "x-o-x-o-x-o-o-" "x-o-x-o-x-o-o-"}}},
    {"SHAKER IN 7", 150, 1, 7, 8, {
        {PSH, "x,-,x,-,x,-,-," "x,-,x,-,x,-,-,"},
        {PCL, "x.......x....." "x.......x....."},
        {PCH, "....x.......o." "....x.....o.o."}}},
};
#define NBEATS ((int)(sizeof BEATS / sizeof BEATS[0]))

static int beat_vel(char c) { return c == 'X' ? 120 : c == 'x' ? 100 : c == '+' ? 85 : c == 'o' ? 70 : c == '-' ? 42 : c == ',' ? 28 : 0; }

static int beat_fits(int id, int i)              /* for this track's kit, in this time signature */
{
    const beat_t *b = &BEATS[id];
    return b->hand == out_is_hand(i) && b->num * LP_BEAT == LP_BAR && b->den * LP_BEAT == 4 * LP_PPQN;
}

static int beat_hits(const beat_t *b, int steps)
{
    int bs = 2 * LP_BAR / LP_STEP, s, k, at = 0, n = 0;
    for (s = 0; s < steps; s++, at = at + 1 < bs ? at + 1 : 0)
        for (k = 0; k < BEAT_LINES && b->l[k].p; k++)
            n += b->l[k].p[at] != '.';
    return n;
}

/* are the loop's notes this beat, not a hit changed */
static int beat_is(int id, int i)
{
    const track_lp_t *t = &LP.t[i];
    const beat_t *b = &BEATS[id];
    int bs = 2 * LP_BAR / LP_STEP, k, l, n = 0;
    for (k = 0; k < t->nev && k < LP_MAXEV; k++) {
        const lev_t *e = &t->ev[k];
        int s = e->tick / LP_STEP;
        if (e->kind != EV_NOTEON || !vis(t, e))
            continue;
        for (l = 0; l < BEAT_LINES && b->l[l].p && 36 + b->l[l].slot != e->d1; l++)
            ;
        if (l == BEAT_LINES || !b->l[l].p || s * LP_STEP != e->tick || beat_vel(b->l[l].p[s % bs]) != e->d2)
            return 0;
        n++;
    }
    return n && n == beat_hits(b, t->len / LP_STEP);
}

const char *looper_beat_name(int id) { return BEATS[lp_clamp(id, 0, NBEATS - 1)].name; }
int looper_beat_bpm(int id) { return BEATS[lp_clamp(id, 0, NBEATS - 1)].bpm; }

/* the beat the track's loop is, known by its notes (a hit changed: none), -1 none; nth: its number among those that
 * fit (the one put last first: a short loop can be two of them) */
int looper_beat_on(int i, int *nth)
{
    const track_lp_t *t = &LP.t[i];
    int k, id = -1, n = 0;
    if (!looper_has_loop(t) || !out_is_kit(i))
        return -1;
    for (k = -1; k < NBEATS && id < 0; k++) {
        int c = k < 0 ? LP_HAND.bt : k;
        if (beat_fits(c, i) && beat_is(c, i))
            id = c;
    }
    for (k = 0; k <= id && nth; k++)
        n += beat_fits(k, i);
    if (nth)
        *nth = n;
    return id;
}

static int beat_step(int i, int k, int dir)      /* the next one after k (dir 1) or the one before (-1), -1 when none fits */
{
    int c;
    if (k < 0)
        k = dir > 0 ? -1 : NBEATS;
    for (c = 0; c < NBEATS; c++) {
        k += dir > 0 ? 1 : -1;
        k = k < 0 ? NBEATS - 1 : k >= NBEATS ? 0 : k;
        if (beat_fits(k, i))
            return k;
    }
    return -1;
}

int looper_beat_next(int i, int dir) { return beat_step(i, looper_beat_on(i, 0), dir); }

/* notes on the loop that are no beat put here: asked before a beat takes their place */
int looper_beat_own(int i)
{
    const track_lp_t *t = &LP.t[i];
    int k;
    for (k = 0; k < t->nev && looper_has_loop(t); k++)
        if (t->ev[k].kind == EV_NOTEON && vis(t, &t->ev[k]))
            return looper_beat_on(i, 0) < 0;
    return 0;
}

/* beat id fills the track's loop, its notes gone (its knob moves stay); an empty track: a loop of two bars, or more.
 * 0: no room for it (the notes there before the first beat tried are kept for undo, always) */
static int st_beat(int i, int id)
{
    track_lp_t *t = &LP.t[i];
    const beat_t *b;
    uint8_t bars = st_bars;
    int bs = 2 * LP_BAR / LP_STEP, steps, k, r, w, m, n, s, at;
    if (id < 0 || id >= NBEATS || !out_is_kit(i) || !beat_fits(id, i))
        return 1;
    b = &BEATS[id];
    if (!looper_has_loop(t) && st_bars < 2)
        st_bars = 2;
    steps = looper_has_loop(t) ? t->len / LP_STEP : lp_clamp(st_bars * LP_BAR, 0, LP_MAXLEN) / LP_STEP;
    m = 2 * beat_hits(b, steps);
    for (k = 0;; k++) {                              /* room for it (the beat it takes the place of goes) */
        int on = st_goes_on(i, ST_BEAT);
        for (r = n = 0; r < t->nev; r++)
            n += !on || t->ev[r].born != t->cur_pass;
        if (n + m <= LP.sc[i].top)
            break;
        if (k == (on ? 1 : 2)) {
            st_bars = bars;
            return 0;
        }
        st_tidy(i, k);
    }
    k = st_begin(i, ST_BEAT, 1);
    st_bars = bars;
    if (!k || t->len / LP_STEP != steps)
        return 1;
    for (r = 0; r < t->nev; r++) {                   /* the notes there are */
        lev_t *e = &t->ev[r];
        if ((e->kind != EV_NOTEON && e->kind != EV_NOTEOFF) || !vis(t, e))
            continue;
        e->dead = t->cur_pass;
        if (e->kind == EV_NOTEON && pmap[i][e->d1 & 127]) {
            lev_t o = {0, 0, EV_NOTEOFF, 0, 0, 0, 0, 0};
            o.d1 = e->d1;
            fire(i, &o);
        }
    }
    for (r = n = 0; r < t->nev; r++)
        if (!(t->ev[r].dead && t->ev[r].dead == t->ev[r].born))
            t->ev[n++] = t->ev[r];
    for (r = n; r-- > 0;)                            /* in between the ones kept (for undo), in time's order at once: */
        t->ev[r + m] = t->ev[r];                     /* (sorting hundreds in one block would take too long) */
    r = m;
    w = 0;
    for (s = at = 0; s < steps; s++, at = at + 1 < bs ? at + 1 : 0) {
        int off;
        for (off = 0; off < 2; off++) {
            int tk = s * LP_STEP + (off ? LP_STEP - 1 : 0);
            while (r < n + m && t->ev[r].tick <= tk)
                t->ev[w++] = t->ev[r++];
            for (k = 0; k < BEAT_LINES && b->l[k].p; k++) {
                lev_t e = {0, 0, 0, 0, 0, 0, 0, 0};
                int v = beat_vel(b->l[k].p[at]);
                if (!v)
                    continue;
                e.tick = e.etick = (uint16_t)tk;
                e.kind = off ? EV_NOTEOFF : EV_NOTEON;
                e.d1 = (uint8_t)(36 + b->l[k].slot);
                e.d2 = (uint8_t)(off ? 0 : v);
                e.born = t->cur_pass;
                t->ev[w++] = e;
            }
        }
    }
    while (r < n + m)
        t->ev[w++] = t->ev[r++];
    t->nev = (uint16_t)w;
    LP_HAND.n = 0;
    LP_HAND.bt = (uint8_t)id;
    rebuild(t);
    cursor_dirty[i] = 1;
    LP_HAND.seq++;
    return 1;
}
