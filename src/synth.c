/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the sound host. Felucca-Engines' DSP (MIT) is compiled into this file as its README describes: the host's
 * definitions, the tables, the engine header, dsp.c; then Loupe's engines on it (va.inc, drums.inc). */
#include "synth.h"
#include "looper.h"              /* the tempo (the delay's time) */

#define NVOICE 8                 /* VA voices a part (unison takes 2..4 a note); tuned on the hardware later */
#define NPART LP_NTRK
#include "fe_tables.h"
#include "../third_party/felucca-engines/src/felucca_engine.h"
typedef struct track {
    int16_t p[SP_COUNT];         /* the part's parameters: VA_* or the drum kit's SP_* */
} track_t;
static track_t trk[NPART];
#include "../third_party/felucca-engines/src/dsp.c"

/* synth.o's own memset, inlined and a word at a time: on the keyboard the render runs from RAM, and a call from there
 * to app.c's lp_memset (flash) does not reach (tools/build_fw.py hot_sections); the render clears several blocks a
 * part each time, so the byte loop was slow too */
static inline __attribute__((always_inline)) void *sy_memset(void *d, int c, uint32_t n)
{
    uint8_t *p = (uint8_t *)d;
    if (!(((uintptr_t)p | n) & 3u)) {
        uint32_t w = (uint8_t)c * 0x01010101u, *q = (uint32_t *)d;
        for (n >>= 2; n; n--)
            *q++ = w;
        return d;
    }
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}
#define lp_memset sy_memset
static inline __attribute__((always_inline)) void *sy_memcpy(void *d, const void *s, uint32_t n)   /* (the same) */
{
    uint8_t *p = (uint8_t *)d;
    const uint8_t *q = (const uint8_t *)s;
    while (n--)
        *p++ = *q++;
    return d;
}
#define lp_memcpy sy_memcpy

static uint32_t voice_clock;     /* note-ons, all parts: a voice's age (VA and KEYS), for the governor's choice */
#define KILL_BLOCKS 4            /* the governor's fade: 4 blocks, 2.9 ms */

/* ------------------------------------------------------------------ parts --- */
typedef struct {
    uint8_t eng, preset, level, mute_live;
    int32_t bend16;              /* pitch bend, 1/16 semitone */
    int32_t press;               /* channel pressure 0..127: opens the VA's filter */
    int32_t mod;                 /* mod wheel 0..127: more of the VA's LFO */
    int32_t peak;
    uint8_t send[2];             /* FX_REV, FX_DLY (a drum kit's delay send: its SP_E6) */
    uint8_t qeng;                /* the engine the quiet count is for */
    uint16_t quiet;              /* blocks in a row with no voice and an all-zero output (PART_REST: asleep) */
} part_t;

static part_t part[NPART];
#include "drums.inc"
#include "fx.inc"
static int32_t click_amp, click_k, click_level = 90;
static uint32_t click_ph, click_inc;

static const ppage_t PAGE_KIT = {"KIT", {
    {"KIT", "KIT", SP_E0, 0, KIT_COUNT - 1, PF_ENUM, N_DRUMKIT},
    {"TUNE", "KIT TUNE", SP_E1, 0, 127, PF_SEMI, 0},
    {"DCAY", "KIT DECAY", SP_E2, 0, 127, PF_BIP, 0},
    {"CRSH", "CRUSH", SP_E3, 0, 127, PF_PCT, 0},
    {"COMP", "COMPRESSOR", SP_E4, 0, 127, PF_PCT, 0},
    {"SWNG", "SWING", SP_E5, 0, 127, PF_PCT, 0},
    {"LVL", "KIT LEVEL", SP_VOL, 0, 127, PF_PCT, 0},
    {"DLY", "DELAY SEND", SP_E6, 0, 127, PF_PCT, 0},
}};
static ppage_t page_sound[NPART];        /* the drum SOUND page, built for the sound being edited */

/* ------------------------------------------------------------- helpers --- */
static int32_t blocks_of_ms(int32_t ms)
{
    int32_t b = ms * (LP_SR / 100) / (LP_BLOCK * 10);
    return b < 1 ? 1 : b;
}

