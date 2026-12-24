// SPDX-License-Identifier: MPL-2.0
// The README's pictures, docs/readme/: the real pages in Chrome, and the synth playing. Run ./build.sh first, and this
// again when the pages change how they look:      node tools/readme_pictures.mjs
import { writeFileSync, readFileSync, mkdirSync } from 'node:fs';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { join } from 'node:path';
import { browser, wait, errors, start } from '../tests/chrome.mjs';
if (!browser) { console.error('This needs Chrome. CHROME=... says which.'); process.exit(1); }
const root = fileURLToPath(new URL('..', import.meta.url)), out = join(root, 'docs/readme'), tab = await start();
mkdirSync(out, { recursive: true });
async function open(url, w, h, scale) {
  const t = await tab();
  await t.send('Emulation.setDeviceMetricsOverride', { width: w, height: h, deviceScaleFactor: scale, mobile: false });
  await t.send('Emulation.setEmulatedMedia', { features: [{ name: 'prefers-color-scheme', value: 'light' }, { name: 'prefers-reduced-motion', value: 'reduce' }] });
  await t.send('Emulation.setScrollbarsHidden', { hidden: true });
  await t.send('Page.navigate', { url }); await wait(1500);
  return t;
}
const shot = async (t, clip, format = 'png') => Buffer.from((await t.send('Page.captureScreenshot', { format, ...(format === 'jpeg' ? { quality: 88 } : {}), ...(clip ? { clip: { ...clip, scale: 1 } } : {}) })).data, 'base64');
const box = (t, s) => t.run(s => { const r = document.querySelector(s).getBoundingClientRect(); return { x: r.x + scrollX, y: r.y + scrollY, width: r.width, height: r.height }; }, s);
const file = f => pathToFileURL(join(root, 'build/site', f)).href, data = (b, type) => `data:image/${type};base64,${b.toString('base64')}`;
const save = (name, b) => { writeFileSync(join(out, name), b); console.log(`docs/readme/${name}: ${Math.round(b.length / 1024)} KB`); };

/* the emulator, with a scene playing */
let t = await open(file('Hivegrind FM1 Emulator.html'), 1100, 1400, 2);
{ const b = await box(t, '.off'), x = b.x + b.width / 2, y = b.y + b.height / 2; await t.mouse('mousePressed', x, y); await wait(60); await t.mouse('mouseReleased', x, y); } await wait(6000);     /* sound needs a real click */
const scene = async n => { await t.run(n => { const s = [...document.querySelectorAll('#gz select')].find(x => x.getAttribute('aria-label') === 'Sound'); s.value = n; s.dispatchEvent(new Event('change')); }, n); await wait(900); };
await scene(0);
await t.run(() => { document.querySelectorAll('.gz-switch').forEach(b => { if (b.getAttribute('aria-pressed') !== 'true') b.click(); }); }); await wait(4500);
await t.run(() => { document.activeElement.blur(); scrollTo(0, 0); }); await wait(300);
const synth = await shot(t, await box(t, '#dev'));
save('emulator.jpg', await shot(t, { x: 0, y: 0, width: 1100, height: 760 }, 'jpeg'));
/* the controls, under it */
await t.send('Emulation.setDeviceMetricsOverride', { width: 1440, height: 800, deviceScaleFactor: 1.5, mobile: false }); await wait(500);
await t.run(() => document.querySelector('#gz').scrollIntoView()); await wait(700);
save('controls.jpg', await shot(t, await box(t, '#gz'), 'jpeg'));

/* the installer and the guide, as they open */
for (const [f, name, w, h] of [['Hivegrind FM1 Installer.html', 'installer.jpg', 720, 498], ['Hivegrind FM1 Guide.html', 'guide.jpg', 940, 650]]) { const p = await open(file(f), w, h, 2); save(name, await shot(p, null, 'jpeg')); }

/* the pictures made for the README: the banner, the buttons, the screens */
const hive = readFileSync(join(root, 'web/hive.css'), 'utf8');
const draw = async (name, w, h, css, html, clear) => {
  const p = await open('about:blank', w, h, 2);
  if (clear) await p.send('Emulation.setDefaultBackgroundColorOverride', { color: { r: 0, g: 0, b: 0, a: 0 } });
  await p.run((c, b) => { document.head.innerHTML = `<style>${c}</style>`; document.body.innerHTML = b; return Promise.all([...document.images].map(i => i.decode())); }, `${hive}\nbody::before{display:none!important}*{box-sizing:border-box}body{margin:0;width:${w}px;height:${h}px;overflow:hidden;font-family:system-ui,"Segoe UI",sans-serif}${css}`, html);
  await wait(300); save(name, await shot(p));
};
const stripes = 'repeating-linear-gradient(135deg,#ffd414 0 18px,#17150a 18px 36px)';
await draw('banner.png', 1200, 560, `body{background:#ffd414;color:#17150a;position:relative}.s{position:absolute;left:0;right:0;height:16px;background:${stripes}}h1{position:absolute;left:52px;top:78px;margin:0;font-size:100px;line-height:.9;font-weight:800;letter-spacing:-.045em}p{position:absolute;left:56px;top:300px;margin:0;width:360px;font-size:25px;line-height:1.35;font-weight:600}img{position:absolute;left:560px;top:64px;width:760px;border-radius:23px;transform:rotate(-3deg);filter:drop-shadow(0 18px 26px #0006)}`,
  `<h1>Hivegrind<br>FM1</h1><p>48 oscillators.<br>8 drones that hold themselves.<br>One little FM-1.</p><img src="${data(synth, 'png')}"><div class="s" style="top:0"></div><div class="s" style="bottom:0"></div>`);
for (const [name, words, dark] of [['play', '▶  Play it now', 1], ['install', 'Install it', 0], ['guide-button', 'Read the guide', 0]])
  await draw(name + '.png', 250, 60, `body{background:none}b{display:grid;place-items:center;white-space:pre;width:250px;height:60px;border-radius:12px;font-size:22px;border:3px solid #17150a;${dark ? 'background:#17150a;color:#ffd414;border-color:#ffd414' : 'background:#ffd414;color:#17150a'}}`, `<b>${words}</b>`, true);
const screens = [['home', 'Play eight drones'], ['chord', 'Spread a chord'], ['morph', 'Morph scenes'], ['motion', 'Set it moving'], ['runner', 'Step the filter'], ['strike', 'Strike a rhythm']];
await draw('screens.png', 1200, 232, `body{background:#17150a;display:grid;grid-template-columns:repeat(6,1fr);gap:16px;padding:20px 20px 0;color:#ffd414;text-align:center;font-weight:700;font-size:18px}img{width:100%;display:block;border-radius:8px;margin-bottom:10px;background:#000}`,
  screens.map(([f, w]) => `<div><img src="${data(readFileSync(join(root, `docs/img/screen-${f}.png`)), 'png')}">${w}</div>`).join(''));
if (errors.length) { console.error(errors.join('\n')); process.exit(1); }
process.exit(0);
