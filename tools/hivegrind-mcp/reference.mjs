// SPDX-License-Identifier: MPL-2.0
// What the controls do to the sound, for an assistant that can't hear it. Topics of the "reference" tool.
export const REFERENCE = {
  overview: `Hivegrind FM1 is a drone synth: eight drones, six oscillators each. A drone that is on keeps sounding. Nothing sounds until drones are on (sound_drones). Everything glides, so a change to roots or a new scene takes a few seconds to arrive.
drone.* motion.* fade.* belong to one drone (say which: 1 to 8, a list, or "all"). osc.* belong to one oscillator (1 to 6) of a drone. runner.* have eight steps, prog.root and prog.chord eight chords. Everything else is one control for the whole sound.
Good first moves: play_chord for harmony, filter.cutoff for dark or bright, drone.volume to balance, reverb.mix and reverb.decay for size, motion.* and sweep.* for life.`,
  drones: `drone.root: its note. Low roots (C1 to C2) for the floor, C3 to C5 for the body, above for air.
drone.table: how its six oscillators are tuned to the root: SUPERSAW (all on the root, detuned), SUB STACK (octaves below and fifths), OVERTONES, JUST MAJ9, 7-LIMIT MIN7, PYTHAGOREAN (fifths), UNDERTONES, GAMELAN (inharmonic, bell-like). drone.spread: how far they go that way; 0% is unison. A chord put in a drone (play_chord) replaces the table's tuning with the chord's notes, in osc.offset and osc.fine.
drone.wave_a, wave_b, morph: two waves and the blend. SINE and TRIANGLE are soft; SAW, SQUARE and SUPER bright and need the filter; ORGAN and VOCAL sit between.
drone.cross_fm and drone.ring (drones 2, 4, 6 and 8 only) take the drone before (1, 3, 5, 7) as their modulator, which must be on: a little is grit, a lot is metal.
drone.width: the oscillators' stereo spread. fade.in and fade.out: how a drone comes and goes.`,
  motion: `motion.* is each drone's own slow wave: motion.rate (0.01 to 8 Hz; under 0.1 Hz is a drift, over 4 a tremble), to_morph, to_pan, to_level, to_pitch say how much it moves each. sound.all_motion scales all of them.
sweep.* is one slow wave for the whole sound, to the cutoff, resonance, buzz fold and vowel.
runner.* is eight steps, in time (clock.speed), that push the cutoff, resonance, buzz fold (percent up or down) and pitch (steps of the scale, or semitones without one). runner.smooth slides between steps. runner.steps shortens the loop; runner.each_lasts slows it.
gaps.* mutes the drones in turn: gaps.depth how deep, gaps.pattern in which order (PUMP: all together, like a sidechain), gaps.length how long each sounds, gaps.swell softens the edges.`,
  strikes: `A strike makes a drone hit like a bell, a pluck or a pulse: up in a few milliseconds, then down over strike.decay (0.05 to 12 s, to silence).
strike.amount: how much of the drone is the strike. 100%: silent between hits. 50%: a steady drone with an accent on it. 0%: off, a plain drone.
strike.steps: which of eight steps it is hit on, as "X--X--X-" or "1 4 7". They follow clock.speed (or a MIDI clock). strike.loop: how many steps before it comes round, 1 to 8; strike.each_lasts slows it. Give each drone its own loop (5, 7, 8) and the pattern takes minutes to repeat: a music box.
The first time a drone's strike.amount goes up from 0 it is switched on, with one hit on the step of its own number. Only drones that are on are hit by the clock. strike_drones hits any of them once, on or not, if its strike.amount is over 0. play_solo on a struck drone plays each note as a strike: melodies on bells.
The fades don't touch strikes: switched off, a drone rings out. motion.to_level still works on top; leave it at 0% for clean hits.
Bells: SINE waves, GAMELAN or OVERTONES table with spread 60%+, decay 2 to 6 s, high roots. Plucks: SAW or SUPER, decay 0.3 to 0.8 s. A heartbeat or pistons: a low drone, decay 0.2 to 0.5 s, buzz fold up. Long reverb behind all of them.`,
  tone: `filter.cutoff is the main dark or bright. filter.resonance peaks there. filter.vowel turns it into a voice.
sound.buzz_fold is a wavefolder: harmonics and edge; pull the cutoff down with it. sound.tension detunes or tightens the partials. sound.drift is slow random detune in cents.
fx.chorus thickens; fx.echo with fx.echo_time and fx.grain is a ping-pong echo. reverb.mix, reverb.decay (0.4 to 30 s), reverb.tone (low: dark). reverb.shimmer feeds the reverb back transposed, by reverb.shimmer_notes: OCTAVE is the classic, FIFTH and OCT+5TH organ-like, DOWN dark, UP+DOWN both.
The FM-1 works harder with reverb and shimmer up; fm1_status says how busy it is.`,
  harmony: `play_chord puts a chord into every drone (or one) and glides there. chord.each_gets: CHORD gives each drone the whole chord on its six oscillators; 1 NOTE spreads the chord's notes across the drones. chord.tuning PURE uses just intervals, which stand still; EQUAL beats slowly.
set_scale holds everything to a scale: chords become the scale's own, the runner's pitch counts in its notes, the solo plays in it. snap: true also moves the drones that sound outside it.
set_progression makes the drones walk through up to eight chords by themselves, each lasting a number of steps of clock.speed. Slow is the point: at 60 BPM, 32 STEPS is about eight seconds or more. Chords in a scale are fitted to it unless scale.chords is FREE.`,
  playing: `play_solo plays a line on one drone over the others; solo.others ducks them, solo.glide slides between notes, solo.release lets go slowly. Long notes suit it: half a second or more.
punch_in holds one of the FM-1's performance effects for a few seconds: Cross-FM, Ring, -1 Oct, -2 Oct, Swarm, Filter, Freeze, Spin, Sag.
recall_scene glides to a saved scene (setup.scene_time says how long) and replaces what is sounding, unsaved changes included; undo goes back, until something else is changed.`,
  recipes: `Darker: filter.cutoff down 15 to 25%, reverb.tone down, waves to SINE or TRIANGLE, roots an octave down on some drones.
Warmer: cutoff 35 to 55%, resonance low, sound.drift 5 to 8 cents, fx.chorus 30 to 50%, some SAW morphed in.
Cathedral: reverb.mix 60%+, decay 12 to 20 s, shimmer 30 to 50% OCTAVE, fades 5 S or more, tone 50%.
Menacing: low roots a semitone or a DIM apart, buzz_fold 30 to 60% with cutoff 30%, sweep.to_cutoff 30% at 0.03 Hz, cross_fm on 2 and 4.
Music box: drones 4 to 8 on SINE with GAMELAN or OVERTONES, strike.amount 100%, decay 2 to 4 s, loops of 5, 7 and 8 with one or two hits each, clock.speed 80 to 140, a scale set, over one quiet low drone. See strikes.
Alive but still: motion rates all different and under 0.1 Hz, small to_pan and to_morph amounts, sweep.to_cutoff 15%.
Machine: a low drone, buzz_fold up, strike.amount 100%, decay 0.3 s, steps "X---X---"; a second one off the beat.
Pulsing: gaps.depth 60 to 100%, PUMP or UP, gaps.swell 40%, clock.speed 60 to 90.`,
};
