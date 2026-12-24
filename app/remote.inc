/* SPDX-License-Identifier: MPL-2.0 */
/* Hivegrind FM1 from a computer, live over USB: every control by a name of its own, read, set and described by the firmware
 * itself, so the page (web/control) and the MCP server (tools/hivegrind-mcp) can't drift from it. Part of app.c, main loop only.
 *
 * SysEx: F0 7D 47 5A <cmd> .. F7 ("GZ"); the answer is cmd | 0x40. Two 7-bit bytes, the high one first, hold a number:
 * a value is sent + 8192. A control has a place (a, b): a drone; a drone and an oscillator; a step; or none.
 *   01 HELLO                        -> proto, controls:2, values:2, the version
 *   02 DESCRIBE i:2                 -> i:2, scope, format, flags, lo:2, hi:2, a detent:2, "key" 0 "LABEL" 0 "choice" 10 "choice" ..
 *   03 DUMP from:2                  -> from:2, values from there (as many as fit), in the controls' order, by a, then b
 *   04 SET flags (i:2 a b value:2)..-> what each became:2 ..      flags 1: a change of its own for REC to take back
 *   05 STATE                        -> see remote_state
 *   06 ACT action args ..           -> action, 0 done or why not
 *   07 NAMES                        -> the eight scenes' names, 0 after each
 *   08 TEXT i:2 value:2             -> how the panel would write it
 *   7F                              -> what it didn't understand: the cmd */
