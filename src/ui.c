/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the screen (240 x 240). Drawn as a whole scene per band (gfx.c clips). Reads the app, the looper and the
 * synth; changes nothing. Layout: the spec's "Screen and UI" section and its mockups. */
#include "app.h"
#include "looper.h"
#include "synth.h"
#include "arp.h"
#include "gfx.h"
#include "font_data.h"

#define C_BG RGB(16, 16, 18)
#define C_INK RGB(236, 236, 236)
#define C_SOFT RGB(170, 170, 170)
#define C_DIM RGB(85, 85, 85)
#define C_MUTED RGB(120, 120, 120)
#define C_ACC ui_acc             /* the theme's accent (Global -> THEME) */
#define C_ACC_INK ui_acc_ink     /* text on it */
#define C_ACC_DIM ui_acc_dim     /* the header's unlit beat dots */
static uint16_t ui_acc, ui_acc_ink, ui_acc_dim;
#define C_SEL RGB(35, 35, 39)
#define C_LANE RGB(42, 42, 46)
#define C_FOOT RGB(27, 27, 30)
#define C_LINE RGB(42, 42, 44)
#define C_REC RGB(226, 75, 74)
#define C_REC_SOFT RGB(240, 149, 149)
#define C_OD RGB(240, 128, 60)

#define HDR_H 20
#define FOOT_Y 220
#define ROW_Y0 22
#define ROW_H 24

static uint16_t rgb565(uint32_t c) { return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255); }

static int blink(uint32_t period) { return (APP.now / (period / 2u)) & 1u; }

static void scat(char *d, const char *s)
{
    while (*d)
        d++;
    while ((*d++ = *s++))
        ;
}

/* ---------------------------------------------------------------- header --- */
static void header_bar(const char *left, const char *right)
{
    gfx_fill(0, 0, SCR_W, HDR_H, C_ACC);
    gfx_text(8, 0, &FONT_M, left, C_ACC_INK);
    gfx_text_r(232, 0, &FONT_M, right, C_ACC_INK);
}

static void main_header(void)
{
    char b[24];
    int bar, beat, playing = looper_bar_beat(&bar, &beat), x, i;
    gfx_fill(0, 0, SCR_W, HDR_H, C_ACC);
    if (LP.xport == XP_PLAYING)
        gfx_tri_right(7, 4, 12, C_ACC_INK);
    else if (LP.xport == XP_COUNTIN)
        gfx_disc(12, 10, 5, blink(250) ? C_REC : C_ACC_INK);
    else
        gfx_fill(7, 5, 10, 10, C_ACC_INK);
    fmt_int(b, LP.bpm10 / 10);
    if (LP.bpm10 % 10) {
        char d[4] = {'.', (char)('0' + LP.bpm10 % 10), 0, 0};
        scat(b, d);
    }
    if (looper_following()) {                     /* the tempo comes from a clock: which, and whether it ticks */
        int ticking = LP.clk_at && LP.blocks - LP.clk_at < 700u;
        scat(b, LP.clock_src == CLK_USB ? " USB" : " TRS");
        if (!ticking && blink(500))
            b[0] = 0;
    } else {
        scat(b, " BPM");
    }
    gfx_text(23, 0, &FONT_M, b, C_ACC_INK);
    for (i = 0; i < 4; i++) {                     /* the beat dots */
        int cx = 101 + i * 12;
        if (playing && LP.xport == XP_PLAYING && beat == i + 1)
            gfx_disc(cx, 10, 4, C_ACC_INK);
        else if (playing && LP.xport == XP_COUNTIN && beat == i + 1)
            gfx_disc(cx, 10, 4, C_REC);
        else
            gfx_ring(cx, 10, 4, 1, C_ACC_DIM);
    }
    x = 236;
    if (playing && LP.xport == XP_PLAYING) {
        fmt_int(b, bar);
        {
            char t[16] = "BAR ";
            scat(t, b);
            gfx_text_r(x, 0, &FONT_M, t, C_ACC_INK);
            x -= gfx_text_w(&FONT_M, t) + 6;
        }
    } else if (LP.xport == XP_COUNTIN) {
        gfx_text_r(x, 0, &FONT_M, "COUNT-IN", C_ACC_INK);
        x -= gfx_text_w(&FONT_M, "COUNT-IN") + 6;
    } else {
        gfx_text_r(x, 0, &FONT_M, "STOP", C_ACC_INK);
        x -= gfx_text_w(&FONT_M, "STOP") + 6;
    }
    if (LP.met_on) {                              /* the metronome badge (where it fits right of the dots) */
        int w = gfx_text_w(&FONT_S, "MET") + 8;
        if (x - w >= 144) {
            gfx_round(x - w, 3, w, 14, 3, C_ACC_INK);
            gfx_text(x - w + 4, 2, &FONT_S, "MET", C_ACC);
            x -= w + 3;
        }
    }
    if (synth_fx(FXG_BYPASS)) {                   /* the effects bypassed: FX in red */
        int w = gfx_text_w(&FONT_S, "FX") + 8;
        if (x - w >= 144) {
            gfx_round(x - w, 3, w, 14, 3, C_ACC_INK);
            gfx_text(x - w + 4, 2, &FONT_S, "FX", C_REC_SOFT);
        }
    }
}

