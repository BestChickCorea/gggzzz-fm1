// SPDX-License-Identifier: MPL-2.0
// Every control of Hivegrind FM1 at a glance, live over USB: the installer page's Controls tab. The controls are the
// FM-1's own (gz.js asks it); without one, what the page shows is controls.json. Nothing here saves but Save.
import { Gz, text, FORMAT, PUNCHES, NOTES, noteName } from './gz.js';
import { askAll } from '../../base/web/fm1ports.js';

const SNAP = /*SNAP*/null;                                     // controls.json: { version, controls, values, scenes }
const $ = (tag, props = {}, ...kids) => { const e = document.createElement(tag); for (const [k, v] of Object.entries(props)) k in e && k !== 'list' ? (e[k] = v) : e.setAttribute(k, v); e.append(...kids); return e; };
const nice = s => /^(X-FM|MIDI)/.test(s) ? s.replace(/ (IN|NOTES|CH)$/, m => m.toLowerCase()) : s === 'MORPH A-B' ? 'Morph A-B' : s === 'WAVE A' || s === 'WAVE B' ? 'Wave ' + s[5] : s[0] + s.slice(1).toLowerCase();
const root = document.getElementById('gz');

let gz = null, link = null, access = null, live = false, spec, values, scenes, state = null, osc = 0, busy = false, seen = '', dragging = null;
const cells = new Map();                                       // place in the dump -> what shows it: [fn(value)]
const waiting = new Map();                                     // place -> { c, a, b, value }: the newest, until sent
let stepNext = true;
const by = k => spec.find(c => c.key === k), at = (c, a, b) => c.at + a * c.b + b;

