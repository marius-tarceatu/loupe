/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: what a platform (the browser emulator, the SMK-37) calls. Two contexts:
 *   control: the input calls, loupe_control, the screen and LED queries (a main loop);
 *   audio:   loupe_audio (the audio interrupt / worklet), which runs the looper and the synth.
 * The control side reaches the audio side only through a single-producer, single-consumer command queue. */
#ifndef LOUPE_API_H
#define LOUPE_API_H
#include <stdint.h>

void loupe_init(void);

/* inputs (control context) */
void loupe_key(int index, int velocity, int down);    /* keybed key 0..36 (C3..C6 at octave 0), velocity 1..127 */
void loupe_pad(int index, int velocity, int down);    /* pad 0..15: 0..7 the top row, 8..15 the bottom, left to right */
void loupe_pad_pressure(int index, int value);        /* 0..127 */
void loupe_button(int id, int down);                  /* BTN_* (loupe.h) */
void loupe_encoder(int index, int delta);             /* knob 0..7: detents since the last call, + clockwise */
void loupe_fader(int index, int value);               /* fader 0..3: 0..127 */
void loupe_wheel(int which, int value);               /* 0: pitch bend 0..16383 (8192 centre), 1: modulation 0..127 */
void loupe_midi_in(const uint8_t *msg, int len);      /* a complete short MIDI message from outside */

void loupe_control(uint32_t now_ms);                  /* call every few milliseconds */

/* outputs (control context) */
int loupe_screen_dirty(void);                         /* 1 when the screen should be drawn again */
void loupe_screen_band(uint16_t *buf, int y0, int h); /* draw rows y0 .. y0 + h - 1 (RGB565, 240 a row) */
uint32_t loupe_pad_rgb(int index);                    /* 0xRRGGBB */
int loupe_led(int button);                            /* 0 / 1 */

/* audio context: interleaved stereo int16, frames a multiple of 32 */
void loupe_audio(int16_t *lr, int frames);

#endif
