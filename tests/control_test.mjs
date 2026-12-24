// SPDX-License-Identifier: MPL-2.0
// The controls over USB, against the firmware itself (app/build/emu/app.wasm: tools/build.py app --web).
//   node tests/control_test.mjs [app.wasm]
import { Gz, text, parse, FORMAT } from '../web/control/gz.js';
import { readFileSync, writeFileSync, existsSync } from 'node:fs';
import { WORDS, CHOICES, PARTS, NEEDS, MAIN, placed, inScene } from '../web/control/words.js';
import { simLink } from '../tools/hivegrind-mcp/sim.mjs';
let ok = 0, bad = 0;
const is = (what, a, b) => { if (JSON.stringify(a) === JSON.stringify(b)) ok++; else { bad++; console.log(`FAIL ${what}: ${JSON.stringify(a)}, not ${JSON.stringify(b)}`); } };
const yes = (what, a) => is(what, !!a, true);
const sim = simLink(process.argv.slice(2).find(x => !x.startsWith('--')) || new URL('../app/build/emu/app.wasm', import.meta.url).pathname);
const gz = await new Gz(sim).open();
const c = k => gz.byKey.get(k);

/* controls.json, what the page shows without an FM-1 and the MCP server's reference: as this firmware says (--write makes it) */
const file = new URL('../web/control/controls.json', import.meta.url), now = JSON.stringify({ controls: gz.controls, values: Array.from(gz.values), scenes: await gz.scenes() }) + '\n';
if (process.argv.includes('--write')) { writeFileSync(file, now); console.log('web/control/controls.json written'); process.exit(0); }
yes('web/control/controls.json is this firmware\'s (node tests/control_test.mjs --write)', existsSync(file) && readFileSync(file, 'utf8') === now);

is('keys are one of a kind', gz.byKey.size, gz.controls.length);
is('values', gz.values.length, gz.controls.reduce((n, q) => n + q.a * q.b, 0));
for (const q of gz.controls) for (let a = 0; a < q.a; a++) for (let b = 0; b < q.b; b++) { const v = gz.get(q, a, b); yes(`${q.key} in range: ${v}`, v >= q.lo && v <= q.hi); }

/* the page's words (web/control/words.js): every control has some and a place, and none is of a control that's gone */
for (const q of gz.controls) { yes(`${q.key} has words`, WORDS[q.key] && WORDS[q.key][1].length > 10); yes(`${q.key} has a place on the page`, placed.has(q.key)); }
for (const k of [...Object.keys(WORDS), ...placed, ...MAIN, ...NEEDS.flatMap(n => [...n.keys, ...n.any])]) yes(`${k} is a control`, gz.byKey.has(k));
for (const [k, o] of Object.entries(CHOICES)) is(`${k}: every choice explained`, c(k).choices.filter(x => !(x in o)), []);
is('a part of the page is one of a kind', new Set(PARTS.map(p => p.id)).size, PARTS.length);
/* what the page takes a scene to hold, against the firmware: a change to it is one to save */
for (const q of gz.controls) { await gz.act('scene', 1); sim.run(50); const v = gz.get(q, q.pairs ? 1 : 0); await gz.set([{ c: q, a: q.pairs ? 1 : 0, value: v }]); is(`${q.key} in a scene`, (await gz.state()).dirty, inScene(q)); }
await gz.act('scene', 0); sim.run(9000); await gz.read();

/* every value reads as the panel writes it (this copy against the firmware's), and reads back */
for (const q of gz.controls) {
  if (q.format === FORMAT.NOTES) continue;
  let wrong = 0, back = 0;
  for (let v = q.lo; v <= q.hi; v += q.hi - q.lo > 2000 ? 7 : 1) {
    const there = await gz.textThere(q, v), here = text(q, v);
    if (there !== here && !wrong++) console.log(`FAIL ${q.key} ${v}: "${here}", the panel "${there}"`);
    const p = parse(q, here).value;
    if (text(q, p) !== here && !back++) console.log(`FAIL ${q.key} ${v}: "${here}" reads back as ${p} "${text(q, p)}"`);
  }
  is(`${q.key} reads as on the panel`, wrong, 0); is(`${q.key} reads back`, back, 0);
}

