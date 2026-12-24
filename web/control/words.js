// SPDX-License-Identifier: MPL-2.0
// The Controls page in words: what each control is called, what you hear when you move it, and which part of the page it is in.
// For someone who has never used a drone synth: what it does to the sound, never how it is made. One or two short lines each.
// A control that isn't here still shows, by the synth's own name, under All controls (tests/control_test.mjs says which).

/* key: [name, as on the synth's screen; what you hear] */
export const WORDS = {
  'drone.on': ['On', 'Starts or stops this drone. A drone that is on keeps sounding by itself.'],
  'drone.root': ['Root', 'The note this drone holds. Low notes are the floor, high notes are air.'],
  'drone.table': ['Spread table', 'Which notes its six voices spread out to.'],
  'drone.spread': ['Spread', 'Tunes its six voices apart. 0% is one solid note, high is wide and rich.'],
  'drone.wave_a': ['Wave A', 'The basic tone, the first of two you can blend.'],
  'drone.wave_b': ['Wave B', 'The second tone. You hear it as you turn Morph up.'],
  'drone.morph': ['Morph A-B', 'Blends the two tones. 0% is all wave A, 100% is all wave B.'],
  'drone.volume': ['Volume', 'How loud this drone is against the others.'],
  'drone.width': ['Width', 'How far its voices spread between left and right. 0% is all in the middle.'],
  'drone.cross_fm': ['Cross-FM in', 'The drone before it roughens it, if on. A little is grit, a lot is metal.'],
  'drone.ring': ['Ring in', 'Mixes with the drone before it, if on. Hollow and bell-like.'],
  'motion.rate': ['Rate', 'How fast this drone moves by itself. Under 0.1 Hz is a slow drift, over 4 Hz a tremble.'],
  'motion.shape': ['Shape', 'The path the movement takes, over and over.'],
  'motion.to_morph': ['To morph', 'How much the movement shifts its tone between wave A and wave B.'],
  'motion.to_pan': ['To pan', 'How far the movement carries it from left to right.'],
  'motion.to_level': ['To level', 'How much the movement makes it louder and quieter.'],
  'motion.to_pitch': ['To pitch', 'How much the movement bends its note. A little sounds alive, a lot sounds seasick.'],
  'fade.in': ['Fade in', 'How long this drone takes to reach full volume when you turn it on.'],
  'fade.out': ['Fade out', 'How long it takes to fall silent when you turn it off.'],
  'strike.amount': ['Strike', 'How hard it is hit. 0% is a steady drone, 100% is silent between hits.'],
  'strike.decay': ['Decay', 'How long each hit rings. Short is a pluck, long is a bell.'],
  'strike.steps': ['Hits', 'Which of the eight steps hit this drone.'],
  'strike.loop': ['Steps', 'Steps before its pattern repeats. Give each drone a different number.'],
  'strike.each_lasts': ['Each lasts', 'How long each step is. Longer slows this drone’s pattern.'],
  'osc.offset': ['Offset', 'Moves this voice’s note up or down in semitones. 12 is an octave.'],
  'osc.fine': ['Fine', 'Detunes it very slightly. Small amounts make a slow, warm beating.'],
  'osc.volume': ['Volume', 'How loud this one voice is in the drone.'],
  'osc.pan': ['Pan', 'Where this voice sits, from left to right.'],
  'osc.wave': ['Wave', 'This voice’s own tone. As drone follows the drone’s waves.'],
  'filter.cutoff': ['Cutoff', 'How bright the whole sound is. Low is dark and muffled, high is open and buzzy.'],
  'filter.resonance': ['Resonance', 'Makes the sound ring right where Cutoff trims it. High is nasal and whistling.'],
  'filter.vowel': ['Vowel', 'Shapes the sound like a mouth, so it seems to sing.'],
  'sound.buzz_fold': ['Buzz fold', 'Folds the sound over on itself. Adds buzz, edge and extra overtones.'],
  'sound.tension': ['Tension', 'Scales every drone’s Spread at once. 50% is as set, 0% pulls each drone to one note.'],
  'sound.drift': ['Drift', 'Lets every voice wander slowly out of tune, like old analog gear.'],
  'sound.all_motion': ['All motion', 'Scales all the slow movement at once. 100% is as set, 0% holds everything still.'],
  'fx.chorus': ['Chorus', 'Adds slightly shifting copies. Thicker, wider and softer.'],
  'fx.echo': ['Echo', 'Repeats the sound from side to side. Higher is louder, with more repeats.'],
  'fx.echo_time': ['Echo time', 'The gap between repeats. The pitch bends while you move it, like tape.'],
  'fx.grain': ['Grain', 'The size of the pieces the Freeze punch-in repeats. 200 ms loops, 5 ms buzzes.'],
  'reverb.mix': ['Reverb mix', 'How much of the big room around the sound you hear.'],
  'reverb.decay': ['Decay', 'How long the room rings after a sound stops.'],
  'reverb.tone': ['Tone', 'How bright the room is. Low is dark and distant, high is glassy.'],
  'reverb.shimmer': ['Shimmer', 'Sends the room’s echo back at a new pitch, so it keeps climbing or sinking.'],
  'reverb.shimmer_notes': ['Shimmer notes', 'Which way the shimmer goes.'],
  'sweep.rate': ['Rate', 'How fast the sweep moves back and forth.'],
  'sweep.shape': ['Shape', 'The path the sweep takes, over and over.'],
  'sweep.to_cutoff': ['To cutoff', 'How far the sweep moves the brightness.'],
  'sweep.to_resonance': ['To resonance', 'How far the sweep moves the ringing edge.'],
  'sweep.to_buzz': ['To buzz fold', 'How far the sweep moves the buzz.'],
  'sweep.to_vowel': ['To vowel', 'How far the sweep moves the singing shape, like a mouth opening and closing.'],
  'clock.speed': ['Speed', 'One clock for gaps, runner, strikes and chords. A MIDI clock takes over.'],
  'gaps.depth': ['Gaps', 'Makes the drones drop out in turn, for a pulse. 0% is off, 100% is full silence.'],
  'gaps.pattern': ['Pattern', 'Which drones drop out, and in what order.'],
  'gaps.swell': ['Swell', 'How softly a drone comes back after its gap. 0% is at once.'],
  'gaps.length': ['Length', 'How much of each step the gap lasts.'],
  'runner.cutoff': ['Cutoff', 'Each step makes the sound brighter or darker than you set it.'],
  'runner.resonance': ['Resonance', 'Each step makes the sound ring more or less than you set it.'],
  'runner.buzz': ['Buzz fold', 'Each step adds or takes away buzz.'],
  'runner.pitch': ['Pitch', 'Each step moves every drone up or down: in notes of the scale, or semitones with no scale.'],
  'runner.smooth': ['Smooth', 'Slides from step to step instead of jumping.'],
  'runner.steps': ['Steps', 'How many steps play before it starts again.'],
  'runner.each_lasts': ['Each lasts', 'How long each step is. Longer is slower.'],
  'prog.chords': ['Chords', 'How many chords take turns. Off stops it, and the drones go back to their own notes.'],
  'prog.root': ['Root', 'The note the chord is built on.'],
  'prog.chord': ['Chord', 'The kind of chord. Major sounds bright, minor sad.'],
  'prog.each_lasts': ['Each lasts', 'How long each chord holds before the next.'],
  'prog.glide': ['Glide', 'How slowly the drones slide from one chord to the next. 0% jumps.'],
  'prog.voicing': ['Voicing', 'How the chord’s notes are spaced.'],
  'scale.kind': ['Scale', 'The set of notes that chords, solos and the runner keep to. Off allows every note.'],
  'scale.key': ['Key', 'The home note of the scale.'],
  'scale.notes': ['Notes', 'Lit notes are allowed. Press one to turn it on or off and make a scale of your own.'],
  'scale.chords': ['Chords', 'In scale bends every chord to fit. Free plays it exactly as you picked it.'],
  'chord.each_gets': ['Each gets', 'Chord puts the whole chord in every drone. 1 note shares it out, one note to each.'],
  'chord.tuning': ['Tuning', 'Pure is perfectly still. Equal matches a piano, for playing with other instruments.'],
  'chord.glide': ['Glide', 'How long the drones take to slide to the new chord.'],
  'solo.glide': ['Glide', 'How slowly the solo slides from note to note.'],
  'solo.release': ['Release', 'How long a solo note rings after you let go of the key.'],
  'solo.others': ['Others', 'How loud the other drones stay under your solo.'],
  'setup.scene_time': ['Scene time', 'How long the synth takes to glide from one scene to the next.'],
  'setup.touch_release': ['Release', 'How long the swell from pressing a key takes to die away.'],
  'setup.touch_to': ['Touch to', 'What pressing harder on a drone’s key does.'],
  'setup.octave': ['Octave', 'Moves the synth’s keys up or down in octaves.'],
  'setup.tune': ['Tune', 'Fine-tunes the whole synth to match other instruments. 0 is standard.'],
  'setup.midi_notes': ['MIDI notes', 'What notes from a keyboard or computer do.'],
  'setup.midi_channel': ['MIDI channel', 'Which MIDI channel the synth listens to. All hears every one.'],
  'setup.color': ['Color', 'The colors of the synth’s own screen. High contrast is the easiest to read.'],
  'setup.print': ['Print', 'Large makes the value you’re turning fill the synth’s screen.'],
};