/* ---- sending: one message under way at a time, each control's newest value in the next ---- */
function put(c, a, b, value, ended) {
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
const ended = () => { stepNext = true; dragging = null; };
const paint = p => { for (const f of cells.get(p) || []) f(values[p]); };
const show = (p, f) => { if (!cells.has(p)) cells.set(p, []); cells.get(p).push(f); f(values[p]); };

/* ---- the kinds of control ---- */
let together = false;
/* a drone's control moved with all eight together: numbers by the same amount, choices to the same one */
function change(c, a, b, value) {
  if (!(together && c.scope === 1)) return put(c, a, b, value);
  const by_ = value - values[at(c, a, b)];
  for (let d = 0; d < 8; d++) if (!c.pairs || d & 1) put(c, d, b, c.choices ? value : values[at(c, d, b)] + by_);
}
function control(c, a, b, label, color) {
  const p = at(c, a, b);
  if (c.pairs && !(a & 1)) return $('span', { className: 'gz-none', title: 'Only drones 2, 4, 6 and 8 take this' }, '–');
  if (c.choices) {
    const s = $('select', { className: 'gz-s' }, ...c.choices.map((t, i) => $('option', { value: i + c.lo }, t)));
    s.setAttribute('aria-label', label);
    s.onchange = () => { stepNext = true; change(c, a, b, +s.value); ended(); };
    show(p, v => { s.value = v; });
    return s;
  }
  const r = $('input', { type: 'range', min: c.lo, max: c.hi, step: 1 }), o = $('output');
  r.setAttribute('aria-label', label);
  const box = $('span', { className: 'gz-c' }, r, o);
  if (color !== undefined) box.style.setProperty('--k', `var(--c${color})`);
  if (c.format === FORMAT.NOTE) r.step = 100;
  r.oninput = () => {
    const v = +r.value;
    dragging = p;
    change(c, a, b, c.format === FORMAT.NOTE ? Math.round(v / 100) * 100 : v);
  };
  r.onchange = ended; r.onblur = () => { if (dragging === p) ended(); };
  show(p, v => {
    const pc = x => (x - c.lo) / (c.hi - c.lo) * 100, zero = c.lo < 0 && c.hi > 0 && c.format !== FORMAT.NOTE && c.format !== FORMAT.SEMI ? pc(0) : 0;
    if (dragging !== p || document.activeElement !== r) { r.step = c.format === FORMAT.NOTE && v % 100 ? 1 : c.format === FORMAT.NOTE ? 100 : 1; r.value = v; }
    r.style.setProperty('--from', Math.min(zero, pc(v)) + '%'); r.style.setProperty('--to', Math.max(zero, pc(v)) + '%');
    const t = text(c, v); o.textContent = t; r.setAttribute('aria-valuetext', t);
  });
  return box;
}
function section(title, note, ...kids) { return $('section', { className: 'gz-sec' }, $('div', { className: 'gz-head' }, $('h2', {}, title), ...(note ? [$('p', {}, note)] : [])), ...kids); }
function grid(cols, ...kids) { const g = $('div', { className: 'gz-grid' }, ...kids); g.style.gridTemplateColumns = `112px repeat(${cols}, minmax(0, 1fr))`; return $('div', { className: 'gz-scroll' }, g); }
const name = t => $('span', { className: 'name' }, t);
const row = (key, label) => { const c = by(key), t = label || nice(c.label); return $('div', { className: 'gz-row' }, $('span', {}, t), control(c, 0, 0, t)); };
const group = (title, ...kids) => { const g = $('div', {}, $('div', { className: 'gz-head' }, $('h2', {}, title)), ...kids); return g; };

/* ---- what isn't a value: done after what is still being sent ---- */
async function act(...args) {
  if (!live) return;
  try { await gz.act(...args); seen = ''; stepNext = true; } catch (e) { gz.lost ? lost(e) : say(e.message, true); }
}
const button = (t, f, cls = 'plain') => { const b = $('button', { type: 'button', className: cls }, t); b.onclick = f; return b; };

/* ---- the page ---- */
const ui = {};
function say(t, bad) { ui.status.textContent = t; ui.status.classList.toggle('bad', !!bad); }
function shell() {
  ui.status = $('p', { id: 'gz-status' }); ui.status.setAttribute('role', 'status');
  ui.connect = button('Connect the FM-1', connect, '');
  ui.body = $('div', { className: 'gz-live' });
  root.append($('div', { className: 'gz-top' }, $('div', {}, $('h1', {}, 'Controls'), $('p', { className: 'small' }, 'Everything Hivegrind FM1 can do, heard as you move it. The page follows the FM-1’s own knobs too.')),
    $('div', { className: 'gz-link' }, ui.connect, ui.status)), ui.body);
}
function build() {
  cells.clear(); ui.body.replaceChildren();
  ui.levels = []; ui.steps = []; ui.chords = [];
  /* scenes, the last change, save, panic */
  ui.scenes = Array.from({ length: 8 }, (_, i) => button('', () => act('scene', i)));
  const saveNow = saver();
  ui.undo = button('Undo', () => act(state && state.canRedo ? 'redo' : 'undo')); ui.undo.title = 'The last change, taken back; press again to put it back';
  ui.save = button('Save…', saveNow);
  const bar = $('div', { className: 'gz-bar' }, $('div', { className: 'gz-scenes', role: 'group', ariaLabel: 'Scenes' }, ...ui.scenes), $('span', { className: 'gap' }), $('div', { className: 'gz-acts' }, ui.undo, ui.save, button('Panic', () => act('panic'), '')));

  /* the eight drones */
  const on = by('drone.on');
  const heads = Array.from({ length: 8 }, (_, d) => {
    const meter = $('i'), b = $('button', { type: 'button', className: 'gz-on' }, `${d + 1}`, meter);
    b.style.setProperty('--k', `var(--c${d})`); b.setAttribute('aria-label', `Drone ${d + 1} sounds`);
    b.onclick = () => { stepNext = true; put(on, d, 0, values[at(on, d, 0)] ? 0 : 1); ended(); };
    show(at(on, d, 0), v => b.setAttribute('aria-pressed', !!v));
    ui.levels.push(meter);
    return b;
  });
  const drones = [];
  let part = 'drone';
  for (const c of spec.filter(q => q.scope === 1 && q.key !== 'drone.on' && !q.key.startsWith('strike.'))) {
    const p = c.key.split('.')[0];
    if (p !== part) { part = p; drones.push($('span', { className: 'rule' }, p === 'motion' ? 'Its own slow motion' : 'How it comes and goes')); }
    drones.push(name(nice(c.label)), ...Array.from({ length: 8 }, (_, d) => control(c, d, 0, `Drone ${d + 1} ${nice(c.label)}`, d)));
  }
  const tick = $('input', { type: 'checkbox', checked: together }); tick.onchange = () => { together = tick.checked; };
  const dr = section('Drones', 'Press a number to start or stop that drone.', grid(8, name('Sounds'), ...heads, ...drones));
  dr.firstChild.append($('label', {}, tick, 'Move all eight together'));

  /* one drone's oscillators */
  ui.osc = $('div');
  const pick = $('div', { className: 'gz-line', role: 'group', ariaLabel: 'Which drone' }, ...Array.from({ length: 8 }, (_, d) => { const b = button(`${d + 1}`, () => { osc = d; oscs(pick); }); return b; }));
  const os = section('Oscillators of drone', '', ui.osc); os.firstChild.append(pick);
  oscs(pick);

  /* strikes: a row a drone; its eight steps, then how it's struck */
  ui.hits = [];
  const hs = by('strike.steps'), sk = [['strike.amount', 'Strike'], ['strike.decay', 'Decay'], ['strike.loop', 'Steps'], ['strike.each_lasts', 'Each lasts']];
  const sg = [name(''), ...Array.from({ length: 8 }, (_, i) => $('span', { className: 'col' }, `${i + 1}`)), ...sk.map(([, t]) => $('span', { className: 'col' }, t))];
  for (let d = 0; hs && d < 8; d++) {                      /* (a 0.19 has none) */
    const go = button(`Drone ${d + 1}`, () => { if (live) gz.strike([d]).catch(e => gz.lost ? lost(e) : say(e.message, true)); }, 'plain gz-hit');
    go.setAttribute('aria-label', `Strike drone ${d + 1} now`); go.title = 'Strike it now';
    const n = $('span', { className: 'name' }, go), row_ = [];
    for (let i = 0; i < 8; i++) {
      const b = $('button', { type: 'button', className: 'gz-step' });
      b.style.setProperty('--k', `var(--c${d})`); b.setAttribute('aria-label', `Drone ${d + 1} struck on step ${i + 1}`);
      b.onclick = () => {
        const v = values[at(hs, d, 0)] ^ 1 << i, am = by('strike.amount');
        stepNext = true; put(hs, d, 0, v);
        if (v >> i & 1 && !values[at(am, d, 0)]) { put(am, d, 0, 127); if (!values[at(on, d, 0)]) put(on, d, 0, 1); }     /* (as on the FM-1: the first makes it a struck one) */
        ended();
      };
      row_.push(b);
    }
    ui.hits.push(row_);
    show(at(hs, d, 0), v => row_.forEach((b, i) => b.setAttribute('aria-pressed', !!(v >> i & 1))));
    show(at(by('strike.loop'), d, 0), v => row_.forEach((b, i) => b.classList.toggle('gz-out', i >= v)));
    sg.push(n, ...row_, ...sk.map(([k, t]) => control(by(k), d, 0, `Drone ${d + 1} ${t === 'Steps' ? 'strike steps' : t === 'Each lasts' ? 'strike step lasts' : t}`, d)));
  }
  const sbox = $('div', { className: 'gz-grid gz-strikes' }, ...sg);
  const strikes = hs ? section('Strikes', 'Bells, pulses and plucks: up at once, then down over the decay. Press a drone’s name to strike it now.', $('div', { className: 'gz-scroll' }, sbox))
    : section('Strikes', 'This FM-1 has an older Hivegrind FM1. Install the newest one on the Install tab to strike the drones.');

  /* chords, scale, progression */
  const sel = (opts, v) => { const s = $('select', {}, ...opts.map((t, i) => $('option', { value: i }, t))); s.value = v; return s; };
  const kinds = by('prog.chord').choices, voic = by('prog.voicing').choices;
  const cr = $('select', {}, ...Array.from({ length: 49 }, (_, i) => $('option', { value: i - 36 }, noteName(i - 36)))); cr.value = -12;
  const ck = sel(kinds, 0), cv = sel(voic, 0), cw = sel(['All eight drones', ...Array.from({ length: 8 }, (_, d) => `Drone ${d + 1}`)], 0);
  [[cr, 'Root'], [ck, 'Chord'], [cv, 'Voicing'], [cw, 'Into']].forEach(([s, t]) => s.setAttribute('aria-label', t));
  const chord = section('Chord', 'Glides there from what is sounding. With nothing on, the first five drones start.', $('div', { className: 'gz-line' }, cr, ck, cv, cw, button('Put it in', () => act('chord', +cr.value + 64, +ck.value, +cv.value, +cw.value), '')),
    $('div', { className: 'gz-groups', style: 'margin-top:14px' }, group('How', row('chord.each_gets'), row('chord.tuning'), row('chord.glide')), scale()));
  const pr = by('prog.root'), pc = by('prog.chord');
  const col = Array.from({ length: 8 }, (_, i) => { const e = $('span', { className: 'col' }, `${i + 1}`); ui.chords.push(e); return e; });
  const prog = section('Progression', 'The drones move through these chords by themselves.', grid(8, name(''), ...col, name('Root'), ...col.map((_, i) => control(pr, 0, i, `Chord ${i + 1} root`)), name('Chord'), ...col.map((_, i) => control(pc, 0, i, `Chord ${i + 1} kind`))),
    $('div', { className: 'gz-groups', style: 'margin-top:14px' }, row('prog.chords', 'How many'), row('prog.each_lasts'), row('prog.glide'), row('prog.voicing')));

  /* the runner */
  const scol = Array.from({ length: 8 }, (_, i) => { const e = $('span', { className: 'col' }, `${i + 1}`); ui.steps.push(e); return e; });
  const runner = section('Runner', 'Eight steps that push the filter, buzz fold and pitch around, in time.', grid(8, name(''), ...scol, ...[['cutoff', 'Cutoff'], ['resonance', 'Resonance'], ['buzz', 'Buzz fold'], ['pitch', 'Pitch']].flatMap(([k, t]) => [name(t), ...scol.map((_, i) => control(by('runner.' + k), 0, i, `${t}, step ${i + 1}`))])),
    $('div', { className: 'gz-groups', style: 'margin-top:14px' }, row('clock.speed'), row('runner.smooth'), row('runner.steps'), row('runner.each_lasts')));

  const sound = section('All drones together', '', $('div', { className: 'gz-groups' },
    group('Filter', row('filter.cutoff'), row('filter.resonance'), row('filter.vowel')),
    group('Tone', row('sound.buzz_fold'), row('sound.tension'), row('sound.drift'), row('sound.all_motion')),
    group('Reverb', row('reverb.mix'), row('reverb.decay'), row('reverb.tone'), row('reverb.shimmer'), row('reverb.shimmer_notes', 'Shimmer notes')),
    group('Echo and chorus', row('fx.chorus'), row('fx.echo'), row('fx.echo_time'), row('fx.grain')),
    group('Sweep', row('sweep.rate'), row('sweep.shape'), row('sweep.to_cutoff'), row('sweep.to_resonance', 'To resonance'), row('sweep.to_buzz', 'To buzz fold'), row('sweep.to_vowel')),
    group('Gaps', row('gaps.depth'), row('gaps.pattern'), row('gaps.swell'), row('gaps.length'))));

  const punches = PUNCHES.map((t, i) => {
    const b = button(t, () => {});
    const off = () => { if (b.dataset.held) { delete b.dataset.held; act('punch', i, 0); } }, down = () => { if (live && !b.dataset.held) { b.dataset.held = 1; act('punch', i, 110); } };
    b.onpointerdown = e => { b.setPointerCapture(e.pointerId); down(); };
    b.onpointerup = b.onpointercancel = b.onblur = off;
    b.onkeydown = e => { if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) down(); }; b.onkeyup = off;
    return b;
  });
  ui.punches = punches;
  const perform = section('Punch-ins', 'Hold one, let go and it is over.', $('div', { className: 'gz-line' }, ...punches, button('Mutate', () => act('mutate'))));
  const setup = section('Solo and setup', '', $('div', { className: 'gz-groups' }, group('Solo', row('solo.glide'), row('solo.release'), row('solo.others')),
    group('Playing', row('setup.scene_time', 'Scene time'), row('setup.touch_to'), row('setup.touch_release'), row('setup.octave'), row('setup.tune')), group('MIDI', row('setup.midi_notes', 'Notes do'), row('setup.midi_channel', 'Channel')), group('Its screen', row('setup.color', 'Color'), row('setup.print', 'Print'))));
  const claude = section('Let Claude play it', '', $('p', {}, 'With the FM-1 plugged into your computer, Claude can do everything on this page: you say what you want to hear, it moves the controls. ', $('a', { href: 'https://bestchickcorea.github.io/hivegrind-fm1/claude/Hivegrind-FM1.mcpb' }, 'Download Hivegrind-FM1.mcpb'), ' and double-click it: the Claude desktop app installs it. On Windows, close this page while Claude works.'));
  ui.body.append(bar, dr, strikes, sound, chord, prog, runner, os, perform, setup, claude);
  names(); lock();
}
function oscs(pick) {
  [...pick.children].forEach((b, d) => b.setAttribute('aria-pressed', d === osc));
  for (const c of spec.filter(q => q.scope === 2)) for (let i = 0; i < c.a * c.b; i++) cells.delete(c.at + i);
  const g = [name('')];
  for (let i = 0; i < 6; i++) g.push($('span', { className: 'col' }, `Osc ${i + 1}`));
  for (const c of spec.filter(q => q.scope === 2)) g.push(name(nice(c.label)), ...Array.from({ length: 6 }, (_, i) => control(c, osc, i, `Drone ${osc + 1} oscillator ${i + 1} ${nice(c.label)}`, osc)));
  ui.osc.replaceChildren(grid(6, ...g)); lock();
}
function scale() {
  const c = by('scale.notes');
  const keys = NOTES.map((n, i) => { const b = button(n, () => { const v = values[c.at] ^ 1 << i; if (v) { stepNext = true; put(c, 0, 0, v); ended(); seen = ''; } }); b.setAttribute('aria-label', `${n} in the scale`); return b; });
  show(c.at, v => keys.forEach((b, i) => b.setAttribute('aria-pressed', !!(v >> i & 1))));
  return group('Scale', row('scale.kind'), row('scale.key'), row('scale.chords', 'Chords stay'), $('div', { className: 'gz-keys', role: 'group', ariaLabel: 'Notes of the scale' }, ...keys),
    $('div', { className: 'gz-line', style: 'margin-top:8px' }, button('Move every drone into the scale', () => act('snap'))));
}
function saver() {
  const where = $('select', {}), nm = $('input', { type: 'text', maxLength: 11, autocomplete: 'off' });
  const d = $('dialog', {}, $('form', { method: 'dialog' }, $('h2', {}, 'Save this sound on the FM-1'), $('label', {}, 'Over scene', where), $('label', {}, 'Name', nm),
    $('p', { className: 'small' }, 'The scene that was there is gone. The sound dips for a moment while the FM-1 writes.'),
    $('div', { className: 'row' }, $('button', { value: 'no', className: 'plain' }, 'Cancel'), $('button', { value: 'yes' }, 'Save'))));
  ui.body.append(d); ui.dialog = d;
  where.onchange = () => { nm.value = scenes[where.value]; };
  d.onclose = async () => {
    if (d.returnValue !== 'yes') return;
    const i = +where.value;
    try { await gz.saveScene(i, nm.value.trim()); say(`Saving over scene ${i + 1}…`); setTimeout(async () => { try { scenes = await gz.scenes(); names(); say(`Saved as scene ${i + 1}, ${scenes[i]}.`); } catch (e) { lost(e); } }, 1200); } catch (e) { say(e.message, true); }
  };
  return () => { where.replaceChildren(...scenes.map((n, i) => $('option', { value: i }, `${i + 1} ${n}`))); where.value = state ? state.scene : 0; nm.value = scenes[where.value]; d.returnValue = ''; ui.body.append(d); d.showModal(); };
}
function names() { ui.scenes.forEach((b, i) => { b.textContent = `${i + 1} ${scenes[i]}`; }); }
/* without an FM-1 the page is for reading */
function lock() { root.toggleAttribute('data-off', !live); ui.body.querySelectorAll('input, select, button').forEach(e => { if (!ui.dialog || !ui.dialog.contains(e)) e.disabled = !live; }); }