/* ---------------------------------------------------------------- footer --- */
static void footer_bar(void)
{
    char b[40], v[16];
    int t = APP.sel;
    const track_lp_t *tr = &LP.t[t];
    gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_FOOT);
    gfx_fill(0, FOOT_Y, SCR_W, 1, C_LINE);
    if (APP.copy_on) {                            /* copy track: where to? */
        b[0] = 0;
        scat(b, "COPY ");
        scat(b, TRACK_NAME[t]);
        scat(b, " TO: PRESS A TRACK PAD");
        gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_ACC);
        gfx_text_c(SCR_W / 2, FOOT_Y + 1, &FONT_M, b, C_ACC_INK);
        return;
    }
    fmt_int(b, t + 1);
    {
        int x = gfx_text(8, FOOT_Y + 1, &FONT_M, b, rgb565(TRACK_RGB[t]));
        b[0] = 0;
        scat(b, " ");
        scat(b, TRACK_NAME[t]);
        scat(b, " - ");
        if (synth_engine(t) == ENG_DRUMS)
            scat(b, synth_drum_name(t, synth_edit_slot(t)));
        else
            scat(b, synth_preset_name(synth_engine(t), synth_preset(t)));
        gfx_text(x, FOOT_Y + 1, &FONT_M, b, C_INK);
    }
    {
        int w = gfx_text_w(&FONT_S, tr->replace ? "RPL" : "OVR") + 10;
        gfx_round(232 - w, FOOT_Y + 3, w, 15, 3, C_ACC);
        gfx_text(232 - w + 5, FOOT_Y + 2, &FONT_S, tr->replace ? "RPL" : "OVR", C_ACC_INK);
        b[0] = 0;
        if (ARP.s[t].on)
            scat(b, "ARP ");
        if (tr->transpose) {
            if (tr->transpose > 0)
                scat(b, "+");
            fmt_int(v, tr->transpose);
            scat(b, v);
            scat(b, " ");
        }
        if (tr->q_on) {
            scat(b, "Q ");
            scat(b, QG_NAME[tr->q_grid]);
        } else {
            scat(b, "Q OFF");
        }
        (void)v;
        gfx_text_r(232 - w - 8, FOOT_Y + 2, &FONT_S, b, C_SOFT);
    }
}

/* ------------------------------------------------------------ track rows --- */
static void lane(int x, int y, int w, int h, const track_lp_t *t, uint16_t col)
{
    int nb, unit, b, filled_to, gap = 1;
    int32_t len, pos;
    if (t->state == TS_ARMED) {
        uint16_t c = blink(400) ? C_REC : C_LINE;
        gfx_frame(x, y, w, h, 1, c);
        return;
    }
    if (t->state == TS_REC) {                     /* the first take grows bar by bar */
        int32_t el = LP.gtick - t->rec_start;
        int32_t total = t->close_at != 0x7fffffff ? t->close_at - t->rec_start : 0;
        int bars;
        if (el < 0)
            el = 0;
        bars = total ? (total + LP_BAR - 1) / LP_BAR : el / LP_BAR + 1;
        if (bars > LP_MAXBARS)
            bars = LP_MAXBARS;
        if (bars < 1)
            bars = 1;
        unit = LP_BAR;
        if (total && total < LP_BAR) {
            unit = LP_BEAT;
            bars = total / LP_BEAT;
        }
        for (b = 0; b < bars; b++) {
            int bx = x + b * (w + gap) / bars, bw = x + (b + 1) * (w + gap) / bars - gap - bx;
            int32_t s = b * unit, f = el - s;
            gfx_fill(bx, y, bw, h, C_LANE);
            if (f > 0)
                gfx_fill(bx, y, f >= unit ? bw : (int)(bw * f / unit), h, C_REC);
        }
        return;
    }
    if (!looper_has_loop(t)) {
        int i;
        for (i = 0; i < w; i += 4) {              /* dashed outline */
            gfx_fill(x + i, y, 2, 1, RGB(58, 58, 62));
            gfx_fill(x + i, y + h - 1, 2, 1, RGB(58, 58, 62));
        }
        gfx_fill(x, y, 1, h, RGB(58, 58, 62));
        gfx_fill(x + w - 1, y, 1, h, RGB(58, 58, 62));
        return;
    }
    len = t->len;
    unit = len >= LP_BAR ? LP_BAR : LP_BEAT;
    nb = (len + unit - 1) / unit;
    pos = LP.xport == XP_PLAYING ? t->pos : 0;
    if (t->state == TS_PLAY && t->od)
        col = t->replace ? C_REC : C_OD;
    if (t->muted)
        col = gfx_mix(col, C_BG, 180);
    filled_to = 0;
    for (b = 0; b < nb; b++) {
        int bx = x + b * (w + gap) / nb, bw = x + (b + 1) * (w + gap) / nb - gap - bx;
        int32_t s = (int32_t)b * unit, e = s + unit > len ? len : s + unit;
        gfx_fill(bx, y, bw, h, t->muted ? RGB(30, 30, 33) : C_LANE);
        if (LP.xport == XP_PLAYING) {
            if (pos >= e)
                gfx_fill(bx, y, bw, h, col);
            else if (pos > s)
                gfx_fill(bx, y, (int)(bw * (pos - s) / (e - s)), h, col);
        }
        (void)filled_to;
    }
}

/* where a loop's knob, wheel and pressure moves are: a 1 px mark under its lane for each pixel with a move.
 * Kept per track until its events, pass or length change (while recording, every frame) */
#define LANE_W 138
static struct {
    uint16_t nev, len;
    uint8_t pass, ok;
    uint8_t px[(LANE_W + 7) / 8];
} automarks[LP_NTRK];

static void auto_marks(int i, int x, int y)
{
    const track_lp_t *t = &LP.t[i];
    int k;
    if (!looper_has_loop(t) || t->state != TS_PLAY)
        return;
    if (!automarks[i].ok || automarks[i].nev != t->nev || automarks[i].len != t->len
        || automarks[i].pass != t->cur_pass || t->od) {
        lp_memset(automarks[i].px, 0, sizeof automarks[i].px);
        for (k = 0; k < t->nev; k++) {
            const lev_t *e = &t->ev[k];
            int px;
            if (!looper_is_auto(e) || e->born > t->cur_pass || (e->dead && e->dead <= t->cur_pass))
                continue;
            px = (int)((int32_t)e->etick * LANE_W / t->len);
            automarks[i].px[px >> 3] |= (uint8_t)(1u << (px & 7));
        }
        automarks[i].nev = t->nev;
        automarks[i].len = t->len;
        automarks[i].pass = t->cur_pass;
        automarks[i].ok = 1;
    }
    for (k = 0; k < LANE_W; k++)
        if (automarks[i].px[k >> 3] & (1u << (k & 7)))
            gfx_fill(x + k, y, 1, 2, t->muted ? RGB(70, 70, 74) : RGB(176, 176, 182));
}

