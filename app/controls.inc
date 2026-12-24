/* SPDX-License-Identifier: MPL-2.0 */
/* Every control in one table: its range, how it reads, where it lies in the scene, and the pages' knobs. Part of app.c (its order there matters), main loop only. */
/* ---- the four knobs of each page: the page's button again gives the second page ---- */
typedef struct { const char *name; char val[20]; uint8_t frac, mixed; } knob_t;      /* frac: the bar, 0 .. 127; 255 none */
/* ---- REC: the sound before the last change, and again for the one after it. One of each: was[0] is where REC goes,
 * was[1] the one before, for when the last "change" changed nothing (a knob at its end, the same note again) ---- */
typedef struct { drone_scene_t s; prog_t p; uint8_t on[DRONE_CLUSTERS], scene, dirty, whole; } was_t;     /* whole: which drones sound goes with it */
static PLAT_POOL was_t was[3];                   /* (the third: now) */
static uint8_t was_n, undone;

static void was_now(int whole)
{
    was_t *u = &was[2];
    uint32_t i;
    memset(u, 0, sizeof *u);
    drone_scene_capture(&eng, &u->s);
    u->p = eng.prog;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        u->on[i] = eng.edit[i].on, u->s.cluster[i].on = 0;
    u->scene = ui.scene;
    u->dirty = ui.dirty;
    u->whole = (uint8_t)whole;
}
static int was_same(void) { return !memcmp(&was[0].s, &was[2].s, sizeof was[0].s) && !memcmp(&was[0].p, &was[2].p, sizeof was[0].p); }

static void undo_mark(int whole)                 /* before a change; whole: a scene, that starts and stops drones */
{
    was_now(whole);
    undone = 0;
    if (was_n && was_same()) {
        was[0] = was[2];
        return;
    }
    if (was_n)
        was[1] = was[0];
    was[0] = was[2];
    was_n = was_n ? 2u : 1u;
}

static void undo_go(void)
{
    const was_t *u = &was[0];
    uint32_t i, f;
    was_now(0);
    if (was_n && !ui.blended && was_same())
        u = was_n > 1u ? &was[1] : 0;
    if (!was_n || !u) {
        app_say("UNDO", "NOTHING YET");
        return;
    }
    was[2].whole = u->whole;
    f = plat_lock();
    drone_scene_recall(&eng, &u->s, 0.3f);
    eng.prog = u->p;
    for (i = 0; i < DRONE_CLUSTERS; i++)         /* what's sounding stays so, but for a scene's */
        eng.edit[i].on = u->whole ? u->on[i] : was[2].on[i];
    plat_unlock(f);
    ui.scene = u->scene;
    ui.dirty = u->dirty;
    ui.blended = 0;
    was[0] = was[2];
    was_n = 1;
    undone ^= 1u;
    app_say(undone ? "UNDONE" : "REDONE", undone ? "REC AGAIN: REDO" : "REC AGAIN: UNDO");
}

static void gesture(uint32_t id)                 /* a knob is about to change something: a turn is one change */
{
    const uint32_t now = plat_ms();
    if (id != ui.edit_id || now - ui.edit_at > 900u)
        undo_mark(0);
    ui.edit_id = (uint8_t)id;
    ui.edit_at = now;
}

static int latching(void) { return ui.latch || (ui.btn >> B_ARP & 1u); }   /* what goes down now stays */
static const char *const SHAPES[DRONE_SHAPES] = {"SINE", "TRIANGLE", "RAMP", "SQUARE", "RANDOM"};
static const char *const VOICINGS[DRONE_VOICINGS] = {"CLOSE", "OPEN", "DRONE"};
static uint32_t voicing(void) { return set.chord_how & 3u; }
static int one_drone(void) { return set.chord_how >> 2 & 1u; }     /* CHORD: into the selected drone, not over all eight */
static int pure(void) { return !(set.chord_how >> 3 & 1u); }
static int then_next(void) { return set.chord_how >> 4 & 1u; }
static int note_each(void) { return set.chord_how >> 5 & 1u; }     /* over all eight: shared out, a note a drone; else the whole chord in every one */
static cluster_t *cl(void) { return &eng.edit[ui.cl]; }

static char *put_fade(char *p, uint32_t at, int out)     /* a fade's seconds: 0.05, 0.7, 10 */
{
    const int32_t h = (int32_t)(drone_fade_s(at + 1u, out) * 100.0f + 0.5f);
    p = put_n(p, h / 100);
    if (h < 1000) {
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        if (h % 10)
            *p++ = (char)('0' + h % 10);
    }
    return put(p, " S");
}

/* A write to the flash stops the whole chip, sound and lights too, for most of a second. So nothing is written by itself
 * while there's anything to hear: the settings (the scene last played among them) wait until every drone has faded and the
 * echo with them, or go along with a scene when SAVE writes one */
static int quiet(void)
{
    uint32_t i;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        if (eng.edit[i].on || eng.ctl.gate[i] > 0.0f || eng.ctl.env[i] > 0.0f || eng.ctl.swell[i] > 0.01f)
            return 0;
    for (i = 0; i < DRONE_SCOPE; i++)
        if (eng.scope[i] > 1 || eng.scope[i] < -1)
            return 0;
    return 1;
}

static void settings_save(void)
{
    ui.set_at = 0;
    ui.saves++;
    plat_store_save(OBJ_SETTINGS, &set, sizeof set);
}

static void set_touched(void)                    /* a setting changed: saved when it's next quiet */
{
    settings_apply();
    ui.set_at = plat_ms() | 1u;
}

/* the chord as the page has it, on this root: into the drones, gliding. Silent ones wake: a chord is to be heard */
static int32_t chord_root(void)                  /* what the chord stands on now; -128: over all eight, and no key yet */
{
    return one_drone() ? (cl()->root_ct + 4850) / 100 - 48 : ui.chord_note;     /* (one drone: its own root, to the semitone) */
}

/* the whole chord into a drone. key: a key asked for this root. Else a knob did: one drone keeps its own root to the cent,
 * and each of all eight its octave and its detune */
static void chord_into(uint32_t n, int32_t root, int key)
{
    cluster_t *c = &eng.edit[n];
    int32_t ct = c->root_ct;
    if (!key && !one_drone()) {
        const int32_t off = ct - root * 100, oct = (off + 60600) / 1200 - 50, cents = off - oct * 1200;
        ct = root * 100 + oct * 1200 + (cents >= -50 && cents <= 50 ? cents : 0);
        while (ct > DRONE_ROOT_MAX)
            ct -= 1200;
        while (ct < DRONE_ROOT_MIN)
            ct += 1200;
    }
    if (c->spread)
        ui.spread_was[n] = c->spread;
    drone_chord_inside(&eng, n, root, set.chord, voicing(), pure());
    if (!key)
        c->root_ct = (int16_t)ct;
}

