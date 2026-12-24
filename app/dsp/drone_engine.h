/* SPDX-License-Identifier: MPL-2.0 */
/* Hivegrind FM1: the drone engine's data structures and API. Freestanding C99, no malloc, no libm.
 *
 * WHO RUNS WHERE (fm1-base's contract, not an operating system's threads)
 *
 *   main loop    CPU0, thread level     panel, screen, flash. Writes drone_t.edit / .other / .master.
 *   control      CPU0, TIMER5 (prio 4)  drone_control_tick() at 1 kHz: half the clusters each time, so every value
 *                                       moves at 500 Hz. All exp2 / tan / LFO / slew work. Publishes one
 *                                       drone_frame_t through drone_mailbox_t.
 *   render       CPU0, ALNK0 (prio 3)   drone_render(): takes the newest frame, hands CPU1 its job, renders its own
 *                                       share, waits, runs the master effects, fills the I2S half.
 *   worker       CPU1, polled           drone_job(): oscillators only. Reads the frame, owns its clusters' osc_t.
 *
 * TIMER5 preempts the render, so the control step can publish while a block is being rendered: that is the race the
 * mailbox closes. CPU1 never sees the mailbox. It gets a frame that CPU0 has already claimed, and which stays
 * claimed until CPU0 has waited for the job.
 *
 * ONE WRITER FOR EVERY WORD
 *   drone_t.edit, other, master     main loop, and control for MIDI. Aligned single stores; a scene (many words) goes
 *                                   in under plat_lock.
 *   drone_t.sm, drift, lfo          control only
 *   mailbox.latest / .slot[free]    control only
 *   mailbox.reading                 render only
 *   osc_t[], bus[]                  whichever core renders that cluster pair in this block, and only then
 *   fx                              render only
 */
#pragma once
#include <stdint.h>

/* ------------------------------------------------------------------- sizes --- */
#define DRONE_CLUSTERS 8u
#define DRONE_OSCS 6u                       /* oscillators in a cluster */
#define DRONE_NOSC (DRONE_CLUSTERS * DRONE_OSCS)                                    /* 48 */
#define DRONE_PAIRS (DRONE_CLUSTERS / 2u)   /* cross-FM runs 1>2, 3>4, 5>6, 7>8: a pair never leaves its core */
#define DRONE_SCENES 8u
#define DRONE_BLOCK 128u                    /* frames in a render block (2.9 ms); a power of two: ramps are shifts */
#define DRONE_BLOCK_LOG2 7
#define DRONE_SR 44117.647f                 /* the FM-1's real rate (24 MHz crystal, stock audio PLL) */
#define DRONE_CTL_HZ 500.0f                 /* how often each cluster's targets are recomputed */
#define DRONE_CPU1_PAIRS 2u                 /* pairs CPU1 renders. Half: the effects wait for both cores, so the slower one counts */

/* Wavetables: one cycle, 512 samples and a guard sample, int16, band-limited, one set per octave of pitch. */
#define DRONE_TAB_LOG2 9
#define DRONE_TAB (1u << DRONE_TAB_LOG2)
#define DRONE_MIPS 8u                       /* mip m holds harmonics 1 .. 255 >> m */
enum { WAVE_SINE, WAVE_TRI, WAVE_SAW, WAVE_SQUARE, WAVE_SUPER, WAVE_ORGAN, WAVE_VOCAL, DRONE_WAVES };
#define DRONE_TABS (1u + (DRONE_WAVES - 1u) * DRONE_MIPS)   /* a sine is the same at every pitch: once is enough */
#define WAVE_CLUSTER 0xFFu                  /* osc_param_t.wave: use the cluster's waves A and B */

/* ----------------------------------------------------- core-shared primitives --- */
/* DRONE_FENCE: a full barrier. pi32v2-llvm makes it `csync`, the instruction fm1-base's own CPU0/CPU1 mailbox uses.
 * Loads and stores of an aligned word are single accesses, so the hand-off needs no read-modify-write. That matters:
 * pi32v2-llvm lowers atomic RMW to __sync_* calls that mask interrupts and take the shared core lock. */
#define DRONE_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#if defined(__PI32V2__)
#define DRONE_RAM_CODE __attribute__((section(".app_ram"), noinline))   /* fm1-base's PLAT_RAM_CODE section */
#else
#define DRONE_RAM_CODE __attribute__((noinline))
#endif
#define DRONE_LOAD(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#define DRONE_STORE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELAXED)
#define DRONE_LINE 32u                      /* cache line, bytes */