static void track_row(int i)
{
    const track_lp_t *t = &LP.t[i];
    int y = ROW_Y0 + i * ROW_H, sel = i == APP.sel, has = looper_has_loop(t) || t->state != TS_EMPTY;
    uint16_t col = rgb565(TRACK_RGB[i]);
    if (sel) {
        gfx_fill(2, y, SCR_W - 4, ROW_H - 2, C_SEL);
        gfx_frame(2, y, SCR_W - 4, ROW_H - 2, 1, C_ACC);
    }
    gfx_fill(6, y + 4, 4, ROW_H - 10, has ? col : RGB(51, 51, 51));
    gfx_text(14, y + 3, &FONT_S, TRACK_NAME[i], has ? C_INK : C_DIM);
    lane(52, y + 5, LANE_W, ROW_H - 12, t, col);
    auto_marks(i, 52, y + ROW_H - 6);
    if (t->q_on && looper_has_loop(t))
        gfx_text(195, y + 3, &FONT_S, "Q", C_ACC);
    if (t->full)
        gfx_text(195, y + 3, &FONT_S, "!", C_REC);
    if (t->state == TS_REC) {
        int w = gfx_text_w(&FONT_S, "REC");
        gfx_disc(232 - w - 5, y + 11, 3, C_REC_SOFT);
        gfx_text_r(234, y + 3, &FONT_S, "REC", C_REC_SOFT);
    } else if (t->state == TS_ARMED) {
        if (blink(400))
            gfx_text_r(234, y + 3, &FONT_S, "ARM", C_REC_SOFT);
    } else if (t->state == TS_PLAY && t->od && looper_has_loop(t)) {
        gfx_text_r(234, y + 3, &FONT_S, t->replace ? "RPL" : "OVR", t->replace ? C_REC_SOFT : C_OD);
    } else if (looper_has_loop(t) && t->muted) {
        gfx_text_r(234, y + 3, &FONT_S, "MUTE", C_MUTED);
    } else if (looper_has_loop(t) && LP.xport == XP_PLAYING) {
        gfx_tri_right(225, y + 6, 10, RGB(153, 153, 153));
    }
}

/* --------------------------------------------------------------- overlays --- */
static void popup(void)
{
    int x = 18, y = 128, w = SCR_W - 36, h = 72;
    gfx_round(x, y, w, h, 6, RGB(28, 28, 32));
    gfx_frame(x + 2, y, w - 4, h, 1, RGB(60, 60, 66));
    gfx_text(x + 12, y + 4, &FONT_S, APP.pop_label, C_SOFT);
    gfx_text(x + 12, y + 16, &FONT_L, APP.pop_value, C_ACC);
    if (APP.pop_frac >= 0) {
        gfx_fill(x + 12, y + h - 12, w - 24, 5, C_LANE);
        gfx_fill(x + 12, y + h - 12, (w - 24) * lp_clamp(APP.pop_frac, 0, 256) / 256, 5, C_ACC);
    }
}

static void toast_box(void)
{
    int w = gfx_text_w(&FONT_S, APP.toast) + 20, x = (SCR_W - w) / 2;
    int y = APP.page == PG_MAIN ? 194 : FOOT_Y - 1;   /* on the pages: over the footer, clear of the knob labels */
    gfx_round(x, y, w, 22, 5, RGB(44, 44, 50));
    gfx_text_c(SCR_W / 2, y + 3, &FONT_S, APP.toast, C_ACC);
}

static void countin(void)
{
    int32_t b = LP.gtick >= 0 ? 0 : -((LP.gtick - LP_BEAT + 1) / LP_BEAT);   /* 4, 3, 2, 1 */
    char s[2] = {(char)('0' + lp_clamp(b, 1, 4)), 0};
    gfx_fill(0, HDR_H, SCR_W, FOOT_Y - HDR_H, C_BG);
    gfx_text_c(SCR_W / 2, 52, &FONT_XL, s, C_ACC);
    gfx_text_c(SCR_W / 2, 188, &FONT_M, "COUNT-IN", C_SOFT);
}

/* ------------------------------------------------------------- the pages --- */
typedef struct {
    const char *label;
    char value[12];
    int frac;                    /* 0..256, -1 = no bar */
} cell_t;

/* a column's value must fit its 28 pixels: drop the unit, then letters (the large readout shows it whole) */
static void fit_text(char *v, int w)
{
    static const char *const units[] = {"st", "ms", "Hz", "%", "s"};
    int n = 0, i;
    while (v[n])
        n++;
    for (i = 0; i < 5 && gfx_text_w(&FONT_S, v) > w; i++) {
        int u = 0;
        while (units[i][u])
            u++;
        if (n > u && v[n - u - 1] >= '0' && v[n - u - 1] <= '9') {
            int k, same = 1;
            for (k = 0; k < u; k++)
                same &= v[n - u + k] == units[i][k];
            if (same) {
                n -= u;
                v[n] = 0;
            }
        }
    }
    while (n > 1 && gfx_text_w(&FONT_S, v) > w)
        v[--n] = 0;
}

/* the knob page: a large readout of the last knob touched over eight columns, one per knob, left to right */
static void knob_page(const char *title, const char *right, const cell_t *c, const char *big_label,
                      const char *big_value, int big_frac, const char *nav_l, const char *nav_r, int dots, int dot)
{
    int i;
    header_bar(title, right);
    gfx_text(10, 24, &FONT_S, big_label, C_SOFT);
    gfx_text(10, 38, &FONT_L, big_value, C_ACC);
    {
        char k[12] = "KNOB ";
        char n[4];
        fmt_int(n, APP.last_knob + 1);
        scat(k, n);
        gfx_text_r(230, 56, &FONT_S, k, C_MUTED);
    }
    if (big_frac >= 0) {
        gfx_fill(10, 84, 220, 4, C_LANE);
        gfx_fill(10, 84, 220 * lp_clamp(big_frac, 0, 256) / 256, 4, C_ACC);
    }
    gfx_fill(0, 94, SCR_W, 1, C_LINE);
    for (i = 0; i < 8; i++) {
        int x = 1 + i * 30, w = 28, act = i == APP.last_knob;
        if (!c[i].label)
            continue;
        if (act) {
            gfx_fill(x, 98, w, 116, C_SEL);
            gfx_frame(x, 98, w, 116, 1, C_ACC);
        }
        {
            char v[12];
            int k;
            for (k = 0; k < 11 && c[i].value[k]; k++)
                v[k] = c[i].value[k];
            v[k] = 0;
            fit_text(v, w);
            gfx_text_c(x + w / 2, 100, &FONT_S, v, act ? C_ACC : C_SOFT);
        }
        if (c[i].frac >= 0) {
            int bh = 74, fh = bh * lp_clamp(c[i].frac, 0, 256) / 256;
            gfx_fill(x + 8, 118, 12, bh, C_LANE);
            gfx_fill(x + 8, 118 + bh - fh, 12, fh, act ? C_ACC : RGB(138, 138, 144));
        }
        gfx_text_c(x + w / 2, 196, &FONT_S, c[i].label, act ? C_ACC : C_INK);
    }
    gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_BG);
    if (nav_l)
        gfx_text(8, 222, &FONT_S, nav_l, C_MUTED);
    if (nav_r)
        gfx_text_r(232, 222, &FONT_S, nav_r, C_MUTED);
    for (i = 0; i < dots; i++) {
        int cx = SCR_W / 2 - (dots - 1) * 6 + i * 12;
        if (i == dot)
            gfx_disc(cx, 230, 3, C_ACC);
        else
            gfx_ring(cx, 230, 3, 1, C_MUTED);
    }
}

