// SPDX-License-Identifier: MPL-2.0
// Hivegrind FM1 from a computer: the messages (app/remote.inc), how a value reads, and what a person might write for one.
// One copy, for the page (web/control/panel.html, in the installer) and the MCP server (tools/hivegrind-mcp).
//
// A link is { send(bytes), onmessage } : send takes a whole SysEx, F0 .. F7; onmessage is set here and called with each one received.

export const PROTO = 1;
export const SCOPES = ['one', 'drone', 'oscillator', 'step', 'chord'];
const A = [1, 8, 8, 1, 1], B = [1, 1, 6, 8, 8];
const HEAD = [0xF0, 0x7D, 0x47, 0x5A];
const CMD = { hello: 1, describe: 2, dump: 3, set: 4, state: 5, act: 6, names: 7, text: 8 };
export const ACT = { scene: 1, save: 2, undo: 3, redo: 4, panic: 5, punch: 6, mutate: 7, chord: 8, snap: 9, copy: 10, reset: 11, solo: 12, strike: 13 };
export const PUNCHES = ['Cross-FM', 'Ring', '-1 Oct', '-2 Oct', 'Swarm', 'Filter', 'Freeze', 'Spin', 'Sag'];
export const NOTES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const two = v => [(v >> 7) & 127, v & 127], val = v => two(v + 8192), num = (d, i) => (d[i] << 7) | d[i + 1];
const str = d => String.fromCharCode(...d);

/* ---- how a value reads: as the firmware's param_text does (tests/control_test.mjs holds the two together) ---- */
const F = { PCT: 0, NOTE: 1, ST: 2, CT: 3, PAN: 4, HZ: 5, GRAIN: 6, ECHO: 7, DECAY: 8, SPEED: 9, SPCT: 10, DEG: 11, DRIFT: 12, MOTION: 13, LIST: 14, SEMI: 15, NOTES: 16, HITS: 17, RING: 18 };
export const FORMAT = F;
const t = x => Math.trunc(x), r5 = x => t(x + 0.5), sgn = v => (v > 0 ? '+' : '') + v;
export function noteName(st) { const n = st + 1200; return NOTES[n % 12] + (Math.floor(n / 12) - 100 + 4); }
function note(ct) {
  const st = t((ct + 12050) / 100) - 120, c = ct - st * 100;
  return noteName(st) + (c ? ' ' + sgn(c) : '');
}
export function text(c, v) {
  switch (c.format) {
    case F.PCT: return `${t((v * 100 + 63) / 127)}%`;
    case F.NOTE: return note(v);
    case F.SEMI: return noteName(v);
    case F.ST: return `${sgn(v)} ST`;
    case F.CT: return `${sgn(v)} CT`;
    case F.PAN: return v ? `${v < 0 ? 'L' : 'R'} ${Math.abs(v)}` : 'CENTRE';
    case F.HZ: return `${(r5(0.01 * 2 ** (v * (9.6439 / 127)) * 100) / 100).toFixed(2)} HZ`;
    case F.GRAIN: return `${r5(200 * 2 ** (-5.3219 * (127 - v) / 127))} MS`;
    case F.ECHO: return `${r5(20 * 2 ** ((v - 1) * (5.16993 / 126)))} MS`;
    case F.DECAY: return `${(r5(0.4 * 2 ** ((v - 1) * (6.2288 / 126)) * 10) / 10).toFixed(1)} S`;
    case F.SPEED: return `${r5(12 * 2 ** ((v - 1) * (5.32193 / 126)))} BPM`;
    case F.SPCT: return `${sgn(t((v * 100 + (v < 0 ? -32 : 32)) / 64))}%`;
    case F.DEG: return sgn(v);
    case F.DRIFT: return `${t((v * 15 + 63) / 127)} CT`;
    case F.MOTION: return `${t((v * 100 + 32) / 64)}%`;
    case F.LIST: return c.choices[v - c.lo] ?? String(v);
    case F.NOTES: return NOTES.filter((_, i) => v >> i & 1).length + ' notes';
    case F.HITS: return [...Array(8)].map((_, i) => v >> i & 1 ? 'X' : '-').join('');
    case F.RING: { const h = r5(0.05 * 2 ** ((v - 1) * (7.907 / 126)) * 100); return h < 100 ? `0.${String(h).padStart(2, '0')} S` : `${Math.floor(h / 100)}.${Math.floor(h / 10) % 10} S`; }
    default: return String(v);
  }
}