static int32_t half_life_k(int32_t blocks)   /* Q16 multiplier a block: halves after `blocks` */
{
    int32_t k;
    if (blocks <= 1)
        return 32768;
    k = 65536 - 45426 / blocks;
    return k < 0 ? 0 : k;
}

static int32_t time_ms(int32_t x)            /* 0..127 -> 1 ms .. ~4 s */
{
    return 1 + x * x / 4;
}

static uint32_t hz_inc(int32_t hz) { return (uint32_t)hz * 97391u; }   /* 2^32 / 44100 */

#include "va.inc"
#include "keys.inc"

/* a part plays one engine at a time: the VA's and the keys' state share its memory */
static union {
    va_part_t va;
    keys_part_t keys;
} eng_mem[NPART] LP_BIG;
static inline __attribute__((always_inline)) va_part_t *va_of(int p) { return &eng_mem[p].va; }
static inline __attribute__((always_inline)) keys_part_t *keys_of(int p) { return &eng_mem[p].keys; }

static void eng_reset(int p)
{
    lp_memset(&eng_mem[p], 0, sizeof eng_mem[p]);
    if (part[p].eng == ENG_KEYS)
        keys_reset(p);
    else
        va_reset(p);
}

/* --------------------------------------------------------------- setup --- */
/* ---------------------------------------------------------------- External --- */
/* a track that plays another instrument: MIDI out on its channel. Its eight knobs send these CCs */
static const uint8_t EXT_CC[8] = {74, 71, 73, 75, 72, 91, 93, 10};
static const char *const N_EXT_CH[16] = {"CH 1", "CH 2", "CH 3", "CH 4", "CH 5", "CH 6", "CH 7", "CH 8",
                                         "CH 9", "CH 10", "CH 11", "CH 12", "CH 13", "CH 14", "CH 15", "CH 16"};
static const ppage_t PAGE_EXT = {"CC", {
    {"74", "CC 74 CUTOFF", 0, 0, 127, PF_INT, 0},
    {"71", "CC 71 RESONANCE", 1, 0, 127, PF_INT, 0},
    {"73", "CC 73 ATTACK", 2, 0, 127, PF_INT, 0},
    {"75", "CC 75 DECAY", 3, 0, 127, PF_INT, 0},
    {"72", "CC 72 RELEASE", 4, 0, 127, PF_INT, 0},
    {"91", "CC 91 REVERB", 5, 0, 127, PF_INT, 0},
    {"93", "CC 93 CHORUS", 6, 0, 127, PF_INT, 0},
    {"10", "CC 10 PAN", 7, 0, 127, PF_INT, 0},
}};
static uint8_t ext_held[NPART][16];    /* the notes it has sent a note-on for, a bit each */

static int ext_ch(int p) { return part[p].preset & 15; }

static void ext_off(int p)
{
    int n;
    for (n = 0; n < 128; n++)
        if (ext_held[p][n >> 3] & (1u << (n & 7)))
            midi_send(0x80 | ext_ch(p), n, 0);
    lp_memset(ext_held[p], 0, sizeof ext_held[p]);
}