static void sound_page(void)
{
    int t = APP.sel, n = APP.page == PG_SOUND ? APP.sound_page : 0, np = synth_npages(t), i;
    const ppage_t *pg = synth_page(t, n);
    cell_t c[8];
    char title[24], right[16], num[4], nl[16], nr[16];
    const pdesc_t *big;
    for (i = 0; i < 8; i++) {
        const pdesc_t *d = &pg->p[i];
        c[i].label = d->label;
        c[i].value[0] = 0;
        c[i].frac = -1;
        if (!d->label)
            continue;
        param_text(t, d->id, synth_param(t, d->id), c[i].value);
        c[i].frac = d->max ? (synth_param(t, d->id) - d->min) * 256 / (d->max - d->min) : 0;
    }
    title[0] = 0;
    fmt_int(num, t + 1);
    scat(title, num);
    scat(title, " ");
    scat(title, TRACK_NAME[t]);
    scat(title, " - ");
    if (synth_engine(t) == ENG_DRUMS)
        scat(title, n == 0 ? synth_drum_name(t, synth_edit_slot(t)) : synth_preset_name(ENG_DRUMS, synth_preset(t)));
    else
        scat(title, synth_preset_name(synth_engine(t), synth_preset(t)));
    right[0] = 0;
    scat(right, pg->title);
    scat(right, " ");
    fmt_int(num, n + 1);
    scat(right, num);
    scat(right, "/");
    fmt_int(num, np);
    scat(right, num);
    big = pg->p[APP.last_knob].label ? &pg->p[APP.last_knob] : &pg->p[0];
    {
        char bv[16];
        param_text(t, big->id, synth_param(t, big->id), bv);
        nl[0] = nr[0] = 0;
        if (np > 1) {
            scat(nl, "< ");
            scat(nl, synth_page(t, (n + np - 1) % np)->title);
            scat(nr, synth_page(t, (n + 1) % np)->title);
            scat(nr, " >");
        }
        knob_page(title, right, c, big->name, bv, big->max ? (synth_param(t, big->id) - big->min) * 256 / (big->max - big->min) : 0,
                  np > 1 ? nl : 0, np > 1 ? nr : 0, np, n);
    }
}

/* a loop length as text: "2 BARS" / "3 BEATS" (big) or "2BAR" / "3BT" (a column) */
static void len_text(char *out, int len, int big)
{
    char n[8];
    out[0] = 0;
    if (len % LP_BAR == 0) {
        fmt_int(n, len / LP_BAR);
        scat(out, n);
        scat(out, big ? (len > LP_BAR ? " BARS" : " BAR") : "BAR");
    } else {
        fmt_int(n, len / LP_BEAT);
        scat(out, n);
        scat(out, big ? (len > LP_BEAT ? " BEATS" : " BEAT") : "BT");
    }
}

static void loop_page(void)
{
    int t = APP.sel, i, has = looper_has_loop(&LP.t[t]), lanes = has ? looper_auto_lanes(&LP.t[t]) : 0, k;
    const track_lp_t *tr = &LP.t[t];
    cell_t c[8];
    char title[24], num[8], big[16], right[20];
    static const char *const names[8] = {"QUANTIZE", "GRID", "STRENGTH", "RECORD MODE", "SWING", "LOOP LENGTH",
                                         "KNOB MOVES", "TRANSPOSE"};
    for (i = 0; i < 8; i++) {
        c[i].label = 0;
        c[i].value[0] = 0;
        c[i].frac = -1;
    }
    c[0].label = "Q";
    scat(c[0].value, tr->q_on ? "ON" : "OFF");
    c[1].label = "GRID";
    scat(c[1].value, QG_NAME[tr->q_grid]);
    c[2].label = "STR";
    fmt_int(c[2].value, tr->q_str);
    scat(c[2].value, "%");
    c[2].frac = tr->q_str * 256 / 100;
    c[3].label = "MODE";
    scat(c[3].value, tr->replace ? "RPL" : "OVR");
    c[4].label = "SWNG";
    fmt_int(c[4].value, tr->swing * 100 / 127);
    scat(c[4].value, "%");
    c[4].frac = tr->swing * 256 / 127;
    c[5].label = "LEN";
    if (has)
        len_text(c[5].value, tr->len, 0);
    else
        scat(c[5].value, "-");
    c[6].label = "KNOB";
    fmt_int(c[6].value, lanes);
    c[7].label = "TRNS";
    if (tr->transpose > 0)
        scat(c[7].value, "+");
    fmt_int(c[7].value + (tr->transpose > 0), tr->transpose);
    c[7].frac = (tr->transpose + 24) * 256 / 48;
    title[0] = 0;
    fmt_int(num, t + 1);
    scat(title, num);
    scat(title, " ");
    scat(title, TRACK_NAME[t]);
    scat(title, " - LOOP");
    k = APP.last_knob;
    big[0] = 0;
    if (k == 7) {
        scat(big, c[7].value);
        scat(big, tr->transpose == 1 || tr->transpose == -1 ? " SEMITONE" : " SEMITONES");
    } else if (k == 0)
        scat(big, tr->q_on ? "ON" : "OFF");
    else if (k == 1)
        scat(big, QG_NAME[tr->q_grid]);
    else if (k == 2 || k == 4)
        scat(big, c[k].value);
    else if (k == 3)
        scat(big, tr->replace ? "REPLACE" : "OVERDUB");
    else if (k == 5)
        scat(big, has ? "" : "EMPTY");
    else if (lanes) {
        fmt_int(big, lanes);
        scat(big, lanes > 1 ? " LANES" : " LANE");
    } else {
        scat(big, "NONE");
    }
    if (k == 5 && has)
        len_text(big, tr->len, 1);
    if (has)
        len_text(right, tr->len, 1);
    else
        { right[0] = 0; scat(right, "EMPTY"); }
    knob_page(title, right, c, names[k], big, k == 2 || k == 4 || k == 7 ? c[k].frac : -1,
              k == 5 ? "< HALVE" : k == 6 ? "< CLEAR" : k == 7 ? "< DOWN" : 0, k == 5 ? "DOUBLE >" : k == 7 ? "UP >" : 0,
              0, 0);
}

