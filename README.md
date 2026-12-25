<h1 align="center"><a href="https://bestchickcorea.github.io/hivegrind-fm1/emu/"><img src="docs/readme/banner.png" width="100%" alt="Hivegrind FM1: an M-VAVE FM-1 with all eight drones lit. 48 oscillators, 8 drones that hold themselves, one little FM-1. Click to play it in your browser."></a></h1>

<p align="center">
<a href="https://bestchickcorea.github.io/hivegrind-fm1/emu/"><img src="docs/readme/play.png" height="52" alt="Play it now"></a>&nbsp;
<a href="https://bestchickcorea.github.io/hivegrind-fm1/install/"><img src="docs/readme/install.png" height="52" alt="Install it"></a>&nbsp;
<a href="https://bestchickcorea.github.io/hivegrind-fm1/manual/"><img src="docs/readme/guide-button.png" height="52" alt="Read the guide"></a>
</p>

<p align="center"><b>Turn the M-VAVE FM-1 into a 48-oscillator drone synth.</b><br>
Tap a key and it stays. Stack eight of them, spread a chord across the lot, bend it slowly, and let the shimmer reverb bloom.</p>

<table>
<tr>
<td width="50%" valign="top">
<a href="https://bestchickcorea.github.io/hivegrind-fm1/emu/"><img src="docs/readme/emulator.jpg" alt="The emulator: the whole synth on a web page, playing Sunrise"></a>
<h3><a href="https://bestchickcorea.github.io/hivegrind-fm1/emu/">▶ Play the emulator</a></h3>
The real firmware, running in your browser. No FM-1 needed. Click the screen, then tap a white key.
</td>
<td width="50%" valign="top">
<a href="https://bestchickcorea.github.io/hivegrind-fm1/install/"><img src="docs/readme/installer.jpg" alt="The installer page: back up and install Hivegrind FM1"></a>
<h3><a href="https://bestchickcorea.github.io/hivegrind-fm1/install/">Install it on your FM-1</a></h3>
Over USB, from Chrome or Edge on a computer. Back up on the same page first. It can put the stock firmware back, too.
</td>
</tr>
<tr>
<td width="50%" valign="top">
<a href="https://bestchickcorea.github.io/hivegrind-fm1/install/#controls"><img src="docs/readme/controls.jpg" alt="The Controls page: eight colored drones, and sliders with a plain explanation under each"></a>
<h3><a href="https://bestchickcorea.github.io/hivegrind-fm1/install/#controls">Shape it from your computer</a></h3>
All 88 controls, each explained in plain words, live over USB. It's under the emulator too, so you can learn before you install.
</td>
<td width="50%" valign="top">
<a href="https://bestchickcorea.github.io/hivegrind-fm1/manual/"><img src="docs/readme/guide.jpg" alt="The guide, open at the quick start"></a>
<h3><a href="https://bestchickcorea.github.io/hivegrind-fm1/manual/">Read the guide</a></h3>
A quick start, then every page, chords, scenes, saving and MIDI.
</td>
</tr>
</table>

## What you can do with it

<img src="docs/readme/screens.png" width="100%" alt="Six of the synth's own screens: play eight drones, spread a chord, morph scenes, set it moving, step the filter, strike a rhythm">

