/* SPDX-License-Identifier: MPL-2.0 */
/* GGGZZZ: the app. Part of fm1-base's unity build, after the platform (gfx.c and announce.c are in scope). The
 * engine is dsp/drone_engine.*; its header says which core and which interrupt runs what. */
#include "fastmath.h"
#include "drone_engine.h"

_Static_assert(APP_BLOCK == DRONE_BLOCK, "APP_BLOCK is the engine's block");

/* ------------------------------------------------------------------ audio --- */
static PLAT_POOL drone_mem_t mem;                /* the wavetables and the echo */
static PLAT_POOL drone_t eng;
static volatile uint8_t two_cores, midi_ch;      /* midi_ch: 0 omni, 1 .. 16 */
static volatile uint32_t load_until;             /* plat_ms when an oscillator given up may come back */

#ifdef __PI32V2__                                /* the oscillators run from RAM: reached through a pointer */
#define RENDER_PAIRS PLAT_FAR(drone_render_pairs)
#else
#define RENDER_PAIRS drone_render_pairs
#endif

static void cpu1_job(uint32_t arg)               /* CPU1: its pairs, into its own share */
{
    (void)arg;
    RENDER_PAIRS(&eng, DRONE_PAIRS - DRONE_CPU1_PAIRS, DRONE_PAIRS, &eng.share[1]);
}

static volatile uint8_t hush;                    /* the sound is held down while the flash is written */

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)      /* the audio interrupt, CPU0 */
{
    const float gain = hush ? 0.0f : (float)master_q12 * (1.0f / 4096.0f);
    uint32_t done;
    for (done = 0; done + DRONE_BLOCK <= n; done += DRONE_BLOCK) {
        int handed;
        drone_block_begin(&eng);                 /* the frame both cores read is claimed until the next begin */
        handed = two_cores && plat_cpu2_run(cpu1_job, 0);
        RENDER_PAIRS(&eng, 0, DRONE_PAIRS - DRONE_CPU1_PAIRS, &eng.share[0]);
        if (!handed || plat_cpu2_wait() != 0)
            cpu1_job(0);                         /* one core, or the second was given up: do it here */
        drone_block_finish(&eng, lr + 2u * done, gain);
    }
}

void app_tick(void)                              /* 1 kHz, the timer interrupt, CPU0 (over the render) */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, ch = midi_ch;
        if (st >= 0xF8u)
            drone_clock(&eng, st);
        if (st >= 0x80u && st < 0xF0u && (!ch || (st & 0x0Fu) == ch - 1u))
            drone_midi(&eng, st, (pkt >> 16) & 0x7Fu, (pkt >> 24) & 0x7Fu);
    }
    drone_control_tick(&eng);
}

void app_overload(void)                          /* over 90 % of the block: each cluster gives up an oscillator */
{
    if (eng.shed < 3u && (int32_t)(plat_ms() - load_until) > -3900)
        eng.shed++;
    load_until = plat_ms() + 4000u;
}

void app_panic(void)
{
    uint32_t i;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        eng.edit[i].on = eng.other[i].on = eng.touch[i] = 0;
}

/* --------------------------------------------------------------- settings --- */
#define SET_MAGIC 0x31425A42u                    /* "BZB1" */
typedef struct {
    uint32_t magic;
    uint8_t version, scene, morph_i, release_i;  /* the times: indices into TIMES */
    uint8_t touch_dest, midi_mode, midi_ch;
    int8_t octave, tune;
    uint8_t chord, chord_how;                    /* the CHORD page: voicing | one drone << 2 | equal << 3 | then next << 4 | over all: a note each << 5 */
    uint8_t glide;                               /* its glide: 1 + an index into TIMES; 0 = 0.5 s */
    uint8_t so_glide, so_release, so_duck;       /* the SOLO page: 0 none .. 127; 1 + an index into TIMES, 0 = 0.5 s; how far the others go down */
    int8_t so_octave;
    uint8_t scale, key, free_chords, rsv;        /* the SCALE page: an index into SCALES; 0 .. 11, C .. B; chords as they are, or kept to it */
    uint16_t custom, rsv2;                       /* the scale made on the keys: a bit for each semitone over the key */
} settings_t;
#define SET_SIZE_14 16u                          /* to 0.15: without SOLO's; 0.16: without SCALE's */
#define SET_SIZE_16 20u
static settings_t set;
static drone_scene_t scenes[DRONE_SCENES];
static prog_t progs[DRONE_SCENES];               /* and each one's progression, an object of its own: the scenes' is full */

static const uint16_t TIMES[] = {1, 2, 5, 10, 20, 30, 40, 60, 80, 100, 120, 150};     /* tenths of a second */
#define NTIMES ((int32_t)(sizeof TIMES / sizeof TIMES[0]))
static float secs(uint32_t i) { return (float)TIMES[i % (uint32_t)NTIMES] * 0.1f; }