/* every control, everywhere it is: set to its ends and to the middle, it is that, and nothing else of its kind moved */
const free = q => !['scale.kind', 'scale.key', 'scale.notes', 'scale.chords', 'chord.tuning', 'chord.each_gets', 'chord.glide', 'prog.chords'].includes(q.key);
await gz.set([{ c: c('scale.kind'), value: 0 }, { c: c('prog.chords'), value: 0 }]);
for (const q of gz.controls.filter(free)) {
  let off = 0, moved = 0;
  for (let a = 0; a < q.a; a++) for (let b = 0; b < q.b; b++) for (const v of [q.lo, q.hi, (q.lo + q.hi) >> 1]) {
    await gz.read();
    const was = Array.from(gz.values.slice(q.at, q.at + q.a * q.b));
    const [got] = await gz.set([{ c: q, a, b, value: v }]);
    await gz.read();
    const want = q.pairs && !(a & 1) ? was[a * q.b + b] : v;
    if (got !== want || gz.get(q, a, b) !== want) { if (!off++) console.log(`  ${q.key} ${a} ${b}: ${v} became ${got}, reads ${gz.get(q, a, b)}`); }
    was[a * q.b + b] = got;
    if (JSON.stringify(was) !== JSON.stringify(Array.from(gz.values.slice(q.at, q.at + q.a * q.b)))) { if (!moved++) console.log(`  ${q.key} ${a} ${b} moved others`); }
  }
  is(`${q.key} sets`, off, 0); is(`${q.key} moves nothing else`, moved, 0);
}
is('beyond the range stops at it', await gz.set([{ c: c('reverb.mix'), value: 5000 }]), [127]);

/* the hash follows a change, and is itself again when that is put back */
await gz.set([{ c: c('reverb.mix'), value: 10 }]);
const h0 = (await gz.state()).hash;
await gz.set([{ c: c('reverb.mix'), value: 90 }]); yes('the hash follows a change', (await gz.state()).hash !== h0);
await gz.set([{ c: c('reverb.mix'), value: 10 }]); is('and back', (await gz.state()).hash, h0);
/* undo: one change, there and back */
await gz.set([{ c: c('reverb.mix'), value: 90 }, { c: c('reverb.tone'), value: 20 }]); yes('can undo', (await gz.state()).canUndo);
await gz.act('undo'); await gz.read(); is('undo takes the whole change back', gz.get('reverb.mix'), 10); is('and the state is as it was', (await gz.state()).hash, h0);
yes('then can redo, not undo', (await gz.state()).canRedo && !(await gz.state()).canUndo);
await gz.act('undo'); await gz.read(); is('(undo again does nothing)', gz.get('reverb.mix'), 10);
await gz.act('redo'); await gz.read(); is('redo', gz.get('reverb.mix'), 90);
await gz.set([{ c: c('reverb.mix'), value: 30 }]); await gz.set([{ c: c('reverb.mix'), value: 50 }], false); await gz.act('undo'); await gz.read(); is('a drag is one change', gz.get('reverb.mix'), 90);

/* scenes */
is('scene names', (await gz.scenes()).length, 8);
await gz.act('scene', 2); sim.run(9000); is('a scene', (await gz.state()).scene, 2); await gz.read();
await gz.set([...Array(8)].map((_, a) => ({ c: c('drone.on'), a, value: 1 }))); sim.run(6000);
yes('sounds', sim.peak > 0.01);
const cut = gz.get('filter.cutoff');
await gz.set([{ c: c('filter.cutoff'), value: 33 }]); yes('changed, not saved', (await gz.state()).dirty);
await gz.saveScene(2, 'glass bee'); sim.run(1500);
is('its new name', (await gz.scenes())[2], 'GLASS BEE'); is('saved', (await gz.state()).dirty, false);
await gz.act('scene', 1); sim.run(9000); await gz.act('scene', 2); sim.run(9000); await gz.read();
is('and back', gz.get('filter.cutoff'), 33); yes('(it was another)', cut !== 33);

