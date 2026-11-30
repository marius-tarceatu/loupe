/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the sound. Eight parts (one per track), each an engine with its voices, an ADSR, a level and a mute.
 * Engines now: VA (Felucca-Engines' ANALOG, a two-oscillator subtractive voice) and DRUMS (drums.inc: Felucca's
 * drum voices in Loupe's 16-sound kits). Audio context, except the parameter tables. The mix is stereo. */
#ifndef LOUPE_SYNTH_H
#define LOUPE_SYNTH_H
#include "loupe.h"

enum { ENG_VA, ENG_DRUMS, ENG_COUNT };

/* a part's parameters (what the knobs edit and the looper records as EV_PARAM: id < 16) */
enum {
    SP_E0, SP_E1, SP_E2, SP_E3, SP_E4, SP_E5, SP_E6, SP_E7,   /* the engine's eight */
    SP_ATK, SP_DEC, SP_SUS, SP_REL, SP_FENV, SP_FTYPE, SP_GLIDE, SP_VOL,
    SP_COUNT,
    SP_SLOT0 = 64                /* drums: sound s's parameter k is SP_SLOT0 + s * 8 + k (TUNE DECAY TONE EXTRA DRIVE
                                  * LEVEL PAN REVERB); the kit's: SP_E0 KIT, E1 TUNE, E2 DECAY, E3 CRUSH, E4 COMP,
                                  * E5 SWING, E6 DELAY, SP_VOL LEVEL */
};

typedef struct {
    const char *label;           /* on the knob column (4 letters) */
    const char *name;            /* in the large readout */
    uint8_t id;                  /* SP_* */
    int16_t min, max;
    uint8_t fmt;                 /* PF_* */
    const char *const *names;    /* PF_ENUM */
} pdesc_t;
enum { PF_INT, PF_PCT, PF_BIP, PF_TIME, PF_CUT, PF_ENUM, PF_SEMI, PF_PAN };

typedef struct {
    const char *title;           /* "MAIN" */
    pdesc_t p[8];
} ppage_t;

void synth_init(void);
void synth_render(int16_t *lr, int frames);           /* interleaved stereo, frames a multiple of LP_BLOCK */
void synth_set_engine(int part, int eng);
void synth_load_preset(int part, int preset);          /* resets the part's parameters */
int synth_engine(int part);
int synth_preset(int part);
int synth_npresets(int eng);
const char *synth_preset_name(int eng, int preset);
const char *synth_engine_name(int eng);
int synth_param(int part, int id);                    /* current value (UI) */
void synth_set_param(int part, int id, int v);       /* audio context */
void synth_note(int part, int note, int vel, int on);
void synth_all_off(int part);
void synth_bend(int part, int v14);
void synth_press(int part, int v);
void synth_mod(int part, int v);
void synth_set_level(int part, int v);               /* the fader: 0..127 */
int synth_level(int part);
void synth_set_mute_live(int part, int on);
void synth_set_master(int v);                        /* 0..127 */
void synth_set_click_level(int v);
int synth_npages(int part);
const ppage_t *synth_page(int part, int n);
int synth_peak(int part);                            /* decaying level meter 0..255 (UI) */
const char *synth_drum_name(int part, int slot);
void synth_set_edit_slot(int part, int slot);         /* the drum sound the SOUND page shows (UI) */
int synth_edit_slot(int part);

#endif