static void settings_defaults(void)
{
    static const settings_t D = {SET_MAGIC, 1, 0, 5, 3, TOUCH_VOLUME, MIDI_TRANSPOSE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    set = D;
}

/* the scales: a bit for each semitone over the key. The first is none; the last is the one made on the keys */
static const struct { const char *name; uint16_t notes; } SCALES[] = {
    {"OFF", 0xFFF}, {"MAJOR", 2741}, {"MINOR", 1453}, {"HARM MIN", 2477}, {"DORIAN", 1709}, {"PHRYGIAN", 1451}, {"LYDIAN", 2773},
    {"MIXOLYD", 1717}, {"LOCRIAN", 1387}, {"PHRYG DOM", 1459}, {"HIRAJOSHI", 397}, {"MAJ PENTA", 661}, {"MIN PENTA", 1193},
    {"BLUES", 1257}, {"WHOLE", 1365}, {"CUSTOM", 0},
};
#define NSCALES (sizeof SCALES / sizeof SCALES[0])
static uint32_t scale_notes(void)                /* over the key */
{
    const uint32_t m = set.scale == NSCALES - 1u ? set.custom : SCALES[set.scale].notes;
    return m ? m : 0xFFFu;
}
static uint32_t scale_up(uint32_t m, uint32_t by) { return (m << by | m >> (12u - by)) & 0xFFFu; }    /* 0 .. 12 semitones */
static void scale_apply(void)
{
    eng.scale = (uint16_t)scale_up(scale_notes(), set.key);
    eng.scale_chords = (uint8_t)(set.scale && !set.free_chords);
}

static void settings_apply(void)
{
    scale_apply();
    eng.touch_dest = set.touch_dest;
    eng.midi_mode = set.midi_mode;
    eng.octave = set.octave;
    eng.tune_ct = set.tune;
    midi_ch = set.midi_ch;
    drone_set_release(&eng, secs(set.release_i) * 0.8f);
    eng.lead_duck = set.so_duck;
    drone_set_lead(&eng, (float)set.so_glide * (float)set.so_glide * (1.5f / 16129.0f), secs(set.so_release ? set.so_release - 1u : 2u));
}

static void storage_load(void)
{
    uint32_t i;
    int n = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    if (n == (int)SET_SIZE_14 || n == (int)SET_SIZE_16) {
        memset((uint8_t *)&set + n, 0, sizeof set - (uint32_t)n);
        n = (int)sizeof set;
    }
    if (n != (int)sizeof set || set.scale >= NSCALES || set.key > 11u || set.custom > 0xFFFu || set.so_glide > 127u || set.so_release > NTIMES || set.so_duck > 127u || set.so_octave < -2 || set.so_octave > 2 || set.magic != SET_MAGIC || set.version != 1u || set.scene >= DRONE_SCENES
        || set.morph_i >= NTIMES || set.release_i >= NTIMES || set.touch_dest >= TOUCH_DESTS
        || set.midi_mode >= MIDI_MODES || set.midi_ch > 16u || set.octave < -2 || set.octave > 2 || set.tune < -50
        || set.tune > 50 || set.chord >= DRONE_CHORDS || (set.chord_how & 3u) >= DRONE_VOICINGS || set.chord_how > 63u || set.glide > NTIMES)
        settings_defaults();
    n = plat_store_load(OBJ_SCENES, scenes, sizeof scenes);
    if (n == (int)(DRONE_SCENES * DRONE_SCENE_V1_SIZE) || n == (int)(DRONE_SCENES * DRONE_SCENE_V2_SIZE)) {    /* 0.1's and 0.2's, or to 0.13: spread out in place, the last first */
        static uint8_t one[DRONE_SCENE_V2_SIZE];
        const uint32_t size = (uint32_t)n / DRONE_SCENES;
        for (i = DRONE_SCENES; i-- > 0u;) {
            memcpy(one, (const uint8_t *)scenes + i * size, size);
            if (!drone_scene_upgrade(one, size, &scenes[i]))
                scenes[i].version = 0;
        }
        n = (int)sizeof scenes;
    }
    for (i = 0; i < DRONE_SCENES; i++)
        if (n != (int)sizeof scenes || !drone_scene_valid(&scenes[i]))
            drone_scene_factory(i, &scenes[i]);
    n = plat_store_load(OBJ_PROGS, progs, sizeof progs);
    if (n == (int)(DRONE_SCENES * DRONE_PROG_V1_SIZE)) {     /* to 0.19, without the strikes: spread out in place, the last first */
        uint8_t one[DRONE_PROG_V1_SIZE];
        for (i = DRONE_SCENES; i-- > 0u;) {
            memcpy(one, (const uint8_t *)progs + i * DRONE_PROG_V1_SIZE, sizeof one);
            memset(&progs[i], 0, sizeof progs[i]);
            memcpy(&progs[i], one, sizeof one);
        }
        n = (int)sizeof progs;
    }
    for (i = 0; i < DRONE_SCENES; i++)
        if (n != (int)sizeof progs || !drone_prog_valid(&progs[i]))
            memset(&progs[i], 0, sizeof progs[i]);
}

void app_init(void)
{
    uint32_t f;
    drone_init(&eng, &mem);
    storage_load();
    settings_apply();
    f = plat_lock();
    drone_scene_recall(&eng, &scenes[set.scene], 0.1f);
    eng.prog = progs[set.scene];
    app_panic();                                 /* it starts silent: a white key brings a cluster in */
    plat_unlock(f);
    touch_on(1);
    two_cores = plat_cpu2_set(1) == 0;           /* only here: before the audio and the timers start */
}

/* --------------------------------------------------------------------- UI --- */
enum { PG_CLUSTER, PG_ZOOM, PG_PERFORM, PG_FX, PG_MOTION, PG_SETUP, PG_CHORD, PG_FADE, PG_SWEEP, PG_SOLO, PG_RUN, PG_PROG, PG_STRIKE, NPAGES };
static const char *const PAGE[NPAGES] = {"DRONE", "OSC ZOOM", "PERFORM", "EFFECTS", "MOTION", "SETUP", "CHORD", "FADES", "SWEEP", "SOLO", "RUNNER", "PROG", "STRIKE"};
static struct {
    uint32_t keys, btn, down_at[NKEYS];
    uint32_t msg_until, set_at, held_at, loud_at, panic_at, write_at, saves;
    uint8_t page, cl, osc, redraw, saving, scene, blended, dirty, hot, held_used, full;
    uint32_t pick_keys;                          /* keys that went down on a page where they pick, not play */
    uint32_t peek_at;                            /* a page button went down: held, its page goes when it's let go */
    uint16_t punch_on;                           /* the punch-ins latched, a bit each */
    uint8_t peek_b, peek_from, turned;           /* (turned: a knob moved while it was held) */
    uint8_t all, osc_all;                        /* SELECT past 8 (or past 6 in OSC ZOOM): every one of them */
    uint8_t all_was;                             /* the selection before CHORD, which keeps its own */
    uint8_t save_key, rec_done, copy_from;
    uint8_t pstep, pstep_all, prog_went, progs_new;      /* PROG: as RUNNER's; a key has set the step SELECT is on */
    uint32_t prog_ms;                            /* when it was last edited: it stays on that step a moment */
    uint8_t step, step_all, lane;                /* RUNNER: the step SELECT is on, or all of them; which lane */
    uint8_t spread_was[DRONE_CLUSTERS];          /* each drone's spread before a chord went into it */
    uint8_t chord_went;                          /* AFTER KEY = NEXT: a key has put its chord in the selected drone */
    uint32_t save_at, rec_at, enc_at[2 + 4];
    uint8_t latch, latch_used, solo_lock, pick_solo;     /* ARP: every punch-in latches; used while held */
    uint8_t second, peek_second;                 /* the page's second page is up */
    int8_t chord_note;                           /* the chord over all eight: its root, semitones from C4; -128 none yet */
    uint8_t knob_hot;                            /* the knob just turned, 1 .. 4 */
    char msg[2][28];
    char name[12];                               /* the save page's: what the scene will be called */
    uint8_t name_at, idea;
    uint32_t edit_at;                            /* the last turn of a knob, and which: one undo a gesture */
    uint8_t edit_id;
} ui;
static uint8_t backup_held;
void app_say(const char *a, const char *b);

static const uint8_t WHITE[16] = PLAT_WHITE_KEYS, BLACK[11] = PLAT_BLACK_KEYS;
static const char *const PUNCH[DRONE_PUNCHES] = {"X-FM SURGE", "RING CRUSH", "SUB -1 OCT", "SUB -2 OCT", "SWARM FLARE",
    "FILTER SWELL", "GRAIN FREEZE", "STEREO SPIN", "TAPE SAG", "MUTATE", "PANIC"};
static const char *const MODES[MIDI_MODES] = {"TRANSPOSE", "POLY LATCH", "GATED PAD"};
static const char *const DESTS[TOUCH_DESTS] = {"VOLUME", "FOLD", "X-FM"};
static const uint16_t HUE[DRONE_CLUSTERS] = {RGB(255, 96, 64), RGB(255, 144, 40), RGB(255, 200, 48), RGB(176, 224, 64),
    RGB(64, 216, 144), RGB(56, 192, 240), RGB(120, 144, 255), RGB(216, 120, 240)};

static char *put(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *put_n(char *p, int32_t v)
{
    char t[12];
    uint32_t n = 0, u = (uint32_t)(v < 0 ? -v : v);
    if (v < 0)
        *p++ = '-';
    do t[n++] = (char)('0' + u % 10u); while (u /= 10u);
    while (n)
        *p++ = t[--n];
    *p = 0;
    return p;
}
static char *put_sgn(char *p, int32_t v) { if (v > 0) *p++ = '+'; return put_n(p, v); }
static char *put_t(char *p, uint32_t i)          /* TIMES[i] as seconds */
{
    p = put_n(p, TIMES[i] / 10);
    if (TIMES[i] < 100u) {
        *p++ = '.';
        *p++ = (char)('0' + TIMES[i] % 10u);
    }
    return put(p, " S");
}
static char *put_name(char *p, int32_t ct)       /* cents from C4 as the nearest note, ten octaves either way */
{
    static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int32_t n = (ct + 12050) / 100;
    return put_n(put(p, N[n % 12]), n / 12 - 6);
}
static char *put_note(char *p, int32_t ct)       /* the same, with the cents left over (a root: -4800 and up) */
{
    const int32_t r = (ct + 12050) % 100 - 50;
    p = put_name(p, ct);
    if (r) {
        *p++ = ' ';
        p = put_sgn(p, r);
    }
    return p;
}
static char *put_pct(char *p, uint32_t v) { p = put_n(p, (int32_t)(v * 100u + 63u) / 127); return put(p, "%"); }

void app_say(const char *a, const char *b)
{
    uint32_t i;
    for (i = 0; i < 27u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 27u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1400u;
    ui.redraw = 1;
    if (ann_on()) {
        char t[60], *p = put(t, ui.msg[0]);
        *p++ = ' ';
        put(p, ui.msg[1]);
        ann_say(t, 0, ANN_NOW);
    }
}

/* ---- the four knobs of each page: the page's button again gives the second page ---- */
typedef struct { const char *name; char val[20]; uint8_t frac, mixed; } knob_t;      /* frac: the bar, 0 .. 127; 255 none */
/* ---- undo (REC) and redo (REC held): whole scenes, before each change. hist[at] is where we are, not stored until
 * we leave it; below it what was, above it what was undone ---- */
#define UNDOS 14u
typedef struct { drone_scene_t s; prog_t p; uint8_t scene, dirty; } undo_t;
static PLAT_POOL undo_t hist[UNDOS + 1u];
static uint8_t hist_at, hist_top;

static void hist_keep(undo_t *u)
{
    memset(&u->s, 0, sizeof u->s);
    drone_scene_capture(&eng, &u->s);
    u->p = eng.prog;
    u->scene = ui.scene;
    u->dirty = ui.dirty;
}

static void undo_mark(void)                      /* before a change */
{
    hist_keep(&hist[hist_at]);
    if (hist_at && !memcmp(&hist[hist_at - 1u].s, &hist[hist_at].s, sizeof hist[0].s)
        && !memcmp(&hist[hist_at - 1u].p, &hist[hist_at].p, sizeof hist[0].p)) {
        hist_top = hist_at;                      /* (nothing had changed since the last mark) */
        return;
    }
    if (hist_at == UNDOS) {                      /* full: the oldest goes */
        uint32_t i;
        for (i = 0; i < UNDOS; i++)
            hist[i] = hist[i + 1u];
    } else
        hist_at++;
    hist_top = hist_at;
}

static void undo_go(int back)
{
    uint32_t i, f;
    uint8_t on[DRONE_CLUSTERS];
    undo_t *u;
    if (back ? !hist_at : hist_at >= hist_top) {
        app_say(back ? "UNDO" : "REDO", "NOTHING MORE");
        return;
    }
    hist_keep(&hist[hist_at]);
    hist_at = (uint8_t)(back ? hist_at - 1u : hist_at + 1u);
    u = &hist[hist_at];
    f = plat_lock();
    for (i = 0; i < DRONE_CLUSTERS; i++)         /* what's sounding stays sounding: undo changes settings, not playing */
        on[i] = eng.edit[i].on;
    drone_scene_recall(&eng, &u->s, 0.3f);
    eng.prog = u->p;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        eng.edit[i].on = on[i];
    plat_unlock(f);
    ui.scene = u->scene;
    ui.dirty = u->dirty;
    ui.blended = 0;
    app_say(back ? "UNDONE" : "REDONE", "HOLD REC: REDO");
}

static void gesture(uint32_t id)                 /* a knob is about to change something: the start of a turn is marked */
{
    const uint32_t now = plat_ms();
    if (id != ui.edit_id || now - ui.edit_at > 900u)
        undo_mark();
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
    P_TIME, P_RELEASE, P_NOTES, P_CH, P_TOUCH, P_TUNE, P_SO_GLIDE, P_SO_RELEASE, P_OTHERS, P_LANE, P_SCALE, P_KEY, P_CHORDS_IN,
    P_OCTAVE, P_SC_NOTES,                        /* (from a computer only: the panel has buttons and keys for them) */
    NPARAMS
};
/* how a value reads; from R_LIST on it is a choice: a turn goes one along, and for several at once all take the same */
enum { R_PCT, R_NOTE, R_ST, R_CT, R_PAN, R_HZ, R_GRAIN, R_ECHO, R_DECAY, R_SPEED, R_SPCT, R_DEG, R_DRIFT, R_MOTION, R_RING, R_LIST, R_FADE_IN = R_LIST, R_FADE_OUT, R_TABLE,
       R_WAVE, R_PATTERN, R_SHIM, R_SHAPE, R_FROM, R_RESET, R_CHORD, R_VOICING, R_EACH, R_TUNING, R_AFTER, R_TIME, R_NOTES, R_CH, R_TOUCH, R_NUM, R_EVERY, R_LANE, R_SCALE, R_KEY, R_CHORDS, R_COUNT, R_SEMI, R_ONOFF, R_OCT, R_HITS };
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
    [PG_SETUP] = {{P_NOTES, P_CH, P_TOUCH, P_TUNE, P_NONE, P_NONE}, {P_SCALE, P_KEY, P_CHORDS_IN, P_SNAP, P_NONE, P_NONE}},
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

/* ---- scenes ---- */
static void scene_name(char *p, uint32_t i) { put(put(put_n(p, (int32_t)i + 1), " "), scenes[i].name); }

/* SAVE, with drones sounding: the sound ducks first (it glides, 6 ms), the pause comes in the silence, and it's back */
static void scenes_write(void)
{
    char t[20];
    int rc = backup_held ? -1 : plat_store_save(OBJ_SCENES, scenes, sizeof scenes);
    if (!rc && ui.progs_new) {
        rc = plat_store_save(OBJ_PROGS, progs, sizeof progs);
        ui.progs_new = (uint8_t)(rc != 0);
    }
    ui.write_at = 0;
    if (!backup_held)
        settings_save();                         /* (the one pause does for both) */
    hush = 0;
    scene_name(t, set.scene);
    app_say(rc ? "NOT SAVED" : "SAVED", t);
}

static void scene_save(uint32_t i)
{
    uint32_t n = sizeof ui.name;
    while (n && (!ui.name[n - 1u] || ui.name[n - 1u] == ' '))
        ui.name[--n] = 0;                        /* no spaces after it */
    if (!ui.name[0])
        put_n(put(ui.name, "SCENE "), (int32_t)i + 1);
    memcpy(scenes[i].name, ui.name, sizeof ui.name);
    drone_scene_capture(&eng, &scenes[i]);
    if (memcmp(&progs[i], &eng.prog, sizeof progs[i])) {
        progs[i] = eng.prog;
        ui.progs_new = 1;                        /* (written only when there's a new one: the pause is shorter) */
    }
    ui.saving = ui.dirty = 0;
    set.scene = ui.scene = (uint8_t)i;
    hush = 1;
    ui.write_at = plat_ms() | 1u;
}

#define SAVE_HOLD 700u                           /* ms: a scene's key held this long writes over it */
static void scene_go(uint32_t i, int half)       /* glide to it, or halfway from here */
{
    char t[20];
    uint32_t f;
    undo_mark();
    f = plat_lock();
    if (half) {
        drone_scene_blend(&eng, &scenes[i]);
        ui.blended = (uint8_t)(i + 1u);
    } else {
        drone_scene_recall(&eng, &scenes[i], secs(set.morph_i));
        eng.prog = progs[i];
        ui.scene = (uint8_t)i;
        ui.blended = 0;
    }
    plat_unlock(f);
    ui.chord_note = -128;                        /* (other roots now) */
    ui.dirty = 0;
    if (!ui.blended) {
        set.scene = (uint8_t)i;
        set_touched();
    }
    scene_name(t, i);
    app_say(ui.blended ? "HALFWAY TO" : "MORPHING TO", t);
}

/* STRIKE: an upper white key is a step of the selected drone, or of all. The first one makes a drone a struck one */
static void step_key(uint32_t i)
{
    strikes_t *const s = &eng.prog.strike;
    const int on = !(s->steps[ui.cl] >> i & 1u);
    char t[8];
    uint32_t n;
    undo_mark();
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        if (!ui.all && n != ui.cl)
            continue;
        s->steps[n] = (uint8_t)(on ? s->steps[n] | 1u << i : s->steps[n] & ~(1u << i));
        if (on && !s->depth[n]) {
            s->depth[n] = 127;
            eng.edit[n].on = 1;
        }
    }
    ui.dirty = 1;
    ui.redraw = 1;
    put_n(t, (int32_t)i + 1);
    if (ann_on())
        ann_say(on ? "HIT ON STEP " : "NO HIT ON STEP ", t, ANN_NOW);
}

static void scene_key(uint32_t i)                /* an upper white key went down */
{
    uint32_t j;
    if (ui.saving) {
        ui.save_key = (uint8_t)(i + 1u);
        ui.save_at = plat_ms();
        ui.redraw = 1;
        return;
    }
    for (j = 0; j < DRONE_SCENES; j++)
        if (j != i && (ui.keys >> WHITE[8u + j] & 1u))
            break;                               /* another scene key is held: halfway between the two */
    scene_go(i, j < DRONE_SCENES);
}

/* ---- the panel ---- */

/* OSC ZOOM: every key is a note, for the oscillator SELECT is on: exactly that note, whatever the table adds, and past
 * the two octaves an oscillator reaches, the nearest octave of it. ALL six: the drone's root goes there, its shape kept */
static void zoom_note(uint32_t k)
{
    const int32_t note = drone_snap(&eng, (int32_t)k - 7) * 100;     /* key 0 is F3 */
    cluster_t *c = cl();
    char t[12];
    undo_mark();
    if (ui.osc_all)
        c->root_ct = (int16_t)note;
    else {
        const int32_t d = note - c->root_ct - table_ct(c, ui.osc);
        int32_t st = (d + 12050) / 100 - 120;            /* to the nearest semitone, below nought too */
        const int32_t fine = d - st * 100;
        while (st > 24)
            st -= 12;
        while (st < -24)
            st += 12;
        c->osc[ui.osc].offset_st = (int8_t)st;
        c->osc[ui.osc].fine_ct = (int8_t)fine;
    }
    if (!ui.osc_all)
        eng.moves.chords &= (uint8_t)~(1u << ui.cl);     /* (made by hand now) */
    ui.dirty = 1;
    ui.redraw = 1;
    put_name(t, ui.osc_all ? note : osc_ct(c, ui.osc));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

/* CHORD: every key is a note */
static void chord_key(uint32_t k)
{
    const int32_t root = drone_snap(&eng, (int32_t)k - 7);         /* key 0 is F3 */
    char t[24], *p;
    if (one_drone() && then_next() && ui.chord_went)     /* the last key's chord is in; this one's goes to the next drone */
        ui.cl = (uint8_t)((ui.cl + 1u) % DRONE_CLUSTERS);
    ui.chord_went = 1;
    undo_mark();
    if (!one_drone())
        ui.chord_note = (int8_t)root;
    chord_play(root, 1);
    p = put_name(t, root * 100);
    *p++ = ' ';
    put(p, drone_chord_name_at(&eng, root, set.chord));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

/* PROG: a key is the step's root, and the next key goes to the next step: play them in. The chord's kind is the one before's */
static void prog_key(uint32_t k)
{
    char t[24], *p;
    undo_mark();
    if (ui.prog_went && !ui.pstep_all)
        ui.pstep = (uint8_t)((ui.pstep + 1u) & 7u);
    ui.pstep_all = 0;
    ui.prog_went = 1;
    prog_touch();
    eng.prog.root[ui.pstep] = (int8_t)drone_snap(&eng, (int32_t)k - 7);
    p = put_name(t, eng.prog.root[ui.pstep] * 100);
    *p++ = ' ';
    put(p, drone_chord_name_at(&eng, eng.prog.root[ui.pstep], eng.prog.chord[ui.pstep]));
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

static uint32_t solo_here(void)                  /* the solo of the oscillator OSC ZOOM is on; 0 none */
{
    return ui.page == PG_ZOOM && !ui.osc_all ? 1u + ui.cl * DRONE_OSCS + ui.osc : 0u;
}

static void punches_off(void)
{
    uint32_t i;
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (ui.punch_on >> i & 1u && !(ui.keys >> BLACK[i] & 1u))
            eng.punch[i] = 0;
    ui.punch_on = 0;
    ui.redraw = 1;
}

/* SOLO: the keys play one drone, a note at a time, over the others as they are. The last key down has it; let go, the one
 * before it that's still held. Black keys and white: all notes, so what's latched stays and nothing else can be hit */
static void lead_play(void)
{
    uint32_t i, best = NKEYS, f;
    const uint32_t held = ui.keys & ui.pick_keys;
    if (ui.page != PG_SOLO)
        return;
    for (i = 0; i < NKEYS; i++)
        if (held >> i & 1u && (best == NKEYS || (int32_t)(ui.down_at[i] - ui.down_at[best]) >= 0))
            best = i;
    f = plat_lock();
    eng.lead = (uint8_t)(1u + ui.cl);
    if (best < NKEYS) {
        eng.lead_ct = (int16_t)(drone_snap(&eng, (int32_t)best - 7 + set.so_octave * 12) * 100);
        eng.lead_press = (uint8_t)(touch_sensed(best) ? touch_pressure(best) : 0u);
        eng.lead_on = 1;
    } else if (!latching())                      /* (ARP latched: the last note stays) */
        eng.lead_on = 0;
    plat_unlock(f);
}

static void key_change(uint32_t k, int down, uint32_t now)
{
    uint32_t i;
    if (down)
        ui.down_at[k] = now;
    if (!down && (ui.pick_keys >> k & 1u)) {     /* (as it went down, whatever the page is now) */
        ui.pick_keys &= ~(1u << k);
        ui.redraw = 1;
        return;
    }
    if (down && ui.page == PG_PROG && !ui.saving) {
        ui.pick_keys |= 1u << k;
        prog_key(k);
        return;
    }
    if (down && ui.page == PG_CHORD && !ui.saving) {
        ui.pick_keys |= 1u << k;
        chord_key(k);
        if (eng.prog.steps)
            app_say("PROG IS PLAYING", "ITS CHORDS WIN");
        return;
    }
    if (down && scale_page() && !ui.saving) {    /* a note of the scale on or off; what was a named one becomes your own */
        const uint32_t bit = 1u << (k + 5u + 12u - set.key) % 12u;
        const uint32_t m = scale_notes() ^ bit;
        char t[8];
        ui.pick_keys |= 1u << k;
        if (!m) {
            app_say("SCALE", "KEEPS ONE NOTE");
            return;
        }
        set.custom = (uint16_t)m;
        set.scale = (uint8_t)(NSCALES - 1u);
        scale_apply();
        set_touched();
        ui.redraw = 1;
        put_name(t, ((int32_t)k - 7) * 100);
        t[t[1] == '#' ? 2 : 1] = 0;
        if (ann_on())
            ann_say(t, m & bit ? " ON" : " OFF", ANN_NOW);
        return;
    }
    if (down && ui.page == PG_SOLO && !ui.saving) {
        char t[8];
        ui.pick_keys |= 1u << k;
        ui.redraw = 1;
        if (ui.btn >> B_ARP & 1u)
            ui.latch_used = 1;                   /* (held with ARP: the note stays when that's let go, until the next) */
        hit(ui.cl);
        put_name(t, drone_snap(&eng, (int32_t)k - 7 + set.so_octave * 12) * 100);
        if (ann_on())
            ann_say(t, 0, ANN_NOW);
        return;
    }
    if (down && ui.page == PG_ZOOM && !ui.saving) {
        ui.pick_keys |= 1u << k;
        if (ui.btn >> B_ARP & 1u) {              /* with ARP held: alone, or not any more; the note stays */
            ui.solo_lock = (uint8_t)(ui.solo_lock ? 0u : solo_here());
            ui.latch_used = 1;
            ui.pick_solo = 0;
            ui.redraw = 1;
        } else {
            ui.pick_solo = 1;
            zoom_note(k);
        }
        return;
    }
    for (i = 0; i < 8u; i++) {
        if (WHITE[i] == k) {                     /* a touchplate: a tap latches, a hold swells */
            if (down) {
                hit(i);
                if (ui.cl != i) {
                    ui.cl = (uint8_t)i;
                    ui.redraw = 1;
                }
            } else {
                eng.touch[i] = 0;
                if (now - ui.down_at[k] < 260u) {
                    eng.edit[i].on ^= 1u;
                    ui.dirty = 1;
                    if (ann_on())
                        ann_say(eng.edit[i].on ? "DRONE ON" : "DRONE OFF", 0, ANN_NOW);
                }
                ui.redraw = 1;
            }
            return;
        }
        if (WHITE[8u + i] == k) {
            if (down && ui.page == PG_STRIKE && !ui.saving) {
                ui.pick_keys |= 1u << k;
                step_key(i);
            } else if (down)
                scene_key(i);
            else if (ui.save_key == i + 1u) {    /* let go too soon: nothing is written */
                char t[20];
                ui.save_key = 0;
                scene_name(t, i);
                app_say("HOLD IT TO WRITE OVER", t);
            }
            return;
        }
    }
    for (i = 0; i < DRONE_PUNCHES; i++) {
        if (BLACK[i] != k)
            continue;
        if (!down) {
            if (!(ui.punch_on >> i & 1u))
                eng.punch[i] = 0;
        } else if (i < PUNCH_MUTATE && (ui.punch_on >> i & 1u)) {     /* latched: this press lets it go */
            ui.punch_on &= (uint16_t)~(1u << i);
            ui.pick_keys |= 1u << k;             /* (and is nothing more than that) */
            eng.punch[i] = 0;
            ui.redraw = 1;
            return;
        } else if (i < PUNCH_MUTATE && latching()) {
            ui.punch_on |= (uint16_t)(1u << i);
            ui.latch_used = 1;
        } else if (i == PUNCH_MUTATE) {
            undo_mark();
            drone_mutate(&eng);
            ui.dirty = 1;
        } else if (i == PUNCH_PANIC) {
            app_panic();
            punches_off();
            eng.punch[i] = 127;
        }
        ui.hot = (uint8_t)(down ? i + 1u : 0u);
        ui.redraw = 1;
        return;
    }
}

static void keys_held(void)                      /* pressure: the touchplates and the punch-ins */
{
    const uint32_t play = ui.keys & ~ui.pick_keys, now = plat_ms();
    uint32_t i, solo = ui.solo_lock;
    if (ui.page == PG_ZOOM && ui.pick_solo && solo_here())      /* a note held past a tap: that oscillator alone. A silent drone: at once */
        for (i = 0; i < NKEYS; i++)
            if ((ui.keys & ui.pick_keys) >> i & 1u && (!cl()->on || now - ui.down_at[i] > 220u))
                solo = solo_here();
    lead_play();
    if (solo != eng.solo) {
        eng.solo = (uint8_t)solo;
        ui.redraw = 1;
    }
    for (i = 0; i < 8u; i++)
        if (play >> WHITE[i] & 1u)
            eng.touch[i] = (uint8_t)(56u + touch_pressure(WHITE[i]) * 71u / 127u);
    for (i = 0; i < PUNCH_MUTATE; i++)
        if (play >> BLACK[i] & 1u) {             /* the top row (C#5 up) has no pressure: all the way */
            uint32_t deep = i == PUNCH_XFM || i == PUNCH_FILTER || i == PUNCH_FREEZE;
            const uint8_t v = deep && touch_sensed(BLACK[i]) ? (uint8_t)(48u + touch_pressure(BLACK[i]) * 79u / 127u) : 127u;
            if (!(ui.punch_on >> i & 1u) || v > eng.punch[i])       /* latched: it stays at the hardest press */
                eng.punch[i] = v;
        }
}

static void octave_step(int32_t n)
{
    char t[8];
    int8_t *o = ui.page == PG_SOLO ? &set.so_octave : &set.octave;     /* (in SOLO: only the one you play) */
    *o = (int8_t)clamp(*o + n, -2, 2);
    set_touched();
    put_sgn(t, *o);
    app_say(ui.page == PG_SOLO ? "SOLO OCTAVE" : "OCTAVE", t);
}

static void chord_where(void)                    /* CHORD has a selection of its own, kept: over all, or into one */
{
    if (ui.page != PG_CHORD)
        return;
    set.chord_how = (uint8_t)((set.chord_how & ~4u) | (ui.all ? 0u : 4u));
    ui.chord_went = 0;
    set_touched();
}

/* where SELECT is: a drone, 0 .. 7, or 8 for ALL. In OSC ZOOM: an oscillator, 0 .. 47, drone after drone; with all six, by drones */
static void select_said(void)
{
    char t[8], *p = put_n(t, ui.cl + 1);
    if (ui.solo_lock)
        ui.solo_lock = (uint8_t)solo_here();     /* (a solo goes along) */
    ui.turned = 1;
    ui.redraw = 1;
    if (!ann_on())
        return;
    if (ui.page != PG_ZOOM)
        ann_say(ui.all ? "ALL DRONES" : "DRONE ", ui.all ? 0 : t, ANN_NOW);
    else {
        *p++ = '.';
        if (ui.osc_all)
            put(p, "ALL");
        else
            put_n(p, ui.osc + 1);
        ann_say("OSC ", t, ANN_NOW);
    }
}

static void select_turn(int32_t n)
{
    int32_t at;
    if (ui.saving)
        return;
    if (ui.page == PG_PROG) {                    /* the chords, and one past the end: a new one */
        char s[4];
        ui.pstep_all = ui.prog_went = 0;
        ui.pstep = (uint8_t)clamp(ui.pstep + n, 0, eng.prog.steps < 8u ? eng.prog.steps : 7);
        if (ui.pstep < eng.prog.steps)
            eng.prog_hold = (uint8_t)(ui.pstep + 1u), ui.prog_ms = plat_ms();     /* (heard as you pass) */
        ui.turned = ui.redraw = 1;
        put_n(s, ui.pstep + 1);
        if (ann_on())
            ann_say("CHORD ", s, ANN_NOW);
        return;
    }
    if (ui.page == PG_RUN) {                     /* the steps */
        char s[4];
        ui.step_all = 0;
        ui.step = (uint8_t)clamp(ui.step + n, 0, (int32_t)DRONE_STEPS_AT(eng.moves.steps) - 1);
        ui.turned = ui.redraw = 1;
        put_n(s, ui.step + 1);
        if (ann_on())
            ann_say("STEP ", s, ANN_NOW);
        return;
    }
    if (ui.page == PG_ZOOM && ui.osc_all)
        ui.cl = (uint8_t)clamp(ui.cl + n, 0, DRONE_CLUSTERS - 1);
    else if (ui.page == PG_ZOOM) {
        at = clamp(ui.cl * (int32_t)DRONE_OSCS + ui.osc + n, 0, DRONE_CLUSTERS * DRONE_OSCS - 1);
        ui.cl = (uint8_t)((uint32_t)at / DRONE_OSCS);
        ui.osc = (uint8_t)((uint32_t)at % DRONE_OSCS);
    } else {
        if (ui.page == PG_SOLO)
            ui.all = 0;                          /* (one plays) */
        at = clamp((ui.all ? (int32_t)DRONE_CLUSTERS : ui.cl) + n, 0, ui.page == PG_SOLO ? DRONE_CLUSTERS - 1 : DRONE_CLUSTERS);
        ui.all = (uint8_t)(at == DRONE_CLUSTERS);
        if (!ui.all)
            ui.cl = (uint8_t)at;
        chord_where();
    }
    select_said();
}

static void select_all(void)                     /* SEL: all of them, or back to the one */
{
    if (ui.saving || ui.page == PG_SOLO || scale_page())
        return;
    if (ui.page == PG_PROG) {
        ui.pstep_all ^= 1u;
        ui.turned = ui.redraw = 1;
        if (ann_on())
            ann_say(ui.pstep_all ? "ALL CHORDS" : "ONE CHORD", 0, ANN_NOW);
        return;
    }
    if (ui.page == PG_RUN) {
        ui.step_all ^= 1u;
        ui.turned = ui.redraw = 1;
        if (ann_on())
            ann_say(ui.step_all ? "ALL STEPS" : "ONE STEP", 0, ANN_NOW);
        return;
    }
    if (ui.page == PG_ZOOM)
        ui.osc_all ^= 1u;
    else {
        ui.all ^= 1u;
        chord_where();
    }
    select_said();
}

/* a page's button: there; there already, its second page and back */
static void page_button(uint32_t p)
{
    if (p == PG_CHORD && !ui.saving && ui.page == PG_CHORD && ui.second)
        page_to(PG_PROG);                        /* (its third) */
    else if (p == PG_PERFORM && !ui.saving && ui.page == PG_PERFORM && !ui.second)
        page_to(PG_SOLO);                        /* (its second, and its third is the knobs' other row) */
    else if (p == PG_PERFORM && !ui.saving && ui.page == PG_SOLO) {
        page_to(PG_PERFORM);
        ui.second = 1;
    } else if (p == PG_FADE && !ui.saving && ui.page == PG_FADE && ui.second)
        page_to(PG_RUN);                         /* (its third) */
    else if (p == PG_FADE && !ui.saving && ui.page == PG_RUN)
        page_to(PG_STRIKE);                      /* (its fourth) */
    else if (p == PG_MOTION && !ui.saving && ui.page == PG_MOTION && ui.second)
        page_to(PG_SWEEP);                       /* (its third) */
    else if (ui.page != p || ui.saving)
        page_to(p);
    else if (two_rows()) {
        ui.second ^= 1u;
        ui.redraw = 1;
        ui.knob_hot = 0;
        if (ann_on())
            ann_say(PAGE[p], ui.second ? " SECOND PAGE" : 0, ANN_NOW);
    }
}

static void button(uint32_t b)
{
    const uint8_t from = ui.page, second = ui.second;
    const uint32_t now = plat_ms();
    switch (b) {
    case B_HOME: page_button(PG_CLUSTER); break;
    case B_EDIT: page_button(PG_ZOOM); break;
    case B_PLAY: page_button(PG_PERFORM); break;
    case B_FX: page_button(PG_FX); break;
    case B_LFO: page_button(PG_MOTION); break;
    case B_SEQ: page_button(PG_CHORD); break;
    case B_ENV: page_button(PG_FADE); break;
    case B_GLO: page_button(PG_SETUP); break;
    case B_REC:                                  /* a tap undoes, when it's let go; held, it redoes */
        ui.rec_at = now;
        ui.rec_done = 0;
        return;
    case B_SAVE:
        ui.saving ^= 1u;
        ui.redraw = 1;
        if (!ui.saving) {
            app_say("SAVE", "CANCELLED");
            return;
        }
        ui.msg_until = 0;
        eng.solo = ui.solo_lock = 0;
        memcpy(ui.name, scenes[ui.scene].name, sizeof ui.name);
        ui.name_at = 0;
        ui.idea = (uint8_t)now;
        if (ann_on())
            ann_say("SAVE. HOLD A SCENE KEY. SAVE AGAIN CANCELS", 0, ANN_NOW);
        return;
    case B_OCTDN: octave_step(-1); return;
    case B_OCTUP: octave_step(1); return;
    case B_ARP: ui.latch_used = 0; return;       /* (what a tap does is decided when it's let go) */
    case B_SEL: select_all(); return;
    default: return;
    }
    ui.peek_b = (uint8_t)b;                      /* held while a knob is turned, it's only a visit */
    ui.peek_from = from;
    ui.peek_second = second;
    ui.peek_at = now;
    ui.turned = 0;
}

static void button_up(uint32_t b)
{
    if (b == B_REC) {
        if (!ui.rec_done)
            undo_go(1);
        ui.rec_at = 0;
    } else if (b == B_ARP && !ui.latch_used) {     /* a tap: every punch-in latches, or none and all let go */
        ui.latch = !(ui.latch || ui.punch_on || ui.solo_lock);     /* (anything latched: a tap always lets go) */
        if (!ui.latch) {
            punches_off();
            ui.solo_lock = 0;
        }
        app_say(ui.latch ? "LATCH ON" : "LATCH OFF", ui.latch ? "EFFECT KEYS STAY" : "ALL EFFECTS LET GO");
    } else if (b == ui.peek_b && ui.peek_at) {
        if (ui.turned) {
            if (ui.page != ui.peek_from)
                page_to(ui.peek_from);
            ui.second = ui.peek_second;
            ui.redraw = 1;
        }
        ui.peek_at = 0;
    }
}

static void input(void)
{
    uint32_t now = plat_ms(), btn = plat_buttons(), keys, ch, k;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    ch = btn ^ ui.btn;
    ui.btn = btn;
    for (k = 0; k < NB; k++)
        if (ch >> k & 1u) {
            if (btn >> k & 1u)
                button(k);
            else
                button_up(k);
        }
    ch = keys ^ ui.keys;
    ui.keys = keys;
    for (k = 0; k < NKEYS; k++)
        if (ch >> k & 1u)
            key_change(k, (int)(keys >> k & 1u), now);
    keys_held();
    if (ui.rec_at && !ui.rec_done && now - ui.rec_at > 500u) {
        ui.rec_done = 1;
        undo_go(0);
    }
    if (ui.save_key) {
        if (now - ui.save_at >= SAVE_HOLD) {
            k = ui.save_key - 1u;
            ui.save_key = 0;
            scene_save(k);
        } else
            ui.redraw = 1;                       /* (the bar fills) */
    }
    e = plat_enc(EN_SELECT);
    if (e)
        select_turn(e);
    for (k = 0; k < 4u; k++)
        knob_turn(k, plat_enc((int)(EN_K1 + k)));
    knob_turn(4u, plat_enc(EN_PRESET));
    knob_turn(5u, plat_enc(EN_ALGO));
}
void app_input_only(void) { input(); }

static void lights(void)
{
    static const uint8_t PB[NPAGES] = {B_HOME, B_EDIT, B_PLAY, B_FX, B_LFO, B_GLO, B_SEQ, B_ENV, B_LFO, B_PLAY, B_ENV, B_SEQ, B_ENV};
    uint32_t i, k = 0, dk = 0, b = 1u << PB[ui.page];
    const uint32_t blink = plat_ms() >> 8 & 1u, db = 1u << B_HOME | 1u << B_EDIT | 1u << B_PLAY | 1u << B_FX | 1u << B_LFO
                   | 1u << B_GLO | 1u << B_SAVE | 1u << B_SEQ | 1u << B_ARP | 1u << B_SEL
                   | 1u << B_ENV | (hist_at ? 1u << B_REC : 0u);
    if (ui.saving && blink)
        b |= 1u << B_SAVE;
    if (ui.page == PG_PROG ? ui.pstep_all : ui.page == PG_RUN ? ui.step_all : ui.page == PG_ZOOM ? ui.osc_all : ui.all)
        b |= 1u << B_SEL;
    if (latching() || ((ui.punch_on || ui.solo_lock) && blink))     /* lit: what you press stays; blinking: something does */
        b |= 1u << B_ARP;
    if ((ui.page == PG_SOLO || scale_page()) && !ui.saving) {     /* a piano. (SEL does nothing here, so it's dark: that's how the emulator knows) */
        for (i = 0; i < NKEYS; i++)
            if (scale_page() || set.scale ? in_key((int32_t)i - 7) : i % 12u == 7u)      /* the scale's notes; without one every C glows */
                dk |= 1u << i;
        k = scale_page() ? dk : ui.keys & ui.pick_keys;
        plat_lights(b & ~(1u << B_SEL), k, db & ~(1u << B_SEL), dk & ~k, 2);
        return;
    }
    if ((ui.page == PG_CHORD || ui.page == PG_PROG) && !ui.saving) {     /* a piano: the chord's notes glow, its root lit */
        const int pr = ui.page == PG_PROG;
        const int32_t root = !pr ? chord_root() : ui.pstep < eng.prog.steps ? drone_snap(&eng, eng.prog.root[ui.pstep]) : -128;
        const uint32_t m = drone_chord_mask_at(&eng, root, pr ? eng.prog.chord[ui.pstep] : set.chord);
        for (i = 0; root != -128 && i < NKEYS; i++) {
            const uint32_t above = (i + 120u - 7u - (uint32_t)root) % 12u;
            if (!above)
                k |= 1u << i;
            else if (m >> above & 1u)
                dk |= 1u << i;
        }
        plat_lights(b, k | (ui.keys & ui.pick_keys), db, dk, 2);
        return;
    }
    if (ui.page == PG_ZOOM && !ui.saving) {      /* a piano: the six notes glow, the selected one lit */
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t at = (osc_ct(cl(), i) + 12050) / 100 - 120 + 7;
            if (at >= 0 && at < (int32_t)NKEYS)
                *(ui.osc_all || i == ui.osc ? &k : &dk) |= 1u << at;
        }
        plat_lights(b, k | (ui.keys & ui.pick_keys), db, dk & ~k, 2);
        return;
    }
    for (i = 0; i < 8u; i++) {
        const int on = eng.edit[i].on || eng.touch[i];
        *(on ? &k : &dk) |= 1u << WHITE[i];
        if (ui.page == PG_STRIKE && !ui.saving) {            /* the steps of the drone; the one that plays winks */
            const uint32_t set_ = eng.prog.strike.steps[ui.cl] >> i & 1u, now = i == eng.ctl.hit_at[ui.cl] && eng.ctl.beat < 0.3f;
            *(set_ != now ? &k : &dk) |= 1u << WHITE[8u + i];
        } else
            *(i == ui.scene || i + 1u == ui.blended ? &k : &dk) |= 1u << WHITE[8u + i];
    }
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (eng.punch[i])
            k |= 1u << BLACK[i];
    plat_lights(b, k, db, dk, 1);
}

/* ---- the screen: a title (0-29), the picture (30-149), the scope (150-181), the knobs (182-239) ---- */
#define C_QUIET RGB(122, 122, 132)               /* there, but not what you're looking at: still 3:1 on a card */
static uint16_t shade(uint16_t c, uint32_t q)    /* c at q / 16 */
{
    uint32_t r = (c >> 11) * q >> 4, g = (c >> 5 & 63u) * q >> 4, b = (c & 31u) * q >> 4;
    return (uint16_t)(r << 11 | g << 5 | b);
}

static const char *const SHORT[DRONE_PUNCHES] = {"XFM", "RING", "SUB1", "SUB2", "SWRM", "FILT", "FRZ", "SPIN", "SAG", "MUT", "STOP"};

/* what is on that you may have forgotten: the latched effects, a solo, an octave. "" when nothing is */
static void status_text(char *p)
{
    uint32_t i, n = 0;
    *p = 0;
    if (eng.prog.steps && ui.page != PG_PROG)
        p = put(p, "PROG ");                     /* (its chords are over the drones' own notes) */
    if (ui.solo_lock)
        p = put(p, "SOLO ");
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (ui.punch_on >> i & 1u && n++ < 3u)
            p = put(put(p, SHORT[i]), " ");
    if (n > 3u)
        p = put_n(put(p, "+"), (int32_t)n - 3);
    if (set.octave)
        put_sgn(put(p, "OCT "), set.octave);
}

static int dev_build(void)                       /* "0.5-dev": the load shows. A release's is only on SETUP */
{
    const char *v = APP_VERSION;
    while (*v && *v != '-')
        v++;
    return *v != 0;
}

static void draw_title(void)
{
    char t[40], *p;
    int32_t left = 0, w;
    const int marked = !ui.saving && (ui.page == PG_ZOOM || ui.page == PG_CHORD || ui.page == PG_SOLO || ui.page == PG_PROG || scale_page());
    cv_begin(240, 30, C_BLACK);
    if (ui.msg_until || ui.hot) {
        cv_text(6, 1, &FONT_T, ui.msg_until ? ui.msg[0] : "EFFECT", C_GRAY);
        left = cv_text(6, 13, &FONT_B, ui.msg_until ? ui.msg[1] : PUNCH[ui.hot - 1u], ui.msg_until ? C_WHITE : C_HI);
    } else {
        p = put(t, ui.saving ? "SAVE AS" : PAGE[ui.page]);
        if (ui.saving) {
        } else if (ui.page == PG_FADE && ui.second) {
            put(t, "GAPS");
        } else if (scale_page()) {
            put(t, "SCALE");
        } else if (ui.page == PG_PROG) {
            if (ui.pstep_all)
                put(p, " ALL");
            else
                put_n(put(p, " "), ui.pstep + 1);
        } else if (ui.page == PG_RUN) {
            put(p, ui.step_all ? " ALL" : "");
            if (!ui.step_all)
                put_n(put(p, " "), ui.step + 1);
        } else if (ui.page == PG_CLUSTER && ui.all) {
            put(t, "ALL DRONES");
        } else if (ui.page == PG_CLUSTER || ui.page == PG_MOTION || ui.page == PG_FADE || ui.page == PG_STRIKE) {
            *p++ = ' ';
            if (ui.all)
                put(p, "ALL");
            else
                put_n(p, ui.cl + 1);
        } else if (ui.page == PG_SOLO) {
            put_n(put(p, " "), ui.cl + 1);
        } else if (ui.page == PG_ZOOM) {
            p = put_n(put(t, "OSC "), ui.cl + 1);
            *p++ = '.';
            if (ui.osc_all)
                put(p, "ALL");
            else
                put_n(p, ui.osc + 1);
        }
        left = cv_text(6, 3, &FONT_M, t, (ui.page == PG_ZOOM || ui.page == PG_SOLO || (ui.page == PG_CLUSTER && !ui.all)) && !ui.saving ? HUE[ui.cl] : C_HI);
        if (!ui.saving && (two_rows() || ui.page == PG_SWEEP || ui.page == PG_SOLO || ui.page == PG_RUN || ui.page == PG_PROG || ui.page == PG_STRIKE)) {      /* dots: which of its pages this is */
            const int32_t dots = ui.page == PG_FADE || ui.page == PG_RUN || ui.page == PG_STRIKE ? 4 : ui.page == PG_MOTION || ui.page == PG_SWEEP || ui.page == PG_PERFORM || ui.page == PG_SOLO || ui.page == PG_CHORD || ui.page == PG_PROG ? 3 : 2;
            const int32_t at = ui.page == PG_STRIKE ? 3 : ui.page == PG_SWEEP || ui.page == PG_RUN || ui.page == PG_PROG || (ui.page == PG_PERFORM && ui.second) ? 2 : ui.page == PG_SOLO ? 1 : ui.second;
            for (w = 0; w < dots; w++)
                cv_rect(left + 5, (dots == 4 ? 1 : dots == 3 ? 3 : 7) + (dots == 4 ? 7 : 8) * w, 5, 5, w == at ? C_WHITE : C_DIM);
            left += 12;
        }
    }
    /* the right side stays: which scene (or, where the keys don't play, what they do), and what is on */
    if (marked)
        put(t, scale_page() ? "KEYS: ON/OFF" : "KEYS: NOTES");
    else {
        p = put(put(put_n(t, ui.scene + 1), " "), scenes[ui.scene].name);
        if (ui.dirty)
            put(p, "*");
    }
    w = text_w(&FONT_T, t);
    if (234 - w > left + 6) {
        if (marked)
            cv_rect(230 - w, 1, w + 8, 13, C_HI);
        cv_text(234 - w, marked ? 1 : 3, &FONT_T, t, marked ? C_BLACK : C_GRAY);
    }
    status_text(t);
    if (eng.shed)
        put(t, "LIGHT");                         /* the chip is over its limit: oscillators given up */
    if (ui.blended && !t[0])
        put(t, "HALFWAY");
    if (ui.page == PG_SETUP || (!t[0] && dev_build())) {
        p = put(t, two_cores && plat_cpu2_on() ? "2 CORES " : "1 CORE ");
        put(put_n(p, (int32_t)plat_cpu_pct()), eng.shed ? "% LIGHT" : "%");
        w = 1;
    } else
        w = 0;
    if (234 - text_w(&FONT_T, t) > left + 6)
        cv_text(234 - text_w(&FONT_T, t), 16, &FONT_T, t, w && !eng.shed ? C_DIM : C_HI);
    cv_blit(0, 0);
}

/* what oscillator i of drone n sounds, in cents from C0: with OCT, a MIDI note and the SUB keys, without the drift, so
 * a key doesn't flicker. Halfway between two scenes it's wherever it really is */
static int32_t sung_ct(uint32_t n, uint32_t i)
{
    int32_t st;
    if (eng.blend)
        return (int32_t)((eng.ctl.oct[n * DRONE_OSCS + i] + eng.ctl.bend_oct + 14.0f) * 1200.0f + 0.5f) - 12000;
    st = 48 + set.octave * 12 - (eng.punch[PUNCH_SUB2] ? 24 : eng.punch[PUNCH_SUB1] ? 12 : 0);
    if (set.midi_mode != MIDI_POLY_LATCH)
        st += eng.midi_st;
    if (eng.lead == n + 1u)                      /* (SOLO: the key's note) */
        st += (int32_t)(eng.ctl.lead_at * 12.0f + 120.5f) - 120;
    if (eng.lead != n + 1u && eng.moves.lane[LANE_PITCH][eng.ctl.run]) {     /* (the runner's step) */
        const int32_t at = (drone_prog_ct(&eng, n, i, osc_ct(&eng.edit[n], i)) + 12050) / 100 - 120;
        st += drone_walk(&eng, at, eng.moves.lane[LANE_PITCH][eng.ctl.run]) - at;
    }
    return drone_prog_ct(&eng, n, i, osc_ct(&eng.edit[n], i)) + st * 100;
}
/* and its key, 0 = C0. One that's about halfway to the next key belongs to the note it thickens, where the drone has it */
static int32_t sung(uint32_t n, uint32_t i)
{
    const int32_t ct = sung_ct(n, i) + 12050, k = ct / 100 - 120, off = ct % 100 - 50, by = off > 25 ? k + 1 : off < -25 ? k - 1 : k;
    uint32_t j;
    for (j = 0; by != k && j < DRONE_OSCS; j++) {
        const int32_t o = sung_ct(n, j) + 12050, d = o % 100 - 50;
        if (o / 100 - 120 == by && d <= 25 && d >= -25)
            return by;
    }
    return k;
}

/* the keyboard: eight octaves, C0 to B7, the higher four above. A key is filled with the colour of the drone sounding it;
 * shared, it's in bands. The selected drone's keys are bright and whole, the others' darker. Over it, the eight drones
 * (filled as far as they are loud) and the selected one's notes by name */
#define KB_KEYS 96u
static void draw_keyboard(void)
{
    static const uint8_t AT[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6}, UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const int solo = ui.page == PG_SOLO, one = solo || (ui.page == PG_CLUSTER && !ui.all);
    uint8_t who[KB_KEYS];                        /* a bit for each drone */
    uint32_t n, i, pass, seen = 0;
    int32_t low = 0, high = 0, x, last = -1;
    char t[8];
    memset(who, 0, sizeof who);
    cv_begin(240, 120, C_BLACK);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        const int me = solo ? n == ui.cl : ui.page == PG_CLUSTER && (ui.all || n == ui.cl);
        const float amp = drone_level(&eng, n) + eng.ctl.swell[n] * 0.6f;
        const int32_t h = clamp((int32_t)(amp * 13.0f + 0.5f), 0, 13);
        x = 1 + (int32_t)n * 30;
        cv_rect(x, 0, 28, 13, shade(HUE[n], eng.edit[n].on ? 5 : 2));
        cv_rect(x, 13 - h, 28, h, HUE[n]);
        put_n(t, (int32_t)n + 1);
        cv_text(x + 12, 1, &FONT_T, t, h > 8 ? C_BLACK : eng.edit[n].on ? HUE[n] : C_GRAY);
        if (me)
            cv_rect(x, 14, 28, 2, C_WHITE);
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t k = sung(n, i);
            if (!eng.edit[n].osc[i].vol || (amp < 0.02f && !(one && me)))     /* (the selected one's show even while it's silent) */
                continue;
            if (k < 0)
                low = 1;
            else if (k >= (int32_t)KB_KEYS)
                high = 1;
            else
                who[k] |= (uint8_t)(1u << n);
        }
    }
    /* by name, low to high: the selected drone's notes; for all of them, which of the twelve there are */
    for (i = 0, x = 6; i < KB_KEYS; i++) {
        const int32_t silent = one && drone_struck(&eng, ui.cl) + eng.ctl.swell[ui.cl] < 0.02f;
        if (one ? !(who[i] >> ui.cl & 1u) : !who[i] || (seen >> i % 12u & 1u))
            continue;
        seen |= 1u << i % 12u;
        put_name(t, ((int32_t)i - 48) * 100);
        if (!one)
            t[t[1] == '#' ? 2 : 1] = 0;
        if (x + text_w(&FONT_B, t) > 236)
            break;
        x = cv_text(x, 16, &FONT_B, t, silent ? C_QUIET : one ? HUE[ui.cl] : C_WHITE) + 9;
        last = (int32_t)i;
    }
    if (last < 0)
        cv_text(6, 18, &FONT_T, "NO DRONE IS SOUNDING", C_QUIET);
    for (pass = 0; pass < 2u; pass++)            /* the white keys, then the black ones over them */
        for (i = 0; i < KB_KEYS; i++) {
            const uint32_t in = i % 12u, m = who[i], mine = one && (m >> ui.cl & 1u);
            const int32_t y = i < KB_KEYS / 2u ? 79 : 36, h = pass ? 23 : 40, w = pass ? 5 : 7;
            uint32_t many = 0, at = 0;
            if (UP[in] != pass)
                continue;
            x = 8 + (int32_t)((i / 12u % 4u) * 7u + AT[in]) * 8 + (pass ? 5 : 0);
            if (pass)
                cv_rect(x - 1, y, w + 2, h + 1, C_BLACK);
            cv_rect(x, y, w, h, pass ? RGB(20, 20, 24) : RGB(58, 58, 66));
            for (n = 0; n < DRONE_CLUSTERS; n++)
                many += m >> n & 1u;
            if (mine)
                cv_rect(x, y, w, h, drone_struck(&eng, ui.cl) + eng.ctl.swell[ui.cl] < 0.02f ? shade(HUE[ui.cl], 7) : HUE[ui.cl]);
            else
                for (n = 0; n < DRONE_CLUSTERS; n++)
                    if (m >> n & 1u) {           /* (bands: on a white key, below the black ones, where it's whole) */
                        const int32_t from = pass || !at ? (pass ? h * (int32_t)at / (int32_t)many : 0) : h - 17 + 17 * (int32_t)at / (int32_t)many;
                        const int32_t to = at + 1u == many ? h : pass ? h * (int32_t)(at + 1u) / (int32_t)many : h - 17 + 17 * (int32_t)(at + 1u) / (int32_t)many;
                        cv_rect(x, y + from, w, to - from, one ? shade(HUE[n], 7) : HUE[n]);
                        at++;
                    }
            if (!pass && !in) {                  /* each C has its octave's number */
                put_n(t, (int32_t)(i / 12u));
                cv_text(x + 1, y + h - 12, &FONT_T, t, m ? C_BLACK : C_GRAY);
            }
        }
    if (low)                                     /* off the ends */
        cv_text(1, 92, &FONT_T, "<", C_WHITE);
    if (high)
        cv_text(233, 49, &FONT_T, ">", C_WHITE);
    cv_blit(0, 30);
}

/* EFFECTS: what comes out, low to high: 20 Hz to 20 kHz, 22 pixels an octave, with the filter's curve over it, the notes
 * that sound as ticks under it, and the lowest and highest of them by name */
#define SP_N (DRONE_HEARD / 2u)
#define SP_BARS 74u
static float sp_re[SP_N], sp_im[SP_N], sp_bar[SP_BARS];
static uint32_t sp_top;                          /* the loudest bin: 10.8 Hz each */

static void spectrum(void)                       /* the last 93 ms: 4096 samples as 2048 complex ones */
{
    const uint32_t from = eng.heard_at;
    uint32_t i, j, k, len;
    float best = 0.0f;
    for (i = 0, j = 0; i < SP_N; i++) {          /* windowed, and in bit-reversed order */
        const float a = 0.5f - 0.5f * fm_cosf(2.0f * FM_PI * (float)(2u * i) / (float)DRONE_HEARD);
        const float b = 0.5f - 0.5f * fm_cosf(2.0f * FM_PI * (float)(2u * i + 1u) / (float)DRONE_HEARD);
        sp_re[j] = (float)eng.heard[(from + 2u * i) & (DRONE_HEARD - 1u)] * a;
        sp_im[j] = (float)eng.heard[(from + 2u * i + 1u) & (DRONE_HEARD - 1u)] * b;
        for (k = SP_N >> 1; j & k; k >>= 1)
            j ^= k;
        j |= k;
    }
    for (len = 1; len < SP_N; len <<= 1)
        for (k = 0; k < len; k++) {
            const float wr = fm_cosf(FM_PI * (float)k / (float)len), wi = -fm_sinf(FM_PI * (float)k / (float)len);
            for (i = k; i < SP_N; i += 2u * len) {
                const float r = sp_re[i + len] * wr - sp_im[i + len] * wi, m = sp_re[i + len] * wi + sp_im[i + len] * wr;
                sp_re[i + len] = sp_re[i] - r;
                sp_im[i + len] = sp_im[i] - m;
                sp_re[i] += r;
                sp_im[i] += m;
            }
        }
    for (i = 1; i <= SP_N / 2u; i++) {           /* the two halves apart; each bin's power, 1 = a full sine, in re */
        const uint32_t o = SP_N - i;
        const float er = 0.5f * (sp_re[i] + sp_re[o]), ei = 0.5f * (sp_im[i] - sp_im[o]);
        const float dr = 0.5f * (sp_im[i] + sp_im[o]), di = -0.5f * (sp_re[i] - sp_re[o]);
        const float wr = fm_cosf(FM_PI * (float)i / (float)SP_N), wi = -fm_sinf(FM_PI * (float)i / (float)SP_N);
        const float r = dr * wr - di * wi, m = dr * wi + di * wr;
        const float a = 4.0f / (32768.0f * (float)DRONE_HEARD), s = a * a;
        const float lo = ((er + r) * (er + r) + (ei + m) * (ei + m)) * s, hi = ((er - r) * (er - r) + (ei - m) * (ei - m)) * s;
        sp_re[i] = lo;
        sp_re[o] = hi;
    }
    sp_re[0] = 0.0f;
    for (i = 1; i < SP_N; i++)
        if (sp_re[i] > best) {
            best = sp_re[i];
            sp_top = i;
        }
}

static char *put_hz(char *p, float hz)
{
    const int32_t h = (int32_t)(hz * (hz < 1000.0f ? 1.0f : 0.01f) + 0.5f);
    if (hz < 1000.0f)
        return put(put_n(p, h), " HZ");
    p = put_n(p, h / 10);
    *p++ = '.';
    *p++ = (char)('0' + h % 10);
    return put(p, " KHZ");
}

static void draw_spectrum(void)
{
    static const struct { int16_t x; const char *t; } AXIS[6] = {{23, "30"}, {61, "100"}, {96, "300"}, {135, "1K"}, {170, "3K"}, {207, "10K"}};
    static uint32_t turn;
    const float bin = DRONE_SR / (float)DRONE_HEARD;
    float g = 1.0f, k = 1.0f, lo = 1.0e9f, hi = 0.0f;
    uint32_t i, n, b;
    int32_t x, y, last = 0, lo_ct = 0, hi_ct = 0;
    char t[24], *p;
    eng.listen = 1;
    if (!(turn++ & 1u))
        spectrum();
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 6u; i++) {
        cv_rect(AXIS[i].x, 18, 1, 80, C_LINE);
        cv_text(AXIS[i].x - text_w(&FONT_T, AXIS[i].t) / 2, 108, &FONT_T, AXIS[i].t, C_GRAY);
    }
    for (b = 0; b < SP_BARS; b++) {              /* each bar: the loudest bin in it; low down, where bins are wider, between two */
        const float f0 = 20.0f * fm_exp2f((float)b * (3.0f / 22.0f)) / bin, f1 = f0 * 1.0991f;
        const uint32_t i0 = (uint32_t)f0, i1 = (uint32_t)f1;
        float v = 0.0f, db;
        if (i1 == i0)
            v = sp_re[i0] + (sp_re[i0 + 1u] - sp_re[i0]) * (0.5f * (f0 + f1) - (float)i0);
        else
            for (i = i0 + 1u; i <= i1 && i < SP_N; i++)
                v = fm_maxf(v, sp_re[i]);
        db = 3.0103f * fm_log2f(v + 1.0e-12f);
        db = fm_clampf((db + 84.0f) * (80.0f / 72.0f), 0.0f, 80.0f);
        sp_bar[b] = db > sp_bar[b] ? db : fm_maxf(sp_bar[b] - 2.5f, db);     /* up at once, down slowly */
        y = (int32_t)sp_bar[b];
        cv_rect(10 + (int32_t)b * 3, 98 - y, 2, y, C_AMB);
    }
    if (eng.frame) {
        g = eng.frame->master.g;
        k = eng.frame->master.k;
    }
    for (x = 0; x < 222; x += 2) {               /* the filter: level where it lets through, up where it rings, down where it cuts */
        const float w = fm_minf(20.0f * fm_exp2f((float)x * (1.0f / 22.0f)) * (1.0f / DRONE_SR), 0.49f);
        const float r = fm_tanf(FM_PI * w) / g, q = 1.0f - r * r;
        y = 44 + (int32_t)fm_clampf(3.345f * fm_log2f(q * q + k * k * r * r + 1.0e-9f), -26.0f, 53.0f);
        if (x && !(last > 96 && y > 96))
            cv_line(8 + x, last, 10 + x, y, C_WHITE);
        last = y;
    }
    cv_rect(8, 98, 224, 1, C_DIM);
    for (n = 0; n < DRONE_CLUSTERS; n++)         /* the notes under it: where each oscillator's pitch is */
        for (i = 0; i < DRONE_OSCS; i++) {
            const int32_t ct = sung_ct(n, i);
            const float o = (float)(ct - 4800) * (1.0f / 1200.0f), hz = 261.6256f * fm_exp2f(fm_clampf(o, -7.0f, 5.0f));
            if (!eng.edit[n].osc[i].vol || drone_struck(&eng, n) + eng.ctl.swell[n] < 0.02f)
                continue;
            if (hz < lo)
                lo = hz, lo_ct = ct - 4800;
            if (hz > hi)
                hi = hz, hi_ct = ct - 4800;
            x = 10 + (int32_t)(22.0f * fm_log2f(hz * 0.05f));
            cv_rect(clamp(x, 6, 232), 101, 2, 5, HUE[n]);
        }
    if (hi > 0.0f) {
        p = put_name(put(t, "LOW "), lo_ct);
        *p++ = ' ';
        put_hz(p, lo);
        cv_text(6, 1, &FONT_T, t, C_WHITE);
        p = put_name(put(t, "HIGH "), hi_ct);
        *p++ = ' ';
        put_hz(p, hi);
        cv_text(234 - text_w(&FONT_T, t), 1, &FONT_T, t, C_WHITE);
    } else
        cv_text(6, 1, &FONT_T, "NO DRONE IS SOUNDING", C_QUIET);
    cv_blit(0, 30);
}

/* OSC ZOOM: the six side by side. Each: its number, the note it plays, its wave as it is now, its level (the bar) and
 * its place left to right (the tick under it) */
static void draw_zoom(void)
{
    const cluster_t *c = cl();
    uint32_t i;
    int32_t x, j, y, last;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_OSCS; i++) {
        const osc_param_t *q = &c->osc[i];
        const uint32_t s = ui.cl * DRONE_OSCS + i;
        const int me = ui.osc_all || i == ui.osc, alone = eng.solo == s + 1u, dim = eng.solo && !alone;
        const uint16_t hue = dim ? shade(HUE[ui.cl], 5) : me ? HUE[ui.cl] : shade(HUE[ui.cl], 11);
        const uint32_t wa = q->wave < DRONE_WAVES ? q->wave : c->wave_a, wb = q->wave < DRONE_WAVES ? q->wave : c->wave_b;
        const int16_t *a = mem.tab[wa][2], *b = mem.tab[wb][2];
        const int32_t ct = osc_ct(c, i);
        char t[16];
        x = 1 + (int32_t)i * 40;
        cv_rect(x, 0, 38, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 38, 3, HUE[ui.cl]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, 5, &FONT_M, t, me ? C_WHITE : C_DIM);
        if (alone)
            cv_text(x + 16, 12, &FONT_T, "SOLO", C_WHITE);
        put_name(t, ct);                         /* the nearest note; the cents are on the knobs */
        cv_text(x + 4, 30, &FONT_B, t, dim ? C_DIM : me ? C_WHITE : C_GRAY);
        for (j = 0, last = 0; j <= 30; j++) {    /* one cycle and a bit */
            const uint32_t at = (uint32_t)j * 21u & 511u;
            y = 59 - (a[at] + (((b[at] - a[at]) * (int32_t)c->morph) >> 7)) / 2700;
            if (j)
                cv_line(x + 3 + j, last, x + 4 + j, y, hue);
            last = y;
        }
        y = q->vol * 30 / 127;
        cv_rect(x + 4, 77, 30, 30, me ? C_BLACK : C_LINE);
        cv_rect(x + 4, 107 - y, 30, y, hue);
        cv_rect(x + 4, 113, 30, 1, C_DIM);
        cv_rect(x + 4 + (q->pan + 64) * 27 / 127, 111, 3, 5, me ? C_WHITE : C_GRAY);
    }
    cv_blit(0, 30);
}

