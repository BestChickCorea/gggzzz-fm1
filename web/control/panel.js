// SPDX-License-Identifier: MPL-2.0
// Hivegrind FM1 played from one screen, live over USB: the installer page's Controls tab. A few main controls, a picture of
// the sound that is also the menu, and one editor for what is picked there; and every control at once in a second view.
// The controls are the FM-1's own (gz.js asks it); without one, what the page shows is controls.json. What they are called
// and mean is words.js. The emulator page has it too, under its own FM-1. Nothing here saves but Save.
import { Gz, text, FORMAT, PUNCHES, NOTES, noteName } from './gz.js';
import { WORDS, CHOICES, PUNCH_WORDS, MAIN, PARTS, NEEDS, placed, inScene, tabsOf, nameOf, wordsOf, choiceName } from './words.js';
import { askAll } from '../../base/web/fm1ports.js';

const SNAP = /*SNAP*/null;                                     // controls.json: { controls, values, scenes }
const $ = (tag, props = {}, ...kids) => { const e = document.createElement(tag); for (const [k, v] of Object.entries(props)) k in e && k !== 'list' ? (e[k] = v) : e.setAttribute(k, v); e.append(...kids); return e; };
const root = document.getElementById('gz');
/* in the emulator (web/emulator.html) the synth is on the page itself: { power(), link() } */
const emu = window.HIVEGRIND || null;
const calm = matchMedia('(prefers-reduced-motion: reduce)');

let gz = null, link = null, access = null, live = false, spec, values, scenes, state = null, busy = false, seen = '', dragging = null;
let cells = new Map();                                         // place in the dump -> what shows it: [{ whose, f }]
let whose = '';                                                // (which part of the page is being made: made again, its old ones go)
const waiting = new Map();                                     // place -> { c, a, b, value }: the newest, until sent
let stepNext = true;                                           // the next message begins a change of its own, for Undo
const by = k => spec.find(c => c.key === k), at = (c, a = 0, b = 0) => c.at + a * c.b + b;
const get = (k, a = 0, b = 0) => { const c = by(k); return c ? values[at(c, a, b)] : 0; };

/* what is picked */
let view = 'main', part = 'drone', drone = 0, osc = 0, lane = 0, one = 'drone.volume', together = false;
const tabAt = {};                                              // part -> its tab

/* ---- sending: one message under way at a time, each control's newest value in the next ---- */
function put(c, a, b, value) {
  value = Math.min(c.hi, Math.max(c.lo, value));
  values[at(c, a, b)] = value;
  paint(at(c, a, b));
  if (live) { waiting.set(at(c, a, b), { c, a, b, value }); pump(); }
}
async function pump() {
  if (busy || !live) return;
  busy = true;
  try {
    while (waiting.size) {
      const list = [...waiting.values()], step = stepNext;
      waiting.clear(); stepNext = false;
      const got = await gz.set(list, step);
      list.forEach((s, i) => { const p = at(s.c, s.a, s.b); if (!waiting.has(p)) { values[p] = got[i]; if (dragging !== p) paint(p); } });
    }
  } catch (e) { lost(e); }
  busy = false;
}
/* a change begins: a drag, a key, a press. All of it, however many messages, is one step for Undo */
let lastDown = { p: null, when: 0 };
function begin(p) { if (dragging !== p || p === null) stepNext = true; dragging = p; }
function ended() { dragging = null; needs(); }
const once = f => { begin(null); f(); ended(); };
const paint = p => { for (const s of cells.get(p) || []) s.f(values[p]); };
const show = (p, f) => { if (!cells.has(p)) cells.set(p, []); cells.get(p).push({ whose, f }); f(values[p]); };
function making(who, f) {
  for (const [p, l] of cells) cells.set(p, l.filter(s => s.whose !== who));
  watchers = watchers.filter(w => w.whose !== who);
  const was = whose; whose = who; try { f(); } finally { whose = was; }
}
/* what shows or hides with other controls: looked at when a change is over, so nothing moves under a finger */
let watchers = [];
const watch = f => { watchers.push({ whose, f }); f(); };
const needs = () => { if (dragging === null) for (const w of watchers) w.f(); resets(); };

/* ---- the sound last loaded or saved: what a reset goes back to, and Compare plays ---- */
const bases = new Map();                                       // scene -> its values when it was loaded or saved here
let base = null, atFirst = null, held = null;                  // (atFirst: for the synth's own settings, which are in no scene)
const baseOf = (c, p) => { const v = inScene(c) ? base : atFirst; return v ? v[p] : null; };
function changedKeys() { return base ? spec.filter(c => inScene(c) && c.key !== 'drone.on').some(c => { for (let i = 0; i < c.a * c.b; i++) if (values[c.at + i] !== base[c.at + i]) return true; return false; }) : false; }
function reset(c, a, b) {
  const go = (x, y) => { const v = baseOf(c, at(c, x, y)); if (v !== null) put(c, x, y, v); };
  if (together && c.scope === 1) { for (let d = 0; d < 8; d++) if (!c.pairs || d & 1) go(d, 0); } else go(a, b);
}
/* the controls that aren't as they were, but which drones are on: that's playing, and an original nobody hears is no use */
function differs(from, to) {
  const l = [];
  for (const c of spec) if (inScene(c) && c.key !== 'drone.on') for (let a = 0; a < c.a; a++) for (let b = 0; b < c.b; b++) { const p = at(c, a, b); if (from[p] !== to[p]) l.push({ c, a, b, value: to[p] }); }
  return l;
}
/* put a whole sound there, and see that it is: raising a strike from 0 also starts its drone, so what's left is set again */
async function become(want) {
  while (busy) await new Promise(r => setTimeout(r, 5));
  busy = true;
  try {
    const on = by('drone.on'), was = [...Array(8)].map((_, d) => values[at(on, d)]);
    for (let n = 0; n < 4; n++) {
      await gz.read();
      const l = differs(gz.values, want);
      for (let d = 0; d < 8; d++) if (gz.values[at(on, d)] !== was[d]) l.push({ c: on, a: d, b: 0, value: was[d] });
      if (!l.length) return true;
      await gz.set(l, false);
    }
    return false;
  } finally { busy = false; }
}
async function compare() {
  if (!live || !base || turning) return;
  turning = true;
  try {
    if (!held) {
      held = { edits: Int16Array.from(values), base, scene: state.scene };
      const ok = await become(base);
      if (!ok) { await become(held.edits); held = null; say('Compare couldn’t put the original back exactly, so nothing was changed.', true); }
      else say('You’re hearing the original. Press Compare again for your changes. They’re kept.');
    } else {
      const ok = await become(held.edits); held = null;
      say(ok ? 'You’re hearing your changes.' : 'Your changes are back, but the FM-1 changed some of them. Listen before you save.', !ok);
    }
    values = Int16Array.from(gz.values); repaint(); seen = '';
  } catch (e) { lost(e); }
  turning = false; stepNext = true; bar(); lock(); needs();
}
let turning = false;
const repaint = () => { for (const p of cells.keys()) paint(p); };