/* ---- the GLOBE page: a settings list, one row a setting, its knob in a disc on the left (knobs 1 and 8 share
   the tempo row: the beats and the tenths; knob 5 has none since the metronome's auto-off went, 4 Dec); the knob
   turned last lights its row. Six rows of 34 pixels from y = 25; GL_MID: a row's middle. */
#define GL_Y0 25
#define GL_ROW 34
#define GL_ROWS 6
#define GL_MID (GL_ROW / 2)

static void gl_badge(int cx, int y, int n, int on)
{
    char d[2] = {(char)('0' + n), 0};
    gfx_disc(cx, y + GL_MID, 8, on ? C_ACC : C_LANE);
    gfx_text_c(cx, y + GL_MID - 8, &FONT_S, d, on ? C_ACC_INK : C_SOFT);
}

/* a row's frame: its ground, its line and its label beside the knob's disc */
static int gl_row(int r, int knob, const char *label, int on)
{
    int y = GL_Y0 + r * GL_ROW;
    if (on)
        gfx_fill(0, y, SCR_W, GL_ROW - 1, C_SEL);
    if (r < GL_ROWS - 1)
        gfx_fill(0, y + GL_ROW - 1, SCR_W, 1, C_LINE);
    if (knob >= 0)
        gl_badge(16, y, knob + 1, on);
    gfx_text(knob >= 0 ? 30 : 47, y + GL_MID - 8, &FONT_S, label, on ? C_ACC : C_INK);
    return y;
}

/* the lit part of a control: the accent on the knob in hand, a light grey elsewhere */
#define GL_LIT(on) ((on) ? C_ACC : RGB(176, 176, 182))

/* a choice of n, right-aligned: pills 30 x 18 */
static void gl_choice(int y, const char *const *names, int n, int cur, int on)
{
    int i, x = 232 - n * 30 - (n - 1) * 2;
    for (i = 0; i < n; i++, x += 32) {
        int lit = i == cur;
        gfx_round(x, y + GL_MID - 9, 30, 18, 3, lit ? GL_LIT(on) : C_LANE);
        gfx_text_c(x + 15, y + GL_MID - 8, &FONT_S, names[i], lit ? (on ? C_ACC_INK : C_BG) : C_SOFT);
    }
}

/* text right-aligned at xr with each digit in a cell of the widest digit's width (the font's digits differ: a
   1 is narrower than a 0), so a number that changes stays in place; returns the left edge */
static int gl_tab(int xr, int y, const font_t *f, const char *s, uint16_t c)
{
    int n = 0, cw = 0, ch;
    for (ch = '0'; ch <= '9'; ch++)
        if (f->adv[ch - f->first] > cw)
            cw = f->adv[ch - f->first];
    while (s[n])
        n++;
    while (n--) {
        char d[2] = {s[n], 0};
        int w = s[n] >= '0' && s[n] <= '9' ? cw : gfx_text_w(f, d);
        xr -= w;
        gfx_text_c(xr + w / 2, y, f, d, c);
    }
    return xr;
}

/* an ON / OFF switch, right-aligned, its word to its left */
static void gl_switch(int y, int v, int on)
{
    gfx_text_r(194, y + GL_MID - 8, &FONT_S, v ? "ON" : "OFF", on ? C_ACC : C_INK);
    gfx_round(200, y + GL_MID - 8, 32, 16, 8, v ? (on ? C_ACC_DIM : RGB(74, 74, 80)) : C_LANE);
    gfx_disc(v ? 224 : 208, y + GL_MID, 6, v ? GL_LIT(on) : RGB(90, 90, 96));
}

static void global_page(void)
{
    static const char *const closes[3] = {"BEAT", "1/2", "BAR"};
    static const char *const clocks[3] = {"INT", "USB", "TRS"};
    int k = APP.last_knob < 8 ? APP.last_knob : 0, y, on, i;
    char b[12], right[20] = "LOUPE";
    if (APP.load) {                               /* (the keyboard: the audio's CPU share) */
        right[0] = 0;
        scat(right, "CPU ");
        fmt_int(right + 4, APP.load);
        scat(right, "%");
    }
    if (APP.usb_khz) {                            /* a computer is recording the USB audio */
        char u[8];
        fmt_int(u, APP.usb_khz);
        if (!APP.load)
            right[0] = 0;
        scat(right, APP.load ? " USB" : "USB ");
        scat(right, u);
    }
    header_bar("GLOBAL", right);

    /* 1 + 8: the tempo, its beats and its tenths, each underlined while its knob is in hand */
    on = k == 0 || k == 7;
    y = gl_row(0, -1, looper_following() ? (LP.clock_src == CLK_USB ? "TEMPO (USB)" : "TEMPO (TRS)") : "TEMPO", on);
    gl_badge(16, y, 1, k == 0);
    gl_badge(33, y, 8, k == 7);
    {
        char d[4] = {'.', (char)('0' + LP.bpm10 % 10), 0, 0};
        uint16_t c = looper_following() ? C_MUTED : C_INK;
        int xd = gl_tab(232, y + GL_MID - 10, &FONT_M, d, k == 7 ? C_ACC : c), xb;
        fmt_int(b, LP.bpm10 / 10);
        xb = gl_tab(xd - 1, y + GL_MID - 10, &FONT_M, b, k == 0 ? C_ACC : c);
        if (k == 7)
            gfx_fill(xd, y + GL_MID + 10, 232 - xd, 2, C_ACC);
        if (k == 0)
            gfx_fill(xb, y + GL_MID + 10, xd - 1 - xb, 2, C_ACC);
    }

    y = gl_row(1, 1, "LOOP CLOSES ON", k == 1);
    gl_choice(y, closes, 3, LP.close_q, k == 1);

    y = gl_row(2, 2, "COUNT-IN", k == 2);
    gl_switch(y, LP.countin, k == 2);

    on = k == 3;
    y = gl_row(3, 3, "METRONOME LEVEL", on);
    fmt_int(b, APP.met_level * 100 / 127);
    scat(b, "%");
    gl_tab(232, y + GL_MID - 8, &FONT_S, b, on ? C_ACC : C_INK);
    gfx_fill(126, y + GL_MID - 2, 72, 5, C_LANE);
    gfx_fill(126, y + GL_MID - 2, 72 * APP.met_level / 127, 5, GL_LIT(on));

    y = gl_row(4, 5, "CLOCK", k == 5);
    gl_choice(y, clocks, app_has_trs_in() ? 3 : 2, LP.clock_src == CLK_USB ? 1 : LP.clock_src == CLK_TRS ? 2 : 0, k == 5);

    on = k == 6;
    y = gl_row(5, 6, "THEME", on);
    for (i = 0; i < LP_NTHEMES; i++) {           /* a swatch a theme, the chosen one framed */
        int x = 232 - LP_NTHEMES * 9 - (LP_NTHEMES - 1) * 3 + i * 12;
        if (i == APP.theme)
            gfx_frame(x - 2, y + GL_MID - 9, 13, 18, 1, on ? C_INK : C_SOFT);
        gfx_fill(x, y + GL_MID - 7, 9, 14, rgb565(THEME_RGB[i]));
    }
}