/* MOTION: the eight side by side. Each: its number, its shape with a dot where it is now, its rate, its four depths */
static void draw_motion(void)
{
    uint32_t i, j;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const motion_t *m = &eng.motion[i];
        const int me = ui.all || i == ui.cl;
        const uint16_t hue = me ? HUE[i] : shade(HUE[i], 11);
        const int32_t x = 1 + (int32_t)i * 30, h = (int32_t)(drone_rate_hz(m->rate) * 100.0f + 0.5f);
        const uint8_t *d = &m->morph;
        int32_t y, last = 0, q;
        char t[12], *p;
        cv_rect(x, 0, 28, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 28, 3, HUE[i]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 3, 5, &FONT_B, t, me ? C_WHITE : eng.edit[i].on ? hue : C_DIM);
        for (q = 0; q <= 22; q++) {              /* one turn */
            y = m->shape == SHAPE_TRI ? (q < 6 ? q * 2 : q < 17 ? 22 - q * 2 : q * 2 - 44)
              : m->shape == SHAPE_RAMP ? q - 11 : m->shape == SHAPE_SQUARE ? (q < 11 ? 10 : -10)
              : m->shape == SHAPE_RANDOM ? (q < 6 ? 4 : q < 12 ? -8 : q < 17 ? 9 : -3)
              : (int32_t)(fm_sin_turns((float)q * (1.0f / 22.0f)) * 10.5f);
            y = 37 - y;
            if (q)
                cv_line(x + 2 + q, last, x + 3 + q, y, shade(hue, 9));
            last = y;
        }
        q = x + 2 + (int32_t)(eng.ctl.lfo[i] >> 16) * 21 / 65536;
        cv_rect(q, 35 - (int32_t)(eng.ctl.lfo_v[i] * 10.5f), 4, 4, C_WHITE);
        p = put_n(t, h / 100);
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        *p++ = (char)('0' + h % 10);
        *p = 0;
        cv_text(x + 3, 52, &FONT_T, t, me ? C_WHITE : C_GRAY);
        for (j = 0; j < 4u; j++) {               /* morph, pan, level, pitch */
            y = d[j] * 46 / 127;
            cv_rect(x + 2 + (int32_t)j * 6, 68, 5, 47, me ? C_BLACK : C_LINE);
            cv_rect(x + 2 + (int32_t)j * 6, 115 - y, 5, y, hue);
        }
    }
    cv_blit(0, 30);
}