int synth_npresets(int eng)
{
    return eng == ENG_VA ? VA_NPRESET : eng == ENG_KEYS ? KEYS_NPRESET : eng == ENG_EXT ? 16 : KIT_COUNT;
}
const char *synth_engine_name(int eng)
{
    return eng == ENG_VA ? "VA" : eng == ENG_KEYS ? "KEYS" : eng == ENG_EXT ? "EXT" : "DRUMS";
}
const char *synth_preset_name(int eng, int pr)
{
    if (eng == ENG_VA)
        return VA_PRESETS[lp_clamp(pr, 0, VA_NPRESET - 1)].name;
    if (eng == ENG_KEYS)
        return KEYS_PRESETS[lp_clamp(pr, 0, KEYS_NPRESET - 1)].name;
    if (eng == ENG_EXT)
        return N_EXT_CH[pr & 15];
    return N_DRUMKIT[lp_clamp(pr, 0, KIT_COUNT - 1)];
}
int synth_engine(int p) { return part[p].eng; }
int synth_preset(int p) { return part[p].preset; }
int synth_send(int p, int which)
{
    return which && part[p].eng == ENG_DRUMS ? trk[p].p[SP_E6] : part[p].send[which & 1];
}
int synth_param(int p, int id)
{
    if (id == FX_REV || id == FX_DLY)
        return synth_send(p, id - FX_REV);
    if (id >= SP_SLOT0)
        return dpart[p].sp[((id - SP_SLOT0) / DS_COUNT) & (NSLOT - 1)][(id - SP_SLOT0) % DS_COUNT];
    return id >= 0 && id < SP_COUNT ? trk[p].p[id] : 0;
}
int synth_level(int p) { return part[p].level; }
int synth_peak(int p) { return part[p].peak; }

int synth_npages(int p) { return part[p].eng == ENG_VA ? 4 : part[p].eng == ENG_EXT ? 1 : 2; }
int synth_voices(int p) { return part[p].eng == ENG_VA ? va_voices(p) : part[p].eng == ENG_KEYS ? keys_voices(p) : 0; }
int synth_voice_state(int p, int k, int *note, int *gate, int *stage, int *pitch16)
{
    const va_voice_t *v = &va_of(p)->v[k % NVOICE];
    *note = v->note;
    *gate = v->gate;
    *stage = v->stage;
    *pitch16 = v->pcur >> 8;
    return v->active;
}

/* the drum SOUND page: the eight parameters of the sound being edited (its extra named by what it plays) */
static const ppage_t *drum_sound_page(int p)
{
    static const char *const LBL[DS_COUNT] = {"TUNE", "DCAY", "TONE", 0, "DRV", "LVL", "PAN", "REV"};
    static const char *const NAME[DS_COUNT] = {"TUNE", "DECAY", "TONE", 0, "DRIVE", "LEVEL", "PAN", "REVERB SEND"};
    static const uint8_t FMT[DS_COUNT] = {PF_SEMI, PF_BIP, PF_BIP, PF_BIP, PF_PCT, PF_PCT, PF_PAN, PF_PCT};
    ppage_t *pg = &page_sound[p];
    int s = dpart[p].edit, k, run = (int)dv_run_type(kit_slot(trk[p].p[SP_E0], s).type);
    pg->title = "SOUND";
    for (k = 0; k < DS_COUNT; k++) {
        pdesc_t *d = &pg->p[k];
        d->label = LBL[k] ? LBL[k] : slot_extra(run, 0);
        d->name = NAME[k] ? NAME[k] : slot_extra(run, 1);
        d->id = (uint8_t)DSLOT_ID(s, k);
        d->min = 0;
        d->max = 127;
        d->fmt = FMT[k];
        d->names = 0;
    }
    return pg;
}

const ppage_t *synth_page(int p, int n)
{
    if (part[p].eng == ENG_VA)
        return &PAGES_VA[lp_clamp(n, 0, 3)];
    if (part[p].eng == ENG_KEYS)
        return &PAGES_KEYS[lp_clamp(n, 0, 1)];
    if (part[p].eng == ENG_EXT)
        return &PAGE_EXT;
    return n ? &PAGE_KIT : drum_sound_page(p);
}

const char *synth_drum_name(int p, int slot) { return kit_slot(trk[p].p[SP_E0], slot).name; }
void synth_set_edit_slot(int p, int slot) { dpart[p].edit = (uint8_t)(slot & (NSLOT - 1)); }
int synth_edit_slot(int p) { return dpart[p].edit; }

void synth_all_off(int p)
{
    if (part[p].eng == ENG_VA)
        va_all_off(p);
    else if (part[p].eng == ENG_KEYS)
        keys_all_off(p);
    else if (part[p].eng == ENG_EXT)
        ext_off(p);
}

