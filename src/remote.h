/* SPDX-License-Identifier: GPL-3.0-only */
/* Loupe: the Library's link over USB MIDI SysEx (remote.c has the protocol) */
#ifndef LOUPE_REMOTE_H
#define LOUPE_REMOTE_H
#include <stdint.h>

#define RM_VERSION 1
enum { RM_INFO = 1, RM_READ, RM_CHUNK_CMD, RM_WRITE, RM_DATA, RM_COMMIT, RM_LOAD };

/* a received SysEx frame (the bytes between F0 and F7); a reply, if it is ours, through send (also without F0/F7) */
void remote_frame(const uint8_t *p, int n, void (*send)(const uint8_t *msg, int n));
int remote_pack7(const uint8_t *in, int n, uint8_t *out);           /* 8 bytes out for each 7 in */
int remote_unpack7(const uint8_t *in, int n, uint8_t *out, int max); /* -1: more than max */

#endif
