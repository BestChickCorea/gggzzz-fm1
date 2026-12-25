/* SPDX-License-Identifier: MPL-2.0 */
/* Hivegrind FM1: the app. Part of fm1-base's unity build, after the platform (gfx.c and announce.c are in scope). The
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
    uint8_t scale, key, free_chords, theme;       /* the SCALE page: an index into SCALES; 0 .. 11, C .. B; chords as they are, or kept to it */
    uint16_t custom;                             /* the scale made on the keys: a bit for each semitone over the key */
    uint8_t large, rsv;                          /* large print. (theme and large were spare to 0.26, and 0) */
} settings_t;
#define SET_SIZE_14 16u                          /* to 0.15: without SOLO's; 0.16: without SCALE's */
#define SET_SIZE_16 20u
static settings_t set;
static drone_scene_t scenes[DRONE_SCENES];
static prog_t progs[DRONE_SCENES];               /* and each one's progression, an object of its own: the scenes' is full */

#include "themes.inc"

static const uint16_t TIMES[] = {1, 2, 5, 10, 20, 30, 40, 60, 80, 100, 120, 150};     /* tenths of a second */
#define NTIMES ((int32_t)(sizeof TIMES / sizeof TIMES[0]))
static float secs(uint32_t i) { return (float)TIMES[i % (uint32_t)NTIMES] * 0.1f; }