void synth_set_engine(int p, int eng)
{
    if (part[p].eng == ENG_EXT)
        ext_off(p);                                  /* nothing left sounding outside */
    part[p].eng = (uint8_t)lp_clamp(eng, 0, ENG_COUNT - 1);
    eng_reset(p);
    synth_load_preset(p, 0);
}

void synth_load_preset(int p, int pr)
{
    track_t *t = &trk[p];
    part_t *pt = &part[p];
    pr = lp_clamp(pr, 0, synth_npresets(pt->eng) - 1);
    if (pt->eng == ENG_EXT)
        ext_off(p);
    pt->preset = (uint8_t)pr;
    lp_memset(t->p, 0, sizeof t->p);
    if (pt->eng == ENG_VA) {                         /* (VA and KEYS start at half their presets' volume: they sat
                                                      * ~6 dB over the drums on the keyboard, 2 Dec; the balance
                                                      * among presets stays, and SHIFT + knob 2 has room to go up) */
        va_load_preset(p, pr);
        t->p[VA_VOL] = (int16_t)(t->p[VA_VOL] / 2);
    } else if (pt->eng == ENG_KEYS) {
        keys_load_preset(p, pr);
        t->p[KY_VOL] = (int16_t)(t->p[KY_VOL] / 2);
    } else if (pt->eng == ENG_EXT) {                 /* another channel: what sounds on the old one stops */
        static const uint8_t def[8] = {64, 64, 64, 64, 64, 0, 0, 64};
        int k;
        for (k = 0; k < 8; k++)
            t->p[k] = def[k];
    } else {
        t->p[SP_E0] = (int16_t)pr;                   /* the kit */
        t->p[SP_E1] = t->p[SP_E2] = 64;
        t->p[SP_VOL] = 100;
        drum_init_part(p);
    }
}

void synth_copy(int s, int d)
{
    int k;
    if (s == d)
        return;
    synth_all_off(d);
    part[d].eng = part[s].eng;
    eng_reset(d);
    synth_load_preset(d, part[s].preset);
    lp_memcpy(trk[d].p, trk[s].p, sizeof trk[d].p);
    lp_memcpy(dpart[d].sp, dpart[s].sp, sizeof dpart[d].sp);
    dpart[d].edit = dpart[s].edit;
    for (k = 0; k < NSLOT; k++)
        dpart[d].L[k].key.type = 0xFF;               /* the drum voices set up again from the copied values */
    part[d].send[0] = part[s].send[0];
    part[d].send[1] = part[s].send[1];
    part[d].level = part[s].level;
}

void synth_set_param(int p, int id, int v)
{
    if (id == FX_REV || (id == FX_DLY && part[p].eng != ENG_DRUMS)) {
        part[p].send[id - FX_REV] = (uint8_t)lp_clamp(v, 0, 127);
        return;
    }
    if (id == FX_DLY)
        id = SP_E6;                                  /* a kit's delay send is its DLY knob */
    if (id >= SP_SLOT0) {                            /* a drum sound's parameter */
        int s = ((id - SP_SLOT0) / DS_COUNT) & (NSLOT - 1), k = (id - SP_SLOT0) % DS_COUNT;
        dpart[p].sp[s][k] = (uint8_t)lp_clamp(v, 0, 127);
        return;
    }
    if (id < 0 || id >= SP_COUNT)
        return;
    if (part[p].eng == ENG_EXT) {                    /* a knob: its CC, when it changes */
        if (id < 8) {
            v = lp_clamp(v, 0, 127);
            if (v != trk[p].p[id])
                midi_send(0xB0 | ext_ch(p), EXT_CC[id], v);
            trk[p].p[id] = (int16_t)v;
        }
        return;
    }
    if (part[p].eng == ENG_VA || part[p].eng == ENG_KEYS) {   /* their ids are their pages' order */
        const pdesc_t *d;
        if (part[p].eng == ENG_KEYS && id >= KY_COUNT)
            return;
        d = part[p].eng == ENG_VA ? &PAGES_VA[id >> 3].p[id & 7] : &PAGES_KEYS[id >> 3].p[id & 7];
        trk[p].p[id] = (int16_t)lp_clamp(v, d->min, d->max);
        return;
    }
    if (id == SP_E0) {                        /* another kit: its sounds' parameters from their design */
        v = lp_clamp(v, 0, KIT_COUNT - 1);
        if (v != trk[p].p[SP_E0]) {
            trk[p].p[SP_E0] = (int16_t)v;
            part[p].preset = (uint8_t)v;
            drum_reset_sounds(p);
        }
        return;
    }
    trk[p].p[id] = (int16_t)lp_clamp(v, 0, 127);
}