/* ------------------------------------------------------------- spread tables --- */
typedef enum {
    SPREAD_SUPERSAW = 0,
    SPREAD_SUB_STACK,
    SPREAD_OVERTONES,
    SPREAD_JI_MAJ9,
    SPREAD_7LIMIT_MIN7,
    SPREAD_PYTHAGOREAN,
    SPREAD_UNDERTONES,
    SPREAD_GAMELAN,
    SPREAD_TABLE_COUNT
} spread_table_id_t;
extern const float kSpreadTables[SPREAD_TABLE_COUNT][DRONE_OSCS];   /* log2 octaves */

/* --------------------------------------------------- tier 2: one oscillator --- */
/* What the player sets (OSC ZOOM), and what a scene stores. */
typedef struct {
    int8_t offset_st;                       /* -24 .. +24 semitones, on top of the spread table */
    int8_t fine_ct;                         /* -50 .. +50 cents */
    uint8_t vol;                            /* 0 .. 127 */
    int8_t pan;                             /* -64 .. +63, on top of the cluster's width */
    uint8_t wave;                           /* WAVE_*, or WAVE_CLUSTER */
    uint8_t rsv;
} osc_param_t;

/* What the audio side keeps from block to block. Never written by the control step. */
typedef struct {
    uint32_t phase;                         /* Q8.24 (see below) */
    uint32_t inc;                           /* Q8.24 a sample, as last ramped to */
    int32_t gl, gr;                         /* gains, Q15.16, as last ramped to */
    uint8_t wave_a, wave_b, mip, rsv;       /* the tables it plays now; a change is crossfaded over one block */
} osc_t;

/* PHASE FORMAT. Q8.24: 8 integer bits, 24 fractional, 256.0 = one cycle, so a uint32_t wraps exactly once a cycle.
 * A 512-sample table needs 9 index bits, so the index is the phase times two: phase >> 23, with 23 bits of fraction,
 * of which the interpolator uses the top 15. Increment for f Hz: f / DRONE_SR * 2^32. */
#define DRONE_PHASE_IDX(p) ((p) >> (32 - DRONE_TAB_LOG2))
#define DRONE_PHASE_FRAC15(p) ((int32_t)(((p) >> (32 - DRONE_TAB_LOG2 - 15)) & 0x7FFFu))

/* ------------------------------------------------------ tier 1: one cluster --- */
typedef struct {
    int16_t root_ct;                        /* the root, cents from C4: -4800 .. +3600 */
    uint8_t table;                          /* spread_table_id_t */
    uint8_t spread;                         /* 0 unison .. 127 the whole table */
    uint8_t wave_a, wave_b;
    uint8_t morph;                          /* 0 A .. 127 B */
    uint8_t vol;
    uint8_t width;                          /* stereo width of the six */
    uint8_t xfm;                            /* cross-FM depth INTO this cluster (clusters 2, 4, 6, 8) */
    uint8_t on;                             /* latched: the drone holds */
    uint8_t ring;                           /* ring modulation BY the pair's other cluster (clusters 2, 4, 6, 8) */
    osc_param_t osc[DRONE_OSCS];
} cluster_t;                                /* 48 bytes */

#define DRONE_HEARD 4096u                    /* 93 ms: a power of two */
#define DRONE_ROOT_MIN (-4800)
#define DRONE_ROOT_MAX 3600
static inline int32_t clamp_ct(int32_t ct) { return ct < DRONE_ROOT_MIN ? DRONE_ROOT_MIN : ct > DRONE_ROOT_MAX ? DRONE_ROOT_MAX : ct; }

/* The master section's settings, every one 0 .. 127 */
typedef struct {
    uint8_t cutoff, reso, fold, vowel, space, tension, drift, motion;
} master_t;

/* The rest of the effects' settings. Apart from master_t because they live in bytes that 0.1's first scenes kept at zero:
 * zero must mean "as it was", so a scene saved then sounds the same now. */
typedef struct {
    uint8_t chorus;                         /* 0 off .. 127 */
    uint8_t grain;                          /* the freeze's grain: 0 = 200 ms .. 127 = 5 ms */
    uint8_t echo;                           /* the echo's time: 1 .. 127 = 20 .. 720 ms; 0 = 300 ms, as before 0.4 */
} extra_t;

