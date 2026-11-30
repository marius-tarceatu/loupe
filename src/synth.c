/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the sound host. Felucca-Engines (MIT) are compiled into this file as their README describes: the host's
 * definitions, the tables, the engine header, dsp.c, then the engines. */
#include "synth.h"

#define NVOICE 6
#define NPART LP_NTRK
#include "fe_tables.h"
#include "../third_party/felucca-engines/src/felucca_engine.h"
enum {
    P_E0 = SP_E0, P_E1 = SP_E1, P_E2 = SP_E2, P_E3 = SP_E3, P_E4 = SP_E4, P_E5 = SP_E5, P_E6 = SP_E6, P_E7 = SP_E7,
    P_ATK = SP_ATK, P_REL = SP_REL, P_FTYPE = SP_FTYPE
};
typedef struct track {
    int16_t p[SP_COUNT];
    voice_t v[NVOICE];
} track_t;
static track_t trk[NPART];
#include "../third_party/felucca-engines/src/dsp.c"
#include "../third_party/felucca-engines/src/eng_analog.c"

/* ------------------------------------------------------------------ parts --- */
typedef struct {
    uint8_t eng, preset, level, mute_live, mono;
    int32_t bend16;              /* pitch bend, 1/16 semitone */
    int32_t press;               /* channel pressure 0..127 */
    int32_t mod;                 /* mod wheel 0..127: vibrato depth */
    uint32_t lfo;                /* vibrato phase */
    int32_t last_amp[NVOICE];
    uint32_t age;
    int32_t peak;
} part_t;

static part_t part[NPART];
#include "drums.inc"
static int32_t master_q12 = 1900;
static int32_t click_amp, click_k, click_level = 90;
static uint32_t click_ph, click_inc;
static uint32_t vage;

static const char *const N_FTYPE[] = {"LP", "BP", "HP"};

static const ppage_t PAGES_VA[2] = {
    {"MAIN", {
        {"CUT", "CUTOFF", SP_E4, 0, 127, PF_CUT, 0},
        {"RES", "RESONANCE", SP_E5, 0, 127, PF_PCT, 0},
        {"ENV", "FILTER ENV", SP_FENV, 0, 127, PF_BIP, 0},
        {"DRV", "DRIVE", SP_E6, 0, 127, PF_PCT, 0},
        {"ATK", "ATTACK", SP_ATK, 0, 127, PF_TIME, 0},
        {"DEC", "DECAY", SP_DEC, 0, 127, PF_TIME, 0},
        {"SUS", "SUSTAIN", SP_SUS, 0, 127, PF_PCT, 0},
        {"REL", "RELEASE", SP_REL, 0, 127, PF_TIME, 0},
    }},
    {"OSC", {
        {"WAVE", "WAVE", SP_E0, 0, 6, PF_ENUM, N_ANALOG_WAVE},
        {"DTN", "DETUNE", SP_E1, 0, 127, PF_INT, 0},
        {"MIX", "OSC MIX", SP_E2, 0, 127, PF_PCT, 0},
        {"NOIS", "NOISE", SP_E3, 0, 127, PF_PCT, 0},
        {"KTR", "KEY TRACK", SP_E7, 0, 127, PF_PCT, 0},
        {"TYPE", "FILTER TYPE", SP_FTYPE, 0, 2, PF_ENUM, N_FTYPE},
        {"GLID", "GLIDE", SP_GLIDE, 0, 127, PF_TIME, 0},
        {"VOL", "VOLUME", SP_VOL, 0, 127, PF_PCT, 0},
    }},
};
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

/* --------------------------------------------------------------- setup --- */
int synth_npresets(int eng) { return eng == ENG_VA ? ENG_ANALOG.npresets : KIT_COUNT; }
const char *synth_engine_name(int eng) { return eng == ENG_VA ? "VA" : "DRUMS"; }
const char *synth_preset_name(int eng, int pr)
{
    if (eng == ENG_VA)
        return ENG_ANALOG.presets[lp_clamp(pr, 0, ENG_ANALOG.npresets - 1)].name;
    return N_DRUMKIT[lp_clamp(pr, 0, KIT_COUNT - 1)];
}
int synth_engine(int p) { return part[p].eng; }
int synth_preset(int p) { return part[p].preset; }
int synth_param(int p, int id)
{
    if (id >= SP_SLOT0)
        return dpart[p].sp[((id - SP_SLOT0) / DS_COUNT) & (NSLOT - 1)][(id - SP_SLOT0) % DS_COUNT];
    return trk[p].p[id & 15];
}
int synth_level(int p) { return part[p].level; }
int synth_peak(int p) { return part[p].peak; }

