// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Marius Tarceatu (Loupe)
// The Shared page: songs and sounds from people who use Loupe (shared/list.json and the files next to it), heard in the
// browser (the same core as the emulator, web/worklet.js), saved as files, or put on the keyboard (web/loupe-link.js).
//
// To add one: its file in web/shared/, and in list.json {"file", "name", "by", "about", "sig" (a song's time signature when
// not 4/4), "link" (their page, if they want one)}. tests/shared_test.mjs checks every entry against its file.
import * as L from './loupe-link.js';

const SEND_TO = '';                                 // where people send theirs (an email address); '' leaves that part out
const $ = (id) => document.getElementById(id);
const V = encodeURIComponent(globalThis.LOUPE_VERSION || 'dev');
const el = (tag, cls, text) => {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
};
let sayEnd = 0;
function say(msg, err) {                            // at the bottom of the window, gone by itself
  $('say').textContent = msg;
  $('say').className = err ? 'err' : '';
  clearTimeout(sayEnd);
  sayEnd = setTimeout(() => { $('say').textContent = ''; }, 12000);
}

// ---- the list ----
export function describe(item, bytes) {             // what the file says of itself; null when it is no song and no sound
  if (/\.loupepatch$/.test(item.file)) {
    const rec = L.readPatchFile(bytes);
    if (!rec) return null;
    const e = L.ENGINES[rec[1]] || '?';
    return { sound: true, rec, engine: e, what: 'A sound for ' + ({ KEYS: 'the DX7', VA: 'the VA synth' }[e] || e) };
  }
  const s = L.sessionSummary(bytes);
  if (!s) return null;
  const loops = bytes[6];                           // (none: a setup, its sounds and chords ready to play)
  return { sound: false, loops, newer: !!(bytes[15] & 0xf8) || s.tracks.some((t) => t.engine === 'PIANO'),
    what: s.bpm + ' BPM, ' + (item.sig || '4/4') + ', ' + (loops ? loops + (loops === 1 ? ' loop' : ' loops') : 'a setup: sounds, no loops') };
}
function button(text, fn, primary) {
  const b = el('button', 'chip' + (primary ? ' primary' : ''), text);
  b.type = 'button';
  b.onclick = fn;
  return b;
}
function card(it) {
  const c = el('article', 'item');
  c.append(el('h3', '', it.name));
  const by = el('p', 'by', 'by ');
  if (/^https:\/\//.test(it.link || '')) {
    const a = el('a', '', it.by);
    a.href = it.link; a.target = '_blank'; a.rel = 'noopener';
    by.append(a);
  } else by.append(it.by);
  c.append(by, el('p', 'what', it.d.what));
  if (it.about) c.append(el('p', '', it.about));
  if (it.d.newer) c.append(el('p', 'new', 'Needs a Loupe newer than 0.9'));
  const row = el('div', 'row');
  const listen = it.d.sound || it.d.loops ? button('Listen', () => toggle(it, c, listen), true) : '';
  const save = el('a', 'chip', 'Save the file');
  save.href = 'shared/' + encodeURIComponent(it.file);
  save.download = it.file;
  row.append(listen, save, button('Put it on the keyboard', () => put(it)));
  c.append(row);
  return c;
}
async function start() {
  let list = [];
  try {
    list = await (await fetch('shared/list.json?v=' + V)).json();
    await Promise.all(list.map(async (it) => {
      const r = await fetch('shared/' + encodeURIComponent(it.file));
      it.bytes = r.ok ? new Uint8Array(await r.arrayBuffer()) : null;
      it.d = it.bytes && describe(it, it.bytes);
    }));
  } catch (e) {
    say('The list did not load: ' + e.message, true);
    return;
  }
  for (const [title, sound] of [['Songs', false], ['Sounds', true]]) {
    const some = list.filter((it) => it.d && it.d.sound === sound);
    if (!some.length) continue;
    const box = el('div', 'list');
    box.append(...some.map(card));
    $('lists').append(el('h2', '', title), box);
  }
  if (!list.some((it) => it.d)) $('lists').append(el('p', 'lead', 'Nothing here yet.'));
  if (SEND_TO) {
    $('send-to').textContent = SEND_TO;
    $('send-to').href = 'mailto:' + SEND_TO + '?subject=' + encodeURIComponent('A song for the Loupe page');
    $('send').classList.remove('hidden');
  }
}