/* what the choice now set means, after what the control does */
const WAVE = { SINE: 'Sine: pure and soft.', TRIANGLE: 'Triangle: soft, a little hollow.', SAW: 'Saw: bright and buzzy.', SQUARE: 'Square: hollow and woody.', SUPER: 'Super: a thick, wide buzz.', ORGAN: 'Organ: warm and churchy.', VOCAL: 'Vocal: like a held voice.' };
const SHAPE = { SINE: 'Sine: smooth.', TRIANGLE: 'Triangle: steady up and down.', RAMP: 'Ramp: rises, then drops.', SQUARE: 'Square: jumps between two places.', RANDOM: 'Random: never repeats.' };
const VOICING = { CLOSE: 'Close: packed together.', OPEN: 'Open: spread out.', DRONE: 'Drone: over a deep root and fifth.' };
export const CHOICES = {
  'drone.table': { SUPERSAW: 'Supersaw: one note, thickly detuned.', 'SUB STACK': 'Sub stack: octaves below, for bass.', OVERTONES: 'Overtones: bright and fused.', 'JUST MAJ9': 'Just maj9: a still, sweet chord.', '7-LIMIT MIN7': '7-limit min7: a dark, bluesy chord.', PYTHAGOREAN: 'Pythagorean: open fifths.', UNDERTONES: 'Undertones: heavy and hollow.', GAMELAN: 'Gamelan: bells and metal.' },
  'drone.wave_a': WAVE, 'drone.wave_b': WAVE, 'osc.wave': { ...WAVE, 'AS DRONE': '' }, 'motion.shape': SHAPE, 'sweep.shape': SHAPE, 'prog.voicing': VOICING,
  'reverb.shimmer_notes': { OCTAVE: 'Octave: up, the classic bloom.', FIFTH: 'Fifth: rich and a little strange.', 'OCT+5TH': 'Oct+5th: like an organ.', '2 OCTAVES': '2 octaves: thin and glassy.', DOWN: 'Down: dark and heavy.', 'UP+DOWN': 'Up+down: both, more gently.' },
  'gaps.pattern': { UP: 'Up: one at a time, from drone 1.', DOWN: 'Down: one at a time, from drone 8.', 'UP-DOWN': 'Up-down: there and back.', RANDOM: 'Random: one at a time, in no order.', 'ODD-EVEN': 'Odd-even: half, then the other half.', PUMP: 'Pump: all together, like a heartbeat.', SOLO: 'Solo: all but one.' },
  'setup.midi_notes': { TRANSPOSE: 'Transpose: a note moves every drone.', 'POLY LATCH': 'Poly latch: each note stays on in the next drone.', 'GATED PAD': 'Gated pad: a held note brings in drones 5 to 8.' },
  'setup.touch_to': { VOLUME: 'Volume: louder.', FOLD: 'Fold: buzzier.', 'X-FM': 'X-FM: rougher.' },
};