/* ---- the kinds of control ---- */
/* a drone's control moved with all eight together: numbers by the same amount, choices to the same one */
function change(c, a, b, value) {
  if (!(together && c.scope === 1)) return put(c, a, b, value);
  const by_ = value - values[at(c, a, b)];
  for (let d = 0; d < 8; d++) if (!c.pairs || d & 1) put(c, d, b, c.choices || c.format === FORMAT.HITS ? value : values[at(c, d, b)] + by_);
}
const read = (c, v) => c.choices ? choiceName(text(c, v)) : unit(text(c, v));
const unit = t => t.replace(/ HZ$/, ' Hz').replace(/ MS$/, ' ms').replace(/ S$/, ' s').replace(/ ST$/, ' st').replace(/ CT$/, ' ct').replace('CENTRE', 'Center');
const holder = (c, a, b) => (c.scope === 1 || c.scope === 2 ? `Drone ${a + 1} ` : '') + (c.scope === 2 ? `oscillator ${b + 1} ` : c.scope === 3 ? `Step ${b + 1} ` : c.scope === 4 ? `Chord ${b + 1} ` : '');
/* the names two controls share are told apart where they're read out */
const GROUP = { reverb: 'Reverb', sweep: 'Sweep', gaps: 'Gaps', runner: 'Runner', prog: 'Progression', chord: 'Chord', solo: 'Solo', scale: 'Scale', motion: 'Motion', strike: 'Strike' };
const spoken = (c, a, b) => { const g = GROUP[c.key.split('.')[0]], n = nameOf(c); return holder(c, a, b) + (g && !n.toLowerCase().startsWith(g.toLowerCase()) ? `${g} ${n.toLowerCase()}` : n); };

function slider(c, a, b, label, color) {
  const p = at(c, a, b), r = $('input', { type: 'range', min: c.lo, max: c.hi, step: 1 }), notes = c.format === FORMAT.NOTE;
  r.setAttribute('aria-label', label); r.dataset.key = c.key; r.dataset.p = p;
  if (color !== undefined) r.style.setProperty('--k', `var(--c${color})`);
  if (notes) r.step = 100;
  r.addEventListener('pointerdown', () => {                    /* (the second click of a double-click is no change of its own) */
    const now = performance.now(), again = lastDown.p === p && now - lastDown.when < 500;
    lastDown = { p, when: now };
    begin(p); if (again) stepNext = false;
  });
  r.oninput = () => { const v = +r.value; begin(p); change(c, a, b, notes ? Math.round(v / 100) * 100 : v); };
  r.onchange = ended; r.onblur = () => { if (dragging === p) ended(); };
  r.onpointerup = r.onpointercancel = () => setTimeout(() => { if (dragging === p) ended(); });      /* (let go where it began, there is no change event) */
  r.ondblclick = () => { if (baseOf(c, p) !== null) { dragging = p; stepNext = false; reset(c, a, b); ended(); } };
  const pc = x => (x - c.lo) / (c.hi - c.lo) * 100;
  show(p, v => {
    const zero = c.lo < 0 && c.hi > 0 && !notes && c.format !== FORMAT.SEMI ? pc(0) : 0;
    if (dragging !== p || document.activeElement !== r) { r.step = notes ? v % 100 ? 1 : 100 : 1; r.value = v; }
    r.style.setProperty('--from', Math.min(zero, pc(v)) + '%'); r.style.setProperty('--to', Math.max(zero, pc(v)) + '%');
    r.setAttribute('aria-valuetext', read(c, v));
  });
  return r;
}
function menu(c, a, b, label) {
  const s = $('select', { className: 'gz-s' }, ...c.choices.map((t, i) => $('option', { value: i + c.lo }, choiceName(t))));
  s.setAttribute('aria-label', label); s.dataset.key = c.key; s.dataset.p = at(c, a, b);
  s.onchange = () => once(() => change(c, a, b, +s.value));
  show(at(c, a, b), v => { s.value = v; });
  return s;
}
function choices(c, a, b, label) {                             /* five or fewer: all in sight */
  const g = $('div', { className: 'gz-seg', role: 'group' });
  g.setAttribute('aria-label', label); g.dataset.key = c.key; g.dataset.p = at(c, a, b);
  const bs = c.choices.map((t, i) => { const x = $('button', { type: 'button' }, choiceName(t)); x.onclick = () => once(() => change(c, a, b, i + c.lo)); return x; });
  g.append(...bs);
  show(at(c, a, b), v => bs.forEach((x, i) => x.setAttribute('aria-pressed', i + c.lo === v)));
  return g;
}
function hits(c, d) {
  const g = $('div', { className: 'gz-steps', role: 'group' }), on = by('drone.on'), am = by('strike.amount'), lp = by('strike.loop');
  g.setAttribute('aria-label', `Drone ${d + 1} hits`); g.dataset.key = c.key; g.dataset.p = at(c, d);
  const bs = [...Array(8)].map((_, i) => {
    const x = $('button', { type: 'button', className: 'gz-step' }, $('b', {}, `${i + 1}`), $('span', {}, ''));
    x.style.setProperty('--k', `var(--c${d})`); x.setAttribute('aria-label', `Drone ${d + 1} hit on step ${i + 1}`);
    x.onclick = () => once(() => {
      const v = values[at(c, d)] ^ 1 << i;
      change(c, d, 0, v);
      if (v >> i & 1 && !values[at(am, d)]) { put(am, d, 0, 127); if (!values[at(on, d)]) put(on, d, 0, 1); }     /* (as on the FM-1: the first makes it a struck one) */
    });
    return x;
  });
  g.append(...bs);
  (ui.hits[d] = ui.hits[d] || []).push(bs);
  show(at(c, d), v => bs.forEach((x, i) => { const y = !!(v >> i & 1); x.setAttribute('aria-pressed', y); x.lastChild.textContent = y ? 'Hit' : '–'; }));
  if (lp) show(at(lp, d), v => bs.forEach((x, i) => x.classList.toggle('gz-out', i >= v)));
  return g;
}
function noteKeys(c) {
  const g = $('div', { className: 'gz-keys', role: 'group' }), bs = NOTES.map((n, i) => {
    const x = $('button', { type: 'button' }, n); x.setAttribute('aria-label', `${n} in the scale`);
    x.onclick = () => { const v = values[c.at] ^ 1 << i; if (v) once(() => { put(c, 0, 0, v); seen = ''; }); };
    return x;
  });
  g.setAttribute('aria-label', 'Notes of the scale'); g.dataset.key = c.key; g.dataset.p = c.at; g.append(...bs);
  show(c.at, v => bs.forEach((x, i) => x.setAttribute('aria-pressed', !!(v >> i & 1))));
  return g;
}
const button = (t, f, cls = 'plain') => { const b = $('button', { type: 'button', className: cls }, t); b.onclick = f; return b; };

/* one control with all there is to say of it: name, value, the control, a way back, what it does */
let resetters = [], ids = 0;
const resets = () => { for (const r of resetters) r.f(); if (ui.compare) bar(); };
function field(key, a = 0, b = 0, how = {}) {
  const c = typeof key === 'string' ? by(key) : key;
  if (!c) return null;
  if (c.scope === 1) b = 0; else if (c.scope !== 2) a = 0;
  const p = at(c, a, b), label = how.label || spoken(c, a, b), color = c.scope === 1 || c.scope === 2 ? a : undefined, id = `gz-w${++ids}`;
  const few = c.choices && c.choices.length <= 5, kind = c.format === FORMAT.HITS ? hits(c, a) : c.format === FORMAT.NOTES ? noteKeys(c) : few ? choices(c, a, b, label) : c.choices ? menu(c, a, b, label) : slider(c, a, b, label, color);
  kind.setAttribute('aria-describedby', id);
  const out = $('output', {}), back = $('button', { type: 'button', className: 'gz-back' }, '↺'), words = $('p', { id, className: 'gz-words' });
  if (how.name) label && kind.setAttribute('aria-label', label);
  back.onclick = () => { once(() => reset(c, a, b)); (kind.matches('input,select') ? kind : kind.querySelector('button')).focus({ preventScroll: true }); };
  const f = $('div', { className: `gz-f${few && c.choices.join('').length > 14 || c.format === FORMAT.HITS || c.format === FORMAT.NOTES ? ' wide' : ''}${how.slim ? ' slim' : ''}` },
    $('div', { className: 'gz-fh' }, $('span', { className: 'gz-n' }, how.name || nameOf(c)), out), $('div', { className: 'gz-fc' }, kind, back), ...(how.slim ? [] : [words]));
  f.dataset.field = c.key;
  show(p, v => {
    out.textContent = c.format === FORMAT.HITS || few ? '' : c.format === FORMAT.NOTES ? text(c, v) : c.choices ? '' : read(c, v);
    const says = CHOICES[c.key] && CHOICES[c.key][c.choices[v - c.lo]];
    words.textContent = says && !few ? `${wordsOf(c)} ${says}` : says ? `${wordsOf(c)} ${says}` : wordsOf(c);
  });
  const r = { whose, f: () => {
    const v = baseOf(c, p), off = v === null || v === values[p] || !!held;
    back.hidden = off; if (!off) { back.title = `Back to ${read(c, v)}`; back.setAttribute('aria-label', `Reset ${label} to ${read(c, v)}`); }
  } };
  resetters.push(r); show(p, () => { if (dragging === null) r.f(); });
  return f;
}