int synth_npages(int p) { return 2; }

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
        return &PAGES_VA[lp_clamp(n, 0, 1)];
    return n ? &PAGE_KIT : drum_sound_page(p);
}

const char *synth_drum_name(int p, int slot) { return kit_slot(trk[p].p[SP_E0], slot).name; }
void synth_set_edit_slot(int p, int slot) { dpart[p].edit = (uint8_t)(slot & (NSLOT - 1)); }
int synth_edit_slot(int p) { return dpart[p].edit; }

void synth_all_off(int p)
{
    int k;
    for (k = 0; k < NVOICE; k++) {
        voice_t *v = &trk[p].v[k];
        if (v->active) {
            v->gate = 0;
            v->stage = 3;
        }
    }
}

void synth_set_engine(int p, int eng)
{
    int k;
    for (k = 0; k < NVOICE; k++)
        lp_memset(&trk[p].v[k], 0, sizeof(voice_t));
    part[p].eng = (uint8_t)eng;
    synth_load_preset(p, 0);
}

void synth_load_preset(int p, int pr)
{
    track_t *t = &trk[p];
    part_t *pt = &part[p];
    int k;
    pr = lp_clamp(pr, 0, synth_npresets(pt->eng) - 1);
    pt->preset = (uint8_t)pr;
    lp_memset(t->p, 0, sizeof t->p);
    if (pt->eng == ENG_VA) {
        const preset_t *ps = &ENG_ANALOG.presets[pr];
        for (k = 0; k < 8; k++)
            t->p[SP_E0 + k] = ps->e[k];
        t->p[SP_ATK] = ps->env[0];
        t->p[SP_DEC] = ps->env[1];
        t->p[SP_SUS] = ps->env[2];
        t->p[SP_REL] = ps->env[3];
        t->p[SP_FENV] = (int16_t)(ps->fenv + 64);
        t->p[SP_GLIDE] = ps->mono ? 12 : 0;
        pt->mono = ps->mono;
    } else {
        t->p[SP_E0] = (int16_t)pr;                   /* the kit */
        t->p[SP_E1] = t->p[SP_E2] = 64;
        pt->mono = 0;
        drum_init_part(p);
    }
    t->p[SP_VOL] = 100;
}

