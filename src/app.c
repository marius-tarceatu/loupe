/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Marius Tarceatu (Loupe) */
/* Loupe: the control side. Maps the SMK-37's keys, pads, knobs, faders, wheels and buttons to looper and sound
 * actions (the spec's "Controls" section), and queues what the audio side must do. */
#include "loupe_api.h"
#include "app.h"
#include "looper.h"
#include "synth.h"
#include "arp.h"
#include "gfx.h"
#if LP_SETUPS
#include "setups_data.h"                 /* (16 Dec) SETUPS[], NSETUPS: the built-in setups */
#else
const setup_t SETUPS[1] = {{0, 0, 0, 0, 0, 0}};
const int NSETUPS = 0;
#endif

app_t APP;

const char *const TRACK_NAME[LP_NTRK] = {"DRUMS", "PERC", "BASS", "KEYS", "PAD", "LEAD", "T7", "T8"};
const uint32_t TRACK_RGB[LP_NTRK] = {0xF0997B, 0xFAC775, 0x5DCAA5, 0xED93B1, 0x85B7EB, 0xAFA9EC, 0x97C459, 0xB4B2A9};
const char *const THEME_NAME[LP_NTHEMES] = {"YELLOW", "WHITE", "TEAL", "PINK", "BLUE", "GREEN", "RED", "PURPLE"};
const uint32_t THEME_RGB[LP_NTHEMES] = {0xEF9F27, 0xE6E6E6, 0x28C8B4, 0xF06EAA, 0x5A96FA, 0x82D246, 0xEB5046, 0xA578F5};

/* ------------------------------------------------------------ tiny libc --- */
void *lp_memset(void *d, int c, uint32_t n)
{
    uint8_t *p = (uint8_t *)d;
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}

void *lp_memcpy(void *d, const void *s, uint32_t n)
{
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    while (n--)
        *p++ = *q++;
    return d;
}

#ifdef LOUPE_FREESTANDING
/* the compiler may emit these for struct copies and large initialisers */
void *memset(void *d, int c, unsigned long n) { return lp_memset(d, c, (uint32_t)n); }
void *memcpy(void *d, const void *s, unsigned long n) { return lp_memcpy(d, s, (uint32_t)n); }
void *memmove(void *d, const void *s, unsigned long n)
{
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    if (p < q) {
        while (n--)
            *p++ = *q++;
    } else {
        p += n;
        q += n;
        while (n--)
            *--p = *--q;
    }
    return d;
}
#endif