/* CHORD: its name, the note each drone (or each of the six inside one) has, and the keys it falls on */
static void draw_chord(void)
{
    static const uint8_t UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    const int32_t root = chord_root();
    const uint32_t m = drone_chord_mask_at(&eng, root, set.chord), n = one_drone() ? DRONE_OSCS : DRONE_CLUSTERS;
    const int32_t w = 240 / (int32_t)n;
    uint32_t i;
    int32_t x;
    char t[28], *p = t;
    cv_begin(240, 120, C_BLACK);
    if (root != -128 && !one_drone()) {
        p = put_name(t, root * 100);
        *p++ = ' ';
        put(p, drone_chord_name_at(&eng, root, set.chord));
        cv_text(6, 4, &FONT_L, t, C_HI);
    } else if (!one_drone())
        cv_text(6, 8, &FONT_M, "PRESS A KEY: ALL 8", C_HI);
    else {                                       /* into one: which, and its root with the chord a knob or a key puts there */
        put_n(put(t, "DRONE "), ui.cl + 1);
        x = cv_text(6, 8, &FONT_M, t, HUE[ui.cl]);
        p = put_name(t, root * 100);
        *p++ = ' ';
        put(p, drone_chord_name_at(&eng, root, set.chord));
        cv_text(x + 10, 8, &FONT_M, t, C_HI);
    }
    for (i = 0; i < n; i++) {                    /* what's there now, wherever it came from */
        const cluster_t *c = one_drone() ? cl() : &eng.edit[i];
        const int32_t ct = one_drone() ? c->root_ct + c->osc[i].offset_st * 100 + c->osc[i].fine_ct
                         + (int32_t)(kSpreadTables[c->table][i] * (float)c->spread * (float)eng.master.tension * (1200.0f / (127.0f * 64.0f))) : c->root_ct;
        const uint16_t hue = HUE[one_drone() ? ui.cl : i];
        x = (int32_t)i * w;
        cv_rect(x + 1, 42, w - 2, 34, C_LINE);
        cv_rect(x + 1, 42, w - 2, 2, c->on ? hue : C_DIM);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, 46, &FONT_T, t, C_GRAY);
        put_name(t, ct);
        cv_text(x + 4, 58, text_w(&FONT_B, t) > w - 6 ? &FONT_T : &FONT_B, t, c->on ? C_WHITE : C_GRAY);
    }
    for (i = 0, x = 3; i < NKEYS; i++) {         /* the FM-1's own keys, F3 .. G5 */
        const uint32_t note = (i + 5u) % 12u, above = (i + 120u - 7u - (uint32_t)root) % 12u;
        const uint16_t col = root == -128 ? C_DIM : !above ? C_WHITE : m >> above & 1u ? C_AMB : C_DIM;
        if (UP[note])
            cv_rect(x - 6, 82, 11, 15, col);
        else {
            cv_rect(x, 99, 13, 18, col);
            x += 15;
        }
    }
    cv_blit(0, 30);
}