/* the drone is struck, as far as it's a struck one */
static void hit(uint32_t n) { DRONE_STORE(&eng.hit[n & 7u], (uint8_t)(eng.hit[n & 7u] + 1u)); }

static void chord_play(int32_t root, int key)
{
    uint32_t i, f, any = 0;
    if (root == -128)
        return;
    f = plat_lock();
    if (one_drone()) {
        chord_into(ui.cl, root, key);
        eng.edit[ui.cl].on = 1;
    } else {
        if (note_each())
            drone_chord_all(&eng, root, set.chord, voicing(), pure());
        for (i = 0; i < DRONE_CLUSTERS; i++) {
            if (note_each())                     /* (a chord on each note of a chord is mud) */
                drone_chord_out(&eng, i, ui.spread_was[i] ? ui.spread_was[i] : 64u);
            else
                chord_into(i, root, key);
            any |= eng.edit[i].on;
        }
        for (i = 0; !any && i < 5u; i++)
            eng.edit[i].on = 1;
    }
    for (i = 0; i < DRONE_CLUSTERS; i++)
        if (eng.edit[i].on && (!one_drone() || i == ui.cl))
            hit(i);
    eng.blend = 0;
    drone_glide(&eng, set.glide ? secs(set.glide - 1u) : 0.5f);
    plat_unlock(f);
    ui.blended = 0;
    ui.dirty = 1;
    ui.redraw = 1;
}
/* the save page's knobs: a place, its letter, a ready-made name, and an empty one */
static void name_turn(uint32_t k, int32_t n)
{
    static const char SET[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-+#";
    static const char *const A[16] = {"SLOW", "DEEP", "COLD", "IRON", "GLASS", "LOST", "PALE", "HOLLOW", "BLACK", "OLD", "SALT", "RED", "NIGHT", "LOW", "DUST", "FAR"};
    static const char *const B[16] = {"TIDE", "BELL", "HIVE", "MOSS", "HUM", "WELL", "MOON", "ROOM", "SUN", "WIRE", "BONE", "FOG", "LAKE", "FIRE", "ROAD", "HALL"};
    uint32_t i, len = 0;
    int32_t at = 0;
    for (i = 0; i < 11u; i++)                    /* spaces as far as the place, so a letter can go anywhere */
        if (ui.name[i])
            len = i + 1u;
    if (k == 0u)
        ui.name_at = (uint8_t)clamp(ui.name_at + n, 0, 10);
    else if (k == 1u) {
        for (i = len; i < ui.name_at; i++)
            ui.name[i] = ' ';
        for (i = 0; SET[i]; i++)
            if (SET[i] == ui.name[ui.name_at])
                at = (int32_t)i;
        ui.name[ui.name_at] = SET[clamp(at + n, 0, (int32_t)sizeof SET - 2)];
    } else {
        memset(ui.name, 0, sizeof ui.name);
        ui.name_at = 0;
        if (k == 2u) {
            char t[16];
            ui.idea = (uint8_t)(ui.idea + n * 37);      /* (37: every one of the 256 before one comes round again) */
            put(put(put(t, A[ui.idea >> 4]), " "), B[ui.idea & 15u]);
            for (i = 0; i < 11u && t[i]; i++)
                ui.name[i] = t[i];
        }
    }
    ui.knob_hot = (uint8_t)(k + 1u);
    ui.held_at = plat_ms();
    ui.redraw = 1;
    if (ann_on())
        ann_say(ui.name, 0, ANN_NOW);
}

/* ---------------------------------------------------------------- controls ---
 * Every control once: its name, its range, how it reads, and what it belongs to. The pages only say where each one is.
 * So a control does the same thing wherever it's found, and what SELECT has chosen is what every knob edits:
 *   a drone's     the selected drone, or all eight
 *   an osc's      the selected oscillator of the selected drone, or all six
 *   the rest      there is only one */
enum {
    P_NONE,
    P_ROOT, P_SPREAD, P_MORPH, P_XFM, P_FINE, P_WIDTH, P_VOL, P_RING, P_TABLE, P_WAVE_A, P_WAVE_B,
    P_RATE, P_M_MORPH, P_M_PAN, P_M_LEVEL, P_M_PITCH, P_SHAPE, P_COPY, P_IN, P_OUT, P_STRIKE, P_RING_OUT, P_LOOP, P_HIT_EVERY, P_HITS, P_ON, P_LAST_DRONE = P_ON,
    P_OFFSET, P_O_FINE, P_O_VOL, P_O_PAN, P_O_WAVE, P_RESET, P_LAST_OSC = P_RESET,
    P_CUTOFF, P_RESO, P_FOLD, P_VOWEL, P_SPACE, P_TENSION, P_DRIFT, P_MOTION, P_CHORUS, P_GRAIN, P_ECHO,
    P_REVERB, P_DECAY, P_SHIMMER, P_SHIM_KIND, P_TONE, 
    P_GAP, P_SPEED, P_SWELL, P_LEN, P_PATTERN, P_SW_RATE, P_TO_CUT, P_TO_RESO, P_TO_FOLD, P_TO_VOWEL, P_SW_SHAPE,
    P_STEP, P_STEP_NOTE, P_SMOOTH, P_STEPS, P_EVERY,
    P_PR_CHORD, P_PR_ROOT, P_PR_STEPS, P_PR_EVERY, P_PR_GLIDE, P_PR_VOICING, P_LAST_SOUND = P_PR_VOICING,
    P_CHORD, P_VOICING, P_EACH, P_TUNING, P_AFTER, P_GLIDE, P_SNAP, P_LAST_CHORD = P_SNAP,
    P_TIME, P_RELEASE, P_NOTES, P_CH, P_TOUCH, P_TUNE, P_SO_GLIDE, P_SO_RELEASE, P_OTHERS, P_LANE, P_SCALE, P_KEY, P_CHORDS_IN, P_THEME, P_LARGE,
    P_OCTAVE, P_SC_NOTES,                        /* (from a computer only: the panel has buttons and keys for them) */
    NPARAMS
};
/* how a value reads; from R_LIST on it is a choice: a turn goes one along, and for several at once all take the same */
enum { R_PCT, R_NOTE, R_ST, R_CT, R_PAN, R_HZ, R_GRAIN, R_ECHO, R_DECAY, R_SPEED, R_SPCT, R_DEG, R_DRIFT, R_MOTION, R_RING, R_LIST, R_FADE_IN = R_LIST, R_FADE_OUT, R_TABLE,
       R_WAVE, R_PATTERN, R_SHIM, R_SHAPE, R_FROM, R_RESET, R_CHORD, R_VOICING, R_EACH, R_TUNING, R_AFTER, R_TIME, R_NOTES, R_CH, R_TOUCH, R_NUM, R_EVERY, R_LANE, R_SCALE, R_KEY, R_CHORDS, R_THEME, R_LARGE, R_COUNT, R_SEMI, R_ONOFF, R_OCT, R_HITS };
typedef struct { const char *name; int16_t lo, hi; uint8_t reads, step; } param_t;      /* step: a detent's worth */
static const param_t PARAM[NPARAMS] = {
    [P_NONE] = {"", 0, 0, R_LIST, 0},
    [P_ROOT] = {"ROOT", DRONE_ROOT_MIN, DRONE_ROOT_MAX, R_NOTE, 100}, [P_FINE] = {"FINE", DRONE_ROOT_MIN, DRONE_ROOT_MAX, R_NOTE, 1},
    [P_SPREAD] = {"SPREAD", 0, 127, R_PCT, 1}, [P_MORPH] = {"MORPH A-B", 0, 127, R_PCT, 1},
    [P_XFM] = {"X-FM IN", 0, 127, R_PCT, 1}, [P_RING] = {"RING IN", 0, 127, R_PCT, 1},
    [P_WIDTH] = {"WIDTH", 0, 127, R_PCT, 1}, [P_VOL] = {"VOLUME", 0, 127, R_PCT, 1},
    [P_TABLE] = {"TABLE", 0, SPREAD_TABLE_COUNT - 1, R_TABLE, 1},
    [P_WAVE_A] = {"WAVE A", 0, DRONE_WAVES - 1, R_WAVE, 1}, [P_WAVE_B] = {"WAVE B", 0, DRONE_WAVES - 1, R_WAVE, 1},
    [P_RATE] = {"RATE", 0, 127, R_HZ, 1}, [P_M_MORPH] = {"TO MORPH", 0, 127, R_PCT, 1}, [P_M_PAN] = {"TO PAN", 0, 127, R_PCT, 1},
    [P_M_LEVEL] = {"TO LEVEL", 0, 127, R_PCT, 1}, [P_M_PITCH] = {"TO PITCH", 0, 127, R_PCT, 1},
    [P_SHAPE] = {"SHAPE", 0, DRONE_SHAPES - 1, R_SHAPE, 1}, [P_COPY] = {"COPY FROM", 0, DRONE_CLUSTERS - 1, R_FROM, 1},
    [P_IN] = {"FADE IN", 0, DRONE_FADES - 1, R_FADE_IN, 1}, [P_OUT] = {"FADE OUT", 0, DRONE_FADES - 1, R_FADE_OUT, 1},
    [P_STRIKE] = {"STRIKE", 0, 127, R_PCT, 1}, [P_RING_OUT] = {"DECAY", 1, 127, R_RING, 1}, [P_LOOP] = {"STEPS", 1, 8, R_NUM, 1},
    [P_HIT_EVERY] = {"EACH LASTS", 0, 5, R_EVERY, 1}, [P_HITS] = {"HITS", 0, 255, R_HITS, 1},
    [P_ON] = {"ON", 0, 1, R_ONOFF, 1}, [P_OCTAVE] = {"OCTAVE", -2, 2, R_OCT, 1}, [P_SC_NOTES] = {"NOTES", 1, 4095, R_LIST, 1},
    [P_OFFSET] = {"OFFSET", -24, 24, R_ST, 1}, [P_O_FINE] = {"FINE", -50, 50, R_CT, 1}, [P_O_VOL] = {"VOLUME", 0, 127, R_PCT, 1},
    [P_O_PAN] = {"PAN", -64, 63, R_PAN, 1}, [P_O_WAVE] = {"WAVE", -1, DRONE_WAVES - 1, R_WAVE, 1}, [P_RESET] = {"RESET", 0, 1, R_RESET, 1},
    [P_CUTOFF] = {"CUTOFF", 0, 127, R_PCT, 1}, [P_RESO] = {"RESONANCE", 0, 127, R_PCT, 1}, [P_FOLD] = {"BUZZ FOLD", 0, 127, R_PCT, 1},
    [P_VOWEL] = {"VOWEL", 0, 127, R_PCT, 1}, [P_SPACE] = {"ECHO", 0, 127, R_PCT, 1}, [P_TENSION] = {"TENSION", 0, 127, R_PCT, 1},
    [P_DRIFT] = {"DRIFT", 0, 127, R_DRIFT, 1}, [P_MOTION] = {"ALL MOTION", 0, 127, R_MOTION, 1}, [P_CHORUS] = {"CHORUS", 0, 127, R_PCT, 1},
    [P_GRAIN] = {"GRAIN", 0, 127, R_GRAIN, 1}, [P_ECHO] = {"ECHO TIME", 1, 127, R_ECHO, 1},
    [P_REVERB] = {"REVERB", 0, 127, R_PCT, 1}, [P_DECAY] = {"DECAY", 1, 127, R_DECAY, 1}, [P_SHIMMER] = {"SHIMMER", 0, 127, R_PCT, 1},
    [P_SHIM_KIND] = {"SHIMMER", 0, DRONE_SHIMS - 1, R_SHIM, 1}, [P_TONE] = {"TONE", 1, 127, R_PCT, 1},
    [P_GAP] = {"GAPS", 0, 127, R_PCT, 1}, [P_SPEED] = {"SPEED", 1, 127, R_SPEED, 1}, [P_SWELL] = {"SWELL", 0, 127, R_PCT, 1},
    [P_LEN] = {"LENGTH", 1, 127, R_PCT, 1}, [P_PATTERN] = {"PATTERN", 0, DRONE_GAPS - 1, R_PATTERN, 1},
    [P_SW_RATE] = {"RATE", 1, 127, R_HZ, 1}, [P_TO_CUT] = {"TO CUTOFF", 0, 127, R_PCT, 1}, [P_TO_RESO] = {"TO RESO", 0, 127, R_PCT, 1},
    [P_TO_FOLD] = {"TO BUZZ", 0, 127, R_PCT, 1}, [P_TO_VOWEL] = {"TO VOWEL", 0, 127, R_PCT, 1}, [P_SW_SHAPE] = {"SHAPE", 0, DRONE_SHAPES - 1, R_SHAPE, 1},
    [P_STEP] = {"STEP", -64, 64, R_SPCT, 1}, [P_STEP_NOTE] = {"STEP", -DRONE_LANE_NOTES, DRONE_LANE_NOTES, R_DEG, 1}, [P_SMOOTH] = {"SMOOTH", 0, 127, R_PCT, 1},
    [P_STEPS] = {"STEPS", 1, 8, R_NUM, 1}, [P_EVERY] = {"EACH LASTS", 0, 5, R_EVERY, 1}, [P_LANE] = {"LANE", 0, DRONE_LANES - 1, R_LANE, 1},
    [P_SCALE] = {"SCALE", 0, (int16_t)(NSCALES - 1u), R_SCALE, 1}, [P_KEY] = {"KEY", 0, 11, R_KEY, 1}, [P_CHORDS_IN] = {"CHORDS", 0, 1, R_CHORDS, 1},
    [P_THEME] = {"COLOR", 0, (int16_t)(NTHEMES - 1u), R_THEME, 1}, [P_LARGE] = {"PRINT", 0, 1, R_LARGE, 1},
    [P_PR_CHORD] = {"CHORD", 0, DRONE_CHORDS - 1, R_CHORD, 1}, [P_PR_ROOT] = {"ROOT", -24, 24, R_SEMI, 1}, [P_PR_STEPS] = {"CHORDS", 0, 8, R_COUNT, 1},
    [P_PR_EVERY] = {"EACH LASTS", 0, 6, R_EVERY, 1}, [P_PR_GLIDE] = {"GLIDE", 0, 127, R_PCT, 1}, [P_PR_VOICING] = {"VOICING", 0, DRONE_VOICINGS - 1, R_VOICING, 1},
    [P_SNAP] = {"SNAP ALL", 0, 1, R_RESET, 1},
    [P_CHORD] = {"CHORD", 0, DRONE_CHORDS - 1, R_CHORD, 1}, [P_VOICING] = {"VOICING", 0, DRONE_VOICINGS - 1, R_VOICING, 1},
    [P_EACH] = {"EACH GETS", 0, 1, R_EACH, 1},
    [P_TUNING] = {"TUNING", 0, 1, R_TUNING, 1}, [P_AFTER] = {"AFTER KEY", 0, 1, R_AFTER, 1}, [P_GLIDE] = {"GLIDE", 0, 11, R_TIME, 1},
    [P_TIME] = {"SCENE TIME", 0, 11, R_TIME, 1}, [P_RELEASE] = {"RELEASE", 0, 11, R_TIME, 1},
    [P_NOTES] = {"MIDI NOTES", 0, MIDI_MODES - 1, R_NOTES, 1}, [P_CH] = {"MIDI CH", 0, 16, R_CH, 1},
    [P_TOUCH] = {"TOUCH TO", 0, TOUCH_DESTS - 1, R_TOUCH, 1}, [P_TUNE] = {"TUNE", -50, 50, R_CT, 1},
    [P_SO_GLIDE] = {"GLIDE", 0, 127, R_PCT, 1}, [P_SO_RELEASE] = {"RELEASE", 0, 11, R_TIME, 1}, [P_OTHERS] = {"OTHERS", 0, 127, R_PCT, 1},
};
_Static_assert(sizeof TIMES / sizeof TIMES[0] == 12, "PARAM: the times' range");

/* where they are: KNOB 1-4, then PRESETS and ALGORITHM; the page, and its second (its button again) */
static const uint8_t LAYOUT[NPAGES][2][6] = {
    [PG_CLUSTER] = {{P_ROOT, P_SPREAD, P_MORPH, P_XFM, P_TABLE, P_WAVE_A}, {P_FINE, P_WIDTH, P_VOL, P_RING, P_TABLE, P_WAVE_B}},
    [PG_ZOOM] = {{P_OFFSET, P_O_FINE, P_O_VOL, P_O_PAN, P_TABLE, P_O_WAVE}, {P_OFFSET, P_O_FINE, P_O_VOL, P_RESET, P_TABLE, P_O_WAVE}},
    [PG_PERFORM] = {{P_TENSION, P_FOLD, P_VOWEL, P_SPACE, P_CUTOFF, P_RESO}, {P_DRIFT, P_MOTION, P_TIME, P_RELEASE, P_CUTOFF, P_RESO}},
    [PG_FX] = {{P_CUTOFF, P_RESO, P_FOLD, P_SPACE, P_CHORUS, P_ECHO}, {P_REVERB, P_DECAY, P_SHIMMER, P_TONE, P_SHIM_KIND, P_GRAIN}},
    [PG_MOTION] = {{P_RATE, P_M_MORPH, P_M_PAN, P_M_LEVEL, P_COPY, P_SHAPE}, {P_RATE, P_M_PITCH, P_DRIFT, P_MOTION, P_COPY, P_SHAPE}},
    [PG_SETUP] = {{P_NOTES, P_CH, P_TOUCH, P_TUNE, P_THEME, P_LARGE}, {P_SCALE, P_KEY, P_CHORDS_IN, P_SNAP, P_NONE, P_NONE}},
    [PG_CHORD] = {{P_CHORD, P_VOICING, P_EACH, P_SPREAD, P_TABLE, P_WAVE_A}, {P_CHORD, P_TUNING, P_GLIDE, P_AFTER, P_TABLE, P_WAVE_A}},
    [PG_FADE] = {{P_IN, P_OUT, P_TIME, P_RELEASE, P_NONE, P_NONE}, {P_GAP, P_SPEED, P_SWELL, P_LEN, P_PATTERN, P_NONE}},
    [PG_SWEEP] = {{P_SW_RATE, P_TO_CUT, P_TO_RESO, P_TO_FOLD, P_TO_VOWEL, P_SW_SHAPE}, {P_NONE}},       /* MOTION's third */
    [PG_SOLO] = {{P_VOL, P_SO_GLIDE, P_SO_RELEASE, P_OTHERS, P_TABLE, P_WAVE_A}, {P_NONE}},         /* PERFORM's second */
    [PG_RUN] = {{P_STEP, P_SMOOTH, P_STEPS, P_EVERY, P_LANE, P_SPEED}, {P_NONE}},                       /* FADES' third */
    [PG_PROG] = {{P_PR_CHORD, P_PR_ROOT, P_PR_STEPS, P_PR_EVERY, P_PR_GLIDE, P_PR_VOICING}, {P_NONE}},   /* CHORD's third */
    [PG_STRIKE] = {{P_STRIKE, P_RING_OUT, P_LOOP, P_HIT_EVERY, P_VOL, P_SPEED}, {P_NONE}},             /* FADES' fourth */
};
static int two_rows(void)
{
    const uint8_t *b = LAYOUT[ui.page][1];
    return (b[0] | b[1] | b[2] | b[3]) != 0;
}
/* where the table puts oscillator i of a drone, cents from its root, as TENSION has it */
static int32_t table_ct(const cluster_t *c, uint32_t i)
{
    const float o = kSpreadTables[c->table][i] * (float)c->spread * (float)eng.master.tension * (1200.0f / (127.0f * 64.0f));
    return (int32_t)(o + (o < 0.0f ? -0.5f : 0.5f));
}
static int32_t osc_ct(const cluster_t *c, uint32_t i) { return c->root_ct + table_ct(c, i) + c->osc[i].offset_st * 100 + c->osc[i].fine_ct; }

static uint32_t param_at(uint32_t k, int second)
{
    const uint32_t id = LAYOUT[ui.page][second && two_rows()][k];
    return id == P_STEP && ui.lane == LANE_PITCH ? (uint32_t)P_STEP_NOTE : id;
}
static int scale_page(void) { return ui.page == PG_SETUP && ui.second; }
static int in_key(int32_t st) { return eng.scale >> ((uint32_t)(st + 1200) % 12u) & 1u; }
static uint32_t param_next(uint32_t k)           /* what the page's button would bring there */
{
    if (ui.page == PG_SWEEP)
        return LAYOUT[PG_MOTION][0][k];
    if (ui.page == PG_SOLO)
        return LAYOUT[PG_PERFORM][1][k];
    if (ui.page == PG_PERFORM && !ui.second)
        return LAYOUT[PG_SOLO][0][k];
    if (ui.page == PG_RUN)
        return LAYOUT[PG_STRIKE][0][k];
    if (ui.page == PG_STRIKE)
        return LAYOUT[PG_FADE][0][k];
    if (ui.page == PG_PROG)
        return LAYOUT[PG_CHORD][0][k];
    if (ui.page == PG_CHORD && ui.second)
        return LAYOUT[PG_PROG][0][k];
    if (ui.page == PG_FADE && ui.second)
        return ui.lane == LANE_PITCH && !k ? (uint32_t)P_STEP_NOTE : LAYOUT[PG_RUN][0][k];
    if (ui.page == PG_MOTION && ui.second)
        return LAYOUT[PG_SWEEP][0][k];
    return two_rows() ? param_at(k, !ui.second) : (uint32_t)P_NONE;
}

/* a control's value for one drone (n) or one oscillator of the selected drone (n); n is nothing to the others */
static int32_t param_get(uint32_t id, uint32_t n)
{
    const cluster_t *c = &eng.edit[id > P_LAST_DRONE ? ui.cl : n];
    const motion_t *m = &eng.motion[id > P_LAST_DRONE ? 0u : n];
    const osc_param_t *q = &c->osc[id > P_LAST_DRONE && id <= P_LAST_OSC ? n : 0u];
    switch (id) {
    case P_ROOT: case P_FINE: return c->root_ct;
    case P_SPREAD: return c->spread;
    case P_MORPH: return c->morph;
    case P_XFM: return c->xfm;
    case P_WIDTH: return c->width;
    case P_VOL: return c->vol;
    case P_RING: return c->ring;
    case P_TABLE: return c->table;
    case P_WAVE_A: return c->wave_a;
    case P_WAVE_B: return c->wave_b;
    case P_RATE: return m->rate;
    case P_M_MORPH: return m->morph;
    case P_M_PAN: return m->pan;
    case P_M_LEVEL: return m->level;
    case P_M_PITCH: return m->pitch;
    case P_SHAPE: return m->shape;
    case P_COPY: return ui.copy_from;
    case P_IN: return (int32_t)drone_fade_at(m->fade_in, 0);
    case P_OUT: return (int32_t)drone_fade_at(m->fade_out, 1);
    case P_STRIKE: return eng.prog.strike.depth[n & 7u];
    case P_RING_OUT: return (int32_t)DRONE_RING_AT(eng.prog.strike.decay[n & 7u]);
    case P_LOOP: return (int32_t)DRONE_LOOP_AT(eng.prog.strike.loop[n & 7u]);
    case P_HIT_EVERY: return eng.prog.strike.loop[n & 7u] >> 4;
    case P_HITS: return eng.prog.strike.steps[n & 7u];
    case P_OFFSET: return q->offset_st;
    case P_O_FINE: return q->fine_ct;
    case P_O_VOL: return q->vol;
    case P_O_PAN: return q->pan;
    case P_O_WAVE: return q->wave < DRONE_WAVES ? q->wave : -1;
    case P_CUTOFF: return eng.master.cutoff;
    case P_RESO: return eng.master.reso;
    case P_FOLD: return eng.master.fold;
    case P_VOWEL: return eng.master.vowel;
    case P_SPACE: return eng.master.space;
    case P_TENSION: return eng.master.tension;
    case P_DRIFT: return eng.master.drift;
    case P_MOTION: return eng.master.motion;
    case P_CHORUS: return eng.extra.chorus;
    case P_GRAIN: return 127 - eng.extra.grain;             /* (right is longer) */
    case P_ECHO: return (int32_t)DRONE_ECHO_AT(eng.extra.echo);
    case P_GAP: return eng.moves.gap;
    case P_SPEED: return (int32_t)DRONE_SPEED_AT(eng.moves.speed);
    case P_SWELL: return eng.moves.swell;
    case P_LEN: return (int32_t)DRONE_LEN_AT(eng.moves.len);
    case P_PATTERN: return eng.moves.kind;
    case P_SW_RATE: return (int32_t)DRONE_SWEEP_AT(eng.moves.rate);
    case P_TO_CUT: case P_TO_RESO: case P_TO_FOLD: case P_TO_VOWEL: return eng.moves.to[id - P_TO_CUT];
    case P_SW_SHAPE: return eng.moves.shape;
    case P_STEP: case P_STEP_NOTE: return eng.moves.lane[ui.lane][n & 7u];
    case P_SMOOTH: return eng.moves.smooth;
    case P_STEPS: return (int32_t)DRONE_STEPS_AT(eng.moves.steps);
    case P_EVERY: return eng.moves.every;
    case P_LANE: return ui.lane;
    case P_SCALE: return set.scale;
    case P_KEY: return set.key;
    case P_CHORDS_IN: return set.free_chords;
    case P_THEME: return set.theme;
    case P_LARGE: return set.large;
    case P_PR_CHORD: return eng.prog.chord[n & 7u];
    case P_PR_ROOT: return eng.prog.root[n & 7u];
    case P_PR_STEPS: return eng.prog.steps;
    case P_PR_EVERY: return (int32_t)DRONE_PROG_AT(eng.prog.every);
    case P_PR_GLIDE: return eng.prog.glide;
    case P_PR_VOICING: return eng.prog.voicing;
    case P_ON: return c->on;
    case P_OCTAVE: return set.octave;
    case P_SC_NOTES: return (int32_t)scale_up(scale_notes(), set.key);        /* (the notes themselves, C .. B; kept over the key) */
    case P_REVERB: return eng.room.mix;
    case P_DECAY: return (int32_t)DRONE_DECAY_AT(eng.room.decay);
    case P_SHIMMER: return eng.room.shimmer;
    case P_SHIM_KIND: return eng.room.kind;
    case P_TONE: return (int32_t)DRONE_TONE_AT(eng.room.tone);
    case P_CHORD: return set.chord;
    case P_VOICING: return (int32_t)voicing();
    case P_EACH: return note_each();
    case P_TUNING: return !pure();
    case P_AFTER: return then_next();
    case P_GLIDE: return set.glide ? set.glide - 1 : 2;
    case P_TIME: return set.morph_i;
    case P_RELEASE: return set.release_i;
    case P_NOTES: return set.midi_mode;
    case P_CH: return set.midi_ch;
    case P_TOUCH: return set.touch_dest;
    case P_SO_GLIDE: return set.so_glide;
    case P_SO_RELEASE: return set.so_release ? set.so_release - 1 : 2;
    case P_OTHERS: return 127 - set.so_duck;
    case P_TUNE: return set.tune;
    default: return 0;
    }
}

static void param_set(uint32_t id, uint32_t n, int32_t v)
{
    static const osc_param_t PLAIN = {0, 0, 100, 0, WAVE_CLUSTER, 0};
    cluster_t *c = &eng.edit[id > P_LAST_DRONE ? ui.cl : n];
    motion_t *m = &eng.motion[id > P_LAST_DRONE ? 0u : n];
    osc_param_t *q = &c->osc[id > P_LAST_DRONE && id <= P_LAST_OSC ? n : 0u];
    strikes_t *const s = &eng.prog.strike;
    const uint8_t u = (uint8_t)v;
    switch (id) {
    case P_ROOT: case P_FINE: c->root_ct = (int16_t)v; break;
    case P_SPREAD: c->spread = u; break;
    case P_MORPH: c->morph = u; break;
    case P_XFM: c->xfm = u; break;
    case P_WIDTH: c->width = u; break;
    case P_VOL: c->vol = u; break;
    case P_RING: c->ring = u; break;
    case P_TABLE: c->table = u; break;
    case P_WAVE_A: c->wave_a = u; break;
    case P_WAVE_B: c->wave_b = u; break;
    case P_RATE: m->rate = u; break;
    case P_M_MORPH: m->morph = u; break;
    case P_M_PAN: m->pan = u; break;
    case P_M_LEVEL: m->level = u; break;
    case P_M_PITCH: m->pitch = u; break;
    case P_SHAPE: m->shape = u; break;
    case P_COPY: {                                          /* its movement, not its fades */
        const uint8_t in = m->fade_in, out = m->fade_out;
        *m = eng.motion[u];
        m->fade_in = in;
        m->fade_out = out;
        ui.copy_from = u;
        break;
    }
    case P_IN: m->fade_in = (uint8_t)(u + 1u); break;
    case P_OUT: m->fade_out = (uint8_t)(u + 1u); break;
    case P_STRIKE:                                          /* (none set yet: one after the other, so ALL at once is a music box) */
        if (v && !s->depth[n] && !s->steps[n]) {            /* and on: it's to be heard */
            s->steps[n] = (uint8_t)(1u << n);
            c->on = 1;
        }
        s->depth[n] = u;
        break;
    case P_RING_OUT: s->decay[n] = u; break;
    case P_LOOP: s->loop[n] = (uint8_t)((s->loop[n] & 0xF0u) | u); break;
    case P_HIT_EVERY: s->loop[n] = (uint8_t)((s->loop[n] & 15u) | u << 4); break;
    case P_HITS: s->steps[n] = u; break;
    case P_OFFSET: q->offset_st = (int8_t)v; break;
    case P_O_FINE: q->fine_ct = (int8_t)v; break;
    case P_O_VOL: q->vol = u; break;
    case P_O_PAN: q->pan = (int8_t)v; break;
    case P_O_WAVE: q->wave = v < 0 ? WAVE_CLUSTER : u; break;
    case P_RESET: if (v) *q = PLAIN; break;
    case P_CUTOFF: eng.master.cutoff = u; break;
    case P_RESO: eng.master.reso = u; break;
    case P_FOLD: eng.master.fold = u; break;
    case P_VOWEL: eng.master.vowel = u; break;
    case P_SPACE: eng.master.space = u; break;
    case P_TENSION: eng.master.tension = u; break;
    case P_DRIFT: eng.master.drift = u; break;
    case P_MOTION: eng.master.motion = u; break;
    case P_CHORUS: eng.extra.chorus = u; break;
    case P_GRAIN: eng.extra.grain = (uint8_t)(127 - v); break;
    case P_ECHO: eng.extra.echo = u; break;
    case P_GAP: eng.moves.gap = u; break;
    case P_SPEED: eng.moves.speed = u; break;
    case P_SWELL: eng.moves.swell = u; break;
    case P_LEN: eng.moves.len = u; break;
    case P_PATTERN: eng.moves.kind = u; break;
    case P_SW_RATE: eng.moves.rate = u; break;
    case P_TO_CUT: case P_TO_RESO: case P_TO_FOLD: case P_TO_VOWEL: eng.moves.to[id - P_TO_CUT] = u; break;
    case P_SW_SHAPE: eng.moves.shape = u; break;
    case P_STEP: case P_STEP_NOTE: eng.moves.lane[ui.lane][n & 7u] = (int8_t)v; break;
    case P_SMOOTH: eng.moves.smooth = u; break;
    case P_STEPS: eng.moves.steps = u; if (ui.step >= u) ui.step = (uint8_t)(u - 1u); break;
    case P_EVERY: eng.moves.every = u; break;
    case P_LANE: ui.lane = u; break;
    case P_SCALE: set.scale = u; break;
    case P_KEY: set.key = u; break;
    case P_CHORDS_IN: set.free_chords = u; break;
    case P_THEME: set.theme = u; theme_apply(); break;
    case P_LARGE: set.large = u; break;
    case P_SNAP: if (v) { scale_apply(); drone_glide(&eng, 0.5f); drone_snap_all(&eng); ui.dirty = 1; } break;
    case P_PR_CHORD: eng.prog.chord[n & 7u] = u; break;
    case P_PR_ROOT: eng.prog.root[n & 7u] = (int8_t)v; break;
    case P_PR_STEPS: eng.prog.steps = u; break;
    case P_PR_EVERY: eng.prog.every = (uint8_t)(u + 1u); break;
    case P_PR_GLIDE: eng.prog.glide = u; break;
    case P_PR_VOICING: eng.prog.voicing = u; break;
    case P_ON: c->on = u; break;
    case P_OCTAVE: set.octave = (int8_t)v; break;
    case P_SC_NOTES: set.custom = (uint16_t)scale_up((uint32_t)v, 12u - set.key); set.scale = (uint8_t)(NSCALES - 1u); break;
    case P_REVERB: eng.room.mix = u; break;
    case P_DECAY: eng.room.decay = u; break;
    case P_SHIMMER: eng.room.shimmer = u; break;
    case P_SHIM_KIND: eng.room.kind = u; break;
    case P_TONE: eng.room.tone = u; break;
    case P_CHORD: set.chord = u; break;
    case P_VOICING: set.chord_how = (uint8_t)((set.chord_how & ~3u) | u); break;
    case P_EACH: set.chord_how = (uint8_t)((set.chord_how & ~32u) | (v ? 32u : 0u)); eng.prog.each = (uint8_t)(v != 0); break;
    case P_TUNING: set.chord_how = (uint8_t)((set.chord_how & ~8u) | (v ? 8u : 0u)); eng.prog.just = (uint8_t)(v == 0); break;
    case P_AFTER: set.chord_how = (uint8_t)((set.chord_how & ~16u) | (v ? 16u : 0u)); break;
    case P_GLIDE: set.glide = (uint8_t)(v + 1); break;
    case P_TIME: set.morph_i = u; break;
    case P_RELEASE: set.release_i = u; break;
    case P_NOTES: set.midi_mode = u; eng.midi_st = 0; break;
    case P_CH: set.midi_ch = u; break;
    case P_TOUCH: set.touch_dest = u; break;
    case P_SO_GLIDE: set.so_glide = u; break;
    case P_SO_RELEASE: set.so_release = (uint8_t)(v + 1); break;
    case P_OTHERS: set.so_duck = (uint8_t)(127 - v); break;
    case P_TUNE: set.tune = (int8_t)v; break;
    default: break;
    }
}

/* what a control edits now: a bit for each drone, or each oscillator, or bit 0 */
static uint32_t targets(uint32_t id)
{
    if (id == P_EACH && one_drone())             /* (one drone always gets the whole chord) */
        return 0;
    if (id == P_PR_CHORD || id == P_PR_ROOT)
        return ui.pstep_all && eng.prog.steps ? (1u << eng.prog.steps) - 1u : 1u << ui.pstep;
    if (id == P_STEP || id == P_STEP_NOTE)
        return ui.step_all ? (1u << DRONE_STEPS_AT(eng.moves.steps)) - 1u : 1u << ui.step;
    if (id > P_LAST_OSC)
        return 1u;
    if (id > P_LAST_DRONE)
        return ui.osc_all ? (1u << DRONE_OSCS) - 1u : 1u << ui.osc;
    return (ui.all && ui.page != PG_ZOOM && ui.page != PG_SOLO ? 0xFFu : 1u << ui.cl) & (id == P_XFM || id == P_RING ? 0xAAu : 0xFFu);     /* (only 2, 4, 6, 8 take these) */
}
/* the one whose value is shown: the last one chosen, where it's among them */
static uint32_t lead(uint32_t id, uint32_t t)
{
    uint32_t n = id == P_PR_CHORD || id == P_PR_ROOT ? ui.pstep : id == P_STEP || id == P_STEP_NOTE ? ui.step : id > P_LAST_OSC ? 0u : id > P_LAST_DRONE ? ui.osc : ui.cl;
    while (t && !(t >> n & 1u))
        n = (n + 1u) % 8u;
    return n;
}

static void param_text(uint32_t id, int32_t x, char *v)
{
    switch (PARAM[id].reads) {
    case R_PCT: put_pct(v, (uint32_t)x); break;
    case R_NOTE: put_note(v, x); break;
    case R_ST: put(put_sgn(v, x), " ST"); break;
    case R_CT: put(put_sgn(v, x), " CT"); break;
    case R_PAN: if (x) put_n(put(v, x < 0 ? "L " : "R "), x < 0 ? -x : x); else put(v, "CENTRE"); break;
    case R_HZ: {
        const int32_t h = (int32_t)(drone_rate_hz((uint32_t)x) * 100.0f + 0.5f);
        char *p = put_n(v, h / 100);
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        *p++ = (char)('0' + h % 10);
        put(p, " HZ");
        break;
    }
    case R_GRAIN: put(put_n(v, (int32_t)(200.0f * fm_exp2f(-5.3219f * (float)(127 - x) * (1.0f / 127.0f)) + 0.5f)), " MS"); break;
    case R_ECHO: put(put_n(v, (int32_t)(drone_echo_ms((uint32_t)x) + 0.5f)), " MS"); break;
    case R_DECAY: {
        const int32_t s = (int32_t)(drone_decay_s((uint32_t)x) * 10.0f + 0.5f);
        char *p = put_n(v, s / 10);
        *p++ = '.';
        *p++ = (char)('0' + s % 10);
        put(p, " S");
        break;
    }
    case R_SPEED: if (eng.ctl.clk_on) put(v, drone_div_name((uint32_t)x)); else put(put_n(v, (int32_t)(drone_steps_min((uint32_t)x) + 0.5f)), " BPM"); break;
    case R_SPCT: put(put_sgn(v, (x * 100 + (x < 0 ? -32 : 32)) / 64), "%"); break;
    case R_DEG: put_sgn(v, x); break;
    case R_NUM: put_n(v, x); break;
    case R_RING: {                                          /* 0.05 S, 0.31 S, 1.5 S, 12.0 S */
        const int32_t h = (int32_t)(drone_ring_s((uint32_t)x) * 100.0f + 0.5f);
        char *p = put_n(v, h / 100);
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        if (h < 100)
            *p++ = (char)('0' + h % 10);
        put(p, " S");
        break;
    }
    case R_HITS: { uint32_t i; for (i = 0; i < 8u; i++) v[i] = x >> i & 1 ? 'X' : '-'; v[8] = 0; break; }
    case R_ONOFF: put(v, x ? "ON" : "OFF"); break;
    case R_OCT: put_sgn(v, x); break;
    case R_COUNT: if (x) put_n(v, x); else put(v, "OFF"); break;
    case R_SEMI: put_name(v, x * 100); break;
    case R_EVERY: put(put_n(v, 1 << x), x ? " STEPS" : " STEP"); break;
    case R_LANE: { static const char *const N[DRONE_LANES] = {"CUTOFF", "RESONANCE", "BUZZ", "PITCH"}; put(v, N[x & 3]); break; }
    case R_SCALE: put(v, SCALES[x].name); break;
    case R_KEY: put_name(v, x * 100); v[v[1] == '#' ? 2 : 1] = 0; break;
    case R_CHORDS: put(v, x ? "FREE" : "IN SCALE"); break;
    case R_THEME: put(v, THEMES[x].name); break;
    case R_LARGE: put(v, x ? "LARGE" : "NORMAL"); break;
    case R_PATTERN: put(v, drone_gap_name((uint32_t)x)); break;
    case R_SHIM: put(v, drone_shim_name((uint32_t)x)); break;
    case R_DRIFT: put(put_n(v, (x * 15 + 63) / 127), " CT"); break;
    case R_MOTION: put(put_n(v, (x * 100 + 32) / 64), "%"); break;
    case R_FADE_IN: case R_FADE_OUT: put_fade(v, (uint32_t)x, PARAM[id].reads == R_FADE_OUT); break;
    case R_TABLE: put(v, drone_spread_name((uint32_t)x)); break;
    case R_WAVE: put(v, x < 0 ? "AS DRONE" : drone_wave_name((uint32_t)x)); break;
    case R_SHAPE: put(v, SHAPES[x]); break;
    case R_FROM: put_n(put(v, "DRONE "), x + 1); break;
    case R_RESET: put(v, "TURN >"); break;
    case R_CHORD: put(v, drone_chord_name((uint32_t)x)); break;
    case R_VOICING: put(v, VOICINGS[x]); break;
    case R_EACH: put(v, x ? "1 NOTE" : "CHORD"); break;
    case R_TUNING: put(v, x ? "EQUAL" : "PURE"); break;
    case R_AFTER: put(v, x ? "NEXT" : "STAY"); break;
    case R_TIME: put_t(v, (uint32_t)x); break;
    case R_NOTES: put(v, MODES[x]); break;
    case R_CH: if (x) put_n(v, x); else put(v, "ALL"); break;
    default: put(v, DESTS[x]); break;
    }
}

/* a control as a knob shows it. Several that differ: a choice says MIXED, a number is the last one chosen's, after a ~ */
static void param_show(uint32_t id, knob_t *o)
{
    const param_t *p = &PARAM[id];
    const uint32_t t = targets(id), n = lead(id, t);
    uint32_t i;
    int32_t x;
    o->name = p->name;
    o->val[0] = 0;
    o->frac = 255;
    o->mixed = 0;
    if (id == P_NONE)
        return;
    if (!t) {                                    /* cross-FM into an odd drone: there is none */
        put(o->val, id == P_EACH ? "CHORD" : "NONE");
        return;
    }
    x = param_get(id, n);
    for (i = 0; i < 8u; i++)
        if (t >> i & 1u && param_get(id, i) != x) {
            o->mixed = 1;
            break;
        }
    if (o->mixed && p->reads >= R_LIST)
        put(o->val, "MIXED");
    else
        param_text(id, x, o->val);
    if (id != P_FINE && p->reads != R_RESET && p->reads != R_FROM && p->hi - p->lo > 2)
        o->frac = (uint8_t)((x - p->lo) * 127 / (p->hi - p->lo));
}

/* PROG: a step is about to be set. Past the end, the progression grows to it, like the step before; the first of all takes
 * over how the CHORD page has things. It stays on this step while it's worked on, so you hear it */
static void prog_touch(void)
{
    prog_t *p = &eng.prog;
    uint32_t i, any = 0;
    if (!p->steps && !p->every)
        p->every = 1u + 2u, p->voicing = (uint8_t)voicing(), p->each = (uint8_t)note_each(), p->just = (uint8_t)pure();
    for (i = p->steps; i <= ui.pstep; i++) {
        p->chord[i] = i ? p->chord[i - 1u] : set.chord;
        p->root[i] = i ? p->root[i - 1u] : 0;
    }
    if (p->steps <= ui.pstep)
        p->steps = (uint8_t)(ui.pstep + 1u);
    for (i = 0; i < DRONE_CLUSTERS; i++)
        any |= eng.edit[i].on;
    for (i = 0; !any && i < 5u; i++)
        eng.edit[i].on = 1;
    eng.prog_hold = (uint8_t)(ui.pstep + 1u);
    ui.prog_ms = plat_ms();
    ui.dirty = 1;
    ui.redraw = 1;
}

/* a knob: k 0-3 KNOB 1-4, 4 PRESETS, 5 ALGORITHM. Slowly, a detent is the finest step there is; quickly, it goes 3 and
 * then 6 times as far. A choice always goes one along */
static void knob_turn(uint32_t k, int32_t n)
{
    const uint32_t now = plat_ms();
    uint32_t id, t, i, each;
    const param_t *p;
    int32_t to;
    if (!n)
        return;
    each = (now - ui.enc_at[k]) / (uint32_t)(n < 0 ? -n : n);
    ui.enc_at[k] = now;
    ui.turned = 1;
    if (ui.saving) {
        if (k < 4u)
            name_turn(k, n);
        return;
    }
    id = param_at(k, ui.second);
    p = &PARAM[id];
    t = targets(id);
    if (id == P_NONE || !t)
        return;
    if (id <= P_LAST_CHORD)
        gesture(id);
    if (id == P_PR_CHORD || id == P_PR_ROOT)
        prog_touch();
    else if (id == P_PR_STEPS && n > 0 && !eng.prog.steps && !eng.prog.every) {     /* (none yet: the first) */
        ui.pstep = 0;
        prog_touch();
        n = 0;
    }
    if (p->reads >= R_LIST) {
        to = clamp(param_get(id, lead(id, t)) + n, p->lo, p->hi);
        for (i = 0; i < 8u; i++)
            if (t >> i & 1u)
                param_set(id, i, to);
    } else {
        n *= p->step * (each <= 30u ? 6 : each <= 55u ? 3 : 1);
        for (i = 0; i < 8u; i++)
            if (t >> i & 1u)
                param_set(id, i, clamp(param_get(id, i) + n, p->lo, p->hi));
    }
    if (id == P_OFFSET && !ui.osc_all && set.scale) {        /* (in a scale: on to its next note that way) */
        osc_param_t *o = &cl()->osc[ui.osc];
        const int32_t way = n < 0 ? -1 : 1;
        while (!in_key((osc_ct(cl(), ui.osc) + 12050) / 100 - 120) && o->offset_st + way >= -24 && o->offset_st + way <= 24)
            o->offset_st = (int8_t)(o->offset_st + way);
        while (!in_key((osc_ct(cl(), ui.osc) + 12050) / 100 - 120) && o->offset_st - way >= -24 && o->offset_st - way <= 24)
            o->offset_st = (int8_t)(o->offset_st - way);        /* (at the end: back to the last) */
    }
    if (id <= P_LAST_SOUND)
        ui.dirty = 1;
    else
        set_touched();
    if (id >= P_CHORD && id <= P_TUNING)
        chord_play(chord_root(), id == P_EACH);     /* (shared out or whole: from the key's root again) */
    ui.knob_hot = (uint8_t)(k + 1u);
    ui.held_at = now;
    ui.redraw = 1;
    if (ann_on()) {
        knob_t kn;
        char s[44], *q;
        param_show(id, &kn);
        q = put(s, kn.name);
        q = put(q, kn.mixed && p->reads < R_LIST ? " ABOUT " : " ");
        put(q, kn.val);
        ann_say(s, 0, ANN_NOW);
    }
}

static void page_to(uint32_t p)
{
    if (ui.page != PG_CHORD && p == PG_CHORD) {  /* CHORD has a selection of its own: over all eight, as it was left */
        ui.all_was = ui.all;
        ui.all = (uint8_t)!one_drone();
    } else if (ui.page == PG_CHORD && p != PG_CHORD)
        ui.all = ui.all_was;
    ui.saving = ui.save_key = ui.second = 0;
    ui.page = (uint8_t)p;
    eng.prog_hold = ui.prog_went = 0;
    if (ui.pstep >= eng.prog.steps)
        ui.pstep = 0;
    eng.solo = 0;
    eng.lead = eng.lead_on = 0;                  /* (the drone goes back to its own note, and sounds if it's latched) */
    eng.listen = 0;
    ui.solo_lock = 0;
    ui.chord_went = 0;
    ui.msg_until = 0;                            /* (the title shows at once) */
    ui.redraw = 1;
    ui.knob_hot = 0;
    if (ann_on())
        ann_say(PAGE[p], 0, ANN_NOW);
}
