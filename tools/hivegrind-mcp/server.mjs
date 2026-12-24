#!/usr/bin/env node
// SPDX-License-Identifier: MPL-2.0
// Hivegrind FM1 on an M-VAVE FM-1, for an assistant: a Model Context Protocol server (stdio, JSON-RPC, one message a line).
//   node server.mjs                    the FM-1 on USB
//   node server.mjs --sim app.wasm     the firmware itself in its place (app/build/emu/app.wasm), for tests
// The messages, the values and how they read are web/control/gz.js, the installer page's own.
import { createInterface } from 'node:readline';
import { readFileSync } from 'node:fs';
import { Gz, text, parse, noteNumber, noteName, NOTES, PUNCHES, SCOPES } from '../../web/control/gz.js';
import { REFERENCE } from './reference.mjs';

const VERSION = JSON.parse(readFileSync(new URL('./package.json', import.meta.url), 'utf8')).version;
const simAt = process.argv.indexOf('--sim');
const wait = ms => (gz && gz.link.run ? (gz.link.run(ms), Promise.resolve()) : new Promise(r => setTimeout(r, ms)));

/* ---- the FM-1 ---- */
let gz = null;
async function usbLinks() {
  let midi;
  try { const m = await import('@julusian/midi'); midi = m.default ?? m; } catch (e) { throw new Error(`USB MIDI isn't installed: run "npm install" in tools/hivegrind-mcp (${e.message}).`); }
  const probe = (K) => { const p = new K(), n = Array.from({ length: p.getPortCount() }, (_, i) => p.getPortName(i)); p.destroy?.(); return n; };
  const ins = probe(midi.Input), outs = probe(midi.Output), bare = s => s.replace(/\s+\d+$/, '').toLowerCase();
  const like = s => /hivegrind/i.test(s) ? 0 : /fm-?1|usb-?midi/i.test(s) ? 1 : 9;
  return ins.map((name, i) => ({ name, i, o: outs.findIndex(o => o === name) >= 0 ? outs.indexOf(name) : outs.findIndex(o => bare(o) === bare(name)) }))
    .filter(p => p.o >= 0 && like(p.name) < 9 && !/bluetooth/i.test(p.name)).sort((a, b) => like(a.name) - like(b.name))
    .map(p => () => {
      const input = new midi.Input(), output = new midi.Output();
      const link = { onmessage: null, send: d => output.sendMessage(d), close() { try { input.closePort(); output.closePort(); input.destroy?.(); output.destroy?.(); } catch (_) { /* unplugged */ } } };
      input.ignoreTypes(false, true, true);
      input.on('message', (_, d) => { if (d[0] === 0xF0 && link.onmessage) link.onmessage(d); });
      input.openPort(p.i); output.openPort(p.o);
      return link;
    });
}
async function fm1() {
  if (gz && !gz.lost) { try { await gz.read(); return gz; } catch (_) { /* gone: look again */ } }
  if (gz) { gz.link.close(); gz = null; }
  const links = simAt > 0 ? [(await import('./sim.mjs')).simLink.bind(null, process.argv[simAt + 1])] : await usbLinks();
  let why = '';
  for (const make of links) {
    let link = null;
    try { link = make(); gz = await new Gz(link).open(); return gz; } catch (e) { why = e.message; link?.close(); gz = null; }
  }
  throw new Error(links.length ? `The FM-1 is there but Hivegrind FM1's controls didn't answer (${why}). It needs Hivegrind FM1 0.19 or later, and on Windows no other program using its MIDI port (close the installer page).` : 'No FM-1 running Hivegrind FM1 found on USB. Is it plugged in and switched on?');
}

