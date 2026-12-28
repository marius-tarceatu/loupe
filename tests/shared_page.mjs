// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Marius Tarceatu (Loupe)
// The Shared page (web/shared.html, shared.js) in headless Chrome, from build/web (tools/build_web.sh first): every entry of
// web/shared/list.json reads as its file says; with the simulated keyboard (build/host --remote-sim, or HOST=...) a song and
// a sound are heard, and put on the keyboard, a place in use asked about first. Not part of tools/test.sh (Playwright and
// Chrome):   node tests/shared_page.mjs [song.loupe]
import { spawn, execFileSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { existsSync, readFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { extname, join, normalize } from 'node:path';
import * as L from '../web/loupe-link.js';

const ROOT = new URL('..', import.meta.url).pathname;
let fails = 0;
const check = (ok, what) => { console.log((ok ? 'ok: ' : 'FAIL: ') + what); if (!ok) fails++; };

const real = JSON.parse(readFileSync(join(ROOT, 'web/shared/list.json'), 'utf8'));
for (const it of real) {
  const f = join(ROOT, 'web/shared', it.file || ''), b = existsSync(f) ? new Uint8Array(readFileSync(f)) : null;
  check(b && it.name && it.by && (/\.loupepatch$/.test(it.file) ? L.readPatchFile(b) : L.sessionSummary(b)), 'shared: ' + it.file + ' is whole, with a name and by whom');
}

let chromium;
try {
  const root = execFileSync('npm', ['root', '-g'], { encoding: 'utf8' }).trim();
  ({ chromium } = await import(join(root, 'playwright/index.mjs')));
} catch {
  console.log('shared page: skipped (no Playwright)');
  process.exit(fails ? 1 : 0);
}
const sim = spawn(process.env.HOST || join(ROOT, 'build/host'), ['--remote-sim'], { stdio: ['pipe', 'pipe', 'inherit'] });
const lines = createInterface({ input: sim.stdout });
let page = null, own = null, ready;
const readyP = new Promise((r) => { ready = r; });
lines.on('line', (s) => {
  if (s === 'READY') return ready();
  if (own) own.frame(Uint8Array.from(s.match(/../g).map((h) => parseInt(h, 16))));
  else if (page) page.evaluate((h) => window.__kb(h), s).catch(() => {});
});
await readyP;
const hex = (a) => Array.from(a, (x) => x.toString(16).padStart(2, '0')).join('');
const kb = new L.LoupeLink({ send: (b) => sim.stdin.write(hex(b) + '\n') });
const direct = async (f) => { own = kb; try { return await f(kb); } finally { own = null; } };

sim.stdin.write('!demo\n');
// what the page shows here: a song (the simulated keyboard's own, or the file given) and one of its sounds
const song = process.argv[2] ? new Uint8Array(readFileSync(process.argv[2])) : await direct((k) => k.read(0));
const rec = L.parseBank(await direct((k) => k.read(L.BANK))).find((p) => p.used).rec;
const setup = await direct((k) => k.read(2));             // (a song without a loop: its sounds, nothing to listen to)
const files = { 'a song.loupe': song, 'a setup.loupe': setup, 'a sound.loupepatch': L.patchFile(rec), 'broken.loupe': song.slice(0, 200),
  'list.json': JSON.stringify([
    { file: 'a song.loupe', name: 'A song', by: 'Someone', about: 'A line about it.', sig: '7/8' },
    { file: 'a setup.loupe', name: 'A setup', by: 'Someone' }, { file: 'broken.loupe', name: 'Broken', by: 'Someone' }, { file: 'missing.loupe', name: 'Missing', by: 'Someone' },
    { file: 'a sound.loupepatch', name: '<b>A sound</b>', by: 'Someone else', link: 'https://example.com/' }]) };
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.wasm': 'application/wasm', '.json': 'application/json' };
const server = createServer((req, res) => {
  const path = normalize(decodeURIComponent(new URL(req.url, 'http://x').pathname)).replace(/^\/+/, '');
  const mine = path.startsWith('shared/') ? files[path.slice(7)] : null, file = join(ROOT, 'build/web', path);
  if (path.includes('..') || (path.startsWith('shared/') ? !mine : !existsSync(file))) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'content-type': TYPES[extname(path)] || 'application/octet-stream' });
  res.end(mine ? Buffer.from(mine) : readFileSync(file));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));

const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', headless: true, args: ['--autoplay-policy=no-user-gesture-required'] });
page = await browser.newPage({ viewport: { width: 390, height: 844 } });
const errors = [];
page.on('pageerror', (e) => errors.push(String(e)));
await page.route(/goatcounter|zgo/, (r) => r.abort());
await page.exposeFunction('__toKb', (h) => sim.stdin.write(h + '\n'));
await page.addInitScript(() => {
  const toHex = (a) => Array.from(a, (b) => b.toString(16).padStart(2, '0')).join('');
  const input = { id: 'i1', name: 'Loupe SMK-37', state: 'connected', onmidimessage: null };
  const output = { id: 'o1', name: 'Loupe SMK-37', state: 'connected', send: (d) => window.__toKb(toHex(Array.from(d).slice(1, -1))) };
  const access = { inputs: new Map([['i1', input]]), outputs: new Map([['o1', output]]), sysexEnabled: true };
  window.__kb = (h) => { if (input.onmidimessage) input.onmidimessage({ data: Uint8Array.from([0xf0, ...h.match(/../g).map((x) => parseInt(x, 16)), 0xf7]) }); };
  Object.defineProperty(Navigator.prototype, 'requestMIDIAccess', { configurable: true, value: async () => access });
  // what is heard: the loudest sample at the output so far
  const con = AudioNode.prototype.connect;
  AudioNode.prototype.connect = function (to, ...a) {
    if (to === this.context.destination) {
      const an = this.context.createAnalyser(), d = new Float32Array(an.fftSize);
      con.call(this, an);
      window.__peak = 0;
      setInterval(() => { an.getFloatTimeDomainData(d); for (const v of d) window.__peak = Math.max(window.__peak, Math.abs(v)); }, 20);
    }
    return con.call(this, to, ...a);
  };
});
await page.goto(`http://127.0.0.1:${server.address().port}/shared.html`);
await page.waitForSelector('.item');
const text = (sel) => page.$$eval(sel, (a) => a.map((e) => e.textContent));
check((await text('.item h3')).join() === 'A song,A setup,<b>A sound</b>' && (await text('.sh h2')).slice(0, 2).join() === 'Songs,Sounds',
  'shared page: the song and the sound listed; a broken or missing file is not');