export const PUNCH_WORDS = ['Rough metal on the even drones', 'Everything turns hollow and clangy', 'Everything drops an octave', 'Everything drops two octaves', 'The voices scatter out of tune, then settle', 'The sound closes down and rings', 'The last moment hangs in the air', 'The voices circle left and right', 'Pitch and brightness droop, like a dying motor'];

/* the ones always in view: what changes the whole sound most. The synth's Home page edits one drone; these are on its Perform and Effects pages */
export const MAIN = ['filter.cutoff', 'filter.resonance', 'sound.buzz_fold', 'sound.all_motion', 'reverb.mix'];

/* the parts of the page. An item is a control's key, or @ something drawn (panel.js: DRAWN) */
export const PARTS = [
  { id: 'drone', title: 'Drone', tabs: [
    { id: 'sound', title: 'Sound', intro: 'The note this drone holds, and its tone.', items: ['drone.root', 'drone.table', 'drone.spread', 'drone.wave_a', 'drone.wave_b', 'drone.morph', 'drone.volume', 'drone.width', 'drone.cross_fm', 'drone.ring'] },
    { id: 'motion', title: 'Motion', intro: 'Slow movement of its own, so it never sits still.', items: ['motion.to_morph', 'motion.to_pan', 'motion.to_level', 'motion.to_pitch', 'motion.rate', 'motion.shape'] },
    { id: 'fade', title: 'Fade', intro: 'How it arrives when you turn it on, and leaves when you turn it off.', items: ['@fade', 'fade.in', 'fade.out'] },
    { id: 'strikes', title: 'Strikes', intro: 'Hits it like a bell or a pluck, in a pattern of up to eight steps.', items: ['@strike', 'strike.steps', 'strike.amount', 'strike.decay', 'strike.loop', 'strike.each_lasts', 'clock.speed'] },
    { id: 'osc', title: 'Oscillators', intro: 'Each drone is six voices, called oscillators. Pick one to tune it by itself.', items: ['@osc', 'osc.offset', 'osc.fine', 'osc.volume', 'osc.pan', 'osc.wave'] } ] },
  { id: 'tone', title: 'Filter and tone', intro: 'Brightness and roughness of all eight drones together.', items: ['filter.cutoff', 'filter.resonance', 'filter.vowel', 'sound.buzz_fold', 'sound.tension', 'sound.drift', 'sound.all_motion'] },
  { id: 'effects', title: 'Effects', tabs: [
    { id: 'reverb', title: 'Reverb', intro: 'The space around the sound, from a room to a cathedral.', items: ['reverb.mix', 'reverb.decay', 'reverb.tone', 'reverb.shimmer', 'reverb.shimmer_notes'] },
    { id: 'echo', title: 'Echo and chorus', intro: 'Repeats, and thickness.', items: ['fx.chorus', 'fx.echo', 'fx.echo_time', 'fx.grain'] } ] },
  { id: 'movement', title: 'Movement', tabs: [
    { id: 'sweep', title: 'Sweep', intro: 'One slow movement for the whole sound.', items: ['sweep.to_cutoff', 'sweep.to_resonance', 'sweep.to_buzz', 'sweep.to_vowel', 'sweep.rate', 'sweep.shape'] },
    { id: 'gaps', title: 'Gaps', intro: 'A rhythm made of silence: the drones hold, and take turns dropping out.', items: ['gaps.depth', 'gaps.pattern', 'gaps.length', 'gaps.swell', 'clock.speed'] } ] },
  { id: 'runner', title: 'Runner', intro: 'Up to eight steps that push the sound around in time. A step at 0 changes nothing.', items: ['@runner', 'runner.smooth', 'runner.steps', 'runner.each_lasts', 'clock.speed'] },
  { id: 'prog', title: 'Progression', tabs: [
    { id: 'chords', title: 'Chords', intro: 'The drones move through these chords by themselves.', items: ['prog.chords', '@prog'] },
    { id: 'timing', title: 'Timing', intro: 'How long each chord holds, and how the drones get to the next.', items: ['prog.each_lasts', 'prog.glide', 'prog.voicing', 'clock.speed'] } ] },
  { id: 'chord', title: 'Chord', tabs: [
    { id: 'chord', title: 'Chord', intro: 'Pick a chord and the drones glide to it. With nothing on, the first five drones start.', items: ['@chord', 'chord.each_gets', 'chord.tuning', 'chord.glide'] },
    { id: 'scale', title: 'Scale', intro: 'Keeps new notes in tune with each other.', items: ['scale.kind', 'scale.key', 'scale.chords', 'scale.notes', '@snap'] } ] },
  { id: 'punch', title: 'Punch-ins', tabs: [
    { id: 'hold', title: 'Punch-ins', intro: 'Effects for the moment. Hold one, and it is over when you let go.', items: ['@punch'] },
    { id: 'solo', title: 'Solo', intro: 'For playing a melody on one drone from the synth’s keys. Press PLAY twice on the synth to start.', items: ['solo.glide', 'solo.release', 'solo.others'] } ] },
  { id: 'compare', title: 'Compare drones', intro: 'One setting, side by side on all eight.', items: ['@compare'] },
  { id: 'settings', title: 'Settings', tabs: [
    { id: 'playing', title: 'Playing', intro: 'How the synth responds to you. These belong to the synth, not to a scene.', items: ['setup.scene_time', 'setup.touch_to', 'setup.touch_release', 'setup.octave', 'setup.tune'] },
    { id: 'midi', title: 'MIDI and screen', intro: 'Connections, and how the synth’s own screen looks.', items: ['setup.midi_notes', 'setup.midi_channel', 'setup.color', 'setup.print'] },
    { id: 'claude', title: 'Claude', intro: 'Let Claude play it.', items: ['@claude'] } ] },
];
/* what the drawn ones show, for the check that nothing is left out */
export const DRAWS = { '@fade': ['fade.in', 'fade.out'], '@strike': ['strike.amount', 'strike.decay'], '@runner': ['runner.cutoff', 'runner.resonance', 'runner.buzz', 'runner.pitch'], '@prog': ['prog.root', 'prog.chord'] };

