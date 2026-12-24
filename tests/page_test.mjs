// SPDX-License-Identifier: MPL-2.0
// The Controls page in a real Chrome, with the firmware itself (app/build/emu/app.wasm) as the FM-1 on a pretend Web MIDI.
//   node tests/page_test.mjs [installer.html] [--shots folder]      CHROME=... says which browser. Without one, it says so and passes.
import { spawn } from 'node:child_process';
import { readFileSync, writeFileSync, existsSync, mkdtempSync, mkdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = f => join(fileURLToPath(new URL('..', import.meta.url)), f), args = process.argv.slice(2), shots = args.includes('--shots') ? args[args.indexOf('--shots') + 1] : '';
const page = resolve(args.find((x, i) => !x.startsWith('--') && args[i - 1] !== '--shots') || here('build/site/Hivegrind FM1 Installer.html')), wasm = here('app/build/emu/app.wasm');
const browser = [process.env.CHROME, '/usr/bin/google-chrome', '/usr/bin/chromium', '/usr/bin/chromium-browser', '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome'].find(x => x && existsSync(x));
if (!browser || typeof WebSocket === 'undefined') { console.log('the Controls page: NOT TESTED, no Chrome here (or Node before 22)'); process.exit(0); }
let ok = 0, bad = 0;
const is = (what, a, b) => { if (JSON.stringify(a) === JSON.stringify(b)) ok++; else { bad++; console.log(`FAIL ${what}: ${JSON.stringify(a)}, not ${JSON.stringify(b)}`); } };
const yes = (what, a) => is(what, !!a, true), wait = ms => new Promise(r => setTimeout(r, ms));

/* ---- Chrome, by its own protocol ---- */
const dir = mkdtempSync(join(tmpdir(), 'gz-page-'));
const chrome = spawn(browser, ['--headless=new', '--no-sandbox', '--disable-gpu', '--remote-debugging-port=0', `--user-data-dir=${dir}`, '--no-first-run', '--disable-component-update', '--disable-background-networking', 'about:blank'], { stdio: 'ignore' });
process.on('exit', () => { chrome.kill(); try { rmSync(dir, { recursive: true, force: true }); } catch (_) {} });
for (let i = 0; i < 100 && !existsSync(join(dir, 'DevToolsActivePort')); i++) await wait(100);
const port = readFileSync(join(dir, 'DevToolsActivePort'), 'utf8').split('\n')[0];
const errors = [];
async function tab() {
  const t = await (await fetch(`http://127.0.0.1:${port}/json/new?about:blank`, { method: 'PUT' })).json(), ws = new WebSocket(t.webSocketDebuggerUrl), waiting = new Map();
  await new Promise(r => { ws.onopen = r; });
  let n = 0;
  ws.onmessage = m => { const d = JSON.parse(m.data); if (d.id) { const w = waiting.get(d.id); waiting.delete(d.id); d.error ? w[1](new Error(d.error.message)) : w[0](d.result); } else if (d.method === 'Runtime.exceptionThrown') errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text); };
  const send = (method, params = {}) => new Promise((a, b) => { waiting.set(++n, [a, b]); ws.send(JSON.stringify({ id: n, method, params })); });
  await send('Runtime.enable'); await send('Page.enable');
  const run = async (f, ...a) => { const r = await send('Runtime.evaluate', { expression: `(${f})(...${JSON.stringify(a)})`, awaitPromise: true, returnByValue: true }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text); return r.result.value; };
  const mouse = (type, x, y, more = {}) => send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' && !more.buttons ? 'none' : 'left', clickCount: 1, ...more });
  const key = async (k, code = k) => { const p = { key: k, code, windowsVirtualKeyCode: { ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Tab: 9, Enter: 13, End: 35, Home: 36 }[k] || 0 }; await send('Input.dispatchKeyEvent', { type: 'keyDown', ...p, ...(k === 'Enter' ? { text: '\r' } : {}) }); await send('Input.dispatchKeyEvent', { type: 'keyUp', ...p }); };
  return { send, run, mouse, key };
}
/* an FM-1 on USB; rename: a newer one, with controls this page has never heard of */
function pretend(w, rename) {
  const bin = Uint8Array.from(atob(w), c => c.charCodeAt(0)), t0 = Date.now(); let mem, ex;
  const st = new Proxy({ clock_time_get: (i, q, o) => { new DataView(mem.buffer).setBigUint64(o, BigInt(Date.now() - t0) * 1000000n, true); return 0; }, fd_write: (f, i, n, o) => { new DataView(mem.buffer).setUint32(o, 0, true); return 0; } }, { get: (t, k) => t[k] || (() => 0) });
  const boot = async () => { const { instance } = await WebAssembly.instantiate(bin, { wasi_snapshot_preview1: st, env: new Proxy({}, { get: () => () => 0 }) }); ex = instance.exports; mem = ex.memory; ex._initialize && ex._initialize(); ex.web_master(2800); ex.web_buttons(0); ex.web_boot(); setInterval(() => { for (let i = 0; i < 7; i++) ex.web_render(128); }, 20); };
  class P extends EventTarget { constructor(n) { super(); this.name = this.id = n; this.state = 'connected'; } open() { return Promise.resolve(this); } }
  const I = new P('Hivegrind FM1'), O = new P('Hivegrind FM1'), acc = new EventTarget(); acc.inputs = new Map([['i', I]]); acc.outputs = new Map([['o', O]]);
  const FM = window.FM = { sets: [], under: 0, most: 0, off: false, O, acc, ex: () => ex };
  const ask = d => { new Uint8Array(mem.buffer, ex.web_sx_in_buf(), d.length).set(d); ex.web_sx_in(d.length); const n = ex.web_sx_out_len(), a = [...new Uint8Array(mem.buffer, ex.web_sx_out_buf(), n)]; ex.web_sx_out_clear(); return a; };
  const say = d => setTimeout(() => { FM.under--; const v = new Event('midimessage'); v.data = new Uint8Array(d); I.dispatchEvent(v); }, 3);
  O.send = m => {
    if (FM.off) throw new Error('gone');
    const d = [...m]; FM.under++; FM.most = Math.max(FM.most, FM.under);
    if (d[2] === 0x53) return say([0xF0, 0x7D, 0x53, 0x52, 1, 1, ...[...'Hivegrind FM1 0.27'].map(c => c.charCodeAt(0)), 0, 0xF7]);
    if (d[4] === 4) FM.sets.push(d.slice(5, -1));
    let a = ask(d);
    if (d[4] === 2) for (const [from, to] of Object.entries(rename)) { const s = String.fromCharCode(...a), i = s.indexOf(from + '\0'); if (i > 0) a.splice(i, from.length, ...[...to].map(c => c.charCodeAt(0))); }
    say(a);
  };
  /* the firmware's own value, asked beside the page */
  FM.value = p => { const a = ask([0xF0, 0x7D, 0x47, 0x5A, 3, p >> 7, p & 127, 0xF7]); return (a[7] << 7 | a[8]) - 8192; };
  navigator.requestMIDIAccess = async () => { if (!ex) await boot(); return acc; };
}
const W = readFileSync(wasm).toString('base64');
async function open(w, h, { connect = true, rename = {}, calm = false } = {}) {
  const t = await tab();
  await t.send('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: 1, mobile: false });
  if (calm) await t.send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-reduced-motion', value: 'reduce' }] });
  await t.send('Page.addScriptToEvaluateOnNewDocument', { source: `(${pretend})(${JSON.stringify(W)},${JSON.stringify(rename)});
    window.$1=(s,r=document)=>r.querySelector(s);window.lab=l=>[...document.querySelectorAll('#gz [aria-label]')].find(n=>n.getAttribute('aria-label')===l&&n.getClientRects().length);
    window.bar=t=>[...document.querySelectorAll('.gz-acts button')].find(b=>b.textContent===t);window.said=()=>$1('#gz-status').textContent;
    window.openPart=(p,tab)=>{p[0]==='d'&&+p[5]?document.querySelectorAll('.gz-tile')[+p[5]-1].click():p==='settings'?$1('.gz-gear').click():$1('[data-part='+p+']').click();if(tab)$1('[data-tab='+tab+']').click()};
    window.pick=(l,v)=>{const s=lab(l);s.value=v;s.dispatchEvent(new Event('change'))};` });
  await t.send('Page.navigate', { url: pathToFileURL(page).href + '#controls' });
  for (let i = 0; i < 50 && !await t.run(() => !!document.querySelector('#gz .gz-tile')).catch(() => 0); i++) await wait(100);
  if (connect) {
    await wait(300);
    await t.run(() => { if (!/^Connected/.test(said())) document.querySelector('.gz-who button').click(); });
    for (let i = 0; i < 100 && !await t.run(() => /^Connected/.test(said())); i++) await wait(100);
    await wait(3500);
  }
  return t;
}
const box = (t, l) => t.run(l => { const n = lab(l); n.scrollIntoView({ block: 'nearest' }); const r = n.getBoundingClientRect(); return [r.x, r.y, r.width, r.height]; }, l);
const drag = async (t, l, from, to, mid) => { const [x, y, w, h] = await box(t, l), Y = y + h / 2; await t.mouse('mousePressed', x + w * from, Y); for (let i = 1; i <= 20; i++) { await t.mouse('mouseMoved', x + w * (from + (to - from) * i / 20), Y, { buttons: 1 }); await wait(8); if (mid && i === 10) await mid(); } await t.mouse('mouseReleased', x + w * to, Y); await wait(350); };
/* what the page shows, and what the FM-1 has */
const both = (t, l) => t.run(l => { const n = lab(l); return [+n.value, FM.value(+n.dataset.p)]; }, l);
const shot = async (t, name) => { if (!shots) return; mkdirSync(shots, { recursive: true }); writeFileSync(join(shots, name + '.png'), Buffer.from((await t.send('Page.captureScreenshot', { format: 'png' })).data, 'base64')); };
const controls = JSON.parse(readFileSync(here('web/control/controls.json'), 'utf8')).controls;
const TABS = [['drone2', 'sound'], ['drone2', 'motion'], ['drone2', 'fade'], ['drone2', 'strikes'], ['drone2', 'osc'], ['tone'], ['effects', 'reverb'], ['effects', 'echo'], ['movement', 'sweep'], ['movement', 'gaps'], ['runner'], ['prog', 'chords'], ['prog', 'timing'], ['chord', 'chord'], ['chord', 'scale'], ['punch', 'hold'], ['punch', 'solo'], ['compare'], ['settings', 'playing'], ['settings', 'midi'], ['settings', 'claude']];

/* ---- on a computer ---- */
let t = await open(1440, 800);
yes('connects', /^Connected/.test(await t.run(() => said())));
is('a new sound: nothing to compare yet', await t.run(() => bar('Compare').disabled), true);
await t.run(() => document.querySelectorAll('.gz-switch').forEach((s, i) => { if (i < 3) s.click(); })); await wait(600);
is('a drone goes on by its own button, and isn’t picked by it', await t.run(() => [lab('Drone 2 sounds').getAttribute('aria-pressed'), lab('Drone 2 sounds').textContent, FM.value(1), $1('.gz-edit h2').textContent]), ['true', 'On', 1, 'Drone 1']);

/* a drag: what's heard is what's shown, few messages, one step for Undo; and a double-click or the arrow brings it back */
const c0 = (await both(t, 'Cutoff'))[0];
await t.run(() => { FM.sets = []; FM.most = 0; });
await drag(t, 'Cutoff', .3, .8);
let [a, b] = await both(t, 'Cutoff'); is('a drag: the page and the FM-1 agree', a, b); yes(`a drag lands where it was let go: ${a}`, Math.abs(a - 101) <= 3);
is('one step for Undo in the whole drag', await t.run(() => FM.sets.filter(s => s[0]).length), 1); yes('it went out as it moved', await t.run(() => FM.sets.length) > 3); is('one message under way at a time', await t.run(() => FM.most), 1);
await t.run(() => bar('Undo').click()); await wait(500); is('Undo takes the whole drag back', await both(t, 'Cutoff'), [c0, c0]);
await t.run(() => bar('Redo').click()); await wait(500); is('Redo', await both(t, 'Cutoff'), [a, a]);
{ const [x, y, w, h] = await box(t, 'Cutoff'); for (const n of [1, 2]) { await t.mouse('mousePressed', x + w * .5, y + h / 2, { clickCount: n }); await t.mouse('mouseReleased', x + w * .5, y + h / 2, { clickCount: n }); } await wait(500); }
is('a double-click brings back the loaded value', await both(t, 'Cutoff'), [c0, c0]);
await t.run(() => bar('Undo').click()); await wait(500); is('and is one step', await both(t, 'Cutoff'), [a, a]);
yes('the arrow says what it goes back to', await t.run(() => !!lab('Reset Cutoff to 66%'))); await t.run(() => lab('Reset Cutoff to 66%').click()); await wait(400); is('the reset arrow', await both(t, 'Cutoff'), [c0, c0]);
is('and is gone once it’s back', await t.run(() => !!lab('Reset Cutoff to 66%')), false);
await t.run(() => lab('Resonance').focus()); const r0 = (await both(t, 'Resonance'))[0]; await t.key('ArrowRight'); await wait(300); is('the arrow keys move by one', await both(t, 'Resonance'), [r0 + 1, r0 + 1]);

/* the FM-1's own knobs: followed; but not against a finger */
await t.run(() => openPart('drone1', 'sound')); const n0 = await both(t, 'Drone 1 Spread');
await t.run(() => { FM.ex().web_enc(3, 5); }); await wait(700); const n1 = await both(t, 'Drone 1 Spread'), m1 = await both(t, 'Drone 1 Morph A-B');
is('a knob turned on the FM-1 shows here', [n1[0], m1[0]], [n1[1], m1[1]]); yes('(one was turned)', await t.run(() => FM.value(48)) !== 100 || n1[0] !== n0[0]);
await drag(t, 'Drone 1 Volume', .2, .6, async () => { await t.run(() => { FM.ex().web_enc(3, -3); }); await wait(350); });
{ const [p, q] = await both(t, 'Drone 1 Volume'); is('a drag isn’t fought', p, q); yes(`and lands: ${p}`, Math.abs(p - 76) <= 3); const m = await both(t, 'Drone 1 Morph A-B'); is('and then the knob shows', m[0], m[1]); }

/* the envelopes */
await t.run(() => openPart('drone1', 'fade')); await t.run(() => lab('Drone 1 fade in time').focus()); await t.key('ArrowRight'); await wait(300);
is('fade: by keyboard, said in seconds', await t.run(() => [lab('Drone 1 fade in time').getAttribute('aria-valuetext'), FM.value(136)]), ['5.0 s', 7]);
{ const g = await box(t, 'Drone 1 fade out time'); await t.mouse('mousePressed', g[0] + 22, g[1] + 22); for (let i = 1; i <= 10; i++) { await t.mouse('mouseMoved', g[0] + 22 + i * 14, g[1] + 22, { buttons: 1 }); await wait(10); } await t.mouse('mouseReleased', g[0] + 162, g[1] + 22); await wait(400); is('fade: dragged, one step', [await t.run(() => FM.value(144)), await t.run(() => +lab('Drone 1 Fade out').value)], Array(2).fill(await t.run(() => FM.value(144)))); yes('further is slower', await t.run(() => FM.value(144)) > 6); }
await t.run(() => bar('Undo').click()); await wait(500); is('and back', await t.run(() => FM.value(144)), 6);

/* strikes, and Compare: there and back exactly, though raising a strike turns its drone on */
await t.run(() => openPart('drone6', 'strikes')); await t.run(() => lab('Drone 6 hit on step 3').click()); await wait(500);
is('the first step makes it a struck one, and on', await t.run(() => [FM.value(157), FM.value(173), FM.value(5)]), [127, 4, 1]);
await t.run(() => pick('Drone 6 Strike steps', 5)); await wait(300);
const all = () => t.run(n => { const l = []; for (let p = 0; p < n; p++) l.push(FM.value(p)); return l; }, controls.reduce((n, c) => n + c.a * c.b, 0));
const mine = await all(); await t.run(() => bar('Compare').click()); await wait(900);
const orig = await all(); is('Compare: the original', [orig[157], orig[173], orig[432]], [0, 0, c0]); is('with the same drones on', orig.slice(0, 8), mine.slice(0, 8));
is('nothing can be changed by mistake meanwhile', await t.run(() => [lab('Cutoff').disabled, bar('Save…').disabled, bar('Original').getAttribute('aria-pressed')]), [true, true, 'true']); yes('and it says so', /original/.test(await t.run(() => said())));
await t.run(() => bar('Original').click()); await wait(900); is('and every change is back, exactly', await all(), mine); is('to go on with', await t.run(() => lab('Cutoff').disabled), false);

/* all eight together */
await t.run(() => { openPart('drone3', 'sound'); $1('.gz-together input').click(); }); const v0 = (await all()).slice(56, 64); await t.run(() => lab('Drone 3 Volume').focus()); await t.key('ArrowLeft'); await wait(400);
is('all eight together keep their differences', (await all()).slice(56, 64), v0.map(v => v - 1)); await t.run(() => $1('.gz-together input').click());
/* a scene, a save */
await t.run(() => pick('Sound', 3)); await wait(900); is('a scene: nothing changed yet', await t.run(() => [bar('Compare').disabled, $1('.gz-chip').textContent]), [true, 'Connected']);
await t.run(() => { lab('Buzz fold').value = 90; lab('Buzz fold').oninput(); lab('Buzz fold').onchange(); bar('Save…').click(); }); await wait(300); await t.run(() => { const d = $1('#gz dialog'); d.querySelector('input').value = 'Test one'; d.querySelector('[value=yes]').click(); }); await wait(2600);
is('saved: that’s the sound to go back to now', await t.run(() => [/Saved as scene 4, TEST ONE/.test(said()), bar('Compare').disabled, [...document.querySelectorAll('.gz-back')].filter(b => !b.hidden).length]), [true, true, 0]);

/* every control can be reached, in both views; what does nothing yet says how to bring it back */
const visible = () => t.run(() => [...document.querySelectorAll('#gz [data-key]')].filter(n => n.getClientRects().length).map(n => n.dataset.key));
await t.run(() => openPart('effects', 'reverb')); await t.run(() => { const r = [...document.querySelectorAll('.gz-edit [data-key="reverb.shimmer"]')][0]; r.value = 0; r.oninput(); r.onchange(); }); await wait(200);
is('shimmer at 0 hides its notes and says why', [(await visible()).includes('reverb.shimmer_notes'), await t.run(() => [...document.querySelectorAll('.gz-hint')].filter(h => h.getClientRects().length).map(h => h.textContent))], [false, ['Turn up Shimmer to choose its notes.']]);
{ const f = await open(1440, 800), over = []; for (const [p, tb] of TABS) { await f.run((p, tb) => openPart(p, tb), p, tb); await wait(40); if (await f.run(() => document.documentElement.scrollHeight) > 800) over.push(`${p} ${tb || ''}`); } is('every part of a new sound fits 1440 x 800', over, []); await t.send('Page.bringToFront'); await wait(300); }     /* (in the background the page rests) */
const up = ['reverb.mix', 'reverb.shimmer', 'fx.echo', 'gaps.depth', 'motion.to_pan', 'sweep.to_cutoff', 'strike.amount', 'runner.cutoff'], found = new Set(); let tall = 0;
for (const [p, tb] of TABS) {
  await t.run((p, tb) => openPart(p, tb), p, tb); await t.run(up => { for (const r of document.querySelectorAll('.gz-edit input[type=range]')) if (up.includes(r.dataset.key)) { r.value = 60; r.oninput(); r.onchange(); } for (const [k, v] of [['prog.chords', 8], ['scale.kind', 2]]) { const s = $1(`.gz-edit select[data-key="${k}"]`); if (s) { s.value = v; s.onchange(); } } }, up); await wait(200);
  for (const k of await visible()) found.add(k);
  if (p === 'runner') for (let i = 0; i < 4; i++) { await t.run(i => document.querySelectorAll('.gz-row button')[i].click(), i); for (const k of await visible()) found.add(k); }
  const s = await t.run(() => [document.documentElement.scrollHeight, document.documentElement.scrollWidth]); if (s[0] > 800 || s[1] > 1440) { tall++; console.log(`  ${p} ${tb || ''} is ${s}`); }
  const small = await t.run(() => [...document.querySelectorAll('#gz button, #gz select, #gz input, #gz [role=slider]')].filter(n => { const r = (n.closest('label') || n).getBoundingClientRect(); return r.width && (r.width < 43.5 || r.height < 43.5) && !n.closest('dialog'); }).map(n => n.outerHTML.slice(0, 90))); is(`${p} ${tb || ''}: targets of 44 px`, small, []);
  const nameless = await t.run(() => [...document.querySelectorAll('#gz button, #gz select, #gz input, #gz [role=slider]')].filter(n => n.getClientRects().length && !(n.getAttribute('aria-label') || n.textContent.trim() || n.closest('label'))).length); is(`${p} ${tb || ''}: each has a name`, nameless, 0);
  await shot(t, `1440-${p}${tb ? '-' + tb : ''}`);
}
is('every part fits 1440 x 800 with nothing to scroll', tall, 0);
is('every control is on the main view', controls.filter(c => !found.has(c.key)).map(c => c.key), []);
/* by keyboard alone: from a drone's tile, and the tabs by arrows */
await t.run(() => { openPart('drone1'); document.querySelectorAll('.gz-tile')[4].focus(); }); await t.key('Enter'); await wait(100); is('a drone picked by keyboard', await t.run(() => [$1('.gz-edit h2').textContent, document.querySelectorAll('.gz-tile')[4].getAttribute('aria-pressed')]), ['Drone 5', 'true']);
await t.run(() => { openPart('drone5', 'sound'); $1('[data-tab=sound]').focus(); }); await t.key('ArrowRight'); is('tabs by the arrow keys', await t.run(() => document.activeElement.dataset.tab + ' ' + document.activeElement.getAttribute('aria-selected')), 'motion true');
await t.run(() => bar('All controls').click()); await wait(300); { const k = new Set(await visible()); is('every control is under All controls', controls.filter(c => !k.has(c.key)).map(c => c.key), []); } await shot(t, '1440-all');
is('and works there', await t.run(async () => { const n = lab('Drone 7 Volume'); n.value = 33; n.oninput(); n.onchange(); await new Promise(r => setTimeout(r, 400)); return FM.value(62); }), 33);
/* unplugged, and plugged back in */
await t.run(() => { bar('All controls').click(); FM.off = true; FM.O.state = 'disconnected'; FM.acc.dispatchEvent(new Event('statechange')); }); await wait(300); is('unplugged: said, and locked', [/gone/.test(await t.run(() => said())), await t.run(() => lab('Cutoff').disabled)], [true, true]);
await t.run(() => { FM.off = false; FM.O.state = 'connected'; FM.acc.dispatchEvent(new Event('statechange')); }); for (let i = 0; i < 120 && !await t.run(() => /^Connected/.test(said())); i++) await wait(100); yes('plugged back in, it connects itself', /^Connected/.test(await t.run(() => said())));

/* ---- on a phone ---- */
t = await open(390, 750, { calm: true });
{ const m = await t.run(() => ({ over: document.documentElement.scrollWidth - document.documentElement.clientWidth, at: $1('.gz-edit').getBoundingClientRect().top, main: $1('.gz-main').getBoundingClientRect().bottom, map: $1('.gz-map').getBoundingClientRect().bottom })); is('390 wide: no sideways scrolling', m.over, 0); yes(`main controls, picture and the start of the editor on the first screen: ${JSON.stringify(m)}`, m.main < m.map && m.map < m.at + 1 && m.at < 700); }
await shot(t, '390-first');
for (const [p, tb] of TABS) { await t.run((p, tb) => openPart(p, tb), p, tb); await wait(60); is(`390: ${p} ${tb || ''} isn’t too wide`, await t.run(() => document.documentElement.scrollWidth - document.documentElement.clientWidth), 0); const small = await t.run(() => [...document.querySelectorAll('#gz button, #gz select, #gz input, #gz [role=slider]')].filter(n => { const r = (n.closest('label') || n).getBoundingClientRect(); return r.width && (r.width < 43.5 || r.height < 43.5) && !n.closest('dialog'); }).map(n => n.outerHTML.slice(0, 90))); is(`390: ${p} ${tb || ''}: targets of 44 px`, small, []); }
await t.run(() => { scrollTo(0, 0); openPart('drone4', 'sound'); }); await wait(200); yes('picking a part brings its editor up', await t.run(() => $1('.gz-edit').getBoundingClientRect().top) < 160); await shot(t, '390-editor');

/* ---- print against what's behind it, light and dark: 4.5 to 1 or more ---- */
t = await open(1440, 800);
await t.run(() => document.querySelectorAll('.gz-switch').forEach(s => s.click())); await wait(300);
for (const theme of ['light', 'dark']) {
  await t.run(x => { document.documentElement.dataset.theme = x; }, theme); let worst = [99, ''];
  for (const [p, tb] of TABS) {
    await t.run((p, tb) => openPart(p, tb), p, tb);
    const w = await t.run(() => {
      const cv = document.createElement('canvas').getContext('2d', { willReadFrequently: true }), P = c => { cv.clearRect(0, 0, 1, 1); cv.fillStyle = c; cv.fillRect(0, 0, 1, 1); return [...cv.getImageData(0, 0, 1, 1).data]; };
      const L = c => { const f = v => (v /= 255) <= .03928 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4; return .2126 * f(c[0]) + .7152 * f(c[1]) + .0722 * f(c[2]); }; let worst = [99, ''];
      for (const n of document.querySelectorAll('#gz *')) {
        if (![...n.childNodes].some(c => c.nodeType === 3 && c.textContent.trim()) || !n.getClientRects().length || n.closest('.gz-sr,option,dialog')) continue;
        const over = []; for (let q = n; q; q = q.parentElement) { const c = P(getComputedStyle(q).backgroundColor); if (c[3]) over.push(c); if (c[3] > 250) break; }
        let bg = over.pop() || [255, 255, 255]; for (const c of over.reverse()) bg = bg.map((v, i) => i > 2 ? 255 : v + (c[i] - v) * c[3] / 255);
        const a = L(P(getComputedStyle(n).color)), z = L(bg), r = (Math.max(a, z) + .05) / (Math.min(a, z) + .05); if (r < worst[0]) worst = [+r.toFixed(2), n.className + ' ' + n.textContent.slice(0, 30)];
      }
      return worst;
    });
    if (w[0] < worst[0]) worst = w;
  }
  yes(`${theme}: print stands out: ${worst}`, worst[0] >= 4.5);
  await t.run(() => openPart('drone2', 'strikes')); await wait(200); await shot(t, `1440-${theme}`);
}

/* ---- without an FM-1 ---- */
t = await open(1440, 800, { connect: false });
is('not connected: read only, but every part opens', await t.run(() => { openPart('effects', 'echo'); return [lab('Cutoff').disabled, $1('.gz-edit h2').textContent, /Not connected/.test(said()), bar('Compare').disabled]; }), [true, 'Effects', true, true]);
/* ---- a newer FM-1, with controls this page doesn't know ---- */
t = await open(1440, 800, { rename: { 'fx.grain': 'fx.zebra', 'drone.width': 'drone.wibbl' } });
await t.run(() => bar('All controls').click()); await wait(300);
is('what it doesn’t know still shows, and works', await t.run(async () => { const n = $1('[data-key="fx.zebra"]'); n.value = 9; n.oninput(); n.onchange(); await new Promise(r => setTimeout(r, 400)); return [FM.value(+n.dataset.p), document.querySelectorAll('[data-key="drone.wibbl"]').length, [...document.querySelectorAll('#gz h2')].some(h => h.textContent === 'Other controls')]; }), [9, 8, true]);
is('no errors on the page', errors, []);
console.log(`the Controls page in Chrome: ${ok} checks passed, ${bad} failed`);
process.exit(bad ? 1 : 0);
