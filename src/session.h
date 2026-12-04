/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: sessions in the platform's save slots (session.c). Control context. */
#ifndef LOUPE_SESSION_H
#define LOUPE_SESSION_H
#include <stdint.h>

typedef struct {
    uint8_t used;                /* the slot holds a session Loupe can read */
    uint8_t loops;               /* tracks with a loop */
    uint16_t bpm10;
} slot_info_t;

int session_save(int slot);                     /* 1 saved */
int session_load(int slot);                     /* 1 loaded; 0: unreadable, nothing changed. Only with the audio
                                                 * held (app.c) */
void session_info(int slot, slot_info_t *out);  /* reads the slot's header */
int session_erase(int slot);

/* the device's own settings (not a session's): the slot LP_SETTINGS_SLOT */
typedef struct {
    uint8_t theme, met_auto, clock_src;   /* (met_auto: unused since 4 Dec, written 0) */
    uint8_t master;              /* the master volume 0..127 (SHIFT + knob 1); 0xFF: none saved yet */
} settings_t;
int settings_load(settings_t *out);             /* 1 read (else out is untouched) */
int settings_save(const settings_t *in);

#endif