static void patch_page(void)
{
    int t = APP.sel, e = synth_engine(t), i;
    cell_t c[8];
    char title[24], num[8];
    for (i = 0; i < 8; i++) {
        c[i].label = 0;
        c[i].value[0] = 0;
        c[i].frac = -1;
    }
    c[0].label = e == ENG_EXT ? "CH" : "PRST";
    fmt_int(c[0].value, synth_preset(t) + 1);
    c[0].frac = synth_npresets(e) > 1 ? synth_preset(t) * 256 / (synth_npresets(e) - 1) : 0;
    c[1].label = "ENG";
    scat(c[1].value, synth_engine_name(e));
    title[0] = 0;
    fmt_int(num, t + 1);
    scat(title, num);
    scat(title, " ");
    scat(title, TRACK_NAME[t]);
    scat(title, " - PATCH");
    if (APP.last_knob == 1) {                    /* the engine, by its full name */
        static const char *const full[ENG_COUNT] = {"VA SYNTH", "DRUMS", "DX7 KEYS", "EXTERNAL"};
        knob_page(title, synth_engine_name(e), c, e == ENG_EXT ? "ENGINE: MIDI OUT ONLY" : "ENGINE", full[e], -1,
                  0, 0, 0, 0);
    } else {
        knob_page(title, synth_engine_name(e), c, e == ENG_EXT ? "MIDI CHANNEL" : "PRESET",
                  synth_preset_name(e, synth_preset(t)), c[0].frac, "< PREV", "NEXT >", 0, 0);
    }
}

static void fx_page(void)
{
    static const char *const LBL[8] = {"RVB", "DLY", "SIZE", "TONE", "TIME", "FDBK", "COMP", "MSTR"};
    static const char *const NAME[8] = {"REVERB SEND", "DELAY SEND", "REVERB SIZE", "REVERB TONE", "DELAY TIME",
                                        "DELAY FEEDBACK", "MASTER COMP", "MASTER LEVEL"};
    static const uint8_t G[6] = {FXG_SIZE, FXG_TONE, FXG_TIME, FXG_FDBK, FXG_COMP, FXG_MASTER};
    int t = APP.sel, ext = synth_engine(t) == ENG_EXT, i, k = APP.last_knob & 7;
    cell_t c[8];
    char title[24], num[4], big[20], lbl[28];
    for (i = 0; i < 8; i++) {
        int v = i < 2 ? synth_send(t, i) : synth_fx(G[i - 2]);
        c[i].label = LBL[i];
        c[i].value[0] = 0;
        if (i < 2 && ext) {
            scat(c[i].value, "-");
            c[i].frac = -1;
            continue;
        }
        fx_text(i < 2 ? -1 - i : G[i - 2], v, c[i].value, 0);
        c[i].frac = i == 4 ? v * 256 / (FX_NTIMES - 1) : v * 2;
    }
    title[0] = 0;
    fmt_int(num, t + 1);
    scat(title, num);
    scat(title, " ");
    scat(title, TRACK_NAME[t]);
    scat(title, " - FX");
    lbl[0] = 0;
    scat(lbl, NAME[k]);
    if (k < 2) {                                  /* the sends are the track's */
        scat(lbl, ": ");
        scat(lbl, TRACK_NAME[t]);
    }
    big[0] = 0;
    if (k < 2 && ext)
        scat(big, "EXTERNAL");
    else
        fx_text(k < 2 ? -1 - k : G[k - 2], k < 2 ? synth_send(t, k) : synth_fx(G[k - 2]), big, 1);
    knob_page(title, synth_fx(FXG_BYPASS) ? "BYPASSED" : "SENDS + MASTER", c, lbl, big, c[k].frac,
              k < 2 ? "SHIFT+FX: BYPASS" : 0, 0, 0, 0);
    if (k == 6 && synth_fx(FXG_COMP)) {           /* its pull now, beside the readout */
        int r = synth_fx_reduction(), h = 40 * r / 255;
        gfx_fill(222, 40, 6, 40, C_LANE);
        gfx_fill(222, 40, 6, h, C_REC_SOFT);
    }
}