static void settings_defaults(void)
{
    static const settings_t D = {SET_MAGIC, 1, 0, 5, 3, TOUCH_VOLUME, MIDI_TRANSPOSE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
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
    theme_apply();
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
    if (set.theme >= NTHEMES)                    /* (how it looks is no reason to lose the rest) */
        set.theme = 0;
    set.large = set.large != 0;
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
    uint8_t save_key, copy_from, edit_id;
    uint8_t pstep, pstep_all, prog_went, progs_new;      /* PROG: as RUNNER's; a key has set the step SELECT is on */
    uint32_t prog_ms;                            /* when it was last edited: it stays on that step a moment */
    uint8_t step, step_all, lane;                /* RUNNER: the step SELECT is on, or all of them; which lane */
    uint8_t spread_was[DRONE_CLUSTERS];          /* each drone's spread before a chord went into it */
    uint8_t chord_went;                          /* AFTER KEY = NEXT: a key has put its chord in the selected drone */
    uint32_t save_at, edit_at, enc_at[2 + 4];     /* edit: the last turn of a knob, and which */
    uint8_t latch, latch_used, solo_lock, pick_solo;     /* ARP: every punch-in latches; used while held */
    uint8_t second, peek_second;                 /* the page's second page is up */
    int8_t chord_note;                           /* the chord over all eight: its root, semitones from C4; -128 none yet */
    uint8_t knob_hot;                            /* the knob just turned, 1 .. 4 */
    char msg[2][28];
    char name[12];                               /* the save page's: what the scene will be called */
    uint8_t name_at, idea;
} ui;
static uint8_t backup_held;
void app_say(const char *a, const char *b);

static const uint8_t WHITE[16] = PLAT_WHITE_KEYS, BLACK[11] = PLAT_BLACK_KEYS;
static const char *const PUNCH[DRONE_PUNCHES] = {"X-FM SURGE", "RING CRUSH", "SUB -1 OCT", "SUB -2 OCT", "SWARM FLARE",
    "FILTER SWELL", "GRAIN FREEZE", "STEREO SPIN", "TAPE SAG", "MUTATE", "PANIC"};
static const char *const MODES[MIDI_MODES] = {"TRANSPOSE", "POLY LATCH", "GATED PAD"};
static const char *const DESTS[TOUCH_DESTS] = {"VOLUME", "FOLD", "X-FM"};
static const uint16_t HUE[DRONE_CLUSTERS] = {RGB(255, 112, 84), RGB(255, 144, 40), RGB(255, 200, 48), RGB(176, 224, 64),
    RGB(64, 216, 144), RGB(56, 192, 240), RGB(140, 162, 255), RGB(224, 136, 245)};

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

#include "controls.inc"
#include "scenes.inc"
#include "panel.inc"
#include "screen.inc"

void app_ui_init(void)
{
    theme_apply();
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
    const uint32_t now = plat_ms();              /* (input() below, or a message, may stamp 1 ms past it: compared signed, that's recent) */
    input();
    lights();
    if (ui.msg_until && (int32_t)(now - ui.msg_until) >= 0)
        ui.msg_until = 0, ui.redraw = 1;
    if (ui.knob_hot && (int32_t)(now - ui.held_at) > (set.large ? 1500 : 900))
        ui.knob_hot = 0, ui.redraw = 1;
    if (eng.prog_hold && !(ui.keys & ui.pick_keys) && (int32_t)(now - ui.prog_ms) > 1500)
        eng.prog_hold = 0;                       /* (nothing has been touched for a while: on it goes) */
    if (ui.panic_at && (int32_t)(now - ui.panic_at) > 1200) {
        ui.panic_at = 0;
        eng.punch[PUNCH_PANIC] = 0;
    }
    if (ui.write_at && (int32_t)(now - ui.write_at) > 60)
        scenes_write();
    if (!quiet())
        ui.loud_at = now;
    if (ui.set_at && (int32_t)(now - ui.set_at) > 1500 && now - ui.loud_at > 1000u && !backup_held)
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
        } else if (set.large && ui.knob_hot) {
            draw_large();                        /* (only the picture: what the keys and knobs do stays as it was) */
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
    static drone_scene_t kept;                   /* "keep", then "back": the sound as it was, for a test to go on from */
    static prog_t kept_prog;
    if (!strcmp(what, "keep")) {
        memset(&kept, 0, sizeof kept);
        drone_scene_capture(&eng, &kept);
        kept_prog = eng.prog;
        *got = 1;
    } else if (!strncmp(what, "early", 5)) {     /* a frame, its times all 1 ms ahead of its clock: none is up. What was, a bit each */
        const __typeof__(ui) had = ui;
        const uint8_t hold = eng.prog_hold, stop = eng.punch[PUNCH_PANIC];
        const uint32_t to = plat_ms() + 1u;
        ui.loud_at = to - 60000u;                /* (or the settings would wait anyway) */
        ui.knob_hot = eng.prog_hold = ui.save_key = 1;
        eng.punch[PUNCH_PANIC] = 127;
        ui.held_at = ui.prog_ms = ui.panic_at = ui.write_at = ui.set_at = ui.save_at = to;
        app_frame();
        *got = !ui.knob_hot | !eng.prog_hold << 1 | (!ui.panic_at || !eng.punch[PUNCH_PANIC]) << 2 | !ui.write_at << 3 | !ui.set_at << 4 | !ui.save_key << 5;
        ui = had;
        ui.redraw = 1;
        eng.prog_hold = hold;
        eng.punch[PUNCH_PANIC] = stop;
    } else if (!strcmp(what, "colors_ok")) {     /* every scheme's contrast (themes.inc) */
        *got = themes_ok(HUE, DRONE_CLUSTERS);
    } else if (!strcmp(what, "color")) {
        *got = set.theme;
    } else if (!strcmp(what, "large")) {
        *got = set.large;
    } else if (!strcmp(what, "back")) {
        for (i = 0; i < DRONE_CLUSTERS; i++)     /* (what sounds goes on) */
            kept.cluster[i].on = eng.edit[i].on;
        drone_scene_recall(&eng, &kept, 0.3f);
        eng.prog = kept_prog;
        *got = 1;
    } else if (!strcmp(what, "was_same")) {      /* as at "keep"? */
        static drone_scene_t now;
        memset(&now, 0, sizeof now);
        drone_scene_capture(&eng, &now);
        *got = !memcmp(&now, &kept, sizeof now) && !memcmp(&eng.prog, &kept_prog, sizeof kept_prog);
    } else if (!strcmp(what, "page")) *got = ui.page;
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