/* FADES: how each drone comes and goes, drawn to a scale of steps, not seconds; and how loud it is now */
static void draw_fades(void)
{
    uint32_t i;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const int me = ui.all || i == ui.cl;
        const int32_t x = 1 + (int32_t)i * 30, in = (int32_t)drone_fade_at(eng.motion[i].fade_in, 0), out = (int32_t)drone_fade_at(eng.motion[i].fade_out, 1);
        const int32_t h = (int32_t)(eng.ctl.gate[i] * 40.0f + 0.5f), top = x + 2 + in;
        const uint16_t hue = me ? HUE[i] : shade(HUE[i], 11);
        char t[12], *p;
        cv_rect(x, 0, 28, 119, me ? C_LINE : C_BLACK);
        if (me)
            cv_rect(x, 0, 28, 3, HUE[i]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 3, 5, &FONT_B, t, me ? C_WHITE : eng.edit[i].on ? hue : C_DIM);
        cv_line(x + 2, 44, top, 26, hue);
        cv_line(top, 26, top + 2, 26, hue);
        cv_line(top + 2, 26, top + 3 + out, 44, hue);
        p = put_fade(t, (uint32_t)in, 0);
        p[-2] = 0;                               /* (no " S") */
        cv_text(x + 3, 48, &FONT_T, t, me ? C_WHITE : C_GRAY);
        p = put_fade(t, (uint32_t)out, 1);
        p[-2] = 0;
        cv_text(x + 3, 61, &FONT_T, t, me ? C_WHITE : C_GRAY);
        cv_rect(x + 3, 76, 22, 40, me ? C_BLACK : C_LINE);
        cv_rect(x + 3, 116 - h, 22, h, hue);
    }
    cv_blit(0, 30);
}