/* The reverb, and the shimmer in it: its tail moved in pitch and fed back in, so it climbs (or sinks) at every pass */
enum { SHIM_OCTAVE, SHIM_FIFTH, SHIM_OCT_FIFTH, SHIM_TWO_OCT, SHIM_DOWN, SHIM_UP_DOWN, DRONE_SHIMS };
typedef struct {
    uint8_t mix;                            /* 0 off .. 127 */
    uint8_t decay;                          /* 1 .. 127 = 0.4 .. 30 s; 0 = never set: 4 s */
    uint8_t shimmer;                        /* 0 off .. 127 */
    uint8_t kind;                           /* SHIM_* */
    uint8_t tone;                           /* 1 dark .. 127 bright; 0 = never set: the middle */
    uint8_t rsv[3];
} room_t;

/* What moves by the clock and by itself, over the whole sound. The gaps: the latched drones hold, and at each step some
 * of them drop out (an arpeggio turned inside out). The sweep: one slow LFO into the filter, the fold and the vowel */
enum { GAP_UP, GAP_DOWN, GAP_UP_DOWN, GAP_RANDOM, GAP_ODD_EVEN, GAP_PUMP, GAP_SOLO, DRONE_GAPS };
typedef struct {
    uint8_t gap;                            /* how far they drop: 0 off .. 127 to nothing */
    uint8_t speed;                          /* 1 .. 127 = 12 .. 480 steps a minute, or with a MIDI clock 2 bars .. 1/16; 0 = never set */
    uint8_t swell;                          /* 0 back at once .. 127 back over the step */
    uint8_t len;                            /* how much of the step they're down, 1 .. 127; 0 = never set: half */
    uint8_t kind;                           /* GAP_* */
    uint8_t rate;                           /* the sweep: as motion_t.rate, 1 .. 127; 0 = never set */
    uint8_t to[4];                          /* cutoff, resonance, fold, vowel: 0 .. 127 */
    uint8_t shape;                          /* SHAPE_* */
    int8_t lane[4][8];                      /* the runner: eight steps each for cutoff, resonance, fold (-64 .. 63) and pitch (-14 .. 14 notes of the scale) */
    uint8_t smooth;                         /* from step to step: 0 at once .. 127 all the way */
    uint8_t steps;                          /* 1 .. 8 of them; 0 = never set: 8 */
    uint8_t every;                          /* each lasts 1 << every of the gaps' steps, 0 .. 5 */
    uint8_t chords;                         /* a bit for each drone with a chord inside */
} moves_t;
/* Strikes: a drone hit, by the clock, a key or the computer. At once up, then down by itself. It stands in for the drone's
 * steady level as far as `depth` says, and needs no fades: what was struck rings out after the drone is off */
typedef struct {
    uint8_t depth[8];                       /* a drone each: 0 off .. 127 nothing but the strikes */
    uint8_t decay[8];                       /* 1 .. 127 = 0.05 .. 12 s, to nothing; 0 = never set: 1.5 s */
    uint8_t steps[8];                       /* a bit for each of the eight steps it's struck on */
    uint8_t loop[8];                        /* low half: 1 .. 8 steps and round again, 0 = 8; high half: each lasts 1 << it of the gaps' steps, 0 .. 5 */
} strikes_t;
#define DRONE_RING_AT(v) ((v) ? (v) : 79u)
#define DRONE_LOOP_AT(v) (((v) & 15u) - 1u < 8u ? (v) & 15u : 8u)
/* A chord progression, a scene's: up to eight chords in turn. It plays over what the drones are set to and changes none of
 * it: each drone keeps its register and takes the chord there, whole or a note of it. The strikes lie
 * behind it, as the scene itself is full. 64 bytes, stored by the app; to 0.19 only the first 32 */
typedef struct {
    uint8_t steps;                          /* 0 off .. 8 */
    uint8_t every;                          /* each lasts so many of the gaps' steps: 1 + log2 (1 .. 7); 0 = never set: 4 */
    uint8_t glide;                          /* 0 at once .. 127 slowly */
    uint8_t voicing, each, just;            /* as the CHORD page has them; each: 1 = a note a drone */
    int8_t root[8];                         /* semitones from C4 */
    uint8_t chord[8];
    uint8_t rsv[10];
    strikes_t strike;
} prog_t;
#define DRONE_PROG_V1_SIZE 32u
#define DRONE_PROG_AT(v) ((v) ? (v) - 1u : 2u)
enum { LANE_CUTOFF, LANE_RESO, LANE_FOLD, LANE_PITCH, DRONE_LANES };
#define DRONE_LANE_NOTES 14
#define DRONE_STEPS_AT(v) ((v) ? (v) : 8u)
#define DRONE_MOVES 47u
#define DRONE_SPEED_AT(v) ((v) ? (v) : 64u)
#define DRONE_LEN_AT(v) ((v) ? (v) : 64u)
#define DRONE_SWEEP_AT(v) ((v) ? (v) : 34u)