#define GZ_PROTO 1u
#define GZ_MAX 340u                             /* (what the FM-1's USB ring takes without a wait: 128 packets of 3) */
enum { SC_ONE, SC_DRONE, SC_OSC, SC_STEP, SC_CHORD };
static const struct { uint8_t id, scope, arg; const char *key; } REMOTE[] = {
    {P_ON, SC_DRONE, 0, "drone.on"}, {P_ROOT, SC_DRONE, 0, "drone.root"}, {P_TABLE, SC_DRONE, 0, "drone.table"}, {P_SPREAD, SC_DRONE, 0, "drone.spread"},
    {P_WAVE_A, SC_DRONE, 0, "drone.wave_a"}, {P_WAVE_B, SC_DRONE, 0, "drone.wave_b"}, {P_MORPH, SC_DRONE, 0, "drone.morph"},
    {P_VOL, SC_DRONE, 0, "drone.volume"}, {P_WIDTH, SC_DRONE, 0, "drone.width"}, {P_XFM, SC_DRONE, 0, "drone.cross_fm"}, {P_RING, SC_DRONE, 0, "drone.ring"},
    {P_RATE, SC_DRONE, 0, "motion.rate"}, {P_SHAPE, SC_DRONE, 0, "motion.shape"}, {P_M_MORPH, SC_DRONE, 0, "motion.to_morph"},
    {P_M_PAN, SC_DRONE, 0, "motion.to_pan"}, {P_M_LEVEL, SC_DRONE, 0, "motion.to_level"}, {P_M_PITCH, SC_DRONE, 0, "motion.to_pitch"},
    {P_IN, SC_DRONE, 0, "fade.in"}, {P_OUT, SC_DRONE, 0, "fade.out"},
    {P_STRIKE, SC_DRONE, 0, "strike.amount"}, {P_RING_OUT, SC_DRONE, 0, "strike.decay"}, {P_HITS, SC_DRONE, 0, "strike.steps"},
    {P_LOOP, SC_DRONE, 0, "strike.loop"}, {P_HIT_EVERY, SC_DRONE, 0, "strike.each_lasts"},
    {P_OFFSET, SC_OSC, 0, "osc.offset"}, {P_O_FINE, SC_OSC, 0, "osc.fine"}, {P_O_VOL, SC_OSC, 0, "osc.volume"}, {P_O_PAN, SC_OSC, 0, "osc.pan"},
    {P_O_WAVE, SC_OSC, 0, "osc.wave"},
    {P_CUTOFF, SC_ONE, 0, "filter.cutoff"}, {P_RESO, SC_ONE, 0, "filter.resonance"}, {P_VOWEL, SC_ONE, 0, "filter.vowel"}, {P_FOLD, SC_ONE, 0, "sound.buzz_fold"},
    {P_TENSION, SC_ONE, 0, "sound.tension"}, {P_DRIFT, SC_ONE, 0, "sound.drift"}, {P_MOTION, SC_ONE, 0, "sound.all_motion"},
    {P_CHORUS, SC_ONE, 0, "fx.chorus"}, {P_SPACE, SC_ONE, 0, "fx.echo"}, {P_ECHO, SC_ONE, 0, "fx.echo_time"}, {P_GRAIN, SC_ONE, 0, "fx.grain"},
    {P_REVERB, SC_ONE, 0, "reverb.mix"}, {P_DECAY, SC_ONE, 0, "reverb.decay"}, {P_TONE, SC_ONE, 0, "reverb.tone"},
    {P_SHIMMER, SC_ONE, 0, "reverb.shimmer"}, {P_SHIM_KIND, SC_ONE, 0, "reverb.shimmer_notes"},
    {P_SW_RATE, SC_ONE, 0, "sweep.rate"}, {P_SW_SHAPE, SC_ONE, 0, "sweep.shape"}, {P_TO_CUT, SC_ONE, 0, "sweep.to_cutoff"}, {P_TO_RESO, SC_ONE, 0, "sweep.to_resonance"},
    {P_TO_FOLD, SC_ONE, 0, "sweep.to_buzz"}, {P_TO_VOWEL, SC_ONE, 0, "sweep.to_vowel"},
    {P_SPEED, SC_ONE, 0, "clock.speed"}, {P_GAP, SC_ONE, 0, "gaps.depth"}, {P_PATTERN, SC_ONE, 0, "gaps.pattern"}, {P_SWELL, SC_ONE, 0, "gaps.swell"}, {P_LEN, SC_ONE, 0, "gaps.length"},
    {P_STEP, SC_STEP, LANE_CUTOFF, "runner.cutoff"}, {P_STEP, SC_STEP, LANE_RESO, "runner.resonance"}, {P_STEP, SC_STEP, LANE_FOLD, "runner.buzz"},
    {P_STEP_NOTE, SC_STEP, LANE_PITCH, "runner.pitch"}, {P_SMOOTH, SC_ONE, 0, "runner.smooth"}, {P_STEPS, SC_ONE, 0, "runner.steps"}, {P_EVERY, SC_ONE, 0, "runner.each_lasts"},
    {P_PR_STEPS, SC_ONE, 0, "prog.chords"}, {P_PR_ROOT, SC_CHORD, 0, "prog.root"}, {P_PR_CHORD, SC_CHORD, 0, "prog.chord"}, {P_PR_EVERY, SC_ONE, 0, "prog.each_lasts"},
    {P_PR_GLIDE, SC_ONE, 0, "prog.glide"}, {P_PR_VOICING, SC_ONE, 0, "prog.voicing"},
    {P_SCALE, SC_ONE, 0, "scale.kind"}, {P_KEY, SC_ONE, 0, "scale.key"}, {P_SC_NOTES, SC_ONE, 0, "scale.notes"}, {P_CHORDS_IN, SC_ONE, 0, "scale.chords"},
    {P_EACH, SC_ONE, 0, "chord.each_gets"}, {P_TUNING, SC_ONE, 0, "chord.tuning"}, {P_GLIDE, SC_ONE, 0, "chord.glide"},
    {P_SO_GLIDE, SC_ONE, 0, "solo.glide"}, {P_SO_RELEASE, SC_ONE, 0, "solo.release"}, {P_OTHERS, SC_ONE, 0, "solo.others"},
    {P_TIME, SC_ONE, 0, "setup.scene_time"}, {P_RELEASE, SC_ONE, 0, "setup.touch_release"}, {P_TOUCH, SC_ONE, 0, "setup.touch_to"}, {P_OCTAVE, SC_ONE, 0, "setup.octave"},
    {P_TUNE, SC_ONE, 0, "setup.tune"}, {P_NOTES, SC_ONE, 0, "setup.midi_notes"}, {P_CH, SC_ONE, 0, "setup.midi_channel"},
    {P_THEME, SC_ONE, 0, "setup.color"}, {P_LARGE, SC_ONE, 0, "setup.print"},
};
#define NREMOTE (sizeof REMOTE / sizeof REMOTE[0])
static const uint8_t SCOPE_A[5] = {1, 8, 8, 1, 1}, SCOPE_B[5] = {1, 1, 6, 8, 8};
/* how a value reads, by a number that stays whatever R_* becomes; 14: a choice, its names given */
enum { F_PCT, F_NOTE, F_ST, F_CT, F_PAN, F_HZ, F_GRAIN, F_ECHO, F_DECAY, F_SPEED, F_SPCT, F_DEG, F_DRIFT, F_MOTION, F_LIST, F_SEMI, F_NOTES, F_HITS, F_RING };
static uint32_t remote_format(uint32_t id)
{
    static const uint8_t F[] = {[R_PCT] = F_PCT, [R_NOTE] = F_NOTE, [R_ST] = F_ST, [R_CT] = F_CT, [R_PAN] = F_PAN, [R_HZ] = F_HZ, [R_GRAIN] = F_GRAIN, [R_ECHO] = F_ECHO,
        [R_DECAY] = F_DECAY, [R_SPEED] = F_SPEED, [R_SPCT] = F_SPCT, [R_DEG] = F_DEG, [R_DRIFT] = F_DRIFT, [R_MOTION] = F_MOTION, [R_RING] = F_RING};
    if (id == P_SC_NOTES)
        return F_NOTES;
    if (id == P_HITS)
        return F_HITS;
    return PARAM[id].reads == R_SEMI ? F_SEMI : PARAM[id].reads >= R_LIST ? F_LIST : F[PARAM[id].reads];
}