static void scopy(char *d, const char *s, int max)
{
    int i = 0;
    while (s[i] && i < max - 1) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

void fmt_int(char *out, int v)
{
    char tmp[12];
    int n = 0, neg = v < 0, i = 0;
    unsigned u = neg ? (unsigned)-v : (unsigned)v;
    do {
        tmp[n++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (neg)
        out[i++] = '-';
    while (n)
        out[i++] = tmp[--n];
    out[i] = 0;
}

static void fmt_tenths(char *out, int v10)        /* 1234 -> "123.4" */
{
    char a[12];
    int n;
    fmt_int(a, v10 / 10);
    scopy(out, a, 12);
    n = 0;
    while (out[n])
        n++;
    out[n++] = '.';
    out[n++] = (char)('0' + (v10 % 10 + 10) % 10);
    out[n] = 0;
}

static void cat(char *d, const char *s, int max)
{
    int n = 0;
    while (d[n])
        n++;
    scopy(d + n, s, max - n);
}

/* ------------------------------------------------------- command queue --- */
enum {
    OP_NOTE, OP_PARAM, OP_BEND, OP_PRESS, OP_MOD, OP_REC, OP_PLAY, OP_STOP, OP_UNDO, OP_REDO, OP_CLEAR, OP_MUTE,
    OP_QUANT, OP_TEMPO, OP_LEVEL, OP_ENGINE, OP_PRESET, OP_MET, OP_CLOSEQ, OP_COUNTIN, OP_MODE, OP_FX, OP_CLICK,
    OP_ENDREC, OP_LENGTH, OP_CLEARAUTO, OP_SWING, OP_RT, OP_CLKSRC, OP_ARP, OP_REPEAT, OP_TRANS, OP_COPY,
    OP_UPATCH, OP_SCENE, OP_SCENE_CANCEL, OP_TSCENE, OP_SCENE_CLEAR, OP_SCENE_COPY, OP_SONG, OP_METER, OP_STEP
};
typedef struct { uint8_t op, a, b, c; } cmd_t;
#define QN 512u
static cmd_t q[QN];
static volatile uint32_t q_head, q_tail;       /* head: producer (control), tail: consumer (audio) */

/* the queue's head: published by the control side after the command is written, read by the audio side before
 * it reads the commands. The firmware runs on one core and the audio is an interrupt of it: a compiler barrier
 * keeps the order (the chip's compiler has no atomic loads: it would call a compare-and-swap that isn't there) */
#ifdef LOUPE_FIRMWARE
#define Q_PUBLISH(v, x)                                                                                              \
    do {                                                                                                             \
        __asm__ volatile("" ::: "memory");                                                                           \
        (v) = (x);                                                                                                   \
    } while (0)
static inline uint32_t q_acquire(volatile uint32_t *p)
{
    uint32_t v = *p;
    __asm__ volatile("" ::: "memory");
    return v;
}
#define Q_ACQUIRE(v) q_acquire(&(v))
#else
#define Q_PUBLISH(v, x) __atomic_store_n(&(v), (x), __ATOMIC_RELEASE)
#define Q_ACQUIRE(v) __atomic_load_n(&(v), __ATOMIC_ACQUIRE)
#endif

static void push(int op, int a, int b, int c)
{
    uint32_t h = q_head, n = (h + 1u) & (QN - 1u);
    if (n == q_tail)
        return;                                  /* full: dropped (never seen in practice: 512 a block) */
    q[h].op = (uint8_t)op;
    q[h].a = (uint8_t)a;
    q[h].b = (uint8_t)b;
    q[h].c = (uint8_t)c;
    Q_PUBLISH(q_head, n);
}

/* the octave follows the sound (5 Dec): b0 the track was a bass before its sound changed; a bass takes the keys an
 * octave down, another sound brings them back, and what OCT did on top of that stays */
static void oct_follow(int t, int b0)
{
    APP.oct[t] = (int8_t)lp_clamp(APP.oct[t] + b0 - synth_bass(t), -3, 3);
}

static void run(const cmd_t *c)
{
    int t = c->a;
    switch (c->op) {
    case OP_NOTE:
        if (!arp_note(t, c->b, c->c, c->c != 0)) {   /* the arp or note repeat plays it on the grid */
            synth_note(t, c->b, c->c, c->c != 0);
            looper_live(t, c->c ? EV_NOTEON : EV_NOTEOFF, c->b, c->c);
        }
        break;
    case OP_PARAM: {
        int old = synth_param(t, c->b);
        synth_set_param(t, c->b, c->c);
        if (synth_engine(t) == ENG_DRUMS && (c->b == SP_E0 || c->b == SP_E5)) {
            if (c->b == SP_E5)
                looper_set_swing(t, c->c);   /* swing is the track's timing: set, not recorded */
            break;                           /* nor is a kit change */
        }
        if (synth_engine(t) == ENG_EXT && c->b >= 8 && c->b < 16)
            break;                           /* an External knob's CC number: set, not recorded */
        if (c->b == FX_VEL || c->b == FX_MOUT)
            break;                           /* (17 Dec) the track's velocity, (24 Dec) its MIDI OUT: set, not recorded */
        looper_param(t, c->b, synth_param(t, c->b), old);
        break;
    }
    case OP_BEND:
        synth_bend(t, c->b | c->c << 7);
        looper_live(t, EV_BEND, c->b, c->c);
        break;
    case OP_PRESS:
        synth_press(t, c->b);
        looper_live(t, EV_PRESS, c->b, 0);
        arp_press(t, c->b);
        break;
    case OP_MOD:
        synth_mod(t, c->b);
        looper_live(t, EV_MOD, c->b, 0);
        break;
    case OP_REC: looper_rec_button(t); break;
    case OP_PLAY: looper_play(); break;
    case OP_STOP: looper_stop(c->a); break;
    case OP_UNDO: looper_undo_any(); break;
    case OP_REDO: looper_redo_any(); break;
    case OP_CLEAR: looper_clear(t); break;
    case OP_MUTE: looper_mute(t, c->b); break;
    case OP_QUANT: looper_set_quant(t, c->b & 1, c->b >> 1, c->c); break;
    case OP_TEMPO: looper_set_tempo(c->a | c->b << 8); break;
    case OP_LEVEL: synth_set_level(t, c->b); break;
    case OP_ENGINE: {
        int b0 = synth_bass(t);
        arp_stop(t);
        synth_set_engine(t, c->b);
        if (c->b == ENG_DRUMS)
            looper_set_transpose(t, 0);          /* a drum loop's notes are its sounds */
        oct_follow(t, b0);
        break;
    }
    case OP_PRESET: {
        int b0 = synth_bass(t);
        synth_load_preset(t, c->b);
        oct_follow(t, b0);
        break;
    }
    case OP_UPATCH: {                            /* a user patch (b: its slot), from the bank as loaded */
        const upatch_t *u = &UPATCH[c->b % UP_N];
        if (u->used) {
            int b0 = synth_bass(t);
            synth_load_user(t, u->eng, u->base, u->p, c->b % UP_N);
            oct_follow(t, b0);
        }
        break;
    }
    case OP_MET: LP.met_on = c->a; break;   /* (only CHORD switches it on; recording leaves it as it is) */
    case OP_CLOSEQ: LP.close_q = c->a; break;
    case OP_COUNTIN: LP.countin = c->a; break;
    case OP_MODE: LP.t[t].replace = c->b; break;
    case OP_FX: synth_set_fx(c->a, c->b); break;
    case OP_CLICK: synth_set_click_level(c->a); break;
    case OP_ENDREC: looper_end_recording(t); break;
    case OP_LENGTH: looper_set_length(t, c->b ? 1 : -1); break;
    case OP_CLEARAUTO: looper_clear_auto(t); break;
    case OP_RT: looper_clock_in(c->a, c->b); break;     /* a: the port, b: the real-time byte */
    case OP_CLKSRC: looper_set_clock(c->a); break;
    case OP_ARP: arp_set(t, c->b, c->c); break;
    case OP_REPEAT: arp_repeat(c->a, c->b); break;
    case OP_TRANS: looper_set_transpose(t, c->b - 64); break;
    case OP_SCENE: looper_scene(c->a, c->b); break;         /* a: the scene, b: 1 a copy of what plays first */
    case OP_SCENE_CANCEL: looper_scene_cancel(); break;
    case OP_TSCENE: looper_track_scene(t, c->b); break;     /* a: the track, b: the scene */
    case OP_SCENE_CLEAR: looper_scene_clear(c->a); break;
    case OP_SCENE_COPY: looper_scene_copy(c->a, c->b); break; /* a: the scene, b: the tracks (bits) */
    case OP_METER:                               /* (21 Dec) the time signature: a the beats + (the beat: 0 4, 1 8, 2 16)
                                                  * x 32 (+ 128: the loops cleared); b, c the grouping's low and high bytes */
        if (c->a & 128)                          /* (22 Dec) for a new song: the loops were in another one */
            looper_new();
        looper_set_meter(c->a & 31, 4 << (c->a >> 5 & 3), c->b | c->c << 8);
        break;
    case OP_SONG:                                /* (17 Dec) a: 0 on / off (b), 1 the end (b: 1 stop), 2 + n step n's scene
                                                  * (b) and bars (c) */
        if (c->a == 0)
            looper_song_on(c->b);
        else if (c->a == 1)
            LP.song.end_stop = c->b;
        else
            looper_song_set(c->a - 2, c->b, c->c);
        break;
    case OP_STEP: looper_step(t & 7, c->a >> 3, c->b, c->c); break;   /* (26 Dec) a: the track + what (ST_*) x 8 */
    case OP_COPY: {                          /* a: from, b: to */
        int d = c->b;
        arp_stop(d);
        synth_copy(t, d);
        looper_copy(t, d);
        ARP.s[d] = ARP.s[t];
        APP.chord[d] = APP.chord[t];             /* (21 Dec) its chords too */
        APP.oct[d] = APP.oct[t];
        break;
    }
    case OP_SWING:                           /* the loop page's swing; a drum track's KIT page shows it too */
        looper_set_swing(t, c->b);
        if (synth_engine(t) == ENG_DRUMS)
            synth_set_param(t, SP_E5, c->b);
        break;
    default: break;
    }
}

/* (13 Dec) an operation done: the screen drawn again. The keyboard draws it a band at a time, top to bottom, from
 * the state as each band is drawn; the knob that asked for a change marks the screen, but the change (an engine,
 * WAVE to EXTERNAL) is made here, later, often while that drawing is half done: the top stayed the old page */
static volatile uint8_t ops_ran;
static volatile uint8_t jam_touch;               /* (17 Dec) an op changed the jam (not a note, a wheel, the transport
                                                  * starting or the metronome): the last jam is kept again at rest */

void app_audio_block(void)
{
    uint32_t h = Q_ACQUIRE(q_head), t = q_tail;
    if (t != h)
        ops_ran = 1;
    while (t != h) {
        uint8_t o = q[t].op;
        if (o != OP_NOTE && o != OP_PRESS && o != OP_BEND && o != OP_MOD && o != OP_PLAY && o != OP_MET && o != OP_CLICK
            && o != OP_RT && !(o == OP_STEP && ((q[t].a >> 3) <= ST_ARM || q[t].a >> 3 == ST_PREVIEW)))
            jam_touch = 1;
        run(&q[t]);
        t = (t + 1u) & (QN - 1u);
    }
    q_tail = t;
    arp_block();                                 /* its steps due, heard and recorded as played */
    looper_block();
}

/* what the arp and note repeat play: as a note played on the track */
void arp_out(int trk, int note, int vel, int on)
{
    synth_note(trk, note, vel, on);
    looper_live(trk, on ? EV_NOTEON : EV_NOTEOFF, note, vel);
}

/* loading a session holds the audio: the control side asks (susp_req), the audio side answers with silence and
 * susp_ack; the control side loads, then lets go. Works the same with one thread (the emulator) or two */
static volatile uint8_t susp_req, susp_ack;
static uint8_t caps;                             /* LP_CAP_* */

void loupe_set_caps(int c)
{
    caps = (uint8_t)c;
    if ((caps & LP_CAP_NO_TRS_IN) && LP.clock_src == CLK_TRS)
        looper_set_clock(CLK_INT);
}

int app_has_trs_in(void) { return !(caps & LP_CAP_NO_TRS_IN); }

void loupe_set_load(int pct)
{
    if (APP.load != (uint8_t)lp_clamp(pct, 0, 100) && APP.page == PG_GLOBAL)
        APP.dirty = 1;
    APP.load = (uint8_t)lp_clamp(pct, 0, 100);
}

void loupe_second_core(int (*run)(void (*fn)(uint32_t), uint32_t arg), int (*wait)(void))
{
    synth_set_second_core(run, wait);
}

void loupe_scan_ticks(uint32_t ticks)
{
    synth_prof_scan(ticks);
}

static void toast(const char *s);
static void steps_none(void);
static void steps_put(int note, int vel);
static void steps_up(int note);
static void steps_pad(int i, int down);

void loupe_set_rails(uint32_t mv, uint32_t mv_found)
{
    (void)mv_found;
    APP.vdd_mv = (uint16_t)mv;
}

void loupe_set_fault(int core, uint32_t vec, uint32_t pc, uint32_t rets)
{
    APP.fault_core = (uint8_t)core;
    APP.fault_vec = (uint8_t)vec;
    APP.fault_pc = pc;
    APP.fault_rets = rets;
    toast("CRASHED: SEE THE CPU PAGE");
}

void loupe_set_usb_audio(int khz)
{
    if (APP.usb_khz != (uint8_t)khz && APP.page == PG_GLOBAL)
        APP.dirty = 1;
    APP.usb_khz = (uint8_t)lp_clamp(khz, 0, 99);
}

void loupe_audio_rt(int port, int byte)
{
    if (!susp_req && (byte == 0xF8 || byte == 0xFA || byte == 0xFB || byte == 0xFC))
        looper_clock_in(port, byte);             /* (the audio context: the looper's own) */
}

void loupe_audio(int16_t *lr, int frames) { loupe_audio_dry(lr, 0, frames); }

void loupe_audio_dry(int16_t *lr, int16_t *dry, int frames)
{
    if (susp_req) {
        lp_memset(lr, 0, (uint32_t)frames * 4u);
        if (dry)
            lp_memset(dry, 0, (uint32_t)frames * 4u);
        susp_ack = 1;
        return;
    }
    susp_ack = 0;
    {   /* through a pointer: on the keyboard the render runs from RAM, further than a direct call reaches */
        void (*volatile render)(int16_t *, int16_t *, int) = synth_render_dry;
        render(lr, dry, frames);
    }
}

/* --------------------------------------------------------------- the UI --- */
static void toast(const char *s)
{
    scopy(APP.toast, s, sizeof APP.toast);
    APP.toast_until = APP.now + 1600u;
    APP.dirty = 1;
}

static void pop(const char *label, const char *value, int frac)
{
    scopy(APP.pop_label, label, sizeof APP.pop_label);
    scopy(APP.pop_value, value, sizeof APP.pop_value);
    APP.pop_frac = (int16_t)frac;
    APP.pop_knob = -1;
    APP.pop_until = APP.now + 1200u;
    APP.dirty = 1;
}

/* 2 ^ (x / 65536) in Q16, 0 <= x < 9.5 octaves: the octaves a shift, the rest a quadratic (within 0.2 %) */
static int32_t exp2_q16(int32_t x)
{
    int32_t f = x & 0xFFFF, m = 65536 + (((f >> 1) * (43025 + ((22511 * f) >> 16))) >> 15);
    return m << (x >> 16);
}

void param_text(int p, int id, int v, char *out)
{
    const ppage_t *pg;
    int n, k;
    for (n = 0; n < synth_npages(p); n++) {
        pg = synth_page(p, n);
        for (k = 0; k < 8; k++) {
            const pdesc_t *d = &pg->p[k];
            if (!d->label || d->id != id)
                continue;
            switch (d->fmt) {
            case PF_ENUM: scopy(out, d->names[lp_clamp(v, d->min, d->max)], 12); return;
            case PF_BIP: fmt_int(out, v - 64); return;
            case PF_SEMI: {                      /* (v - 64) x 3/16 semitone */
                int t10 = (v - 64) * 30 / 16;
                if (t10 > 0) {
                    out[0] = '+';
                    fmt_tenths(out + 1, t10);
                } else if (t10 < 0) {
                    out[0] = '-';
                    fmt_tenths(out + 1, -t10);
                } else {
                    scopy(out, "0", 12);
                }
                cat(out, "st", 12);
                return;
            }
            case PF_PAN:
                if (v == 64) {
                    scopy(out, "C", 12);
                } else {
                    scopy(out, v < 64 ? "L" : "R", 12);
                    fmt_int(out + 1, v < 64 ? 64 - v : v - 64);
                }
                return;
            case PF_PCT: fmt_int(out, v * 100 / 127); cat(out, "%", 12); return;
            case PF_TIME: {
                int ms = 1 + v * v / 4;
                if (ms < 1000) {
                    fmt_int(out, ms);
                    cat(out, "ms", 12);
                } else {
                    fmt_tenths(out, ms / 100);
                    cat(out, "s", 12);
                }
                return;
            }
            case PF_CUT: {                       /* 0..127 -> 30 Hz .. 16 kHz, the SVF's exponential map */
                int32_t hz = (30 * exp2_q16(v * 4675)) >> 16;   /* 2 ^ (v x log2(16000 / 30) / 127) */
                if (hz >= 1000) {
                    fmt_tenths(out, hz / 100);
                    cat(out, "k", 12);
                } else {
                    fmt_int(out, hz);
                    cat(out, "Hz", 12);
                }
                return;
            }
            case PF_HZ: {                        /* 0..127 -> 0.05 .. 30 Hz (the VA's LFO) */
                int32_t mhz = (((50 * exp2_q16(v * 4762)) >> 6)) >> 10;   /* 2 ^ (v x log2(600) / 127) */
                if (mhz < 1000) {                /* 0.05 .. 0.99: hundredths */
                    scopy(out, "0.", 12);
                    out[2] = (char)('0' + mhz / 100);
                    out[3] = (char)('0' + mhz / 10 % 10);
                    out[4] = 0;
                } else if (mhz < 10000) {
                    fmt_tenths(out, mhz / 100);
                } else {
                    fmt_int(out, (mhz + 500) / 1000);
                }
                cat(out, "Hz", 12);
                return;
            }
            case PF_ST:                          /* whole semitones around VA_TUNE0 */
                if (v > VA_TUNE0) {
                    out[0] = '+';
                    fmt_int(out + 1, v - VA_TUNE0);
                } else {
                    fmt_int(out, v - VA_TUNE0);
                }
                cat(out, "st", 12);
                return;
            case PF_CENT:                        /* the VA's detune curve: finer near 0 */
                fmt_int(out, v * v * 50 / 16129);
                cat(out, "ct", 12);
                return;
            default: fmt_int(out, v); return;
            }
        }
    }
    fmt_int(out, v);
}

const fxknob_t FX_PAGES[FX_NPAGES][8] = {
    {{"RVB", "REVERB SEND", 1, FX_REV}, {"DLY", "DELAY SEND", 1, FX_DLY}, {"MOD", "CHORUS / FLANGER SEND", 1, FX_MOD},
     {"PAN", "PAN", 1, FX_PAN}, {"DUCK", "SIDECHAIN DUCK", 1, FX_DUCK}, {"DRV", "DRIVE", 1, FX_DRV},
     {"CMP", "COMPRESSOR", 1, FX_CMP}, {"VEL", "VELOCITY", 1, FX_VEL}},
    {{"LCUT", "LOW CUT", 1, FX_LCUT}, {"LOW", "LOW SHELF 150 HZ", 1, FX_LOW}, {"MID", "MID", 1, FX_MID},
     {"FREQ", "MID FREQUENCY", 1, FX_FREQ}, {"HIGH", "HIGH SHELF 5 KHZ", 1, FX_HIGH}, {"HCUT", "HIGH CUT", 1, FX_HCUT},
     {0, 0, 0, 0}, {0, 0, 0, 0}},
    {{"SIZE", "REVERB SIZE", 0, FXG_SIZE}, {"TONE", "REVERB TONE", 0, FXG_TONE}, {"TIME", "DELAY TIME", 0, FXG_TIME},
     {"FDBK", "DELAY FEEDBACK", 0, FXG_FDBK}, {"COMP", "MASTER COMP", 0, FXG_COMP},
     {"SIDE", "SIDECHAIN SOURCE", 0, FXG_SCSRC}, {"PUMP", "SIDECHAIN RELEASE", 0, FXG_SCREL}, {0, 0, 0, 0}},
    {{"TYPE", "MOD EFFECT", 0, FXG_MTYPE}, {"RATE", "MOD RATE", 0, FXG_MRATE}, {"DPTH", "MOD DEPTH", 0, FXG_MDEPTH},
     {"FDBK", "MOD FEEDBACK", 0, FXG_MFDBK}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}},
};
const char *const FX_PAGE_NAME[FX_NPAGES] = {"TRACK", "EQ", "SHARED", "MOD"};

/* a frequency as the screen shows it: 450 / 1.2k (big: 450 HZ / 1.2 KHZ) */
static void hz_text(char *out, int32_t hz, int big)
{
    char n[8];
    if (hz < 1000) {
        fmt_int(out, (int)hz);
        cat(out, big ? " HZ" : "", 16);
    } else {
        fmt_int(out, (int)(hz / 1000));
        if (hz < 10000) {
            cat(out, ".", 16);
            fmt_int(n, (int)(hz / 100 % 10));
            cat(out, n, 16);
        }
        cat(out, big ? " KHZ" : "k", 16);
    }
}

int fx_knob_value(int t, const fxknob_t *d)
{
    return d->track ? synth_param(t, d->id) : synth_fx(d->id);
}

void fx_text(int k, int v, char *out, int big)
{
    out[0] = 0;
    if ((k == -4 || k == -11 || k == -12) && v == 0) {   /* the duck, the drive, the comp: OFF, or how much */
        scopy(out, "OFF", 16);
    } else if (k == -1 - (FX_VEL - FX_REV)) {   /* (17 Dec) the track's velocity: how much, or all at 100 */
        if (!v) {
            scopy(out, big ? "ALL AT 100" : "FIX", 16);
        } else {
            fmt_int(out, (v * 100 + 63) / 127);
            cat(out, "%", 16);
        }
    } else if (k == -5 || k == -6 || k == -8) {  /* a shelf, the bell: +-12 dB */
        int d10 = (v - 64) * 120 / 63;
        char n[8];
        if (!d10) {
            scopy(out, big ? "FLAT" : "0", 16);
        } else {
            scopy(out, d10 > 0 ? "+" : "-", 16);
            d10 = d10 < 0 ? -d10 : d10;
            fmt_int(n, d10 / 10);
            cat(out, n, 16);
            cat(out, ".", 16);
            fmt_int(n, d10 % 10);
            cat(out, n, 16);
            cat(out, big ? " DB" : "", 16);
        }
    } else if (k == -7) {                        /* the bell's frequency: 150 Hz x 2^(v x 11 / 256) */
        hz_text(out, (150 * exp2_q16(v * 2816)) >> 16, big);
    } else if (k == -9) {                        /* the low cut: off, or 20 Hz x 2^(v x 11 / 256) */
        if (!v)
            scopy(out, "OFF", 16);
        else
            hz_text(out, (20 * exp2_q16(v * 2816)) >> 16, big);
    } else if (k == -10) {                       /* the high cut: 500 Hz x 2^(v x 10 / 256), or off */
        if (v >= 127)
            scopy(out, "OFF", 16);
        else
            hz_text(out, (500 * exp2_q16(v * 2560)) >> 16, big);
    } else if (k == FXG_SCSRC) {                 /* the sidechain's source: the kick, or a track */
        if (!v) {
            scopy(out, "KICK", 16);
        } else {
            char n[4];
            scopy(out, big ? TRACK_NAME[(v - 1) & 7] : "T", 16);
            if (!big) {
                fmt_int(n, v);
                cat(out, n, 16);
            }
        }
    } else if (k == FXG_MTYPE) {
        scopy(out, v ? "FLANGER" : "CHORUS", 16);
        if (!big)
            out[v ? 5 : 6] = 0;                  /* (FLANG / CHORU: the column's 5) */
    } else if (k == FXG_MRATE) {                 /* 0.05 Hz + v^2 x 7.95 / 127^2 */
        int32_t h100 = 5 + v * v * 795 / 16129;
        char n[8];
        fmt_int(out, (int)(h100 / 100));
        cat(out, ".", 16);
        fmt_int(n, (int)(h100 % 100 / 10));
        cat(out, n, 16);
        if (h100 < 100) {
            fmt_int(n, (int)(h100 % 10));
            cat(out, n, 16);
        }
        cat(out, big ? " HZ" : "", 16);
    } else if (k == FXG_SCREL) {                 /* its release: 30 ms x 2^(v / 25.6) */
        fmt_int(out, (int)((30 * exp2_q16(v * 2560)) >> 16));
        cat(out, big ? " ms RELEASE" : "ms", 16);
    } else if (k == -3) {                               /* the pan: L 50 / C / R 50 (big: 50% LEFT / CENTRE / 50% RIGHT) */
        int d = v < 64 ? (64 - v) * 100 / 64 : (v - 64) * 100 / 63;
        if (v == 64) {
            scopy(out, big ? "CENTRE" : "C", 16);
        } else if (big) {
            fmt_int(out, d);
            cat(out, v < 64 ? "% LEFT" : "% RIGHT", 16);
        } else {
            char n[8];
            scopy(out, v < 64 ? "L" : "R", 16);
            fmt_int(n, d);
            cat(out, n, 16);
        }
    } else if (k == FXG_SIZE) {                         /* the reverb's RT60: 0.5 s x 2^(SIZE / 30) */
        int32_t t10 = (int32_t)(((int64_t)exp2_q16(v * 65536 / 30) * 5 + 32768) >> 16);
        fmt_tenths(out, t10);
        cat(out, big ? " s DECAY" : "s", 16);
    } else if (k == FXG_TIME) {
        scopy(out, FX_TIME_NAME[v % FX_NTIMES], 16);
    } else if (k == FXG_COMP && v == 0) {
        scopy(out, "OFF", 16);
    } else if (k == FXG_TONE && big) {
        fmt_int(out, v * 100 / 127);
        cat(out, v < 50 ? "% DARK" : v > 90 ? "% BRIGHT" : "%", 16);
    } else {
        fmt_int(out, v * 100 / 127);
        cat(out, "%", 16);
    }
}

static const pdesc_t *knob_param(int k)
{
    const ppage_t *pg = synth_page(APP.sel, APP.page == PG_SOUND ? APP.sound_page : 0);
    const pdesc_t *d = &pg->p[k & 7];
    return d->label ? d : 0;
}

static void select_track(int t)
{
    t = lp_clamp(t, 0, LP_NTRK - 1);
    if (t != APP.sel) {                          /* the spec: switching tracks closes the current recording */
        const track_lp_t *cur = &LP.t[APP.sel];
        if (cur->state == TS_ARMED || cur->state == TS_REC || (cur->state == TS_PLAY && cur->od))
            push(OP_ENDREC, APP.sel, 0, 0);
    }
    if (t != APP.sel) {
        APP.sel_at = APP.now | 1u;
        APP.sel = (uint8_t)t;
        APP.st_view = 0;
        if (APP.page == PG_STEPS)
            steps_none();
    }
    if (APP.sound_page >= synth_npages(APP.sel))
        APP.sound_page = 0;
    APP.dirty = 1;
}

static void set_quant(int t, int on, int grid, int str)
{
    push(OP_QUANT, t, (on ? 1 : 0) | grid << 1, str);
}

static void session_pad(int s);
static void ask_answer(int yes);
static void settings_changed(void);
static void copy_pad(int d);

/* ---------------------------------------------------------------- init --- */
void loupe_init(void)
{
    lp_memset(&APP, 0, sizeof APP);
    q_head = q_tail = 0;
    looper_init();
    synth_init();
    arp_init();
    APP.met_level = 90;
    APP.vel_keys = APP.vel_pads = VC_NORMAL;     /* (17 Dec; the device settings below may change them) */
    APP.vel_fixed = 100;
    APP.pedal_on = 1;
    APP.pad_min = PAD_MIN_DEF;
    lp_take_bars = LP_MAXBARS;
    APP.ch_vel = CH_VEL_DEF;
    APP.scale = SC_OFF;
    APP.pop_frac = -1;
    {                                            /* the device's settings (theme, clock, master volume) */
        settings_t st;
        if (settings_load(&st)) {
            APP.theme = (uint8_t)(st.theme % LP_NTHEMES);
            looper_set_clock(st.clock_src == CLK_TRS && (caps & LP_CAP_NO_TRS_IN) ? CLK_INT : st.clock_src);
            if (st.master <= 127)
                synth_set_fx(FXG_MASTER, st.master);
            APP.usb_click = st.usb_click;
            synth_set_usb_click(st.usb_click);
            APP.vel_keys = st.vel_keys;
            APP.vel_pads = st.vel_pads;
            APP.vel_fixed = st.vel_fixed;
            APP.pedal_on = st.pedal_on;
            APP.pad_min = st.pad_min;
            lp_take_bars = st.take_bars;
            APP.ch_vel = st.ch_vel;
            APP.start_slot = st.start_slot;
        } else {
            APP.start_slot = -1;
        }
    }
    upatch_load();                               /* the user patch bank (none yet: all empty) */
    session_info(LP_AUTO_SLOT, &APP.auto_info);  /* (17 Dec) the last jam kept, if any (told of after the start screen) */
    APP.auto_told = !APP.auto_info.used || !APP.auto_info.loops;
    {
        int t;
        for (t = 0; t < LP_NTRK; t++)            /* the BASS track's bass (or a bass anywhere) an octave down */
            APP.oct[t] = (int8_t)-synth_bass(t);
    }
    APP.dirty = 1;
    APP.sel = 0;
    APP.load_slot = APP.cur_slot = APP.load_setup = -1;
    APP.hold_trk = -1;
    APP.st_arm = -1;
    APP.st_bars = 1;
    susp_req = susp_ack = 0;
    APP.start_told = 1;
    if (APP.start_slot == START_JAM) {           /* (22 Dec) where it left off: the last jam, if one is kept */
        if (APP.auto_info.used) {
            APP.load_slot = LP_AUTO_SLOT;
            APP.starting = 1;
            APP.auto_told = 1;                   /* (no word of it being kept: it's back) */
            susp_req = 1;
        }
    } else if (APP.start_slot >= 0) {            /* (22 Dec) the slot to start with: loaded as LOAD does it */
        slot_info_t si;
        session_info(APP.start_slot, &si);
        if (si.used) {
            APP.load_slot = APP.start_slot;
            APP.starting = 1;
            susp_req = 1;
        }
    }
}

/* -------------------------------------------------------------- inputs --- */
static uint8_t key_track[128];
static uint8_t ext_held[128];        /* outside note -> the note it played + 1 (a track change between on and off) */

/* the keys over a kit (5 Dec: every one of the 16 sounds on the keys). Two layouts, octave about (the lowest A, the
 * next B, then A again; OCT moves them), each a sound per key of the octave, C first:
 * a kit (the sounds' roles, drums.inc): A as it was: C kick, C# rim, D snare, D# clap, E snare 2, F low tom, F# closed
 *   hat, G mid tom, G# shaker, A high tom, A# open hat, B crash; B the same but for General MIDI's places of the other
 *   four: C kick 2, D# clave, E conga, G# cowbell;
 * PERC: A General MIDI's hand percussion octave: C bongo hi, C# bongo lo, D conga hi, D# clap, E conga lo, F timbal hi,
 *   F# timbal lo, G agogo hi, G# agogo lo, A shaker, A# tambourine, B cowbell; B with D# clave, E woodblock, G splash,
 *   A triangle */
/* (9 Dec, Marius) the drum layout: the toms as General MIDI has them, F a floor tom, G A B the low, mid and high
 * toms (both octaves); the crash on the second octave's C#, by kick 2. PERC's first octave: the shaker's two strokes
 * on F# (forward, hard) and G# (back, soft), the low timbal on A */
enum { PK_SHAKE_HARD = 16, PK_SHAKE_SOFT, PK_SHAKER = 9 };   /* (PERC's shaker: slot 9; velocity 75 and up forward) */
static const uint8_t DRUM_KEYS[2][12] = {{0, 8, 1, 2, 14, 15, 3, 5, 11, 6, 4, 7}, {13, 12, 1, 10, 14, 15, 3, 5, 9, 6, 4, 7}};
static const uint8_t PERC_KEYS[2][12] = {{3, 2, 1, 15, 0, 5, PK_SHAKE_HARD, 14, PK_SHAKE_SOFT, 4, 10, 6},
                                         {3, 2, 1, 7, 8, 5, 4, 12, 13, 11, 10, 6}};

static int drum_key(int t, int pc, int layout)
{
    int k = (synth_kit_hand(t) ? PERC_KEYS : DRUM_KEYS)[layout & 1][pc % 12];
    return 36 + (k >= PK_SHAKE_HARD ? PK_SHAKER : k);
}

static int drum_vel(int t, int pc, int layout, int vel)   /* a shaker stroke's key: that stroke at any velocity */
{
    int k = synth_kit_hand(t) ? PERC_KEYS[layout & 1][pc % 12] : 0;
    return k == PK_SHAKE_HARD ? (vel < 75 ? 75 : vel) : k == PK_SHAKE_SOFT ? (vel > 74 ? 74 : vel) : vel;
}

/* (17 Dec) the velocity curves of the keys and the pads (GLOBE page 2): NORMAL as played, SOFT louder for a lighter
 * touch, HARD the reverse (half of a square law: the middle 64 plays 48, or 80), FIXED always the same */
static int vel_curve(int curve, int v)
{
    int r;
    v = lp_clamp(v, 1, 127);
    switch (curve) {
    case VC_SOFT:
        r = 127 - v;
        return lp_clamp(127 - (r * r / 127 + r) / 2, 1, 127);
    case VC_HARD:
        return lp_clamp((v * v / 127 + v) / 2, 1, 127);
    case VC_FIXED:
        return lp_clamp(APP.vel_fixed, 1, 127);
    default:
        return v;
    }
}

/* (17 Dec) the scale the keys keep to (GLOBE page 2; the song's): a note outside it plays the nearest one inside
 * (half way between two: the lower). Bit i: i semitones above the root */
static const uint16_t SCALE_MASK[SC_COUNT] = {0xFFF, 0xAB5, 0x5AD, 0x6AD, 0x6B5, 0x9AD, 0x295, 0x4A9, 0x4E9};
static int scale_note(int t, int n)
{
    int d;
    uint32_t m;
    if (APP.scale == SC_OFF || APP.scale >= SC_COUNT || synth_engine(t) == ENG_DRUMS)
        return n;
    m = SCALE_MASK[APP.scale];
    for (d = 0; d < 7; d++) {                    /* the nearest, the lower first */
        if (m >> ((n - d - APP.sroot + 120) % 12) & 1u)
            return lp_clamp(n - d, 0, 127);
        if (m >> ((n + d - APP.sroot + 120) % 12) & 1u)
            return lp_clamp(n + d, 0, 127);
    }
    return n;
}

static int key_vel(int index, int vel)
{
    vel = vel_curve(APP.vel_keys, vel);
    return synth_engine(APP.sel) == ENG_DRUMS ? drum_vel(APP.sel, index % 12, index / 12 + APP.oct[APP.sel], vel) : vel;
}

static int key_note(int index)
{
    if (synth_engine(APP.sel) == ENG_DRUMS)
        return drum_key(APP.sel, index % 12, index / 12 + APP.oct[APP.sel]);
    return scale_note(APP.sel, lp_clamp(LP_KEY_LOW + APP.oct[APP.sel] * 12 + index, 0, 127));
}

/* (17 Dec) a note the sustain pedal holds: its key let go while the pedal was down; its track + 1 (0 none). It ends
 * when the pedal comes up, or before the same note sounds again. A loop records the note as long as the pedal held it */
static uint8_t sus_note[128];

static void play_one(int note, int vel, int down)
{
    if (down && sus_note[note]) {                /* held by the pedal: ended, then struck again */
        push(OP_NOTE, sus_note[note] - 1, note, 0);
        sus_note[note] = 0;
    }
    if (!down)
        steps_up(note);
    if (!down && APP.pedal && synth_engine(key_track[note]) != ENG_DRUMS) {
        sus_note[note] = (uint8_t)(key_track[note] + 1);
        return;
    }
    if (down) {
        key_track[note] = APP.sel;
        steps_put(note, lp_clamp(vel, 1, 127));
        push(OP_NOTE, APP.sel, note, lp_clamp(vel, 1, 127));
        if (synth_engine(APP.sel) == ENG_DRUMS) {
            synth_set_edit_slot(APP.sel, (note - 36) & 15);   /* the SOUND page follows the drum played */
            APP.dirty = 1;
        }
    } else {
        push(OP_NOTE, key_track[note], note, 0);
    }
}

/* (21 Dec) chords: a key (a pad in PLAY, a note from MIDI in) plays a chord on the selected track. Its notes go on
 * as notes (recorded, arpeggiated, sent to an External synth), and letting the key go ends the notes it played, even
 * when the chord changed meanwhile. A note two held chords share is struck again by the second (22 Dec the pads, 23 Dec
 * the keys too, Marius: played legato, every chord attacks whole) and ends when both let go (ch_ref) */
const char *const CHORD_NAME[CM_COUNT] = {"OFF", "LEARNED", "SCALE TRIADS", "SCALE SEVENTHS", "MAJOR", "MINOR",
                                          "SEVENTH", "MAJOR 7", "MINOR 7", "SUS 2", "SUS 4", "DIMINISHED",
                                          "AUGMENTED", "POWER (5)", "ADD 9", "MINOR 9"};
static const uint8_t CH_TYPE[CM_COUNT - CM_MAJ][6] = {   /* a count, then semitones above the root */
    {3, 0, 4, 7}, {3, 0, 3, 7}, {4, 0, 4, 7, 10}, {4, 0, 4, 7, 11}, {4, 0, 3, 7, 10}, {3, 0, 2, 7}, {3, 0, 5, 7},
    {3, 0, 3, 6}, {3, 0, 4, 8}, {3, 0, 7, 12}, {4, 0, 4, 7, 14}, {5, 0, 3, 7, 10, 14}};
typedef struct { uint8_t on, root, pad, n, note[CH_MAX + 1]; } chord_held_t;   /* pad: a chord pad's + 1 */
static chord_held_t ch_held[16];
static uint8_t ch_ref[128];

/* the notes of a chord setting from a root (and their velocities; 0: a plain note) */
static int chord_build(const chord_set_t *c, int root, int vel, uint8_t *nt, uint8_t *vv)
{
    int iv[CH_MAX + 1], n = 0, i, j, k;
    if (c->mode == CM_OFF || c->mode >= CM_COUNT)
        return 0;
    if (c->mode == CM_LEARNED) {
        const chord_lrn_t *l = &APP.lchord[c->slot % CH_SLOTS];
        if (!l->n)
            return 0;
        for (n = 0; n < l->n && n < CH_MAX; n++)
            iv[n] = l->iv[n];
    } else if (c->mode == CM_SCALE3 || c->mode == CM_SCALE4) {   /* thirds stacked in the song's scale */
        uint32_t m = APP.scale == SC_OFF || APP.scale == SC_PENTA || APP.scale >= SC_COUNT ? SCALE_MASK[SC_MAJOR]
                   : APP.scale == SC_PENTAM || APP.scale == SC_BLUES ? SCALE_MASK[SC_MINOR] : SCALE_MASK[APP.scale];
        int want = c->mode == CM_SCALE3 ? 3 : 4, step = 0, x;
        for (k = 0; k < 7 && !(m >> ((root - k - APP.sroot + 120) % 12) & 1u); k++)
            ;
        root -= k;                               /* (a note outside the scale: the one under it) */
        iv[n++] = 0;
        for (x = root + 1; n < want && x < root + 24; x++)
            if (m >> ((x - APP.sroot + 120) % 12) & 1u && ++step % 2 == 0)
                iv[n++] = x - root;
    } else {
        const uint8_t *ty = CH_TYPE[c->mode - CM_MAJ];
        for (n = 0; n < ty[0]; n++)
            iv[n] = ty[1 + n];
    }
    for (k = 0; k < c->inv && k < n - 1; k++) {  /* an inversion: the lowest note up an octave, k times */
        int a = iv[0];
        for (i = 1; i < n; i++)
            iv[i - 1] = iv[i];
        iv[n - 1] = a + 12;
        for (i = n - 1; i > 0 && iv[i] < iv[i - 1]; i--) {   /* (kept in order) */
            j = iv[i]; iv[i] = iv[i - 1]; iv[i - 1] = j;
        }
    }
    k = 0;
    if (c->bass && root >= 12) {                 /* the root an octave under the chord */
        nt[k] = (uint8_t)(root - 12);
        vv[k++] = (uint8_t)vel;
    }
    for (i = 0; i < n; i++) {
        int x = root + iv[i];
        if (x < 0 || x > 127)
            continue;
        nt[k] = (uint8_t)x;
        vv[k++] = (uint8_t)vel;                  /* (every note as hard as the key) */
    }
    return k;
}

/* the chord a key plays on track t */
static int chord_notes(int t, int root, int vel, uint8_t *nt, uint8_t *vv)
{
    return synth_engine(t) == ENG_DRUMS ? 0 : chord_build(&APP.chord[t], root, vel, nt, vv);
}

int app_chord_vel(void)                          /* the chord pads' velocity: APP.ch_vel percent */
{
    return lp_clamp((APP.ch_vel * 127 + 50) / 100, 1, 127);
}

/* a chord pad: its learned chord's notes as played, at their pitch (moved by the octave buttons since) */
static int pad_chord_notes(int t, int slot, int vel, uint8_t *nt, uint8_t *vv)
{
    const chord_lrn_t *l = &APP.lchord[slot % CH_SLOTS];
    int i, k = 0, low = l->base + (APP.oct[t] - l->boct) * 12;
    for (i = 0; i < l->n && i < CH_MAX; i++) {
        int x = low + l->iv[i];
        if (x < 0 || x > 127)
            continue;
        nt[k] = (uint8_t)x;
        vv[k++] = (uint8_t)vel;                  /* (22 Dec: every note as hard as the pad) */
    }
    return k;
}

int app_pad_chord_notes(int t, int slot, uint8_t *nt)
{
    uint8_t vv[CH_MAX + 1];
    return t >= 0 && t < LP_NTRK ? pad_chord_notes(t, slot, 100, nt, vv) : 0;
}

/* the notes of a held chord (a key's or a pad's) on; off when the last chord holding each lets go */
static chord_held_t *chord_on(int root, int pad, const uint8_t *nt, const uint8_t *vv, int n)
{
    chord_held_t *h = 0;
    int i;
    for (i = 0; i < 16 && !h; i++)
        if (!ch_held[i].on)
            h = &ch_held[i];
    if (!h)
        return 0;
    h->on = 1;
    h->root = (uint8_t)root;
    h->pad = (uint8_t)pad;
    h->n = 0;
    for (i = 0; i < n; i++) {
        if (ch_ref[nt[i]]++)
            play_one(nt[i], 0, 0);
        play_one(nt[i], vv[i], 1);
        h->note[h->n++] = nt[i];
    }
    return h;
}

static void chord_off(chord_held_t *h)
{
    int k;
    for (k = 0; k < h->n; k++) {
        int x = h->note[k];
        if (ch_ref[x] && --ch_ref[x] == 0)
            play_one(x, 0, 0);
    }
    h->on = 0;
}

/* a pad in CHORDS: learned chord 1 bottom left (as PLAY's sounds), 9 top left. It plays on the selected track; the
 * keys stay as they are (their chord, their learned chord) */
static int chord_pad_slot(int i)
{
    return i < 8 ? i + 8 : i - 8;
}

static int chords_open(void)                     /* the chords page (SHIFT + ARP twice) is up: the pads are its chords */
{
    return APP.page == PG_ARP && APP.apage;
}

static void chord_pad(int i, int vel, int down)
{
    int t = APP.sel, slot = chord_pad_slot(i), n, k;
    uint8_t nt[CH_MAX + 1], vv[CH_MAX + 1];
    char m[40], d[4];
    if (!down)
        return;                                  /* (its release: loupe_pad, whatever the pads do by then) */
    if (synth_engine(t) == ENG_DRUMS) {
        toast("CHORDS: NOT ON A DRUM TRACK");
        return;
    }
    n = pad_chord_notes(t, slot, vel, nt, vv);
    if (chords_open())
        APP.dirty = 1;
    if (!n && chords_open())                     /* (its page says it is empty) */
        return;
    if (!n) {
        fmt_int(d, slot + 1);
        scopy(m, "CHORD ", sizeof m);
        cat(m, d, sizeof m);
        cat(m, ": SHIFT + PAD TO SET", sizeof m);
        toast(m);
        return;
    }
    for (k = 0; k < 16; k++)                     /* (already held: ended first) */
        if (ch_held[k].on && ch_held[k].pad == i + 1)
            chord_off(&ch_held[k]);
    chord_on(nt[0], i + 1, nt, vv, n);
    APP.ch_lastpad[t] = (uint8_t)(slot + 1);
    jam_touch = 1;
}

/* (2 Jan, Marius: all the chords on one page) the pad in hand there: is its chord one the knobs make? Then they start
 * from it; else from a major chord on the song's key */
static void chord_take(int slot)
{
    const chord_lrn_t *l = &APP.lchord[slot % CH_SLOTS];
    chord_set_t c = {0, 0, 0, 0};
    uint8_t nt[CH_MAX + 1], vv[CH_MAX + 1];
    int b, m, v, i, n;
    APP.ce_slot = (uint8_t)(slot % CH_SLOTS);
    APP.ce_known = 0;
    APP.ce_type = CM_MAJ;
    APP.ce_root = (uint8_t)(APP.scale != SC_OFF ? APP.sroot % 12 : 0);
    APP.ce_inv = APP.ce_bass = 0;
    APP.ce_oct = 0;
    for (b = 0; b < 2 && l->n; b++)
        for (m = CM_MAJ; m < CM_COUNT; m++)
            for (v = 0; v < CH_TYPE[m - CM_MAJ][0]; v++) {
                c.mode = (uint8_t)m;
                c.inv = (uint8_t)v;
                c.bass = (uint8_t)b;
                n = chord_build(&c, 60, 100, nt, vv);
                for (i = 0; n == l->n && i < n && nt[i] - nt[0] == l->iv[i]; i++)
                    ;
                if (n == l->n && i == n && v < 4) {
                    int r = 60 + l->base - nt[0] - LP_KEY_LOW - 12 - l->boct * 12 + 24;   /* (from 2 octaves under) */
                    if (r < 0 || r >= 60)
                        return;
                    APP.ce_known = 1;
                    APP.ce_type = (uint8_t)m;
                    APP.ce_inv = (uint8_t)v;
                    APP.ce_bass = (uint8_t)b;
                    APP.ce_root = (uint8_t)(r % 12);
                    APP.ce_oct = (int8_t)(r / 12 - 2);
                    return;
                }
            }
}

/* the keys play the chord of the pad in hand, from each key: one the knobs make from its root, one played from its
 * lowest note */
static void keys_take(int t)
{
    chord_set_t *c = &APP.chord[t];
    c->slot = APP.ce_slot;
    c->mode = (uint8_t)(APP.ce_known ? APP.ce_type : CM_LEARNED);
    c->inv = (uint8_t)(APP.ce_known ? APP.ce_inv : 0);
    c->bass = (uint8_t)(APP.ce_known ? APP.ce_bass : 0);
}

int app_keys_chord(int t)                        /* what the keys play: 0 a note, 1 a pad's chord, 2, 3 the scale's */
{
    int m = APP.chord[t].mode;
    return m == CM_OFF || m >= CM_COUNT ? 0 : m == CM_SCALE3 ? 2 : m == CM_SCALE4 ? 3 : 1;
}

/* another pad in hand, on the page (the keys go with it when they play the pad's chord; so does learning) */
static void chord_pick(int t, int slot)
{
    chord_take(slot);
    if (app_keys_chord(t) == 1)
        keys_take(t);
    if (APP.ch_learn == t + 1)
        APP.ch_lslot = APP.ce_slot;
    APP.ch_lastpad[t] = (uint8_t)(APP.ce_slot + 1);
}

/* the knobs' chord into the pad (no longer waiting for one from the keys) */
static void pad_edit_store(int t)
{
    chord_lrn_t *l = &APP.lchord[APP.ce_slot % CH_SLOTS];
    chord_set_t c = {APP.ce_type, APP.ce_inv, APP.ce_bass, 0};
    uint8_t nt[CH_MAX + 1], vv[CH_MAX + 1];
    int root = LP_KEY_LOW + 12 + (APP.oct[t] + APP.ce_oct) * 12 + APP.ce_root, i, n;
    while (root < 12)
        root += 12;
    while (root > 100)
        root -= 12;
    n = chord_build(&c, root, 100, nt, vv);
    if (n > CH_MAX)
        n = CH_MAX;
    l->n = (uint8_t)n;
    l->base = nt[0];
    l->boct = APP.oct[t];
    for (i = 0; i < CH_MAX; i++)
        l->iv[i] = (uint8_t)(i < n ? nt[i] - nt[0] : 0);
    APP.ce_known = 1;
    APP.ch_learn = 0;
    APP.ch_lpad = 0;
    APP.ch_lastpad[t] = (uint8_t)(APP.ce_slot + 1);
    if (app_keys_chord(t) == 1)
        keys_take(t);
}

void app_pad_edit_test(int t, int open)          /* the host tests: store the knobs' chord, or read the pad's back */
{
    if (open)
        chord_take(APP.ce_slot);
    else
        pad_edit_store(t);
}

/* knobs 2 to 5: the chord, its root (rs: semitones), the inversion, the root an octave under it */
static void pad_edit_knob(int t, int k, int d1, int rs)
{
    if (APP.ce_known) {                          /* (none yet: the first click puts the one shown in) */
        if (k == 1) {
            APP.ce_type = (uint8_t)lp_clamp(APP.ce_type + d1, CM_MAJ, CM_COUNT - 1);
        } else if (k == 2) {
            int r = lp_clamp((APP.ce_oct + 2) * 12 + APP.ce_root + rs, 0, 59);
            APP.ce_root = (uint8_t)(r % 12);
            APP.ce_oct = (int8_t)(r / 12 - 2);
        } else if (k == 3) {
            APP.ce_inv = (uint8_t)lp_clamp(APP.ce_inv + d1, 0, 3);
        } else {
            APP.ce_bass = d1 > 0;
        }
        if (APP.ce_inv > CH_TYPE[APP.ce_type - CM_MAJ][0] - 1)   /* (a triad: up to the 2nd) */
            APP.ce_inv = (uint8_t)(CH_TYPE[APP.ce_type - CM_MAJ][0] - 1);
    }
    pad_edit_store(t);
}

/* the chords page, from the ARP page (SHIFT + ARP again) or a chord pad (SHIFT + it): the page to go back to */
static void chords_show(int slot, int back, int aback)
{
    APP.ce_back = (uint8_t)back;
    APP.ce_aback = (uint8_t)aback;
    APP.page = PG_ARP;
    APP.apage = 1;
    chord_take(slot);
    APP.dirty = 1;
}

static void chords_close(void)
{
    if (!chords_open())
        return;
    APP.page = APP.ce_back;
    APP.apage = 0;
    if (APP.ce_back == PG_ARP)
        APP.apage = APP.ce_aback;
    APP.ch_learn = 0;
    APP.dirty = 1;
}

static void chord_wait(int t, int pad)           /* the next chord played on the keys goes into the pad in hand */
{
    APP.ch_learn = (uint8_t)(t + 1);
    APP.ch_lslot = APP.ce_slot;
    APP.ch_lpad = (uint8_t)pad;
    APP.ch_ln = APP.ch_ldown = 0;
    APP.dirty = 1;
}

/* SHIFT + a chord pad: learn into it (the next chord played on the keys, or one picked with the knobs on the chords
 * page, which opens, and closes once a chord is played); again: cancelled */
static void chord_pad_learn(int i)
{
    int t = APP.sel, slot = chord_pad_slot(i), was = chords_open();
    if (synth_engine(t) == ENG_DRUMS) {
        toast("CHORDS: NOT ON A DRUM TRACK");
        return;
    }
    if (APP.ch_learn == t + 1 && APP.ch_lslot == slot) {
        if (APP.ch_lpad)
            chords_close();
        APP.ch_learn = 0;
        APP.ch_lpad = 0;
        toast("LEARNING CANCELLED");
        return;
    }
    if (was)
        chord_pick(t, slot);
    else
        chords_show(slot, APP.page, APP.apage);
    chord_wait(t, was ? APP.ch_lpad && APP.ch_learn : 1);
}

/* a pad while it plays chords: SHIFT + it learns; on the chords page it is the one in hand from then on */
static void chords_pad(int i, int down)
{
    if (down && APP.shift) {
        APP.shift_used = 1;                      /* (a tapped SHIFT: spent) */
        if (!APP.shift_held)
            APP.shift = 0;
        chord_pad_learn(i);
        return;
    }
    if (down && chords_open() && synth_engine(APP.sel) != ENG_DRUMS)
        chord_pick(APP.sel, chord_pad_slot(i));
    chord_pad(i, down ? app_chord_vel() : 0, down);   /* (22 Dec: always the same, not the touch) */
}

int app_chord_notes(int t, int root, uint8_t *nt)
{
    uint8_t vv[CH_MAX + 1];
    return t >= 0 && t < LP_NTRK ? chord_notes(t, root, 100, nt, vv) : 0;
}

/* learning: the notes of the next chord played, kept when the last key comes up */
static void chord_learn(int note, int down)
{
    int i, j;
    if (down) {
        APP.ch_ldown++;
        for (i = 0; i < APP.ch_ln && APP.ch_lnote[i] != note; i++)
            ;
        if (i == APP.ch_ln && APP.ch_ln < CH_MAX)
            APP.ch_lnote[APP.ch_ln++] = (uint8_t)note;
        return;
    }
    if (APP.ch_ldown)
        APP.ch_ldown--;
    if (APP.ch_ldown || !APP.ch_ln)
        return;
    {
        int lt = (APP.ch_learn - 1) % LP_NTRK;
        chord_set_t *c = &APP.chord[lt];
        chord_lrn_t *l = &APP.lchord[APP.ch_lslot % CH_SLOTS];
        char b[28], n[4];
        for (i = 1; i < APP.ch_ln; i++)          /* lowest first */
            for (j = i; j > 0 && APP.ch_lnote[j] < APP.ch_lnote[j - 1]; j--) {
                uint8_t x = APP.ch_lnote[j];
                APP.ch_lnote[j] = APP.ch_lnote[j - 1];
                APP.ch_lnote[j - 1] = x;
            }
        l->n = APP.ch_ln;
        l->base = APP.ch_lnote[0];
        l->boct = APP.oct[lt];
        for (i = 0; i < CH_MAX; i++)
            l->iv[i] = (uint8_t)(i < APP.ch_ln ? APP.ch_lnote[i] - APP.ch_lnote[0] : 0);
        APP.ch_learn = 0;
        if (APP.ch_lpad)                         /* (from a pad: the page done) */
            chords_close();
        APP.ch_lpad = 0;
        chord_take(APP.ch_lslot);
        if (app_keys_chord(lt) == 1 && c->slot == APP.ce_slot)   /* (the keys as they were, unless they play this pad's) */
            keys_take(lt);
        APP.ch_lastpad[lt] = (uint8_t)(APP.ce_slot + 1);
        jam_touch = 1;
        fmt_int(n, APP.ch_lslot % CH_SLOTS + 1);
        scopy(b, "CHORD ", sizeof b);
        cat(b, n, sizeof b);
        cat(b, " LEARNED: ", sizeof b);
        fmt_int(n, APP.ch_ln);
        cat(b, n, sizeof b);
        cat(b, APP.ch_ln == 1 ? " NOTE" : " NOTES", sizeof b);
        toast(b);
        APP.dirty = 1;
    }
}

static void play_note(int note, int vel, int down)
{
    int t = APP.sel, i, n;
    if (APP.ch_learn == t + 1 && synth_engine(t) != ENG_DRUMS) {   /* learning: as played, and kept */
        chord_learn(note, down);
        play_one(note, vel, down);
        return;
    }
    if (down) {
        uint8_t nt[CH_MAX + 1], vv[CH_MAX + 1];
        n = chord_notes(t, note, vel, nt, vv);
        if (n <= 0 || !chord_on(note, 0, nt, vv, n)) {
            play_one(note, vel, 1);
            return;
        }
        APP.ch_root[t] = (uint8_t)(note + 1);
        APP.ch_lastpad[t] = 0;
        if (chords_open())
            APP.dirty = 1;
        return;
    }
    for (i = 0; i < 16; i++)
        if (ch_held[i].on && !ch_held[i].pad && ch_held[i].root == note) {
            chord_off(&ch_held[i]);
            return;
        }
    play_one(note, vel, 0);
}

static uint8_t pedal_relearn;

int loupe_pedal_relearn(void)
{
    int r = pedal_relearn;
    pedal_relearn = 0;
    return r;
}

/* (17 Dec) the sustain pedal (the keyboard's jack, or CC 64 from MIDI in) */
void loupe_pedal(int down)
{
    int n;
    down = down && APP.pedal_on;
    if (down == APP.pedal)
        return;
    APP.pedal = (uint8_t)down;
    if (!down)
        for (n = 0; n < 128; n++)
            if (sus_note[n]) {
                push(OP_NOTE, sus_note[n] - 1, n, 0);
                sus_note[n] = 0;
            }
    if (APP.page == PG_GLOBAL)
        APP.dirty = 1;
}

void loupe_splash(void)
{
    APP.splash = 1;
    APP.splash_t0 = 0;
    APP.splash_ms = 0;
    APP.splash_eat = 0;
    APP.dirty = 1;
}

/* an input while the start screen is on ends it and is dropped, and so is that press's release */
enum { SPL_KEY = 1, SPL_PAD, SPL_BTN };
static int splash_input(int kind, int i, int down)
{
    if (APP.splash) {
        if (down) {
            APP.splash = 0;
            APP.splash_eat = (uint8_t)kind;
            APP.splash_eat_i = (uint8_t)i;
            APP.dirty = 1;
        }
        return 1;
    }
    if (APP.splash_eat == kind && APP.splash_eat_i == i) {
        if (!down)
            APP.splash_eat = 0;
        return 1;
    }
    return 0;
}

void loupe_key(int index, int vel, int down)
{
    static uint8_t held[LP_NKEYS];               /* the note each key pressed (+1), so its release ends that note even
                                                  * when OCT, the kit or the track moved while it was held */
    if (index < 0 || index >= LP_NKEYS || splash_input(SPL_KEY, index, down))
        return;
    APP.input_at = APP.now;                      /* (17 Dec: the last jam waits for a rest) */
    if (down) {
        int n = key_note(index);
        held[index] = (uint8_t)(n + 1);
        play_note(n, key_vel(index, vel), 1);
    } else {
        play_note(held[index] ? held[index] - 1 : key_note(index), vel, 0);
        held[index] = 0;
    }
}

/* a top pad: the track selected, or (selected) its record button */
static void track_tap(int i)
{
    if (i != APP.sel)
        select_track(i);
    else if (APP.sel_at && APP.now - (APP.sel_at & ~1u) < 60u)    /* (| 1 only marks it set: the same ms counts) */
        ;                                        /* a second hit within 60 ms of selecting: a bounce (5 Dec: 300 ms;
                                                  * 12 Dec: a quick double tap, select and record, must record) */
    else
        push(OP_REC, i, 0, 0);
}

/* ---------------------------------------------------------------- scenes --- */
static void scene_msg(const char *a, int n, const char *b)
{
    char m[40], d[8];
    m[0] = 0;
    cat(m, a, (int)sizeof m);
    fmt_int(d, n);
    cat(m, d, (int)sizeof m);
    cat(m, b, (int)sizeof m);
    toast(m);
}

/* (23 Dec, for the messages) the track's loop would be copied to another scene (as scene_copy) */
static int copyable(int t)
{
    return LP.t[t].state == TS_PLAY && looper_has_loop(&LP.t[t]);
}

/* ... these tracks (bits) are all on scene s */
static int all_on(uint8_t m, int s)
{
    int t;
    for (t = 0; t < LP_NTRK; t++)
        if ((m >> t & 1) && LP.sc[t].cur != s)
            return 0;
    return 1;
}

/* a scene pad tapped: the scene launched (at the phrase's end); SHIFT: an empty one as a copy of what plays; the one
 * waiting tapped again: not */
static void scene_tap(int s)
{
    int sh = APP.shift, stopped = LP.xport == XP_STOPPED, there = !stopped && all_on(0xFF, s), t, n = 0;
    if (sh) {
        APP.shift_used = 1;
        if (!APP.shift_held)
            APP.shift = 0;
        if (looper_scene_used(s)) {
            scene_msg("SCENE ", s + 1, " ISN'T EMPTY");
            return;
        }
        for (t = 0; t < LP_NTRK; t++)
            n += LP.sc[t].cur != s && copyable(t);
        push(OP_SCENE, s, 1, 0);
        scene_msg("SCENE ", s + 1, !n ? ": NOTHING TO COPY" : stopped ? ": A COPY" : ": A COPY, PHRASE END");
        return;
    }
    if (LP.song.on) {                            /* (17 Dec) a scene of your own: the song stops leading */
        push(OP_SONG, 0, 0, 0);
        push(OP_SCENE, s, 0, 0);
        scene_msg("SONG OFF: SCENE ", s + 1, stopped || there ? "" : " AT PHRASE END");
        return;
    }
    if (LP.scene_next == s) {
        push(OP_SCENE_CANCEL, 0, 0, 0);
        scene_msg("SCENE ", s + 1, ": CANCELLED");
        return;
    }
    push(OP_SCENE, s, 0, 0);
    if (there)                                   /* (nothing moves; another one waiting is dropped) */
        scene_msg("ALREADY ON SCENE ", s + 1, "");
    else if (!looper_scene_used(s))
        scene_msg("SCENE ", s + 1, stopped ? " (EMPTY)" : " (EMPTY) AT PHRASE END");
    else
        scene_msg("SCENE ", s + 1, stopped ? "" : " AT THE PHRASE END");
}

/* the held tracks' names for a message: "DRUMS", "DRUMS + BASS", "3 TRACKS" */
static void held_names(char *m, int size, uint8_t mask)
{
    int t, n = 0;
    for (t = 0; t < LP_NTRK; t++)
        n += mask >> t & 1;
    m[0] = 0;
    if (n > 2) {
        fmt_int(m, n);
        cat(m, " TRACKS", size);
        return;
    }
    for (t = 0; t < LP_NTRK; t++)
        if (mask >> t & 1) {
            if (m[0])
                cat(m, " + ", size);
            cat(m, TRACK_NAME[t], size);
        }
}

/* a scene pad with track pads held: those tracks alone to that scene (next bar); SHIFT: their loops copied there
 * (each where it has none; nothing moves, so a scene can start with just the drums). (23 Dec) The message names the
 * tracks copied, or says that the scene has them already or that they have nothing to copy */
static void scene_held(int s)
{
    uint8_t m = APP.hold_mask, has = 0, none = 0;
    int t, n = 0;
    char b[40];
    APP.hold_used |= m;
    held_names(b, (int)sizeof b, m);
    if (APP.shift) {
        APP.shift_used = 1;
        if (!APP.shift_held)
            APP.shift = 0;
        for (t = 0; t < LP_NTRK; t++)
            if ((m >> t & 1) && looper_track_scene_used(t, s)) {
                has |= (uint8_t)(1u << t);
                n++;
            } else if ((m >> t & 1) && !copyable(t))
                none |= (uint8_t)(1u << t);      /* (empty, or its first take still recording: scene_copy) */
        push(OP_SCENE_COPY, s, m, 0);
        if (has == m) {
            char h[40];
            scopy(h, " ALREADY HAS ", (int)sizeof h);
            cat(h, n > 2 ? "THEM ALL" : b, (int)sizeof h);
            scene_msg("SCENE ", s + 1, h);
            return;
        }
        if ((has | none) == m) {
            if (none == m)
                cat(b, ": NOTHING TO COPY", (int)sizeof b);
            toast(none == m ? b : "NOTHING TO COPY");
            return;
        }
        held_names(b, (int)sizeof b, (uint8_t)(m & ~(has | none)));
        cat(b, " COPIED TO SCENE ", (int)sizeof b);
        scene_msg(b, s + 1, "");
        return;
    }
    has = (uint8_t)all_on(m, s);
    for (t = 0; t < LP_NTRK; t++)
        if (m >> t & 1) {
            push(OP_TSCENE, t, s, 0);
            n++;
            if (n == 1 && t != APP.sel)
                select_track(t);                 /* (the first: the keys play it, its pad records) */
        }
    if (has) {
        cat(b, n == 1 ? " STAYS ON SCENE " : " STAY ON SCENE ", (int)sizeof b);
        scene_msg(b, s + 1, "");
    } else {
        cat(b, " TO SCENE ", (int)sizeof b);
        scene_msg(b, s + 1, LP.xport == XP_STOPPED ? "" : ", NEXT BAR");
    }
}

/* SCENES pads: the top row the tracks (a tap on release: select / record; held, a scene pad moves those tracks
 * alone, SHIFT + a scene pad copies their loops there), the bottom row the 8 scenes (a tap launches; held 2 s,
 * cleared) */
static void scene_pad(int i, int down)
{
    if (i < 8) {
        uint8_t bit = (uint8_t)(1u << i);
        if (down) {
            APP.hold_mask |= bit;
            APP.hold_used &= (uint8_t)~bit;
            APP.hold_trk = (int8_t)i;
        } else if (APP.hold_mask & bit) {
            int t;
            APP.hold_mask &= (uint8_t)~bit;
            if (!(APP.hold_used & bit))
                track_tap(i);
            APP.hold_used &= (uint8_t)~bit;
            if (APP.hold_trk == i) {
                APP.hold_trk = -1;
                for (t = 0; t < LP_NTRK; t++)
                    if (APP.hold_mask >> t & 1)
                        APP.hold_trk = (int8_t)t;
            }
        }
        return;
    }
    if (down && APP.hold_mask) {                 /* tracks held: they alone */
        scene_held(i - 8);
        return;
    }
    /* (9 Dec) a scene launches on the press, and holding it does nothing more: Marius held scene 1 down while
     * waiting for the phrase end, and a plain 2 s hold cleared it. Clearing is SHIFT + a scene with loops, held 1 s */
    if (down) {
        int s = i - 8;
        APP.pad_down[i] = 0;
        if (APP.shift && looper_scene_used(s)) {
            APP.shift_used = 1;
            if (!APP.shift_held)
                APP.shift = 0;
            APP.pad_down[i] = APP.now | 1u;
            APP.pad_long[i] = 0;
            scene_msg("KEEP HOLDING: CLEARS SCENE ", s + 1, "");
            return;
        }
        scene_tap(s);
    } else if (APP.pad_down[i]) {
        if (!APP.pad_long[i])
            scene_msg("SCENE ", i - 7, " KEPT");
        APP.pad_down[i] = 0;
    }
}

/* a bottom pad (12 Dec): a double tap mutes or unmutes its track (one tap did, and tracks went quiet by
 * themselves); SHIFT + it clears the track (was a 0.7 s hold). The second tap 60 ms to 0.4 s after the first: a
 * bounce is quicker, and the pads already wait ~24 ms after a release */
static void mute_pad(int i)
{
    static uint32_t first[LP_NTRK];
    uint32_t dt = APP.now - first[i];
    char m[32];
    if (APP.shift) {
        APP.shift_used = 1;
        if (!APP.shift_held)
            APP.shift = 0;
        first[i] = 0;
        push(OP_CLEAR, i, 0, 0);
        m[0] = 0;
        cat(m, TRACK_NAME[i], (int)sizeof m);
        cat(m, " CLEARED", (int)sizeof m);
        toast(m);
        return;
    }
    if (first[i] && dt >= 60u && dt <= 400u) {
        first[i] = 0;
        push(OP_MUTE, i, !LP.t[i].muted, 0);
        return;
    }
    if (!first[i] || dt >= 60u)                  /* (a bounce keeps the first tap's time) */
        first[i] = APP.now | 1u;
}

void loupe_pad(int i, int vel, int down)
{
    static uint16_t st_pads;                     /* the pads pressed as steps */
    static uint16_t ch_pads;                     /* ... on the chords page */
    int mine;
    if (i < 0 || i >= LP_NPADS || splash_input(SPL_PAD, i, down))
        return;
    APP.input_at = APP.now;
    mine = ch_pads >> i & 1;
    ch_pads &= (uint16_t)~(1u << i);
    if (!down) {                                 /* (21 Dec) a chord pad let go: its notes end, whatever the pads do now */
        int k;
        for (k = 0; k < 16; k++)
            if (ch_held[k].on && ch_held[k].pad == i + 1) {
                chord_off(&ch_held[k]);
                return;
            }
    }
    if (APP.ask && APP.ask != ASK_METER) {       /* (22 Dec) a question: the bottom row answers (the pads play on under
                                                  * the time signature's: a beat played isn't a yes) */
        if (down && i >= 8)
            ask_answer(i >= 12);
        return;
    }
    if (APP.page == PG_SONG && i >= 8) {         /* (17 Dec) the SONG page: a bottom pad writes its scene as the step
                                                  * in hand (its bars as the step before's), and the next step comes */
        if (down) {
            int st = APP.song_cur, bars = st ? LP.song.bars[st - 1] : LP.song.bars[0];
            push(OP_SONG, 2 + st, i - 8, bars);
            {
                char m[24], n[4];
                scopy(m, "STEP ", sizeof m);
                fmt_int(n, st + 1);
                cat(m, n, (int)sizeof m);
                cat(m, ": SCENE ", (int)sizeof m);
                fmt_int(n, i - 7);
                cat(m, n, (int)sizeof m);
                toast(m);
            }
            if (APP.song_cur < LP_SONG_STEPS - 1)
                APP.song_cur++;
            APP.dirty = 1;
        }
        return;
    }
    if (APP.page == PG_SESSION) {                /* the top pads pick the slot */
        if (down && i < 8)
            session_pad(i);
        return;
    }
    if (APP.copy_on) {                           /* copy track: a top pad is where it goes */
        if (down && i < 8)
            copy_pad(i);
        return;
    }
    if (down ? APP.page == PG_STEPS : st_pads >> i & 1) {   /* (26 Dec) the steps (a pad pressed before: its own release) */
        st_pads = (uint16_t)(down ? st_pads | 1u << i : st_pads & ~(1u << i));
        steps_pad(i, down);
        return;
    }
    if (down ? chords_open() : mine) {           /* (2 Jan) the chords page: the chord pads, whatever the pads do elsewhere */
        ch_pads |= (uint16_t)((down ? 1u : 0u) << i);
        chords_pad(i, down);
        return;
    }
    if (APP.padmode == PM_SCENES) {
        scene_pad(i, down);
        return;
    }
    if (APP.padmode == PM_CHORDS) {              /* (21 Dec) the learned chords; SHIFT: learn into the pad */
        chords_pad(i, down);
        return;
    }
    if (APP.padmode == PM_PLAY) {                /* play mode: the pads play the selected track; as on drum pads,
                                                  * the bottom row first (sound 1, the kick, bottom left) */
        int n = i < 8 ? i + 8 : i - 8;
        int note = synth_engine(APP.sel) == ENG_DRUMS ? 36 + n : scale_note(APP.sel, LP_KEY_LOW + APP.oct[APP.sel] * 12 + n);
        play_note(note, down ? vel_curve(APP.vel_pads, vel) : 0, down);
        return;
    }
    if (i < 8) {                                 /* top row: select; the selected track's pad records */
        if (down)
            track_tap(i);
        return;
    }
    if (down)
        mute_pad(i - 8);
}

int loupe_pad_min(void)
{
    return APP.pad_min;
}

/* the pads' pressure: PLAY's alone (22 Dec: not the chord pads', which play the same however they're pressed: it opened
 * the VA's filter and brightened the DX7), and back to 0 on the track it was on when they're let go, or the pads or
 * the track change */
static uint8_t press_trk;                        /* the track + 1 with pressure on it, 0 none */
void loupe_pad_pressure(int i, int v)
{
    int t = APP.padmode == PM_PLAY && APP.page != PG_STEPS && !chords_open() && v > 0 ? APP.sel + 1 : 0;   /* (a step's pad: none) */
    (void)i;
    if (press_trk && press_trk != t)
        push(OP_PRESS, press_trk - 1, 0, 0);
    if (t)
        push(OP_PRESS, t - 1, lp_clamp(v, 0, 127), 0);
    press_trk = (uint8_t)t;
}

static void tap_tempo(void)                      /* (22 Dec: the nearest whole tempo, no tenths) */
{
    uint32_t now = APP.now;
    if (looper_following()) {
        toast("THE TEMPO FOLLOWS THE CLOCK");
        return;
    }
    if (APP.ntaps && now - APP.taps[APP.ntaps - 1] > 2000u)
        APP.ntaps = 0;
    if (APP.ntaps == 4) {
        APP.taps[0] = APP.taps[1];
        APP.taps[1] = APP.taps[2];
        APP.taps[2] = APP.taps[3];
        APP.ntaps = 3;
    }
    APP.taps[APP.ntaps++] = now;
    if (APP.ntaps >= 2) {
        uint32_t span = APP.taps[APP.ntaps - 1] - APP.taps[0];
        int bpm10 = (int)((60000u * (uint32_t)(APP.ntaps - 1) + (span ? span : 1) / 2u) / (span ? span : 1)) * 10;
        char b[16];
        bpm10 = lp_clamp(bpm10, LP_BPM_MIN * 10, LP_BPM_MAX * 10);
        push(OP_TEMPO, bpm10 & 255, bpm10 >> 8, 0);
        fmt_int(b, bpm10 / 10);
        pop("TAP TEMPO", b, -1);
    } else {
        pop("TAP TEMPO", "TAP...", -1);
    }
}

/* ------------------------------------------------------------- sessions --- */
static int recording(void)
{
    int i;
    for (i = 0; i < LP_NTRK; i++)
        if (LP.t[i].state == TS_ARMED || LP.t[i].state == TS_REC || LP.t[i].od)
            return 1;
    return 0;
}

static int any_loop(void)
{
    int i;
    for (i = 0; i < LP_NTRK; i++)
        if (looper_has_loop(&LP.t[i]))
            return 1;
    return 0;
}

static int recording_take(void)                  /* a first take with something in it */
{
    int i;
    for (i = 0; i < LP_NTRK; i++)
        if (LP.t[i].state == TS_REC && LP.t[i].nev)
            return 1;
    return 0;
}

/* anything recorded, in any scene */
static int any_music(void)
{
    int i, k;
    if (any_loop())
        return 1;
    for (i = 0; i < LP_NTRK; i++)
        for (k = 0; k < LP_SCENES; k++)
            if (LP.sc[i].c[k].len)
                return 1;
    return 0;
}

/* (22 Dec) a question on the screen, answered with < (no) or > (yes): see ask_answer */
static void ask_open(int kind, int arg)
{
    APP.ask = (uint8_t)kind;
    APP.ask_arg = (uint8_t)arg;
    APP.toast_until = 0;
    APP.last_knob = 0;
    APP.dirty = 1;
}

static void sessions_refresh(void)
{
    int s;
    for (s = 0; s < LP_SLOTS; s++)
        session_info(s, &APP.slots[s]);
    session_info(LP_AUTO_SLOT, &APP.auto_info);
}

static void slot_toast(const char *a, int s, const char *b)
{
    char t[40], n[4];
    scopy(t, a, sizeof t);
    fmt_int(n, s + 1);
    cat(t, n, sizeof t);
    cat(t, b, sizeof t);
    toast(t);
}

/* a slot, or a setup or the last jam: loupe_control loads it once the audio is held */
static void load_go(int slot, int setup)
{
    if (APP.load_slot >= 0 || APP.load_setup >= 0)
        return;
    APP.load_slot = (int8_t)slot;
    APP.load_setup = (int8_t)setup;
    susp_req = 1;
    toast("LOADING...");
}

/* the name a song is saved under, to change on the knobs: its own, else the slot's when it came from there, else
 * SONG and the slot's number */
static void sa_name_from(const char *src);
static void song_name_for(int s)
{
    char b[UP_NAME + 1] = "SONG ";
    b[5] = (char)('1' + s);
    b[6] = 0;
    sa_name_from(APP.song[0] ? APP.song : b);
}

static void save_song(int s)
{
    int k, n = 0;
    char was[UP_NAME + 1];
    lp_memcpy(was, APP.song, sizeof was);
    for (k = 0; k < UP_NAME; k++) {
        APP.song[k] = APP.sa_name[k];
        if (APP.song[k] != ' ')
            n = k + 1;
    }
    for (k = n; k <= UP_NAME; k++)
        APP.song[k] = 0;
    if (session_save(s)) {
        APP.cur_slot = (int8_t)s;
        slot_toast("SAVED TO SLOT ", s, "");
    } else {
        lp_memcpy(APP.song, was, sizeof was);
        toast("COULD NOT SAVE");
    }
    session_info(s, &APP.slots[s]);
}

/* a top pad on the sessions page: save to, load or delete its slot, or load a setup. Saving has the name to give;
 * (22 Dec) what would be lost is asked first, on the whole screen (a second press before) */
static void session_pad(int s)
{
    slot_info_t *si = &APP.slots[s];
    int n = APP.setup_page * 8 + s, m = APP.sess_mode;
    APP.dirty = 1;
    if (m != SM_DELETE && m != SM_START && recording()) {
        toast("STOP RECORDING FIRST");
        return;
    }
    switch (m) {
    case SM_SETUPS:                              /* (16 Dec) the setup in the pad's row (of this page of eight) */
        if (n >= NSETUPS)
            toast("NO SETUP THERE");
        else if (any_music())
            ask_open(ASK_SETUP, n);
        else
            load_go(-1, n);
        break;
    case SM_LAST:                                /* (17 Dec) the last jam: pad 1 brings it back */
        if (s != 0 || !APP.auto_info.used)
            toast(APP.auto_info.used ? "PAD 1 BRINGS IT BACK" : "NO JAM KEPT YET");
        else if (any_music())
            ask_open(ASK_LAST, 0);
        else
            load_go(LP_AUTO_SLOT, -1);
        break;
    case SM_START:                               /* (22 Dec) START-UP: the slot Loupe starts with; again: none (knob 2:
                                                  * where it left off) */
        if (APP.start_slot == s) {
            APP.start_slot = -1;
            toast("LOUPE STARTS AS IT CAME");
        } else if (!si->used) {
            slot_toast("SLOT ", s, " IS EMPTY: SAVE TO IT FIRST");
        } else {
            APP.start_slot = (int8_t)s;
            slot_toast("LOUPE STARTS WITH SLOT ", s, "");
        }
        settings_changed();
        break;
    case SM_SAVE:
        song_name_for(s);
        ask_open(ASK_SAVE, s);
        break;
    case SM_LOAD:
        if (!si->used)
            slot_toast("SLOT ", s, " IS EMPTY");
        else if (any_music())
            ask_open(ASK_LOAD, s);
        else
            load_go(s, -1);
        break;
    default:
        if (!si->used)
            slot_toast("SLOT ", s, " IS EMPTY");
        else
            ask_open(ASK_DELETE, s);
        break;
    }
    session_info(s, si);
}

/* ------------------------------------------------------- copy, transpose --- */
static void copy_go(int d)
{
    char b[40], n[4];
    fmt_int(n, d + 1);
    push(OP_COPY, APP.sel, d, 0);
    scopy(b, "COPIED TO ", sizeof b);
    cat(b, n, sizeof b);
    cat(b, " ", sizeof b);
    cat(b, TRACK_NAME[d], sizeof b);
    toast(b);
    APP.sel = (uint8_t)d;                        /* the copy, ready to change */
    if (APP.sound_page >= synth_npages(d))
        APP.sound_page = 0;
}

static void copy_pad(int d)
{
    APP.copy_on = 0;
    if (d == APP.sel)
        toast("COPY CANCELLED");
    else if (recording())
        toast("STOP RECORDING FIRST");
    else if (looper_has_loop(&LP.t[d]))
        ask_open(ASK_COPY, d);
    else
        copy_go(d);
}

static void copy_start(void)
{
    if (APP.copy_on) {
        APP.copy_on = 0;
        toast("COPY CANCELLED");
        return;
    }
    if (recording()) {
        toast("STOP RECORDING FIRST");
        return;
    }
    APP.copy_on = 1;
    APP.copy_until = APP.now + 6000u;
    APP.page = PG_MAIN;                          /* the tracks in view; the footer asks where to */
    APP.toast_until = 0;
    APP.dirty = 1;
}

/* the selected loop moved by d semitones (reset: back to 0) */
static void transpose(int t, int d, int reset)
{
    const track_lp_t *tr = &LP.t[t];
    char b[24], n[8];
    int v;
    if (synth_engine(t) == ENG_DRUMS) {
        toast("DRUM LOOPS DON'T TRANSPOSE");
        return;
    }
    if (!looper_has_loop(tr) || tr->state != TS_PLAY) {
        toast("RECORD A LOOP FIRST");
        return;
    }
    v = reset ? 0 : lp_clamp(tr->transpose + d, -24, 24);
    push(OP_TRANS, t, v + 64, 0);
    scopy(b, TRACK_NAME[t], sizeof b);
    cat(b, " TRANSPOSE", sizeof b);
    if (v > 0) {
        n[0] = '+';
        fmt_int(n + 1, v);
    } else {
        fmt_int(n, v);
    }
    cat(n, " ST", sizeof n);
    pop(b, n, (v + 24) * 256 / 48);
}

static void settings_changed(void) { APP.settings_at = APP.now | 1u; }

/* ------------------------------------------------------------ the PATCH page --- */
/* its list for the track's engine (5 Dec): INIT first, the factory presets, then the user bank's of that engine; a kit
 * or a MIDI channel: its presets in order. An entry >= 0 is a preset, -1 - s the user slot s */
#define PATCH_MAXLIST 64
static int patch_list(int t, int16_t *L)
{
    int e = synth_engine(t), n = synth_npresets(e), ini = synth_init_preset(e), m = 0, i, own = synth_nparams(e) > 0;
    if (ini >= 0)
        L[m++] = (int16_t)ini;
    for (i = 0; i < n && m < PATCH_MAXLIST; i++)
        if (i != ini)
            L[m++] = (int16_t)i;
    if (own)                                     /* (22 Dec: every engine's; a kit and a MIDI channel have none) */
        for (i = 0; i < UP_N && m < PATCH_MAXLIST; i++)
            if (UPATCH[i].used && UPATCH[i].eng == e)
                L[m++] = (int16_t)(-1 - i);
    return m;
}

static int patch_at(int t, const int16_t *L, int m)   /* where the track's sound is in it (0 if not there) */
{
    int u = synth_user(t), i;
    for (i = 0; i < m; i++)
        if (u ? L[i] == -u : L[i] == synth_preset(t))
            return i;
    return 0;
}

int app_patch_list(int t, int16_t *L, int *at)   /* (ui.c) */
{
    int m = patch_list(t, L);
    *at = patch_at(t, L, m);
    return m;
}

static void patch_step(int t, int d, int wrap)
{
    int16_t L[PATCH_MAXLIST];
    int m = patch_list(t, L), at = patch_at(t, L, m), v;
    at = wrap ? (at + m + d % m) % m : lp_clamp(at + d, 0, m - 1);
    v = L[at];
    if (v >= 0)
        push(OP_PRESET, t, v, 0);
    else
        push(OP_UPATCH, t, -1 - v, 0);
}

/* SAVE AS (SHIFT + PATCH): the track's sound into a user slot. It opens on the slot the sound came from, else the first
 * empty one; the name is that slot's, else the preset's (INIT: NEW and the slot's number) */
static const char SA_CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

static void sa_name_from(const char *src)
{
    int k;
    for (k = 0; k < UP_NAME; k++) {
        char c = src && *src ? *src++ : ' ';
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        APP.sa_name[k] = c;
    }
    APP.sa_name[UP_NAME] = 0;
}

static void saveas_open(int t)
{
    int e = synth_engine(t), u = synth_user(t), s;
    if (!synth_nparams(e)) {
        toast(e == ENG_EXT ? "NOTHING TO SAVE ON A MIDI TRACK" : "A KIT IS KEPT WITH THE SONG");
        return;
    }
    if (u && UPATCH[u - 1].used && UPATCH[u - 1].eng == e) {
        s = u - 1;
        sa_name_from(UPATCH[s].name);
    } else {
        for (s = 0; s < UP_N && UPATCH[s].used; s++)
            ;
        if (s == UP_N)
            s = 0;
        if (synth_preset(t) == synth_init_preset(e)) {
            char b[UP_NAME + 1] = "NEW ";
            b[4] = (char)('0' + (s + 1) / 10);
            b[5] = (char)('0' + (s + 1) % 10);
            b[6] = 0;
            sa_name_from(b);
        } else {
            sa_name_from(synth_preset_name(e, synth_preset(t)));
        }
    }
    APP.sa_slot = (int8_t)s;
    if (APP.page != PG_SAVEAS)
        APP.sa_back = APP.page;
    APP.page = PG_SAVEAS;
    APP.sa_at = 0;
    APP.last_knob = 0;
    APP.dirty = 1;
}

static void saveas_letter(int k, int d)
{
    int n = (int)sizeof SA_CHARS - 1, i;
    for (i = 0; i < n && SA_CHARS[i] != APP.sa_name[k]; i++)
        ;
    if (i == n)
        i = 0;
    APP.sa_name[k] = SA_CHARS[((i + d) % n + n) % n];
}

static void saveas_go(int t)
{
    upatch_t *u = &UPATCH[APP.sa_slot % UP_N];
    int e = synth_engine(t), k, n = synth_nparams(e);
    char b[24] = "SAVED: USER ";
    if (!n)
        return;
    u->used = 1;
    u->eng = (uint8_t)e;
    u->base = (uint8_t)synth_preset(t);
    for (k = 0; k < UP_NAME; k++)
        u->name[k] = APP.sa_name[k];
    u->name[UP_NAME] = 0;
    for (k = 0; k < UP_NPARAM; k++)
        u->p[k] = (uint8_t)(k < n ? synth_param(t, k) & 127 : 0);
    if (upatch_save()) {
        synth_set_user(t, APP.sa_slot + 1);
        b[12] = (char)('0' + (APP.sa_slot + 1) / 10);
        b[13] = (char)('0' + (APP.sa_slot + 1) % 10);
        b[14] = 0;
        toast(b);
    } else {
        upatch_load();                           /* the bank as it is on the flash again */
        toast("COULD NOT SAVE");
    }
    APP.page = PG_PATCH;
    APP.dirty = 1;
}

static void saveas_commit(int t)                 /* (22 Dec: over another sound, asked first) */
{
    if (UPATCH[APP.sa_slot % UP_N].used)
        ask_open(ASK_PATCH, APP.sa_slot % UP_N);
    else
        saveas_go(t);
}

/* (22 Dec) the answer to the question on the screen */
static void ask_answer(int yes)
{
    int kind = APP.ask, a = APP.ask_arg;
    APP.ask = ASK_NONE;
    APP.dirty = 1;
    if (!yes) {
        toast(kind == ASK_SAVE ? "NOT SAVED" : kind == ASK_DELETE ? "KEPT" : kind == ASK_METER ? "THE SONG STAYS" : "CANCELLED");
        return;
    }
    if (kind != ASK_DELETE && kind != ASK_PATCH && recording()) {
        toast("STOP RECORDING FIRST");
        return;
    }
    switch (kind) {
    case ASK_SAVE: save_song(a); break;
    case ASK_LOAD: load_go(a, -1); break;
    case ASK_SETUP: load_go(-1, a); break;
    case ASK_LAST: load_go(LP_AUTO_SLOT, -1); break;
    case ASK_DELETE:
        session_erase(a);
        slot_toast("SLOT ", a, " DELETED");
        if (APP.start_slot == a) {               /* (22 Dec) it was the start-up: none now */
            APP.start_slot = -1;
            settings_changed();
        }
        if (APP.cur_slot == a)
            APP.cur_slot = -1;
        session_info(a, &APP.slots[a]);
        break;
    case ASK_PATCH: saveas_go(APP.sel); break;
    case ASK_COPY: copy_go(a); break;
    case ASK_BEAT:
        push(OP_STEP, APP.sel | ST_BEAT << 3, 128, a + 1);
        APP.last_knob = 5;                       /* (its name shown) */
        break;
    case ASK_METER:
        push(OP_METER, 128 | APP.mt_num | (APP.mt_den == 16 ? 2 : APP.mt_den == 8 ? 1 : 0) << 5, APP.mt_groups & 255,
             APP.mt_groups >> 8);
        APP.song[0] = 0;                         /* (another song from here) */
        APP.cur_slot = -1;
        jam_touch = 1;
        {
            char m[40], d[4];
            scopy(m, "SONG DELETED: NOW IN ", sizeof m);
            fmt_int(d, APP.mt_num);
            cat(m, d, sizeof m);
            cat(m, "/", sizeof m);
            fmt_int(d, APP.mt_den);
            cat(m, d, sizeof m);
            toast(m);
        }
        break;
    default: break;
    }
}

/* ----------------------------------------------------------------- steps --- */
/* (26 Dec, Marius) the STEPS page (SEQ twice): the loop's notes on its 1/16 steps, a pad a step. A kit: a tap puts the
 * sound chosen (its key, or knob 2) there or takes it away. Another sound: a tap chooses the step (what is on it in
 * hand), what is played next goes there until its keys are let go; the step tapped again: its notes away */
static int st_steps(void)                        /* the loop's steps (an empty track: of the one to come) */
{
    const track_lp_t *tr = &LP.t[APP.sel];
    int32_t len = looper_has_loop(tr) ? tr->len : lp_clamp(APP.st_bars * LP_BAR, LP_BAR, LP_MAXLEN);
    return len >= LP_STEP ? (int)(len / LP_STEP) : 1;
}

int app_st_views(int *bar, int *part)
{
    int bs = LP_BAR / LP_STEP, parts = (bs + 15) / 16, all = st_steps(), n = all / bs * parts + (all % bs + 15) / 16;
    if (APP.st_view >= n)
        APP.st_view = (uint8_t)(n - 1);
    if (bar)
        *bar = APP.st_view / parts;
    if (part)
        *part = parts > 1 ? APP.st_view % parts : -1;
    return n;
}

int app_st_range(int *from)
{
    int bs = LP_BAR / LP_STEP, bar, part, n;
    app_st_views(&bar, &part);
    part = part < 0 ? 0 : part;
    *from = bar * bs + part * 16;
    n = bs - part * 16;
    n = n > st_steps() - *from ? st_steps() - *from : n;
    return lp_clamp(n, 0, 16);
}

int app_st_hand(void)
{
    int h;
    for (h = 0; h < LP_HAND.n && LP_HAND.trk == APP.sel; h++)
        if (looper_hand_ev(h) >= 0)
            return 1;
    return 0;
}

static void st_op(int what, int b, int c) { push(OP_STEP, APP.sel | what << 3, b, c); }

static void steps_none(void)                     /* no step chosen, no note in hand */
{
    int from;
    APP.st_arm = -1;
    lp_memset(APP.st_held, 0, sizeof APP.st_held);
    app_st_range(&from);
    st_op(ST_BARS, APP.st_bars, 0);
    st_op(ST_FROM, from, 0);
}

static void steps_hear(uint32_t ms)              /* what is in hand, while the loops are stopped */
{
    if (LP.xport != XP_STOPPED)
        return;
    st_op(ST_PREVIEW, 1, 0);
    APP.st_snd = (APP.now + ms) | 1u;
}

static int steps_recording(void)                 /* a first take: no loop to edit yet */
{
    const track_lp_t *tr = &LP.t[APP.sel];
    if (tr->state != TS_ARMED && tr->state != TS_REC)
        return 0;
    toast("CLOSE THE LOOP FIRST: SEQ REC");
    return 1;
}

static int steps_note(void)                      /* a kit: the sound chosen; else any note */
{
    return synth_engine(APP.sel) == ENG_DRUMS ? 36 + synth_edit_slot(APP.sel) : 128;
}

static void steps_pad(int i, int down)
{
    int t = APP.sel, from, n = app_st_range(&from), s = from + i, lit, kit = synth_engine(t) == ENG_DRUMS;
    if (!down) {
        if (APP.st_snd)
            APP.st_snd = APP.now | 1u;
        return;
    }
    if (i >= n || steps_recording())
        return;
    lit = looper_step_mask(t, from, steps_note()) >> i & 1;
    if (!lit && !looper_step_free(t, s)) {
        char m[40];
        scopy(m, "QUANTIZE IS ", sizeof m);
        cat(m, QG_NAME[LP.t[t].q_grid], sizeof m);
        cat(m, ": NO STEP HERE", sizeof m);
        toast(m);
        return;
    }
    if (kit) {
        st_op(ST_TAP, s, steps_note());
        steps_hear(4000);
    } else if (APP.st_arm == s) {
        if (lit)
            st_op(ST_WIPE, s, 0);
        steps_none();
    } else {
        lp_memset(APP.st_held, 0, sizeof APP.st_held);
        st_op(ST_ARM, s, 0);
        APP.st_arm = (int16_t)s;
        steps_hear(4000);
    }
    APP.dirty = 1;
}

/* a note played: into the step chosen, until every key that went there is up */
static void steps_put(int note, int vel)
{
    if (APP.page != PG_STEPS || APP.st_arm < 0 || synth_engine(APP.sel) == ENG_DRUMS)
        return;
    st_op(ST_PUT, note, vel);
    APP.st_held[(note & 127) >> 3] |= (uint8_t)(1u << (note & 7));
}

static void steps_up(int note)
{
    uint8_t *b = &APP.st_held[(note & 127) >> 3], m = (uint8_t)(1u << (note & 7));
    int i;
    if (!(*b & m))
        return;
    *b &= (uint8_t)~m;
    for (i = 0; i < 16; i++)
        if (APP.st_held[i])
            return;
    APP.st_arm = -1;
    APP.dirty = 1;
}

static void steps_open(void)
{
    APP.page = PG_STEPS;
    APP.dirty = 1;
    steps_none();
}

/* the page's upkeep: the note in hand in view, what is heard ended */
static void steps_control(uint32_t now)
{
    if (APP.st_snd && (int32_t)(now - APP.st_snd) >= 0) {
        APP.st_snd = 0;
        st_op(ST_PREVIEW, 0, 0);
    }
    if (APP.page != PG_STEPS) {
        APP.st_arm = -1;
        return;
    }
    if (LP_HAND.full) {
        LP_HAND.full = 0;
        toast("NO ROOM FOR MORE NOTES");
    }
    if (LP_HAND.seq != APP.st_seq) {
        const track_lp_t *tr = &LP.t[APP.sel];
        int bs = LP_BAR / LP_STEP, k = LP_HAND.trk == APP.sel && LP_HAND.n ? looper_hand_ev(0) : -1;
        APP.st_seq = LP_HAND.seq;
        if (k >= 0) {
            int s = looper_step_of(tr, tr->ev[k].etick);
            APP.st_view = (uint8_t)(s / bs * ((bs + 15) / 16) + s % bs / 16);
        }
        APP.dirty = 1;
    }
}

static void toggle_page(int pg)
{
    APP.page = (uint8_t)(APP.page == pg ? PG_MAIN : pg);
    APP.dirty = 1;
}

/* what the pads do (PAD BANK, SHIFT + < >), and its card */
static void pads_mode(int m)
{
    if (APP.page == PG_STEPS)                    /* (26 Dec: its pads are the steps: closed) */
        APP.page = PG_MAIN;
    chords_close();                              /* (its pads are the chords: closed) */
    APP.padmode = (uint8_t)m;
    APP.hold_trk = -1;
    APP.hold_mask = APP.hold_used = 0;
    APP.toast_until = 0;                         /* (22 Dec: large, in the middle, not the small line) */
    APP.pop_frac = POP_PADS;
    APP.pop_knob = -1;
    APP.pop_until = APP.now + 1200u;
    APP.dirty = 1;
}

void loupe_button(int id, int down)
{
    int s = APP.shift, t = APP.sel;
    if (splash_input(SPL_BTN, id, down))
        return;
    APP.input_at = APP.now;
    if (id == BTN_BT) {                          /* SHIFT: held, or tapped and then used within 3 s (one hand) */
        if (down) {
            APP.shift = APP.shift_held = 1;
            APP.shift_used = 0;
        } else {
            APP.shift_held = 0;
            if (APP.shift_used)
                APP.shift = 0;
            else
                APP.shift_until = APP.now + 3000u;
        }
        APP.dirty = 1;
        return;
    }
    if (id == BTN_OCTDN || id == BTN_OCTUP) {     /* (held: both together reset) */
        uint8_t bit = (uint8_t)(id == BTN_OCTUP ? 2u : 1u);
        APP.oct_held = (uint8_t)(down ? APP.oct_held | bit : APP.oct_held & ~bit);
    }
    if (!down)
        return;
    if (s) {                                     /* a button used SHIFT: a tapped one is spent */
        APP.shift_used = 1;
        if (!APP.shift_held)
            APP.shift = 0;
    }
    if (APP.ask) {                               /* (22 Dec) a question: < no, > yes; another page's button: no (the
                                                  * transport, undo, the octave... work as ever) */
        if (id == BTN_LEFT || id == BTN_RIGHT) {
            ask_answer(id == BTN_RIGHT);
            return;
        }
        if (id == BTN_GLOBE || id == BTN_PATCH || id == BTN_PARA || id == BTN_FX || id == BTN_SEQ || id == BTN_ARP
            || id == BTN_PADBANK || id == BTN_FADERBANK)
            APP.ask = ASK_NONE;
    }
    switch (id) {
    case BTN_PLAY:
        if (LP.xport == XP_STOPPED && looper_following())
            toast(LP.clock_src == CLK_USB ? "FOLLOWING USB: START IT THERE" : "FOLLOWING TRS: START IT THERE");
        else if (LP.xport == XP_STOPPED)
            push(OP_PLAY, 0, 0, 0);
        else
            push(OP_STOP, s ? 1 : 0, 0, 0);
        if (s && LP.xport != XP_STOPPED)
            toast("STOP AT THE END OF THE BAR");
        else if (LP.xport == XP_PLAYING && recording_take())
            toast("STOPPED: THE TAKE IS KEPT");
        break;
    case BTN_REC:
        if (s) {
            push(OP_MODE, t, !LP.t[t].replace, 0);
            toast(LP.t[t].replace ? "OVERDUB: ADD ON TOP" : "REPLACE: RECORD OVER");
        } else {
            push(OP_REC, t, 0, 0);
        }
        break;
    case BTN_SCALE: {                            /* one history for all tracks, newest first */
        int k = s ? looper_redo_peek() : looper_undo_peek();
        char b[24];
        if (k < 0) {
            toast(s ? "NOTHING TO REDO" : "NOTHING TO UNDO");
            break;
        }
        push(s ? OP_REDO : OP_UNDO, k, 0, 0);
        scopy(b, s ? "REDO: " : "UNDO: ", sizeof b);
        cat(b, TRACK_NAME[k], sizeof b);
        toast(b);
        break;
    }
    case BTN_CHORD:
        if (s) {
            tap_tempo();
        } else {
            push(OP_MET, !LP.met_on, 0, 0);
            toast(LP.met_on ? "METRONOME OFF" : "METRONOME ON");
        }
        break;
    case BTN_SEQ:
        if (s) {
            push(OP_CLEAR, t, 0, 0);
            toast("TRACK CLEARED");
        } else if (APP.page == PG_LOOP) {        /* (26 Dec) again: the steps; and again: back */
            steps_open();
        } else if (APP.page == PG_STEPS) {
            toggle_page(PG_STEPS);
        } else {
            toggle_page(PG_LOOP);
        }
        break;
    case BTN_PARA:
        if (APP.page == PG_SAVEAS && !s) {       /* SAVE AS: cancel */
            APP.page = APP.sa_back;
            APP.dirty = 1;
        } else if (s) {
            copy_start();
        } else if (APP.page != PG_SOUND) {
            APP.page = PG_SOUND;
            APP.sound_page = 0;
        } else if (++APP.sound_page >= synth_npages(t)) {
            APP.sound_page = 0;
            APP.page = PG_MAIN;
        }
        APP.dirty = 1;
        break;
    case BTN_PATCH:
        if (s)                                   /* SAVE AS (the engine: knob 2 on the PATCH page, 5 Dec) */
            saveas_open(t);
        else if (APP.page == PG_SAVEAS)
            saveas_commit(t);
        else
            toggle_page(PG_PATCH);
        break;
    case BTN_FX:
        if (s) {
            push(OP_FX, FXG_BYPASS, !synth_fx(FXG_BYPASS), 0);
            toast(synth_fx(FXG_BYPASS) ? "FX ON" : "FX BYPASSED");
        } else if (APP.page != PG_FX) {           /* FX: its pages in turn, then closed */
            APP.page = PG_FX;
            APP.fx_page = 0;
            APP.dirty = 1;
        } else if (++APP.fx_page >= FX_NPAGES) {
            APP.fx_page = 0;
            toggle_page(PG_FX);
        } else {
            APP.dirty = 1;
        }
        break;
    case BTN_GLOBE:
        if (s) {
            toggle_page(PG_SESSION);
            if (APP.page == PG_SESSION)
                sessions_refresh();
        } else if (APP.page == PG_GLOBAL && APP.gpage < 2) {   /* (17 Dec) GLOBE again: its second page; (21 Dec)
                                                            * again: the third, the time signature */
            APP.gpage++;
            APP.dirty = 1;
        } else {
            toggle_page(PG_GLOBAL);
            APP.gpage = 0;
        }
        break;
    case BTN_ARP:
        if (s && APP.page == PG_ARP && !APP.apage) {   /* (21 Dec) SHIFT + ARP again: the chords */
            chords_show(APP.ch_lastpad[t] ? APP.ch_lastpad[t] - 1 : APP.ce_slot, PG_MAIN, 0);
        } else if (s) {
            if (chords_open())
                APP.ch_learn = 0;                /* (22 Dec: closed: no longer waiting) */
            toggle_page(PG_ARP);
            APP.apage = 0;
        } else {
            char b[24];
            int on = !ARP.s[t].on;
            push(OP_ARP, t, AS_ON, on);
            scopy(b, on ? "ARP ON: " : "ARP OFF: ", sizeof b);
            cat(b, TRACK_NAME[t], sizeof b);
            toast(b);
        }
        break;
    case BTN_REPEAT: {
        char b[28];
        int on = ARP.rep_on, r = ARP.rep_rate;
        if (s)
            r = (r + 1) % AR_COUNT;
        else
            on = !on;
        push(OP_REPEAT, on, r, 0);
        scopy(b, s ? "REPEAT RATE " : on ? "NOTE REPEAT ON " : "NOTE REPEAT OFF", sizeof b);
        if (s || on)
            cat(b, ARP_RATE_NAME[r], sizeof b);
        toast(b);
        break;
    }
    case BTN_OCTDN:
    case BTN_OCTUP: {
        char b[8];
        int both = (APP.oct_held & 3u) == 3u;    /* (6 Dec) OCT- and OCT+ together: reset */
        if (s) {                                 /* the selected loop, a semitone (both: back to 0) */
            transpose(t, id == BTN_OCTUP ? 1 : -1, both);
            break;
        }
        if (both) {                              /* where the track starts: 0 (a bass sound: -1) */
            APP.oct[t] = (int8_t)-synth_bass(t);
            fmt_int(b, APP.oct[t]);
            pop("OCTAVE RESET", b, -1);
            break;
        }
        APP.oct[t] = (int8_t)lp_clamp(APP.oct[t] + (id == BTN_OCTUP ? 1 : -1), -3, 3);   /* the selected track's */
        fmt_int(b, APP.oct[t]);
        pop("OCTAVE", b, -1);
        break;
    }
    case BTN_LEFT:
    case BTN_RIGHT: {
        int d = id == BTN_RIGHT ? 1 : -1;
        if (s) {                                 /* (22 Dec, Marius) SHIFT + >: straight to the chord pads, < to LOOPS */
            pads_mode(d > 0 ? PM_CHORDS : PM_LOOPS);
            break;
        }
        if (APP.page == PG_SOUND) {
            int n = synth_npages(t);
            APP.sound_page = (uint8_t)((APP.sound_page + n + d) % n);
        } else if (APP.page == PG_FX) {
            APP.fx_page = (uint8_t)((APP.fx_page + FX_NPAGES + d) % FX_NPAGES);
        } else if (APP.page == PG_PATCH) {
            patch_step(t, d, 1);
        } else if (APP.page == PG_SAVEAS) {      /* the user slot */
            APP.sa_slot = (int8_t)((APP.sa_slot + UP_N + d) % UP_N);
        } else if (APP.page == PG_SESSION) {     /* SETUPS: the next or previous eight */
            int np = (NSETUPS + 7) / 8;
            if (APP.sess_mode == SM_SETUPS && np > 1) {
                APP.setup_page = (uint8_t)((APP.setup_page + np + d) % np);
            }
        } else {
            select_track((APP.sel + LP_NTRK + d) % LP_NTRK);
        }
        APP.dirty = 1;
        break;
    }
    case BTN_PADBANK:                            /* LOOPS -> SCENES -> PLAY -> CHORDS */
        if (s) {                                 /* (17 Dec) SHIFT + PAD BANK: the SONG page (again: back) */
            toggle_page(PG_SONG);
            break;
        }
        if (APP.page == PG_STEPS || chords_open()) {   /* (26 Dec) the pads as they were */
            pads_mode(APP.padmode);
            break;
        }
        pads_mode(APP.padmode == PM_LOOPS ? PM_SCENES : APP.padmode == PM_SCENES ? PM_PLAY
                  : APP.padmode == PM_PLAY ? PM_CHORDS : PM_LOOPS);
        break;
    case BTN_FADERBANK:
        if (s) {                                 /* SHIFT + FADER BANK: the CPU page (again: back) */
            APP.page = (uint8_t)(APP.page == PG_CPU ? PG_MAIN : PG_CPU);
            synth_prof_take(&APP.prof);          /* (starts a fresh second) */
            APP.prof.blocks = 0;
            APP.prof_at = APP.now;
            APP.dirty = 1;
            break;
        }
        APP.fbank ^= 1u;
        lp_memset(APP.fader_pick, 0, sizeof APP.fader_pick);
        toast(APP.fbank ? "FADERS: TRACKS 5-8" : "FADERS: TRACKS 1-4");
        break;
    default:
        break;
    }
}

static void edit_param(int k, int delta, int pick)
{
    const pdesc_t *d = knob_param(k);
    int t = APP.sel, v;
    char b[16];
    if (!d) {
        return;
    }
    if (d->fmt == PF_ENUM || d->max - d->min < 64) {   /* a choice (a wave, an algorithm, an octave) */
        if (!pick)
            return;
        v = lp_clamp(synth_param(t, d->id) + pick, d->min, d->max);
    } else if (synth_engine(t) == ENG_EXT && d->id >= 8 && d->id < 16) {
        v = lp_clamp(synth_param(t, d->id) + delta, d->min, d->max);   /* (an External knob's CC number: each one) */
    } else {
        v = lp_clamp(synth_param(t, d->id) + delta * APP.knob_speed, d->min, d->max);
    }
    push(OP_PARAM, t, d->id, v);
    APP.last_knob = (uint8_t)k;
    param_text(t, d->id, v, b);
    if (APP.page == PG_MAIN) {
        pop(d->name, b, d->max ? (v - d->min) * 256 / (d->max - d->min) : 0);
        APP.pop_knob = (int8_t)k;                /* (the knob row lights its name) */
    }
    APP.dirty = 1;
}

/* LENGTH on the loop page: one step a turn, x2 or / 2 (the looper refuses what it can't; the reason is shown here) */
static void loop_length(int t, int delta)
{
    const track_lp_t *tr = &LP.t[t];
    if (!looper_has_loop(tr) || tr->state != TS_PLAY) {
        toast("RECORD A LOOP FIRST");
    } else if (delta > 0 && 2 * tr->len > LP_MAXLEN) {
        toast("16 BARS IS THE LONGEST");
    } else if (delta < 0 && ((tr->len & 1u) || tr->len / 2 < LP_BEAT)) {
        toast("1 BEAT IS THE SHORTEST");
    } else {
        push(OP_LENGTH, t, delta > 0, 0);
        toast(delta > 0 ? "LOOP DOUBLED" : "LOOP HALVED");
    }
}

/* the volumes one move away: SHIFT + knob 1 the master (the keyboard's, kept in the settings), SHIFT + knob 2 the
 * selected track's sound volume (its VOL / LVL parameter, recorded like its knobs; the fader stays the mix level) */
static void volume_knob(int k, int delta)
{
    int t = APP.sel, step = APP.knob_speed, v, e = synth_engine(t), id;
    char b[16];
    if (k == 0) {
        v = lp_clamp(synth_fx(FXG_MASTER) + delta * step, 0, 127);
        push(OP_FX, FXG_MASTER, v, 0);
        settings_changed();
        fmt_int(b, v * 100 / 127);
        cat(b, "%", sizeof b);
        pop("MASTER VOLUME", b, v * 256 / 127);
        return;
    }
    if (e == ENG_EXT) {
        toast("EXTERNAL: ITS VOLUME IS ON THE INSTRUMENT");
        return;
    }
    id = e == ENG_VA ? VA_VOL : e == ENG_KEYS ? KY_VOL : SP_VOL;
    v = lp_clamp(synth_param(t, id) + delta * step, 0, 127);
    push(OP_PARAM, t, id, v);
    fmt_int(b, v * 100 / 127);
    cat(b, "%", sizeof b);
    {
        char l[20];
        scopy(l, TRACK_NAME[t], sizeof l);
        cat(l, " VOLUME", sizeof l);
        pop(l, b, v * 256 / 127);
    }
}

/* The keyboard's knobs step every half cycle (smk_input.h): right for a 0..127 setting, too fine for a choice (an
 * engine, a preset, a mode, a switch, a small range), which moves one a whole cycle (NOTCH steps) turned the same way.
 * Turning back starts over and a pause forgets a part turn, so a knob nudged on letting go, or half turned and left,
 * never picks the next one (10 Dec: ORGAN went on to MALLETS). A fast turn keeps what is over a choice */
#define NOTCH 2
#define NOTCH_FORGET_MS 1000u

static int notch(int k, int delta)
{
    static int8_t acc[LP_NENC];
    static uint32_t at[LP_NENC];
    int a = acc[k], n;
    if (APP.now - at[k] >= NOTCH_FORGET_MS || (a < 0) != (delta < 0))
        a = 0;
    at[k] = APP.now;
    a = lp_clamp(a + delta, -100, 100);
    n = a / NOTCH;
    acc[k] = (int8_t)(a - n * NOTCH);
    return n;
}

/* (28 Dec, Marius) knob 6 on a kit: a ready-made beat, the next one or the one before; over drums of one's own, asked */
static void steps_beat(int t, int d)
{
    int id = looper_beat_next(t, d), s;
    char m[40], n[4];
    if (id < 0) {
        scopy(m, "NO BEATS IN ", sizeof m);
        fmt_int(n, looper_meter_num());
        cat(m, n, sizeof m);
        cat(m, "/", sizeof m);
        fmt_int(n, looper_meter_den());
        cat(m, n, sizeof m);
        cat(m, " YET", sizeof m);
        toast(m);
        return;
    }
    for (s = 0; s < 4; s++)
        if (!looper_step_free(t, s)) {           /* (a coarse quantize would pile its hits up) */
            toast("BEATS NEED QUANTIZE 1/16 OR OFF");
            return;
        }
    if (looper_beat_own(t))
        ask_open(ASK_BEAT, id);
    else
        st_op(ST_BEAT, 128 + d, 0);
}

/* pick: the choices to move (a list, a switch); delta: the steps, for a setting */
static void steps_knob(int k, int delta, int pick)
{
    static const uint8_t WHAT[5] = {ST_PICK, ST_PITCH, ST_MOVE, ST_LEN, ST_VEL};
    int t = APP.sel, kit = synth_engine(t) == ENG_DRUMS, has = looper_has_loop(&LP.t[t]), d = pick > 0 ? 1 : -1;
    if ((k != 4 && !pick) || (k == 5 && !kit) || (k == 3 && kit) || steps_recording())   /* (a kit's hits have no length) */
        return;
    APP.dirty = 1;
    if (k == 1 && kit) {                         /* the sound the pads put */
        synth_set_edit_slot(t, lp_clamp(synth_edit_slot(t) + d, 0, 15));
        steps_none();
    } else if (k == 6) {                         /* the loop's length: as the LOOP page's; empty: of the one to come */
        if (has) {
            loop_length(t, pick);
        } else {
            APP.st_bars = (uint8_t)lp_clamp(d > 0 ? 2 * APP.st_bars : APP.st_bars / 2, 1, LP_MAXLEN / LP_BAR);
            steps_none();
        }
    } else if (k == 7) {
        APP.st_view = (uint8_t)lp_clamp(APP.st_view + d, 0, app_st_views(0, 0) - 1);
        steps_none();
    } else if (k == 5) {
        steps_beat(t, d);
    } else if (!has) {
        toast("NO NOTES YET");
    } else if (k == 0) {
        APP.st_arm = -1;
        st_op(ST_PICK, 128 + d, steps_note());
        steps_hear(350);
    } else if (!app_st_hand()) {
        toast(kit ? "TAP A STEP OR PICK A HIT FIRST" : "TAP A STEP OR PICK A NOTE FIRST");
    } else {
        if (k == 2)
            APP.st_arm = -1;
        st_op(WHAT[k], 128 + (k == 4 ? lp_clamp(delta * APP.knob_speed, -127, 127) : d), 0);
        if (k == 1 || k == 4)
            steps_hear(350);
    }
}

static void knob_turn(int k, int delta, int pick)
{
    int t = APP.sel;
    track_lp_t *tr = &LP.t[t];
    char b[16];
    {   /* the knobs have no detents: slow turns move a step at a time, faster ones further (x2, x4, x8), so a
         * 0..127 setting crosses in about a turn turned briskly (it took 12 turns) */
        static uint32_t at[LP_NENC];
        uint32_t dt = APP.now - at[k];
        int n = delta < 0 ? -delta : delta;
        at[k] = APP.now;
        if (n > 1)                               /* several steps since the last look: as fast */
            dt /= (uint32_t)n;
        APP.knob_speed = (uint8_t)(dt >= 100u ? 1 : dt >= 40u ? 2 : dt >= 15u ? 4 : 8);
    }
    if (APP.shift && k < 2) {                    /* SHIFT + knob 1: the master volume; + knob 2: the track's, any page */
        APP.shift_used = 1;
        if (!APP.shift_held)                     /* tapped: on while the knob turns, 1.5 s after */
            APP.shift_until = APP.now + 1500u;
        volume_knob(k, delta);
        return;
    }
    APP.last_knob = (uint8_t)k;
    if (APP.ask && APP.ask != ASK_METER) {       /* (22 Dec) a question: the knobs are the song's name, or nothing */
        if (APP.ask == ASK_SAVE && pick)
            saveas_letter(k, pick);
        APP.dirty = 1;
        return;
    }
    switch (APP.page) {
    case PG_MAIN:
    case PG_SOUND:
        edit_param(k, delta, pick);
        return;
    case PG_STEPS:
        steps_knob(k, delta, pick);
        break;
    case PG_LOOP:
        if (k == 4)                              /* (swing: a setting; the rest are choices) */
            push(OP_SWING, t, lp_clamp(tr->swing + delta * 2 * APP.knob_speed, 0, 127), 0);
        else if (!pick)
            break;
        else if (k == 0)
            set_quant(t, pick > 0, tr->q_grid, tr->q_str);
        else if (k == 1)
            set_quant(t, tr->q_on, lp_clamp(tr->q_grid + pick, 0, QG_COUNT - 1), tr->q_str);
        else if (k == 2)
            set_quant(t, tr->q_on, tr->q_grid, lp_clamp(tr->q_str + pick * 5, 0, 100));
        else if (k == 3)
            push(OP_MODE, t, pick > 0, 0);
        else if (k == 5)
            loop_length(t, pick);
        else if (k == 6 && pick < 0) {
            if (looper_auto_lanes(tr)) {
                push(OP_CLEARAUTO, t, 0, 0);
                toast("KNOB MOVES CLEARED");
            }
        } else if (k == 7)
            transpose(t, pick > 0 ? 1 : -1, 0);
        break;
    case PG_FX: {
        /* the FX pages (FX_PAGES): the track's (its sends, pan and duck: parameters, recorded like its knobs), then
         * the shared effects (the master level: SHIFT + knob 1) */
        const fxknob_t *d = &FX_PAGES[APP.fx_page % FX_NPAGES][k & 7];
        int step = APP.knob_speed;
        if (!d->label)
            break;
        if (d->track) {
            if (synth_engine(t) == ENG_EXT && d->id != FX_VEL) {   /* (its velocity goes out with its notes) */
                toast("EXTERNAL: ITS SOUND IS ELSEWHERE");
                break;
            }
            push(OP_PARAM, t, d->id == FX_DLY && synth_engine(t) == ENG_DRUMS ? SP_E6 : d->id,   /* (a kit's: its DLY) */
                 lp_clamp(fx_knob_value(t, d) + delta * step, 0, 127));
        } else if (d->id == FXG_TIME || d->id == FXG_SCSRC || d->id == FXG_MTYPE) {
            if (pick)
                push(OP_FX, d->id, lp_clamp(synth_fx(d->id) + (pick > 0 ? 1 : -1), 0,
                                        d->id == FXG_TIME ? FX_NTIMES - 1 : d->id == FXG_MTYPE ? 1 : 8), 0);
        } else {
            push(OP_FX, d->id, lp_clamp(synth_fx(d->id) + delta * step, 0, 127), 0);
        }
        break;
    }
    case PG_ARP: {                               /* (all choices) */
        const arp_set_t *as = &ARP.s[t];
        int d1 = pick > 0 ? 1 : -1;
        if (APP.apage && k == 7) {               /* (22 Dec) how hard every chord pad plays, % */
            APP.ch_vel = (uint8_t)lp_clamp(APP.ch_vel + delta * APP.knob_speed, CH_VEL_MIN, 100);
            settings_changed();
            APP.dirty = 1;
            break;
        }
        if (APP.apage && synth_engine(t) == ENG_DRUMS) {
            if (pick)
                toast("CHORDS: NOT ON A DRUM TRACK");
            break;
        }
        if (!pick && !(APP.apage && k == 2))     /* (the root: every click) */
            break;
        if (APP.apage) {                         /* (2 Jan) the chords page: the pad in hand, its chord, learn, the keys */
            if (k == 0) {
                chord_pick(t, lp_clamp(APP.ce_slot + d1, 0, CH_SLOTS - 1));
            } else if (k <= 4) {
                pad_edit_knob(t, k, d1, delta * APP.knob_speed);
            } else if (k == 5) {
                if (pick > 0) {
                    if (APP.ch_learn != t + 1)
                        chord_wait(t, 0);
                    toast("PLAY THE CHORD, THEN LET GO");
                } else if (APP.ch_learn) {
                    APP.ch_learn = 0;
                    toast("LEARNING CANCELLED");
                }
            } else {                             /* what the keys play */
                chord_set_t *c = &APP.chord[t];
                int w = lp_clamp(app_keys_chord(t) + d1, 0, 3);
                c->inv = c->bass = 0;
                c->mode = (uint8_t)(w == 2 ? CM_SCALE3 : w == 3 ? CM_SCALE4 : CM_OFF);
                if (w == 1)
                    keys_take(t);
            }
            jam_touch = 1;
            APP.dirty = 1;
            break;
        }
        if (k == 0)                              /* (22 Dec: on / off is the ARP button's alone) */
            push(OP_ARP, t, AS_MODE, lp_clamp(as->mode + d1, 0, AM_COUNT - 1));
        else if (k == 1)
            push(OP_ARP, t, AS_RATE, lp_clamp(as->rate + d1, 0, AR_COUNT - 1));
        else if (k == 2)
            push(OP_ARP, t, AS_OCT, lp_clamp(as->oct + d1, 1, 4));
        else if (k == 3)
            push(OP_ARP, t, AS_GATE, lp_clamp(as->gate + d1 * 5, 10, 100));
        else if (k == 4)
            push(OP_ARP, t, AS_LATCH, pick > 0);
        else if (k == 5)
            push(OP_REPEAT, pick > 0, ARP.rep_rate, 0);
        else if (k == 6)
            push(OP_REPEAT, ARP.rep_on, lp_clamp(ARP.rep_rate + d1, 0, AR_COUNT - 1), 0);
        break;
    }
    case PG_SESSION:
        if (k == 0 && pick) {
            APP.sess_mode = (uint8_t)lp_clamp(APP.sess_mode + (pick > 0 ? 1 : -1), SM_SAVE, SM_START);
            if (APP.sess_mode == SM_SETUPS && !NSETUPS)   /* (none built in: LP_SETUPS) */
                APP.sess_mode = (uint8_t)(pick > 0 ? SM_LAST : SM_DELETE);
        } else if (k == 1 && pick && APP.sess_mode == SM_START) {   /* (22 Dec) START-UP, knob 2: where I left off */
            int was = APP.start_slot == START_JAM;
            if (pick > 0 && !was) {
                APP.start_slot = START_JAM;
                toast("LOUPE STARTS WHERE YOU LEFT OFF");
                jam_touch = 1;                   /* (what's here now: kept at the next rest, as after a stop) */
                APP.stop_at = APP.now;
                settings_changed();
            } else if (pick < 0 && was) {
                APP.start_slot = -1;
                toast("LOUPE STARTS AS IT CAME");
                settings_changed();
            }
        }
        break;
    case PG_CPU:                                 /* knob 1: the second core off / on (to compare, 4 Dec) */
        if (k == 0 && pick && (pick < 0) == (synth_cores() == 2)) {
            synth_second_core_on(pick > 0);
            toast(synth_cores() == 2 ? "2 CORES" : pick > 0 ? "CORE 2 NOT AVAILABLE" : "1 CORE");
            APP.dirty = 1;
        }
        return;
    case PG_SONG: {                              /* (17 Dec) knob 1 the step in hand, 2 its scene (END: the song ends
                                                  * before it), 3 its bars, 4 the song on or off, 5 its end */
        int st = APP.song_cur % LP_SONG_STEPS;
        if (k == 0 && pick) {
            APP.song_cur = (uint8_t)lp_clamp(st + (pick > 0 ? 1 : -1), 0, LP_SONG_STEPS - 1);
        } else if (k == 1 && pick) {
            push(OP_SONG, 2 + st, lp_clamp(LP.song.sc[st] + (pick > 0 ? 1 : -1), 0, LP_SONG_NONE), LP.song.bars[st]);
        } else if (k == 2) {
            push(OP_SONG, 2 + st, LP.song.sc[st], lp_clamp(LP.song.bars[st] + delta * APP.knob_speed, 1, 64));
        } else if (k == 3 && pick) {
            if (pick > 0 && !looper_song_len()) {
                toast("NO STEPS YET: THE SCENE PADS WRITE THEM");
            } else {
                push(OP_SONG, 0, pick > 0, 0);
                toast(pick < 0 ? "SONG OFF" : LP.xport == XP_STOPPED ? "SONG ON: PLAY STARTS IT" : "SONG ON: FROM THE NEXT BAR");
            }
        } else if (k == 4 && pick) {
            push(OP_SONG, 1, pick > 0, 0);
        }
        APP.dirty = 1;
        break;
    }
    case PG_GLOBAL:
        if (APP.gpage == 2) {                    /* (21 Dec) page 3: the time signature: beats, the beat, grouping */
            int wait = APP.ask == ASK_METER, d1 = pick > 0 ? 1 : -1;
            int num = wait ? APP.mt_num : looper_meter_num(), den = wait ? APP.mt_den : looper_meter_den();
            int g = wait ? APP.mt_groups : looper_meter_groups();
            int none = den > 4 && g == (1 << num) - 1;   /* (22 Dec) no grouping, in eighths or sixteenths: it stays so */
            if (!pick)
                break;
            if (recording()) {
                toast("STOP RECORDING FIRST");
                break;
            }
            if (k == 0) {
                num = lp_clamp(num + d1, 1, LP_MAXNUM);
                g = 0;                           /* (the usual grouping for it) */
            } else if (k == 1) {
                den = lp_clamp((den == 16 ? 2 : den == 8 ? 1 : 0) + d1, 0, 2);
                den = 4 << den;
                g = 0;
            } else if (k == 2) {
                uint16_t opts[LP_MAXGROUPINGS];
                int n = looper_groupings(num, opts), i, cur = 0;
                for (i = 0; i < n; i++)
                    if (opts[i] == g)
                        cur = i;
                g = opts[lp_clamp(cur + d1, 0, n - 1)];
            } else if (k == 3 && !wait) {        /* (26 Dec) RECORD UP TO: a first take closes by itself after so many bars */
                int top = LP_MAXLEN / LP_BAR, b = lp_clamp(looper_take_max() / LP_BAR + d1, 1, top);
                lp_take_bars = (uint8_t)(b == top ? LP_MAXBARS : b);   /* (the longest stays the longest in any other) */
                settings_changed();
                break;
            } else {
                break;
            }
            if (g == 0)
                g = none && den > 4 ? (1 << num) - 1 : looper_default_groups(num, den);
            APP.ask = ASK_NONE;
            if (num == looper_meter_num() && den == looper_meter_den() && g == looper_meter_groups())
                break;                           /* (back where it was) */
            if (any_music() && (num != looper_meter_num() || den != looper_meter_den())) {
                /* (22 Dec) another time signature is another song (Marius): shown as it is turned; > deletes the song
                 * and starts one in it on the same tracks, < keeps it. (The grouping alone changes at once) */
                APP.mt_num = (uint8_t)num;
                APP.mt_den = (uint8_t)den;
                APP.mt_groups = (uint16_t)g;
                APP.ask = ASK_METER;
                break;
            }
            push(OP_METER, num | (den == 16 ? 2 : den == 8 ? 1 : 0) << 5, g & 255, g >> 8);
            jam_touch = 1;
            break;
        }
        if (APP.gpage) {                         /* (17 Dec) page 2: velocity, the pedal, the scale */
            if (k == 0 && pick) {
                APP.vel_keys = (uint8_t)lp_clamp(APP.vel_keys + (pick > 0 ? 1 : -1), 0, VC_COUNT - 1);
                settings_changed();
            } else if (k == 1 && pick) {
                APP.vel_pads = (uint8_t)lp_clamp(APP.vel_pads + (pick > 0 ? 1 : -1), 0, VC_COUNT - 1);
                settings_changed();
            } else if (k == 2) {
                APP.vel_fixed = (uint8_t)lp_clamp(APP.vel_fixed + delta * APP.knob_speed, 1, 127);   /* (sped up as the others) */
                settings_changed();
            } else if (k == 3 && pick) {
                APP.pedal_on = pick > 0;
                if (!APP.pedal_on)
                    loupe_pedal(0);
                else
                    pedal_relearn = 1;           /* (its rest taken again: a pedal plugged in since power-up) */
                toast(APP.pedal_on ? "SUSTAIN PEDAL: ON" : "SUSTAIN PEDAL: OFF");
                settings_changed();
            } else if (k == 4 && pick) {
                APP.scale = (uint8_t)lp_clamp(APP.scale + (pick > 0 ? 1 : -1), 0, SC_COUNT - 1);
            } else if (k == 5 && pick) {
                APP.sroot = (uint8_t)((APP.sroot + 12 + (pick > 0 ? 1 : -1)) % 12);
            } else if (k == 6) {                 /* (22 Dec) how hard a pad must be hit to count */
                APP.pad_min = (uint8_t)lp_clamp(APP.pad_min + delta * APP.knob_speed, 1, PAD_MIN_TOP);
                settings_changed();
            }
            break;
        }
        if (k == 0 && looper_following()) {
            toast("THE TEMPO FOLLOWS THE CLOCK");
        } else if (k == 0) {
            /* whole numbers: from a tapped (or a setup's) 120.4 the first step is to 121 or 120 (22 Dec: it went on to
             * 121.4, and never back to a whole one) */
            int bpm10 = delta > 0 ? (LP.bpm10 / 10 + delta) * 10 : ((LP.bpm10 + 9) / 10 + delta) * 10;
            bpm10 = lp_clamp(bpm10, LP_BPM_MIN * 10, LP_BPM_MAX * 10);
            push(OP_TEMPO, bpm10 & 255, bpm10 >> 8, 0);
        } else if (k == 1 && pick) {
            push(OP_CLOSEQ, lp_clamp(LP.close_q + pick, 0, 2), 0, 0);
        } else if (k == 2 && pick) {
            push(OP_COUNTIN, pick > 0, 0, 0);
        } else if (k == 3) {
            APP.met_level = (uint8_t)lp_clamp(APP.met_level + delta * 4, 0, 127);
            push(OP_CLICK, APP.met_level, 0, 0);
        } else if (k == 4 && pick) {             /* the metronome on USB audio too (12 Dec: off, OBS recorded it) */
            APP.usb_click = pick > 0;
            synth_set_usb_click(APP.usb_click);
            toast(APP.usb_click ? "METRONOME ON USB: ON" : "METRONOME ON USB: OFF");
            settings_changed();
        } else if (k == 5 && pick) {
            int src = lp_clamp(LP.clock_src + (pick > 0 ? 1 : -1), CLK_INT, caps & LP_CAP_NO_TRS_IN ? CLK_USB : CLK_TRS);
            if (src != LP.clock_src) {
                push(OP_CLKSRC, src, 0, 0);
                toast(src == CLK_INT ? "CLOCK: LOUPE LEADS" : src == CLK_USB ? "CLOCK: FOLLOWS USB" : "CLOCK: FOLLOWS TRS");
                settings_changed();
            }
        } else if (k == 6 && pick) {
            APP.theme = (uint8_t)lp_clamp(APP.theme + (pick > 0 ? 1 : -1), 0, LP_NTHEMES - 1);
            settings_changed();
        } else if (k == 7 && looper_following()) {
            toast("THE TEMPO FOLLOWS THE CLOCK");
        } else if (k == 7) {                     /* the tempo in tenths (SHIFT + knob 1 is the master volume) */
            int bpm10 = lp_clamp(LP.bpm10 + delta, LP_BPM_MIN * 10, LP_BPM_MAX * 10);
            push(OP_TEMPO, bpm10 & 255, bpm10 >> 8, 0);
        }
        break;
    case PG_PATCH:                               /* (choices: the preset, the engine) */
        if (!pick) {
        } else if (k == 0) {
            patch_step(t, pick, 0);
        } else if (k == 1) {
            static const char *const full[ENG_COUNT] = {"VA SYNTH", "DRUMS", "DX7 KEYS", "EXTERNAL", "ORGAN",
                                                        "MALLETS", "PLUCKED", "STRING MACHINE",
                                                        "WAVETABLE", "PIANO"};
            static const uint8_t order[ENG_COUNT] = {ENG_VA, ENG_DRUMS, ENG_KEYS, ENG_PIANO, ENG_ORGAN,
                                                     ENG_MALLET, ENG_PLUCK, ENG_STRINGS,
                                                     ENG_WAVE, ENG_EXT};   /* (EXT last; 17 Dec: the piano by the keys) */
            int at = 0, e;
            char b[24] = "ENGINE: ";
            while (at < ENG_COUNT - 1 && order[at] != synth_engine(t))
                at++;
            e = order[lp_clamp(at + pick, 0, ENG_COUNT - 1)];
            if (e != synth_engine(t)) {
                push(OP_ENGINE, t, e, 0);
                cat(b, full[e], sizeof b);
                toast(b);
            }
        } else if (k == 2 && pick > 0) {         /* (22 Dec) knob 3 right: SAVE AS (as SHIFT + PATCH) */
            saveas_open(t);
            APP.sa_at = APP.now;
        } else if (k == 3 && synth_engine(t) != ENG_EXT) {   /* (24 Dec) knob 4: MIDI OUT, off or a channel */
            push(OP_PARAM, t, FX_MOUT, lp_clamp(synth_param(t, FX_MOUT) + pick, 0, 16));
        }
        break;
    case PG_SAVEAS:                              /* a letter a knob */
        if (pick && (k != 2 || !APP.sa_at || APP.now - APP.sa_at > 700u))   /* (not the turn of knob 3 that opened it) */
            saveas_letter(k, pick);              /* (a choice: no speed-up, letters are few) */
        break;
    default:
        break;
    }
    (void)b;
    APP.dirty = 1;
}

static int knob_ok(int k, int delta)
{
    if (APP.splash) {                            /* (a knob ends the start screen too: it has no release) */
        APP.splash = 0;
        APP.dirty = 1;
        return 0;
    }
    return delta && k >= 0 && k < LP_NENC;
}

void loupe_encoder(int k, int delta)             /* each step a choice too (the emulator's wheel, a MIDI knob) */
{
    APP.input_at = APP.now;
    if (knob_ok(k, delta))
        knob_turn(k, delta, delta);
}

void loupe_knob(int k, int steps)                /* the keyboard's own knobs: a choice a whole cycle */
{
    APP.input_at = APP.now;
    if (knob_ok(k, steps))
        knob_turn(k, steps, notch(k, steps));
}

void loupe_fader(int i, int v)
{
    int t;
    char b[8];
    if (i < 0 || i >= LP_NFADERS)
        return;
    t = APP.fbank * 4 + i;
    v = lp_clamp(v, 0, 127);
    if (!APP.fader_pick[i]) {                    /* take over only once it reaches the level (nothing jumps) */
        int cur = synth_level(t), d = v - cur;
        if (d > 3 || d < -3) {
            char lbl[20];
            scopy(lbl, TRACK_NAME[t], sizeof lbl);
            cat(lbl, d > 0 ? " LEVEL v" : " LEVEL ^", sizeof lbl);
            fmt_int(b, cur * 100 / 127);
            pop(lbl, b, cur * 2);
            return;
        }
        APP.fader_pick[i] = 1;
    }
    push(OP_LEVEL, t, v, 0);
    {
        char lbl[20];
        scopy(lbl, TRACK_NAME[t], sizeof lbl);
        cat(lbl, " LEVEL", sizeof lbl);
        fmt_int(b, v * 100 / 127);
        pop(lbl, b, v * 2);
    }
}

void loupe_wheel(int which, int v)
{
    if (which == 0) {
        v = lp_clamp(v, 0, 16383);
        push(OP_BEND, APP.sel, v & 127, v >> 7);
    } else {
        push(OP_MOD, APP.sel, lp_clamp(v, 0, 127), 0);
    }
}

/* a note from an outside keyboard: on a drum track it takes the same drum layouts as the keybed, A from note 36
 * (General MIDI's drums 36-47, and its hand percussion 60-71 on PERC), B an octave up, and so on */
static int ext_note(int note)
{
    if (synth_engine(APP.sel) == ENG_DRUMS)
        return drum_key(APP.sel, note % 12, note / 12 + 1);
    return scale_note(APP.sel, note);
}

void loupe_midi_rt(int port, int byte)
{
    if (byte == 0xF8 || byte == 0xFA || byte == 0xFB || byte == 0xFC)
        push(OP_RT, port, byte, 0);
}

void loupe_midi_in(const uint8_t *m, int len)
{
    int st, ch;
    if (len < 2)
        return;
    st = m[0] & 0xF0;
    ch = m[0] & 0x0F;
    (void)ch;
    switch (st) {
    case 0x90:
        if (len >= 3 && m[2]) {
            int n = ext_note(m[1] & 127), v = m[2];
            ext_held[m[1] & 127] = (uint8_t)(n + 1);
            if (synth_engine(APP.sel) == ENG_DRUMS)
                v = drum_vel(APP.sel, m[1] % 12, (m[1] & 127) / 12 + 1, v);
            play_note(n, v, 1);
            break;
        }
        /* velocity 0 is a note-off */
        /* fall through */
    case 0x80: {
        int n = ext_held[m[1] & 127] ? ext_held[m[1] & 127] - 1 : ext_note(m[1] & 127);
        ext_held[m[1] & 127] = 0;
        play_note(n, 0, 0);
        break;
    }
    case 0xA0:                                   /* polyphonic pressure (pads): as channel pressure */
        if (len >= 3)
            push(OP_PRESS, APP.sel, m[2] & 127, 0);
        break;
    case 0xE0:
        if (len >= 3)
            loupe_wheel(0, (m[1] & 127) | (m[2] & 127) << 7);
        break;
    case 0xB0:
        if (len >= 3 && m[1] == 1)
            loupe_wheel(1, m[2] & 127);
        else if (len >= 3 && m[1] == 64)        /* (17 Dec) a sustain pedal on the other keyboard */
            loupe_pedal(m[2] >= 64);
        break;
    case 0xD0:
        push(OP_PRESS, APP.sel, m[1] & 127, 0);
        break;
    default:
        break;
    }
}

/* (17 Dec) the last jam, kept by itself (LP_AUTO_SLOT): when the jam changed, the loops are stopped, nothing records,
 * nothing sounds and nothing was touched for 3 s (writing the flash silences the sound a moment: never while it
 * plays), right after a stop or at most every 30 s. Only a jam with loops; one too big for the 16 KiB: told once */
static int all_quiet(void)
{
    int t;
    for (t = 0; t < LP_NTRK; t++)
        if (synth_voices(t))
            return 0;
    return 1;
}

static void autosave(uint32_t now)
{
    if (LP.xport != XP_STOPPED) {
        APP.was_playing = 1;
        return;
    }
    if (APP.was_playing) {                       /* just stopped */
        APP.was_playing = 0;
        APP.stop_at = now;
    }
    if (!APP.start_told && !APP.splash) {        /* (22 Dec) after the start screen: the start-up slot, then ... */
        APP.start_told = 1;
        if (APP.start_slot == START_JAM)
            toast("STARTED WHERE YOU LEFT OFF");
        else
            slot_toast("STARTED WITH SLOT ", APP.cur_slot, "");
    } else if (!APP.auto_told && !APP.splash && (int32_t)(now - APP.toast_until) >= 0) {
        APP.auto_told = 1;                       /* ... the last jam, once */
        toast("YOUR LAST JAM IS KEPT: SHIFT + GLOBE");
    }
    if (!jam_touch || recording() || APP.load_slot >= 0 || APP.load_setup >= 0 || susp_req
        || now - APP.input_at < 3000u || now - APP.stop_at < 3000u
        || (APP.auto_at && now - APP.auto_at < 30000u && (int32_t)(APP.stop_at - APP.auto_at) <= 0) || !all_quiet())
        return;
    jam_touch = 0;
    if (!any_loop() && APP.start_slot != START_JAM)   /* (22 Dec: starting where it left off, a jam without loops too:
                                                        * the sounds and settings as they were) */
        return;
    if (session_size_bound() > LP_AUTO_LEN) {
        if (!APP.auto_big)
            toast("THIS JAM IS TOO BIG TO KEEP BY ITSELF: SAVE IT");
        APP.auto_big = 1;
        return;
    }
    APP.auto_big = 0;
    APP.auto_at = now | 1u;
    if (session_save(LP_AUTO_SLOT))
        session_info(LP_AUTO_SLOT, &APP.auto_info);
}

/* ------------------------------------------------------------ periodic --- */
void loupe_control(uint32_t now)
{
    int i;
    APP.now = now;
    if (ops_ran) {                               /* (what they changed: on the screen, whole) */
        ops_ran = 0;
        APP.dirty = 1;
    }
    if (APP.splash) {
        if (!APP.splash_t0)
            APP.splash_t0 = now | 1u;
        APP.splash_ms = (int32_t)(now - APP.splash_t0);
        if (APP.splash_ms >= SPLASH_MS)
            APP.splash = 0;
        APP.dirty = 1;
    }
    if (APP.page == PG_CPU && now - APP.prof_at >= 1000u) {   /* the CPU page: a second's measure */
        synth_prof_take(&APP.prof);
        APP.prof_at = now;
        APP.dirty = 1;
    }
    if (APP.shift && !APP.shift_held && (int32_t)(now - APP.shift_until) >= 0) {
        APP.shift = 0;                           /* a tapped SHIFT ran out */
        APP.dirty = 1;
    }
    if ((APP.load_slot >= 0 || APP.load_setup >= 0) && susp_ack)
        APP.ask = ASK_NONE;                      /* (asked for from the computer meanwhile) */
    if (APP.load_slot >= 0 && susp_ack) {        /* the audio is held: load */
        int s = APP.load_slot, ok;
        q_tail = q_head;                         /* what was queued was for the old session */
        ok = session_load(s);
        lp_memset(APP.fader_pick, 0, sizeof APP.fader_pick);   /* the faders take over at the loaded levels */
        APP.load_slot = -1;
        susp_req = 0;
        if (ok && APP.starting) {                /* (22 Dec) at power-up: the start-up slot, or where it left off (told
                                                  * after the start screen) */
            APP.cur_slot = (int8_t)(s == LP_AUTO_SLOT ? -1 : s);
            APP.start_told = 0;
        } else if (ok && s == LP_AUTO_SLOT) {    /* (17 Dec) the last jam: saved in no slot */
            APP.cur_slot = -1;
            APP.page = PG_MAIN;
            toast("THE LAST JAM IS BACK");
        } else if (ok) {
            APP.cur_slot = (int8_t)s;
            APP.page = PG_MAIN;
            slot_toast("LOADED SLOT ", s, "");
        } else if (s == LP_AUTO_SLOT) {
            toast("THE LAST JAM CAN'T BE READ");
        } else {
            slot_toast("SLOT ", s, " CAN'T BE READ");
        }
        jam_touch = 0;                           /* (as kept: nothing to keep again; (22 Dec) starting where it left off,
                                                  * a slot loaded is where it is now: kept at the next rest) */
        if (ok && s != LP_AUTO_SLOT && APP.start_slot == START_JAM) {
            jam_touch = 1;
            APP.stop_at = now;                   /* (as a stop: kept 3 s on, not held back by the 30 s) */
        }
        APP.starting = 0;
    }
    if (APP.load_setup >= 0 && susp_ack) {       /* (16 Dec) a setup, the same way */
        const setup_t *su = &SETUPS[APP.load_setup];
        int ok, i;
        char t[40];
        q_tail = q_head;
        ok = session_load_mem(su->data, su->len);
        lp_memset(APP.fader_pick, 0, sizeof APP.fader_pick);
        APP.load_setup = -1;
        susp_req = 0;
        if (ok) {
            for (i = 0; i < LP_NTRK; i++)        /* (a setup made on a keyboard: its user patches are that keyboard's) */
                synth_set_user(i, 0);
            APP.cur_slot = -1;                   /* (saved nowhere yet: SAVE asks for a slot) */
            for (i = 0; i < UP_NAME && su->name[i]; i++)   /* (its name, as far as it fits) */
                APP.song[i] = su->name[i];
            APP.song[i] = 0;
            APP.page = PG_MAIN;
            if (APP.start_slot == START_JAM) {   /* (22 Dec: where it left off, kept at the next rest) */
                jam_touch = 1;
                APP.stop_at = now;
            }
            scopy(t, su->name, sizeof t);
            cat(t, ": KEY OF ", sizeof t);
            cat(t, su->key, sizeof t);
            toast(t);
        } else {
            toast("THE SETUP CAN'T BE READ");
        }
        APP.dirty = 1;
    }
    if (APP.ask == ASK_METER && (APP.page != PG_GLOBAL || APP.gpage != 2))   /* (its page left) */
        APP.ask = ASK_NONE;
    if (APP.copy_on && (int32_t)(now - APP.copy_until) >= 0) {
        APP.copy_on = 0;
        APP.dirty = 1;
    }
    if (APP.settings_at && now - APP.settings_at > 1500u && !recording() && LP.xport == XP_STOPPED && all_quiet()) {
        /* at rest, with the loops stopped and (26 Dec) nothing sounding: written once (the sector's erase silences the
         * sound ~20-50 ms; a master volume turned during a loop is saved when it stops) */
        settings_t st;
        st.theme = APP.theme;
        st.clock_src = LP.clock_src;
        st.master = (uint8_t)synth_fx(FXG_MASTER);
        st.usb_click = APP.usb_click;
        st.vel_keys = APP.vel_keys;
        st.vel_pads = APP.vel_pads;
        st.vel_fixed = APP.vel_fixed;
        st.pedal_on = APP.pedal_on;
        st.pad_min = APP.pad_min;
        st.take_bars = lp_take_bars;
        st.ch_vel = APP.ch_vel;
        st.start_slot = APP.start_slot;
        settings_save(&st);
        APP.settings_at = 0;
    }
    autosave(now);
    steps_control(now);
    if (LP.scene_full) {                         /* a scene copy that didn't fit on a track */
        uint8_t f = LP.scene_full;
        char m[40];
        LP.scene_full = 0;
        for (i = 0; i < LP_NTRK && !(f >> i & 1); i++)
            ;
        m[0] = 0;
        cat(m, TRACK_NAME[i], (int)sizeof m);
        cat(m, " FULL: NOT COPIED", (int)sizeof m);
        toast(m);
    }
    for (i = 8; i < 16; i++) {                   /* SCENES: SHIFT + a scene held 1 s clears it */
        uint32_t held = now - APP.pad_down[i];
        if (!APP.pad_down[i])
            continue;
        if (APP.padmode == PM_SCENES) {
            int s = i - 8;
            if (!APP.pad_long[i] && held > 1000u && looper_scene_used(s)) {
                APP.pad_long[i] = 2;
                push(OP_SCENE_CLEAR, s, 0, 0);
                if (s == LP.scene && LP.scene_prev != s && looper_scene_used(LP.scene_prev)) {
                    char m[40], d[4];
                    m[0] = 0;
                    cat(m, "SCENE ", (int)sizeof m);
                    fmt_int(d, s + 1);
                    cat(m, d, (int)sizeof m);
                    cat(m, " CLEARED: BACK TO ", (int)sizeof m);
                    scene_msg(m, LP.scene_prev + 1, "");
                } else {
                    scene_msg("SCENE ", s + 1, " CLEARED");
                }
            }
        }
    }
    if (APP.pop_until && (int32_t)(now - APP.pop_until) >= 0) {
        APP.pop_until = 0;
        APP.dirty = 1;
    }
    if (APP.toast_until && (int32_t)(now - APP.toast_until) >= 0) {
        APP.toast_until = 0;
        APP.dirty = 1;
    }
}

int loupe_screen_dirty(void)
{
    static uint8_t rec_was;
    int d = APP.dirty || LP.xport != XP_STOPPED;
    int i, rec = 0;
    for (i = 0; i < LP_NTRK; i++)                /* (22 Dec: the header's red goes when the recording does) */
        rec |= looper_recording(&LP.t[i]) || LP.t[i].state == TS_ARMED;
    d |= rec != rec_was;
    rec_was = (uint8_t)rec;
    for (i = 0; i < LP_NTRK && !d; i++)
        d = LP.t[i].state == TS_ARMED;
    APP.dirty = 0;
    return d;
}

void loupe_screen_band(uint16_t *buf, int y0, int h)
{
    gfx_band(buf, y0, h);
    ui_draw();
}

/* -------------------------------------------------------- pads and LEDs --- */
static uint32_t scale_rgb(uint32_t c, int k)    /* k / 256 */
{
    uint32_t r = ((c >> 16) & 255) * (uint32_t)k >> 8, g = ((c >> 8) & 255) * (uint32_t)k >> 8, b = (c & 255) * (uint32_t)k >> 8;
    return r << 16 | g << 8 | b;
}

static int blink(uint32_t period)
{
    return (APP.now / (period / 2u)) & 1u;
}

/* on for the first half of each beat (n 2: of each half beat): with the loops while they play, at the tempo while not */
static int beat_blink(int n)
{
    if (LP.xport == XP_PLAYING || LP.xport == XP_COUNTIN) {
        int32_t sub = LP_PPQN / n, ph = LP.gtick % sub;
        return (ph < 0 ? ph + sub : ph) < sub / 2;
    } else {
        uint32_t per = 600000u / (uint32_t)(LP.bpm10 ? LP.bpm10 : 1200) / (uint32_t)n;
        return APP.now % per < per / 2u;
    }
}

/* OCT- / OCT+ (5 Dec): the selected track's octave: one away lit, two blinking with the beat, three twice a beat */
static int oct_led(int up)
{
    int o = APP.oct[APP.sel], a = o < 0 ? -o : o;
    if (!o || (o > 0) != up)
        return 0;
    return a == 1 ? 1 : beat_blink(a == 2 ? 1 : 2);
}

/* (21 Dec) a chord pad's light: lit if it has a chord, white while held, the last one played (on the chords page: the
 * one in hand) brighter, the one learning blinking */
static uint32_t chord_pad_rgb(int i)
{
    uint32_t c = TRACK_RGB[APP.sel];
    int slot = chord_pad_slot(i), k, hand = chords_open() ? APP.ce_slot == slot : APP.ch_lastpad[APP.sel] == slot + 1;
    if (APP.ch_learn == APP.sel + 1 && APP.ch_lslot == slot)
        return blink(250) ? 0xFFFFFF : scale_rgb(c, 40);
    for (k = 0; k < 16; k++)
        if (ch_held[k].on && ch_held[k].pad == i + 1)
            return 0xFFFFFF;
    if (!APP.lchord[slot].n)
        return hand && chords_open() ? scale_rgb(c, 40) : 0x060606;
    return scale_rgb(c, hand ? 230 : 90);
}

uint32_t loupe_pad_rgb(int i)
{
    const track_lp_t *t;
    if (i < 0 || i >= LP_NPADS)
        return 0;
    if (APP.ask && APP.ask != ASK_METER)         /* (22 Dec) a question: the left four of the bottom row no, the right yes */
        return i < 8 ? 0 : i < 12 ? 0xE01818 : 0x18C040;
    if (APP.page == PG_SESSION) {                /* the slots: full ones lit */
        if (i >= 8)
            return 0;
        if (APP.sess_mode == SM_LAST)            /* (17 Dec) the last jam: pad 1 */
            return i == 0 && APP.auto_info.used ? 0x30E070 : 0;
        if (APP.sess_mode == SM_START)           /* (22 Dec) the start-up: it bright, the other full ones dim */
            return !APP.slots[i].used ? 0x101010 : scale_rgb(0x30E070, i == APP.start_slot ? 255 : 60);
        if (APP.sess_mode == SM_SETUPS)          /* (16 Dec) the setups of this page */
            return APP.setup_page * 8 + i < NSETUPS ? 0x30E070 : 0;
        if (!APP.slots[i].used)
            return 0x101010;
        return scale_rgb(APP.sess_mode == SM_DELETE ? 0xFF3030 : APP.sess_mode == SM_LOAD ? 0x40C0FF : 0xFFC820,
                         i == APP.cur_slot ? 255 : 120);
    }
    if (APP.copy_on) {                           /* copy track: the source white, the places it can go blinking */
        if (i >= 8)
            return 0;
        if (i == APP.sel)
            return 0xFFFFFF;
        return blink(500) ? TRACK_RGB[i] : scale_rgb(TRACK_RGB[i], 40);
    }
    if (chords_open())
        return chord_pad_rgb(i);
    if (APP.page == PG_STEPS) {                  /* (26 Dec) a pad a step: lit where a note is (brighter: in hand), white
                                                  * as it plays, blinking while it waits for one; the beats faintly */
        static uint32_t at, mask, hand;
        const track_lp_t *tr = &LP.t[APP.sel];
        uint32_t c = TRACK_RGB[APP.sel];
        int from, n = app_st_range(&from), s = from + i, tk = (s * LP_STEP) % LP_BAR, h, k;
        if (i == 0 || at != APP.now) {
            at = APP.now;
            mask = looper_step_mask(APP.sel, from, steps_note());
            for (hand = 0, h = 0; h < LP_HAND.n && LP_HAND.trk == APP.sel; h++)
                if ((k = looper_hand_ev(h)) >= 0 && (k = looper_step_of(tr, tr->ev[k].etick) - from) >= 0 && k < 16)
                    hand |= 1u << k;
        }
        if (i >= n)
            return 0;
        if (LP.xport == XP_PLAYING && looper_has_loop(tr) && tr->state == TS_PLAY && tr->pos / LP_STEP == s)
            return 0xFFFFFF;
        if (APP.st_arm == s)
            return blink(400) ? 0xFFFFFF : scale_rgb(c, mask >> i & 1 ? 255 : 40);
        if (mask >> i & 1)
            return scale_rgb(c, hand >> i & 1 ? 255 : 130);
        return tk % LP_BEAT == 0 && looper_beat_level(tk / LP_BEAT) ? 0x181818 : 0x060606;
    }
    if (APP.page == PG_SONG && i >= 8) {         /* (17 Dec) the SONG page: the step playing's scene white, the
                                                  * scenes with loops lit */
        int s = i - 8;
        if (LP.song.on && LP.song.step >= 0 && LP.song.sc[LP.song.step % LP_SONG_STEPS] == s)
            return 0xFFFFFF;
        return looper_scene_used(s) ? scale_rgb(THEME_RGB[APP.theme % LP_NTHEMES], 90) : 0x060606;
    }
    if (APP.padmode == PM_SCENES && i >= 8) {    /* the scenes: the song's white, the one coming blinking with the
                                                  * beat, the others lit if they have loops; a track pad held: its */
        int s = i - 8;
        uint32_t ac = THEME_RGB[APP.theme % LP_NTHEMES];
        if (APP.hold_trk >= 0) {
            int h = APP.hold_trk;
            uint32_t c = TRACK_RGB[h];
            if (LP.sc[h].next == s)
                return blink(200) ? c : scale_rgb(c, 50);
            if (LP.sc[h].cur == s)
                return looper_track_scene_used(h, s) ? 0xFFFFFF : scale_rgb(c, 150);
            return looper_track_scene_used(h, s) ? scale_rgb(c, 110) : 0x060606;
        }
        if (LP.scene_next == s)
            return beat_blink(1) ? ac : scale_rgb(ac, 50);
        if (LP.scene == s)
            return looper_scene_used(s) ? 0xFFFFFF : scale_rgb(ac, 150);
        return looper_scene_used(s) ? scale_rgb(ac, 110) : 0x060606;
    }
    if (APP.padmode == PM_CHORDS)
        return chord_pad_rgb(i);
    if (APP.padmode == PM_PLAY) {                /* play mode: the sound being edited lit */
        uint32_t c = TRACK_RGB[APP.sel];
        int n = i < 8 ? i + 8 : i - 8;
        if (synth_engine(APP.sel) == ENG_DRUMS && n == synth_edit_slot(APP.sel))
            return 0xFFFFFF;
        return scale_rgb(c, n < 8 ? 200 : 110);
    }
    t = &LP.t[i & 7];
    if (i < 8) {
        uint32_t c = TRACK_RGB[i];
        if (t->state == TS_ARMED)
            return blink(400) ? c : scale_rgb(c, 40);
        if (t->state == TS_REC || (t->state == TS_PLAY && t->od)) {
            uint32_t rc = t->od ? 0xFF8A1E : 0xFF2020;
            if (t->state == TS_REC && t->close_at != 0x7fffffff)
                return blink(250) ? rc : scale_rgb(rc, 60);
            return rc;
        }
        if (looper_has_loop(t))
            return t->muted ? scale_rgb(c, 30) : (i == APP.sel ? 0xFFFFFF : c);
        return i == APP.sel ? scale_rgb(c, 140) : scale_rgb(c, 26);
    }
    if (!looper_has_loop(t))
        return 0;
    return t->muted ? scale_rgb(TRACK_RGB[i & 7], 24) : scale_rgb(TRACK_RGB[i & 7], 200);
}

int loupe_led(int b)
{
    int i, rec = 0, armed = 0;
    for (i = 0; i < LP_NTRK; i++) {
        rec |= looper_recording(&LP.t[i]);
        armed |= LP.t[i].state == TS_ARMED;
    }
    switch (b) {
    case BTN_PLAY: return LP.xport == XP_PLAYING || (LP.xport == XP_COUNTIN && blink(250));
    case BTN_REC: return rec || (armed && blink(400));
    case BTN_CHORD: return LP.met_on;
    case BTN_BT: return APP.shift;
    case BTN_PARA: return APP.page == PG_SOUND;
    case BTN_SEQ: return APP.page == PG_LOOP || APP.page == PG_STEPS;
    case BTN_GLOBE: return APP.page == PG_GLOBAL || APP.page == PG_SESSION;
    case BTN_PATCH: return APP.page == PG_PATCH || APP.page == PG_SAVEAS;
    case BTN_FX: return synth_fx(FXG_BYPASS) ? blink(800) : APP.page == PG_FX;
    case BTN_ARP: return ARP.s[APP.sel].on || APP.page == PG_ARP;
    case BTN_REPEAT: return ARP.rep_on;
    case BTN_PADBANK: return APP.padmode != PM_LOOPS;
    case BTN_FADERBANK: return APP.fbank;
    case BTN_OCTDN: return oct_led(0);
    case BTN_OCTUP: return oct_led(1);
    case BTN_LEFT:
    case BTN_RIGHT: return APP.ask != ASK_NONE;
    default: return 0;
    }
}

/* ------------------------------------------------------------ the Library (5 Dec) --- */
/* what remote.c (the computer's Library page, over USB SysEx) needs of the app */
int app_recording(void) { return recording(); }

/* a slot (or the patch bank: -1) was written from the computer */
void app_slot_written(int s)
{
    if (s >= 0 && s < LP_SLOTS) {
        session_info(s, &APP.slots[s]);
        slot_toast("RECEIVED: SLOT ", s, "");
    } else {
        toast("PATCHES RECEIVED");
    }
    APP.dirty = 1;
}

/* load a slot as the SESSION page does (the audio held first); 0 if empty, recording, or a load is under way */
int app_request_load(int s)
{
    slot_info_t si;
    if (s < 0 || s >= LP_SLOTS || recording() || APP.load_slot >= 0 || APP.load_setup >= 0)
        return 0;
    session_info(s, &si);
    if (!si.used)
        return 0;
    APP.load_slot = (int8_t)s;
    susp_req = 1;
    toast("LOADING...");
    return 1;
}
