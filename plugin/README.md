# Hivegrind FM1, the plugin

The firmware as a VST3 (Mac, Windows, Linux) and an Audio Unit (Mac). It isn't a copy of the synth: it's the emulator's build of
the firmware, turned into C by [wasm2c](https://github.com/WebAssembly/wabt) so that any number of copies can run in one program.

| Path | What |
| --- | --- |
| `firmware/app.wasm` | The firmware, as `./build.sh` made it for the emulator. `build.sh` says when it's out of date |
| `tools/setup.sh`, `tools/generate.sh` | Fetch JUCE and WABT, each pinned; make `generated/`: the firmware in C and the list of parameters |
| `src/shim.*` | Every call into the firmware, guarded: a fault stops that copy and never the program |
| `src/Synth.*` | One synth: any sample rate, every control by number. No JUCE |
| `src/PluginProcessor.*`, `src/PluginEditor.*` | The plugin and its window |
| `tests/` | `synth_test`: the firmware there and back. `plugin_test`: notes, automation, tempo, projects, the panel |

On Linux, with Node, CMake, Ninja and JUCE's packages:

```sh
plugin/tools/setup.sh && plugin/tools/generate.sh
cmake -S plugin -B plugin/build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build plugin/build/linux --target HivegrindFM1_VST3 synth_test plugin_test
```

`.github/workflows/plugin.yml` builds and tests all of them, runs pluginval at its strictest and Apple's `auval`, and puts
the zips on the branch `plugin-builds`.

A parameter's name in a project is its control's key (`app/remote.inc`), and stays. The files here are MPL-2.0; the plugin
is built with JUCE under the AGPLv3, so the plugin as a whole is AGPL-3.0.
