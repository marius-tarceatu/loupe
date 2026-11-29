/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the control side's state (app.c), read by the UI (ui.c). */
#ifndef LOUPE_APP_H
#define LOUPE_APP_H
#include "loupe.h"

enum { PG_MAIN, PG_SOUND, PG_LOOP, PG_GLOBAL, PG_PATCH, PG_FX };

typedef struct {
    uint8_t sel;                 /* selected track */
    uint8_t shift;               /* BT held */
    uint8_t page, sound_page;
    uint8_t padmode;             /* 0 loop, 1 drum */
    uint8_t fbank;               /* faders: 0 tracks 1-4, 1 tracks 5-8 */
    int8_t oct;
    uint8_t met_level, master;
    uint8_t last_knob;           /* the knob last turned (the large readout) */
    uint32_t now;
    uint32_t pop_until;          /* the knob pop-up on the main view */
    char pop_label[20], pop_value[16];
    int16_t pop_frac;            /* 0..256: its bar, -1 none */
    uint32_t toast_until;
    char toast[40];
    uint8_t fader_pick[LP_NFADERS];
    uint32_t pad_down[LP_NPADS];
    uint8_t pad_long[LP_NPADS];
    uint32_t taps[4];
    uint8_t ntaps;
    uint8_t dirty;
    uint8_t drum_slot;           /* last drum hit (the drum name in the footer) */
} app_t;

extern app_t APP;

extern const char *const TRACK_NAME[LP_NTRK];
extern const uint32_t TRACK_RGB[LP_NTRK];

void app_audio_block(void);      /* audio context, once a block, before the synth renders it */
void ui_draw(void);              /* the whole scene, clipped to the current band */
void param_text(int part, int id, int v, char *out);   /* a parameter's value as shown */
void fmt_int(char *out, int v);

#endif