/* How a cluster moves by itself: one slow LFO, and how far it reaches into four things. master_t.motion scales all
 * eight clusters' depths at once: 64 is as set. */
enum { SHAPE_SINE, SHAPE_TRI, SHAPE_RAMP, SHAPE_SQUARE, SHAPE_RANDOM, DRONE_SHAPES };
typedef struct {
    uint8_t rate;                           /* 0 .. 127: 0.01 .. 8 Hz */
    uint8_t shape;                          /* SHAPE_* */
    uint8_t morph, pan, level, pitch;       /* depths, 0 .. 127; pitch: up to 2 semitones, finer near 0 */
    uint8_t fade_in, fade_out;              /* how the drone comes and goes: 1 + an index for drone_fade_s; 0 = 0.7 / 1.3 s,
                                             * what every scene had before 0.4 */
} motion_t;

/* ----------------------------------------------------------------- a scene --- */
/* Plain bytes, no pointers, no floats: stored in flash as it is. Eight fit one fm1-base store object (3,840 B). */
#define DRONE_SCENE_VERSION 3u               /* 1: no motion[] (0.1 and 0.2); 2: no room (to 0.13); drone_scene_upgrade reads both */
#define DRONE_SCENE_V2_SIZE 472u
#define DRONE_SCENE_V1_SIZE 408u
typedef struct {
    uint8_t version;
    extra_t extra;
    char name[12];                          /* zero-padded */
    master_t master;
    cluster_t cluster[DRONE_CLUSTERS];
    motion_t motion[DRONE_CLUSTERS];
    room_t room;
} drone_scene_t;                            /* 480 bytes: full. moves_t lies in the oscillators' spare bytes (osc[].rsv), a byte in each of
                                             * the first 47: nought in every scene before 0.15, and nought is off */

/* ----------------------------------------- the hand-off: control to render --- */
/* One oscillator's targets: all the audio side needs, already converted. */
typedef struct {
    uint32_t inc;                           /* Q8.24 a sample */
    int16_t gl, gr;                         /* Q15 */
    uint8_t wave_a, wave_b, mip, rsv;
} osc_target_t;                             /* 12 bytes */

typedef struct {
    int16_t morph;                          /* Q15 */
    int16_t pm;                             /* Q15 cross-FM depth from the pair's other cluster */
    int16_t ring, rsv;                      /* Q15 ring modulation by it */
} cluster_target_t;

typedef struct {
    float g, k, a1, a2, a3;                 /* the low-pass, solved (Zavalishin's trapezoidal SVF) */
    float f1_a1, f1_a2, f1_a3, f1_k;        /* the vowel's two band-passes */
    float f2_a1, f2_a2, f2_a3, f2_k;
    float vowel_mix, fold, space, feedback, level;
    float ring_mix;
    uint32_t ring_inc;                      /* Q8.24 */
    uint32_t freeze;
    float chorus;                           /* 0 .. 1 */
    float echo;                             /* samples */
    float room, room_in, room_g[8];         /* the reverb: 0 .. 1; what goes in, and each line's gain a pass, for its decay */
    float room_damp, shim, shim_lp;         /* its tone; the shimmer's level, and what's taken off the top before it goes up */
    uint32_t shim_kind;
    uint32_t grain, scrub;                  /* the freeze: half a grain, and how far back it reads, in samples */
} master_target_t;

/* A whole control step. Written once, published, then never touched while it is latest or being read. */
typedef struct {
    _Alignas(DRONE_LINE) osc_target_t osc[DRONE_NOSC];
    cluster_target_t cluster[DRONE_CLUSTERS];
    master_target_t master;
    uint32_t seq;                           /* the control step's number */
} drone_frame_t;

/* A lock-free mailbox of three frames: one writer, one reader, the newest frame wins, nobody waits.
 *
 *   writer   picks the slot that is neither `latest` nor `reading`, fills it, fence, latest = slot, fence.
 *   reader   reading = latest, fence, and looks again: if `latest` moved meanwhile, the writer may not have seen the
 *            claim, so claim the new one. Going round again takes a whole new control step (2 ms) inside those few
 *            instructions, so once is the practical limit.
 *
 * Safe because the claim and the publish are each a store, a full fence, then a load of the other side's word: at
 * least one side sees the other. Works for a writer that preempts the reader (what fm1-base does) and equally for a
 * writer and a reader on different cores. tests/handoff_test.c runs it across two real threads. */