static void arp_page(void)
{
    static const char *const LBL[8] = {"ARP", "MODE", "RATE", "OCT", "GATE", "LTCH", "REPT", "R.RT"};
    static const char *const NAME[8] = {"ARPEGGIATOR", "ARP MODE", "ARP RATE", "ARP OCTAVES", "ARP GATE",
                                        "ARP LATCH", "NOTE REPEAT (DRUM TRACKS)", "NOTE REPEAT RATE"};
    int t = APP.sel, i, k = APP.last_knob & 7;
    const arp_set_t *as = &ARP.s[t];
    cell_t c[8];
    char title[24], num[4], big[20];
    for (i = 0; i < 8; i++) {
        c[i].label = LBL[i];
        c[i].value[0] = 0;
        c[i].frac = -1;
    }
    scat(c[0].value, as->on ? "ON" : "OFF");
    scat(c[1].value, ARP_MODE_NAME[as->mode]);
    scat(c[2].value, ARP_RATE_NAME[as->rate]);
    fmt_int(c[3].value, as->oct);
    c[3].frac = (as->oct - 1) * 256 / 3;
    fmt_int(c[4].value, as->gate);
    scat(c[4].value, "%");
    c[4].frac = as->gate * 256 / 100;
    scat(c[5].value, as->latch ? "ON" : "OFF");
    scat(c[6].value, ARP.rep_on ? "ON" : "OFF");
    scat(c[7].value, ARP_RATE_NAME[ARP.rep_rate]);
    title[0] = 0;
    fmt_int(num, t + 1);
    scat(title, num);
    scat(title, " ");
    scat(title, TRACK_NAME[t]);
    scat(title, " - ARP");
    big[0] = 0;
    if (k == 1)
        scat(big, as->mode == AM_UPDN ? "UP AND DOWN" : as->mode == AM_PLAYED ? "AS PLAYED" : ARP_MODE_NAME[as->mode]);
    else if (k == 3) {
        fmt_int(big, as->oct);
        scat(big, as->oct > 1 ? " OCTAVES" : " OCTAVE");
    } else
        scat(big, c[k].value);
    knob_page(title, as->on ? "ON" : "OFF", c, NAME[k], big, c[k].frac, k < 6 ? "ARP: ON / OFF" : "NOTE REPEAT",
              k < 6 ? "SHIFT+ARP: CLOSE" : "SHIFT: RATE", 0, 0);
}

/* ----------------------------------------------------------------- draw --- */
/* -------------------------------------------------------------- sessions --- */
static void session_page(void)
{
    static const char *const mode[3] = {"SAVE", "LOAD", "DELETE"};
    static const char *const hint[3] = {"PAD 1-8 SAVES THERE", "PAD 1-8 LOADS IT", "PAD 1-8 DELETES IT"};
    char b[32], n[8];
    int s;
    header_bar("SESSIONS", mode[APP.sess_mode]);
    for (s = 0; s < LP_SLOTS; s++) {
        const slot_info_t *si = &APP.slots[s];
        int y = ROW_Y0 + s * ROW_H, pend = APP.sess_pending == s, x;
        if (pend)
            gfx_round(2, y, SCR_W - 4, ROW_H - 2, 4, C_SEL);
        fmt_int(n, s + 1);
        gfx_text(10, y + 3, &FONT_M, n, si->used ? C_ACC : C_DIM);
        if (si->used) {
            fmt_int(b, si->bpm10 / 10);
            scat(b, " BPM   ");
            fmt_int(n, si->loops);
            scat(b, n);
            scat(b, si->loops == 1 ? " LOOP" : " LOOPS");
            x = gfx_text(32, y + 3, &FONT_M, b, C_INK);
        } else {
            x = gfx_text(32, y + 3, &FONT_M, "EMPTY", C_DIM);
        }
        (void)x;
        if (pend)
            gfx_text_r(232, y + 5, &FONT_S, APP.sess_mode == SM_SAVE ? "OVERWRITE?" : APP.sess_mode == SM_LOAD ? "LOAD?" : "DELETE?", C_ACC);
        else if (s == APP.cur_slot)
            gfx_text_r(232, y + 5, &FONT_S, "THIS ONE", C_SOFT);
    }
    gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_FOOT);
    gfx_fill(0, FOOT_Y, SCR_W, 1, C_LINE);
    gfx_text(8, FOOT_Y + 2, &FONT_S, hint[APP.sess_mode], C_SOFT);
    gfx_text_r(232, FOOT_Y + 2, &FONT_S, "KNOB 1: ACTION", C_SOFT);
}

/* the CPU page (SHIFT + FADER BANK): the last second, as a share of the time a block has (725.6 us) */
static void pct10_text(char *b, uint32_t v)       /* 123 -> "12.3%" */
{
    char n[8] = {'.', (char)('0' + v % 10), '%', 0};
    fmt_int(b, (int)(v / 10));
    scat(b, n);
}