static uint8_t gz_out[GZ_MAX + 24u];
static uint32_t gz_n;
static void gz_begin(uint32_t cmd)
{
    static const uint8_t H[4] = {0xF0, 0x7D, 0x47, 0x5A};
    memcpy(gz_out, H, 4);
    gz_out[4] = (uint8_t)(cmd | 0x40u);
    gz_n = 5;
}
static void gz_1(uint32_t v) { if (gz_n < GZ_MAX) gz_out[gz_n++] = (uint8_t)(v & 0x7Fu); }
static void gz_2(uint32_t v) { gz_1(v >> 7); gz_1(v); }
static void gz_v(int32_t v) { gz_2((uint32_t)(v + 8192)); }
static void gz_s(const char *s) { while (*s) gz_1((uint8_t)*s++); }
static void gz_send(void)
{
    gz_out[gz_n++] = 0xF7;
    (void)plat_sysex_send(gz_out, gz_n);
}
static uint32_t in2(const uint8_t *p) { return (uint32_t)p[0] << 7 | p[1]; }

/* a control's value where it is, with what the panel has selected kept out of it */
static int32_t remote_get(uint32_t r, uint32_t a, uint32_t b)
{
    const uint8_t was = ui.cl, lane = ui.lane;
    int32_t v;
    if (REMOTE[r].scope == SC_OSC)
        ui.cl = (uint8_t)a;
    ui.lane = REMOTE[r].arg;
    v = param_get(REMOTE[r].id, REMOTE[r].scope == SC_DRONE ? a : b);
    ui.cl = was;
    ui.lane = lane;
    return v;
}
static void remote_set(uint32_t r, uint32_t a, uint32_t b, int32_t v)
{
    const uint32_t id = REMOTE[r].id;
    const uint8_t was = ui.cl, lane = ui.lane;
    if ((id == P_XFM || id == P_RING) && !(a & 1u))      /* (only 2, 4, 6, 8 take these) */
        return;
    v = clamp(v, PARAM[id].lo, PARAM[id].hi);
    if (id == P_ON && v && ui.panic_at)                  /* (a panic is over once something is asked to sound) */
        ui.panic_at = 0, eng.punch[PUNCH_PANIC] = 0;
    if (REMOTE[r].scope == SC_OSC) {
        ui.cl = (uint8_t)a;
        if (id == P_OFFSET || id == P_O_FINE)
            eng.moves.chords &= (uint8_t)~(1u << a);
    }
    ui.lane = REMOTE[r].arg;
    if (id == P_ON && v && !eng.edit[a].on)
        hit(a);                                          /* (as a tap does) */
    param_set(id, REMOTE[r].scope == SC_DRONE ? a : b, v);
    ui.cl = was;
    ui.lane = lane;
    if (id <= P_LAST_SOUND)
        ui.dirty = 1;
    else
        set_touched();
    ui.redraw = 1;
}