typedef struct {
    drone_frame_t slot[3];
    _Alignas(DRONE_LINE) uint32_t latest;    /* control's */
    uint32_t writing;                                        /* control's own: the slot being filled */
    _Alignas(DRONE_LINE) uint32_t reading;   /* the render's, on a line of its own */
} drone_mailbox_t;

static inline void drone_mailbox_init(drone_mailbox_t *m)
{
    m->latest = 0;
    m->reading = 0;
    m->writing = 1;
    DRONE_FENCE();
}

/* control: a free frame to fill. Stale contents: write every field. */
static inline drone_frame_t *drone_mailbox_begin(drone_mailbox_t *m)
{
    uint32_t latest = DRONE_LOAD(&m->latest), reading = DRONE_LOAD(&m->reading), s = 0;
    while (s == latest || s == reading)
        s++;                                /* two are taken at most, so this ends at 2 or before */
    m->writing = s;
    return &m->slot[s];
}

/* control: what begin gave is complete */
static inline void drone_mailbox_publish(drone_mailbox_t *m)
{
    DRONE_FENCE();                          /* the frame, before the word that offers it */
    DRONE_STORE(&m->latest, m->writing);
    DRONE_FENCE();                          /* the offer, before the next begin reads the claim */
}

/* render: the newest complete frame, its own until the next claim */
static inline const drone_frame_t *drone_mailbox_claim(drone_mailbox_t *m)
{
    uint32_t want = DRONE_LOAD(&m->latest), now;
    for (;;) {
        DRONE_STORE(&m->reading, want);
        DRONE_FENCE();                      /* the claim, before looking again */
        now = DRONE_LOAD(&m->latest);
        if (now == want)
            return &m->slot[want];
        want = now;
    }
}

/* ----------------------------------------------------------- the engine's memory --- */
#define DRONE_DELAY 32768u                  /* samples a side, a power of two: 740 ms */
#define DRONE_ECHO_ONE 8192.0f              /* 1.0 in the echo's memory (int16: +-4, its noise 89 dB down) */

#define DRONE_CHORUS 1024u                  /* samples a side, a power of two: 23 ms */

/* the reverb runs at half the rate: eight lines of 54 to 148 ms, four diffusers, and the shimmer's memory */
#define ROOM_LINES 8u
#define ROOM_DIFF 4u
#define ROOM_SHIFT 4096u                    /* a power of two */
#define ROOM_MEM (17076u + 1050u)

typedef struct {                            /* the big buffers: fm1-base's pool (PLAT_POOL) */
    int16_t tab[DRONE_TABS][DRONE_TAB + 1u];                /* by drone_tab */
    union {
        int16_t side[2][DRONE_DELAY];
        float work[DRONE_DELAY];            /* at boot only: the wavetables are made here */
    } echo;
    float cl[DRONE_CHORUS], cr[DRONE_CHORUS];
    int16_t room[ROOM_MEM];
} drone_mem_t;
static inline __attribute__((always_inline)) const int16_t *drone_tab(const drone_mem_t *m, uint32_t wave, uint32_t mip)
{
    return m->tab[wave - 1u < DRONE_WAVES - 1u ? 1u + (wave - 1u) * DRONE_MIPS + (mip & (DRONE_MIPS - 1u)) : WAVE_SINE];     /* (anything else: the sine) */
}

/* A share of the block: what one core renders into. A cache line apart, so the cores never share one. */
typedef struct {
    _Alignas(DRONE_LINE) int32_t l[DRONE_BLOCK];
    int32_t r[DRONE_BLOCK];                 /* the mix, Q20 */
    int32_t bus[DRONE_BLOCK];               /* a pair's modulator, then its phase offsets */
    int32_t ring[DRONE_BLOCK];              /* the ring modulator's gain, Q12 */
    int32_t tl[DRONE_BLOCK], tr[DRONE_BLOCK];   /* a cluster on its own, before the ring modulator */
} drone_share_t;

typedef struct {
    float lp1[2], lp2[2], fa1[2], fa2[2], fb1[2], fb2[2];
    float dc_x[2], dc_y[2], damp[2], env, gain, freeze;
    uint32_t wr, ring;
    float time;                             /* the echo's, samples, on its way to where it's set */
    uint32_t cho_w, cho_lfo;
    struct {                                /* the reverb's */
        float mix, in[2][2], hp[2], lp[ROOM_LINES], out[2], s1, s2, mod[4], ph[2];
        uint32_t at[ROOM_LINES], dat[ROOM_DIFF], w, lfo, kind, used;
    } room;
    uint32_t g_age, g_half, g_old, g_new;   /* the freeze: one grain fading out while the next fades in */
} drone_fx_t;