/* ---- following the FM-1 ---- */
let timer = 0;
const hidden = () => !document.body.classList.contains('gz-on') || document.hidden;
async function follow() {
  clearTimeout(timer);
  if (!live) return;
  if (!hidden()) {
    try {
      state = await gz.state();
      ui.levels.forEach((m, i) => { m.style.transform = `scaleX(${state.levels[i]})`; });
      ui.steps.forEach((e, i) => e.classList.toggle('gz-now', i === state.run)); const some = values[by('prog.chords').at];
      ui.chords.forEach((e, i) => e.classList.toggle('gz-now', !!some && i === state.prog));
      ui.scenes.forEach((b, i) => b.setAttribute('aria-pressed', i === state.scene));
      ui.hits.forEach((r, d) => r.forEach((b, i) => b.classList.toggle('gz-at', i === state.hitAt[d])));
      ui.undo.disabled = !state.canUndo && !state.canRedo; ui.undo.textContent = state.canRedo ? 'Redo' : 'Undo';
      ui.punches.forEach((b, i) => b.setAttribute('aria-pressed', !!(state.punch >> i & 1)));
      if (state.hash !== seen && !waiting.size && dragging === null) {
        await gz.read();
        if (!waiting.size && dragging === null) { const was = values; values = Int16Array.from(gz.values); for (let p = 0; p < values.length; p++) if (values[p] !== was[p]) paint(p); seen = state.hash; }
      }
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
    live = true; waiting.clear(); stepNext = true; busy = false;
    build();
    was = true; ui.connect.hidden = true; say(`Connected: Hivegrind FM1 ${gz.version}. What you move is heard at once. A sound is only kept when you save it.`);
    follow();
  } catch (e) { say(e.message, true); }
  trying = false; ui.connect.disabled = false;
}
function lost(e) {
  if (!live) return;
  live = false; link.close(); clearTimeout(timer); waiting.clear();
  ui.connect.hidden = false; lock();
  if (ui.dialog && ui.dialog.open) ui.dialog.close('no');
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
document.getElementById('tab-install').onclick = () => { history.replaceState(null, '', '#install'); tab(); };
document.getElementById('tab-controls').onclick = () => { history.replaceState(null, '', '#controls'); tab(); };
addEventListener('hashchange', tab);
window.addEventListener('pagehide', () => { if (live) link.close(); });
spec = SNAP.controls; values = Int16Array.from(SNAP.values); scenes = SNAP.scenes;
shell(); build();
say('Not connected: this is how a new Hivegrind FM1 is set.');
tab();