/* FADES' second page: the gaps. A row for each drone that's on, eight steps across: filled where it sounds, dark where it
 * drops out, for as much of the step as LENGTH says; how dark is GAPS. The line is where it is now */
static void draw_gaps(void)
{
    uint32_t i, s, k = 0, n = 0;
    const uint32_t first = eng.ctl.step & ~7u;
    const int32_t cut = (int32_t)(DRONE_LEN_AT(eng.moves.len) * 25u / 128u) + 1;
    const uint32_t dark = 14u - eng.moves.gap * 13u / 127u;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        n += eng.edit[i].on;
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const int32_t y = 1 + (int32_t)i * 15;
        char t[4];
        put_n(t, (int32_t)i + 1);
        cv_text(3, y, &FONT_T, t, eng.edit[i].on ? HUE[i] : C_DIM);
        for (s = 0; s < 8u; s++) {
            const int32_t x = 16 + (int32_t)s * 28;
            const int here = first + s == eng.ctl.step;
            if (!eng.edit[i].on) {
                cv_rect(x, y + 6, 26, 1, C_LINE);
                continue;
            }
            cv_rect(x, y, 26, 13, here ? HUE[i] : shade(HUE[i], 11));
            if (eng.moves.gap && drone_gap_down(eng.moves.kind, first + s, n) >> k & 1u)
                cv_rect(x, y, cut, 13, shade(HUE[i], dark));
        }
        k += eng.edit[i].on;
    }
    cv_rect(16 + (int32_t)(((float)(eng.ctl.step & 7u) + eng.ctl.beat) * 28.0f), 0, 2, 120, C_WHITE);
    if (!n)
        cv_text(40, 50, &FONT_T, "TURN ON SOME DRONES", C_WHITE);
    else if (!eng.moves.gap) {
        cv_rect(36, 48, 168, 18, C_BLACK);
        cv_text(42, 51, &FONT_T, "KNOB 1 OPENS THE GAPS", C_WHITE);
    }
    cv_blit(0, 30);
}