#define DRONE_SCOPE 256u                    /* 46 ms */

/* the punch-ins, by black key, left to right */
enum { PUNCH_XFM, PUNCH_RING, PUNCH_SUB1, PUNCH_SUB2, PUNCH_SWARM, PUNCH_FILTER, PUNCH_FREEZE, PUNCH_SPIN, PUNCH_SAG,
       PUNCH_MUTATE, PUNCH_PANIC, DRONE_PUNCHES };
enum { MIDI_TRANSPOSE, MIDI_POLY_LATCH, MIDI_GATED, MIDI_MODES };
enum { TOUCH_VOLUME, TOUCH_FOLD, TOUCH_XFM, TOUCH_DESTS };

typedef struct {                            /* the control step's own */
    float oct[DRONE_NOSC], gl[DRONE_NOSC], gr[DRONE_NOSC];
    float drift[DRONE_NOSC], drift_to[DRONE_NOSC];
    uint8_t mip[DRONE_NOSC];
    float morph[DRONE_CLUSTERS], pm[DRONE_CLUSTERS], ring[DRONE_CLUSTERS], gate[DRONE_CLUSTERS], swell[DRONE_CLUSTERS];
    uint32_t lfo[DRONE_CLUSTERS], spin;
    float lfo_v[DRONE_CLUSTERS], lfo_r[DRONE_CLUSTERS];     /* where each LFO is, -1 .. 1; its random place */
    uint32_t step;                          /* the gaps' clock: which step, and how far into it */
    float lead_at, lead_push, under;        /* SOLO: where the drone's pitch is against its root, octaves; the pressure; what's left of the others */
    uint32_t lead_was;                      /* the drone lead_at is for: it slides home when it's let go */
    uint32_t prog_at;                       /* the progression's step, 0 .. 7 */
    float prog_k;
    uint32_t run;                           /* the runner's step, 0 .. 7 */
    float run_v[3], run_k, run_at[DRONE_NOSC];      /* its lanes on their way; each oscillator's shift, octaves */
    float beat, dip, duck[DRONE_CLUSTERS], duck_in, duck_out;    /* how deep; each drone's, 0 .. 1; how fast it goes and comes */
    uint32_t down;                          /* a bit for each drone that's dropped now */
    float env[DRONE_CLUSTERS], dep[DRONE_CLUSTERS];             /* the strikes: where each is, 1 .. 0; how much of the drone they are */
    uint8_t hit_at[DRONE_CLUSTERS], hit_was[DRONE_CLUSTERS];    /* the step each is on; the asked-for hits it has answered */
    struct {                                /* what the progression's notes were worked out from, and what came out: again only when it changes */
        uint8_t prog[DRONE_PROG_V1_SIZE];
        uint32_t at;
        uint16_t scale;
        uint8_t chords, all;                /* all: a bit for each drone whose notes are old */
        int16_t own[DRONE_CLUSTERS], ct[DRONE_NOSC];
    } sung;
    uint32_t hit, hit_step;                 /* a bit for each to strike now; the gaps' step last seen */
    uint32_t ticks, clk_age;                /* a MIDI clock's, and control steps since the last */
    float clk_per;                          /* control steps between two of them */
    uint8_t clk_on;
    uint32_t sweep[4];                      /* the sweep's four phases */
    float sweep_v[4], sweep_r[4];
    float room[4];                          /* the reverb's mix, decay, shimmer and tone, on their way */
    uint32_t hush;                          /* after PANIC: control steps the reverb is let out quickly */
    float master[8], extra[2], punch[DRONE_PUNCHES], blend, bend_oct;
    uint32_t rng, half, seq;
    drone_frame_t *out;                     /* the frame being filled */
} drone_ctl_t;