/* ---- the page ---- */
const ui = { hits: [], levels: [], tiles: [] };
function say(t, bad) { ui.status.textContent = t; ui.status.classList.toggle('bad', !!bad); }
function shell() {
  ui.status = $('p', { id: 'gz-status' }); ui.status.setAttribute('role', 'status');
  ui.connect = button(emu ? 'Turn the synth on' : 'Connect the FM-1', connect, 'gz-go gz-nav');
  ui.chip = $('span', { className: 'gz-chip' }, $('i'), $('span'));
  ui.scene = $('select', { className: 'gz-scene' }); ui.scene.setAttribute('aria-label', 'Sound');
  ui.scene.onchange = () => act('scene', +ui.scene.value);
  ui.undo = button('Undo', () => act(state && state.canRedo ? 'redo' : 'undo')); ui.undo.title = 'Takes the last change back. Press again to put it back.';
  ui.compare = button('Compare', compare); ui.compare.setAttribute('aria-describedby', 'gz-why'); ui.why = $('span', { id: 'gz-why', className: 'gz-sr' });
  ui.save = button('Save…', () => ui.openSave());
  ui.panic = button('Panic', () => act('panic')); ui.panic.title = 'All notes off'; ui.panic.setAttribute('aria-label', 'Panic: all notes off');
  ui.gear = button('⚙', () => { go('main'); pick('settings', true); }, 'plain gz-nav gz-gear'); ui.gear.setAttribute('aria-label', 'Settings'); ui.gear.title = 'Settings';
  ui.all = button('All controls', () => go(view === 'all' ? 'main' : 'all'), 'plain gz-nav'); ui.all.title = 'Every control at once, in one long page';
  ui.body = $('div', { className: 'gz-live' });
  const back = emu ? [button('↑ Synth', () => emu.show(), 'plain gz-nav')] : [];
  root.append(...(emu ? [] : [$('h1', { className: 'gz-sr' }, 'Controls')]),
    $('div', { className: 'gz-bar' }, $('div', { className: 'gz-who' }, ui.connect, ui.chip, ui.scene, ...back), $('div', { className: 'gz-acts' }, ui.undo, ui.compare, ui.save, ui.panic, ui.gear, ui.all), ui.why), ui.status, ui.body);
  saver();
}
function bar() {
  ui.chip.hidden = !live;
  ui.chip.classList.toggle('edited', !!(state && state.dirty));
  ui.chip.lastChild.textContent = (emu ? 'On' : 'Connected') + (state && state.dirty ? ', not saved' : '');
  const can = live && !!base && (!!held || changedKeys());
  ui.compare.setAttribute('aria-pressed', !!held); ui.compare.textContent = held ? 'Original' : 'Compare';
  ui.compare.disabled = !can || turning;
  ui.why.textContent = ui.compare.title = held ? 'You’re hearing the sound as it was loaded or saved. Press for your changes.' : !live ? emu ? 'Turn the synth on to compare.' : 'Connect the FM-1 to compare.' : !base ? 'This sound was already changed when the page connected, so it can’t know the original. Load or save a sound first; then Compare and the reset arrows work.' : can ? 'Hear the sound as it was loaded or saved. Your changes are kept.' : 'Nothing has changed since this sound was loaded or saved.';
  ui.undo.disabled = !live || !!held || !state || !state.canUndo && !state.canRedo; ui.undo.textContent = state && state.canRedo ? 'Redo' : 'Undo';
  ui.save.disabled = ui.scene.disabled = !live || !!held || turning; ui.panic.disabled = !live;
  ui.gear.setAttribute('aria-pressed', view === 'main' && part === 'settings'); ui.all.setAttribute('aria-pressed', view === 'all');
}
function names() { const v = state ? state.scene : 0; ui.scene.replaceChildren(...scenes.map((n, i) => $('option', { value: i }, `${i + 1}  ${n}`))); ui.scene.value = v; }
function build() {
  cells = new Map(); watchers = []; resetters = []; ui.hits = []; ui.levels = []; ui.tiles = []; ui.steps = []; ui.chords = []; ui.punches = [];
  root.classList.toggle('one', view === 'main');
  ui.body.replaceChildren();
  if (view === 'all') making('all', all); else { making('main', mains); making('map', map); ui.body.append(ui.main, $('div', { className: 'gz-two' }, ui.map, ui.edit = $('section', { className: 'gz-edit' }))); edit(); }
  names(); lock(); needs(); bar();
}
function go(v) { if (view === v) return; view = v; build(); top_(false); }
const top_ = smooth => scrollTo({ top: emu ? scrollY + root.getBoundingClientRect().top : 0, behavior: smooth && !calm.matches ? 'smooth' : 'auto' });

/* the main ones */
function mains() {
  ui.main = $('section', { className: 'gz-main' }); ui.main.setAttribute('aria-label', 'Main controls');
  ui.main.append(...MAIN.map(k => field(k)).filter(Boolean));
}

/* the picture: what makes the sound, what it goes through, what moves it. Picking a part opens it */
function map() {
  const on = by('drone.on'), rt = by('drone.root'), vol = by('drone.volume');
  const tiles = [...Array(8)].map((_, d) => {
    const meter = $('i'), note = $('span', { className: 'gz-note' }), which = $('span', { className: 'gz-which' }), pickIt = $('button', { type: 'button', className: 'gz-tile gz-nav' }, $('b', {}, `${d + 1}`), note, which, $('span', { className: 'gz-meter' }, meter));
    const sw = $('button', { type: 'button', className: 'gz-switch' });
    pickIt.onclick = () => { drone = d; pick('drone'); };
    sw.onclick = () => once(() => put(on, d, 0, values[at(on, d)] ? 0 : 1));
    sw.dataset.key = 'drone.on'; sw.dataset.p = at(on, d);
    const t = $('div', { className: 'gz-drone' }, pickIt, sw);
    t.style.setProperty('--k', `var(--c${d})`);
    const tell = () => { const y = !!values[at(on, d)], n = read(rt, values[at(rt, d)]).split(' ')[0]; note.textContent = n; sw.textContent = y ? 'On' : 'Off'; sw.setAttribute('aria-pressed', y); sw.setAttribute('aria-label', `Drone ${d + 1} sounds`); t.classList.toggle('on', y);
      pickIt.setAttribute('aria-label', `Edit drone ${d + 1}, ${n}, ${y ? 'on' : 'off'}, volume ${read(vol, values[at(vol, d)])}`); };
    show(at(on, d), tell); show(at(rt, d), tell); show(at(vol, d), tell);
    ui.levels.push(meter); ui.tiles.push({ d, pickIt, which });
    return t;
  });
  const btn = id => { const q = PARTS.find(x => x.id === id), b = button(q.title, () => pick(id), 'gz-part gz-nav'); b.dataset.part = id; return b; };
  ui.parts = {};
  const row = (label, ...ids_) => { const bs = ids_.map(i => ui.parts[i] = btn(i)); return $('div', { className: 'gz-flow' }, $('span', { className: 'gz-lab' }, label), $('div', { className: 'gz-parts', role: 'group', ariaLabel: label }, ...bs)); };
  const path = row('All of them go through', 'tone', 'effects');
  path.querySelector('.gz-parts').classList.add('path');
  ui.map = $('section', { className: 'gz-map' }, $('span', { className: 'gz-lab gz-first' }, 'Eight drones make the sound. Pick one to change it.'), $('div', { className: 'gz-tiles' }, ...tiles), path, row('These move it over time', 'movement', 'runner', 'prog'), row('Play and compare', 'chord', 'punch', 'compare'));
  ui.map.setAttribute('aria-label', 'Sound map');
}
function marks() {
  for (const t of ui.tiles) { const y = part === 'drone' && t.d === drone; t.pickIt.setAttribute('aria-pressed', y); t.which.textContent = y ? 'Editing' : ''; }
  for (const [i, b] of Object.entries(ui.parts || {})) b.setAttribute('aria-pressed', i === part);
}
function pick(id, always) {
  part = id; edit(); bar();
  /* on a phone the editor is under the picture: bring it up, below the bar */
  const e = ui.edit.getBoundingClientRect(), y = e.top, under = root.querySelector('.gz-bar').getBoundingClientRect().height;
  if (y > innerHeight * .5 && e.left < ui.map.getBoundingClientRect().right) { scrollTo({ top: scrollY + y - under - 8, behavior: calm.matches ? 'auto' : 'smooth' }); }
  if (always) ui.edit.querySelector('h2').focus({ preventScroll: true });
}