// ---- listening: Loupe itself, in the browser, with this one song or sound ----
let playing = null;                                 // { it, ctx, button, canvas, timers }
function stop() {
  const p = playing;
  playing = null;
  if (!p) return;
  p.timers.forEach(clearTimeout);
  p.canvas.remove();
  p.button.textContent = 'Listen';
  p.ctx.close();
}
async function toggle(it, c, btn) {
  const mine = playing && playing.it === it;
  stop();
  if (mine) return;
  const canvas = el('canvas');
  canvas.width = canvas.height = 240;
  canvas.setAttribute('role', 'img');
  canvas.setAttribute('aria-label', "Loupe's screen while it plays");
  const ctx = new AudioContext({ sampleRate: 44100 }), me = { it, ctx, button: btn, canvas, timers: [] };
  playing = me;
  btn.textContent = 'Stop';
  c.insertBefore(canvas, c.lastElementChild);
  try {
    await ctx.audioWorklet.addModule('worklet.js?v=' + V);
    const wasm = await (await fetch('loupe.wasm?v=' + V)).arrayBuffer();
    if (playing !== me) return;
    const slots = new Array(11).fill(null);
    slots[it.d.sound ? L.BANK : 0] = (it.d.sound ? L.buildBank([{ used: true, rec: it.d.rec }, ...new Array(31).fill({})]) : it.bytes).slice().buffer;
    const node = new AudioWorkletNode(ctx, 'loupe', { numberOfInputs: 0, outputChannelCount: [2], processorOptions: { wasm, slots, quiet: true } });
    const g = canvas.getContext('2d'), img = g.createImageData(240, 240), px32 = new Uint32Array(img.data.buffer);
    node.port.onmessage = (e) => {
      const m = e.data;
      if (m.t === 'ready') node.port.postMessage(it.d.sound ? { t: 'sound', track: 3 } : { t: 'song' });
      else if (m.t === 'loaded' && !m.ok) { stop(); say(it.name + ' would not load here.', true); }
      else if (m.t === 'loaded' && it.d.sound) phrase(me, node);
      else if (m.t === 'error') { stop(); say('Could not start: ' + m.msg, true); }
      else if (m.t === 'frame') {
        for (let i = 0; i < px32.length; i++) {
          const v = m.px[i], r = v >> 11, gr = (v >> 5) & 63, b = v & 31;
          px32[i] = 0xff000000 | (b << 3 | b >> 2) << 16 | (gr << 2 | gr >> 4) << 8 | (r << 3 | r >> 2);
        }
        g.putImageData(img, 0, 0);
      }
    };
    node.connect(ctx.destination);
    await ctx.resume();
    say('');
  } catch (e) {
    if (playing === me) stop();
    say('Could not start: ' + e.message, true);
  }
}
function phrase(me, node) {                         // a sound: a few notes low to high, then a chord, over again
  const NOTES = [[0, 0, 400], [450, 12, 400], [900, 16, 400], [1350, 19, 400], [1800, 24, 400], [2400, 12, 1800], [2400, 16, 1800], [2400, 19, 1800]];
  const later = (f, ms) => me.timers.push(setTimeout(f, ms));
  for (const [at, key, len] of NOTES) {
    later(() => node.port.postMessage({ t: 'key', i: key, v: 96, d: 1 }), at);
    later(() => node.port.postMessage({ t: 'key', i: key, v: 0, d: 0 }), at + len);
  }
  later(() => { me.timers = []; if (playing === me) phrase(me, node); }, 5400);
}