void synth_set_level(int p, int v)
{
    v = lp_clamp(v, 0, 127);
    if (part[p].eng == ENG_EXT && v != part[p].level)
        midi_send(0xB0 | ext_ch(p), 7, v);          /* the fader: CC 7 volume */
    part[p].level = (uint8_t)v;
}
void synth_set_mute_live(int p, int on) { part[p].mute_live = (uint8_t)(on != 0); }
void synth_set_click_level(int v) { click_level = lp_clamp(v, 0, 127); }
void synth_bend(int p, int v14)
{
    v14 = lp_clamp(v14, 0, 16383);
    part[p].bend16 = ((v14 - 8192) * 32) / 8192;     /* +-2 semitones */
    if (part[p].eng == ENG_EXT)
        midi_send(0xE0 | ext_ch(p), v14 & 127, v14 >> 7);
}
void synth_press(int p, int v)
{
    part[p].press = lp_clamp(v, 0, 127);
    if (part[p].eng == ENG_EXT)
        midi_send(0xD0 | ext_ch(p), part[p].press, 0);
}

void synth_init(void)
{
    static const uint8_t def_eng[NPART] = {ENG_DRUMS, ENG_DRUMS, ENG_VA, ENG_KEYS, ENG_VA, ENG_VA, ENG_VA, ENG_VA};
    static const uint8_t def_pre[NPART] = {KIT_BASIC, KIT_PERC, VP_FAT_BASS, 0 /* TINE EP */, VP_SOFT_PAD, VP_SAW_LEAD,
                                           VP_PLUCK, VP_STRINGS};
    static const uint8_t def_send[NPART][2] = {{0, 0}, {12, 0}, {0, 0}, {28, 0}, {40, 0}, {24, 30}, {20, 36}, {36, 0}};
    static const uint8_t def_fx[FXG_COUNT] = {64, 72, 7, 45, 0, 100, 0};   /* 2.2 s, a little dark, 1/8D, 35 % */
    int p;
    lp_memset(trk, 0, sizeof trk);
    lp_memset(part, 0, sizeof part);
    for (p = 0; p < NPART; p++) {
        drum_init_part(p);
        part[p].eng = def_eng[p];
        eng_reset(p);
        synth_load_preset(p, def_pre[p]);
        part[p].level = 100;
        part[p].send[0] = def_send[p][0];
        part[p].send[1] = def_send[p][1];
    }
    lp_memcpy(fxg, def_fx, sizeof fxg);
    fx_reset();
}

/* -------------------------------------------------------------- the API --- */
void synth_note(int p, int note, int vel, int on)
{
    if (part[p].eng == ENG_EXT) {
        note &= 127;
        if (on) {
            midi_send(0x90 | ext_ch(p), note, lp_clamp(vel, 1, 127));
            ext_held[p][note >> 3] |= (uint8_t)(1u << (note & 7));
        } else if (ext_held[p][note >> 3] & (1u << (note & 7))) {
            midi_send(0x80 | ext_ch(p), note, 0);
            ext_held[p][note >> 3] &= (uint8_t)~(1u << (note & 7));
        }
        return;
    }
    if (part[p].eng == ENG_DRUMS) {
        if (on)
            drum_hit(p, ((note - 36) % NSLOT + NSLOT) % NSLOT, vel);
        return;
    }
    if (part[p].eng == ENG_KEYS)
        keys_note(p, note, vel, on);
    else
        va_note(p, note, vel, on);
}