/* a number that changes with anything a control could show */
static uint32_t remote_hash(void)
{
    static drone_scene_t s;
    const uint8_t *const part[3] = {(const uint8_t *)&s, (const uint8_t *)&eng.prog, (const uint8_t *)&set};
    const uint32_t size[3] = {sizeof s, sizeof eng.prog, sizeof set};
    uint32_t h = 2166136261u, i, k;
    memset(&s, 0, sizeof s);
    drone_scene_capture(&eng, &s);
    for (k = 0; k < 3u; k++)
        for (i = 0; i < size[k]; i++)
            h = (h ^ part[k][i]) * 16777619u;
    return h ^ h >> 28;
}
static void remote_state(void)
{
    const uint32_t h = remote_hash();
    uint32_t i;
    gz_1(h >> 21), gz_1(h >> 14), gz_1(h >> 7), gz_1(h);
    gz_1(ui.scene);
    gz_1((ui.dirty ? 1u : 0u) | (was_n && !undone ? 2u : 0u) | (was_n && undone ? 4u : 0u) | (two_cores && plat_cpu2_on() ? 8u : 0u) | (eng.ctl.clk_on ? 16u : 0u)
         | (ui.write_at ? 32u : 0u) | (ui.blended ? 64u : 0u));
    gz_1((uint32_t)plat_cpu_pct());
    gz_1(eng.shed);
    gz_1(eng.ctl.step);
    gz_1((uint32_t)(eng.ctl.beat * 127.0f));
    gz_1(eng.ctl.run);
    gz_1(eng.ctl.prog_at);
    gz_1(eng.lead);
    gz_2(ui.punch_on);
    for (i = 0; i < DRONE_CLUSTERS; i++)
        gz_1((uint32_t)clamp((int32_t)((drone_level(&eng, i) + eng.ctl.swell[i] * 0.6f) * 127.0f), 0, 127));
    for (i = 0; i < DRONE_CLUSTERS; i++)
        gz_1(eng.ctl.hit_at[i]);
}