/* the rest of what it does */
await gz.act('chord', 64 - 12, 2, 0, 0); sim.run(3000); await gz.read(); is('a chord: drone 1 on its root', gz.text('drone.root', 0).slice(0, 1), 'C');
const roots = [...Array(8)].map((_, a) => gz.get('drone.root', a)); yes('a chord: its notes in the oscillators', new Set([...Array(6)].map((_, b) => gz.get('osc.offset', 0, b) % 12)).size > 1);
await gz.act('chord', 64 - 5, 1, 0, 3); sim.run(3000); await gz.read(); is('a chord in one drone leaves the others', [...Array(8)].map((_, a) => a === 2 ? 0 : gz.get('drone.root', a)), roots.map((r, a) => a === 2 ? 0 : r));
await gz.set([{ c: c('scale.kind'), value: parse(c('scale.kind'), 'minor').value }, { c: c('scale.key'), value: 2 }]);
await gz.act('snap'); sim.run(1500); await gz.read();
yes('snapped to D minor', [...Array(8)].every((_, a) => [2, 4, 5, 7, 9, 10, 0].includes((Math.round(gz.get('drone.root', a) / 100) + 1200) % 12)));
await gz.set([{ c: c('scale.notes'), value: parse(c('scale.notes'), 'C E G').value }]); is('its own notes', gz.get('scale.notes'), 0x91);
await gz.read(); is('make the scale OWN', gz.text('scale.kind'), c('scale.kind').choices.at(-1));
/* the notes are the notes, whatever the key: as they read, as they're set, and as they play */
for (const [kind, key, notes] of [['HIRAJOSHI', 'A', 'A B C E F'], ['MAJOR', 'D', 'D E F# G A B C#'], ['MINOR', 'B', 'B C# D E F# G A']]) {
  await gz.set([{ c: c('scale.key'), value: parse(c('scale.key'), key).value }, { c: c('scale.kind'), value: parse(c('scale.kind'), kind).value }]); await gz.read();
  is(`${key} ${kind}`, gz.get('scale.notes'), parse(c('scale.notes'), notes).value);
}
await gz.set([{ c: c('scale.key'), value: 9 }]);
for (const n of ['A B C E F', 'D# G', 'C']) {
  const want = parse(c('scale.notes'), n).value; is(`${n} set in A`, await gz.set([{ c: c('scale.notes'), value: want }]), [want]);
  await gz.set([...Array(8)].map((_, a) => ({ c: c('drone.root'), a, value: (a * 5 - 20) * 100 }))); await gz.act('snap'); sim.run(1500); await gz.read();
  yes(`${n}: what plays is in it`, [...Array(8)].every((_, a) => want >> ((Math.round(gz.get('drone.root', a) / 100) + 1200) % 12) & 1));
}
await gz.act('solo', 3, 64 + 7, 100); sim.run(200); is('solo', (await gz.state()).solo, 3); await gz.act('solo', 0, 127, 0); is('solo off', (await gz.state()).solo, 0);
await gz.act('punch', 0, 100); yes('a punch-in held', (await gz.state()).punch & 1); await gz.act('punch', 0, 0); is('let go', (await gz.state()).punch, 0);
await gz.set([...Array(8)].map((_, a) => ({ c: c('strike.amount'), a, value: a === 4 ? 127 : 0 }))); await gz.set([{ c: c('drone.on'), a: 4, value: 0 }, { c: c('strike.decay'), a: 4, value: 79 }]); sim.run(9000);
await gz.strike([4]); sim.run(30); yes('a drone that is off is struck', (await gz.state()).levels[4] > 0.5); sim.run(3000); is('and rings out', (await gz.state()).levels[4], 0); is('where its loop is', (await gz.state()).hitAt.length, 8);
await gz.act('mutate'); await gz.act('copy', 0, 8); await gz.read();
for (const k of ['motion.rate', 'motion.shape', 'motion.to_pan']) is(`${k} copied to all`, new Set([...Array(8)].map((_, a) => gz.get(k, a))).size, 1);
await gz.set([{ c: c('osc.pan'), a: 1, b: 1, value: 40 }]); await gz.act('reset', 1, 6); await gz.read(); is('oscillators reset', gz.get('osc.pan', 1, 1), 0);
await gz.act('panic'); sim.run(3000); is('panic: all quiet', (await gz.state()).levels.every(v => v < 0.02), true);
await gz.read(); is('and off', [...Array(8)].every((_, a) => !gz.get('drone.on', a)), true);
await gz.set([{ c: c('drone.on'), a: 0, value: 1 }]); sim.peak = 0; sim.run(6000); yes('and on again', sim.peak > 0.01);
let e = ''; try { await gz.act('scene', 9); } catch (x) { e = x.message; } yes('nonsense is refused', e);
e = ''; try { await gz.ask(99); } catch (x) { e = x.message; } yes('an unknown message is answered', /understand/.test(e));

/* what a person writes */
const P = (k, x, now) => text(c(k), parse(c(k), x, now).value);
is('C#3', P('drone.root', 'C#3'), 'C#3'); is('Bb2', P('drone.root', 'Bb2'), 'A#2'); is('no octave: the nearest', P('drone.root', 'B', -1200), 'B2');
is('50%', P('reverb.mix', '50%'), '50%'); is('50', P('reverb.mix', 50), '50%'); is('L 20', P('osc.pan', 'L 20'), 'L 20'); is('left 20', P('osc.pan', 'left 20'), 'L 20');
is('a choice', P('scale.kind', 'Minor'), 'MINOR'); is('on', P('drone.on', true), 'ON');
is('hits', P('strike.steps', '1 4 7'), 'X--X--X-'); is('hits drawn', P('strike.steps', 'x..x'), 'X--X----'); is('a ring', P('strike.decay', '1.5 s'), '1.5 S'); is('in ms', P('strike.decay', '300 ms').slice(0, 3), '0.3');
yes('too much is said', parse(c('reverb.mix'), 150).clamped); is('and the end taken', P('reverb.mix', 150), '100%');
for (const [k, x] of [['reverb.mix', 'lots'], ['scale.kind', 'zebra'], ['drone.root', 'H9'], ['strike.steps', '9']]) { e = ''; try { parse(c(k), x); } catch (y) { e = y.message; } yes(`${x} is refused`, e); }
console.log(`controls over USB: ${ok} checks passed, ${bad} failed`);
process.exit(bad ? 1 : 0);