/* ---- words ---- */
const PLACE = { drone: 'drone', oscillator: 'drone and oscillator', step: 'step', chord: 'step (which chord)' };
const list = x => Array.isArray(x) ? x : [x];
function places(c, ch) {
  const range = (x, n, what) => {
    if (x === undefined || x === null) throw new Error(`${c.key} belongs to one ${what}: give "${what}", 1 to ${n}, a list, or "all".`);
    if (x === 'all') return Array.from({ length: n }, (_, i) => i);
    return list(x).map(v => { if (!Number.isInteger(+v) || +v < 1 || +v > n) throw new Error(`${what} ${v}: they go from 1 to ${n}.`); return v - 1; });
  };
  switch (SCOPES[c.scope]) {
    case 'one': return [[0, 0]];
    case 'drone': return range(ch.drone, 8, 'drone').map(a => [a, 0]);
    case 'oscillator': { const o = range(ch.oscillator, 6, 'oscillator'); return range(ch.drone, 8, 'drone').flatMap(a => o.map(b => [a, b])); }
    default: return range(ch.step, 8, 'step').map(b => [0, b]);
  }
}
const where = (c, a, b) => c.scope === 1 ? ` (drone ${a + 1})` : c.scope === 2 ? ` (drone ${a + 1}, oscillator ${b + 1})` : c.scope > 2 ? ` (step ${b + 1})` : '';
function find(k) {
  const c = gz.byKey.get(String(k).trim().toLowerCase());
  if (c) return c;
  const w = String(k).toLowerCase().split(/[^a-z0-9]+/).filter(Boolean);
  const near = gz.controls.filter(q => w.some(x => x.length > 2 && (q.key + ' ' + q.label.toLowerCase()).includes(x))).map(q => q.key).slice(0, 8);
  throw new Error(`There is no "${k}".${near.length ? ' Did you mean ' + near.join(', ') + '?' : ' list_parameters has them all.'}`);
}
const range = c => c.choices ? c.choices.join(', ') : c.format === 16 ? 'notes, as "C D E G"' : c.format === 17 ? 'steps, as "X--X--X-", "1 4 7", none or all' : `${text(c, c.lo)} to ${text(c, c.hi)}`;
function shown(c, a, b) {
  const v = gz.get(c, a, b);
  return c.format === 16 ? NOTES.filter((_, i) => v >> i & 1).join(' ') : text(c, v);
}
function values(c) {
  const every = Array.from({ length: c.a * c.b }, (_, i) => c.pairs && !(i & 1) ? '-' : shown(c, Math.floor(i / c.b), i % c.b));
  const one = every.every(v => v === every[0]);
  if (c.a * c.b === 1 || one) return every[0] + (one && c.a * c.b > 1 ? ' in all' : '');
  return c.scope === 2 ? '(set per oscillator)' : every.map((v, i) => `${i + 1}: ${v}`).join(', ');
}
/* "Cm7", "F#3 minor"; G7, C5 and D9 are chords, not octaves */
const chordOf = x => {
  const o = typeof x === 'object' && x ? x : (() => { const m = /^\s*([A-Ga-g][#b]?(?:[0-8](?=\s+[a-zA-Z\d])|[0-46](?=\s*$))?)\s*(.*)$/.exec(String(x)); if (!m) throw new Error(`"${x}" isn't a chord (Cm7, F# minor, or { "root": "C3", "chord": "MIN7" }).`); return { root: m[1], chord: m[2] }; })();
  const kinds = gz.byKey.get('prog.chord'), t = String(o.chord ?? '').trim();
  const alias = { '': 'MAJOR', M: 'MAJOR', maj: 'MAJOR', m: 'MINOR', min: 'MINOR', '-': 'MINOR', 5: 'FIFTH', 7: 'DOM7', dom: 'DOM7', maj7: 'MAJ7', M7: 'MAJ7', m7: 'MIN7', min7: 'MIN7', 9: 'ADD9', m9: 'MIN9', M9: 'MAJ9', dim: 'DIM', '°': 'DIM', sus: 'SUS4', octave: 'OCTAVES' };
  const kind = parse({ ...kinds, key: 'chord' }, alias[t] ?? alias[t.toLowerCase()] ?? t).value, n = noteNumber(o.root);
  if (!n) throw new Error(`"${o.root}" isn't a note.`);
  return { pc: n.pc, st: n.st, kind };
};
async function change(sets) { await gz.set(sets); await gz.read(); }

/* ---- the tools ---- */
const n18 = { type: 'integer', minimum: 1, maximum: 8 };
const which = (n, what) => ({ description: `${what}: 1 to ${n}, a list, or "all"`, anyOf: [{ type: 'integer', minimum: 1, maximum: n }, { type: 'array', items: { type: 'integer', minimum: 1, maximum: n } }, { type: 'string', enum: ['all'] }] });
const any = { anyOf: [{ type: 'string' }, { type: 'number' }, { type: 'boolean' }, { type: 'array', items: { type: 'string' } }] };
const TOOLS = [
  { name: 'fm1_status', title: 'What the FM-1 is doing', read: true,
    description: 'What Hivegrind FM1 is doing now: the scene, whether it has unsaved changes, which drones sound and on what notes, scale, progression, and how busy the FM-1 is.', props: {},
    async run() {
      const s = await gz.state(), names = await gz.scenes(), on = [...Array(8).keys()].filter(d => gz.get('drone.on', d));
      return [`Hivegrind FM1 ${gz.version}. Scene ${s.scene + 1}, ${names[s.scene]}${s.halfway ? ' (halfway to another)' : ''}${s.dirty ? ', changed and not saved' : ''}.`,
        on.length ? `Sounding: ${on.map(d => `drone ${d + 1} on ${gz.text('drone.root', d)}`).join(', ')}.` : 'No drone is on: it is silent (sound_drones starts them).',
        `Scale: ${gz.text('scale.kind') === 'OFF' ? 'off' : `${gz.text('scale.key')} ${gz.text('scale.kind')}`}. Progression: ${gz.get('prog.chords') ? `${gz.text('prog.chords')} chords, on chord ${s.prog + 1}` : 'off'}. ${s.solo ? `Drone ${s.solo} is being soloed. ` : ''}Tempo ${gz.text('clock.speed')}${s.midiClock ? ' (following MIDI clock)' : ''}.`,
        `The FM-1 is ${s.load}% busy${s.light ? ', and has left out some oscillators to keep up' : ''}.`].join('\n');
    } },
  { name: 'describe_sound', title: 'The whole sound in words', read: true,
    description: 'Every control and its value now, grouped. Read it before changing a sound.', props: {},
    async run() {
      const g = new Map();
      for (const c of gz.controls) { const k = c.key.split('.')[0]; if (!g.has(k)) g.set(k, []); g.get(k).push(`  ${c.key} = ${values(c)}`); }
      return [...g].map(([k, v]) => `${k}\n${v.join('\n')}`).join('\n');
    } },
  { name: 'list_parameters', title: 'Controls, ranges and choices', read: true,
    description: 'The controls set_parameters takes: name, what it belongs to, value now, range or choices. Give "search" for some of them (a group such as reverb, or a word).',
    props: { search: { type: 'string' }, drone: { ...n18, description: 'also this drone\'s six oscillators, one by one' } },
    async run({ search, drone }) {
      const w = (search || '').toLowerCase(), hit = gz.controls.filter(c => !w || c.key.includes(w) || c.label.toLowerCase().includes(w));
      if (!hit.length) return `Nothing has "${search}" in its name. Groups: ${[...new Set(gz.controls.map(c => c.key.split('.')[0]))].join(', ')}.`;
      return hit.map(c => `${c.key} [${PLACE[SCOPES[c.scope]] ? 'needs ' + PLACE[SCOPES[c.scope]] : 'one for all'}] = ${c.scope === 2 && drone ? Array.from({ length: 6 }, (_, b) => `${b + 1}: ${shown(c, drone - 1, b)}`).join(', ') : values(c)}; ${range(c)}${c.pairs ? '; drones 2, 4, 6, 8 only' : ''}`).join('\n');
    } },
  { name: 'set_parameters', title: 'Change controls',
    description: 'Changes one or more controls, heard at once. All of them are one change for undo, which holds only the last; the answer says what each was before. Values in the units list_parameters shows: "55%", "4.5 s", "C#3", "SAW", true. Drone controls need "drone", oscillator ones "oscillator" too, runner and progression ones "step".',
    props: { changes: { type: 'array', minItems: 1, items: { type: 'object', properties: { name: { type: 'string', description: 'as in list_parameters, such as filter.cutoff or drone.root' }, value: any, drone: which(8, 'which drone'), oscillator: which(6, 'which oscillator'), step: which(8, 'which step or chord') }, required: ['name', 'value'] } } }, need: ['changes'],
    async run({ changes }) {
      const sets = [], notes = [];
      for (const ch of changes) {
        const c = find(ch.name);
        for (const [a, b] of places(c, ch)) {
          if (c.pairs && !(a & 1)) { if (ch.drone !== 'all') notes.push(`${c.key}: drone ${a + 1} doesn't take this; only 2, 4, 6 and 8 do.`); continue; }
          const p = parse(c, ch.value, gz.get(c, a, b));
          if (p.clamped) notes.push(`${c.key} goes from ${range(c)}: set to the end.`);
          sets.push({ c, a, b, value: p.value });
        }
      }
      if (!sets.length) throw new Error(notes.join(' ') || 'Nothing to change.');
      const before = sets.map(s => shown(s.c, s.a, s.b));
      await change(sets);
      return [...sets.map((s, i) => `${s.c.key}${where(s.c, s.a, s.b)}: ${before[i]} -> ${shown(s.c, s.a, s.b)}`), ...new Set(notes)].join('\n');
    } },
  { name: 'sound_drones', title: 'Start and stop drones',
    description: 'Starts or stops drones; each fades in and out by its own fade times.', props: { on: which(8, 'drones to start'), off: which(8, 'drones to stop') },
    async run({ on, off }) {
      const c = gz.byKey.get('drone.on'), sets = [];
      for (const [x, v] of [[off, 0], [on, 1]]) if (x !== undefined) for (const [a] of places(c, { drone: x })) sets.push({ c, a, b: 0, value: v });
      if (!sets.length) throw new Error('Say which drones: "on", "off" or both.');
      await change(sets);
      const now = [...Array(8).keys()].filter(d => gz.get(c, d)).map(d => d + 1);
      return now.length ? `Sounding: ${now.join(', ')}.` : 'All off, fading out.';
    } },
  { name: 'strike_drones', title: 'Hit drones once',
    description: 'Strikes one or more drones now, like a bell: up at once, then down over strike.decay. For drones with strike.amount over 0. To have the clock do it, set strike.steps (see reference strikes).', props: { drone: which(8, 'which drones') }, need: ['drone'],
    async run({ drone }) {
      const c = gz.byKey.get('strike.amount'); if (!c) throw new Error('Strikes need Hivegrind FM1 0.20 or later on the FM-1.');
      const all = places(c, { drone }).map(([a]) => a), dull = all.filter(a => !gz.get(c, a)).map(a => a + 1), hit = all.filter(a => gz.get(c, a));
      if (!hit.length) throw new Error(`Drone ${dull.join(', ')}: strike.amount is 0%, so a strike does nothing. Set it first (100% is all strike).`);
      await gz.strike(hit);
      return `Struck ${hit.map(a => `drone ${a + 1} (${gz.text('drone.root', a)}, ${gz.text('strike.decay', a)})`).join(', ')}.${dull.length ? ` Not ${dull.join(', ')}: strike.amount is 0% there.` : ''}`;
    } },
  { name: 'play_chord', title: 'Put a chord in the drones',
    description: 'Glides the drones to a chord: all eight, or one, which it starts; with none sounding it starts the first five. "chord" as Cm7, F# minor or D sus2.',
    props: { chord: { type: 'string' }, octave: { type: 'integer', minimum: 0, maximum: 7, description: 'the root\'s octave (default 3)' }, voicing: { type: 'string', enum: ['CLOSE', 'OPEN', 'DRONE'] }, drone: { ...n18, description: 'only this drone' } }, need: ['chord'],
    async run({ chord, octave, voicing, drone }) {
      const k = chordOf(chord), st = octave !== undefined || k.st === null ? k.pc + 12 * ((octave ?? 3) - 4) : k.st;
      await gz.act('chord', st + 64, k.kind, ['CLOSE', 'OPEN', 'DRONE'].indexOf(voicing ?? 'CLOSE'), drone ?? 0);
      const s = gz.text('scale.kind') !== 'OFF';
      return `Gliding ${drone ? 'drone ' + drone : 'all eight drones'} to ${noteName(st)} ${gz.byKey.get('prog.chord').choices[k.kind]} over ${gz.text('chord.glide')}.${s ? ` The scale (${gz.text('scale.key')} ${gz.text('scale.kind')}) is on, so its notes are the scale's.` : ''}`;
    } },
  { name: 'set_scale', title: 'Hold everything to a scale',
    description: 'Sets the scale and key that chords, the runner and the solo keep to; "OFF" for none; or your own "notes".',
    props: { scale: { type: 'string', description: 'such as MINOR, DORIAN, HIRAJOSHI, or OFF' }, key: { type: 'string', description: 'C to B' }, notes: { type: 'string', description: 'instead of a scale: "C D Eb G"' }, snap: { type: 'boolean', description: 'also move the drones that sound outside it into it' } },
    async run({ scale, key, notes, snap }) {
      const sets = [], add = (k, x) => { const c = gz.byKey.get(k); sets.push({ c, a: 0, b: 0, value: parse(c, x).value }); };
      if (key) add('scale.key', key.replace(/^\s*([A-Ga-g])b/, (_, n) => NOTES[noteNumber(n + 'b').pc]));
      if (notes) add('scale.notes', notes); else if (scale) add('scale.kind', scale);
      if (!sets.length && !snap) throw new Error('Give a scale, a key or notes.');
      if (sets.length) await change(sets);
      if (snap) await gz.act('snap');
      return `Scale: ${gz.text('scale.kind') === 'OFF' ? 'off' : `${gz.text('scale.key')} ${gz.text('scale.kind')}, the notes ${shown(gz.byKey.get('scale.notes'), 0, 0)}`}.${snap ? ' The drones move into it.' : ''}`;
    } },
  { name: 'set_progression', title: 'Chords the drones move through',
    description: 'Up to eight chords the drones move through by themselves, round and round. No chords: it stops.',
    props: { chords: { type: 'array', maxItems: 8, items: { type: 'string' }, description: 'such as ["Am", "F", "C", "G"]' }, octave: { type: 'integer', minimum: 2, maximum: 5, description: 'where the roots are, unless a chord says (default 3)' }, each_lasts: { type: 'string', description: 'such as "16 STEPS"' }, glide: any, voicing: { type: 'string', enum: ['CLOSE', 'OPEN', 'DRONE'] }, speed: { ...any, description: 'the clock, in BPM (the runner and gaps share it)' } }, need: ['chords'],
    async run({ chords, octave, each_lasts, glide, voicing, speed }) {
      const sets = [], add = (k, value, b = 0) => sets.push({ c: gz.byKey.get(k), a: 0, b, value }), word = (k, x) => x !== undefined && add(k, parse(gz.byKey.get(k), x).value);
      chords.forEach((x, i) => { const k = chordOf(x); add('prog.root', k.st ?? k.pc + 12 * ((octave ?? 3) - 4), i); add('prog.chord', k.kind, i); });
      word('prog.each_lasts', each_lasts); word('prog.glide', glide); word('prog.voicing', voicing); word('clock.speed', speed);
      add('prog.chords', chords.length);
      await change(sets);
      return chords.length ? `${chords.length} chords: ${chords.map((_, i) => `${gz.text('prog.root', 0, i)} ${gz.text('prog.chord', 0, i)}`).join(', ')}; each lasts ${gz.text('prog.each_lasts')} at ${gz.text('clock.speed')}.` : 'The progression is off.';
    } },
  { name: 'play_solo', title: 'Play a line over the drones',
    description: 'Plays a melody on one drone while the others go on, for the person to hear, then lets go. Up to 60 seconds.',
    props: { drone: n18, notes: { type: 'array', minItems: 1, maxItems: 64, items: { type: 'object', properties: { note: { type: 'string', description: 'such as G4; "rest" for silence' }, seconds: { type: 'number', minimum: 0.05, maximum: 20 }, pressure: { type: 'integer', minimum: 0, maximum: 127 } }, required: ['note', 'seconds'] } } }, need: ['drone', 'notes'],
    async run({ drone, notes }) {
      const line = notes.map(q => { if (/^rest$/i.test(q.note)) return { ...q, st: null }; const n = noteNumber(q.note); if (!n || n.st === null) throw new Error(`"${q.note}" isn't a note with an octave, such as G4.`); if (n.st < -48 || n.st > 48) throw new Error(`${q.note} is out of reach: C0 to C8.`); return { ...q, st: n.st }; });
      const all = line.reduce((t, q) => t + q.seconds, 0);
      if (all > 60) throw new Error(`That is ${Math.round(all)} seconds; 60 at most.`);
      try { for (const q of line) { await gz.act('solo', drone, q.st === null ? 127 : q.st + 64, q.pressure ?? 80); await wait(q.seconds * 1000); } await gz.act('solo', drone, 127, 0); await wait(1500); } finally { if (gz && !gz.lost) await gz.act('solo', 0, 127, 0); }
      return `Played ${line.length} notes on drone ${drone}, ${Math.round(all * 10) / 10} seconds${gz.text('scale.kind') === 'OFF' ? '' : ', kept to the scale'}. Ask the person how it sounded.`;
    } },
  { name: 'punch_in', title: 'Hold a performance effect',
    description: 'Holds one of the black keys\' effects for a while, then lets go.', props: { effect: { type: 'string', enum: PUNCHES }, seconds: { type: 'number', minimum: 0.1, maximum: 30 }, amount: { type: 'integer', minimum: 1, maximum: 100, description: 'percent (default 80)' } }, need: ['effect', 'seconds'],
    async run({ effect, seconds, amount = 80 }) {
      const i = PUNCHES.indexOf(effect); if (i < 0) throw new Error(`Effects: ${PUNCHES.join(', ')}.`);
      await gz.act('punch', i, Math.max(1, Math.round(amount * 1.27))); try { await wait(seconds * 1000); } finally { await gz.act('punch', i, 0); }
      return `${effect}, ${seconds} seconds, and let go.`;
    } },
  { name: 'undo', title: 'Take back the last change', description: 'Takes back the last change, or puts it back if it was just taken back. It holds one change only: each set_parameters, chord, scene or mutate is one, and a later one replaces it.', props: {},
    async run() { const s = await gz.state(); if (!s.canUndo && !s.canRedo) return 'There is nothing to take back.'; await gz.act(s.canRedo ? 'redo' : 'undo'); return s.canRedo ? 'Put back.' : 'Taken back. undo again puts it back.'; } },
  { name: 'mutate', title: 'Nudge everything at random', description: 'Changes the whole sound a little at random. undo takes back the last one only.', props: {}, async run() { await gz.act('mutate'); return 'Mutated a little. undo takes it back.'; } },
  { name: 'panic', title: 'Silence', description: 'Fades every drone out now and lets go of everything held.', props: {}, async run() { await gz.act('panic'); return 'Every drone is off.'; } },
  { name: 'list_scenes', title: 'The eight scenes', read: true, description: 'The names of the eight saved scenes.', props: {}, async run() { const s = await gz.state(); return (await gz.scenes()).map((n, i) => `${i + 1} ${n}${i === s.scene ? ` (this one${s.dirty ? ', changed' : ''})` : ''}`).join('\n'); } },
  { name: 'recall_scene', title: 'Go to a scene', description: 'Glides to a saved scene, replacing what sounds, unsaved changes included. undo goes back, until something else is changed.', props: { scene: n18 }, need: ['scene'],
    async run({ scene }) { const was = (await gz.state()).dirty; await gz.act('scene', scene - 1); return `Gliding to ${scene} ${(await gz.scenes())[scene - 1]} over ${gz.text('setup.scene_time')}.${was ? ' The sound before it was not saved: undo goes back to it, until something else is changed.' : ''}`; } },
  { name: 'save_scene', title: 'Save over a scene', destroy: true,
    description: 'Saves the sound over one of the eight scenes, for good. Only when the person asked to save, and to that scene; the sound dips for a moment.', props: { scene: n18, name: { type: 'string', maxLength: 11, description: 'letters, digits and spaces; the old name stays without it' } }, need: ['scene'],
    async run({ scene, name }) { const was = (await gz.scenes())[scene - 1]; await gz.saveScene(scene - 1, name); await wait(1200); return `Saved as scene ${scene}, ${(await gz.scenes())[scene - 1]}. ${was} was there before and is gone.`; } },
  { name: 'reference', title: 'How the controls shape the sound', read: true, off: true, description: `Notes on what the controls do to the sound, and recipes. Topics: ${Object.keys(REFERENCE).join(', ')}.`, props: { topic: { type: 'string', enum: Object.keys(REFERENCE) } },
    async run({ topic = 'overview' }) { if (!REFERENCE[topic]) throw new Error(`Topics: ${Object.keys(REFERENCE).join(', ')}.`); return REFERENCE[topic]; } },
];
export const toolList = () => TOOLS.map(t => ({ name: t.name, title: t.title, description: t.description, inputSchema: { type: 'object', properties: t.props, ...(t.need ? { required: t.need } : {}), additionalProperties: false },
  annotations: { title: t.title, readOnlyHint: !!t.read, destructiveHint: !!t.destroy, openWorldHint: false } }));

/* ---- JSON-RPC ---- */
const INSTRUCTIONS = 'Hivegrind FM1 is a drone synth on an M-VAVE FM-1, plugged in over USB. Changes are heard at once; you can\'t hear them, so make a change, say what it should do, and ask. Read fm1_status first, and reference (overview, recipes) before shaping a sound. undo takes back only the last change, so put changes that belong together in one set_parameters, and before leaving an unsaved sound (fm1_status says) for a scene, ask. Never save a scene unless the person asks.';
const out = m => process.stdout.write(JSON.stringify({ jsonrpc: '2.0', ...m }) + '\n');
let chain = Promise.resolve();
async function call(id, { name, arguments: args = {} }) {
  const t = TOOLS.find(x => x.name === name);
  if (!t) return out({ id, error: { code: -32602, message: `No tool "${name}"` } });
  try {
    for (const k of t.need || []) if (args[k] === undefined) throw new Error(`"${k}" is missing.`);
    if (args.drone !== undefined && t.props.drone === n18 || args.scene !== undefined) { const v = args.scene ?? args.drone; if (!Number.isInteger(v) || v < 1 || v > 8) throw new Error('They go from 1 to 8.'); }
    if (!t.off) await fm1();
    out({ id, result: { content: [{ type: 'text', text: await t.run(args) }] } });
  } catch (e) { out({ id, result: { content: [{ type: 'text', text: e.message }], isError: true } }); }
}
function serve() {
  createInterface({ input: process.stdin }).on('line', s => {
    if (!s.trim()) return;
    let m; try { m = JSON.parse(s); } catch (_) { return out({ id: null, error: { code: -32700, message: 'Not JSON' } }); }
    if (m.id === undefined) return;                            /* (a notification) */
    if (m.method === 'initialize') return out({ id: m.id, result: { protocolVersion: m.params?.protocolVersion ?? '2025-06-18', capabilities: { tools: {} }, serverInfo: { name: 'hivegrind', title: 'Hivegrind FM1 on the FM-1', version: VERSION }, instructions: INSTRUCTIONS } });
    if (m.method === 'ping') return out({ id: m.id, result: {} });
    if (m.method === 'tools/list') return out({ id: m.id, result: { tools: toolList() } });
    if (m.method === 'tools/call') { chain = chain.then(() => call(m.id, m.params || {})); return; }   /* one at a time: it is one instrument */
    out({ id: m.id, error: { code: -32601, message: `No method ${m.method}` } });
  }).on('close', () => chain.then(() => { if (gz) gz.link.close(); process.exit(0); }));
}
if (!process.argv.includes('--tools')) serve(); else console.log(JSON.stringify(toolList()));
