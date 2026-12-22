/* SPDX-License-Identifier: MPL-2.0 */
/* Buzz Box: the app. Part of fm1-base's unity build, after the platform (gfx.c and announce.c are in scope). The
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

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)      /* the audio interrupt, CPU0 */
{
    const float gain = (float)master_q12 * (1.0f / 4096.0f);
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
    uint8_t chord, chord_how;                    /* the CHORD page: voicing | inside << 2 | equal << 3 */
    uint8_t rsv;
} settings_t;
static settings_t set;
static drone_scene_t scenes[DRONE_SCENES];

static const uint16_t TIMES[] = {1, 2, 5, 10, 20, 30, 40, 60, 80, 100, 120, 150};     /* tenths of a second */
#define NTIMES ((int32_t)(sizeof TIMES / sizeof TIMES[0]))
static float secs(uint32_t i) { return (float)TIMES[i % (uint32_t)NTIMES] * 0.1f; }

static void settings_defaults(void)
{
    static const settings_t D = {SET_MAGIC, 1, 0, 5, 3, TOUCH_VOLUME, MIDI_TRANSPOSE, 0, 0, 0, 0, 0, 0};
    set = D;
}

static void settings_apply(void)
{
    eng.touch_dest = set.touch_dest;
    eng.midi_mode = set.midi_mode;
    eng.octave = set.octave;
    eng.tune_ct = set.tune;
    midi_ch = set.midi_ch;
    drone_set_release(&eng, secs(set.release_i) * 0.8f);
}

static void storage_load(void)
{
    uint32_t i;
    int n = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    if (n != (int)sizeof set || set.magic != SET_MAGIC || set.version != 1u || set.scene >= DRONE_SCENES
        || set.morph_i >= NTIMES || set.release_i >= NTIMES || set.touch_dest >= TOUCH_DESTS
        || set.midi_mode >= MIDI_MODES || set.midi_ch > 16u || set.octave < -2 || set.octave > 2 || set.tune < -50
        || set.tune > 50 || set.chord >= DRONE_CHORDS || (set.chord_how & 3u) >= DRONE_VOICINGS || set.chord_how > 15u)
        settings_defaults();
    n = plat_store_load(OBJ_SCENES, scenes, sizeof scenes);
    if (n == (int)(DRONE_SCENES * DRONE_SCENE_V1_SIZE)) {    /* 0.1's and 0.2's: spread out in place, the last first */
        static uint8_t one[DRONE_SCENE_V1_SIZE];
        for (i = DRONE_SCENES; i-- > 0u;) {
            memcpy(one, (const uint8_t *)scenes + i * DRONE_SCENE_V1_SIZE, sizeof one);
            if (!drone_scene_upgrade(one, &scenes[i]))
                scenes[i].version = 0;
        }
        n = (int)sizeof scenes;
    }
    for (i = 0; i < DRONE_SCENES; i++)
        if (n != (int)sizeof scenes || !drone_scene_valid(&scenes[i]))
            drone_scene_factory(i, &scenes[i]);
}

void app_init(void)
{
    uint32_t f;
    drone_init(&eng, &mem);
    storage_load();
    settings_apply();
    f = plat_lock();
    drone_scene_recall(&eng, &scenes[set.scene], 0.1f);
    app_panic();                                 /* it starts silent: a white key brings a cluster in */
    plat_unlock(f);
    touch_on(1);
    two_cores = plat_cpu2_set(1) == 0;           /* only here: before the audio and the timers start */
}

