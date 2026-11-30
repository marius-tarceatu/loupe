/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the looper engine. Eight MIDI loop tracks against one tempo.
 *
 * Time: a global tick counter (LP_PPQN a quarter note) runs while the transport plays; it is negative during the
 * count-in. Each track loops `len` ticks from its `anchor` (the global tick of its position 0), so tracks of
 * different lengths stay in sync. Loops start and close on boundaries (a beat, half a bar or a bar: `close_q`),
 * like clip launching in Ableton.
 *
 * Events keep the tick they were played at (`tick`) and the tick they play at (`etick`: `tick` moved by the
 * track's quantize, when on). The array is sorted by `etick`, so playback walks it with a cursor; quantize can be
 * changed at any time without losing the played timing.
 *
 * Passes: each recording pass has a number. An event is visible while born <= cur_pass and it is not dead
 * (dead == 0 or dead > cur_pass): undo steps cur_pass back, redo forward. Replace mode marks the older events it
 * records over as dead in its pass, so undo brings them back.
 *
 * Threading: everything here runs in the audio context (lp_block). The control side talks to it through
 * commands (looper_cmd_*), queued by app.c and applied at the start of a block. The UI only reads. */
#ifndef LOUPE_LOOPER_H
#define LOUPE_LOOPER_H
#include "loupe.h"

enum { EV_NOTEON, EV_NOTEOFF, EV_PARAM, EV_BEND, EV_PRESS, EV_MOD };

typedef struct {
    uint16_t tick, etick;        /* played at / plays at (0 .. len - 1) */
    uint8_t kind, d1, d2;        /* NOTEON/OFF: note, velocity; PARAM: id, value; BEND: lsb, msb; PRESS, MOD: value */
    uint8_t born, dead;          /* passes */
    uint8_t cyc;                 /* the loop cycle (low 8 bits) it would first play in: skipped then, it was heard live */
} lev_t;

enum { TS_EMPTY, TS_ARMED, TS_REC, TS_PLAY };   /* track state; TS_PLAY includes overdubbing (od) */
enum { CQ_BEAT, CQ_HALF, CQ_BAR };
enum { QG_8, QG_16, QG_32, QG_8T, QG_16T, QG_COUNT };
enum { XP_STOPPED, XP_COUNTIN, XP_PLAYING };

typedef struct {
    lev_t ev[LP_MAXEV];
    uint16_t nev;
    uint16_t len;                /* loop length in ticks, 0 = none */
    int32_t anchor;              /* global tick of position 0 */
    int32_t rec_start;           /* TS_ARMED / TS_REC: global tick the take starts at */
    int32_t close_at;            /* TS_REC: the boundary it closes at (0x7fffffff = open) */
    uint8_t state, od;           /* od: overdubbing a playing loop */
    uint8_t cur_pass, max_pass, rec_pass, fresh_pass;
    uint8_t muted, replace;
    uint8_t q_on, q_grid, q_str; /* quantize: on, grid (QG_*), strength 0..100 % */
    uint8_t swing;               /* 0..127: the off-beats of the grid (1/16 when quantize is off) late, up to a triplet */
    uint8_t wraps;               /* loop cycles played (low 8 bits) */
    uint16_t cursor;             /* next event to play */
    uint16_t pos;                /* last playback position (for the UI) */
    uint16_t full;               /* 1 once an event was dropped for lack of room */
    uint8_t held[16];            /* notes whose note-on is in the loop and whose key is still down (bitmap) */
    int16_t touch_tick[256];     /* PARAM automation: the tick of this pass's last event of each id, -1 none */
} track_lp_t;

typedef struct {
    track_lp_t t[LP_NTRK];
    int32_t gtick;               /* global tick */
    uint32_t gfrac;              /* its fraction, Q16 */
    uint16_t bpm10;              /* tempo, BPM x 10 */
    uint8_t xport;               /* XP_* */
    uint8_t close_q;             /* CQ_* */
    uint8_t countin;             /* count-in before recording from stop: 1 bar */
    uint8_t met_on;              /* metronome clicks */
    int32_t stop_at;             /* stop at this global tick (end of bar), INT32_MIN = none */
    int32_t last_beat;           /* the last beat the metronome clicked */
} looper_t;

extern looper_t LP;

/* what the looper plays: the sound side implements these (synth.c) */
void out_note(int trk, int note, int vel, int on);
void out_param(int trk, int id, int value);
void out_bend(int trk, int value14);
void out_press(int trk, int value);
void out_mod(int trk, int value);
void out_all_off(int trk);
void out_click(int accent);

void looper_init(void);
void looper_block(void);                         /* advance one block (LP_BLOCK samples) and play what is due */

/* commands: audio context (app.c applies them from its queue) */
void looper_play(void);
void looper_stop(int at_bar_end);
void looper_rec_button(int trk);                /* arm / start / close / overdub on/off, by the track's state;
                                                 * starting one ends the others' recording (one take at a time) */
void looper_end_recording(int trk);             /* cancel an armed take, close a first take, stop an overdub */
void looper_live(int trk, int kind, int d1, int d2);   /* something played on the track: recorded if recording */
void looper_undo(int trk);
void looper_redo(int trk);
void looper_clear(int trk);
void looper_mute(int trk, int on);
void looper_set_quant(int trk, int on, int grid, int strength);
void looper_set_swing(int trk, int swing);      /* 0..127 */
void looper_set_tempo(int bpm10);

/* queries (any context) */
int looper_bar_beat(int *bar, int *beat);        /* 1-based; returns 0 while stopped */
int looper_track_bars(const track_lp_t *t);      /* length in bars, rounded up */
int looper_visible_count(const track_lp_t *t);
static inline int looper_has_loop(const track_lp_t *t) { return t->len && t->cur_pass; }
static inline int looper_recording(const track_lp_t *t) { return t->state == TS_REC || (t->state == TS_PLAY && t->od); }
extern const uint16_t QG_TICKS[QG_COUNT];
extern const char *const QG_NAME[QG_COUNT];

#endif