- **Hold a huge sound with no hands.** Eight drones of six oscillators each, and every one keeps going until you tap it again.
- **Play one chord across all of them**, or write a progression and let it change by itself.
- **Move between eight scenes.** Tap one and the whole sound glides there. Save your own over them.
- **Give each drone its own motion**, or strike them as a rhythm, with gaps and a filter that steps.
- **Hold a black key to punch in** a freeze, a spin, a swarm or a drop of one or two octaves.
- **Finish it** with chorus, echo, reverb and shimmer.
- **Make it easy to see:** large print, and a choice of screen colors.
- **[Let Claude play it](https://github.com/BestChickCorea/hivegrind-fm1/releases/latest)**, with the add-on (`.mcpb`) that comes with each release.

## Before you install it

> [!IMPORTANT]
> **Back up your FM-1 first**, on the [installer page](https://bestchickcorea.github.io/hivegrind-fm1/install/). Hivegrind FM1 can't read another firmware's saves, and the FM-1's
> firmwares share one place for them, so changing firmware can lose what either one saved.

**0.27.1 is an early release.** It runs on a real FM-1, and it's at your own risk. It's unofficial: not made or endorsed by M-VAVE.
Prefer files? They're in the [latest release](https://github.com/BestChickCorea/hivegrind-fm1/releases/latest).

Built on [fm1-base](https://github.com/charlesvestal/fm1-base) with Julius Vitkauskas's
[pi32v2-llvm](https://github.com/jvitkauskas/pi32v2-llvm). MPL-2.0.

---

# For developers

`site/` has the built pages and the firmware package. `node tools/readme_pictures.mjs` redraws the pictures above from them.

Clone it with `--recursive`: fm1-base is a submodule.

## Build and test

    tests/run_tests.sh      # the hand-off on two threads, the engine, the panel in the host simulator
    ./build.sh              # build/site/: package, emulator, installer, guide
    tools/publish_pages.sh  # the web site, from site/, to the gh-pages branch

`FM1B_OPEN_TC` is pi32v2-llvm's `bin/` (built and tested with 23.1.8-4). `AC79_SDK` holds the three SDK files a package carries
(`base/tools/setup_toolchain.sh --only ac79-sdk` fetches them).

`APP_VERSION` in `app/app.h` is the one place for the version. `0.27.1` builds a release, with an identity of its own
(FM-1_488002701); `0.28-dev` builds a development version, and those all share FM-1_48800.

## Release

`git tag v0.27.1 && git push origin v0.27.1`: `.github/workflows/release.yml` builds that version on GitHub with the shared FM-1 builder
(`zvenson/fm1-build`), runs the tests, signs the files and publishes them. The tag must match `app/app.h`. `docs/release-notes.md` goes at
the top of it. `fmhub.json` is its card on [The Firmware Hub](https://thefirmwarehub.com/).

## Layout

| Path | What |
| --- | --- |
| `app/dsp/drone_engine.h` | The data structures, the lock-free hand-off, and who runs on which core |
| `app/dsp/drone_engine.c` | The control step, the oscillator kernel, the effects, the factory scenes |
| `app/remote.inc`, `web/control/` | Every control over USB: the FM-1's side, and the installer page's Controls tab. `words.js` has what each control is called and does, in plain words, and which part of the page it is in; `tests/page_test.mjs` tries the page in Chrome. The emulator has the same page under its synth (`tools/controls_page.py` puts it in both; `tests/emulator_test.mjs`) |
| `tools/hivegrind-mcp/` | The MCP server, for Claude and other assistants |
| `app/app.c`, `app.h`, `fm1.toml` | The app on fm1-base: panel, screen, MIDI, storage, the two cores |
| `app/controls.inc`, `scenes.inc`, `panel.inc`, `screen.inc` | app.c in parts: every control in one table; scenes and the note pages; keys, knobs and lights; the pictures |
| `app/themes.inc` | The screen's color schemes, and what their contrast must keep to |
| `web/emulator.html`, `web/landing.html`, `docs/guide.html`, `tools/` | The pages and what fills them in; `web/hive.css` has their colors |
| `base/` | fm1-base, a submodule, at the commit Subtract 101 uses |

## The controls

`PARAM` in `app/controls.inc` has every control once: its name, range, how it reads and what it belongs to (a drone, an oscillator, the
whole sound, a setting). `LAYOUT` says where each page puts them. Add a control there, not in a page.

## Where this departs from the build document

| The document | Here | Why |
| --- | --- | --- |
| Core 1 owns the audio and the I2S DMA | The audio interrupt is on CPU0 and hands CPU1 two of the four cluster pairs each block; CPU0 does the other two, waits, and does the effects | fm1-base's second core is a polled worker with no interrupts. The rule's purpose holds: nothing in the render blocks, draws, writes flash or allocates |
| Two cores, always | Falls back to one core, giving up oscillators if it must | Some FM-1s' second core misreads RAM (fm1-base and the fm1-dev wiki) |
| 44.1 kHz | Tuned for 44,117.647 Hz | The FM-1's measured rate |
| Q8.24 phase, 512-sample table | Q8.24 with 256.0 = one cycle; the index is `phase >> 23` | 512 samples need 9 index bits. The accumulator still wraps once a cycle |
| Control at 500 Hz on Core 0 | The same, as half the clusters on each 1 kHz tick | It shares its interrupt with the key scan, so each visit is short |
| Black keys C#1 .. C#3 | F#3 .. F#5, in the same order | The FM-1's keys run F3 to G5 |
| Pressure on every key | On the lowest 20 (F3 to C5) | The top seven have no analogue reading. Every pressure control sits on the lower 20 |
| 24-48 single-note MIDI slots | Not yet | For a later version |

## Load

Measured on an FM-1 with 0.27, CPU0's render as the screen shows it, on two cores, all eight drones on:

| Scene | Load |
| --- | --- |
| Sunrise | 44 % |
| Buzz Hive | 47 % |
| Cathedral | 43 % |
| Gamelan Fog | 44 % |
| Sub Temple | 50 %, then 46 % |
| Vowel Choir | 47 % |
| Rust Belt | 50 %, then 45 % |
| Undertow | 50 %, then 46 % |

The reverb (`fx_room`) is an eight-line feedback delay network at half the rate, in 36 KB; the shimmer reads its tail back at another speed
and feeds it in again.