void synth_mod(int p, int v)
{
    part[p].mod = lp_clamp(v, 0, 127);
    if (part[p].eng == ENG_EXT)
        midi_send(0xB0 | ext_ch(p), 1, part[p].mod);
}
void out_mod(int trk_i, int value) { synth_mod(trk_i, value); }

/* the looper's outputs */
void out_note(int trk_i, int note, int vel, int on) { synth_note(trk_i, note, vel, on); }
void out_param(int trk_i, int id, int value) { synth_set_param(trk_i, id, value); }
void out_bend(int trk_i, int value14) { synth_bend(trk_i, value14); }
void out_press(int trk_i, int value) { synth_press(trk_i, value); }
void out_all_off(int trk_i) { synth_all_off(trk_i); }
void out_click(int accent)
{
    click_amp = 65536;
    click_k = half_life_k(blocks_of_ms(14));
    click_inc = hz_inc(accent ? 1760 : 1175);
    click_ph = 0;
}


/* a part with no voice whose output has been exactly 0 for PART_REST blocks sleeps until a voice starts: its
 * DC blockers, the KEYS chorus's line (512 samples) and a kit's bus have settled to 0 by then, so skipping it
 * changes nothing that is heard (what an idle part cost: ~a third of the CPU with nothing playing) */
#define PART_REST 32
static int part_has_voice(int p)
{
    int k;
    if (part[p].eng == ENG_VA) {
        const va_part_t *vp = va_of(p);
        for (k = 0; k < NVOICE; k++)
            if (vp->v[k].active)
                return 1;
    } else if (part[p].eng == ENG_KEYS) {
        return keys_voices(p) != 0;
    } else {
        const dpart_t *d = &dpart[p];
        for (k = 0; k < NSLOT; k++)
            if (d->L[k].v.live || d->L[k].v.trig)
                return 1;
    }
    return 0;
}

/* the voice governor: the platform says how much of the last audio period the render took; past 88 % a voice
 * fades out (past 97 %: two), the cheapest loss: a released note's tail first, then the oldest note, VA or KEYS
 * (each KEYS note runs six operators; four tracks of many notes reached 100 % and crackled, 2 Dec) */
static volatile uint8_t gov_steal;

void synth_govern(int load_pct)
{
    gov_steal = (uint8_t)(load_pct >= 97 ? 2 : load_pct >= 88 ? 1 : 0);
}

static void gov_steal_one(void)
{
    int p, k, bp = -1, bk = 0, brel = 0;
    uint32_t bage = 0;
    for (p = 0; p < NPART; p++) {
        if (part[p].eng == ENG_VA) {
            va_part_t *vp = va_of(p);
            for (k = 0; k < NVOICE; k++) {
                const va_voice_t *v = &vp->v[k];
                int rel = !v->gate || v->stage == 3;
                if (!v->active || v->kill || !v->stage)
                    continue;
                if (bp < 0 || (rel && !brel) || (rel == brel && v->age < bage))
                    bp = p, bk = k, brel = rel, bage = v->age;
            }
        } else if (part[p].eng == ENG_KEYS) {
            keys_part_t *kp = keys_of(p);
            for (k = 0; k < NVOICE; k++) {
                int rel = !kp->gate[k];
                if (!kp->live[k] || kp->kill[k])
                    continue;
                if (bp < 0 || (rel && !brel) || (rel == brel && kp->age[k] < bage))
                    bp = p, bk = k, brel = rel, bage = kp->age[k];
            }
        }
    }
    if (bp < 0)
        return;
    if (part[bp].eng == ENG_VA)
        va_of(bp)->v[bk].kill = KILL_BLOCKS;
    else
        keys_of(bp)->kill[bk] = KILL_BLOCKS;
}

