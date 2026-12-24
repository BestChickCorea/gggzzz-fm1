// SPDX-License-Identifier: MPL-2.0
// The emulator page in a real Chrome: the synth and the Controls page under it, each following the other.
//   node tests/emulator_test.mjs [emulator.html] [--shots folder]
import { writeFileSync, mkdirSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { browser, errors, start, wait } from './chrome.mjs';

const args = process.argv.slice(2), shots = args.includes('--shots') ? args[args.indexOf('--shots') + 1] : '';
const page = resolve(args.find((x, i) => !x.startsWith('--') && args[i - 1] !== '--shots') || join(fileURLToPath(new URL('..', import.meta.url)), 'build/site/Hivegrind FM1 Emulator.html'));
if (!browser) { console.log('the emulator page: NOT TESTED, no Chrome here (or Node before 22)'); process.exit(0); }
let ok = 0, bad = 0;
const is = (what, a, b) => { if (JSON.stringify(a) === JSON.stringify(b)) ok++; else { bad++; console.log(`FAIL ${what}: ${JSON.stringify(a)}, not ${JSON.stringify(b)}`); } };
const yes = (what, a) => is(what, !!a, true), tab = await start();
const shot = async (t, name) => { if (!shots) return; mkdirSync(shots, { recursive: true }); writeFileSync(join(shots, name + '.png'), Buffer.from((await t.send('Page.captureScreenshot', { format: 'png' })).data, 'base64')); };
async function open(w, h) {
  const t = await tab();
  await t.send('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: 1, mobile: false });
  await t.send('Page.addScriptToEvaluateOnNewDocument', { source: `window.$1=(s,r=document)=>r.querySelector(s);window.lab=(l,r='#gz')=>[...document.querySelectorAll(r+' [aria-label]')].find(n=>n.getAttribute('aria-label')===l&&n.getClientRects().length);window.said=()=>$1('#gz-status').textContent;window.V=l=>+lab(l).value;` });
  await t.send('Page.navigate', { url: pathToFileURL(page).href });
  for (let i = 0; i < 50 && !await t.run(() => !!$1('#gz .gz-tile')).catch(() => 0); i++) await wait(100);
  return t;
}
const at = (t, f, ...a) => t.run(`(...a) => { const n = (${f})(...a); n.scrollIntoView({ block: 'center' }); const r = n.getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2, r.width]; }`, ...a);
const click = async (t, f, ...a) => { const [x, y] = await at(t, f, ...a); await t.mouse('mousePressed', x, y); await wait(60); await t.mouse('mouseReleased', x, y); };
const until = async (t, f) => { for (let i = 0; i < 120; i++) { if (await t.run(f)) return true; await wait(100); } return false; };
const drones = t => t.run(() => [...document.querySelectorAll('.gz-switch')].map(b => +(b.getAttribute('aria-pressed') === 'true')).join(''));

let t = await open(1440, 800);
is('off: the controls are there to read, and say how to start', await t.run(() => [lab('Cutoff').disabled, /off/.test(said()), $1('.gz-who button').textContent]), [true, true, 'Turn the synth on']);
is('nothing of the installer’s in it', await t.run(() => [!!$1('.tabs'), document.querySelectorAll('h1').length]), [false, 1]);
await click(t, () => $1('.off'));                              /* the synth's own screen */
yes('turned on by its screen, the controls come on by themselves', await until(t, () => /^The synth is on/.test(said()))); await wait(3500);

/* from the controls to the synth */
const key = i => t.run(i => document.querySelectorAll('#dev .key.w')[i].classList.contains('lit'), i);
await click(t, () => lab('Drone 2 sounds')); await wait(900); yes('a drone turned on in the controls lights its key', await key(1));
await t.run(() => { const s = lab('Sound'); s.value = 3; s.dispatchEvent(new Event('change')); }); await wait(800); yes('a scene picked in the controls: the synth says its name', /GAMELAN/i.test(await t.run(() => $1('#saidText').textContent + lab('Sound').selectedOptions[0].text)));
/* from the synth to the controls */
const before = await drones(t); await click(t, () => document.querySelectorAll('#dev .key.w')[7]); await wait(900);
is('a drone’s key on the synth shows in the controls', (await drones(t))[7], before[7] === '1' ? '0' : '1');
await click(t, () => document.querySelectorAll('.gz-tile')[0]); await wait(200);
await t.run(() => { document.querySelectorAll('.gz-switch').forEach(b => { if (b.getAttribute('aria-pressed') === 'true') b.click(); }); }); await wait(500);
const roots = () => t.run(() => [...document.querySelectorAll('.gz-note')].map(n => n.textContent).join());
const r0 = await roots();
{ const [x, y] = await at(t, () => lab('KNOB 1 encoder: arrow keys turn it', '#dev')); await t.mouse('mousePressed', x, y); for (let i = 1; i <= 8; i++) { await t.mouse('mouseMoved', x, y - i * 8, { buttons: 1 }); await wait(20); } await t.mouse('mouseReleased', x, y - 64); } await t.run(() => $1('#gz').scrollIntoView()); await wait(900);     /* (out of sight, the controls rest) */
yes('a knob on the synth moves its control', await roots() !== r0);

/* the computer keyboard: letters play the synth from anywhere, but a control's keys are its own */
await t.run(() => lab('Cutoff').focus()); await wait(50); const c0 = await t.run(() => V('Cutoff')), k0 = await drones(t); await t.key('ArrowRight'); await wait(500);
is('an arrow on a slider moves it, and turns nothing on the synth', [await t.run(() => V('Cutoff')), await t.run(() => $1('.gz-edit h2').textContent)], [c0 + 1, 'Drone 1']);
const press = async (code, k) => { await t.send('Input.dispatchKeyEvent', { type: 'keyDown', key: k, code }); await wait(60); await t.send('Input.dispatchKeyEvent', { type: 'keyUp', key: k, code }); await wait(700); };
await press('KeyD', 'd'); yes('a letter still plays its key', await drones(t) !== k0);
const k1 = await drones(t); await t.run(() => lab('Sound').focus()); await press('KeyD', 'd'); is('but not from a menu', await drones(t), k1);
const save = async () => { await t.run(() => [...document.querySelectorAll('.gz-acts button')].find(b => b.textContent === 'Save…').click()); await wait(200); await t.run(() => $1('#gz dialog input').focus()); }; await save(); await press('KeyD', 'd'); is('nor from the name of a sound', await drones(t), k1);
await t.run(() => { const d = $1('#gz dialog'); d.querySelector('select').value = 7; d.querySelector('input').value = 'From here'; d.querySelector('[value=yes]').click(); }); await wait(2600); yes('saved', /Saved as scene 8, FROM HERE/.test(await t.run(() => said())));
await click(t, () => document.querySelectorAll('.gz-switch')[5]); await wait(200); await t.run(() => document.querySelectorAll('.gz-switch')[5].focus()); const p0 = await t.run(() => $1('#saidText').textContent); await t.key(' ', 'Space'); await wait(500); is('Space on a button is the button’s, not PLAY', await t.run(() => $1('#saidText').textContent.includes('PERFORM')), false);
await click(t, () => lab('Cutoff')); await wait(500); await t.run(() => [...document.querySelectorAll('.gz-acts button')].find(b => b.textContent === 'Compare').click()); await wait(1200); yes('Compare', /original/.test(await t.run(() => said()))); await t.run(() => [...document.querySelectorAll('.gz-acts button')].find(b => b.textContent === 'Original').click()); await wait(1000); yes('and back', /your changes/.test(await t.run(() => said())));
is('no sideways scrolling', await t.run(() => document.documentElement.scrollWidth - document.documentElement.clientWidth), 0);
{ const h = await t.run(() => Math.round($1('#gz').getBoundingClientRect().height)); yes(`the controls fit a screen: ${h}`, h <= 800); }
await t.run(() => scrollTo(0, 0)); await wait(200); await shot(t, 'emu-top'); await t.run(() => $1('#gz').scrollIntoView()); await wait(300); await shot(t, 'emu-controls');
await t.run(() => [...document.querySelectorAll('#gz button')].find(b => b.textContent === '↑ Synth').click()); await wait(1200); yes('↑ Synth goes back up to it', await t.run(() => { const r = $1('#dev').getBoundingClientRect(); return r.top > -20 && r.top < 400; }));
/* what was saved is there the next time, and the controls' own button starts it too */
await t.send('Page.reload'); await wait(1500); await click(t, () => $1('.gz-who button')); yes('turned on from the controls', await until(t, () => /^The synth is on/.test(said())));
yes('what was saved is still there', await t.run(() => [...lab('Sound').options].some(o => /FROM HERE/.test(o.text))));
/* a phone */
t = await open(390, 750); is('390 wide: no sideways scrolling', await t.run(() => document.documentElement.scrollWidth - document.documentElement.clientWidth), 0); await click(t, () => $1('.off')); await until(t, () => /^The synth is on/.test(said())); await t.run(() => $1('#gz').scrollIntoView()); await wait(300); await shot(t, 'emu-390');
is('no errors on the page', errors, []);
console.log(`the emulator page in Chrome: ${ok} checks passed, ${bad} failed`);
process.exit(bad ? 1 : 0);
