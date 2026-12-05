// SPDX-License-Identifier: GPL-3.0-only
// The Screen page's copy of the keyboard's screen: the tile frames src/mirror.c sends (their format is there),
// decoded into 240 x 240 RGB565 and RGBA for a canvas. Used by screen.js and by tests/library_test.mjs.
import { HDR, unpack7 } from './loupe-link.js';

export const W = 240, H = 240, T = 8, COLS = W / T;
export const SCREEN_FRAME = 0x49;              // (SCREEN's reply 0x48, | 1: the tiles that follow it)

export function isScreenFrame(f) {
  return f.length >= 5 && f[0] === HDR[0] && f[1] === HDR[1] && f[2] === HDR[2] && f[3] === SCREEN_FRAME;
}

export class ScreenCopy {
  constructor() {
    this.px = new Uint16Array(W * H);          // RGB565, as the keyboard draws it
    this.rgba = new Uint8ClampedArray(W * H * 4);
    for (let i = 3; i < this.rgba.length; i += 4) this.rgba[i] = 255;
    this.tiles = 0;                            // decoded so far
    this.bytes = 0;                            // received so far (F0 .. F7)
    this.dirty = false;                        // something changed since the page last drew it
  }
  // a frame (the bytes between F0 and F7): the tiles it carried; -1 if it is no screen frame or is malformed
  frame(f) {
    if (!isScreenFrame(f)) return -1;
    const raw = unpack7(f, 5);
    let i = 0, n = 0;
    while (i < raw.length) {
      const len = raw[i], id = raw[i + 1] | (raw[i + 2] << 8), end = i + len;
      if (len < 4 || end > raw.length || id >= COLS * COLS) return -1;
      const x0 = (id % COLS) * T, y0 = Math.floor(id / COLS) * T;
      let k = i + 3, p = 0;
      while (p < T * T && k < end) {
        const c = raw[k++];
        if (c < 0x80) {                        // a run: c + 1 pixels of one colour
          if (k + 2 > end) return -1;
          const col = (raw[k] << 8) | raw[k + 1];
          k += 2;
          for (let r = c + 1; r > 0 && p < T * T; r--) this.put(x0, y0, p++, col);
        } else {                               // c - 0x7F pixels, each its own colour
          for (let r = c - 0x7f; r > 0 && p < T * T; r--) {
            if (k + 2 > end) return -1;
            this.put(x0, y0, p++, (raw[k] << 8) | raw[k + 1]);
            k += 2;
          }
        }
      }
      if (p !== T * T || k !== end) return -1;
      i = end;
      n++;
    }
    this.tiles += n;
    this.bytes += f.length + 2;
    if (n) this.dirty = true;
    return n;
  }
  put(x0, y0, p, c) {
    const o = (y0 + (p >> 3)) * W + x0 + (p & 7), q = o * 4, r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    this.px[o] = c;
    this.rgba[q] = (r << 3) | (r >> 2);
    this.rgba[q + 1] = (g << 2) | (g >> 4);
    this.rgba[q + 2] = (b << 3) | (b >> 2);
  }
  // FNV-1a over the pixels, high byte first (the host's !shot prints the same of the real screen)
  hash() {
    let h = 0x811c9dc5;
    for (let i = 0; i < this.px.length; i++) {
      h = Math.imul(h ^ (this.px[i] >> 8), 16777619) >>> 0;
      h = Math.imul(h ^ (this.px[i] & 255), 16777619) >>> 0;
    }
    return h >>> 0;
  }
}