/* the editor: the part that's picked, and nothing else */
function edit() {
  making('edit', () => {
    ui.steps = []; ui.chords = []; ui.punches = []; ui.hits = []; resetters = resetters.filter(r => r.whose !== 'edit');
    const q = PARTS.find(x => x.id === part), tabs = tabsOf(q).filter(x => !emu || x.id !== 'claude'), t = tabs.find(x => x.id === tabAt[part]) || tabs[0];
    const h = $('h2', { tabIndex: -1 }, part === 'drone' ? `Drone ${drone + 1}` : q.title), head = $('div', { className: 'gz-eh' }, h, $('p', {}, t.intro));
    if (part === 'drone' || part === 'compare') head.append(mover());
    const up = button('↑ Sound map', () => { top_(true); (part === 'drone' ? ui.tiles[drone].pickIt : ui.parts[part] || ui.gear).focus({ preventScroll: true }); }, 'plain gz-nav gz-up');
    head.append(up);
    ui.edit.style.setProperty('--k', part === 'drone' ? `var(--c${drone})` : 'var(--accent)');
    const list = $('div', { className: 'gz-tabs', role: 'tablist' });
    if (tabs.length > 1) for (const x of tabs) {
      const b = button(x.title, () => { tabAt[part] = x.id; edit(); ui.edit.querySelector('[role=tab][aria-selected=true]').focus({ preventScroll: true }); }, 'gz-nav'); b.setAttribute('role', 'tab'); b.setAttribute('aria-selected', x === t); b.tabIndex = x === t ? 0 : -1; b.dataset.tab = x.id;
      b.onkeydown = e => { const n = tabs.indexOf(x), to = { ArrowRight: n + 1, ArrowLeft: n - 1, Home: 0, End: tabs.length - 1 }[e.key]; if (to === undefined) return; e.preventDefault(); list.children[(to + tabs.length) % tabs.length].click(); };
      list.append(b);
    }
    list.setAttribute('aria-label', `${h.textContent}: parts`);
    const box = $('div', { className: 'gz-fields' });
    if (tabs.length > 1) { box.setAttribute('role', 'tabpanel'); box.setAttribute('aria-label', t.title); }
    ui.edit.replaceChildren(head, ...(tabs.length > 1 ? [list] : []), box);
    const a = part === 'drone' ? drone : 0, b = t.id === 'osc' ? osc : 0, made = new Map();
    for (const i of t.items) {
      if (i[0] === '@') { const d = DRAWN[i](a); if (d) { box.append(d); made.set(i, d); } continue; }
      const c = by(i);
      if (!c) { if (/^strike/.test(i) && !box.querySelector('.gz-note-old')) box.append($('p', { className: 'gz-hint gz-note-old' }, 'This FM-1 has an older Hivegrind FM1. Install the newest one on the Install tab to strike the drones.')); continue; }
      if (c.pairs && !(a & 1)) { if (!made.has('pairs')) { const p = $('p', { className: 'gz-hint' }, `Cross-FM and Ring are on drones 2, 4, 6 and 8. Each takes them from the drone before it: drone ${a + 2} takes them from this one.`); box.append(p); made.set('pairs', p); } continue; }
      const f = field(c, a, b); box.append(f); made.set(i, f);
    }
    /* what does nothing yet, hidden, and how to bring it back */
    for (const n of NEEDS) {
      const its = n.keys.map(k => made.get(k) || (k === 'prog.root' && made.get('@prog'))).filter(Boolean);
      if (!its.some(e => e !== made.get('clock.speed')) || !n.any.some(by)) continue;
      const hint = $('p', { className: 'gz-hint' }, n.say); its[0].before(hint);
      watch(() => {
        const up_ = k => { const c = by(k); if (!c) return false; if (c.scope === 1) return !!values[at(c, a)]; for (let j = 0; j < c.a * c.b; j++) if (values[c.at + j]) return true; return false; };
        const on = n.any.some(up_), off = n.also && !n.also.some(up_);
        hint.hidden = on || !!off; its.forEach(e => { e.hidden = !on || !!off; });
      });
    }
    if (t.items.includes('clock.speed') && made.get('clock.speed')) { const s = $('p', { className: 'gz-hint' }, 'A MIDI clock is setting the speed.'); made.get('clock.speed').after(s); watch(() => { s.hidden = !(state && state.midiClock) || made.get('clock.speed').hidden; }); }
  });
  marks(); lock(); needs();
}
function mover() {
  const tick = $('input', { type: 'checkbox', checked: together, className: 'gz-nav' }); tick.onchange = () => { together = tick.checked; };
  return $('label', { className: 'gz-together' }, tick, 'Move all eight together');
}