// ---- onto the keyboard ----
let link = null, port = null, working = false;
async function connect() {
  if (!navigator.requestMIDIAccess) throw new Error('this browser can\'t reach the keyboard. Use Chrome or Edge on a computer');
  let access;
  try { access = await navigator.requestMIDIAccess({ sysex: true }); } catch (e) { throw new Error('MIDI access was refused. Allow it for this page (the icon in the address bar) and try again'); }
  const find = (m) => { const a = [...m.values()].filter((p) => p.state !== 'disconnected'); return a.find((p) => /loupe/i.test(p.name)) || a.find((p) => /smk/i.test(p.name)); };
  const i = find(access.inputs), o = find(access.outputs);
  if (!i || !o) throw new Error('no Loupe keyboard found. Plug it in over USB and close other music apps');
  if (i !== port) {
    if (port) port.onmidimessage = null;
    port = i;
    link = new L.LoupeLink({ send: (b) => o.send([0xf0, ...b, 0xf7]) });
    i.onmidimessage = (e) => { const d = e.data; if (d[0] === 0xf0) link.frame(d.subarray(1, d[d.length - 1] === 0xf7 ? d.length - 1 : d.length)); };
  }
  return link;
}
// a place chosen (slots: [{ used, text }]): its number, -1 none; one in use is asked about first
function choose(title, text, slots) {
  return new Promise((done) => {
    const d = $('ask');
    let at = -1, answer = -1;
    const show = () => {
      $('ask-slots').classList.toggle('hidden', at >= 0);
      $('ask-yes').classList.toggle('hidden', at < 0);
      $('ask-title').textContent = at < 0 ? title : 'Are you sure?';
      $('ask-text').textContent = at < 0 ? text : 'This replaces ' + slots[at].text + '. It can\'t be brought back.';
    };
    $('ask-slots').replaceChildren(...slots.map((s, i) => button((i + 1) + '  ' + s.text, () => {
      if (!s.used) { answer = i; d.close(); return; }
      at = i;
      show();
    })));
    $('ask-yes').onclick = () => { answer = at; d.close(); };
    $('ask-no').onclick = () => { if (at >= 0) { at = -1; show(); } else d.close(); };
    d.onclose = () => done(answer);
    show();
    d.showModal();
  });
}
async function put(it) {
  if (working) return;
  working = true;
  try {
    say('Looking for the keyboard...');
    const k = await connect(), info = await k.info();
    say('Connected.');
    const progress = (n, all) => say('Writing ' + it.name + ': ' + Math.round(100 * n / all) + '%');
    if (it.d.sound) {
      let bank = null;
      try { bank = await k.read(L.BANK); } catch (e) { if (e.message !== L.STATUS[2]) throw e; }   // (no patch ever saved)
      const list = L.parseBank(bank) || Array.from({ length: 32 }, () => ({ used: false }));
      const i = await choose('Which place for ' + it.name + '?', 'Your keyboard\'s 32 user patches:', list.map((p) => ({ used: p.used, text: p.used ? p.name : '(empty)' })));
      if (i < 0) { say('Nothing changed.'); return; }
      list[i] = { used: true, rec: it.d.rec };
      await k.write(L.BANK, L.buildBank(list), progress);
      say(it.name + ' is in U' + String(i + 1).padStart(2, '0') + '.');
    } else {
      const i = await choose('Which slot for ' + it.name + '?', 'Your keyboard\'s 8 songs:',
        info.slots.map((s) => ({ used: s.used, text: s.used ? (s.name || 'a song') + ', ' + s.bpm + ' BPM' : '(empty)' })));
      if (i < 0) { say('Nothing changed.'); return; }
      await k.write(i, it.bytes, progress);
      say(it.name + ' is in slot ' + (i + 1) + '. On the keyboard: SHIFT + GLOBE, then LOAD.');
    }
  } catch (e) {
    say(e.message === L.STATUS[2] ? it.name + ' needs a newer Loupe than the one on your keyboard: update it on the Install page. Nothing changed.'
      : 'Not done: ' + e.message + '.', true);
  } finally {
    working = false;
  }
}

if (typeof document !== 'undefined') start();
