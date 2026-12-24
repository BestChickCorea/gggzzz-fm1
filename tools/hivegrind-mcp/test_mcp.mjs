// SPDX-License-Identifier: MPL-2.0
// Every tool, over the real protocol, against the firmware itself:  node test_mcp.mjs [app.wasm]
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
const here = new URL('.', import.meta.url).pathname, wasm = process.argv.slice(2).find(x => x[0] !== '-') || here + '../../app/build/emu/app.wasm';
const p = spawn(process.execPath, [here + 'server.mjs', '--sim', wasm], { stdio: ['pipe', 'pipe', 'inherit'] });
const wait = new Map(); let id = 0, ok = 0, bad = 0;
createInterface({ input: p.stdout }).on('line', s => { const m = JSON.parse(s); wait.get(m.id)?.(m); });
const rpc = (method, params) => new Promise(r => { const i = ++id; wait.set(i, r); p.stdin.write(JSON.stringify({ jsonrpc: '2.0', id: i, method, params }) + '\n'); });
const used = new Set();
async function tool(name, args, want, fails = false) {
  used.add(name);
  const r = (await rpc('tools/call', { name, arguments: args })).result, t = r.content[0].text, good = !!r.isError === fails && want.test(t);
  good ? ok++ : (bad++, console.log(`FAIL ${name} ${JSON.stringify(args)}\n  ${t}\n  not ${want}`));
  if (process.argv.includes('-v')) console.log(`> ${name} ${JSON.stringify(args)}\n${t}\n`);
  return t;
}
const init = await rpc('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'test', version: '1' } });
init.result.serverInfo.name === 'hivegrind' ? ok++ : bad++;
const { tools } = (await rpc('tools/list')).result;
await tool('reference', {}, /eight drones/); await tool('reference', { topic: 'recipes' }, /Darker/);
await tool('fm1_status', {}, /No drone is on/);
await tool('describe_sound', {}, /filter\.cutoff = \d+%/);
await tool('list_parameters', { search: 'reverb' }, /reverb\.decay \[one for all\].*0\.4 S to 30\.0 S/);
await tool('list_parameters', { search: 'osc', drone: 2 }, /osc\.pan .*6: /);
await tool('list_parameters', { search: 'zebra' }, /Groups: drone/);
await tool('sound_drones', { on: [1, 2, 3], off: 'all' }, /Sounding: 1, 2, 3\./);
await tool('sound_drones', {}, /Say which/, true);
await tool('strike_drones', { drone: 1 }, /strike\.amount is 0%/, true);
await tool('set_parameters', { changes: [{ name: 'strike.amount', drone: [6, 7], value: '100%' }, { name: 'strike.decay', drone: 6, value: '3 s' }, { name: 'strike.steps', drone: 6, value: 'X--X----' }, { name: 'strike.steps', drone: 7, value: [2, 5] }, { name: 'strike.loop', drone: 6, value: 5 }] }, /-> (2\.9|3\.\d) S[^]*-> X--X----[^]*-> -X--X---[^]*-> 5/);
await tool('strike_drones', { drone: [1, 6] }, /Struck drone 6[^]*Not 1/); await tool('reference', { topic: 'strikes' }, /music box/);
await tool('set_parameters', { changes: [{ name: 'filter.cutoff', value: '40%' }, { name: 'drone.wave_a', drone: 'all', value: 'saw' }, { name: 'reverb.decay', value: '12 s' }, { name: 'osc.pan', drone: 1, oscillator: [1, 2], value: 'L 30' }, { name: 'runner.cutoff', step: 3, value: 50 }] }, /cutoff: \d+% -> 40%[^]*drone 8\): .* -> SAW[^]*-> (11\.9|12\.\d) S[^]*oscillator 2\): .* -> L 30[^]*step 3\): 0% -> \+50%/);
await tool('set_parameters', { changes: [{ name: 'drone.cross_fm', drone: 'all', value: 30 }] }, /drone 2/);
await tool('set_parameters', { changes: [{ name: 'drone.cross_fm', drone: 3, value: 30 }] }, /only 2, 4, 6 and 8/, true);
await tool('set_parameters', { changes: [{ name: 'drone.volume', value: 30 }] }, /give "drone"/, true);
await tool('set_parameters', { changes: [{ name: 'cutof', value: 30 }, { name: 'reverb.mix', value: 1 }] }, /no "cutof"/, true);
await tool('set_parameters', { changes: [{ name: 'reverb size', value: 30 }] }, /Did you mean reverb\.mix/, true);
await tool('set_parameters', { changes: [{ name: 'reverb.mix', value: 900 }] }, /-> 100%[^]*set to the end/);
await tool('undo', {}, /Taken back/); await tool('list_parameters', { search: 'reverb.mix' }, /= (?!100)\d+%/); await tool('undo', {}, /Put back/);
await tool('list_parameters', { search: 'reverb.mix' }, /= 100%/);
await tool('play_chord', { chord: 'Cm7' }, /all eight drones to C3 MIN7/); await tool('play_chord', { chord: 'F#2 sus4', drone: 4, voicing: 'OPEN' }, /drone 4 to F#2 SUS4/);
await tool('play_chord', { chord: 'C5' }, /C3 FIFTH/); await tool('play_chord', { chord: 'D4 min9' }, /D4 MIN9/); await tool('play_chord', { chord: 'E2' }, /E2 MAJOR/);
await tool('play_chord', { chord: 'Bb', octave: 2 }, /A#2 MAJOR/); await tool('play_chord', { chord: 'C zebra' }, /isn't one of/, true);
await tool('set_scale', { scale: 'dorian', key: 'Eb', snap: true }, /D# DORIAN, the notes .*move into it/); await tool('set_scale', { scale: 'HIRAJOSHI', key: 'A' }, /A HIRAJOSHI, the notes C E F A B\./); await tool('set_scale', { notes: 'C D Eb G' }, /the notes C D D# G/); await tool('set_scale', { scale: 'OFF' }, /off/);
await tool('set_progression', { chords: ['Am', 'F', 'C', 'G7'], each_lasts: '16 STEPS', glide: '40%', speed: 60 }, /4 chords: A3 MINOR, F3 MAJOR, C3 MAJOR, G3 DOM7; each lasts 16 STEPS at 60 BPM/);
await tool('fm1_status', {}, /4 chords, on chord/); await tool('set_progression', { chords: [] }, /off/);
await tool('play_solo', { drone: 3, notes: [{ note: 'G4', seconds: 1 }, { note: 'rest', seconds: 0.5 }, { note: 'C5', seconds: 1 }] }, /Played 3 notes/); await tool('play_solo', { drone: 9, notes: [] }, /1 to 8/, true);
await tool('punch_in', { effect: 'Freeze', seconds: 1 }, /let go/); await tool('mutate', {}, /Mutated/);
await tool('save_scene', { scene: 5, name: 'Night bus' }, /scene 5, NIGHT BUS\. SUB TEMPLE was/); await tool('list_scenes', {}, /5 NIGHT BUS/);
await tool('recall_scene', { scene: 1 }, /Gliding to 1 SUNRISE/); await tool('recall_scene', { scene: 12 }, /1 to 8/, true);
await tool('panic', {}, /off/); await tool('fm1_status', {}, /No drone is on/);
for (const t of tools) if (!used.has(t.name)) { bad++; console.log(`FAIL ${t.name} isn't tested`); }
console.log(`MCP server: ${tools.length} tools, ${ok} checks passed, ${bad} failed`);
p.stdin.end(); process.exitCode = bad ? 1 : 0;
