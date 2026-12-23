# GGGZZZ

A 48-oscillator drone synthesizer firmware for the M-VAVE FM-1, on [fm1-base](https://github.com/charlesvestal/fm1-base),
built with Julius Vitkauskas's [pi32v2-llvm](https://github.com/jvitkauskas/pi32v2-llvm). Unofficial: not made or
endorsed by M-VAVE. MPL-2.0.

**Play it in your browser: https://bestchickcorea.github.io/gggzzz-fm1/**

**Status: 0.13-dev. Not yet run on a real FM-1.**

`site/` has the emulator, the installer (Chrome or Edge), the guide and the firmware package: download the pages and open them in a
browser. Until this has run on real hardware, install it only with a backup of the FM-1, and at your own risk.

Clone it with `--recursive`: fm1-base is a submodule.

## Build and test

    tests/run_tests.sh      # the hand-off on two threads, the engine, the panel in the host simulator
    ./build.sh              # build/site/: package, emulator, installer, guide
    tools/publish_pages.sh  # the web site, from site/, to the gh-pages branch

`FM1B_OPEN_TC` is pi32v2-llvm's `bin/` (built and tested with 23.1.8-4). `AC79_SDK` holds the three SDK files a package carries
(`base/tools/setup_toolchain.sh --only ac79-sdk` fetches them).

## Layout

| Path | What |
| --- | --- |
| `app/dsp/drone_engine.h` | The data structures, the lock-free hand-off, and who runs on which core |
| `app/dsp/drone_engine.c` | The control step, the oscillator kernel, the effects, the factory scenes |
| `app/app.c`, `app.h`, `fm1.toml` | The app on fm1-base: panel, screen, MIDI, storage, the two cores |
| `web/emulator.html`, `docs/guide.html`, `tools/` | The pages and what fills them in |
| `base/` | fm1-base, a submodule, at the commit Subtract 101 uses |

## The controls

`PARAM` in `app/app.c` has every control once: its name, range, how it reads and what it belongs to (a drone, an oscillator, the
whole sound, a setting). `LAYOUT` says where each page puts them. Add a control there, not in a page.

## Where this departs from the build document

| The document | Here | Why |
| --- | --- | --- |
| Core 1 owns the audio and the I2S DMA | The audio interrupt is on CPU0 and hands CPU1 three of the four cluster pairs each block; CPU0 does the last pair and the effects | fm1-base's second core is a polled worker with no interrupts. The rule's purpose holds: nothing in the render blocks, draws, writes flash or allocates |
| Two cores, always | Falls back to one core, giving up oscillators if it must | Some FM-1s' second core misreads RAM (fm1-base and the fm1-dev wiki) |
| 44.1 kHz | Tuned for 44,117.647 Hz | The FM-1's measured rate |
| Q8.24 phase, 512-sample table | Q8.24 with 256.0 = one cycle; the index is `phase >> 23` | 512 samples need 9 index bits. The accumulator still wraps once a cycle |
| Control at 500 Hz on Core 0 | The same, as half the clusters on each 1 kHz tick | It shares its interrupt with the key scan, so each visit is short |
| Black keys C#1 .. C#3 | F#3 .. F#5, in the same order | The FM-1's keys run F3 to G5 |
| Pressure on every key | On the lowest 20 (F3 to C5) | The top seven have no analogue reading. Every pressure control sits on the lower 20 |
| 24-48 single-note MIDI slots | Not yet | Left for after the first hardware test |

## Load (estimated, not measured)

From the compiled loops and the instruction costs in pi32v2-isa's `docs/LLVM.md`: about 90 cycles an oscillator a sample, of the
8,160 a core has at 360 MHz. That is roughly 40 % of CPU1 (36 oscillators), about 30 % of CPU0 (12 and the effects), and
75-80 % on one core alone. The screen's top right shows the real figure for CPU0's render.