/* controls that do nothing until another is turned up: hidden till then, and this said instead.
   (The speed is one for all: it goes with the others of the tab it's on) */
export const NEEDS = [
  { keys: ['reverb.decay', 'reverb.tone', 'reverb.shimmer'], any: ['reverb.mix'], say: 'Turn up Reverb mix to shape the room.' },
  { keys: ['reverb.shimmer_notes'], any: ['reverb.shimmer'], also: ['reverb.mix'], say: 'Turn up Shimmer to choose its notes.' },
  { keys: ['fx.echo_time'], any: ['fx.echo'], say: 'Turn up Echo to set its time.' },
  { keys: ['gaps.pattern', 'gaps.length', 'gaps.swell', 'clock.speed'], any: ['gaps.depth'], say: 'Turn up Gaps to choose the pattern, length, swell and speed.' },
  { keys: ['motion.rate', 'motion.shape'], any: ['motion.to_morph', 'motion.to_pan', 'motion.to_level', 'motion.to_pitch'], say: 'Turn up any of these to set how fast it moves.' },
  { keys: ['sweep.rate', 'sweep.shape'], any: ['sweep.to_cutoff', 'sweep.to_resonance', 'sweep.to_buzz', 'sweep.to_vowel'], say: 'Turn up any of these to set how fast it moves.' },
  { keys: ['strike.decay', 'strike.loop', 'strike.each_lasts', 'clock.speed'], any: ['strike.amount'], say: 'Turn up Strike, or press a step, to set how it rings.' },
  { keys: ['runner.smooth', 'runner.steps', 'runner.each_lasts', 'clock.speed'], any: ['runner.cutoff', 'runner.resonance', 'runner.buzz', 'runner.pitch'], say: 'Move any step to set the timing.' },
  { keys: ['prog.root', 'prog.chord'], any: ['prog.chords'], say: 'Choose how many chords to start.' },
  { keys: ['prog.each_lasts', 'prog.glide', 'prog.voicing', 'clock.speed'], any: ['prog.chords'], say: 'The progression is off. Choose how many chords on the Chords tab to set its timing.' },
  { keys: ['scale.key', 'scale.chords'], any: ['scale.kind'], say: 'Pick a scale to choose its key.' },
];
export const tabsOf = part => part.tabs || [{ id: part.id, title: part.title, intro: part.intro, items: part.items }];
export const placed = new Set(PARTS.flatMap(p => tabsOf(p).flatMap(t => t.items.flatMap(i => i[0] === '@' ? DRAWS[i] || [] : [i]))).concat('drone.on'));
/* what a scene holds; the rest belongs to the synth (app/controls.inc: P_LAST_SOUND) */
export const inScene = c => !/^(setup|solo|scale|chord)\./.test(c.key);
/* a value the synth hasn't told us about keeps the synth's name for it */
const nice = s => s ? s[0] + s.slice(1).toLowerCase() : s;
export const nameOf = c => WORDS[c.key] ? WORDS[c.key][0] : nice(c.label);
export const wordsOf = c => WORDS[c.key] ? WORDS[c.key][1] : '';
/* a choice as it reads on the page: SUB STACK is Sub stack, the synth's short names stay */
export const choiceName = t => /^(X-FM|C#?|[A-G]#?|[+-]?\d.*|MIDI.*|SUS\d|MAJ\d+|MIN\d+|DOM7|ADD9|SUPERSAW)$/.test(t) ? (/^(SUS|MAJ|MIN|DOM|ADD|SUPER)/.test(t) ? nice(t) : t.replace(/STEPS?/, m => m.toLowerCase()).replace(/ S$/, ' s').replace('OCTAVES', 'octaves').replace(' NOTE', ' note').replace('LIMIT MIN', 'limit min')) : nice(t);