typedef struct {
    /* ---- the player's settings (main loop; MIDI from the control step) ---- */
    cluster_t edit[DRONE_CLUSTERS];         /* what plays */
    master_t master;
    extra_t extra;
    room_t room;
    moves_t moves;
    motion_t motion[DRONE_CLUSTERS];
    cluster_t other[DRONE_CLUSTERS];        /* what `blend` leans towards (two scene keys held, CC 8) */
    master_t other_master;
    extra_t other_extra;
    room_t other_room;
    moves_t other_moves;
    motion_t other_motion[DRONE_CLUSTERS];
    uint8_t blend;                          /* 0 edit .. 127 other */
    uint8_t touch[DRONE_CLUSTERS];          /* touchplates: 0 up, 1 .. 127 how hard */
    uint8_t punch[DRONE_PUNCHES];           /* punch-ins: 0 off, 1 .. 127 */
    uint8_t touch_dest, midi_mode;
    int8_t octave, tune_ct;
    int8_t midi_st;                         /* MIDI transpose, semitones */
    uint8_t midi_held, midi_next, midi_swarm, midi_press;
    uint8_t solo;                           /* 0, or 1 + the one oscillator heard (OSC ZOOM) */
    uint8_t lead;                           /* SOLO: 0, or 1 + the drone the keys play as a melody, over the others */
    uint8_t lead_on, lead_press;            /* a key is down; how hard, 0 .. 127: towards wave B */
    uint8_t lead_duck;                      /* how far the others go down for it: 0 not .. 127 to nothing */
    prog_t prog;
    uint8_t hit[DRONE_CLUSTERS];            /* one more = strike it now (main loop) */
    uint8_t prog_hold;                      /* 1 + the step to stay on while it's edited; 0: they go round */
    uint8_t scale_chords;                   /* chords keep to the scale, too */
    uint16_t scale;                         /* the notes there are: a bit each, C .. B; 0xFFF all */
    int16_t lead_ct;                        /* its note, cents from C4; the drone's own root stays as it is */
    float lead_glide_k, lead_release_k;
    uint8_t shed;                           /* oscillators given up in each cluster, 0 .. 3 (overload) */
    float morph_k, release_k;               /* one-pole coefficients at DRONE_CTL_HZ */
    volatile uint32_t morph_steps;          /* control steps left of a scene morph; 0 = knobs answer at once */

    drone_ctl_t ctl;
    drone_mailbox_t mail;

    /* ---- the render's ---- */
    const drone_frame_t *frame;             /* claimed for this block */
    _Alignas(DRONE_LINE) osc_t osc[DRONE_NOSC];
    int32_t morph[DRONE_CLUSTERS], pm[DRONE_CLUSTERS], ring[DRONE_CLUSTERS];                  /* Q15.16, as last ramped to */
    drone_share_t share[2];                 /* [0] CPU0's, [1] CPU1's */
    drone_fx_t fx;
    int16_t *shift;                         /* ROOM_SHIFT: the reverb's tail, for the shimmer to read back */
    int16_t heard[DRONE_HEARD];             /* what came out last, both sides, every sample, going round: for the spectrum. Kept while listen is set */
    uint32_t heard_at, listen;
    int8_t scope[DRONE_SCOPE];              /* the left side, one sample in 8, going round: for the screen */
    uint32_t scope_at;
    drone_mem_t *mem;
} drone_t;

/* ------------------------------------------------------------------- API --- */
void drone_init(drone_t *d, drone_mem_t *mem);              /* boot: builds the wavetables (about 1 M steps) */

/* control, 1 kHz */
void drone_control_tick(drone_t *d);
void drone_midi(drone_t *d, uint32_t status, uint32_t d1, uint32_t d2);     /* the control step's context too */

/* render: begin, then the shares (on one core or two), then finish */
void drone_block_begin(drone_t *d);
void drone_render_pairs(drone_t *d, uint32_t first, uint32_t last, drone_share_t *out);   /* RAM code; either core */
void drone_block_finish(drone_t *d, int32_t *lr, float gain);               /* n = DRONE_BLOCK stereo frames, Q23 */