/* ---- and back: a value from what a person writes, in the units shown: 50, "50%", "1.5 s", "C#3", "minor" ---- */
export function noteNumber(s) {
  const m = /^\s*([A-Ga-g])([#b]?)(-?\d+)?\s*([+-]\s*\d+)?\s*(?:ct|cents?)?\s*$/.exec(String(s));
  if (!m) return null;
  const pc = [9, 11, 0, 2, 4, 5, 7]['ABCDEFG'.indexOf(m[1].toUpperCase())] + (m[2] === '#' ? 1 : m[2] === 'b' ? -1 : 0);
  return { pc: (pc + 12) % 12, st: m[3] === undefined ? null : pc + 12 * (+m[3] - 4), cents: m[4] ? +m[4].replace(/\s/g, '') : 0 };
}
const plain = s => String(s).toLowerCase().replace(/[^a-z0-9#+.]/g, '');
export function parse(c, x, now = 0) {
  if (typeof x === 'boolean') x = x ? 'on' : 'off';
  const fit = v => { const w = Math.round(v); return { value: Math.min(c.hi, Math.max(c.lo, w)), clamped: w < c.lo || w > c.hi }; };
  if (c.format === F.NOTES) {
    if (Array.isArray(x)) { let m = 0; for (const n of x) { const k = typeof n === 'number' ? { pc: n % 12 } : noteNumber(n); if (!k) throw new Error(`"${n}" isn't a note.`); m |= 1 << k.pc; } return fit(m); }
    if (typeof x === 'number') return fit(x);
    return parse(c, String(x).split(/[\s,]+/).filter(Boolean), now);
  }
  if (c.format === F.HITS) {                                    /* "X--X--X-", "1 4 7", [1, 4, 7], "none", "all" */
    const s = Array.isArray(x) ? x.join(' ') : String(x).trim().toLowerCase();
    if (s === 'none' || s === 'off' || s === '') return fit(0);
    if (s === 'all') return fit(255);
    if (/^[x.\-_ ]+$/.test(s)) { const p = s.replace(/ /g, ''); if (p.length > 8) throw new Error(`${c.key}: there are eight steps.`); return fit([...p].reduce((m, ch, i) => m | (ch === 'x' ? 1 << i : 0), 0)); }
    let m = 0;
    for (const n of s.split(/[\s,]+/)) { if (!/^[1-8]$/.test(n)) throw new Error(`${c.key}: "${n}" isn't a step; they go from 1 to 8 ("1 4 7", or "X--X--X-").`); m |= 1 << n - 1; }
    return fit(m);
  }
  if (c.format === F.LIST) {
    const want = plain(x), names = c.choices.map(plain);
    let i = names.indexOf(want);
    if (i < 0) { const near = names.map((n, k) => n.startsWith(want) ? k : -1).filter(k => k >= 0); if (want && near.length === 1) i = near[0]; }
    if (i < 0 && typeof x === 'number' && x >= c.lo && x <= c.hi && Number.isInteger(x)) i = x - c.lo;
    if (i < 0) throw new Error(`${c.key}: "${x}" isn't one of ${c.choices.join(', ')}.`);
    return { value: i + c.lo, clamped: false };
  }
  if (c.format === F.NOTE || c.format === F.SEMI) {
    const per = c.format === F.NOTE ? 100 : 1, n = noteNumber(x);
    if (!n) { if (typeof x === 'number') return fit(x * per); throw new Error(`${c.key}: "${x}" isn't a note (C3, F#2; or semitones from C4).`); }
    /* no octave: the nearest one to where it is */
    const st = n.st ?? (() => { const at = Math.round(now / per); const up = (((n.pc - at) % 12) + 12) % 12; return at + (up > 6 ? up - 12 : up); })();
    return fit(st * per + (per === 100 ? n.cents : 0));
  }
  if (c.format === F.PAN) {
    const m = /^\s*(l|left|r|right|c|centre|center)\s*(\d+)?\s*$/i.exec(String(x));
    if (m) return fit(/^c/i.test(m[1]) ? 0 : (/^l/i.test(m[1]) ? -1 : 1) * +(m[2] ?? 64));
  }
  let want = typeof x === 'number' ? x : parseFloat(String(x).replace(/[^\d.+-]/g, ''));
  if (!Number.isFinite(want)) throw new Error(`${c.key}: "${x}" isn't a value (it reads like ${text(c, now)}).`);
  if (typeof x === 'string' && /\dms\b|\d\s+ms\b/i.test(x) && (c.format === F.DECAY || c.format === F.RING)) want /= 1000;
  if (typeof x === 'string' && /\d\s*s\b/i.test(x) && !/ms/i.test(x) && (c.format === F.ECHO || c.format === F.GRAIN)) want *= 1000;
  let best = c.lo, far = Infinity;
  for (let v = c.lo; v <= c.hi; v++) { const d = Math.abs(parseFloat(text(c, v)) - want); if (d < far) { far = d; best = v; } }
  const ends = [parseFloat(text(c, c.lo)), parseFloat(text(c, c.hi))];
  return { value: best, clamped: want < Math.min(...ends) - 0.51 || want > Math.max(...ends) + 0.51 };
}

/* ---- the FM-1 ---- */
export class Gz {
  constructor(link) {
    this.link = link;
    this.waiting = null;
    this.chain = Promise.resolve();
    this.lost = false;
    link.onmessage = d => { const w = this.waiting; if (w && d.length > 5 && HEAD.every((h, i) => d[i] === h) && (d[4] === (w.cmd | 0x40) || d[4] === 0x7F)) { this.waiting = null; clearTimeout(w.timer); d[4] === 0x7F ? w.no(new Error(`The FM-1 didn't understand message ${d[5]}.`)) : w.yes(Array.from(d.slice(5, -1))); } };
  }
  /* one at a time: each answer belongs to the message before it */
  ask(cmd, body = [], ms = 1500) {
    const go = () => new Promise((yes, no) => {
      this.waiting = { cmd, yes, no, timer: setTimeout(() => { this.waiting = null; this.lost = true; no(new Error('The FM-1 did not answer.')); }, ms) };
      try { this.link.send([...HEAD, cmd, ...body, 0xF7]); } catch (e) { clearTimeout(this.waiting.timer); this.waiting = null; this.lost = true; no(e); }
    });
    const p = this.chain.then(go);
    this.chain = p.catch(() => {});
    return p;
  }
  async open(ms = 700) {
    const d = await this.ask(CMD.hello, [], ms);
    this.proto = d[0];
    this.version = str(d.slice(5));
    if (this.proto !== PROTO) throw new Error(`This FM-1 runs Hivegrind FM1 ${this.version}, which speaks another version of the controls: update it, or this.`);
    this.total = num(d, 3);
    this.controls = [];
    let at = 0;
    for (let i = 0, n = num(d, 1); i < n; i++) {
      const q = await this.ask(CMD.describe, two(i)), s = str(q.slice(11)).split('\0');
      const c = { i, scope: q[2], format: q[3], pairs: q[4] === 1, lo: num(q, 5) - 8192, hi: num(q, 7) - 8192, detent: num(q, 9) - 8192, key: s[0], label: s[1], choices: s[2] ? s[2].split('\n') : null };
      c.a = A[c.scope]; c.b = B[c.scope]; c.at = at; at += c.a * c.b;
      this.controls.push(c);
    }
    this.byKey = new Map(this.controls.map(c => [c.key, c]));
    this.values = new Int16Array(this.total);
    await this.read();
    this.hash = (await this.state()).hash;
    return this;
  }
  where(c, a = 0, b = 0) { return c.at + a * c.b + b; }
  get(key, a = 0, b = 0) { const c = typeof key === 'string' ? this.byKey.get(key) : key; return this.values[this.where(c, a, b)]; }
  text(key, a = 0, b = 0) { const c = typeof key === 'string' ? this.byKey.get(key) : key; return text(c, this.get(c, a, b)); }
  async read() {
    for (let from = 0; from < this.total;) {
      const d = await this.ask(CMD.dump, two(from)), n = (d.length - 2) / 2;
      if (n < 1 || num(d, 0) !== from) throw new Error('The FM-1 sent a dump that makes no sense.');
      for (let k = 0; k < n; k++) this.values[from + k] = num(d, 2 + 2 * k) - 8192;
      from += n;
    }
    return this.values;
  }
  /* [{ c, a, b, value }] : one step for undo, unless step is false (a drag going on). Resolves to what they became */
  async set(list, step = true) {
    const out = [];
    for (let k = 0; k < list.length; k += 40) {
      const part = list.slice(k, k + 40);
      const d = await this.ask(CMD.set, [step && !k ? 1 : 0, ...part.flatMap(s => [...two(s.c.i), s.a || 0, s.b || 0, ...val(s.value)])]);
      part.forEach((s, j) => { const v = num(d, 2 * j) - 8192; this.values[this.where(s.c, s.a || 0, s.b || 0)] = v; out.push(v); });
    }
    return out;
  }
  async state() {
    const d = await this.ask(CMD.state);
    return { hash: d.slice(0, 4).join('.'), scene: d[4], dirty: !!(d[5] & 1), canUndo: !!(d[5] & 2), canRedo: !!(d[5] & 4), twoCores: !!(d[5] & 8), midiClock: !!(d[5] & 16),
      saving: !!(d[5] & 32), halfway: !!(d[5] & 64), load: d[6], light: d[7], step: d[8], beat: d[9] / 127, run: d[10], prog: d[11], solo: d[12], punch: num(d, 13), levels: d.slice(15, 23).map(v => v / 127), hitAt: d.slice(23, 31) };
  }
  async act(name, ...args) {
    const d = await this.ask(CMD.act, [ACT[name], ...args]);
    if (d[1]) throw new Error(d[1] === 1 ? 'Not now: the FM-1 is saving, or that is in use on its panel.' : `The FM-1 refused "${name}".`);
  }
  async scenes() { return str(await this.ask(CMD.names)).split('\0').slice(0, 8); }
  saveScene(i, name) { return this.act('save', i, ...(name ? [...name.toUpperCase().slice(0, 11)].map(ch => ch.charCodeAt(0) & 127) : [])); }
  strike(drones) { return this.act('strike', ...two(drones.reduce((m, d) => m | 1 << d, 0))); }
  async textThere(c, v) { return str(await this.ask(CMD.text, [...two(c.i), ...val(v)])); }
}