/* ---- what is drawn ---- */
const svg = (tag, props) => { const e = document.createElementNS('http://www.w3.org/2000/svg', tag); for (const [k, v] of Object.entries(props)) e.setAttribute(k, v); return e; };
/* a place on a shape to hold and drag, or move with the arrow keys. on: { x(px, py) -> sets, keys(way, up, far), text(), base } */
function grip(box, label, places, on) {
  const g = $('div', { className: 'gz-grip', tabIndex: 0, role: 'slider' }); g.setAttribute('aria-label', label); box.append(g);
  const mine = Symbol();
  const from = e => { const r = box.getBoundingClientRect(); return [Math.min(1, Math.max(0, (e.clientX - r.left) / r.width)), Math.min(1, Math.max(0, (e.clientY - r.top) / r.height))]; };
  let down = false, last = 0;
  const free = () => live && !held;
  g.onpointerdown = e => { if (!free()) return; const now = performance.now(), again = now - last < 500; last = now; down = true; g.setPointerCapture(e.pointerId); begin(mine); if (again) stepNext = false; };
  g.onpointermove = e => { if (down) on.drag(...from(e)); };
  g.onpointerup = g.onpointercancel = () => { if (down) { down = false; ended(); } };
  g.ondblclick = () => { if (free()) { dragging = mine; stepNext = false; on.back(); ended(); } };
  g.onkeydown = e => { const k = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1], PageUp: [10, 0], PageDown: [-10, 0], Home: [-999, 0], End: [999, 0] }[e.key]; if (!k || !free()) return; e.preventDefault(); once(() => on.keys(...k)); };
  const place = () => { const [x, y, now, lo, hi, t] = places(); g.style.left = x * 100 + '%'; g.style.top = y * 100 + '%'; g.setAttribute('aria-valuenow', now); g.setAttribute('aria-valuemin', lo); g.setAttribute('aria-valuemax', hi); g.setAttribute('aria-valuetext', t); };
  return place;
}
const shapeBox = (note, d) => { const s = svg('svg', { viewBox: '0 0 100 100', preserveAspectRatio: 'none', 'aria-hidden': 'true' }), area = svg('path', { class: 'area' }), line = svg('path', { class: 'line' }); s.append(area, line); const b = $('div', { className: 'gz-shape' }, s); b.style.setProperty('--k', `var(--c${d})`); return { box: b, whole: $('div', { className: 'gz-drawn' }, b, $('p', { className: 'gz-words' }, note)), draw: q => { line.setAttribute('d', q); area.setAttribute('d', q + ' L100 96 L0 96 Z'); } }; };
const DRAWN = {
  '@fade'(d) {
    const i = by('fade.in'), o = by('fade.out'); if (!i || !o) return null;
    const { box, whole, draw } = shapeBox('Drag a dot sideways: further out is slower. A drawing, not to scale.', d), n = i.hi, X0 = .04, W = .4, Y = .14;
    const xi = () => X0 + values[at(i, d)] / n * W, xo = () => .56 + values[at(o, d)] / n * W;
    const tag = [$('span', { className: 'gz-tag' }), $('span', { className: 'gz-tag' }), $('span', { className: 'gz-tag mid' }, 'On')];
    box.append(...tag);
    const one_ = (c, x, back) => ({ drag: px => change(c, d, 0, Math.round((px - back) / W * n)), keys: (x_, y_) => change(c, d, 0, Math.min(c.hi, Math.max(c.lo, values[at(c, d)] + (Math.abs(x_) === 10 ? Math.sign(x_) * 3 : x_ + y_)))), back: () => reset(c, d, 0) });
    const g1 = grip(box, `Drone ${d + 1} fade in time`, () => [xi(), Y, values[at(i, d)], i.lo, i.hi, read(i, values[at(i, d)])], one_(i, xi, X0));
    const g2 = grip(box, `Drone ${d + 1} fade out time`, () => [xo(), .84, values[at(o, d)], o.lo, o.hi, read(o, values[at(o, d)])], one_(o, xo, .56));
    const all_ = () => { const a = xi() * 100, z = xo() * 100; draw(`M${X0 * 100} 84 L${a} 14 L56 14 L${z} 84`); tag[0].textContent = 'In ' + read(i, values[at(i, d)]); tag[1].textContent = 'Out ' + read(o, values[at(o, d)]); g1(); g2(); };
    show(at(i, d), all_); show(at(o, d), all_);
    return whole;
  },
  '@strike'(d) {
    const am = by('strike.amount'), de = by('strike.decay'); if (!am || !de) return null;
    const { box, whole, draw } = shapeBox('One hit. Drag the dot sideways for a longer ring, down for more strike. A drawing, not to scale.', d), X0 = .06, W = .86, Y0 = .12, H = .8;
    const xd = () => X0 + .06 + (values[at(de, d)] - 1) / 126 * (W - .06), low = () => Y0 + values[at(am, d)] / 127 * H, tag = $('span', { className: 'gz-tag' });
    const strike = button('Hit it now', () => { if (live) gz.strike([d]).catch(e => gz.lost ? lost(e) : say(e.message, true)); }); strike.setAttribute('aria-label', `Hit drone ${d + 1} now`);
    box.append(tag);
    const g = grip(box, `Drone ${d + 1} strike shape: left and right for decay, up and down for strike`, () => [xd(), low(), values[at(de, d)], de.lo, de.hi, `Strike ${read(am, values[at(am, d)])}, decay ${read(de, values[at(de, d)])}`], {
      drag: (x, y) => { change(de, d, 0, Math.round(1 + (x - X0 - .06) / (W - .06) * 126)); change(am, d, 0, Math.round((y - Y0) / H * 127)); },
      keys: (x, y) => { if (x) change(de, d, 0, values[at(de, d)] + x); if (y) change(am, d, 0, values[at(am, d)] - y); }, back: () => { reset(de, d, 0); reset(am, d, 0); } });
    const all_ = () => { const e = xd(), l = low(); let q = `M0 ${l * 100} L${X0 * 100} ${l * 100} L${X0 * 100} ${Y0 * 100}`; for (let k = 1; k <= 24; k++) { const f = k / 24; q += ` L${(X0 + (e - X0) * f) * 100} ${(l - (l - Y0) * (Math.exp(-4 * f) - Math.exp(-4) * f)) * 100}`; } draw(q + ` L100 ${l * 100}`); tag.textContent = values[at(am, d)] ? `Rings ${read(de, values[at(de, d)])}` : 'Not struck: a steady drone'; g(); };
    show(at(am, d), all_); show(at(de, d), all_);
    whole.lastChild.after(strike); whole.classList.add('low');
    return whole;
  },
  '@osc'(d) {
    const v = by('osc.volume');
    const g = $('div', { className: 'gz-seg gz-row', role: 'group' }, ...[...Array(6)].map((_, i) => { const x = button(`Voice ${i + 1}`, () => { osc = i; edit(); ui.edit.querySelectorAll('.gz-row button')[i].focus({ preventScroll: true }); }, 'gz-nav'); x.setAttribute('aria-pressed', i === osc); return x; }));
    g.setAttribute('aria-label', `Oscillators of drone ${d + 1}`);
    return v ? g : null;
  },
  '@runner'() {
    const L = [['runner.cutoff', 'Cutoff'], ['runner.resonance', 'Resonance'], ['runner.buzz', 'Buzz fold'], ['runner.pitch', 'Pitch']];
    const pickLane = $('div', { className: 'gz-seg gz-row', role: 'group', ariaLabel: 'What the steps push' }, ...L.map(([, t], i) => { const x = button(t, () => { lane = i; edit(); ui.edit.querySelectorAll('.gz-row button')[i].focus({ preventScroll: true }); }, 'gz-nav'); x.setAttribute('aria-pressed', i === lane); return x; }));
    const steps = [...Array(8)].map((_, i) => { const f = field(L[lane][0], 0, i, { name: `Step ${i + 1}`, label: `Runner ${L[lane][1]}, step ${i + 1}`, slim: true }); if (f) ui.steps.push(f); return f; }).filter(Boolean);
    const n = by('runner.steps'); if (n) show(n.at, v => steps.forEach((f, i) => { f.classList.toggle('gz-unused', i >= v); const o = f.querySelector('.gz-n'); o.textContent = `Step ${i + 1}${i >= v ? ' (not played)' : ''}`; }));
    return $('div', { className: 'gz-drawn' }, pickLane, $('p', { className: 'gz-words' }, WORDS[L[lane][0]][1]), $('div', { className: 'gz-eight' }, ...steps));
  },
  '@prog'() {
    const r = by('prog.root'), k = by('prog.chord'), n = by('prog.chords'); if (!r || !k) return null;
    const cards = [...Array(8)].map((_, i) => { const e = $('div', { className: 'gz-card' }, field(k, 0, i, { name: `Chord ${i + 1}`, label: `Chord ${i + 1} kind`, slim: true }), field(r, 0, i, { name: 'Root', label: `Chord ${i + 1} root`, slim: true })); ui.chords.push(e); return e; });
    if (n) watch(() => cards.forEach((e, i) => { e.hidden = i >= values[n.at]; }));
    return $('div', { className: 'gz-drawn gz-eight' }, ...cards);
  },
  '@chord'() { return chordPicker(); },
  '@snap'() { return $('div', { className: 'gz-drawn low' }, button('Move every drone into the scale', () => act('snap')), $('p', { className: 'gz-words' }, 'Drones already sounding stay put until you press this.')); },
  '@punch'() {
    const one_ = (t, w, b) => { b.className = 'gz-punch'; b.replaceChildren($('b', {}, t), $('span', {}, w)); return b; };
    const l = PUNCHES.map((t, i) => one_(t, PUNCH_WORDS[i] || '', punch(t, i)));
    return $('div', { className: 'gz-drawn gz-punches' }, ...l, one_('Mutate', 'Moves one voice to a new note. This one stays: Undo takes it back', button('', () => act('mutate'))));
  },
  '@compare'() {
    const list = spec.filter(c => c.scope === 1 && c.key !== 'drone.on'), s = $('select', { className: 'gz-s gz-nav' }), groups = new Map();
    for (const c of list) { const g = { drone: 'Sound', motion: 'Motion', fade: 'Fade', strike: 'Strikes' }[c.key.split('.')[0]] || 'Other'; if (!groups.has(g)) groups.set(g, []); groups.get(g).push(c); }
    s.append(...[...groups].map(([g, l]) => $('optgroup', { label: g }, ...l.map(c => $('option', { value: c.key }, nameOf(c))))));
    if (!by(one)) one = list[0].key;
    s.value = one; s.setAttribute('aria-label', 'Which setting'); s.onchange = () => { one = s.value; edit(); ui.edit.querySelector('.gz-pick select').focus({ preventScroll: true }); };
    const c = by(one);
    return $('div', { className: 'gz-drawn' }, $('div', { className: 'gz-pick' }, s, $('p', { className: 'gz-words' }, wordsOf(c) + (c.pairs ? ' Drones 2, 4, 6 and 8 only.' : ''))), $('div', { className: `gz-all8${c.format === FORMAT.HITS || c.choices && c.choices.length <= 5 ? ' broad' : ''}` }, ...[...Array(8)].map((_, d) => c.pairs && !(d & 1) ? null : field(c, d, 0, { name: `Drone ${d + 1}`, slim: true })).filter(Boolean)));
  },
  '@claude'() { return $('div', { className: 'gz-drawn' }, claudeSays()); },
};
const claudeSays = () => $('p', { className: 'gz-prose' }, 'With the FM-1 plugged into your computer, Claude can do everything on this page: you say what you want to hear, it moves the controls. ', $('a', { href: 'https://bestchickcorea.github.io/hivegrind-fm1/claude/Hivegrind-FM1.mcpb' }, 'Download Hivegrind-FM1.mcpb'), ' and double-click it: the Claude desktop app installs it. On Windows, close this page while Claude works.');
const want = { root: -12, chord: 0, voicing: 0, into: 0 };      // (the chord being picked, kept while the page is made again)
function chordPicker() {
  const sel = (label, opts, k) => { const s = $('select', { className: 'gz-s' }, ...opts.map(([v, t]) => $('option', { value: v }, t))); s.value = want[k]; s.setAttribute('aria-label', label); s.onchange = () => { want[k] = +s.value; }; return $('label', { className: 'gz-pickone' }, $('span', { className: 'gz-n' }, label), s); };
  const list = c => c.choices.map((t, i) => [i + c.lo, choiceName(t)]);
  return $('div', { className: 'gz-drawn gz-chordline' }, sel('Root', [...Array(49)].map((_, i) => [i - 36, noteName(i - 36)]), 'root'), sel('Chord', list(by('prog.chord')), 'chord'), sel('Voicing', list(by('prog.voicing')), 'voicing'),
    sel('Into', [[0, 'All eight drones'], ...[...Array(8)].map((_, d) => [d + 1, `Drone ${d + 1}`])], 'into'), button('Play this chord', () => act('chord', want.root + 64, want.chord, want.voicing, want.into), 'gz-go'));
}
function punch(t, i) {
  const b = button(t, () => {});
  const off = () => { if (b.dataset.held) { delete b.dataset.held; act('punch', i, 0); } }, down = () => { if (live && !held && !b.dataset.held) { b.dataset.held = 1; act('punch', i, 110); } };
  b.onpointerdown = e => { b.setPointerCapture(e.pointerId); down(); };
  b.onpointerup = b.onpointercancel = b.onblur = off;
  b.onkeydown = e => { if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) { e.preventDefault(); down(); } }; b.onkeyup = off;
  ui.punches[i] = b;
  return b;
}

