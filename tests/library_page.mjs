// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Marius Tarceatu (Loupe)
// The Library page (web/library.html, library.js) in headless Chrome, its Web MIDI wired to the host's simulated keyboard
// (build/host --remote-sim, or HOST=...): it connects, also where no patch was ever saved and the bank's place on the flash
// still holds what was there before Loupe; a keyboard that doesn't answer is told apart. Not part of tools/test.sh (it
// needs Playwright and Chrome):   node tests/library_page.mjs
import { spawn, execFileSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { existsSync, readFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { extname, join, normalize } from 'node:path';

let chromium;
try {
  ({ chromium } = await import('playwright'));
} catch {
  try {
    const root = execFileSync('npm', ['root', '-g'], { encoding: 'utf8' }).trim();
    ({ chromium } = await import(join(root, 'playwright/index.mjs')));
  } catch {
    console.log('library page: skipped (no Playwright)');
    process.exit(0);
  }
}
const ROOT = new URL('..', import.meta.url).pathname;
let fails = 0;
const check = (ok, what) => { console.log((ok ? 'ok: ' : 'FAIL: ') + what); if (!ok) fails++; };
const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css' };
const server = createServer((req, res) => {
  const path = normalize(decodeURIComponent(new URL(req.url, 'http://x').pathname)).replace(/^\/+/, '');
  const file = join(ROOT, 'web', path || 'library.html');
  if (path.includes('..') || !existsSync(file)) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'content-type': TYPES[extname(file)] || 'application/octet-stream' });
  res.end(readFileSync(file));
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));

const sim = spawn(process.env.HOST || join(ROOT, 'build/host'), ['--remote-sim'], { stdio: ['pipe', 'pipe', 'inherit'] });
const lines = createInterface({ input: sim.stdout });
let page, ready, deaf = false;
const readyP = new Promise((r) => { ready = r; });
lines.on('line', (s) => {
  if (s === 'READY') return ready();
  if (page && !deaf) page.evaluate((h) => window.__kb(h), s).catch(() => {});
});
await readyP;

const browser = await chromium.launch({ executablePath: process.env.CHROME || '/usr/bin/google-chrome', headless: true });
page = await browser.newPage();
const errors = [];
page.on('pageerror', (e) => errors.push(String(e)));
await page.exposeFunction('__toKb', (hex) => sim.stdin.write(hex + '\n'));
await page.addInitScript(() => {
  const hex = (a) => Array.from(a, (b) => b.toString(16).padStart(2, '0')).join('');
  const input = { id: 'i1', name: 'Loupe SMK-37', state: 'connected', onmidimessage: null };
  const output = { id: 'o1', name: 'Loupe SMK-37', state: 'connected', send: (d) => window.__toKb(hex(Array.from(d).slice(1, -1))) };
  const access = { inputs: new Map([['i1', input]]), outputs: new Map([['o1', output]]), onstatechange: null, sysexEnabled: true };
  window.__kb = (h) => {
    const b = h.match(/../g).map((x) => parseInt(x, 16));
    if (input.onmidimessage) input.onmidimessage({ data: Uint8Array.from([0xf0, ...b, 0xf7]) });
  };
  Object.defineProperty(Navigator.prototype, 'requestMIDIAccess', { configurable: true, value: async () => access });
});
const url = `http://127.0.0.1:${server.address().port}/library.html`;
const status = () => page.$eval('#status', (e) => e.textContent);
async function connect() {
  await page.goto(url);
  await page.click('#connect');
  await page.waitForFunction(() => /Connected|did not answer/.test(document.getElementById('status').textContent), null, { timeout: 9000 });
  return status();
}
let s = await connect();
check(/Connected: Loupe SMK-37/.test(s), 'library page: connects (' + s + ')');
check(/2 of 32/.test(await page.$eval('#patch-title', (e) => e.textContent)), 'library page: the two user patches');

sim.stdin.write('!junk\n');
await new Promise((r) => setTimeout(r, 300));
s = await connect();
check(/Connected: Loupe SMK-37/.test(s), 'library page: connects where no patch was ever saved, something else in their place (' + s + ')');
check(/0 of 32/.test(await page.$eval('#patch-title', (e) => e.textContent)) && !(await page.$eval('#lib', (e) => e.classList.contains('off'))),
  'library page: no user patches, the rest there');
await page.click('#save-bank');
await page.waitForFunction(() => /no user patches/.test(document.getElementById('status').textContent), null, { timeout: 5000 }).catch(() => {});
check(/no user patches yet/.test(await status()), 'library page: Save all patches: none yet (' + (await status()) + ')');
const got = page.waitForEvent('download', { timeout: 15000 }).catch(() => null);
await page.click('#save-all');
const file = await got;
check(file && /loupebackup$/.test(file.suggestedFilename()), 'library page: the full backup still saves (' + (await status()) + ')');

deaf = true;
s = await connect();
check(/did not answer/.test(s), 'library page: a silent keyboard is told (' + s + ')');
check(errors.length === 0, 'library page: no page errors' + (errors.length ? ': ' + errors[0] : ''));
await browser.close();
sim.stdin.end();
server.close();
console.log(fails ? 'LIBRARY PAGE FAILED: ' + fails : 'LIBRARY PAGE PASSED');
process.exit(fails ? 1 : 0);
