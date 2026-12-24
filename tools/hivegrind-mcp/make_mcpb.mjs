// SPDX-License-Identifier: MPL-2.0
// Hivegrind-FM1.mcpb's folder, the Claude desktop extension, before packing (build.sh installs its packages and zips it):
//   node make_mcpb.mjs OUT ICON.png
import { mkdirSync, copyFileSync, writeFileSync, readFileSync, rmSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
const here = fileURLToPath(new URL('.', import.meta.url)), [out, icon] = process.argv.slice(2);
if (!out || !icon) { console.error('node make_mcpb.mjs OUT ICON.png'); process.exit(1); }
rmSync(out, { recursive: true, force: true });
const S = out + '/server/tools/hivegrind-mcp/', W = out + '/server/web/control/';
mkdirSync(S, { recursive: true }); mkdirSync(W, { recursive: true });
for (const f of ['server.mjs', 'reference.mjs', 'package.json']) copyFileSync(here + f, S + f);
for (const f of ['gz.js', 'package.json']) copyFileSync(here + '../../web/control/' + f, W + f);
copyFileSync(icon, out + '/icon.png'); copyFileSync(here + '../../LICENSE', out + '/LICENSE');
writeFileSync(out + '/THIRD-PARTY-NOTICES.txt', `Hivegrind FM1's MCP server (MPL-2.0, see LICENSE) carries these packages for USB MIDI, each under its own licence,
whose text is beside it in node_modules:
  @julusian/midi (MIT), with RtMidi (Copyright (c) 2003-2023 Gary P. Scavone, MIT-style)
  node-addon-api (MIT), pkg-prebuilds (MIT), tslib (0BSD)
The source: https://github.com/BestChickCorea/hivegrind-fm1 (tools/hivegrind-mcp).
`);
const pkg = JSON.parse(readFileSync(here + 'package.json', 'utf8'));
writeFileSync(out + '/package.json', JSON.stringify({ name: pkg.name, version: pkg.version, private: true, type: 'module', dependencies: pkg.dependencies }, null, 2) + '\n');
const tools = JSON.parse(execFileSync(process.execPath, [here + 'server.mjs', '--tools'], { encoding: 'utf8' })).map(({ name, description }) => ({ name, description }));
writeFileSync(out + '/manifest.json', JSON.stringify({
  manifest_version: '0.3', name: 'hivegrind-fm1', display_name: 'Hivegrind FM1', version: pkg.version,
  description: 'Lets Claude play and shape the drones of an M-VAVE FM-1 running Hivegrind FM1, live over USB.',
  long_description: 'With the FM-1 plugged in over USB (running Hivegrind FM1 0.19 or later), Claude can start and stop drones, put chords in them, set scales and progressions, change any control by name, play a line over the top, and take back its last change. Changes are heard at once, and a scene is only saved when you ask.\n\nOn Windows, close the installer page while Claude works with the FM-1: one program at a time can use its MIDI port.',
  author: { name: 'BestChickCorea' }, repository: { type: 'git', url: 'https://github.com/BestChickCorea/hivegrind-fm1' }, license: 'MPL-2.0', icon: 'icon.png',
  server: { type: 'node', entry_point: 'server/tools/hivegrind-mcp/server.mjs', mcp_config: { command: 'node', args: ['${__dirname}/server/tools/hivegrind-mcp/server.mjs'], env: {} } },
  tools, keywords: ['synthesizer', 'drone', 'FM-1', 'MIDI', 'sound design'],
  compatibility: { platforms: ['darwin', 'win32'], runtimes: { node: '>=20.0.0' } },
}, null, 2) + '\n');
console.log(`${out}: ${tools.length} tools`);