/* ---- what isn't a value: done after what is still being sent ---- */
async function act(...args) {
  if (!live || held) return;
  try { await gz.act(...args); seen = ''; stepNext = true; } catch (e) { gz.lost ? lost(e) : say(e.message, true); }
}

/* ---- every control at once ---- */
function control(c, a, b, label, color) {
  if (c.pairs && !(a & 1)) return $('span', { className: 'gz-none', title: 'Only drones 2, 4, 6 and 8 take this' }, '–');
  if (c.format === FORMAT.NOTES) return noteKeys(c);
  if (c.choices) return menu(c, a, b, label);
  const r = slider(c, a, b, label, color), o = $('output'), box = $('span', { className: 'gz-c' }, r, o);
  show(at(c, a, b), v => { o.textContent = read(c, v); });
  return box;
}
function section(title, note, ...kids) { return $('section', { className: 'gz-sec' }, $('div', { className: 'gz-head' }, $('h2', {}, title), ...(note ? [$('p', {}, note)] : [])), ...kids.filter(Boolean)); }
function grid(cols, ...kids) { const g = $('div', { className: 'gz-grid' }, ...kids); g.style.gridTemplateColumns = `112px repeat(${cols}, minmax(0, 1fr))`; return $('div', { className: 'gz-scroll' }, g); }
const name = (t, c) => $('span', { className: 'name', title: c ? wordsOf(c) : '' }, t);
const row = key => { const c = by(key); if (!c) return ''; const t = nameOf(c); return $('div', { className: 'gz-line2', title: wordsOf(c) }, $('span', {}, t), control(c, 0, 0, spoken(c, 0, 0))); };
const group = (title, ...kids) => $('div', {}, $('div', { className: 'gz-head' }, $('h3', {}, title)), ...kids);
const groups = (...kids) => $('div', { className: 'gz-groups' }, ...kids);
function all() {
  const on = by('drone.on');
  const heads = [...Array(8)].map((_, d) => {
    const meter = $('i'), t = $('span'), b = $('button', { type: 'button', className: 'gz-on' }, t, meter);
    b.style.setProperty('--k', `var(--c${d})`); b.setAttribute('aria-label', `Drone ${d + 1} sounds`); b.dataset.key = 'drone.on'; b.dataset.p = at(on, d);
    b.onclick = () => once(() => put(on, d, 0, values[at(on, d)] ? 0 : 1));
    show(at(on, d), v => { b.setAttribute('aria-pressed', !!v); t.textContent = `${d + 1} ${v ? 'On' : 'Off'}`; });
    ui.levels.push(meter);
    return b;
  });
  const drones = [];
  let kind = 'drone';
  for (const c of spec.filter(q => q.scope === 1 && q.key !== 'drone.on' && !q.key.startsWith('strike.'))) {
    const p = c.key.split('.')[0];
    if (p !== kind) { kind = p; drones.push($('span', { className: 'rule' }, p === 'motion' ? 'Its own slow motion' : p === 'fade' ? 'How it comes and goes' : p)); }
    drones.push(name(nameOf(c), c), ...[...Array(8)].map((_, d) => control(c, d, 0, spoken(c, d, 0), d)));
  }
  const dr = section('Drones', 'Press a number to start or stop that drone.', grid(8, name('Sounds'), ...heads, ...drones));
  dr.firstChild.append(mover());
  /* strikes: a row a drone; its eight steps, then how it's struck */
  const hs = by('strike.steps'), sk = spec.filter(c => c.scope === 1 && c.key.startsWith('strike.') && c !== hs);
  const sg = [name(''), $('span', { className: 'col' }, 'Hits, steps 1 to 8'), ...sk.map(c => $('span', { className: 'col', title: wordsOf(c) }, nameOf(c)))];
  for (let d = 0; hs && d < 8; d++) {
    const go_ = button(`Drone ${d + 1}`, () => { if (live) gz.strike([d]).catch(e => gz.lost ? lost(e) : say(e.message, true)); }, 'plain gz-hit');
    go_.setAttribute('aria-label', `Strike drone ${d + 1} now`); go_.title = 'Strike it now';
    sg.push($('span', { className: 'name' }, go_), hits(hs, d), ...sk.map(c => control(c, d, 0, spoken(c, d, 0), d)));
  }
  const strikes = hs ? section('Strikes', 'Bells, pulses and plucks: up at once, then down over the decay. Press a drone’s name to strike it now.', $('div', { className: 'gz-scroll' }, $('div', { className: 'gz-grid gz-strikes' }, ...sg)))
    : section('Strikes', 'This FM-1 has an older Hivegrind FM1. Install the newest one on the Install tab to strike the drones.');
  const cols = (n, list) => [...Array(n)].map((_, i) => { const e = $('span', { className: 'col' }, `${i + 1}`); if (list) list.push(e); return e; });
  const steps = (scope, list, label) => grid(8, name(''), ...cols(8, list), ...spec.filter(c => c.scope === scope).flatMap(c => [name(nameOf(c), c), ...[...Array(8)].map((_, i) => control(c, 0, i, label(c, i)))]));
  const sound = section('All drones together', '', groups(group('Filter', row('filter.cutoff'), row('filter.resonance'), row('filter.vowel')), group('Tone', row('sound.buzz_fold'), row('sound.tension'), row('sound.drift'), row('sound.all_motion')),
    group('Reverb', ...['mix', 'decay', 'tone', 'shimmer', 'shimmer_notes'].map(k => row('reverb.' + k))), group('Echo and chorus', ...['chorus', 'echo', 'echo_time', 'grain'].map(k => row('fx.' + k))),
    group('Sweep', ...['rate', 'shape', 'to_cutoff', 'to_resonance', 'to_buzz', 'to_vowel'].map(k => row('sweep.' + k))), group('Gaps', ...['depth', 'pattern', 'swell', 'length'].map(k => row('gaps.' + k)))));
  const chord = section('Chord', 'Glides there from what is sounding. With nothing on, the first five drones start.', chordPicker(), groups(group('How', row('chord.each_gets'), row('chord.tuning'), row('chord.glide')),
    group('Scale', row('scale.kind'), row('scale.key'), row('scale.chords'), by('scale.notes') ? noteKeys(by('scale.notes')) : '', button('Move every drone into the scale', () => act('snap')))));
  const prog = section('Progression', 'The drones move through these chords by themselves.', steps(4, ui.chords, (c, i) => `Chord ${i + 1} ${c.key === 'prog.chord' ? 'kind' : nameOf(c).toLowerCase()}`), groups(row('prog.chords'), row('prog.each_lasts'), row('prog.glide'), row('prog.voicing')));
  const runner = section('Runner', 'Eight steps that push the filter, buzz fold and pitch around, in time.', steps(3, ui.steps, (c, i) => `Runner ${nameOf(c)}, step ${i + 1}`), groups(row('clock.speed'), row('runner.smooth'), row('runner.steps'), row('runner.each_lasts')));
  /* one drone's oscillators */
  const os = section('Oscillators of drone', '', $('div'));
  const picks = $('div', { className: 'gz-seg', role: 'group', ariaLabel: 'Which drone' }, ...[...Array(8)].map((_, d) => { const b = button(`${d + 1}`, () => { drone = d; oscs(); }, 'gz-nav'); return b; }));
  os.firstChild.append(picks);
  const oscs = () => { making('osc', () => {
    [...picks.children].forEach((b, d) => b.setAttribute('aria-pressed', d === drone));
    os.lastChild.replaceChildren(grid(6, name(''), ...[...Array(6)].map((_, i) => $('span', { className: 'col' }, `Voice ${i + 1}`)), ...spec.filter(q => q.scope === 2).flatMap(c => [name(nameOf(c), c), ...[...Array(6)].map((_, i) => control(c, drone, i, spoken(c, drone, i), drone))])));
  }); lock(); };
  oscs();
  const perform = section('Punch-ins', 'Hold one, let go and it is over.', $('div', { className: 'gz-line' }, ...PUNCHES.map((t, i) => { const b = punch(t, i); b.title = PUNCH_WORDS[i]; return b; }), button('Mutate', () => act('mutate'))));
  const setup = section('Solo and settings', '', groups(group('Solo', row('solo.glide'), row('solo.release'), row('solo.others')), group('Playing', ...['scene_time', 'touch_to', 'touch_release', 'octave', 'tune'].map(k => row('setup.' + k))), group('MIDI', row('setup.midi_notes'), row('setup.midi_channel')), group('Its screen', row('setup.color'), row('setup.print'))));
  /* what this page has never heard of: a newer firmware's. (A drone's, an oscillator's, a step's and a chord's are in their grids) */
  const other = spec.filter(c => c.scope === 0 && !placed.has(c.key));
  ui.body.append(dr, strikes, sound, chord, prog, runner, os, perform, setup, ...(other.length ? [section('Other controls', 'New on this FM-1. This page doesn’t have words for them yet.', groups(...other.map(c => row(c.key))))] : []), ...(emu ? [] : [section('Let Claude play it', '', claudeSays())]));
}

