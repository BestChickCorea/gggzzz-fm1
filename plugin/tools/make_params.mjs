// SPDX-License-Identifier: MPL-2.0
// The plugin's list of parameters, from the firmware's own list of controls (app/remote.inc, asked through gz.js) and
// the Controls page's words for them.     node plugin/tools/make_params.mjs OUT.inc [app.wasm]
import { writeFileSync } from 'node:fs';
import { Gz } from '../../web/control/gz.js';
import { WORDS } from '../../web/control/words.js';
import { simLink } from '../../tools/hivegrind-mcp/sim.mjs';
const wasm = process.argv[3] || new URL('../firmware/app.wasm', import.meta.url).pathname;
const gz = await new Gz(simLink(wasm)).open();
const q = s => JSON.stringify(s);
/* a name that says where it is by itself, as a DAW lists them all in one line each */
const PLACE = { drone: 'Drone #', motion: 'Drone # Motion', fade: 'Drone #', strike: 'Drone # Strike', osc: 'Drone # Voice @', filter: '', sound: '', fx: '', reverb: 'Reverb',
  sweep: 'Sweep', clock: 'Clock', gaps: 'Gaps', runner: 'Runner', prog: 'Progression', scale: 'Scale', chord: 'Chord', solo: 'Solo', setup: 'Settings' };
const GROUP = { drone: 0, motion: 0, fade: 0, strike: 0, osc: 0, filter: 1, sound: 1, fx: 2, reverb: 2, sweep: 3, clock: 3, gaps: 3, runner: 4, prog: 5, scale: 6, chord: 6, solo: 7, setup: 8 };
const names = new Set(), rows = [], specs = [];
for (const c of gz.controls) {
  const part = c.key.split('.')[0], word = (WORDS[c.key] || [c.label])[0];
  if (!(part in PLACE)) throw new Error(`${c.key}: give "${part}" a place in make_params.mjs`);
  specs.push(`{${q(c.key)}, ${c.scope}, ${c.format}, ${c.lo}, ${c.hi}, ${c.pairs ? 1 : 0}, ${GROUP[part]}, ${q((c.choices || []).join('\n'))}},`);
  for (let a = 0; a < c.a; a++) for (let b = 0; b < c.b; b++) {
    let place = PLACE[part].replace('#', a + 1).replace('@', b + 1);
    const step = c.scope >= 3 ? ` ${b + 1}` : '';
    let name = (c.key === 'reverb.mix' ? word : `${place} ${word}`).trim() + step;
    if (part === 'gaps' && word === 'Gaps') name = 'Gaps Depth';
    if (part === 'scale' && word === 'Scale') name = 'Scale';
    if (part === 'strike' && word === 'Strike') name = `Drone ${a + 1} Strike Amount`;
    if (names.has(name)) throw new Error(`two parameters are called ${name}`);
    names.add(name);
    const id = c.key + (c.scope === 1 ? `.${a + 1}` : c.scope === 2 ? `.${a + 1}.${b + 1}` : c.scope >= 3 ? `.${b + 1}` : '');
    rows.push(`{${q(id)}, ${q(name)}, ${c.i}, ${a}, ${b}, ${gz.get(c, a, b)}},`);
  }
}
const scenes = await gz.scenes();
writeFileSync(process.argv[2], `/* made by plugin/tools/make_params.mjs from the firmware: don't edit */
#define HIVE_FW_VERSION ${q(gz.version)}
static const Spec SPECS[] = {
${specs.join('\n')}
};
static const Place PLACES[] = {
${rows.join('\n')}
};
static const char *const FACTORY_SCENES[8] = {${scenes.map(q).join(', ')}};
`);
console.log(`${process.argv[2]}: Hivegrind FM1 ${gz.version}, ${specs.length} controls, ${rows.length} parameters`);
process.exit(0);
