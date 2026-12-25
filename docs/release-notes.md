A 48-oscillator drone synth for the M-VAVE FM-1.

### New in 0.27.1

- Fixed: in SAVE, a tap on a scene's key could write over that scene at once. It takes the 0.7 s hold it should.
- Fixed: PANIC from a computer, the knob's big value, a progression held on a step, and the waits before saving could each
  end too soon.
- The Controls page fits one screen, explains every control, and is in the emulator too.

**Try it in the browser, no FM-1 needed:** https://bestchickcorea.github.io/hivegrind-fm1/emu/ ·
**Install:** https://bestchickcorea.github.io/hivegrind-fm1/install/ (back up your FM-1 first) ·
**Guide:** https://bestchickcorea.github.io/hivegrind-fm1/manual/

### What it does

- Eight drones of six oscillators each. Tap a key and a drone stays; hold it and it swells.
- Chords shared out over the drones, chord progressions, and a scale everything can keep to.
- Eight scenes that glide into each other, strikes, gaps, a runner, slow motion on every drone, and punch-in effects.
- Reverb with shimmer, a ping-pong echo you can freeze, chorus, a wavefolder, a resonant and a vowel filter.
- Seven color schemes and large print.
- Every control live from a web page, or from Claude with the desktop extension below.

### Files

- `hivegrind-fm1-0.27.1.fwsc`: the firmware, for the installer page, The Firmware Hub or M-Flasher.
- `hivegrind-fm1-0.27.1-app.bin`: the application on its own.
- `Hivegrind-FM1.mcpb`: the extension for the Claude desktop app.
- `licences.zip`, `compiler.txt`, `SHA256SUMS`: the licences, what built it, and each file's hash.

### Tested on an FM-1

- 0.27.1: installed and played, 42 % load with four drones on. What follows is 0.27, the same but for those fixes.
- 0.27: installed and played: all eight scenes with all eight drones on, both cores
  working, 43 to 47 % load, up to 50 % for a moment.
- Installed over M-VAVE's V15, over Evenkeel FM1 and over JIANT FM; left again for Subtract 101 and for Evenkeel FM1.

### Your saved scenes

Back up on the installer page before you update or change firmware. The FM-1's firmwares share one place for what they
save, so another firmware can write over your scenes.