/* ---- saving ---- */
function saver() {
  const where = $('select', {}), nm = $('input', { type: 'text', maxLength: 11, autocomplete: 'off' });
  const d = $('dialog', {}, $('form', { method: 'dialog' }, $('h2', {}, 'Save this sound on the FM-1'), $('label', {}, 'Over scene', where), $('label', {}, 'Name', nm),
    $('p', { className: 'small' }, 'The sound that was there is replaced. The sound dips for a moment while the FM-1 writes.'),
    $('div', { className: 'row' }, $('button', { value: 'no', className: 'plain' }, 'Cancel'), $('button', { value: 'yes' }, 'Save'))));
  root.append(d); ui.dialog = d;
  where.onchange = () => { nm.value = scenes[where.value]; };
  d.onclose = async () => {
    if (d.returnValue !== 'yes') return;
    const i = +where.value;
    try { await gz.saveScene(i, nm.value.trim()); say(`Saving over scene ${i + 1}…`); setTimeout(async () => { try { scenes = await gz.scenes(); names(); seen = ''; say(`Saved as scene ${i + 1}, ${scenes[i]}.`); } catch (e) { lost(e); } }, 1200); } catch (e) { say(e.message, true); }
  };
  ui.openSave = () => { where.replaceChildren(...scenes.map((n, i) => $('option', { value: i }, `${i + 1} ${n}`))); where.value = state ? state.scene : 0; nm.value = scenes[where.value]; d.returnValue = ''; d.showModal(); };
}
/* without an FM-1 the page is for reading: the parts still open. While the original plays, nothing can be changed by mistake */
function lock() {
  const off = !live || !!held || turning;
  root.toggleAttribute('data-off', off);
  ui.body.querySelectorAll('input, select, button').forEach(e => { if (!e.classList.contains('gz-nav')) e.disabled = off; });
  ui.body.querySelectorAll('.gz-grip').forEach(e => e.setAttribute('aria-disabled', off));
}

