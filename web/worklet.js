// SPDX-License-Identifier: GPL-3.0-only
// Loupe emulator: runs the firmware core (loupe.wasm) on the audio thread, as the audio interrupt runs it on the
// keyboard. Inputs arrive as messages from the page; the screen, LEDs and pad colours go back as messages.
class LoupeProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.ex = null;
    this.pending = [];
    this.frames = 0;
    this.lastFrame = 0;
    this.lastState = 0;
    this.port.onmessage = (e) => (this.ex ? this.handle(e.data) : this.pending.push(e.data));
    WebAssembly.instantiate(options.processorOptions.wasm, {}).then(({ instance }) => {
      this.ex = instance.exports;
      this.ex.w_init();
      for (const m of this.pending) this.handle(m);
      this.pending = [];
      this.port.postMessage({ t: 'ready', sr: sampleRate });
    }).catch((err) => this.port.postMessage({ t: 'error', msg: String(err) }));
  }

  handle(m) {
    const x = this.ex;
    switch (m.t) {
      case 'key': x.w_key(m.i, m.v, m.d); break;
      case 'pad': x.w_pad(m.i, m.v, m.d); break;
      case 'press': x.w_pad_pressure(m.i, m.v); break;
      case 'btn': x.w_button(m.id, m.d); break;
      case 'enc': x.w_encoder(m.i, m.d); break;
      case 'fader': x.w_fader(m.i, m.v); break;
      case 'wheel': x.w_wheel(m.w, m.v); break;
      case 'midi': x.w_midi(m.st, m.d1, m.d2); break;
      case 'redraw': this.lastFrame = -1e9; break;
    }
  }

  process(inputs, outputs) {
    const out = outputs[0];
    const L = out[0], R = out[1] || out[0];
    const x = this.ex;
    if (!x) return true;
    const n = L.length;
    const ptr = x.w_audio(n);
    const pcm = new Int16Array(x.memory.buffer, ptr, n * 2);
    for (let i = 0; i < n; i++) {
      L[i] = pcm[2 * i] / 32768;
      R[i] = pcm[2 * i + 1] / 32768;
    }
    this.frames += n;
    const ms = (this.frames * 1000 / sampleRate) | 0;
    x.w_control(ms);
    if (ms - this.lastFrame >= 33) {               // the screen, at most ~30 times a second
      const s = x.w_screen(this.lastFrame < 0 ? 1 : 0);
      this.lastFrame = ms;
      if (s) {
        const px = new Uint16Array(x.memory.buffer, s, 240 * 240).slice();
        this.port.postMessage({ t: 'frame', px }, [px.buffer]);
      }
    }
    if (ms - this.lastState >= 40) {               // LEDs and pads
      this.lastState = ms;
      const leds = new Uint8Array(18), pads = new Uint32Array(16);
      for (let i = 0; i < 18; i++) leds[i] = x.w_led(i);
      for (let i = 0; i < 16; i++) pads[i] = x.w_pad_rgb(i);
      this.port.postMessage({ t: 'state', leds, pads });
    }
    return true;
  }
}
registerProcessor('loupe', LoupeProcessor);