/* --------------------------------------------------------------------- UI --- */
enum { PG_CLUSTER, PG_ZOOM, PG_PERFORM, PG_FX, PG_MOTION, PG_SETUP, PG_FX2, PG_CHORD, PG_FADE, NPAGES };
static const char *const PAGE[NPAGES] = {"CLUSTER", "OSC ZOOM", "PERFORM", "MASTER FX", "MOTION", "SETUP", "MORE FX", "CHORD", "FADES"};
static struct {
    uint32_t keys, btn, down_at[NKEYS];
    uint32_t msg_until, set_at, held_at;
    uint8_t page, cl, osc, redraw, saving, scene, blended, dirty, hot, held_used, full;
    uint32_t pick_keys;                          /* keys that went down on a page where they pick, not play */
    uint32_t peek_at;                            /* a page button went down: held, its page goes when it's let go */
    uint32_t sel_at;
    uint16_t punch_on;                           /* the punch-ins latched, a bit each */
    uint8_t peek_b, peek_from;
    uint8_t latch, latch_used, sel_lock, solo_lock;     /* ARP: every punch-in latches; used while held; SEL stays */
    int8_t chord_note;                           /* the last root played, semitones from C4; -128 none yet */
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

/* ---- the four knobs of each page: SEL held gives the second row ---- */
typedef struct { const char *name; char val[20]; uint8_t frac; } knob_t;      /* frac: the bar, 0 .. 127; 255 none */
/* ---- undo (REC) and redo (SEL + REC): whole scenes, before each change. hist[at] is where we are, not stored until
 * we leave it; below it what was, above it what was undone ---- */
#define UNDOS 14u
typedef struct { drone_scene_t s; uint8_t scene, dirty; } undo_t;
static PLAT_POOL undo_t hist[UNDOS + 1u];
static uint8_t hist_at, hist_top;

static void hist_keep(undo_t *u)
{
    memset(&u->s, 0, sizeof u->s);
    drone_scene_capture(&eng, &u->s);
    u->scene = ui.scene;
    u->dirty = ui.dirty;
}

static void undo_mark(void)                      /* before a change */
{
    hist_keep(&hist[hist_at]);
    if (hist_at && !memcmp(&hist[hist_at - 1u].s, &hist[hist_at].s, sizeof hist[0].s)) {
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
    for (i = 0; i < DRONE_CLUSTERS; i++)
        eng.edit[i].on = on[i];
    plat_unlock(f);
    ui.scene = u->scene;
    ui.dirty = u->dirty;
    ui.blended = 0;
    ui.chord_note = -128;
    app_say(back ? "UNDONE" : "REDONE", "SEL+REC: REDO");
}

static void gesture(uint32_t id)                 /* a knob is about to change something: the start of a turn is marked */
{
    const uint32_t now = plat_ms();
    if (id != ui.edit_id || now - ui.edit_at > 900u)
        undo_mark();
    ui.edit_id = (uint8_t)id;
    ui.edit_at = now;
}

static int sel(void) { return ui.sel_lock || (ui.btn >> B_SEL & 1u); }
static int latching(void) { return ui.latch || (ui.btn >> B_ARP & 1u); }   /* what goes down now stays */
static const char *const SHAPES[DRONE_SHAPES] = {"SINE", "TRIANGLE", "RAMP", "SQUARE", "RANDOM"};
static const char *const VOICINGS[DRONE_VOICINGS] = {"CLOSE", "OPEN", "DRONE"};
static uint32_t voicing(void) { return set.chord_how & 3u; }
static int inside(void) { return set.chord_how >> 2 & 1u; }
static int pure(void) { return !(set.chord_how >> 3 & 1u); }
static motion_t *mo(void) { return &eng.motion[ui.cl]; }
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

static void knob_get(uint32_t k, knob_t *o)
{
    cluster_t *c = cl();
    osc_param_t *q = &c->osc[ui.osc];
    char *v = o->val;
    uint32_t id = ui.page * 8u + (sel() ? 4u : 0u) + k;
    o->frac = 255;
    v[0] = 0;
    o->name = "";
    if (ui.saving) {
        static const char *const N[4] = {"PLACE", "LETTER", "IDEAS", "CLEAR"};
        o->name = N[k];
        if (k == 0u)
            put_n(v, ui.name_at + 1);
        else if (k == 1u) {
            v[0] = ui.name[ui.name_at] ? ui.name[ui.name_at] : ' ';
            v[1] = 0;
            if (v[0] == ' ')
                put(v, "SPACE");
        } else
            put(v, k == 2u ? "TURN" : "TURN >");
        return;
    }
#define PCT(nm, x) do { o->name = nm; put_pct(v, x); o->frac = (uint8_t)(x); } while (0)
    switch (id) {
    case PG_CLUSTER * 8 + 0: o->name = "ROOT"; put_note(v, c->root_ct); o->frac = (uint8_t)((c->root_ct - DRONE_ROOT_MIN) * 127 / 8400); break;
    case PG_CLUSTER * 8 + 1: PCT("SPREAD", c->spread); break;
    case PG_CLUSTER * 8 + 2: PCT("MORPH A-B", c->morph); break;
    case PG_CLUSTER * 8 + 3:
        if (ui.cl & 1u) PCT("X-FM IN", c->xfm);
        else { o->name = "X-FM IN"; put(v, "NONE"); }
        break;
    case PG_CLUSTER * 8 + 4: o->name = "FINE"; put_note(v, c->root_ct); break;
    case PG_CLUSTER * 8 + 5: PCT("WIDTH", c->width); break;
    case PG_CLUSTER * 8 + 6: PCT("VOLUME", c->vol); break;
    case PG_CLUSTER * 8 + 7:
        if (ui.cl & 1u) PCT("RING IN", c->ring);
        else { o->name = "RING IN"; put(v, "NONE"); }
        break;
    case PG_FX2 * 8 + 0: case PG_FX2 * 8 + 4: PCT("CHORUS", eng.extra.chorus); break;
    case PG_FX2 * 8 + 1: case PG_FX2 * 8 + 5: {      /* 200 ms down to 5 ms */
        int32_t ms = (int32_t)(200.0f * fm_exp2f(-5.3219f * (float)eng.extra.grain * (1.0f / 127.0f)) + 0.5f);
        o->name = "GRAIN"; put(put_n(v, ms), " MS"); o->frac = (uint8_t)(127 - eng.extra.grain);
        break;
    }
    case PG_FX2 * 8 + 2: case PG_FX2 * 8 + 6: o->name = "ECHO TIME"; put(put_n(v, (int32_t)(drone_echo_ms(eng.extra.echo) + 0.5f)), " MS"); o->frac = (uint8_t)DRONE_ECHO_AT(eng.extra.echo); break;
    case PG_FX2 * 8 + 3: case PG_FX2 * 8 + 7: PCT("VOWEL", eng.master.vowel); break;
    case PG_FADE * 8 + 0: case PG_FADE * 8 + 1: case PG_FADE * 8 + 4: case PG_FADE * 8 + 5: {
        const int out = k == 1u;                 /* all eight as the selected one shows; with SEL that one alone */
        const uint32_t at = drone_fade_at(out ? mo()->fade_out : mo()->fade_in, out);
        o->name = sel() ? (out ? "OUT, ONE" : "IN, ONE") : out ? "FADE OUT" : "FADE IN";
        put_fade(v, at, out);
        o->frac = (uint8_t)(at * 127u / (DRONE_FADES - 1u));
        break;
    }
    case PG_FADE * 8 + 2: case PG_FADE * 8 + 6: o->name = "SCENE TIME"; put_t(v, set.morph_i); o->frac = (uint8_t)(set.morph_i * 127 / (NTIMES - 1)); break;
    case PG_FADE * 8 + 3: case PG_FADE * 8 + 7: o->name = "RELEASE"; put_t(v, set.release_i); o->frac = (uint8_t)(set.release_i * 127 / (NTIMES - 1)); break;
    case PG_ZOOM * 8 + 0: o->name = "OFFSET"; put(put_sgn(v, q->offset_st), " ST"); o->frac = (uint8_t)((q->offset_st + 24) * 127 / 48); break;
    case PG_ZOOM * 8 + 1: o->name = "FINE"; put(put_sgn(v, q->fine_ct), " CT"); o->frac = (uint8_t)((q->fine_ct + 50) * 127 / 100); break;
    case PG_ZOOM * 8 + 2: PCT("VOLUME", q->vol); break;
    case PG_ZOOM * 8 + 3: o->name = "WAVE"; put(v, drone_wave_name(q->wave)); break;
    case PG_ZOOM * 8 + 4: o->name = "PAN"; o->frac = (uint8_t)(q->pan + 64);
        if (!q->pan) put(v, "CENTRE"); else put_n(put(v, q->pan < 0 ? "L " : "R "), q->pan < 0 ? -q->pan : q->pan);
        break;
    case PG_PERFORM * 8 + 4: o->name = "SCENE TIME"; put_t(v, set.morph_i); o->frac = (uint8_t)(set.morph_i * 127 / (NTIMES - 1)); break;
    case PG_PERFORM * 8 + 5: o->name = "RELEASE"; put_t(v, set.release_i); o->frac = (uint8_t)(set.release_i * 127 / (NTIMES - 1)); break;
    case PG_PERFORM * 8 + 6: case PG_MOTION * 8 + 6: o->name = "DRIFT"; put(put_n(v, (eng.master.drift * 15 + 63) / 127), " CT"); o->frac = eng.master.drift; break;
    case PG_PERFORM * 8 + 7: case PG_MOTION * 8 + 7: o->name = "ALL MOTION"; put(put_n(v, (eng.master.motion * 100 + 32) / 64), "%"); o->frac = eng.master.motion; break;
    case PG_PERFORM * 8 + 0: PCT("TENSION", eng.master.tension); break;
    case PG_PERFORM * 8 + 1: PCT("BUZZ FOLD", eng.master.fold); break;
    case PG_PERFORM * 8 + 2: PCT("VOWEL", eng.master.vowel); break;
    case PG_PERFORM * 8 + 3: PCT("SPACE", eng.master.space); break;
    case PG_FX * 8 + 0: case PG_FX * 8 + 4: PCT("CUTOFF", eng.master.cutoff); break;
    case PG_FX * 8 + 1: case PG_FX * 8 + 5: PCT("RESONANCE", eng.master.reso); break;
    case PG_FX * 8 + 2: case PG_FX * 8 + 6: PCT("BUZZ FOLD", eng.master.fold); break;
    case PG_FX * 8 + 3: case PG_FX * 8 + 7: PCT("SPACE", eng.master.space); break;
    case PG_MOTION * 8 + 0: {
        const int32_t h = (int32_t)(drone_rate_hz(mo()->rate) * 100.0f + 0.5f);
        char *p = put_n(v, h / 100);
        o->name = "RATE";
        *p++ = '.';
        *p++ = (char)('0' + h / 10 % 10);
        *p++ = (char)('0' + h % 10);
        put(p, " HZ");
        o->frac = mo()->rate;
        break;
    }
    case PG_MOTION * 8 + 1: o->name = "SHAPE"; put(v, SHAPES[mo()->shape]); break;
    case PG_MOTION * 8 + 2: PCT("MORPH", mo()->morph); break;
    case PG_MOTION * 8 + 3: PCT("PAN", mo()->pan); break;
    case PG_MOTION * 8 + 4: PCT("LEVEL", mo()->level); break;
    case PG_MOTION * 8 + 5: PCT("PITCH", mo()->pitch); break;
    case PG_CHORD * 8 + 0: case PG_CHORD * 8 + 4: o->name = "CHORD"; put(v, drone_chord_name(set.chord)); break;
    case PG_CHORD * 8 + 1: case PG_CHORD * 8 + 5: o->name = "VOICING"; put(v, VOICINGS[voicing()]); break;
    case PG_CHORD * 8 + 2: case PG_CHORD * 8 + 6: o->name = "INTO"; if (inside()) put_n(put(v, "ONLY "), ui.cl + 1); else put(v, "ALL 8"); break;
    case PG_CHORD * 8 + 3: case PG_CHORD * 8 + 7: o->name = "TUNING"; put(v, pure() ? "PURE" : "EQUAL"); break;
    case PG_SETUP * 8 + 0: case PG_SETUP * 8 + 4: o->name = "MIDI NOTES"; put(v, MODES[set.midi_mode]); break;
    case PG_SETUP * 8 + 1: case PG_SETUP * 8 + 5: o->name = "MIDI CH"; if (set.midi_ch) put_n(v, set.midi_ch); else put(v, "ALL"); break;
    case PG_SETUP * 8 + 2: case PG_SETUP * 8 + 6: o->name = "TOUCH TO"; put(v, DESTS[set.touch_dest]); break;
    case PG_SETUP * 8 + 3: case PG_SETUP * 8 + 7: o->name = "TUNE"; put(put_sgn(v, set.tune), " CT"); o->frac = (uint8_t)((set.tune + 50) * 127 / 100); break;
    default: break;
    }
#undef PCT
}

static void turn_u7(uint8_t *p, int32_t n) { *p = (uint8_t)clamp(*p + n * 2, 0, 127); }

static void set_touched(void)                    /* a setting changed: saved once the hand has left it */
{
    settings_apply();
    ui.set_at = plat_ms() | 1u;
}

/* the chord as the page has it, at ui.chord_note: into the drones, gliding. Silent ones wake: a chord is to be heard */
static void chord_play(void)
{
    uint32_t i, f, any = 0;
    if (ui.chord_note == -128)
        return;
    f = plat_lock();
    if (inside()) {
        drone_chord_inside(&eng, ui.cl, ui.chord_note, set.chord, voicing(), pure());
        eng.edit[ui.cl].on = 1;
    } else {
        drone_chord_all(&eng, ui.chord_note, set.chord, voicing(), pure());
        for (i = 0; i < DRONE_CLUSTERS; i++)
            any |= eng.edit[i].on;
        for (i = 0; !any && i < 5u; i++)
            eng.edit[i].on = 1;
    }
    eng.blend = 0;
    drone_glide(&eng, 0.5f);
    plat_unlock(f);
    ui.blended = 0;
    ui.dirty = 1;
    ui.redraw = 1;
}
static void chord_set(void) { set_touched(); chord_play(); }     /* the page's knobs: heard at once, once there's a root */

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

static void fade_turn(int out, int32_t n)
{
    const uint8_t v = (uint8_t)(1 + clamp((int32_t)drone_fade_at(out ? mo()->fade_out : mo()->fade_in, out) + n, 0, (int32_t)DRONE_FADES - 1));
    uint32_t i;
    for (i = 0; i < DRONE_CLUSTERS; i++)
        if (i == ui.cl || !sel())
            *(out ? &eng.motion[i].fade_out : &eng.motion[i].fade_in) = v;
}

static void knob_turn(uint32_t k, int32_t n)
{
    cluster_t *c = cl();
    osc_param_t *q = &c->osc[ui.osc];
    knob_t kn;
    if (!n)
        return;
    if (ui.saving) {
        name_turn(k, n);
        return;
    }
    if (ui.page != PG_SETUP)
        gesture(ui.page * 8u + (sel() ? 4u : 0u) + k);
    switch (ui.page * 8u + (sel() ? 4u : 0u) + k) {
    case PG_CLUSTER * 8 + 0: c->root_ct = (int16_t)clamp_ct(c->root_ct + n * 100); break;
    case PG_CLUSTER * 8 + 1: turn_u7(&c->spread, n); break;
    case PG_CLUSTER * 8 + 2: turn_u7(&c->morph, n); break;
    case PG_CLUSTER * 8 + 3: if (ui.cl & 1u) turn_u7(&c->xfm, n); break;
    case PG_CLUSTER * 8 + 4: c->root_ct = (int16_t)clamp_ct(c->root_ct + n); break;
    case PG_CLUSTER * 8 + 5: turn_u7(&c->width, n); break;
    case PG_CLUSTER * 8 + 6: turn_u7(&c->vol, n); break;
    case PG_CLUSTER * 8 + 7: if (ui.cl & 1u) turn_u7(&c->ring, n); break;
    case PG_FX2 * 8 + 0: case PG_FX2 * 8 + 4: turn_u7(&eng.extra.chorus, n); break;
    case PG_FX2 * 8 + 1: case PG_FX2 * 8 + 5: turn_u7(&eng.extra.grain, -n); break;
    case PG_FX2 * 8 + 2: case PG_FX2 * 8 + 6: eng.extra.echo = (uint8_t)clamp((int32_t)DRONE_ECHO_AT(eng.extra.echo) + n * 2, 1, 127); break;
    case PG_FX2 * 8 + 3: case PG_FX2 * 8 + 7: turn_u7(&eng.master.vowel, n); break;
    case PG_FADE * 8 + 0: case PG_FADE * 8 + 4: fade_turn(0, n); break;
    case PG_FADE * 8 + 1: case PG_FADE * 8 + 5: fade_turn(1, n); break;
    case PG_FADE * 8 + 2: case PG_FADE * 8 + 6: set.morph_i = (uint8_t)clamp(set.morph_i + n, 0, NTIMES - 1); set_touched(); break;
    case PG_FADE * 8 + 3: case PG_FADE * 8 + 7: set.release_i = (uint8_t)clamp(set.release_i + n, 0, NTIMES - 1); set_touched(); break;
    case PG_ZOOM * 8 + 0: q->offset_st = (int8_t)clamp(q->offset_st + n, -24, 24); break;
    case PG_ZOOM * 8 + 1: q->fine_ct = (int8_t)clamp(q->fine_ct + n, -50, 50); break;
    case PG_ZOOM * 8 + 2: turn_u7(&q->vol, n); break;
    case PG_ZOOM * 8 + 3: {
        int32_t w = clamp((q->wave == WAVE_CLUSTER ? -1 : q->wave) + n, -1, DRONE_WAVES - 1);
        q->wave = w < 0 ? WAVE_CLUSTER : (uint8_t)w;
        break;
    }
    case PG_ZOOM * 8 + 4: q->pan = (int8_t)clamp(q->pan + n * 2, -64, 63); break;
    case PG_PERFORM * 8 + 4: set.morph_i = (uint8_t)clamp(set.morph_i + n, 0, NTIMES - 1); set_touched(); break;
    case PG_PERFORM * 8 + 5: set.release_i = (uint8_t)clamp(set.release_i + n, 0, NTIMES - 1); set_touched(); break;
    case PG_PERFORM * 8 + 6: case PG_MOTION * 8 + 6: turn_u7(&eng.master.drift, n); break;
    case PG_PERFORM * 8 + 7: case PG_MOTION * 8 + 7: turn_u7(&eng.master.motion, n); break;
    case PG_PERFORM * 8 + 0: turn_u7(&eng.master.tension, n); break;
    case PG_PERFORM * 8 + 1: case PG_FX * 8 + 2: case PG_FX * 8 + 6: turn_u7(&eng.master.fold, n); break;
    case PG_PERFORM * 8 + 2: turn_u7(&eng.master.vowel, n); break;
    case PG_PERFORM * 8 + 3: case PG_FX * 8 + 3: case PG_FX * 8 + 7: turn_u7(&eng.master.space, n); break;
    case PG_FX * 8 + 0: case PG_FX * 8 + 4: turn_u7(&eng.master.cutoff, n); break;
    case PG_FX * 8 + 1: case PG_FX * 8 + 5: turn_u7(&eng.master.reso, n); break;
    case PG_MOTION * 8 + 0: mo()->rate = (uint8_t)clamp(mo()->rate + n, 0, 127); break;
    case PG_MOTION * 8 + 1: mo()->shape = (uint8_t)clamp(mo()->shape + n, 0, DRONE_SHAPES - 1); break;
    case PG_MOTION * 8 + 2: turn_u7(&mo()->morph, n); break;
    case PG_MOTION * 8 + 3: turn_u7(&mo()->pan, n); break;
    case PG_MOTION * 8 + 4: turn_u7(&mo()->level, n); break;
    case PG_MOTION * 8 + 5: turn_u7(&mo()->pitch, n); break;
    case PG_CHORD * 8 + 0: case PG_CHORD * 8 + 4: set.chord = (uint8_t)clamp(set.chord + n, 0, (int32_t)DRONE_CHORDS - 1); chord_set(); break;
    case PG_CHORD * 8 + 1: case PG_CHORD * 8 + 5: set.chord_how = (uint8_t)((set.chord_how & ~3u) | (uint32_t)clamp((int32_t)voicing() + n, 0, DRONE_VOICINGS - 1)); chord_set(); break;
    case PG_CHORD * 8 + 2: case PG_CHORD * 8 + 6:        /* (only where the next chord goes: nothing changes yet) */
        set.chord_how = (uint8_t)(n > 0 ? set.chord_how | 4u : set.chord_how & ~4u);
        ui.chord_note = -128;
        set_touched();
        break;
    case PG_CHORD * 8 + 3: case PG_CHORD * 8 + 7: set.chord_how = (uint8_t)(n > 0 ? set.chord_how | 8u : set.chord_how & ~8u); chord_set(); break;
    case PG_SETUP * 8 + 0: case PG_SETUP * 8 + 4: set.midi_mode = (uint8_t)clamp(set.midi_mode + n, 0, MIDI_MODES - 1); eng.midi_st = 0; set_touched(); break;
    case PG_SETUP * 8 + 1: case PG_SETUP * 8 + 5: set.midi_ch = (uint8_t)clamp(set.midi_ch + n, 0, 16); set_touched(); break;
    case PG_SETUP * 8 + 2: case PG_SETUP * 8 + 6: set.touch_dest = (uint8_t)clamp(set.touch_dest + n, 0, TOUCH_DESTS - 1); set_touched(); break;
    case PG_SETUP * 8 + 3: case PG_SETUP * 8 + 7: set.tune = (int8_t)clamp(set.tune + n, -50, 50); set_touched(); break;
    default: break;
    }
    if ((ui.page <= PG_MOTION || ui.page == PG_FX2 || (ui.page == PG_FADE && k < 2u)) && !(ui.page == PG_PERFORM && sel() && k < 2u))
        ui.dirty = 1;
    ui.knob_hot = (uint8_t)(k + 1u);
    ui.held_at = plat_ms();
    ui.redraw = 1;
    if (ann_on()) {
        char t[40], *p;
        knob_get(k, &kn);
        p = put(t, kn.name);
        *p++ = ' ';
        put(p, kn.val);
        ann_say(t, 0, ANN_NOW);
    }
}

static void page_to(uint32_t p)
{
    ui.saving = 0;
    ui.page = (uint8_t)p;
    eng.solo = 0;
    ui.solo_lock = 0;
    ui.chord_note = -128;
    ui.msg_until = 0;                            /* (the title shows at once) */
    ui.redraw = 1;
    ui.knob_hot = 0;
    if (ann_on())
        ann_say(PAGE[p], 0, ANN_NOW);
}

/* ---- scenes ---- */
static void scene_name(char *p, uint32_t i) { put(put(put_n(p, (int32_t)i + 1), " "), scenes[i].name); }

static void scene_save(uint32_t i)
{
    char t[20];
    int rc;
    uint32_t n = sizeof ui.name;
    while (n && (!ui.name[n - 1u] || ui.name[n - 1u] == ' '))
        ui.name[--n] = 0;                        /* no spaces after it */
    if (!ui.name[0])
        put_n(put(ui.name, "SCENE "), (int32_t)i + 1);
    memcpy(scenes[i].name, ui.name, sizeof ui.name);
    drone_scene_capture(&eng, &scenes[i]);
    rc = backup_held ? -1 : plat_store_save(OBJ_SCENES, scenes, sizeof scenes);
    ui.saving = ui.dirty = 0;
    set.scene = ui.scene = (uint8_t)i;
    set_touched();
    scene_name(t, i);
    app_say(rc ? "NOT SAVED" : "SAVED", t);
}

static void scene_key(uint32_t i)                /* an upper white key went down */
{
    char t[20];
    uint32_t j, f;
    if (ui.saving) {
        scene_save(i);
        return;
    }
    for (j = 0; j < DRONE_SCENES; j++)
        if (j != i && (ui.keys >> WHITE[8u + j] & 1u))
            break;                               /* another scene key is held: halfway between the two */
    undo_mark();
    f = plat_lock();
    if (j < DRONE_SCENES) {
        drone_scene_blend(&eng, &scenes[i]);
        ui.blended = (uint8_t)(i + 1u);
    } else {
        drone_scene_recall(&eng, &scenes[i], secs(set.morph_i));
        ui.scene = (uint8_t)i;
        ui.blended = 0;
    }
    plat_unlock(f);
    ui.dirty = 0;
    if (!ui.blended) {
        set.scene = (uint8_t)i;
        set_touched();
    }
    scene_name(t, i);
    app_say(ui.blended ? "HALFWAY TO" : "MORPHING TO", t);
}

/* ---- the panel ---- */
static void osc_reset(uint32_t i)                /* as its cluster has it */
{
    static const osc_param_t PLAIN = {0, 0, 100, 0, WAVE_CLUSTER, 0};
    undo_mark();
    cl()->osc[i] = PLAIN;
    ui.dirty = 1;
}

/* OSC ZOOM: the lower white keys pick. 1 .. 6 an oscillator (held: solo; with SEL: back to plain), 7 and 8 the
 * cluster before and after */
static void zoom_key(uint32_t i)
{
    char t[24], *p;
    if (i >= DRONE_OSCS) {
        ui.cl = (uint8_t)((ui.cl + (i == DRONE_OSCS ? DRONE_CLUSTERS - 1u : 1u)) % DRONE_CLUSTERS);
        put_n(t, ui.cl + 1);
        if (ann_on())
            ann_say("CLUSTER", t, ANN_NOW);
    } else {
        ui.osc = (uint8_t)i;
        p = put_n(t, (int32_t)i + 1);
        if (sel()) {
            osc_reset(i);
            put(p, " AS ITS CLUSTER");
            app_say("OSCILLATOR", t);
        } else if (ann_on())
            ann_say("OSC", t, ANN_NOW);
    }
    ui.redraw = 1;
}

/* MOTION: the lower white keys pick a cluster (held: alone; with SEL: this one's movement copied to it) */
static void motion_key(uint32_t i)
{
    char t[24];
    if (sel()) {
        const uint8_t in = eng.motion[i].fade_in, out = eng.motion[i].fade_out;
        undo_mark();
        eng.motion[i] = eng.motion[ui.cl];       /* (its fades are its own) */
        eng.motion[i].fade_in = in;
        eng.motion[i].fade_out = out;
        ui.dirty = 1;
        put_n(put(t, "TO CLUSTER "), (int32_t)i + 1);
        app_say("MOTION COPIED", t);
        return;
    }
    ui.cl = (uint8_t)i;
    ui.redraw = 1;
    put_n(t, (int32_t)i + 1);
    if (ann_on())
        ann_say("CLUSTER", t, ANN_NOW);
}

/* CHORD: every key is a note. With SEL, and a chord going inside one cluster: then on to the next cluster */
static void chord_key(uint32_t k)
{
    char t[24], *p;
    undo_mark();
    ui.chord_note = (int8_t)((int32_t)k - 7);    /* key 0 is F3 */
    chord_play();
    p = put_name(t, ui.chord_note * 100);
    *p++ = ' ';
    put(p, drone_chord_name(set.chord));
    if (inside() && sel()) {
        ui.cl = (uint8_t)((ui.cl + 1u) % DRONE_CLUSTERS);
        ui.chord_note = -128;                    /* (the knobs would change the wrong one) */
    }
    if (ann_on())
        ann_say(t, 0, ANN_NOW);
}

static uint32_t solo_of(uint32_t i)              /* the solo that white key i asks for on this page; 0 none */
{
    return ui.page == PG_ZOOM && i < DRONE_OSCS ? 1u + ui.cl * DRONE_OSCS + i : ui.page == PG_MOTION ? DRONE_SOLO_CLUSTER + i : 0u;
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
    if (down && ui.page == PG_CHORD && !ui.saving) {
        ui.pick_keys |= 1u << k;
        chord_key(k);
        return;
    }
    for (i = 0; down && i < 8u; i++) {
        const uint32_t solo = solo_of(i);
        if (WHITE[i] != k || (ui.page != PG_ZOOM && ui.page != PG_MOTION))
            continue;
        ui.pick_keys |= 1u << k;
        if (solo && latching() && !sel()) {      /* with ARP: alone until it's pressed again */
            ui.solo_lock = (uint8_t)(ui.solo_lock == solo ? 0u : solo);
            ui.latch_used = 1;
        } else if (ui.solo_lock && solo)
            ui.solo_lock = (uint8_t)(ui.solo_lock == solo ? 0u : solo);     /* it follows where you go */
        if (ui.page == PG_ZOOM)
            zoom_key(i);
        else
            motion_key(i);
        if (ui.solo_lock && !solo_of(i))         /* (7 and 8 in the zoom: another cluster) */
            ui.solo_lock = 0;
        return;
    }
    for (i = 0; i < 8u; i++) {
        if (WHITE[i] == k) {                     /* a touchplate: a tap latches, a hold swells */
            if (down) {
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
                        ann_say(eng.edit[i].on ? "CLUSTER ON" : "CLUSTER OFF", 0, ANN_NOW);
                }
                ui.redraw = 1;
            }
            return;
        }
        if (WHITE[8u + i] == k) {
            if (down)
                scene_key(i);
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
    for (i = 0; i < 8u; i++)                     /* a picking key held past a tap: that one alone */
        if (solo_of(i) && !sel() && (ui.keys & ui.pick_keys) >> WHITE[i] & 1u && now - ui.down_at[WHITE[i]] > 220u)
            solo = solo_of(i);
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
    set.octave = (int8_t)clamp(set.octave + n, -2, 2);
    set_touched();
    put_sgn(t, set.octave);
    app_say("OCTAVE", t);
}

static void button(uint32_t b)
{
    const uint8_t from = ui.page;
    const uint32_t now = plat_ms();
    switch (b) {
    case B_HOME: ui.saving = 0; page_to(PG_CLUSTER); break;
    case B_EDIT: page_to(ui.page == PG_ZOOM ? PG_CLUSTER : PG_ZOOM); break;
    case B_PLAY: page_to(ui.page == PG_PERFORM ? PG_CLUSTER : PG_PERFORM); break;
    case B_FX: page_to(ui.page == PG_FX ? PG_FX2 : PG_FX); break;
    case B_LFO: page_to(ui.page == PG_MOTION ? PG_CLUSTER : PG_MOTION); break;
    case B_SEQ: page_to(ui.page == PG_CHORD ? PG_CLUSTER : PG_CHORD); break;
    case B_ENV: page_to(ui.page == PG_FADE ? PG_CLUSTER : PG_FADE); break;
    case B_REC: undo_go(!sel()); return;
    case B_GLO: page_to(ui.page == PG_SETUP ? PG_CLUSTER : PG_SETUP); break;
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
            ann_say("SAVE. PRESS A SCENE KEY. SAVE AGAIN CANCELS", 0, ANN_NOW);
        return;
    case B_OCTDN: octave_step(-1); return;
    case B_OCTUP: octave_step(1); return;
    case B_ARP: ui.latch_used = 0; return;       /* (what a tap does is decided when it's let go) */
    case B_SEL:                                  /* twice, quickly, or with ARP: it stays; once more: it goes */
        if (ui.sel_lock)
            ui.sel_lock = 0;
        else if (now - ui.sel_at < 350u || (ui.btn >> B_ARP & 1u)) {
            ui.sel_lock = 1;
            ui.latch_used = 1;
            app_say("SEL LOCKED", "SEL AGAIN: UNLOCK");
        }
        ui.sel_at = now;
        ui.redraw = 1;
        return;
    default: return;
    }
    ui.peek_b = (uint8_t)b;                      /* held from here on, it's only a look */
    ui.peek_from = from;
    ui.peek_at = now;
}

static void button_up(uint32_t b)
{
    if (b == B_SEL)
        ui.redraw = 1;
    else if (b == B_ARP && !ui.latch_used) {     /* a tap: every punch-in latches, or none and all let go */
        ui.latch ^= 1u;
        if (!ui.latch) {
            punches_off();
            ui.solo_lock = 0;
        }
        app_say(ui.latch ? "LATCH ON" : "LATCH OFF", ui.latch ? "EFFECT KEYS STAY" : "ALL EFFECTS LET GO");
    } else if (b == ui.peek_b && ui.peek_at) {
        if (plat_ms() - ui.peek_at > 400u && ui.page != ui.peek_from)
            page_to(ui.peek_from);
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
    e = plat_enc(EN_SELECT);
    if (e) {
        char t[4];
        if (ui.page == PG_ZOOM)
            ui.osc = (uint8_t)clamp(ui.osc + e, 0, DRONE_OSCS - 1);
        else
            ui.cl = (uint8_t)clamp(ui.cl + e, 0, DRONE_CLUSTERS - 1);
        if (ui.solo_lock)
            ui.solo_lock = (uint8_t)solo_of(ui.page == PG_ZOOM ? ui.osc : ui.cl);
        ui.chord_note = -128;
        ui.redraw = 1;
        put_n(t, (ui.page == PG_ZOOM ? ui.osc : ui.cl) + 1);
        if (ann_on())
            ann_say(ui.page == PG_ZOOM ? "OSC" : "CLUSTER", t, ANN_NOW);
    }
    e = plat_enc(EN_PRESET);
    if (e) {
        gesture(200u);
        cl()->table = (uint8_t)clamp(cl()->table + e, 0, SPREAD_TABLE_COUNT - 1);
        ui.dirty = 1;
        app_say("SPREAD TABLE", drone_spread_name(cl()->table));
    }
    e = plat_enc(EN_ALGO);
    if (e) {
        uint8_t *w = sel() ? &cl()->wave_b : &cl()->wave_a;
        gesture(201u);
        *w = (uint8_t)clamp(*w + e, 0, DRONE_WAVES - 1);
        ui.dirty = 1;
        app_say(sel() ? "WAVE B" : "WAVE A", drone_wave_name(*w));
    }
    for (k = 0; k < 4u; k++)
        knob_turn(k, plat_enc((int)(EN_K1 + k)));
}
void app_input_only(void) { input(); }

static void lights(void)
{
    static const uint8_t PB[NPAGES] = {B_HOME, B_EDIT, B_PLAY, B_FX, B_LFO, B_GLO, B_FX, B_SEQ, B_ENV};
    uint32_t i, k = 0, dk = 0, b = 1u << PB[ui.page];
    const uint32_t blink = plat_ms() >> 8 & 1u, db = 1u << B_HOME | 1u << B_EDIT | 1u << B_PLAY | 1u << B_FX | 1u << B_LFO
                   | 1u << B_GLO | 1u << B_SAVE | 1u << B_SEQ | 1u << B_ARP | 1u << B_SEL
                   | 1u << B_ENV | (hist_at ? 1u << B_REC : 0u);
    if (ui.saving && blink)
        b |= 1u << B_SAVE;
    if (sel())
        b |= 1u << B_SEL;
    if (latching() || ((ui.punch_on || ui.solo_lock) && blink))     /* lit: what you press stays; blinking: something does */
        b |= 1u << B_ARP;
    if (ui.page == PG_CHORD && !ui.saving) {     /* a piano: the chord's notes glow, its root lit */
        const uint32_t m = drone_chord_mask(set.chord);
        for (i = 0; ui.chord_note != -128 && i < NKEYS; i++) {
            const uint32_t above = (i + 24u - 7u - (uint32_t)(int32_t)ui.chord_note + 12u) % 12u;
            if (!above)
                k |= 1u << i;
            else if (m >> above & 1u)
                dk |= 1u << i;
        }
        plat_lights(b, k | (ui.keys & ui.pick_keys), db, dk, 2);
        return;
    }
    for (i = 0; i < 8u; i++) {
        const int on = ui.page == PG_ZOOM ? i == ui.osc : ui.page == PG_MOTION ? i == ui.cl : eng.edit[i].on || eng.touch[i];
        *(on ? &k : &dk) |= 1u << WHITE[i];
        *(i == ui.scene || i + 1u == ui.blended ? &k : &dk) |= 1u << WHITE[8u + i];
    }
    for (i = 0; i < DRONE_PUNCHES; i++)
        if (eng.punch[i])
            k |= 1u << BLACK[i];
    plat_lights(b, k, db, dk, 1);
}

/* ---- the screen: a title (0-29), the picture (30-149), the scope (150-181), the knobs (182-239) ---- */
static uint16_t shade(uint16_t c, uint32_t q)    /* c at q / 16 */
{
    uint32_t r = (c >> 11) * q >> 4, g = (c >> 5 & 63u) * q >> 4, b = (c & 31u) * q >> 4;
    return (uint16_t)(r << 11 | g << 5 | b);
}

static void draw_title(void)
{
    char t[24], *p;
    int32_t x;
    cv_begin(240, 30, C_BLACK);
    if (ui.msg_until) {
        x = cv_text(6, 1, &FONT_T, ui.msg[0], C_GRAY);
        (void)x;
        cv_text(6, 13, &FONT_B, ui.msg[1], C_WHITE);
    } else if (ui.hot) {
        cv_text(6, 1, &FONT_T, "PUNCH-IN", C_GRAY);
        cv_text(6, 13, &FONT_B, PUNCH[ui.hot - 1u], C_HI);
    } else {
        p = put(t, ui.saving ? "SAVE AS" : PAGE[ui.page]);
        if (ui.saving) {
        } else if (ui.page == PG_CLUSTER || ui.page == PG_ZOOM) {
            *p++ = ' ';
            p = put_n(p, ui.cl + 1);
            if (ui.page == PG_ZOOM) {
                *p++ = '.';
                put_n(p, ui.osc + 1);
            }
        }
        cv_text(6, 3, &FONT_M, t, ui.page <= PG_ZOOM && !ui.saving ? HUE[ui.cl] : C_HI);
        p = put(put(put_n(t, ui.scene + 1), " "), scenes[ui.scene].name);
        if (ui.dirty)
            put(p, "*");
        cv_text(234 - text_w(&FONT_T, t), 3, &FONT_T, t, C_GRAY);
        p = put(t, ui.blended ? "HALFWAY" : eng.shed ? "LIGHT " : two_cores && plat_cpu2_on() ? "2 CORES " : "1 CORE ");
        if (!ui.blended)
            put(put_n(p, (int32_t)plat_cpu_pct()), "%");
        cv_text(234 - text_w(&FONT_T, t), 16, &FONT_T, t, eng.shed ? C_HI : C_DIM);
    }
    cv_blit(0, 0);
}

/* the 48: each oscillator a mark at its pitch (left low, right high), as tall as it is loud; a row a cluster */
static void draw_field(uint32_t from, uint32_t rows)
{
    uint32_t n, i;
    cv_begin(240, rows * 15u, C_BLACK);
    for (n = from; n < from + rows; n++) {
        const int32_t y = (int32_t)(n - from) * 15, me = n == ui.cl;
        const float amp = eng.ctl.gate[n] + eng.ctl.swell[n] * 0.6f;
        char t[4];
        if (me)
            cv_rect(0, y, 240, 14, C_LINE);
        put_n(t, (int32_t)n + 1);
        cv_text(5, y + 1, &FONT_T, t, eng.edit[n].on ? HUE[n] : C_DIM);
        cv_rect(18, y + 7, 216, 1, shade(HUE[n], me ? 6 : 3));
        if ((n & 1u) && eng.edit[n].xfm)
            cv_text(226, y + 1, &FONT_T, "X", shade(HUE[n], 10));
        for (i = 0; i < DRONE_OSCS; i++) {
            const uint32_t s = n * DRONE_OSCS + i;
            const float lv = (eng.ctl.gl[s] + eng.ctl.gr[s]) * amp * 22.0f;
            const int32_t x = 18 + (int32_t)((eng.ctl.oct[s] + eng.ctl.bend_oct + 7.0f) * 18.0f);
            const int32_t h = 1 + clamp((int32_t)lv, 0, 6);
            const int zoom = ui.page == PG_ZOOM && me && i == ui.osc;
            cv_rect(clamp(x, 18, 230), y + 7 - h, zoom ? 4 : 3, 2 * h + 1, zoom ? C_WHITE : lv > 0.4f ? HUE[n] : shade(HUE[n], 7));
        }
    }
    cv_blit(0, 30 + from * 15u);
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
        const int me = i == ui.osc, alone = eng.solo == s + 1u, dim = eng.solo && !alone;
        const uint16_t hue = dim ? shade(HUE[ui.cl], 5) : me ? HUE[ui.cl] : shade(HUE[ui.cl], 11);
        const uint32_t wa = q->wave < DRONE_WAVES ? q->wave : c->wave_a, wb = q->wave < DRONE_WAVES ? q->wave : c->wave_b;
        const int16_t *a = mem.tab[wa][2], *b = mem.tab[wb][2];
        const float tab = kSpreadTables[c->table][i] * (float)c->spread * (1.0f / 127.0f) * (float)eng.master.tension * (1.0f / 64.0f);
        const int32_t ct = c->root_ct + (int32_t)(tab * 1200.0f + (tab < 0.0f ? -0.5f : 0.5f)) + q->offset_st * 100 + q->fine_ct;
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
        const int me = i == ui.cl, alone = eng.solo == DRONE_SOLO_CLUSTER + i, dim = eng.solo && !alone;
        const uint16_t hue = dim ? shade(HUE[i], 5) : me ? HUE[i] : shade(HUE[i], 11);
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
        cv_rect(q, 35 - (int32_t)(eng.ctl.lfo_v[i] * 10.5f), 4, 4, dim ? C_DIM : C_WHITE);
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
    const uint32_t m = drone_chord_mask(set.chord), n = inside() ? DRONE_OSCS : DRONE_CLUSTERS;
    const int32_t w = 240 / (int32_t)n, root = ui.chord_note;
    uint32_t i;
    int32_t x;
    char t[28], *p = t;
    cv_begin(240, 120, C_BLACK);
    if (root != -128) {
        p = put_name(t, root * 100);
        *p++ = ' ';
        put(p, drone_chord_name(set.chord));
        cv_text(6, 4, &FONT_L, t, C_HI);
    } else {
        cv_text(6, 6, &FONT_M, "PRESS A KEY", C_HI);
        cv_text(134, 14, &FONT_T, "FOR THE ROOT", C_GRAY);
    }
    for (i = 0; i < n; i++) {                    /* what's there now, wherever it came from */
        const cluster_t *c = inside() ? cl() : &eng.edit[i];
        const int32_t ct = inside() ? c->root_ct + c->osc[i].offset_st * 100 + c->osc[i].fine_ct
                         + (int32_t)(kSpreadTables[c->table][i] * (float)c->spread * (float)eng.master.tension * (1200.0f / (127.0f * 64.0f))) : c->root_ct;
        const uint16_t hue = HUE[inside() ? ui.cl : i];
        x = (int32_t)i * w;
        cv_rect(x + 1, 42, w - 2, 34, C_LINE);
        cv_rect(x + 1, 42, w - 2, 2, c->on ? hue : C_DIM);
        put_n(t, (int32_t)i + 1);
        cv_text(x + 4, 46, &FONT_T, t, C_GRAY);
        put_name(t, ct);
        cv_text(x + 4, 58, text_w(&FONT_B, t) > w - 6 ? &FONT_T : &FONT_B, t, c->on ? C_WHITE : C_GRAY);
    }
    for (i = 0, x = 3; i < NKEYS; i++) {         /* the FM-1's own keys, F3 .. G5 */
        const uint32_t note = (i + 5u) % 12u, above = (i + 24u - 7u - (uint32_t)root + 12u) % 12u;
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
        const int me = i == ui.cl;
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
        scene_name(t, i);
        cv_text(x + 5, y + 3, &FONT_T, t, i == ui.scene ? C_WHITE : C_GRAY);
    }
    cv_blit(0, 30);
}

static void draw_perform(uint32_t half)          /* the key map: what each key does */
{
    uint32_t i;
    char t[24];
    static const char *const SHORT[DRONE_PUNCHES] = {"XFM", "RING", "-1", "-2", "SWRM", "FILT", "FRZ", "SPIN", "SAG", "MUT", "STOP"};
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
    char t[64], *p;
    int32_t i, at = 0, y, last;
    cv_begin(240, 32, C_BLACK);
    if (ui.saving)
        cv_text(6, 1, &FONT_T, "PRESS A SCENE KEY TO KEEP IT    SAVE: CANCEL", C_GRAY);
    else if (ui.page == PG_FADE)
        cv_text(6, 1, &FONT_T, "FADES: ALL EIGHT    HOLD SEL: ONLY THIS ONE", C_GRAY);
    else if (ui.page == PG_ZOOM)
        cv_text(6, 1, &FONT_T, ui.solo_lock ? "SOLO STAYS: SAME KEY LETS GO    7 8 CLUSTER" : "KEYS 1-6 PICK, HOLD: SOLO    7 8 CLUSTER", C_GRAY);
    else if (ui.page == PG_MOTION)
        cv_text(6, 1, &FONT_T, "MORPH PAN LEVEL PITCH      HOLD A KEY: SOLO", C_GRAY);
    else if (ui.page == PG_CHORD)
        cv_text(6, 1, &FONT_T, !inside() ? "ONE NOTE OF THE CHORD TO EACH DRONE" : "SELECT: WHICH DRONE    SEL+KEY: THEN THE NEXT", C_GRAY);
    else if (ui.page == PG_CLUSTER) {
        const cluster_t *c = cl();
        p = put(t, drone_spread_name(c->table));
        p = put(p, "   ");
        put(put(put(p, drone_wave_name(c->wave_a)), " > "), drone_wave_name(c->wave_b));
        cv_text(6, 1, &FONT_T, t, C_GRAY);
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
    uint32_t k;
    cv_begin(240, 58, C_BLACK);
    for (k = 0; k < 4u; k++) {
        const int32_t x = 2 + (int32_t)k * 60;
        const int hot = ui.knob_hot == k + 1u;
        knob_t kn;
        const felucca_font_t *f = &FONT_B;
        knob_get(k, &kn);
        cv_rect(x, 0, 57, 56, C_LINE);
        cv_text(x + 4, 4, &FONT_T, kn.name, C_GRAY);
        if (text_w(f, kn.val) > 51)
            f = &FONT_T;
        cv_text(x + 4, f == &FONT_T ? 25 : 22, f, kn.val, hot ? C_WHITE : C_HI);
        if (kn.frac != 255u) {
            cv_rect(x + 4, 47, 49, 3, C_DIM);
            cv_rect(x + 4, 47, (int32_t)kn.frac * 49 / 127, 3, hot ? C_WHITE : C_AMB);
        }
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
    app_say("TAP A WHITE KEY", "8 DRONES, LEFT TO RIGHT");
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
    if (ui.set_at && now - ui.set_at > 1500u && !backup_held) {
        ui.set_at = 0;
        plat_store_save(OBJ_SETTINGS, &set, sizeof set);
    }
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
            draw_fades();
        } else if (ui.page == PG_PERFORM) {
            draw_perform(0);
            draw_perform(1);
        } else if (ui.page == PG_ZOOM) {
            draw_zoom();
        } else if (ui.page == PG_MOTION) {
            draw_motion();
        } else if (ui.page == PG_CHORD) {
            draw_chord();
        } else {
            draw_field(0, 4);
            draw_field(4, 4);
        }
        draw_scope();
    }
}

/* ----------------------------------------------------------------- backup --- */
int app_backup_playing(void) { return 0; }
void app_backup_flush(void) { if (ui.set_at) { ui.set_at = 0; plat_store_save(OBJ_SETTINGS, &set, sizeof set); } }
void app_backup_hold(int on) { backup_held = (uint8_t)(on != 0); }
void app_backup_restored(void)
{
    uint32_t f;
    storage_load();
    settings_apply();
    f = plat_lock();
    drone_scene_recall(&eng, &scenes[set.scene], secs(set.morph_i));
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
    else if (!strcmp(what, "undos")) *got = hist_at;
    else if (!strcmp(what, "echo")) *got = (int)(drone_echo_ms(eng.extra.echo) + 0.5f);
    else if (!strncmp(what, "fadein", 6)) *got = (int)drone_fade_at(eng.motion[(what[6] - '1') & 7].fade_in, 0);
    else if (!strncmp(what, "fadeout", 7)) *got = (int)drone_fade_at(eng.motion[(what[7] - '1') & 7].fade_out, 1);
    else if (!strncmp(what, "name", 4)) *got = scenes[(what[4] - '1') & 7].name[0];
    else if (!strcmp(what, "latch")) *got = ui.latch;
    else if (!strcmp(what, "latched")) *got = ui.punch_on;
    else if (!strcmp(what, "sel")) *got = sel();
    else if (!strcmp(what, "rate")) *got = mo()->rate;
    else if (!strcmp(what, "level")) *got = mo()->level;
    else if (!strncmp(what, "root", 4) && what[4]) *got = eng.edit[(what[4] - '1') & 7].root_ct;
    else if (!strncmp(what, "level", 5)) *got = eng.motion[(what[5] - '1') & 7].level;
    else if (!strncmp(what, "tone", 4)) *got = cl()->osc[(what[4] - '1') % 6].offset_st;
    else if (!strcmp(what, "chorus")) *got = eng.extra.chorus;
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