static void cpu_page(void)
{
    static const char *const ENG_SHORT[4] = {"VA", "KIT", "DX", "EXT"};
    static const char *const LBL[6] = {"LOOPER", "MIX", "DELAY", "REVERB", "MASTER", "WAIT"};
    const synth_prof_t *pr = &APP.prof;
    uint32_t d = pr->blocks * SYNTH_PROF_BLOCK_TICKS / 1000u, v[6], sum = 0;
    char b[40], n[16];
    int p, i;
    if (!d || !pr->t[PR_TOTAL]) {
        header_bar("CPU", "");
        gfx_text_c(SCR_W / 2, 100, &FONT_M, pr->blocks ? "MEASURED ON THE KEYBOARD" : "MEASURING...", C_SOFT);
        gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_FOOT);
        gfx_text(8, FOOT_Y + 2, &FONT_S, "SHIFT + FADER BANK: BACK", C_SOFT);
        return;
    }
    b[0] = 0;
    pct10_text(b, pr->t[PR_TOTAL] / d);
    scat(b, "  PEAK ");
    fmt_int(n, (int)(pr->peak * 100u / SYNTH_PROF_BLOCK_TICKS));
    scat(b, n);
    scat(b, "%");
    header_bar(synth_cores() == 2 ? "CPU  2 CORES" : "CPU  1 CORE", b);
    for (p = 0; p < LP_NTRK; p++) {               /* each track: its share, its voices, what one voice costs */
        int y = ROW_Y0 + p * 18, e = synth_engine(p);
        uint32_t c = pr->t[PR_PART0 + p] / d, vx = pr->vox[p] * 10u / pr->blocks;
        sum += pr->t[PR_PART0 + p];
        fmt_int(b, p + 1);
        gfx_text(6, y, &FONT_S, b, C_DIM);
        gfx_text(20, y, &FONT_S, TRACK_NAME[p], C_INK);
        gfx_text(84, y, &FONT_S, ENG_SHORT[e & 3], C_SOFT);
        b[0] = 0;
        pct10_text(b, c);
        gfx_text_r(150, y, &FONT_S, b, c >= 150 ? C_ACC : C_INK);
        if (e == ENG_VA || e == ENG_KEYS) {
            fmt_int(b, (int)(vx / 10));
            n[0] = '.', n[1] = (char)('0' + vx % 10), n[2] = 'v', n[3] = 0;
            scat(b, n);
            gfx_text_r(192, y, &FONT_S, b, C_SOFT);
            if (vx >= 5) {                        /* (half a voice on average at least) */
                b[0] = 0;
                pct10_text(b, c * 10u / vx);
                scat(b, "/v");
                gfx_text_r(236, y, &FONT_S, b, C_SOFT);
            }
        }
    }
    for (i = 0; i < 5; i++)
        v[i] = pr->t[PR_LOOP + i];
    v[5] = pr->t[PR_WAIT];                        /* core 0 waiting for core 2 */
    (void)sum;
    gfx_fill(0, ROW_Y0 + 8 * 18 + 2, SCR_W, 1, C_LINE);
    for (i = 0; i < 6; i++) {
        int x = (i & 1) ? 124 : 6, y = ROW_Y0 + 8 * 18 + 6 + (i / 2) * 16;
        gfx_text(x, y, &FONT_S, LBL[i], C_SOFT);
        b[0] = 0;
        pct10_text(b, v[i] / d);
        gfx_text_r(x + 110, y, &FONT_S, b, C_INK);
    }
    gfx_fill(0, FOOT_Y, SCR_W, SCR_H - FOOT_Y, C_FOOT);
    gfx_fill(0, FOOT_Y, SCR_W, 1, C_LINE);
    if (APP.fault_pc) {                           /* a crash since power-on: where, to look up in the symbols */
        static const char hx[] = "0123456789ABCDEF";
        char f[40] = "CRASH C1 V00 PC ";
        uint32_t w[2] = {APP.fault_pc, APP.fault_rets};
        int n = 16, j, s;
        f[7] = (char)('1' + (APP.fault_core != 0));
        f[10] = hx[(APP.fault_vec >> 4) & 15];
        f[11] = hx[APP.fault_vec & 15];
        for (j = 0; j < 2; j++) {
            if (j) {
                f[n++] = ' ';
                f[n++] = 'R';
                f[n++] = 'T';
                f[n++] = ' ';
            }
            for (s = 28; s >= 0; s -= 4)
                f[n++] = hx[(w[j] >> s) & 15];
        }
        f[n] = 0;
        gfx_text(8, FOOT_Y + 2, &FONT_S, f, C_REC_SOFT);
        return;
    }
    b[0] = 0;                                     /* core 2's tracks, and the key scan inside the render */
    scat(b, "CORE 2 ");
    pct10_text(b + 7, pr->t[PR_C1] / d);
    gfx_text(8, FOOT_Y + 2, &FONT_S, b, C_SOFT);
    if (APP.vdd_mv) {                             /* the cores' supply, as raised at boot (1.38 V: M-VAVE's level) */
        char v[8];
        v[0] = (char)('0' + APP.vdd_mv / 1000u);
        v[1] = '.';
        v[2] = (char)('0' + APP.vdd_mv / 100u % 10u);
        v[3] = (char)('0' + APP.vdd_mv / 10u % 10u);
        v[4] = 'V';
        v[5] = 0;
        gfx_text_c(124, FOOT_Y + 2, &FONT_S, v, C_SOFT);
    }
    b[0] = 0;
    scat(b, "KEY SCAN ");
    pct10_text(b + 9, pr->t[PR_SCAN] / d);
    gfx_text_r(232, FOOT_Y + 2, &FONT_S, b, C_SOFT);
}

/* the platform's full-screen message (loupe_api.h): drawn instead of everything while set */
static char msg_title[24], msg_line[40];

void loupe_screen_message(const char *title, const char *line)
{
    int i;
    msg_title[0] = msg_line[0] = 0;
    if (!title)
        return;
    for (i = 0; i < (int)sizeof msg_title - 1 && title[i]; i++)
        msg_title[i] = title[i];
    msg_title[i] = 0;
    for (i = 0; line && i < (int)sizeof msg_line - 1 && line[i]; i++)
        msg_line[i] = line[i];
    msg_line[i] = 0;
}

void ui_draw(void)
{
    int i;
    uint32_t a = THEME_RGB[APP.theme % LP_NTHEMES];
    ui_acc = rgb565(a);
    ui_acc_ink = RGB(((a >> 16) & 255) * 70 / 256, ((a >> 8) & 255) * 70 / 256, (a & 255) * 70 / 256);
    ui_acc_dim = RGB(((a >> 16) & 255) * 105 / 256, ((a >> 8) & 255) * 105 / 256, (a & 255) * 105 / 256);
    gfx_fill(0, 0, SCR_W, SCR_H, C_BG);
    if (msg_title[0]) {                          /* (reads nothing else: safe before loupe_init, in a fault) */
        gfx_fill(0, 0, SCR_W, HDR_H, C_ACC);
        gfx_text(8, 0, &FONT_M, "LOUPE", C_ACC_INK);
        gfx_text_c(SCR_W / 2, 92, &FONT_L, msg_title, C_ACC);
        gfx_text_c(SCR_W / 2, 140, &FONT_M, msg_line, C_INK);
        return;
    }
    switch (APP.page) {
    case PG_SOUND: sound_page(); break;
    case PG_LOOP: loop_page(); break;
    case PG_GLOBAL: global_page(); break;
    case PG_PATCH: patch_page(); break;
    case PG_FX: fx_page(); break;
    case PG_ARP: arp_page(); break;
    case PG_SESSION: session_page(); break;
    case PG_CPU: cpu_page(); break;
    default:
        main_header();
        for (i = 0; i < LP_NTRK; i++)
            track_row(i);
        footer_bar();
        if (LP.xport == XP_COUNTIN)
            countin();
        break;
    }
    if (APP.pop_until)                            /* (any page: SHIFT + knob 1 / 2, the volumes) */
        popup();
    if (APP.toast_until)
        toast_box();
}