void synth_set_param(int p, int id, int v)
{
    if (id >= SP_SLOT0) {                            /* a drum sound's parameter */
        int s = ((id - SP_SLOT0) / DS_COUNT) & (NSLOT - 1), k = (id - SP_SLOT0) % DS_COUNT;
        dpart[p].sp[s][k] = (uint8_t)lp_clamp(v, 0, 127);
        return;
    }
    id &= 15;
    if (part[p].eng == ENG_VA) {
        const ppage_t *pg;
        int n, k;
        for (n = 0; n < 2; n++) {
            pg = &PAGES_VA[n];
            for (k = 0; k < 8; k++)
                if (pg->p[k].label && pg->p[k].id == id)
                    v = lp_clamp(v, pg->p[k].min, pg->p[k].max);
        }
    } else if (id == SP_E0) {                        /* another kit: its sounds' parameters from their design */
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

void synth_set_level(int p, int v) { part[p].level = (uint8_t)lp_clamp(v, 0, 127); }
void synth_set_mute_live(int p, int on) { part[p].mute_live = (uint8_t)(on != 0); }
void synth_set_master(int v) { master_q12 = 400 + lp_clamp(v, 0, 127) * 24; }
void synth_set_click_level(int v) { click_level = lp_clamp(v, 0, 127); }
void synth_bend(int p, int v14) { part[p].bend16 = ((v14 - 8192) * 32) / 8192; }   /* +-2 semitones */
void synth_press(int p, int v) { part[p].press = lp_clamp(v, 0, 127); }

void synth_init(void)
{
    static const uint8_t def_eng[NPART] = {ENG_DRUMS, ENG_DRUMS, ENG_VA, ENG_VA, ENG_VA, ENG_VA, ENG_VA, ENG_VA};
    static const uint8_t def_pre[NPART] = {KIT_BASIC, KIT_PERC, 2, 5, 1, 0, 8, 11};   /* BASIC, PERC, SQR BASS,
                                                                        * SINE KEY, SOFT PAD, SAW LEAD, PLUCK, STRINGS */
    int p;
    lp_memset(trk, 0, sizeof trk);
    lp_memset(part, 0, sizeof part);
    for (p = 0; p < NPART; p++) {
        drum_init_part(p);
        part[p].eng = def_eng[p];
        synth_load_preset(p, def_pre[p]);
        part[p].level = 100;
    }
}

/* ------------------------------------------------------------- VA voices --- */
static void va_start(int p, voice_t *v, int note, int vel, int legato)
{
    track_t *t = &trk[p];
    int sounding = v->active && v->stage != 0;
    uint32_t ph0 = v->ph[0], ph1 = v->ph[1], ph2 = v->ph[2];
    int32_t s[8], k;
    lp_memcpy(s, v->s, sizeof s);
    v->note = (uint8_t)note;
    v->vel = (uint8_t)vel;
    v->gate = 1;
    v->pitch16 = note * 16;
    if (legato && sounding) {                        /* mono legato: the pitch moves, the envelope goes on */
        if (!t->p[SP_GLIDE])
            v->pitch_cur = v->pitch16;
        return;
    }
    if (!sounding || !t->p[SP_GLIDE] || !part[p].mono)
        v->pitch_cur = v->pitch16;
    v->active = 1;
    v->stage = 1;
    v->age = ++vage;
    v->fine = 0;
    if (!sounding)
        v->env = v->env_out = 0;
    ENG_ANALOG.note_on(t, v);
    if (sounding) {
        v->ph[0] = ph0;
        v->ph[1] = ph1;
        v->ph[2] = ph2;
        for (k = 0; k < 8; k++)
            if (k != 2 && k != 3 && (ENG_ANALOG.keep >> k & 1u))
                v->s[k] = s[k];
    }
}

static void va_note(int p, int note, int vel, int on)
{
    track_t *t = &trk[p];
    int k, best = 0;
    if (part[p].mono) {
        voice_t *v = &t->v[0];
        if (on) {
            va_start(p, v, note, vel, v->active && v->gate);
        } else if (v->active && v->gate && v->note == note) {
            v->gate = 0;
            v->stage = 3;
        }
        return;
    }
    if (!on) {
        for (k = 0; k < NVOICE; k++) {
            voice_t *v = &t->v[k];
            if (v->active && v->gate && v->note == note) {
                v->gate = 0;
                v->stage = 3;
            }
        }
        return;
    }
    for (k = 0; k < NVOICE; k++)                     /* the same note again: its voice */
        if (t->v[k].active && t->v[k].note == note) {
            va_start(p, &t->v[k], note, vel, 0);
            return;
        }
    for (k = 0; k < NVOICE; k++)
        if (!t->v[k].active) {
            va_start(p, &t->v[k], note, vel, 0);
            return;
        }
    for (k = 1; k < NVOICE; k++) {                   /* steal: a released voice first, then the oldest */
        voice_t *a = &t->v[k], *b = &t->v[best];
        int ar = a->stage == 3, br = b->stage == 3;
        if ((ar && !br) || (ar == br && a->age < b->age))
            best = k;
    }
    t->v[best].env = t->v[best].env_out = 0;
    t->v[best].active = 0;
    va_start(p, &t->v[best], note, vel, 0);
}

static int32_t env_tick(const track_t *t, voice_t *v)
{
    int32_t sus = t->p[SP_SUS] << 17;              /* Q24 */
    switch (v->stage) {
    case 1: {
        int32_t b = blocks_of_ms(time_ms(t->p[SP_ATK]));
        v->env += (1 << 24) / b;
        if (v->env >= 1 << 24) {
            v->env = 1 << 24;
            v->stage = 2;
        }
        break;
    }
    case 2: {
        int32_t k = half_life_k(blocks_of_ms(time_ms(t->p[SP_DEC])) / 3 + 1);
        v->env = sus + (int32_t)(((int64_t)(v->env - sus) * k) >> 16);
        break;
    }
    case 3: {
        int32_t k = half_life_k(blocks_of_ms(time_ms(t->p[SP_REL])) / 3 + 1);
        v->env = (int32_t)(((int64_t)v->env * k) >> 16);
        if (v->env < (1 << 24) / 2000) {
            v->env = 0;
            v->stage = 0;
            v->active = 0;
        }
        break;
    }
    default:
        break;
    }
    return v->env >> 9;                              /* Q15 */
}

static void va_render(int p, int32_t *out)
{
    track_t *t = &trk[p];
    part_t *pt = &part[p];
    int32_t vib = 0;
    int k;
    if (pt->mod) {
        pt->lfo += 17140816u;                        /* 5.5 Hz: 5.5 * 2^32 * LP_BLOCK / LP_SR */
        vib = (osc_sine(pt->lfo) * pt->mod) >> 19;   /* up to ~1/2 semitone (1/16 semitone units) */
    }
    for (k = 0; k < NVOICE; k++) {
        voice_t *v = &t->v[k];
        vmod_t m;
        int32_t a, base, pitch, velg;
        if (!v->active) {
            pt->last_amp[k] = 0;
            continue;
        }
        a = env_tick(t, v);
        if (!v->active) {
            pt->last_amp[k] = 0;
            continue;
        }
        if (t->p[SP_GLIDE] && v->pitch_cur != v->pitch16) {   /* glide */
            int32_t d = v->pitch16 - v->pitch_cur;
            int32_t step = d / (1 + t->p[SP_GLIDE] / 4);
            if (!step)
                step = d > 0 ? 1 : -1;
            v->pitch_cur += step;
        }
        velg = 11500 + v->vel * 167;                 /* Q15: 0.35 .. 1.0 */
        a = (a * velg) >> 15;
        pitch = lp_clamp(v->pitch_cur + pt->bend16 + vib, 0, 2047);
        base = (int32_t)pitch_inc((uint32_t)pitch);
        lp_memset(&m, 0, sizeof m);
        m.pitch16 = pitch;
        m.inc = (uint32_t)base;
        m.amp0 = pt->last_amp[k];
        m.amp1 = a;
        m.envq15 = a;
        m.cutoff = (((t->p[SP_FENV] - 64) * (v->env >> 9)) >> 15) * 512 + pt->press * 48;
        m.shape = 64 << 8;
        pt->last_amp[k] = a;
        ENG_ANALOG.render(t, v, out, LP_BLOCK, &m);
    }
}

/* -------------------------------------------------------------- the API --- */
void synth_note(int p, int note, int vel, int on)
{
    if (part[p].eng == ENG_DRUMS) {
        if (on)
            drum_hit(p, ((note - 36) % NSLOT + NSLOT) % NSLOT, vel);
        return;
    }
    va_note(p, note, vel, on);
}

void synth_mod(int p, int v) { part[p].mod = lp_clamp(v, 0, 127); }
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

static int32_t soft(int32_t x)
{
    int32_t ax = x < 0 ? -x : x, y;
    if (ax <= 24000)
        return x;
    y = 24000 + (int32_t)(((int64_t)(ax - 24000) * 8767) / (ax - 24000 + 8767));
    return x < 0 ? -y : y;
}

void synth_render(int16_t *lr, int frames)
{
    int32_t mixl[LP_BLOCK], mixr[LP_BLOCK], bl[LP_BLOCK], br[LP_BLOCK];
    int f, p, i;
    for (f = 0; f + LP_BLOCK <= frames; f += LP_BLOCK) {
        extern void app_audio_block(void);
        app_audio_block();                           /* the looper and the queued commands, once a block */
        lp_memset(mixl, 0, sizeof mixl);
        lp_memset(mixr, 0, sizeof mixr);
        for (p = 0; p < NPART; p++) {
            part_t *pt = &part[p];
            int32_t g, pk = 0;
            lp_memset(bl, 0, sizeof bl);
            if (pt->eng == ENG_VA) {
                va_render(p, bl);
                lp_memcpy(br, bl, sizeof br);
            } else {
                lp_memset(br, 0, sizeof br);
                drum_render(p, bl, br);
            }
            g = (pt->level * pt->level) * trk[p].p[SP_VOL] / 127;   /* fader squared x volume: 0 .. 16129 */
            if (pt->mute_live)
                g = 0;
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t l = (int32_t)(((int64_t)bl[i] * g) >> 14), r = (int32_t)(((int64_t)br[i] * g) >> 14);
                int32_t al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
                if (al > pk)
                    pk = al;
                if (ar > pk)
                    pk = ar;
                mixl[i] += l;
                mixr[i] += r;
            }
            pk >>= 6;
            if (pk > 255)
                pk = 255;
            pt->peak = pk > pt->peak ? pk : pt->peak - (pt->peak >> 4) - 1;
            if (pt->peak < 0)
                pt->peak = 0;
        }
        if (click_amp > 64) {
            int32_t a0 = click_amp, a1;
            click_amp = (int32_t)(((int64_t)click_amp * click_k) >> 16);
            a1 = click_amp;
            for (i = 0; i < LP_BLOCK; i++) {
                int32_t a = a0 + ((a1 - a0) * i) / LP_BLOCK, c;
                click_ph += click_inc;
                c = ((osc_sine(click_ph) * a) >> 17) * click_level / 127;
                mixl[i] += c;
                mixr[i] += c;
            }
        }
        for (i = 0; i < LP_BLOCK; i++) {
            int32_t l = soft((int32_t)(((int64_t)mixl[i] * master_q12) >> 12));
            int32_t r = soft((int32_t)(((int64_t)mixr[i] * master_q12) >> 12));
            lr[(f + i) * 2] = (int16_t)lp_clamp(l, -32768, 32767);
            lr[(f + i) * 2 + 1] = (int16_t)lp_clamp(r, -32768, 32767);
        }
    }
}