/* ---- following the FM-1 ---- */
let timer = 0;
let inSight = true;                                            // (in the emulator: scrolled to, or it rests)
const hidden = () => document.hidden || (emu ? !inSight : !document.body.classList.contains('gz-on'));
async function follow() {
  clearTimeout(timer);
  if (!live) return;
  if (!hidden() && !turning) {
    try {
      const was = state; state = await gz.state();
      ui.levels.forEach((m, i) => { m.style.transform = `scaleX(${state.levels[i]})`; });
      ui.steps.forEach((e, i) => e.classList.toggle('gz-now', i === state.run)); const some = get('prog.chords');
      ui.chords.forEach((e, i) => e.classList.toggle('gz-now', !!some && i === state.prog));
      ui.hits.forEach((l, d) => l && l.forEach(r => r.forEach((b, i) => b.classList.toggle('gz-at', i === state.hitAt[d]))));
      ui.punches.forEach((b, i) => b.setAttribute('aria-pressed', !!(state.punch >> i & 1)));
      if (!was || was.scene !== state.scene) { ui.scene.value = state.scene; if (!held) base = bases.get(state.scene) || null; seen = ''; }
      if (state.hash !== seen && !waiting.size && !busy && !turning && dragging === null) {
        await gz.read();
        if (!waiting.size && !turning && dragging === null) {
          const old = values; values = Int16Array.from(gz.values);
          for (let p = 0; p < values.length; p++) if (values[p] !== old[p]) paint(p);
          seen = state.hash;
          /* just loaded, or just saved, and nothing moved while we looked: this is what a reset goes back to */
          if (!held && !state.dirty && !state.halfway && !state.saving) { const again = await gz.state(); if (again.hash === state.hash && again.scene === state.scene && !again.dirty && !waiting.size && dragging === null) { base = Int16Array.from(values); bases.set(state.scene, base); } }
          needs();
        }
      }
      if (!turning) { bar(); }
    } catch (e) { return lost(e); }
  }
  timer = setTimeout(follow, 90);
}

/* ---- the FM-1 on Web MIDI ---- */
class PortLink {
  constructor(p) { this.p = p; this.onmessage = null; this.hear = e => this.onmessage && this.onmessage(e.data); p.input.addEventListener('midimessage', this.hear); }
  send(b) { this.p.output.send(b); }
  close() { this.p.input.removeEventListener('midimessage', this.hear); }
}
let trying = false, was = false;                               // (was: connected once, so plugged back in it connects itself)
async function connect() {
  if (trying || live) return;
  if (emu) return turnOn();
  if (!navigator.requestMIDIAccess) return say('This browser can’t reach USB MIDI. Open this page in Chrome or Edge on a computer.', true);
  trying = true; ui.connect.disabled = true; say('Looking for the FM-1…');
  try {
    if (!access) { try { access = await navigator.requestMIDIAccess({ sysex: true }); } catch (_) { throw new Error('MIDI wasn’t allowed. Allow it in the site settings, beside the address, and press Connect again.'); } access.addEventListener('statechange', changed); }
    const found = await askAll(access);
    if (!found.length) throw new Error('No FM-1 running Hivegrind FM1 found. Plug it in by USB, switch it on, and press Connect again.');
    say('Reading its controls…');
    gz = null;
    let why = '';
    for (const p of found) {                                   /* (whatever it calls itself: the one that answers) */
      link = new PortLink(p);
      try { gz = await new Gz(link).open(1500); break; } catch (e) { link.close(); gz = null; why = /did not answer/.test(e.message) ? `This FM-1 runs ${p.firmware}, which can’t be controlled from here. Install the newest Hivegrind FM1 on the Install tab.` : e.message; }
    }
    if (!gz) throw new Error(why);
    spec = gz.controls; values = Int16Array.from(gz.values); scenes = await gz.scenes(); state = await gz.state(); seen = '';
    base = null; bases.clear(); atFirst = Int16Array.from(values); const mine = held; held = null; turning = false; dragging = null;
    live = true; waiting.clear(); stepNext = true; busy = false;
    build();
    was = true; ui.connect.hidden = true; say(`Connected: version ${gz.version}. Press Save to keep a sound.`);
    if (mine && mine.base && !differs(values, mine.base).length) { turning = true; await become(mine.edits); values = Int16Array.from(gz.values); turning = false; repaint(); say('Connected again. Your changes are back.'); }
    follow();
  } catch (e) { say(e.message, true); }
  trying = false; ui.connect.disabled = false;
}
/* the synth on this page: no ports to look through, and it can't be another firmware */
async function turnOn() {
  trying = true; ui.connect.disabled = true; say('Starting the synth…');
  try {
    await emu.power();
    link = emu.link(); gz = await new Gz(link).open(6000);
    spec = gz.controls; values = Int16Array.from(gz.values); scenes = await gz.scenes(); state = await gz.state(); seen = '';
    base = null; bases.clear(); atFirst = Int16Array.from(values); held = null; turning = false; dragging = null;
    live = true; waiting.clear(); stepNext = true; busy = false;
    build();
    ui.connect.hidden = true; say('The synth is on. Turn it here or on the synth: each follows the other. Press Save to keep a sound.');
    follow();
  } catch (e) { say(`The synth didn’t start: ${e.message}`, true); }
  trying = false; ui.connect.disabled = false;
}
function lost(e) {
  if (!live) return;
  live = false; link.close(); clearTimeout(timer); waiting.clear();
  ui.connect.hidden = false; turning = false; busy = false; dragging = null; bar(); lock();
  if (ui.dialog && ui.dialog.open) ui.dialog.close('no');
  if (emu) return say('The browser paused the synth. Press Turn the synth on to go on.', true);
  say(`The FM-1 is gone${e && !/did not answer/.test(e.message) ? '' : ': it stopped answering'}. Plug it back in, or press Connect.`, true);
}
function changed() {
  if (live && link.p.output.state === 'disconnected') lost(new Error('unplugged'));
  else if (!live && !trying && was && !hidden()) setTimeout(() => { if (!live) connect(); }, 1500);
}

/* ---- the two tabs ---- */
function tab() {
  const on = /^#controls\b/.test(location.hash);
  document.body.classList.toggle('gz-on', on); root.hidden = !on;
  document.getElementById('tab-install').setAttribute('aria-selected', !on); document.getElementById('tab-controls').setAttribute('aria-selected', on);
  if (on && !live && navigator.permissions) navigator.permissions.query({ name: 'midi', sysex: true }).then(p => { if (p.state === 'granted') connect(); }, () => {});
}
if (!emu) {
document.getElementById('tab-install').onclick = () => { history.replaceState(null, '', '#install'); tab(); };
document.getElementById('tab-controls').onclick = () => { history.replaceState(null, '', '#controls'); tab(); };
addEventListener('hashchange', tab);
}
addEventListener('beforeunload', e => { if (!emu && held && live) e.preventDefault(); });       /* (the FM-1 has the original; the changes are only here) */
window.addEventListener('pagehide', () => { if (live) link.close(); });
spec = SNAP.controls; values = Int16Array.from(SNAP.values); scenes = SNAP.scenes;
shell(); build();
if (emu) {
  say('The synth is off. Turn it on here, or by its screen.');
  emu.ready = () => connect();                                 /* (turned on by its own screen) */
  new IntersectionObserver(l => { inSight = l[l.length - 1].isIntersecting; }).observe(root);
} else {
  say('Not connected: this is how a new Hivegrind FM1 is set.');
  tab();
}