console.log('   ' + (await text('.what')).join(' | '));
check(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'shared page: fits a phone');

const cards = await page.$$('.item');
check((await text('.item .primary')).join() === 'Listen,Listen' && /no loops/.test((await text('.what'))[1]), 'shared page: a song without a loop: said, nothing to listen to');
for (const [i, what] of [[0, 'the song'], [2, 'the sound']]) {
  await (await cards[i].$('button')).click();
  await page.waitForFunction(() => window.__peak > 0.02, null, { timeout: 15000 }).catch(() => {});
  await page.waitForTimeout(i ? 700 : 2500);
  const peak = await page.evaluate(() => window.__peak), n = (await page.$$('canvas')).length;
  const lit = await page.evaluate(() => { const c = document.querySelector('canvas'); return c ? new Set(new Uint32Array(c.getContext('2d').getImageData(0, 0, 240, 240).data.buffer)).size : 0; });
  check(peak > 0.02 && n === 1 && lit > 10, `shared page: Listen: ${what} heard (peak ${peak.toFixed(3)}), its screen shown (${lit} colours)`);
  if (process.env.SHOTS) await page.screenshot({ path: join(process.env.SHOTS, i ? 'shared_sound.png' : 'shared_song.png'), fullPage: true });
}
await (await cards[2].$('button')).click();
check((await page.$$('canvas')).length === 0 && (await text('.item .primary')).join() === 'Listen,Listen', 'shared page: Stop: one at a time, and quiet again');

const said = async (re) => { await page.waitForFunction((r) => new RegExp(r).test(document.getElementById('say').textContent), re, { timeout: 15000 }).catch(() => {}); return page.$eval('#say', (e) => e.textContent); };
const putBtn = (i) => cards[i].$$('button').then((b) => b[b.length - 1]);
// slot 5 is empty: straight in
await (await putBtn(0)).click();
await page.waitForSelector('#ask[open]');
if (process.env.SHOTS) await page.screenshot({ path: join(process.env.SHOTS, 'shared_slots.png') });
await page.click('#ask-slots button:nth-child(5)');
let s = await said('is in slot 5');
if (process.env.SHOTS) await page.screenshot({ path: join(process.env.SHOTS, 'shared_done.png') });
let got = await direct((k) => k.read(4));
check(/slot 5/.test(s) && got && hex(got) === hex(song), 'shared page: a song into an empty slot (' + s + ')');
// slot 3 has a song: asked; no, then yes
const before = hex(await direct((k) => k.read(2)));
await (await putBtn(0)).click();
await page.waitForSelector('#ask[open]');
await page.click('#ask-slots button:nth-child(3)');
const q = await page.$eval('#ask-title', (e) => e.textContent) + ' ' + await page.$eval('#ask-text', (e) => e.textContent);
if (process.env.SHOTS) await page.screenshot({ path: join(process.env.SHOTS, 'shared_ask.png') });
await page.click('#ask-no');
await page.click('#ask-no');
s = await said('Nothing changed');
check(/Are you sure/.test(q) && /WALTZ 2/.test(q) && /Nothing changed/.test(s) && hex(await direct((k) => k.read(2))) === before, 'shared page: over a song: asked (' + q + '), Cancel leaves it');
await (await putBtn(0)).click();
await page.waitForSelector('#ask[open]');
await page.click('#ask-slots button:nth-child(3)');
await page.click('#ask-yes');
s = await said('is in slot 3');
check(hex(await direct((k) => k.read(2))) === hex(song), 'shared page: Yes: replaced (' + s + ')');
// a sound into an empty place; the others stay
const bank = L.parseBank(await direct((k) => k.read(L.BANK))), free = bank.findIndex((p) => !p.used);
await (await putBtn(2)).click();
await page.waitForSelector('#ask[open]');
await page.click(`#ask-slots button:nth-child(${free + 1})`);
s = await said('is in U');
const now = L.parseBank(await direct((k) => k.read(L.BANK)));
check(hex(now[free].rec) === hex(rec) && now.every((p, i) => i === free || hex(p.rec) === hex(bank[i].rec)), 'shared page: a sound into an empty place, the others as they were (' + s + ')');
check(!errors.length, 'shared page: no page errors' + (errors.length ? ': ' + errors[0] : ''));
await browser.close();
sim.stdin.end();
server.close();
console.log(fails ? 'SHARED PAGE FAILED: ' + fails : 'SHARED PAGE PASSED');
process.exit(fails ? 1 : 0);
