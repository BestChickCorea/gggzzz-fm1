# Hivegrind FM1: an MCP server

Lets an assistant (Claude, or any app that speaks the Model Context Protocol) play and shape the drones on an M-VAVE
FM-1, live over USB: "put a slow A minor under this", "darker, and let it breathe", "walk through Am, F, C, G".

The FM-1 needs **Hivegrind FM1 0.19 or later**.

## Set up

**Claude desktop app:** download [Hivegrind-FM1.mcpb](https://bestchickcorea.github.io/hivegrind-fm1/claude/Hivegrind-FM1.mcpb),
double-click it and choose Install. Plug the FM-1 in, then ask "What's the FM-1 playing?"

**By hand** (Node.js 20 or later): in this folder, `npm install`, then add a stdio server that runs
`node /full/path/to/tools/hivegrind-mcp/server.mjs`. For Claude Code:
`claude mcp add hivegrind -- node /full/path/to/tools/hivegrind-mcp/server.mjs`.

On Windows only one program can use the FM-1's MIDI port: close the installer page while the assistant works. On a Mac
they share it.

## Tools

| Tool | |
| --- | --- |
| `fm1_status`, `describe_sound`, `list_parameters` | what is sounding; every value; every control with its range |
| `set_parameters` | any controls by name, in the units shown, several at once as one change |
| `sound_drones`, `strike_drones`, `panic` | start and stop drones; hit them once; silence |
| `play_chord`, `set_scale`, `set_progression` | harmony |
| `play_solo`, `punch_in`, `mutate` | playing |
| `list_scenes`, `recall_scene`, `save_scene` | the eight scenes; saving only when asked |
| `undo` | takes back the last change; again puts it back |
| `reference` | what the controls do to the sound, and recipes |

## How it works

The FM-1 describes its own controls (`app/remote.inc`: their names, ranges, choices and values), so this can't drift
from the firmware. `web/control/gz.js` holds the messages; the installer page's Controls tab uses the same file.

`node test_mcp.mjs` runs every tool against the firmware itself, built for the emulator (`./build.sh` first).
`node server.mjs --sim ../../app/build/emu/app.wasm` serves that instead of an FM-1.