/* main loop */
int drone_scene_upgrade(const void *old, uint32_t size, drone_scene_t *s);      /* a 408-byte scene from 0.1 or 0.2: 1 = it was good */
void drone_scene_factory(uint32_t i, drone_scene_t *s);
int drone_scene_valid(const drone_scene_t *s);
void drone_scene_capture(const drone_t *d, drone_scene_t *s);   /* the name is kept */
void drone_scene_recall(drone_t *d, const drone_scene_t *s, float seconds);   /* under plat_lock */
void drone_scene_blend(drone_t *d, const drone_scene_t *b);                   /* 50/50 with b; under plat_lock */
void drone_set_release(drone_t *d, float seconds);
#define DRONE_FADES 12u
float drone_fade_s(uint32_t v, int out);        /* a fade_in / fade_out as seconds */
uint32_t drone_fade_at(uint32_t v, int out);    /* and as its place in the list, 0 .. DRONE_FADES - 1 */
float drone_echo_ms(uint32_t v);
#define DRONE_DECAY_AT(v) ((v) ? (v) : 68u)     /* likewise the reverb's */
#define DRONE_TONE_AT(v) ((v) ? (v) : 64u)
float drone_decay_s(uint32_t v);
const char *drone_shim_name(uint32_t kind);
int32_t drone_prog_ct(const drone_t *d, uint32_t n, uint32_t i, int32_t ct);      /* where the progression has oscillator i of drone n, that would be at ct (cents from C4) */
int drone_prog_valid(const prog_t *p);
int32_t drone_snap(const drone_t *d, int32_t st);       /* the scale's nearest note to st, semitones from C4 (between two: the lower) */
int32_t drone_walk(const drone_t *d, int32_t st, int32_t n);     /* n notes of the scale up from it, or down */
void drone_snap_all(drone_t *d);        /* every root to the scale, and every oscillator that has a note of its own */
uint32_t drone_chord_mask_at(const drone_t *d, int32_t note, uint32_t chord);     /* as drone_chord_mask, as the scale leaves it there */
const char *drone_chord_name_at(const drone_t *d, int32_t note, uint32_t chord);
void drone_set_lead(drone_t *d, float glide, float release);     /* seconds */
float drone_ring_s(uint32_t v);         /* a strike's decay as seconds */
float drone_struck(const drone_t *d, uint32_t n);       /* a drone's own level, the latch's and the strike's, before the gaps: 0 .. 1 */
float drone_level(const drone_t *d, uint32_t n);        /* how much of a drone sounds now, 0 .. 1, without a held key's swell */
void drone_clock(drone_t *d, uint32_t st);      /* MIDI 0xF8 clock, 0xFA start, 0xFB continue, 0xFC stop: from the control step's interrupt */
uint32_t drone_gap_down(uint32_t kind, uint32_t step, uint32_t n);      /* of n drones, a bit for each that's down in a step */
float drone_gap_level(const drone_t *d, uint32_t n);     /* what the gaps leave of a drone now, 0 .. 1 */
float drone_steps_min(uint32_t speed);
const char *drone_gap_name(uint32_t kind);
const char *drone_div_name(uint32_t speed);     /* the step, by a MIDI clock */
#define DRONE_ECHO_AT(v) ((v) ? (v) : 96u)      /* where the knob is when nothing was ever set */
void drone_glide(drone_t *d, float seconds);    /* what changes next is slewed over this long, as a scene is */
float drone_rate_hz(uint32_t rate);

/* Chords. note: semitones from C4. The whole: cluster 1 .. 8 each take a note of the chord (their roots; what they
 * sound like stays). Inside: one cluster's six oscillators take them (its spread goes to 0). just: pure intervals
 * above the root, else equal temperament. Under plat_lock. */
enum { VOICE_CLOSE, VOICE_OPEN, VOICE_DRONE, DRONE_VOICINGS };
#define DRONE_CHORDS 14u
const char *drone_chord_name(uint32_t chord);
uint32_t drone_chord_mask(uint32_t chord);      /* bit n: the interval n (0 .. 11) is in it */
void drone_chord_all(drone_t *d, int32_t note, uint32_t chord, uint32_t voicing, int just);
void drone_chord_inside(drone_t *d, uint32_t cluster, int32_t note, uint32_t chord, uint32_t voicing, int just);
int drone_chord_out(drone_t *d, uint32_t cluster, uint32_t spread);     /* a chord inside it goes; its table is back, at spread. 0: there was none */
void drone_mutate(drone_t *d);              /* one random oscillator to a consonant interval */
const char *drone_wave_name(uint32_t w);
const char *drone_spread_name(uint32_t t);

/* ------------------------------------------------------------ layout checks --- */
_Static_assert(sizeof(osc_param_t) == 6, "osc_param_t");
_Static_assert(sizeof(cluster_t) == 48, "cluster_t: stored in flash");
_Static_assert(sizeof(prog_t) == 64, "prog_t: stored in flash");
_Static_assert(sizeof(moves_t) == DRONE_MOVES, "moves_t: spread over spare bytes in a scene");
_Static_assert(sizeof(drone_scene_t) == 480, "drone_scene_t: stored in flash");
_Static_assert(sizeof(drone_scene_t) * DRONE_SCENES <= 3840, "the scenes: one fm1-base store object");
_Static_assert(sizeof(osc_target_t) == 12, "osc_target_t");
_Static_assert(sizeof(drone_frame_t) % DRONE_LINE == 0, "drone_frame_t: whole cache lines");
_Static_assert((1u << DRONE_BLOCK_LOG2) == DRONE_BLOCK, "DRONE_BLOCK_LOG2");
_Static_assert(DRONE_CPU1_PAIRS < DRONE_PAIRS, "CPU0 keeps a pair");