enum { ACT_SCENE = 1, ACT_SAVE, ACT_UNDO, ACT_REDO, ACT_PANIC, ACT_PUNCH, ACT_MUTATE, ACT_CHORD, ACT_SNAP, ACT_COPY, ACT_RESET, ACT_SOLO, ACT_STRIKE };
/* what isn't a value. 0: done; 1: not now (saving, or a backup under way); 2: not understood */
static uint32_t remote_act(uint32_t act, const uint8_t *p, uint32_t n)
{
    const uint8_t was = ui.cl, how = set.chord_how;
    uint32_t i;
    switch (act) {
    case ACT_SCENE:                                          /* i: glide to a scene */
        if (n < 1u || p[0] >= DRONE_SCENES) return 2;
        if (ui.saving || ui.write_at) return 1;
        scene_go(p[0], 0);
        return 0;
    case ACT_SAVE:                                           /* i, name ..: write over a scene */
        if (n < 1u || p[0] >= DRONE_SCENES) return 2;
        if (ui.saving || ui.write_at || backup_held) return 1;
        memset(ui.name, 0, sizeof ui.name);
        if (n == 1u)
            memcpy(ui.name, scenes[p[0]].name, sizeof ui.name);
        for (i = 0; i + 1u < n && i < 11u; i++)
            ui.name[i] = (char)(p[i + 1u] >= 'a' && p[i + 1u] <= 'z' ? p[i + 1u] - 32u : p[i + 1u] < 32u || p[i + 1u] > 95u ? ' ' : p[i + 1u]);
        scene_save(p[0]);
        return 0;
    case ACT_UNDO: if (!undone) undo_go(); return 0;          /* (one of each: what REC does next) */
    case ACT_REDO: if (undone) undo_go(); return 0;
    case ACT_PANIC:
        app_panic();
        punches_off();
        eng.lead = eng.lead_on = 0;
        eng.punch[PUNCH_PANIC] = 127;
        ui.panic_at = plat_ms() | 1u;
        return 0;
    case ACT_PUNCH:                                          /* i, how far; 0 lets go. As latched on the panel */
        if (n < 2u || p[0] >= PUNCH_MUTATE) return 2;
        eng.punch[p[0]] = p[1];
        ui.punch_on = (uint16_t)(p[1] ? ui.punch_on | 1u << p[0] : ui.punch_on & ~(1u << p[0]));
        return 0;
    case ACT_MUTATE:
        undo_mark(0);
        drone_mutate(&eng);
        ui.dirty = 1;
        return 0;
    case ACT_CHORD:                                          /* root + 64, chord, voicing, 0 all or the drone: glides there */
        if (n < 4u || p[1] >= DRONE_CHORDS || p[2] >= DRONE_VOICINGS || p[3] > DRONE_CLUSTERS) return 2;
        undo_mark(0);
        set.chord = p[1];
        set.chord_how = (uint8_t)((set.chord_how & ~7u) | p[2] | (p[3] ? 4u : 0u));
        if (p[3])
            ui.cl = (uint8_t)(p[3] - 1u);
        else
            ui.chord_note = (int8_t)drone_snap(&eng, (int32_t)p[0] - 64);
        chord_play(drone_snap(&eng, (int32_t)p[0] - 64), 1);
        ui.cl = was;
        set.chord_how = (uint8_t)((set.chord_how & ~4u) | (how & 4u));
        set_touched();
        return 0;
    case ACT_SNAP:
        undo_mark(0);
        scale_apply();
        drone_glide(&eng, 0.5f);
        drone_snap_all(&eng);
        ui.dirty = 1;
        return 0;
    case ACT_COPY:                                           /* from, to (8: all): how a drone moves */
        if (n < 2u || p[0] >= DRONE_CLUSTERS || p[1] > DRONE_CLUSTERS) return 2;
        undo_mark(0);
        for (i = 0; i < DRONE_CLUSTERS; i++)
            if (p[1] == DRONE_CLUSTERS || i == p[1])
                param_set(P_COPY, i, p[0]);
        ui.dirty = 1;
        return 0;
    case ACT_RESET:                                          /* drone, oscillator (6: all) */
        if (n < 2u || p[0] >= DRONE_CLUSTERS || p[1] > DRONE_OSCS) return 2;
        undo_mark(0);
        ui.cl = p[0];
        for (i = 0; i < DRONE_OSCS; i++)
            if (p[1] == DRONE_OSCS || i == p[1])
                param_set(P_RESET, i, 1);
        ui.cl = was;
        ui.dirty = 1;
        return 0;
    case ACT_SOLO:                                           /* drone 1 .. 8 or 0 for none, note + 64 or 127 for let go, pressure */
        if (n < 3u || p[0] > DRONE_CLUSTERS) return 2;
        if (ui.page == PG_SOLO) return 1;                    /* (it's being played on the keys) */
        eng.lead = p[0];
        eng.lead_on = (uint8_t)(p[0] && p[1] != 127u);
        if (eng.lead_on) {
            eng.lead_ct = (int16_t)(drone_snap(&eng, (int32_t)p[1] - 64) * 100);
            eng.lead_press = p[2];
            hit(p[0] - 1u);
        }
        return 0;
    case ACT_STRIKE:                                         /* a bit for each drone, two bytes: once, on or not */
        if (n < 2u) return 2;
        for (i = 0; i < DRONE_CLUSTERS; i++)
            if (in2(p) >> i & 1u)
                hit(i);
        return 0;
    default: return 2;
    }
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    uint32_t i, a, b, at, cmd;
    if (n < 4u || p[0] != 0x7Du || p[1] != 0x47u || p[2] != 0x5Au)
        return 0;
    cmd = p[3];
    p += 4, n -= 4u;
    gz_begin(cmd);
    if (cmd == 1u) {
        for (i = at = 0; i < NREMOTE; i++)
            at += (uint32_t)SCOPE_A[REMOTE[i].scope] * SCOPE_B[REMOTE[i].scope];
        gz_1(GZ_PROTO);
        gz_2(NREMOTE);
        gz_2(at);
        gz_s(APP_VERSION);
    } else if (cmd == 2u && n == 2u && in2(p) < NREMOTE) {
        const param_t *q;
        int32_t v;
        i = in2(p);
        q = &PARAM[REMOTE[i].id];
        gz_2(i);
        gz_1(REMOTE[i].scope);
        gz_1(remote_format(REMOTE[i].id));
        gz_1(REMOTE[i].id == P_XFM || REMOTE[i].id == P_RING);      /* 1: only drones 2, 4, 6, 8 */
        gz_v(q->lo);
        gz_v(q->hi);
        gz_v(q->step);
        gz_s(REMOTE[i].key);
        gz_1(0);
        gz_s(q->name);
        gz_1(0);
        if (remote_format(REMOTE[i].id) == F_LIST)
            for (v = q->lo; v <= q->hi; v++) {
                char t[24];
                param_text(REMOTE[i].id, v, t);
                if (v > q->lo)
                    gz_1(10);
                gz_s(t);
            }
    } else if (cmd == 3u && n == 2u) {
        const uint32_t from = in2(p);
        gz_2(from);
        for (i = at = 0; i < NREMOTE; i++)
            for (a = 0; a < SCOPE_A[REMOTE[i].scope]; a++)
                for (b = 0; b < SCOPE_B[REMOTE[i].scope]; b++, at++)
                    if (at >= from && gz_n + 2u <= GZ_MAX)
                        gz_v(remote_get(i, a, b));
    } else if (cmd == 4u && n >= 7u && (n - 1u) % 6u == 0u) {
        if (p[0] & 1u)
            undo_mark(0);
        for (at = 1; at < n; at += 6u) {
            i = in2(p + at);
            a = p[at + 2u], b = p[at + 3u];
            if (i >= NREMOTE || a >= SCOPE_A[REMOTE[i].scope] || b >= SCOPE_B[REMOTE[i].scope]) {
                gz_2(0);
                continue;
            }
            remote_set(i, a, b, (int32_t)in2(p + at + 4u) - 8192);
            gz_v(remote_get(i, a, b));
        }
    } else if (cmd == 5u) {
        remote_state();
    } else if (cmd == 6u && n >= 1u) {
        gz_1(p[0]);
        gz_1(remote_act(p[0], p + 1, n - 1u));
        ui.redraw = 1;
    } else if (cmd == 7u) {
        for (i = 0; i < DRONE_SCENES; i++) {
            gz_s(scenes[i].name);
            gz_1(0);
        }
    } else if (cmd == 8u && n == 4u && in2(p) < NREMOTE) {
        char t[24];
        param_text(REMOTE[in2(p)].id, (int32_t)in2(p + 2) - 8192, t);
        gz_s(t);
    } else {
        gz_begin(0x3F);
        gz_1(cmd);
    }
    gz_send();
    return 1;
}