void synth_render(int16_t *lr, int frames)
{
    int32_t mixl[LP_BLOCK], mixr[LP_BLOCK], bl[LP_BLOCK], br[LP_BLOCK], rv[LP_BLOCK];
    int32_t rev_in[LP_BLOCK], dly_in[LP_BLOCK], clk[LP_BLOCK];
    int f, p, i;
    if (gov_steal) {                                 /* (once a render call: a block, on the keyboard) */
        gov_steal--;
        gov_steal_one();
    }
    for (f = 0; f + LP_BLOCK <= frames; f += LP_BLOCK) {
        extern void app_audio_block(void);
        void (*volatile looper_block_fn)(void) = app_audio_block;   /* (a pointer: from RAM to flash, see app.c) */
        looper_block_fn();                           /* the looper and the queued commands, once a block */
        lp_memset(mixl, 0, sizeof mixl);
        lp_memset(mixr, 0, sizeof mixr);
        lp_memset(rev_in, 0, sizeof rev_in);
        lp_memset(dly_in, 0, sizeof dly_in);
        for (p = 0; p < NPART; p++) {
            part_t *pt = &part[p];
            int32_t g, pk = 0, rs = synth_send(p, 0), ds = synth_send(p, 1), dr = 0;
            if (pt->eng == ENG_EXT) {                /* its sound is elsewhere */
                pt->peak = 0;
                continue;
            }
            if (pt->qeng != pt->eng) {
                pt->qeng = pt->eng;
                pt->quiet = 0;
            }
            if (!part_has_voice(p)) {
                if (pt->quiet >= PART_REST) {        /* asleep */
                    pt->peak = 0;
                    continue;
                }
            } else
                pt->quiet = 0;
            lp_memset(bl, 0, sizeof bl);
            lp_memset(br, 0, sizeof br);
            if (pt->eng == ENG_VA)
                va_render(p, bl, br);
            else if (pt->eng == ENG_KEYS)
                keys_render(p, bl, br);
            else {
                lp_memset(rv, 0, sizeof rv);
                dr = drum_render(p, bl, br, rv);     /* 1: a sound sent some to the reverb (its own REV) */
            }
            g = (pt->level * pt->level) * trk[p].p[pt->eng == ENG_VA ? VA_VOL : pt->eng == ENG_KEYS ? KY_VOL : SP_VOL] / 127;
            if (pt->mute_live)
                g = 0;
            {
                int32_t any = 0;
                for (i = 0; i < LP_BLOCK; i++)
                    any |= bl[i] | br[i] | (dr ? rv[i] : 0);
                if (any)
                    pt->quiet = 0;
                else if (pt->quiet < PART_REST)
                    pt->quiet++;
                if (!any) {                          /* nothing to mix */
                    pt->peak = pt->peak - (pt->peak >> 4) - 1;
                    if (pt->peak < 0)
                        pt->peak = 0;
                    continue;
                }
            }
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t l = (int32_t)(((int64_t)bl[i] * g) >> 14), r = (int32_t)(((int64_t)br[i] * g) >> 14);
                int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r, m = (l >> 1) + (r >> 1);
                if (al > pk)
                    pk = al;
                if (ar > pk)
                    pk = ar;
                mixl[i] += l;
                mixr[i] += r;
                if (rs)                              /* the sends: after the fader, mono */
                    rev_in[i] += ((m >> 1) * rs) >> 6;
                if (ds)
                    dly_in[i] += ((m >> 1) * ds) >> 6;
                if (dr)
                    rev_in[i] += (int32_t)(((int64_t)rv[i] * g) >> 14);
            }
            pk >>= 6;
            if (pk > 255)
                pk = 255;
            pt->peak = pk > pt->peak ? pk : pt->peak - (pt->peak >> 4) - 1;
            if (pt->peak < 0)
                pt->peak = 0;
        }
        fx_buses(rev_in, dly_in, mixl, mixr);
        lp_memset(clk, 0, sizeof clk);
        if (click_amp > 64) {                        /* the click: after the effects and the compressor */
            int32_t a0 = click_amp, a1;
            click_amp = (int32_t)(((int64_t)click_amp * click_k) >> 16);
            a1 = click_amp;
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t a = a0 + ((a1 - a0) * i) / LP_BLOCK;
                click_ph += click_inc;
                clk[i] = (((osc_sine(click_ph) * a) >> 17) * click_level / 127) * master_q() >> 12;
            }
        }
        fx_master(mixl, mixr, clk, lr + f * 2);
    }
}