/* RUNNER: a lane's eight steps, up or down from where the knob is set; the one playing is bright. Under them, the other lanes, small */
static void draw_run(void)
{
    static const uint16_t LH[DRONE_LANES] = {RGB(255, 170, 40), RGB(90, 200, 255), RGB(255, 100, 80), RGB(150, 230, 90)};
    uint32_t i, k;
    const uint32_t steps = DRONE_STEPS_AT(eng.moves.steps);
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 8u; i++) {
        const int32_t x = 2 + (int32_t)i * 30, v = eng.moves.lane[ui.lane][i], h = v * 38 / (ui.lane == LANE_PITCH ? DRONE_LANE_NOTES : 64);
        const int in = i < steps, me = in && (ui.step_all || i == ui.step), now = i == eng.ctl.run;
        cv_rect(x, 0, 26, 82, me ? RGB(52, 52, 62) : in ? C_LINE : C_BLACK);
        if (in)
            cv_rect(x, h < 0 ? 41 : 41 - h, 26, h < 0 ? -h : h ? h : 1, now ? C_WHITE : LH[ui.lane]);
        cv_rect(x, 41, 26, 1, in ? C_GRAY : C_LINE);
        if (me)
            cv_rect(x, 83, 26, 2, C_WHITE);
        if (in && ui.lane == LANE_PITCH && v) {
            put_sgn(t, v);
            cv_text(x + 3, v > 0 ? 66 : 3, &FONT_T, t, C_WHITE);
        }
        for (k = 0; k < DRONE_LANES; k++) {      /* all four, so you see what else runs */
            const int32_t s = eng.moves.lane[k][i] * 3 / (k == LANE_PITCH ? DRONE_LANE_NOTES : 64), y = 91 + (int32_t)k * 8;
            cv_rect(x, y, 26, 1, in ? k == ui.lane ? C_GRAY : C_LINE : C_BLACK);
            if (in && eng.moves.lane[k][i])
                cv_rect(x, s < 0 ? y : y - s, 26, (s < 0 ? -s : s) + 1, now ? C_WHITE : LH[k]);
        }
    }
    cv_blit(0, 30);
}

/* STRIKE: a row a drone, a box a step; its bar is what still rings. The step each is on is lit, each by its own loop */
static void draw_strike(void)
{
    const strikes_t *s = &eng.prog.strike;
    uint32_t n, i;
    char t[4];
    cv_begin(240, 120, C_BLACK);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        const int32_t y = (int32_t)n * 15, me = ui.all || n == ui.cl;
        const uint32_t loop = DRONE_LOOP_AT(s->loop[n]);
        const int live = eng.edit[n].on && s->depth[n];
        if (me)
            cv_rect(0, y, 240, 14, RGB(36, 36, 44));
        put_n(t, (int32_t)n + 1);
        cv_text(3, y + 1, &FONT_T, t, me ? C_WHITE : live ? C_GRAY : C_DIM);
        cv_rect(16, y + 5, 26, 4, C_LINE);
        cv_rect(16, y + 5, (int32_t)(eng.ctl.env[n] * eng.ctl.dep[n] * 26.0f + 0.5f), 4, HUE[n]);
        for (i = 0; i < 8u; i++) {
            const int32_t x = 48 + (int32_t)i * 24;
            const int in = i < loop, now = in && live && i == eng.ctl.hit_at[n];
            if (s->steps[n] >> i & 1u)
                cv_rect(x, y + 2, 21, 10, !in ? C_LINE : now ? C_WHITE : shade(HUE[n], live ? 16u : 7u));
            else if (in)
                cv_rect(x, y + (now ? 5 : 6), 21, now ? 4 : 2, now ? C_GRAY : C_DIM);
        }
    }
    cv_blit(0, 30);
}

/* PROG: the chords, four over four, by what the scale makes of them. The one playing is lit, with how far it has got under it */
static void draw_prog(void)
{
    uint32_t i;
    const prog_t *p = &eng.prog;
    const uint32_t e = DRONE_PROG_AT(p->every);
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 8u; i++) {
        const int32_t x = 1 + (int32_t)(i & 3u) * 60, y = i > 3u ? 61 : 0;
        const int in = i < p->steps, now = in && i == eng.ctl.prog_at, me = i == ui.pstep || (ui.pstep_all && in);
        const int32_t root = drone_snap(&eng, p->root[i]);
        cv_rect(x, y, 57, 57, now ? C_AMB : in ? C_LINE : RGB(14, 14, 17));
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, y + 2, &FONT_T, t, now ? C_BLACK : in ? C_GRAY : C_DIM);
        if (in) {
            const char *name = drone_chord_name_at(&eng, root, p->chord[i]);
            put_name(t, root * 100);
            t[t[1] == '#' ? 2 : 1] = 0;
            cv_text(x + 16, y + 10, &FONT_M, t, now ? C_BLACK : C_WHITE);
            cv_text(x + 4, y + 38, &FONT_T, name, now ? C_BLACK : C_HI);
            if (now && !eng.prog_hold)
                cv_rect(x, y + 52, 1 + (int32_t)(((float)(eng.ctl.step & ((1u << e) - 1u)) + eng.ctl.beat) * 56.0f / (float)(1u << e)), 3, C_BLACK);
        } else if (i == p->steps)
            cv_text(x + 16, y + 21, &FONT_T, i ? "+ KEY" : "PLAY", me ? C_WHITE : C_GRAY);
        if (me)
            cv_rect(x, y + 55, 57, 2, C_WHITE);
    }
    if (!p->steps)
        cv_text(66, 21, &FONT_T, "KEYS: EACH ONE IS A CHORD", C_WHITE);
    cv_blit(0, 30);
}

/* SCALE: an octave of keys, filled where the note is in; the key note is white. The FM-1's own keys turn them on and off */
static void draw_scale(void)
{
    static const uint8_t AT[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6}, UP[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    uint32_t pass, i;
    char t[8];
    cv_begin(240, 120, C_BLACK);
    for (pass = 0; pass < 2u; pass++)
        for (i = 0; i < 12u; i++) {
            const int in = in_key((int32_t)i), home = set.scale && i == set.key;
            const int32_t x = 2 + AT[i] * 34 + (pass ? 23 : 0), w = pass ? 22 : 32, h = pass ? 70 : 118;
            if (UP[i] != pass)
                continue;
            if (pass)
                cv_rect(x - 2, 0, w + 4, h + 2, C_BLACK);
            cv_rect(x, 0, w, h, in ? home ? C_WHITE : set.scale ? C_AMB : RGB(120, 92, 40) : pass ? RGB(24, 24, 30) : RGB(48, 48, 56));
            put_name(t, (int32_t)i * 100);
            t[t[1] == '#' ? 2 : 1] = 0;
            cv_text(x + (w - text_w(&FONT_B, t)) / 2, h - 20, &FONT_B, t, in ? C_BLACK : C_GRAY);
        }
    cv_blit(0, 30);
}

/* SAVE: the name to be, a letter at a time, over the eight places it can go */
static void draw_save(void)
{
    uint32_t i;
    int32_t x = 6;
    char t[20];
    cv_begin(240, 120, C_BLACK);
    for (i = 0; i < 11u; i++) {
        const int here = i == ui.name_at;
        t[0] = ui.name[i] ? ui.name[i] : ' ';
        t[1] = 0;
        cv_rect(x, 2, 19, 28, here ? C_HI : C_LINE);
        cv_text(x + (19 - text_w(&FONT_M, t)) / 2, 4, &FONT_M, t, here ? C_BLACK : C_WHITE);
        x += 21;
    }
    for (i = 0; i < DRONE_SCENES; i++) {
        const int32_t y = 38 + (int32_t)(i % 4u) * 20;
        x = 4 + (int32_t)(i / 4u) * 118;
        cv_rect(x, y, 115, 18, i == ui.scene ? shade(C_AMB, 7) : C_LINE);
        if (ui.save_key == i + 1u)
            cv_rect(x, y, clamp((int32_t)(plat_ms() - ui.save_at) * 115 / (int32_t)SAVE_HOLD, 0, 115), 18, C_HI);
        scene_name(t, i);
        cv_text(x + 5, y + 3, &FONT_T, t, ui.save_key == i + 1u ? C_BLACK : i == ui.scene ? C_WHITE : C_GRAY);
    }
    cv_blit(0, 30);
}

static void draw_perform(uint32_t half)          /* the key map: what each key does */
{
    uint32_t i;
    char t[24];
    cv_begin(240, 60, C_BLACK);
    if (!half) {                                 /* the punch-ins, over the plates they sit between */
        for (i = 0; i < DRONE_PUNCHES; i++) {
            const int32_t x = 3 + (int32_t)(i % 6u) * 39 + (i >= 6u ? 20 : 0), y = i < 6u ? 2 : 31, on = eng.punch[i] != 0;
            const int stays = ui.punch_on >> i & 1;
            cv_rect(x, y, 37, 26, on ? C_HI : C_LINE);
            cv_text(x + (37 - text_w(&FONT_T, SHORT[i])) / 2, y + 7, &FONT_T, SHORT[i], on ? C_BLACK : C_GRAY);
            if (stays)
                cv_rect(x + 3, y + 21, 31, 3, C_BLACK);     /* latched: underlined */
        }
        cv_blit(0, 30);
        return;
    }
    for (i = 0; i < 8u; i++) {                   /* the touchplates, filled as far as they are pressed */
        const int32_t x = 3 + (int32_t)i * 29, h = (int32_t)(eng.ctl.swell[i] * 26.0f);
        cv_rect(x, 2, 27, 28, eng.edit[i].on ? shade(HUE[i], 8) : C_LINE);
        cv_rect(x, 30 - h, 27, h, HUE[i]);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 10, 9, &FONT_T, t, C_WHITE);
        cv_rect(x, 33, 27, 24, i == ui.scene || i + 1u == ui.blended ? C_HI : C_LINE);
        put(t, "S");
        put_n(t + 1, (int32_t)i + 1);
        cv_text(x + 7, 38, &FONT_T, t, i == ui.scene || i + 1u == ui.blended ? C_BLACK : C_GRAY);
    }
    cv_blit(0, 90);
}

static void draw_scope(void)
{
    int32_t i, at = 0, y, last;
    cv_begin(240, 32, C_BLACK);
    if (ui.saving)
        cv_text(6, 1, &FONT_T, "HOLD A SCENE KEY TO WRITE OVER IT   SAVE: CANCEL", C_GRAY);
    else
        for (i = 0; i < 2; i++) {                /* left PRESETS, right ALGORITHM, as on the panel */
            const uint32_t id = param_at(4u + (uint32_t)i, ui.second);
            const int hot = ui.knob_hot == 5 + i;
            knob_t kn;
            int32_t x = 6 + i * 122;
            if (id == P_NONE)
                continue;
            param_show(id, &kn);
            if (text_w(&FONT_T, kn.name) + text_w(&FONT_T, kn.val) + 6 < 114)
                x = cv_text(x, 1, &FONT_T, kn.name, hot ? C_WHITE : C_GRAY) + 5;
            cv_text(x, 1, &FONT_T, kn.val, hot ? C_WHITE : C_AMB);
        }
    {   /* from a rise through zero, so it stands still; as tall as it can be, up to eight times */
        int8_t w[DRONE_SCOPE];
        const uint32_t from = eng.scope_at;
        int32_t top = 16;
        for (i = 0; i < (int32_t)DRONE_SCOPE; i++) {
            w[i] = eng.scope[(from + (uint32_t)i) & (DRONE_SCOPE - 1u)];
            if (w[i] > top || -w[i] > top)
                top = w[i] < 0 ? -w[i] : w[i];
        }
        for (i = 1; i < 134; i++)
            if (w[i - 1] < 0 && w[i] >= 0) {
                at = i;
                break;
            }
        last = 22 - w[at] * 9 / top;
        for (i = 1; i <= 120; i++) {
            y = 22 - w[at + i] * 9 / top;
            cv_line((i - 1) * 2, last, i * 2, y, C_AMB);
            last = y;
        }
    }
    cv_blit(0, 150);
}

static void draw_knobs(void)
{
    static const char *const NAME[4] = {"PLACE", "LETTER", "IDEAS", "CLEAR"};
    uint32_t k;
    cv_begin(240, 58, C_BLACK);
    for (k = 0; k < 4u; k++) {
        const int32_t x = 2 + (int32_t)k * 60;
        const int hot = ui.knob_hot == k + 1u, second = ui.second;
        const uint32_t id = param_at(k, second), other = param_next(k);
        const felucca_font_t *f = &FONT_B;
        knob_t kn;
        if (ui.saving) {
            kn.name = NAME[k];
            kn.mixed = 0;
            kn.frac = 255;
            put(kn.val, k == 2u ? "TURN" : "TURN >");
            if (k == 0u)
                put_n(kn.val, ui.name_at + 1);
            else if (k == 1u) {
                kn.val[0] = ui.name[ui.name_at];
                kn.val[1] = 0;
                if (!kn.val[0] || kn.val[0] == ' ')
                    put(kn.val, "SPACE");
            }
        } else
            param_show(id, &kn);
        cv_rect(x, 0, 57, 57, C_LINE);
        if (second)
            cv_rect(x, 0, 57, 2, C_AMB);
        cv_text(x + 4, 3, &FONT_T, kn.name, C_GRAY);
        {
            const int about = kn.mixed && PARAM[id].reads < R_LIST;
            const int32_t in = x + 4 + (about ? 9 : 0);
            if (text_w(f, kn.val) > x + 55 - in)
                f = &FONT_T;
            if (about)                           /* (the small face has no ~) */
                cv_text(x + 3, 17, &FONT_B, "~", C_GRAY);
            cv_text(in, f == &FONT_T ? 20 : 17, f, kn.val, hot ? C_WHITE : C_HI);
        }
        if (kn.frac != 255u) {
            cv_rect(x + 4, 38, 49, 3, C_DIM);
            cv_rect(x + 4, 38, (int32_t)kn.frac * 49 / 127, 3, hot ? C_WHITE : C_AMB);
        }
        if (!ui.saving && other != P_NONE && other != id)     /* what the page's button would bring */
            cv_text(x + 4, 44, &FONT_T, PARAM[other].name, C_QUIET);
    }
    cv_blit(0, 182);
}

void app_ui_init(void)
{
    palette_set(1);                              /* amber */
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.scene = set.scene;
    ui.chord_note = -128;
    ui.redraw = 1;
    app_say("TAP A WHITE KEY", "8 DRONES");
    ui.msg_until = plat_ms() + 5000u;
}

void app_frame(void)
{
    static uint32_t last, turn;
    const uint32_t now = plat_ms();
    input();
    lights();
    if (ui.msg_until && (int32_t)(now - ui.msg_until) >= 0)
        ui.msg_until = 0, ui.redraw = 1;
    if (ui.knob_hot && now - ui.held_at > 900u)
        ui.knob_hot = 0, ui.redraw = 1;
    if (eng.prog_hold && !(ui.keys & ui.pick_keys) && now - ui.prog_ms > 1500u)
        eng.prog_hold = 0;                       /* (nothing has been touched for a while: on it goes) */
    if (ui.panic_at && now - ui.panic_at > 1200u) {
        ui.panic_at = 0;
        eng.punch[PUNCH_PANIC] = 0;
    }
    if (ui.write_at && now - ui.write_at > 60u)
        scenes_write();
    if (!quiet())
        ui.loud_at = now;
    if (ui.set_at && now - ui.set_at > 1500u && now - ui.loud_at > 1000u && !backup_held)
        settings_save();
    if (eng.shed && (int32_t)(now - load_until) > 0) {   /* four quiet seconds: an oscillator a cluster comes back */
        eng.shed--;
        load_until = now + 4000u;
    }
    if (ui.redraw || now - last >= 50u) {        /* what moves by itself: 20 times a second, a part at a time */
        const int all = ui.redraw;
        last = now;
        ui.redraw = 0;
        turn++;
        if (all || turn % 10u == 0u)
            draw_title();
        if (all)
            draw_knobs();
        if (ui.saving) {
            draw_save();
        } else if (ui.page == PG_FADE) {
            if (ui.second)
                draw_gaps();
            else
                draw_fades();
        } else if (ui.page == PG_PROG) {
            draw_prog();
        } else if (ui.page == PG_RUN) {
            draw_run();
        } else if (ui.page == PG_STRIKE) {
            draw_strike();
        } else if (scale_page()) {
            draw_scale();
        } else if (ui.page == PG_SOLO) {
            draw_keyboard();
        } else if (ui.page == PG_PERFORM) {
            draw_perform(0);
            draw_perform(1);
        } else if (ui.page == PG_ZOOM) {
            draw_zoom();
        } else if (ui.page == PG_MOTION) {
            draw_motion();
        } else if (ui.page == PG_CHORD) {
            draw_chord();
        } else if (ui.page == PG_FX || ui.page == PG_SWEEP) {
            draw_spectrum();
        } else {
            draw_keyboard();
        }
        draw_scope();
    }
}

/* ----------------------------------------------------------------- backup --- */
#include "remote.inc"

#ifdef __wasm__
#pragma GCC visibility push(default)           /* (plat_host.c takes __attribute__ away) */
int gz_page(void) { return ui.saving ? -1 : ui.page; }     /* the emulator's: what the keys are now */
#pragma GCC visibility pop
#endif
int app_backup_playing(void) { return 0; }
void app_backup_flush(void) { if (ui.set_at) settings_save(); }
void app_backup_hold(int on) { backup_held = (uint8_t)(on != 0); }
void app_backup_restored(void)
{
    uint32_t f;
    storage_load();
    settings_apply();
    f = plat_lock();
    drone_scene_recall(&eng, &scenes[set.scene], secs(set.morph_i));
    eng.prog = progs[set.scene];
    plat_unlock(f);
    ui.scene = set.scene;
    app_say("RESTORED", "8 SCENES");
}

/* ------------------------------------------------------ the simulator's checks --- */
#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    uint32_t i;
    if (!strcmp(what, "page")) *got = ui.page;
    else if (!strcmp(what, "cluster")) *got = ui.cl + 1;
    else if (!strcmp(what, "osc")) *got = ui.osc + 1;
    else if (!strcmp(what, "solo")) *got = eng.solo;
    else if (!strcmp(what, "vol_fast")) *got = cl()->vol > 40 && cl()->vol < 60;
    else if (!strcmp(what, "vol")) *got = cl()->vol;
    else if (!strcmp(what, "all")) *got = ui.all;
    else if (!strcmp(what, "osc_all")) *got = ui.osc_all;
    else if (!strncmp(what, "spread", 6) && what[6]) *got = eng.edit[(what[6] - '1') & 7].spread;
    else if (!strncmp(what, "shape", 5)) *got = eng.motion[(what[5] - '1') & 7].shape;
    else if (!strcmp(what, "pan")) *got = cl()->osc[ui.osc].pan;
    else if (!strcmp(what, "chord")) *got = set.chord;
    else if (!strncmp(what, "note", 4)) *got = osc_ct(cl(), (uint32_t)(what[4] - '1') % 6u);
    else if (!strncmp(what, "env", 3)) *got = (int)(eng.ctl.env[(what[3] - '1') & 7] * 100.0f + 0.5f);
    else if (!strncmp(what, "hits", 4)) *got = eng.prog.strike.steps[(what[4] - '1') & 7];
    else if (!strncmp(what, "strike", 6)) *got = eng.prog.strike.depth[(what[6] - '1') & 7];
    else if (!strncmp(what, "loud", 4)) *got = (int)(eng.ctl.gate[(what[4] - '1') & 7] * 100.0f + 0.5f);
    else if (!strncmp(what, "sung", 4)) *got = sung(ui.cl, (uint32_t)(what[4] - '1') % 6u);
    else if (!strcmp(what, "peakhz")) *got = (int)((float)sp_top * DRONE_SR / (float)DRONE_HEARD + 0.5f);
    else if (!strcmp(what, "saves")) *got = (int)ui.saves;
    else if (!strcmp(what, "each")) *got = note_each();
    else if (!strcmp(what, "voicing")) *got = (int)voicing();
    else if (!strcmp(what, "undos")) *got = hist_at;
    else if (!strcmp(what, "echo")) *got = (int)(drone_echo_ms(eng.extra.echo) + 0.5f);
    else if (!strncmp(what, "fadein", 6)) *got = (int)drone_fade_at(eng.motion[(what[6] - '1') & 7].fade_in, 0);
    else if (!strncmp(what, "fadeout", 7)) *got = (int)drone_fade_at(eng.motion[(what[7] - '1') & 7].fade_out, 1);
    else if (!strncmp(what, "name", 4)) *got = scenes[(what[4] - '1') & 7].name[0];
    else if (!strcmp(what, "latch")) *got = ui.latch;
    else if (!strcmp(what, "latched")) *got = ui.punch_on;
    else if (!strcmp(what, "second")) *got = ui.second;
    else if (!strcmp(what, "rate")) *got = eng.motion[ui.cl].rate;
    else if (!strcmp(what, "level")) *got = eng.motion[ui.cl].level;
    else if (!strncmp(what, "root", 4) && what[4]) *got = eng.edit[(what[4] - '1') & 7].root_ct;
    else if (!strncmp(what, "level", 5)) *got = eng.motion[(what[5] - '1') & 7].level;
    else if (!strncmp(what, "tone", 4)) *got = cl()->osc[(what[4] - '1') % 6].offset_st;
    else if (!strcmp(what, "chorus")) *got = eng.extra.chorus;
    else if (!strcmp(what, "lead")) *got = eng.lead;
    else if (!strcmp(what, "leadon")) *got = eng.lead_on;
    else if (!strcmp(what, "leadct")) *got = eng.lead_ct;
    else if (!strcmp(what, "others")) *got = (int)(eng.ctl.under * 100.0f + 0.5f);
    else if (!strcmp(what, "scale")) *got = eng.scale;
    else if (!strcmp(what, "scalen")) *got = set.scale;
    else if (!strcmp(what, "key")) *got = set.key;
    else if (!strcmp(what, "run")) *got = (int)eng.ctl.run;
    else if (!strcmp(what, "step")) *got = ui.step + 1;
    else if (!strcmp(what, "stepall")) *got = ui.step_all;
    else if (!strncmp(what, "lane", 4)) *got = eng.moves.lane[(what[4] - '0') & 3][(what[5] - '1') & 7];
    else if (!strcmp(what, "chords")) *got = eng.prog.steps;
    else if (!strcmp(what, "pstep")) *got = ui.pstep + 1;
    else if (!strcmp(what, "progat")) *got = (int)eng.ctl.prog_at + 1;
    else if (!strncmp(what, "proot", 5)) *got = eng.prog.root[(what[5] - '1') & 7];
    else if (!strncmp(what, "pchord", 6)) *got = eng.prog.chord[(what[6] - '1') & 7];
    else if (!strcmp(what, "gap")) *got = eng.moves.gap;
    else if (!strcmp(what, "pattern")) *got = eng.moves.kind;
    else if (!strcmp(what, "down")) *got = (int)eng.ctl.down;
    else if (!strcmp(what, "clock")) *got = eng.ctl.clk_on;
    else if (!strcmp(what, "tocut")) *got = eng.moves.to[0];
    else if (!strcmp(what, "toreso")) *got = eng.moves.to[1];
    else if (!strcmp(what, "reverb")) *got = eng.room.mix;
    else if (!strcmp(what, "shimmer")) *got = eng.room.shimmer;
    else if (!strcmp(what, "shimkind")) *got = eng.room.kind;
    else if (!strcmp(what, "grain")) *got = eng.extra.grain;
    else if (!strcmp(what, "ring")) *got = cl()->ring;
    else if (!strcmp(what, "scene")) *got = ui.scene + 1;
    else if (!strcmp(what, "blend")) *got = eng.blend;
    else if (!strcmp(what, "on")) { *got = 0; for (i = 0; i < 8u; i++) *got |= eng.edit[i].on << i; }
    else if (!strcmp(what, "root")) *got = cl()->root_ct;
    else if (!strcmp(what, "spread")) *got = cl()->spread;
    else if (!strcmp(what, "table")) *got = cl()->table;
    else if (!strcmp(what, "wave_a")) *got = cl()->wave_a;
    else if (!strcmp(what, "wave_b")) *got = cl()->wave_b;
    else if (!strcmp(what, "offset")) *got = cl()->osc[ui.osc].offset_st;
    else if (!strcmp(what, "touch")) *got = eng.touch[ui.cl];
    else if (!strcmp(what, "cutoff")) *got = eng.master.cutoff;
    else if (!strcmp(what, "space")) *got = eng.master.space;
    else if (!strcmp(what, "midi_st")) *got = eng.midi_st;
    else if (!strcmp(what, "punch")) { *got = 0; for (i = 0; i < DRONE_PUNCHES; i++) *got |= (eng.punch[i] != 0) << i; }
    else if (!strcmp(what, "octave")) *got = set.octave;
    else if (!strcmp(what, "midi_mode")) *got = set.midi_mode;
    else if (!strcmp(what, "saving")) *got = ui.saving;
    else if (!strcmp(what, "steps")) *got = (int)(eng.ctl.seq > 100u);
    else return 0;
    return 1;
}
#endif
