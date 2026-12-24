/* SPDX-License-Identifier: MPL-2.0 */
/* Hivegrind FM1: the control step, the oscillator kernel and the master effects. See drone_engine.h for who runs where. */
#include "drone_engine.h"
#include "fastmath.h"

const float kSpreadTables[SPREAD_TABLE_COUNT][DRONE_OSCS] = {
    {0.00000f, -0.01625f, 0.01658f, -0.03942f, 0.04008f, 0.09167f},     /* asymmetric super-saw */
    {-1.00000f, -2.00000f, 0.00000f, 0.00500f, 0.58496f, 1.00000f},     /* sub and octave organ stack */
    {0.00000f, 1.00000f, 1.58496f, 2.00000f, 2.32193f, 2.58496f},       /* harmonics 1 .. 6 */
    {0.00000f, -1.00000f, 0.32193f, 0.58496f, 0.90689f, 1.16993f},      /* 5-limit maj9 */
    {0.00000f, -0.41504f, 0.26303f, 0.58496f, 0.80735f, 1.00000f},      /* 7-limit min7 */
    {0.00000f, -0.58496f, 0.58496f, 0.16993f, 0.75489f, 0.33985f},      /* Pythagorean fifths */
    {0.00000f, -1.00000f, -1.58496f, -2.00000f, -1.32193f, -0.80735f},  /* undertones */
    {0.00000f, 0.50000f, 0.79248f, 1.16096f, 1.44270f, 1.65150f},       /* gamelan */
};
const char *drone_spread_name(uint32_t t)
{
    static const char *const N[SPREAD_TABLE_COUNT] = {"SUPERSAW", "SUB STACK", "OVERTONES", "JUST MAJ9", "7-LIMIT MIN7",
                                                      "PYTHAGOREAN", "UNDERTONES", "GAMELAN"};
    return N[t % SPREAD_TABLE_COUNT];
}
const char *drone_wave_name(uint32_t w)
{
    static const char *const N[DRONE_WAVES] = {"SINE", "TRIANGLE", "SAW", "SQUARE", "SUPER", "ORGAN", "VOCAL"};
    return w < DRONE_WAVES ? N[w] : "CLUSTER";
}

#define U7 (1.0f / 127.0f)
#define INC_C4 25469927.0f              /* 261.6256 Hz / DRONE_SR * 2^32 */

/* ------------------------------------------------------------- wavetables --- */
/* harmonic h of wave w: its level, and its phase in table steps */
static float partial(uint32_t w, uint32_t h, uint32_t *ph)
{
    float f = (float)h, a = 0.0f, x;
    *ph = 0;
    switch (w) {
    case WAVE_SINE: return h == 1u ? 1.0f : 0.0f;
    case WAVE_TRI: *ph = h & 2u ? DRONE_TAB / 2u : 0u; return h & 1u ? 1.0f / (f * f) : 0.0f;
    case WAVE_SAW: return 1.0f / f;
    case WAVE_SQUARE: return h & 1u ? 1.0f / f : 0.0f;
    case WAVE_SUPER: *ph = (h * h * 97u + h * 31u) & (DRONE_TAB - 1u); return (1.0f + 0.5f * (float)(h % 3u)) / f;
    case WAVE_ORGAN:
        return h == 1u ? 1.0f : h == 2u ? 0.8f : h == 3u ? 0.6f : h == 4u ? 0.45f : h == 6u ? 0.3f : h == 8u ? 0.35f
             : h == 10u ? 0.12f : h == 12u ? 0.12f : h == 16u ? 0.15f : 0.0f;
    default:                                /* VOCAL: a glottal slope with formants at harmonics 5, 9 and 20 */
        x = (f - 5.0f) * 0.55f;
        a = 1.0f / (1.0f + x * x);
        x = (f - 9.0f) * 0.5f;
        a += 0.7f / (1.0f + x * x);
        x = (f - 20.0f) * 0.3f;
        a += 0.35f / (1.0f + x * x);
        return (0.25f + a) / fm_sqrtf(f);
    }
}

static void build_tables(drone_mem_t *m)
{
    float *snap = m->echo.work, *sine = snap + DRONE_MIPS * DRONE_TAB, *acc = sine + DRONE_TAB;
    uint32_t w, h, i, k, ph;
    for (i = 0; i < DRONE_TAB; i++)
        sine[i] = fm_sin_turns((float)i / (float)DRONE_TAB);
    for (w = 0; w < DRONE_WAVES; w++) {
        float peak = 1e-6f, pow = 0.0f, scale;
        for (i = 0; i < DRONE_TAB; i++)
            acc[i] = 0.0f;
        for (h = 1, k = DRONE_MIPS; h <= 255u; h++) {
            float a = partial(w, h, &ph);
            if (a != 0.0f)
                for (i = 0; i < DRONE_TAB; i++)
                    acc[i] += a * sine[(h * i + ph) & (DRONE_TAB - 1u)];
            if (((h + 1u) & h) == 0u) {     /* 1, 3, 7 .. 255: a mip is complete, the smallest first */
                float *o = snap + (--k) * DRONE_TAB;
                for (i = 0; i < DRONE_TAB; i++) {
                    o[i] = acc[i];
                    peak = fm_maxf(peak, fm_fabsf(acc[i]));
                }
            }
        }
        for (i = 0; i < DRONE_TAB; i++)
            pow += snap[i] * snap[i];
        scale = fm_minf(0.40f / fm_sqrtf(pow / (float)DRONE_TAB), 0.98f / peak) * 32767.0f;     /* equal loudness */
        for (k = 0; k < DRONE_MIPS; k++) {
            int16_t *t = (int16_t *)drone_tab(m, w, k);
            for (i = 0; i < DRONE_TAB; i++)
                t[i] = (int16_t)(snap[k * DRONE_TAB + i] * scale);
            t[DRONE_TAB] = t[0];
        }
    }
    for (i = 0; i < DRONE_DELAY; i++)
        m->echo.side[0][i] = m->echo.side[1][i] = 0;
    for (i = 0; i < DRONE_CHORUS; i++)
        m->cl[i] = m->cr[i] = 0.0f;
    for (i = 0; i < ROOM_MEM; i++)
        m->room[i] = 0;
}

/* ------------------------------------------------------------ control step --- */
static float rnd(drone_ctl_t *c)            /* -1 .. 1 */
{
    c->rng ^= c->rng << 13;
    c->rng ^= c->rng >> 17;
    c->rng ^= c->rng << 5;
    return (float)(int32_t)c->rng * (1.0f / 2147483648.0f);
}
float drone_rate_hz(uint32_t rate) { return 0.01f * fm_exp2f((float)rate * (9.6439f / 127.0f)); }
float drone_decay_s(uint32_t v) { return 0.4f * fm_exp2f((float)(DRONE_DECAY_AT(v) - 1u) * (6.2288f / 126.0f)); }
const char *drone_shim_name(uint32_t kind)
{
    static const char *const N[DRONE_SHIMS] = {"OCTAVE", "FIFTH", "OCT+5TH", "2 OCTAVES", "DOWN", "UP+DOWN"};
    return N[kind % DRONE_SHIMS];
}
float drone_echo_ms(uint32_t v) { return 20.0f * fm_exp2f((float)(DRONE_ECHO_AT(v) - 1u) * (5.16993f / 126.0f)); }
/* seconds to 98 % of the way */
static const float FADE_S[DRONE_FADES] = {0.05f, 0.1f, 0.2f, 0.4f, 0.7f, 1.3f, 2.5f, 5.0f, 10.0f, 20.0f, 40.0f, 60.0f};
uint32_t drone_fade_at(uint32_t v, int out) { return v && v <= DRONE_FADES ? v - 1u : out ? 5u : 4u; }
float drone_fade_s(uint32_t v, int out) { return FADE_S[drone_fade_at(v, out)]; }
/* a setting on the way from one scene's to another's: x is how far, 0 .. 1 */
static inline __attribute__((always_inline)) float between(int32_t a, int32_t b, float x) { return (float)a + ((float)b - (float)a) * x; }
static float tau_k(float seconds) { return 1.0f - fm_expf(-1.0f / (fm_maxf(seconds, 0.001f) * DRONE_CTL_HZ)); }
void drone_set_release(drone_t *d, float seconds) { d->release_k = tau_k(seconds * 0.33f); }

void drone_set_lead(drone_t *d, float glide, float release)
{
    d->lead_glide_k = glide < 0.004f ? 1.0f : tau_k(glide * 0.33f);
    d->lead_release_k = tau_k(release * 0.33f);
}

/* where each of the six sits across the stereo width, and how each scatters in a swarm */
static const float PLACE[DRONE_OSCS] = {0.0f, -0.6f, 0.6f, -1.0f, 1.0f, 0.25f};
static const float SCATTER[DRONE_OSCS] = {0.05f, -0.31f, 0.27f, -0.62f, 0.55f, 0.83f};

/* one oscillator's pitch (octaves from C4), level and place, as its cluster's settings have them: no movement yet */
static void osc_aim(const cluster_t *c, uint32_t i, float spread, float *oct, float *vol, float *pan)
{
    const osc_param_t *o = &c->osc[i];
    *oct = (float)c->root_ct * (1.0f / 1200.0f) + kSpreadTables[c->table % SPREAD_TABLE_COUNT][i] * (float)c->spread * U7 * spread
         + (float)o->offset_st * (1.0f / 12.0f) + (float)o->fine_ct * (1.0f / 1200.0f);
    *vol = (float)c->vol * (float)o->vol * (U7 * U7 * 0.40f);
    *pan = (float)o->pan * (1.0f / 64.0f) + PLACE[i] * (float)c->width * U7;
}

/* Dividing by a constant is a 64-bit multiply, and beside a 16-bit load that can flip a bit of a register on the FM-1, and
 * crash it (felucca-bsp docs/CPU.md). So these are functions of their own, never inlined; build.sh stops on any other */
static __attribute__((noinline)) uint32_t div12(uint32_t v) { return v / 12u; }
static __attribute__((noinline)) int32_t div100(int32_t v) { return v / 100; }
static uint32_t kind_of(uint32_t c) { return c < DRONE_CHORDS ? c : 0u; }        /* a chord, and its voicing, that there is */
static uint32_t way_of(uint32_t v) { return v < DRONE_VOICINGS ? v : 0u; }
static uint32_t mod12(uint32_t v) { return v - div12(v) * 12u; }

/* the scale. A note's place in it: C4 is 0, and C is bit 0 */
static int in_scale(const drone_t *d, int32_t st) { return d->scale >> mod12((uint32_t)(st + 1200)) & 1u; }
int32_t drone_snap(const drone_t *d, int32_t st)
{
    int32_t i;
    for (i = 0; i < 7; i++) {
        if (in_scale(d, st - i))
            return st - i;
        if (in_scale(d, st + i))
            return st + i;
    }
    return st;
}
int32_t drone_walk(const drone_t *d, int32_t st, int32_t n)
{
    const int32_t way = n < 0 ? -1 : 1;
    if (!n || !(d->scale & 0xFFFu))
        return st;
    st = drone_snap(d, st);
    for (n *= way; n > 0; n--)
        do
            st += way;
        while (!in_scale(d, st));
    return st;
}
static int32_t semis(int32_t ct) { return div100(ct + 12050) - 120; }      /* the nearest, below nought too */

/* a slow wave, -1 .. 1; r is where the random one stands */
static float wave_at(uint32_t shape, float t, float r)
{
    switch (shape) {
    case SHAPE_TRI: return t < 0.25f ? 4.0f * t : t < 0.75f ? 2.0f - 4.0f * t : 4.0f * t - 4.0f;
    case SHAPE_RAMP: return 2.0f * t - 1.0f;
    case SHAPE_SQUARE: return t < 0.5f ? 1.0f : -1.0f;
    case SHAPE_RANDOM: return r;
    default: return fm_sin_turns(t);
    }
}

const char *drone_gap_name(uint32_t kind)
{
    static const char *const N[DRONE_GAPS] = {"UP", "DOWN", "UP-DOWN", "RANDOM", "ODD-EVEN", "PUMP", "SOLO"};
    return N[kind % DRONE_GAPS];
}
static const uint8_t DIV[8] = {192, 96, 48, 24, 16, 12, 8, 6};     /* a MIDI clock ticks 24 times a quarter note */
const char *drone_div_name(uint32_t speed)
{
    static const char *const N[8] = {"2 BARS", "1 BAR", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16"};
    return N[DRONE_SPEED_AT(speed) >> 4 & 7u];
}
float drone_steps_min(uint32_t speed) { return 12.0f * fm_exp2f((float)(DRONE_SPEED_AT(speed) - 1u) * (5.32193f / 126.0f)); }

uint32_t drone_gap_down(uint32_t kind, uint32_t step, uint32_t n)
{
    const uint32_t all = (1u << n) - 1u;
    uint32_t a, b;
    if (!n)
        return 0;
    switch (kind) {
    case GAP_DOWN: return 1u << (n - 1u - step % n);
    case GAP_UP_DOWN: a = n > 1u ? step % (2u * n - 2u) : 0u; return 1u << (a < n ? a : 2u * n - 2u - a);
    case GAP_RANDOM:
        a = ((step * 2654435761u) >> 15) % n, b = (((step - 1u) * 2654435761u) >> 15) % n;
        return 1u << (a == b ? (a + 1u) % n : a);           /* (mostly not the same one twice) */
    case GAP_ODD_EVEN: return all & (step & 1u ? 0xAAAAAAAAu : 0x55555555u);
    case GAP_PUMP: return all;
    case GAP_SOLO: return all & ~(1u << step % n);
    default: return 1u << step % n;
    }
}

float drone_gap_level(const drone_t *d, uint32_t n) { return d->lead == n + 1u ? 1.0f : 1.0f - d->ctl.dip * d->ctl.duck[n]; }
float drone_ring_s(uint32_t v) { return 0.05f * fm_exp2f((float)(DRONE_RING_AT(v) - 1u) * (7.907f / 126.0f)); }
float drone_struck(const drone_t *d, uint32_t n) { return d->ctl.gate[n] + (d->ctl.env[n] - d->ctl.gate[n]) * d->ctl.dep[n]; }
float drone_level(const drone_t *d, uint32_t n) { return drone_struck(d, n) * drone_gap_level(d, n) * (d->lead == n + 1u ? 1.0f : d->ctl.under); }

void drone_clock(drone_t *d, uint32_t st)
{
    drone_ctl_t *c = &d->ctl;
    if (st == 0xFAu)
        c->ticks = 0xFFFFFFFFu;                             /* the next tick is the first */
    if (st != 0xF8u)
        return;
    c->ticks++;
    if (c->clk_age < 250u && c->clk_on)
        c->clk_per += ((float)c->clk_age - c->clk_per) * (fm_fabsf((float)c->clk_age - c->clk_per) > 4.0f ? 1.0f : 0.1f);
    else if (c->clk_age < 250u)
        c->clk_per = fm_maxf((float)c->clk_age, 1.0f), c->clk_on = 1;
    c->clk_age = 0;
}

/* the gaps' step: by the MIDI clock while there is one, else at their own speed */
static void control_gaps(drone_t *d)
{
    drone_ctl_t *c = &d->ctl;
    const moves_t *a = &d->moves, *b = &d->other_moves, *m = c->blend > 0.5f ? b : a;
    const float deep = between(a->gap, b->gap, c->blend) * U7;
    uint32_t i, k, n = 0, on = 0, down;
    float len, tau;
    c->dip += (deep - c->dip) * 0.05f;
    c->under += ((d->lead ? 1.0f - (float)d->lead_duck * U7 : 1.0f) - c->under) * 0.01f;
    if (c->dip < 0.002f && !a->gap)
        c->dip = 0.0f;
    if (c->clk_age < 100000u)
        c->clk_age++;
    if (c->clk_age > 250u)                                  /* half a second without a tick: it has stopped */
        c->clk_on = 0;
    if (c->clk_on) {
        const uint32_t div = DIV[DRONE_SPEED_AT(m->speed) >> 4 & 7u], t = c->ticks == 0xFFFFFFFFu ? 0u : c->ticks;
        c->step = t / div;
        c->beat = ((float)(t % div) + fm_minf((float)c->clk_age / fm_maxf(c->clk_per, 1.0f), 0.99f)) / (float)div;
        len = (float)div * c->clk_per * (1.0f / DRONE_CTL_HZ);
    } else {
        len = 60.0f / drone_steps_min(m->speed);
        c->beat += 1.0f / (DRONE_CTL_HZ * len);
        if (c->beat >= 1.0f)
            c->beat -= 1.0f, c->step++;
    }
    for (i = 0; i < DRONE_CLUSTERS; i++)
        if (d->edit[i].on && d->lead != i + 1u)             /* (the lead has no gaps) */
            on |= 1u << i, n++;
    down = c->beat < (float)DRONE_LEN_AT(m->len) * (1.0f / 128.0f) ? drone_gap_down(m->kind, c->step, n) : 0u;
    for (i = k = 0, c->down = 0; i < DRONE_CLUSTERS; i++)   /* the pattern goes over the drones that are on, whichever they are */
        if (on >> i & 1u)
            c->down |= (down >> k++ & 1u) << i;
    if (d->prog.steps) {                                    /* the progression, by the same clock, at its own pace */
        const float g = (float)d->prog.glide * U7;
        c->prog_at = d->prog_hold ? d->prog_hold - 1u : (c->step >> DRONE_PROG_AT(d->prog.every)) % d->prog.steps;
        c->prog_k = 0.002f / (0.008f + g * g * 1.2f);
    }
    if (c->step != c->hit_step) {                           /* the strikes: each drone by its own loop of the same clock */
        const strikes_t *s = &d->prog.strike;
        for (i = 0; i < DRONE_CLUSTERS; i++) {
            const uint32_t e = s->loop[i] >> 4, at = c->step >> e;
            c->hit_at[i] = (uint8_t)(at % DRONE_LOOP_AT(s->loop[i]));
            if (at != c->hit_step >> e && s->steps[i] >> c->hit_at[i] & 1u && d->edit[i].on && d->lead != i + 1u)
                c->hit |= 1u << i;                          /* (the lead is struck by its keys) */
        }
        c->hit_step = c->step;
    }
    {   /* the runner, by the same clock */
        const uint32_t e = m->every < 6u ? m->every : 5u, steps = DRONE_STEPS_AT(m->steps) & 15u;
        c->run = (c->step >> e) % (steps ? steps : 8u) & 7u;
        tau = (float)m->smooth * U7;
        tau = 0.004f + tau * tau * 0.4f * len * (float)(1u << e);
        c->run_k = 0.002f / (0.002f + tau);
        for (i = 0; i < 3u; i++)
            c->run_v[i] += ((float)m->lane[i][c->run] * (1.0f / 64.0f) - c->run_v[i]) * c->run_k;
    }
    tau = (float)m->swell * U7;
    c->duck_in = 0.002f / (0.006f + 0.03f * tau);           /* down in 4 ms or more: no click */
    tau = 0.004f + tau * tau * 0.45f * len;
    c->duck_out = 0.002f / (0.002f + tau);
}

/* The progression's notes for a drone, worked out when the chord, the scale or the drone's own root has changed: it is
 * whole chords fitted to a scale, too much for every step. (a note each: how far to move; else the notes themselves) */
static void sung(drone_t *d, uint32_t n)
{
    __typeof__(d->ctl.sung) *s = &d->ctl.sung;
    uint32_t i;
    if (s->at != d->ctl.prog_at || s->scale != d->scale || s->chords != d->scale_chords || __builtin_memcmp(s->prog, &d->prog, sizeof s->prog)) {
        __builtin_memcpy(s->prog, &d->prog, sizeof s->prog);          /* (first what it's from: a change meanwhile is seen next time) */
        s->at = d->ctl.prog_at;
        s->scale = d->scale;
        s->chords = d->scale_chords;
        s->all = 0xFF;
    }
    if (!(s->all >> n & 1u) && s->own[n] == d->edit[n].root_ct)
        return;
    s->all &= (uint8_t)~(1u << n);
    s->own[n] = d->edit[n].root_ct;
    for (i = 0; i < DRONE_OSCS; i++)
        s->ct[n * DRONE_OSCS + i] = (int16_t)drone_prog_ct(d, n, i, 0);
}

/* nothing of a drone is heard: not itself, not its strike's end or a finger, and not through the next one's cross-FM or ring */
static int resting(const drone_t *d, uint32_t n)
{
    const drone_ctl_t *c = &d->ctl;
    if (c->gate[n] > 0.0f || c->env[n] > 0.0f || c->swell[n] > 0.0f)
        return 0;
    return (n & 1u) || !(c->gate[n + 1u] > 0.0f || c->env[n + 1u] > 0.0f || c->swell[n + 1u] > 0.0f)
        || !(c->pm[n + 1u] > 0.001f || c->ring[n + 1u] > 0.001f || c->punch[PUNCH_XFM] > 0.0f || d->touch_dest == TOUCH_XFM);
}

static void control_cluster(drone_t *d, uint32_t n)
{
    drone_ctl_t *c = &d->ctl;
    const cluster_t *a = &d->edit[n], *b = &d->other[n], *w;
    const int rest = resting(d, n);                         /* silent: what it's set to is where it is. It never slides in */
    const float x = c->blend, k = rest ? 1.0f : d->morph_steps ? d->morph_k : 0.10f;
    const float spread = c->master[5] * (127.0f / 64.0f), swarm = c->punch[PUNCH_SWARM];
    float v, lfo, to_morph, to_pan, to_level, to_pitch, amp, gate, sw, m, pm, bend = c->bend_oct;
    uint32_t i;

    /* the cluster's LFO, and how far it reaches */
    {
        const motion_t *p = &d->motion[n], *q = &d->other_motion[n];
        const uint32_t was = c->lfo[n];
        const float t = (float)((c->lfo[n] += (uint32_t)(8589934.6f * drone_rate_hz(x > 0.5f ? q->rate : p->rate))) >> 8) * (1.0f / 16777216.0f);
        if (c->lfo[n] < was)                                /* a new turn: somewhere else for the random shape */
            c->lfo_r[n] = rnd(c);
        v = wave_at(x > 0.5f ? q->shape : p->shape, t, c->lfo_r[n]);
        c->lfo_v[n] += (v - c->lfo_v[n]) * 0.12f;           /* 16 ms: the corners don't click */
        lfo = c->lfo_v[n];
        v = c->master[7] * (127.0f / 64.0f) * U7;
        to_morph = fm_minf(between(p->morph, q->morph, x) * v, 1.0f) * lfo;
        to_pan = fm_minf(between(p->pan, q->pan, x) * v, 1.0f) * lfo;
        to_level = fm_minf(between(p->level, q->level, x) * v, 1.0f) * (0.5f - 0.5f * lfo);
        to_pitch = fm_minf(between(p->pitch, q->pitch, x) * v, 1.0f);
        bend += to_pitch * to_pitch * lfo * (2.0f / 12.0f);
    }

    /* the gate (the latch, or a held MIDI note) and the touchplate's swell with its vactrol lag */
    gate = a->on ? 1.0f - x : 0.0f;
    gate += b->on ? x : 0.0f;
    if (d->midi_mode == MIDI_GATED && n >= DRONE_CLUSTERS / 2u && d->midi_held)     /* (a latched one sounds without a note, too) */
        gate = 1.0f;
    if (d->punch[PUNCH_PANIC])
        gate = 0.0f;
    {
        const motion_t *p = x > 0.5f ? &d->other_motion[n] : &d->motion[n];
        const int out = gate < c->gate[n];
        /* 1 - e^-z for a small z, near enough (2 % at the shortest) and no exp in the interrupt */
        const float z = d->punch[PUNCH_PANIC] ? 0.006f : 4.0f / (DRONE_CTL_HZ * drone_fade_s(out ? p->fade_out : p->fade_in, out));
        if (d->lead == n + 1u) {                            /* SOLO: the key is its gate, whether it's latched or not */
            gate = d->lead_on && !d->punch[PUNCH_PANIC] ? 1.0f : 0.0f;
            c->gate[n] += (gate - c->gate[n]) * (gate > c->gate[n] ? 0.12f : d->lead_release_k);
        } else
            c->gate[n] += (gate - c->gate[n]) * (z * (1.0f - 0.5f * z));
    }
    if (c->lead_was == n + 1u) {                            /* and its pitch: a key's note, and home again afterwards */
        const float root = between(a->root_ct, b->root_ct, x) * (1.0f / 1200.0f);
        if (d->lead != n + 1u) {
            c->lead_at -= c->lead_at * 0.05f;
            if (fm_fabsf(c->lead_at) < 0.0002f)
                c->lead_at = 0.0f, c->lead_was = 0;
        } else if (d->lead_on) {
            v = (float)d->lead_ct * (1.0f / 1200.0f) - root;
            c->lead_at += (v - c->lead_at) * (c->gate[n] < 0.02f ? 1.0f : d->lead_glide_k);     /* (from silence: at once) */
        }
        bend += c->lead_at;
        c->lead_push += ((d->lead_on ? (float)d->lead_press * U7 : 0.0f) - c->lead_push) * 0.03f;
        to_morph += c->lead_push * 0.6f;
    } else if (d->lead == n + 1u && !c->lead_was)
        c->lead_was = n + 1u, c->lead_at = c->lead_push = 0.0f;
    if (c->gate[n] < 0.0005f && gate == 0.0f)
        c->gate[n] = 0.0f;
    {   /* the strike: up at once (the render ramps it in over a block, 3 ms: no click), and down */
        const uint8_t deep = d->prog.strike.depth[n], asked = DRONE_LOAD(&d->hit[n]);
        c->dep[n] += ((float)deep * U7 - c->dep[n]) * k;
        if (!deep && c->dep[n] < 0.001f)
            c->dep[n] = 0.0f;
        if (asked != c->hit_was[n] || c->hit >> n & 1u)
            c->env[n] = d->punch[PUNCH_PANIC] ? 0.0f : 1.0f;
        else if (c->env[n] > 0.0f) {
            v = d->punch[PUNCH_PANIC] ? 0.02f : 6.9f / (DRONE_CTL_HZ * drone_ring_s(d->prog.strike.decay[n]));
            c->env[n] -= c->env[n] * (v * (1.0f - 0.5f * v));
            if (c->env[n] < 0.0005f)
                c->env[n] = 0.0f;
        }
        c->hit_was[n] = asked;
        c->hit &= ~(1u << n);
    }
    sw = (float)d->touch[n] * U7;
    if (a->on)
        sw = fm_maxf(sw, (float)d->midi_press * U7);
    c->swell[n] += (sw - c->swell[n]) * (sw > c->swell[n] ? 0.05f : d->release_k);
    if (c->swell[n] < 0.0005f && sw == 0.0f)
        c->swell[n] = 0.0f;
    sw = c->swell[n];
    v = c->down >> n & 1u ? 1.0f : 0.0f;
    c->duck[n] += (v - c->duck[n]) * (v > c->duck[n] ? c->duck_in : c->duck_out);
    amp = drone_level(d, n);               /* (a held key plays through its gap) */
    sw *= 1.0f - c->dep[n];                                 /* (a struck one isn't leant on) */
    amp += sw * (1.0f - amp);                               /* an unlatched cluster sounds while it is held */
    if (d->touch_dest == TOUCH_VOLUME)
        amp += 0.7f * sw * c->gate[n];
    sw = c->swell[n];

    /* wave morph and cross-FM */
    m = between(a->morph, b->morph, x);
    c->morph[n] += (m * U7 - c->morph[n]) * k;
    m = fm_clampf(c->morph[n] + to_morph, 0.0f, 1.0f);
    pm = between(a->xfm, b->xfm, x) * U7;
    c->pm[n] += (pm * pm - c->pm[n]) * k;
    pm = c->pm[n] + 0.6f * c->punch[PUNCH_XFM] + (d->touch_dest == TOUCH_XFM ? 0.6f * sw : 0.0f);
    c->out->cluster[n].morph = (int16_t)(m * 32767.0f);
    v = between(a->ring, b->ring, x) * U7;
    c->ring[n] += (v - c->ring[n]) * k;
    c->out->cluster[n].ring = (int16_t)(c->ring[n] * 32767.0f);
    c->out->cluster[n].rsv = 0;
    amp *= 1.0f - to_level;
    if (d->solo && (d->solo - 1u) / DRONE_OSCS == n)        /* one oscillator, its cluster latched or not */
        amp = fm_maxf(amp, 1.0f);
    c->out->cluster[n].pm = (int16_t)(fm_minf(pm, 1.0f) * 32767.0f);

    const int32_t walk = d->lead == n + 1u ? 0 : (x > 0.5f ? &d->other_moves : &d->moves)->lane[LANE_PITCH][c->run];
    if (d->prog.steps && d->lead != n + 1u)
        sung(d, n);
    w = x > 0.5f ? b : a;                                   /* waves can't be half one and half another: the nearer's */
    for (i = 0; i < DRONE_OSCS; i++) {
        const uint32_t s = n * DRONE_OSCS + i;
        osc_target_t *t = &c->out->osc[s];
        float oct, vol, pan, l, r, f;
        uint32_t mip;
        osc_aim(a, i, spread, &oct, &vol, &pan);
        if (x > 0.0f) {
            float o2, v2, p2;
            osc_aim(b, i, spread, &o2, &v2, &p2);
            oct += (o2 - oct) * x;
            vol += (v2 - vol) * x;
            pan += (p2 - pan) * x;
        }
        pan = fm_clampf(pan + to_pan * (i & 1u ? 1.0f : -1.0f)
                        + c->punch[PUNCH_SPIN] * fm_sin_turns((float)((c->spin + i * 0x2AAAAAAAu) >> 8) * (1.0f / 16777216.0f)),
                        -1.0f, 1.0f);
        if (i >= DRONE_OSCS - d->shed || (d->solo && d->solo - 1u != s))
            vol = 0.0f;
        l = vol * (0.7071f - 0.5f * pan - 0.2071f * pan * pan);         /* equal power, within 0.4 dB */
        r = vol * (0.7071f + 0.5f * pan - 0.2071f * pan * pan);
        if (d->prog.steps && d->lead != n + 1u) {
            oct = (float)(c->sung.ct[s] + (d->prog.each ? (int32_t)(oct * 1200.0f + 60000.5f) - 60000 : 0)) * (1.0f / 1200.0f);
            c->oct[s] += (oct - c->oct[s]) * (rest ? 1.0f : c->prog_k);
        } else
            c->oct[s] += (oct - c->oct[s]) * k;
        {   /* the runner's pitch lane: so many notes of the scale from where this one is, so chords stay chords of the scale */
            float to = 0.0f;
            if (walk) {
                const int32_t st = semis((int32_t)(oct * 1200.0f + 60000.5f) - 60000);
                to = (float)(drone_walk(d, st, walk) - st) * (1.0f / 12.0f);
            }
            c->run_at[s] += (to - c->run_at[s]) * (rest ? 1.0f : c->run_k);
        }
        c->gl[s] += (l - c->gl[s]) * k;
        c->gr[s] += (r - c->gr[s]) * k;

        /* thermal drift: a new place to wander to now and then (0.02 .. 0.3 Hz), reached slowly */
        if (((c->rng >> 7) & 1023u) == s)
            c->drift_to[s] = rnd(c);
        else
            (void)rnd(c);
        c->drift[s] += (c->drift_to[s] - c->drift[s]) * 0.0015f;

        oct = c->oct[s] + c->run_at[s] + bend + c->drift[s] * c->master[6] * (15.0f / 1200.0f) + swarm * 0.09f * SCATTER[i];
        f = INC_C4 * fm_exp2f(fm_clampf(oct, -7.0f, 5.0f));
        t->inc = (uint32_t)f;                               /* 5 octaves over C4 is 8.4 kHz: under 2^30 */
        /* the fullest table with no harmonic past half the sample rate; it goes back up only with 6 % to spare */
        for (mip = 0; mip < DRONE_MIPS - 1u && (float)(255u >> mip) * f > (mip < c->mip[s] ? 2.02e9f : 2.147e9f); mip++)
            ;
        c->mip[s] = (uint8_t)mip;
        t->mip = (uint8_t)mip;
        if (w->osc[i].wave < DRONE_WAVES)
            t->wave_a = t->wave_b = w->osc[i].wave;
        else {
            t->wave_a = (uint8_t)(w->wave_a % DRONE_WAVES);
            t->wave_b = (uint8_t)(w->wave_b % DRONE_WAVES);
        }
        t->rsv = 0;
        t->gl = (int16_t)(fm_minf(c->gl[s] * amp, 0.99f) * 32767.0f);
        t->gr = (int16_t)(fm_minf(c->gr[s] * amp, 0.99f) * 32767.0f);
    }
}

static void bandpass(float hz, float q, float *k, float *a1, float *a2, float *a3)
{
    const float g = fm_tanf(FM_PI * hz * (1.0f / DRONE_SR));
    *k = 1.0f / q;
    *a1 = 1.0f / (1.0f + g * (g + *k));
    *a2 = g * *a1;
    *a3 = g * *a2;
}

/* the reverb's lines, in samples at half the rate (primes); the diffusers' after them */
static const uint16_t ROOM_LEN[ROOM_LINES] = {1193, 1423, 1667, 1901, 2203, 2531, 2887, 3271};
static const uint16_t ROOM_DLEN[ROOM_DIFF] = {211, 293, 229, 317};

static void control_room(drone_t *d, master_target_t *t, float k)
{
    drone_ctl_t *c = &d->ctl;
    const room_t *a = &d->room, *b = &d->other_room;
    const float to[4] = {
        between(a->mix, b->mix, c->blend),
        between(DRONE_DECAY_AT(a->decay), DRONE_DECAY_AT(b->decay), c->blend),
        between(a->shimmer, b->shimmer, c->blend),
        between(DRONE_TONE_AT(a->tone), DRONE_TONE_AT(b->tone), c->blend)};
    float s, g, sum = 0.0f;
    uint32_t i;
    for (i = 0; i < 4u; i++)
        c->room[i] += (to[i] * U7 - c->room[i]) * k;
    t->room = c->room[0] < 0.002f ? 0.0f : c->room[0];
    if (d->punch[PUNCH_PANIC])
        c->hush = DRONE_CTL_HZ * 2;
    else if (c->hush)
        c->hush--;
    s = 0.4f * fm_exp2f((c->room[1] * 127.0f - 1.0f) * (6.2288f / 126.0f));
    if (c->hush)
        s = fm_minf(s, 0.8f);
    s = -9.96578f * 2.0f / (DRONE_SR * s);                  /* -60 dB in s seconds: octaves of gain a sample */
    for (i = 0; i < ROOM_LINES; i++) {
        t->room_g[i] = g = fm_exp2f(s * (float)ROOM_LEN[i]);
        sum += g * g;
    }
    t->room_in = fm_sqrtf(1.0f - sum * (1.0f / (float)ROOM_LINES));     /* so a long decay is longer, not louder */
    t->room_damp = 0.16f + 0.80f * c->room[3];
    t->shim_kind = (c->blend > 0.5f ? b->kind : a->kind) % DRONE_SHIMS;
    t->shim = c->hush ? 0.0f : c->room[2] * 0.85f;
    t->shim_lp = t->shim_kind == SHIM_TWO_OCT ? 0.42f : t->shim_kind == SHIM_OCT_FIFTH ? 0.52f : 0.68f;
}

static void control_master(drone_t *d)
{
    /* U O A E I: the first two formants, octaves from 100 Hz */
    static const float F1[6] = {1.585f, 2.511f, 2.868f, 2.406f, 1.433f, 1.433f};
    static const float F2[6] = {3.121f, 3.070f, 3.446f, 4.202f, 4.517f, 4.517f};
    static const float RATE[DRONE_PUNCHES] = {0.05f, 0.03f, 0.03f, 0.03f, 0.008f, 0.02f, 0.03f, 0.02f, 0.004f, 1.0f, 1.0f};
    drone_ctl_t *c = &d->ctl;
    master_target_t *t = &c->out->master;
    const uint8_t *a = &d->master.cutoff, *b = &d->other_master.cutoff;
    const float k = d->morph_steps ? d->morph_k : 0.05f;
    float v, p, x, sw = 0.0f, reach[4];
    uint32_t i;

    c->blend += ((float)d->blend * U7 - c->blend) * 0.02f;
    if (c->blend < 0.001f && !d->blend)
        c->blend = 0.0f;
    for (i = 0; i < 8u; i++) {
        v = between(a[i], b[i], c->blend);
        c->master[i] += (v * U7 - c->master[i]) * k;
    }
    {   /* the sweep: each place it goes to at a speed of its own, so they never fall into step */
        static const float APART[4] = {1.0f, 0.618f, 1.382f, 0.764f};
        const moves_t *m = &d->moves, *o = &d->other_moves, *w = c->blend > 0.5f ? o : m;
        const float hz = drone_rate_hz(DRONE_SWEEP_AT(w->rate)), all = c->master[7] * (127.0f / 64.0f) * U7;
        control_gaps(d);
        for (i = 0; i < 4u; i++) {
            const uint32_t was = c->sweep[i];
            c->sweep[i] += (uint32_t)(8589934.6f * hz * APART[i]);
            if (c->sweep[i] < was)
                c->sweep_r[i] = rnd(c);
            v = wave_at(w->shape, (float)(c->sweep[i] >> 8) * (1.0f / 16777216.0f), c->sweep_r[i]);
            c->sweep_v[i] += (v - c->sweep_v[i]) * 0.08f;
            reach[i] = (i < 3u ? c->run_v[i] * 0.5f : 0.0f) + fm_minf(between(m->to[i], o->to[i], c->blend) * all, 1.0f) * 0.5f * c->sweep_v[i];
        }
    }
    for (i = 0; i < 2u; i++) {
        const uint8_t *e = &d->extra.chorus, *o = &d->other_extra.chorus;
        v = between(e[i], o[i], c->blend);
        c->extra[i] += (v * U7 - c->extra[i]) * k;
    }
    control_room(d, t, k);
    for (i = 0; i < DRONE_PUNCHES; i++) {
        v = (float)d->punch[i] * U7;
        if (i == PUNCH_SWARM)
            v = fm_maxf(v, (float)d->midi_swarm * U7);
        c->punch[i] += (v - c->punch[i]) * RATE[i];
        if (c->punch[i] < 0.0005f && v == 0.0f)
            c->punch[i] = 0.0f;
    }
    if (d->touch_dest == TOUCH_FOLD)
        for (i = 0; i < DRONE_CLUSTERS; i++)
            sw = fm_maxf(sw, c->swell[i]);
    /* everything that moves the pitch of all 48 at once */
    v = (float)(d->octave * 12 + (d->midi_mode == MIDI_POLY_LATCH ? 0 : d->midi_st)) * (1.0f / 12.0f)
      + (float)d->tune_ct * (1.0f / 1200.0f);
    c->bend_oct += (v - (d->punch[PUNCH_SUB2] ? 2.0f : d->punch[PUNCH_SUB1] ? 1.0f : 0.0f) - 0.6f * c->punch[PUNCH_SAG]
                    - c->bend_oct) * 0.03f;
    c->spin += 8589934u * 2u;                               /* 1 Hz */

    p = c->punch[PUNCH_FILTER];
    v = c->master[0] + reach[0] - 0.45f * c->punch[PUNCH_SAG];
    x = 5.3f + 8.95f * fm_clampf(v, 0.0f, 1.0f);            /* 39 Hz .. 19.5 kHz, in octaves from 1 Hz */
    x += (8.0f + 4.0f * p - x) * fm_minf(p * 1.5f, 1.0f);   /* the swell takes the cutoff over: 256 Hz up to 4 kHz */
    t->g = fm_tanf(FM_PI * fm_minf(fm_exp2f(x) * (1.0f / DRONE_SR), 0.45f));
    v = fm_clampf(c->master[1] + reach[1], 0.0f, 1.0f);
    t->k = fm_maxf(2.0f - 1.93f * v - 1.96f * p, 0.035f);
    t->a1 = 1.0f / (1.0f + t->g * (t->g + t->k));
    t->a2 = t->g * t->a1;
    t->a3 = t->g * t->a2;

    v = fm_clampf(c->master[3] + reach[3], 0.0f, 1.0f);
    x = v * 3.999f;
    i = (uint32_t)x;
    x -= (float)i;
    bandpass(100.0f * fm_exp2f(F1[i] + (F1[i + 1u] - F1[i]) * x), 7.0f, &t->f1_k, &t->f1_a1, &t->f1_a2, &t->f1_a3);
    bandpass(100.0f * fm_exp2f(F2[i] + (F2[i + 1u] - F2[i]) * x), 9.0f, &t->f2_k, &t->f2_a1, &t->f2_a2, &t->f2_a3);
    t->vowel_mix = fm_minf(v * 5.0f, 0.85f);
    v = fm_clampf(c->master[2] + reach[2] + 0.7f * sw, 0.0f, 1.0f);
    t->fold = v * v * 9.0f;
    t->space = c->master[4] * 0.55f;
    t->feedback = 0.25f + 0.55f * c->master[4];
    t->freeze = d->punch[PUNCH_FREEZE] != 0;
    t->echo = fm_minf(drone_echo_ms(c->blend > 0.5f ? d->other_extra.echo : d->extra.echo) * (DRONE_SR * 0.001f), (float)DRONE_DELAY - 4.0f);
    t->chorus = c->extra[0] < 0.002f ? 0.0f : c->extra[0];
    x = DRONE_SR * 0.1f * fm_exp2f(-5.3219f * c->extra[1]);  /* half a grain: 100 ms down to 2.5 ms */
    t->grain = (uint32_t)x;
    v = fm_clampf((c->punch[PUNCH_FREEZE] - 0.38f) * 1.64f, 0.0f, 1.0f);    /* leaning on the key reads further back */
    t->scrub = (uint32_t)(v * ((float)DRONE_DELAY - 1100.0f - 2.0f * x));
    t->ring_mix = c->punch[PUNCH_RING];
    t->ring_inc = (uint32_t)(INC_C4 * 1.4142f * fm_exp2f(c->bend_oct));
    t->level = 0.62f - 0.25f * c->punch[PUNCH_SAG];
}

void drone_control_tick(drone_t *d)
{
    drone_ctl_t *c = &d->ctl;
    uint32_t n = c->half * (DRONE_CLUSTERS / 2u), end = n + DRONE_CLUSTERS / 2u;
    if (!c->half)
        c->out = drone_mailbox_begin(&d->mail);             /* a frame spans two ticks; the reader can't take it yet */
    for (; n < end; n++)
        control_cluster(d, n);
    if (c->half) {
        control_master(d);
        c->out->seq = ++c->seq;
        drone_mailbox_publish(&d->mail);
        if (d->morph_steps)
            d->morph_steps--;
    }
    c->half ^= 1u;
}

/* -------------------------------------------------------- the oscillator kernel --- */
enum { MOD_NONE, MOD_BUS, MOD_PM };         /* plain; also summed into the bus (a modulator); phase-modulated by it */

/* One oscillator over one block: two tables, linear interpolation, their morph, two gains, all ramped. Always inlined
 * with constant `mod` and `blend`, so each use is its own tight loop. Integer only: s is Q15, the mix Q20. */
static inline __attribute__((always_inline)) void osc_run(uint32_t ph, uint32_t inc, int32_t dinc, const int16_t *ta,
    const int16_t *tb, int32_t m, int32_t dm, int32_t gl, int32_t dl, int32_t gr, int32_t dr, int32_t *l, int32_t *r,
    int32_t *bus, const int mod, const int blend)
{
    uint32_t i;
    for (i = 0; i < DRONE_BLOCK; i++) {
        const uint32_t p = mod == MOD_PM ? ph + (uint32_t)bus[i] : ph, x = DRONE_PHASE_IDX(p);
        const int32_t f = DRONE_PHASE_FRAC15(p);
        int32_t s = ta[x];
        s += ((ta[x + 1u] - s) * f) >> 15;
        if (blend) {
            int32_t b = tb[x];
            b += ((tb[x + 1u] - b) * f) >> 15;
            s += ((b - s) >> 1) * (m >> 16) >> 14;          /* (b - s is 17 bits: halved first, so 32 are enough) */
            m += dm;
        }
        if (mod == MOD_BUS)
            bus[i] += s;
        l[i] += (s * (gl >> 16)) >> 10;
        r[i] += (s * (gr >> 16)) >> 10;
        gl += dl;
        gr += dr;
        ph += inc;
        inc += (uint32_t)dinc;
    }
}

/* Clusters first*2 .. last*2-1 into out: on CPU0 or CPU1, from RAM, no calls. Each pair: its modulator cluster, then
 * the cluster it modulates. */
DRONE_RAM_CODE void drone_render_pairs(drone_t *d, uint32_t first, uint32_t last, drone_share_t *out)
{
    const drone_frame_t *f = d->frame;
    const drone_mem_t *mem = d->mem;
    int32_t *const ml = out->l, *const mr = out->r, *bus = out->bus;
    uint32_t i, n, q, swaps = 0;
    for (i = 0; i < DRONE_BLOCK; i++)
        ml[i] = mr[i] = 0;
    for (n = first * 2u; n < last * 2u; n++) {
        const int32_t mt = (int32_t)f->cluster[n].morph << 16, m0 = d->morph[n], dm = (mt - m0) >> DRONE_BLOCK_LOG2;
        int32_t *l = ml, *r = mr;
        int mod = MOD_NONE;
        const int ring = (n & 1u) && (f->cluster[n].ring | d->ring[n]);
        if (ring) {                                         /* gain = 1 - depth + depth * the modulator (about 1 rms) */
            int32_t k = d->ring[n];
            const int32_t dk = (((int32_t)f->cluster[n].ring << 16) - k) >> DRONE_BLOCK_LOG2;
            for (i = 0; i < DRONE_BLOCK; i++) {             /* (before cross-FM turns the bus into phase) */
                out->ring[i] = 4096 + ((((bus[i] >> 3) - 4096) * (k >> 16)) >> 15);
                out->tl[i] = out->tr[i] = 0;
                k += dk;
            }
            l = out->tl, r = out->tr;                       /* the cluster alone, then through it into the mix */
        }
        d->ring[n] = (int32_t)f->cluster[n].ring << 16;
        if (!(n & 1u)) {
            swaps = 2;                                      /* table changes a pair: the rest wait for the next block */
            if (f->cluster[n + 1u].pm | d->pm[n + 1u] | f->cluster[n + 1u].ring | d->ring[n + 1u]) {
                mod = MOD_BUS;
                for (i = 0; i < DRONE_BLOCK; i++)
                    bus[i] = 0;
            }
        } else if (f->cluster[n].pm | d->pm[n]) {           /* the bus becomes phase offsets: +-3/4 cycle at full depth */
            int32_t k = d->pm[n], dk = (((int32_t)f->cluster[n].pm << 16) - k) >> DRONE_BLOCK_LOG2;
            for (i = 0; i < DRONE_BLOCK; i++) {
                bus[i] = (int32_t)((uint32_t)((bus[i] >> 3) * (k >> 16)) << 2);
                k += dk;
            }
            mod = MOD_PM;
        }
        d->pm[n] = (int32_t)f->cluster[n].pm << 16;
        d->morph[n] = mt;
        for (q = 0; q < DRONE_OSCS; q++) {
            osc_t *o = &d->osc[n * DRONE_OSCS + q];
            const osc_target_t *t = &f->osc[n * DRONE_OSCS + q];
            if (!(o->gl | o->gr) && mod != MOD_BUS)         /* from silence: on its note at once, not in 3 ms */
                o->inc = t->inc;
            const int32_t lt = (int32_t)t->gl << 16, rt = (int32_t)t->gr << 16, dinc = (int32_t)(t->inc - o->inc) >> DRONE_BLOCK_LOG2;
            const int silent = !(lt | rt | o->gl | o->gr);
            const int change = (t->wave_a != o->wave_a) | (t->wave_b != o->wave_b) | (t->mip != o->mip);
            uint32_t pass = 0, passes = 1;
            int32_t gl = o->gl, gr = o->gr, le = lt, re = rt;
            if (change && (silent && mod != MOD_BUS)) {
                o->wave_a = t->wave_a, o->wave_b = t->wave_b, o->mip = t->mip;
            } else if (change && swaps) {                   /* crossfade: the old tables out, the new ones in */
                swaps--;
                passes = 2;
                le = re = 0;
            }
            if (silent && mod != MOD_BUS)
                passes = 0;
            for (; pass < passes; pass++) {
                /* (a corrupt index from a misread stays inside the tables) */
                const int16_t *ta = drone_tab(mem, o->wave_a, o->mip);
                const int16_t *tb = drone_tab(mem, o->wave_b, o->mip);
                const int32_t dl = (le - gl) >> DRONE_BLOCK_LOG2, dr = (re - gr) >> DRONE_BLOCK_LOG2;
                const int blend = ta != tb && (m0 | mt);
#define RUN(mod_, blend_) osc_run(o->phase, o->inc, dinc, ta, tb, m0, dm, gl, dl, gr, dr, l, r, bus, mod_, blend_)
                if (mod == MOD_PM) {
                    if (blend) RUN(MOD_PM, 1); else RUN(MOD_PM, 0);
                } else if (mod == MOD_BUS && pass == 0) {
                    if (blend) RUN(MOD_BUS, 1); else RUN(MOD_BUS, 0);
                } else {
                    if (blend) RUN(MOD_NONE, 1); else RUN(MOD_NONE, 0);
                }
#undef RUN
                if (passes == 2u) {                         /* the second pass: from silence to the target */
                    o->wave_a = t->wave_a, o->wave_b = t->wave_b, o->mip = t->mip;
                    gl = gr = 0;
                    le = lt, re = rt;
                }
            }
            /* n steps of inc, and the ramp's 0 + 1 + .. + n-1 */
            o->phase += o->inc * DRONE_BLOCK + (uint32_t)dinc * (DRONE_BLOCK * (DRONE_BLOCK - 1u) / 2u);
            o->inc = t->inc;
            o->gl = lt;
            o->gr = rt;
        }
        if (ring)
            for (i = 0; i < DRONE_BLOCK; i++) {
                ml[i] += ((l[i] >> 6) * out->ring[i]) >> 6;
                mr[i] += ((r[i] >> 6) * out->ring[i]) >> 6;
            }
    }
}

void drone_block_begin(drone_t *d) { d->frame = drone_mailbox_claim(&d->mail); }

/* ----------------------------------------------------------- master effects --- */
static inline __attribute__((always_inline)) float fold1(float x)   /* a triangle fold: x itself up to +-1 */
{
    x = x * 0.25f + 0.25f;
    x -= fm_floorf(x);
    return x < 0.5f ? 4.0f * x - 1.0f : 3.0f - 4.0f * x;
}
/* one trapezoidal SVF step: ic1, ic2 its state, v1 the band-pass and v2 the low-pass */
#define SVF(in, s1, s2, a1, a2, a3, v1, v2) do { \
        const float v3_ = (in) - (s2); \
        v1 = (a1) * (s1) + (a2) * v3_; \
        v2 = (s2) + (a2) * (s1) + (a3) * v3_; \
        (s1) = 2.0f * v1 - (s1); \
        (s2) = 2.0f * v2 - (s2); \
    } while (0)

DRONE_RAM_CODE static void fx_side(drone_fx_t *x, const master_target_t *t, const drone_share_t *a, const drone_share_t *b,
                                   const int16_t *sine, float *o, uint32_t side)
{
    const int32_t *p = side ? a->r : a->l, *q = side ? b->r : b->l;
    float s1 = x->lp1[side], s2 = x->lp2[side], u1 = x->fa1[side], u2 = x->fa2[side], w1 = x->fb1[side], w2 = x->fb2[side];
    const float drive = 1.0f + t->fold, make = 1.0f / (1.0f + 0.12f * t->fold), wet = fm_minf(t->fold * 2.0f, 1.0f);
    const float bias = 0.12f * wet, vm = t->vowel_mix, vd = 1.0f - 0.75f * vm;
    uint32_t i, ring = x->ring;
    for (i = 0; i < DRONE_BLOCK; i++) {
        float y = (float)(p[i] + q[i]) * (1.0f / 1048576.0f), v1, v2, z;
        if (t->ring_mix > 0.0f) {
            y += y * (1.6f * (float)sine[ring >> 23] * (1.0f / 13000.0f) - 1.0f) * t->ring_mix;
            ring += t->ring_inc;
        }
        if (wet > 0.0f) {                                   /* fold, then a soft top; the bias makes it lopsided */
            z = fold1(y * drive * 0.8f + bias);
            z = z * (1.5f - 0.5f * z * z) * make;
            y += (z - y) * wet;
        }
        SVF(y, s1, s2, t->a1, t->a2, t->a3, v1, v2);
        y = v2;
        if (vm > 0.0f) {
            float b1, b2;
            SVF(y, u1, u2, t->f1_a1, t->f1_a2, t->f1_a3, b1, v2);
            SVF(y, w1, w2, t->f2_a1, t->f2_a2, t->f2_a3, b2, v2);
            y = y * vd + (b1 * t->f1_k * 2.2f + b2 * t->f2_k * 1.6f) * vm;
        }
        o[i] = y;
    }
    x->lp1[side] = fm_flush(s1), x->lp2[side] = fm_flush(s2);
    x->fa1[side] = fm_flush(u1), x->fa2[side] = fm_flush(u2);
    x->fb1[side] = fm_flush(w1), x->fb2[side] = fm_flush(w2);
    if (side)
        x->ring = ring;
}

/* The chorus: each side through a delay swept between 4 and 16 ms, a quarter turn apart, with some of the other side's. */
DRONE_RAM_CODE static void fx_chorus(drone_fx_t *x, drone_mem_t *m, float depth, float *l, float *r)
{
    const uint32_t mask = DRONE_CHORUS - 1u;
    const float wet = fm_minf(depth * 2.0f, 1.0f) * 0.6f, dry = 1.0f - 0.3f * wet, sweep = 530.0f * depth * (1.0f / 2147483648.0f);
    float *cl = m->cl, *cr = m->cr;
    uint32_t i, w = x->cho_w, lfo = x->cho_lfo;
    for (i = 0; i < DRONE_BLOCK; i++) {
        cl[w] = l[i];                                       /* always kept, so it comes in with no old sound */
        cr[w] = r[i];
        if (depth > 0.0f) {
            float p = 176.0f + sweep * fm_fabsf((float)(int32_t)lfo), q = 176.0f + sweep * fm_fabsf((float)(int32_t)(lfo + 0x40000000u)), a, b;
            const int32_t n = (int32_t)p, k = (int32_t)q;
            p -= (float)n;
            q -= (float)k;
            a = cl[(w - (uint32_t)n) & mask];
            a += (cl[(w - (uint32_t)n - 1u) & mask] - a) * p;
            b = cr[(w - (uint32_t)k) & mask];
            b += (cr[(w - (uint32_t)k - 1u) & mask] - b) * q;
            l[i] = l[i] * dry + (a + 0.3f * b) * wet;
            r[i] = r[i] * dry + (b + 0.3f * a) * wet;
            lfo += 34076u;                                  /* 0.35 Hz */
        }
        w = (w + 1u) & mask;
    }
    x->cho_w = w;
    x->cho_lfo = lfo;
}

/* The reverb: eight delay lines feeding each other through a Householder matrix (every line hears all the others), at
 * half the rate, so 40 KB is a big space. The lines' lengths drift by a few samples, or a steady drone would ring at
 * fixed pitches. With no reverb set it costs nothing. */
DRONE_RAM_CODE static void fx_room(drone_t *d, float *l, float *r)
{
    static const float RATIO[DRONE_SHIMS][2] = {{2.0f, 0.0f}, {1.5f, 0.0f}, {2.0f, 3.0f}, {4.0f, 2.0f}, {0.5f, 0.0f}, {2.0f, 0.5f}};
    __typeof__(d->fx.room) *x = &d->fx.room;
    const master_target_t *t = &d->frame->master;
    int16_t *mem = d->mem->room, *sh = d->shift;
    const float one = 1.0f / DRONE_ECHO_ONE, lim = 3.99f * DRONE_ECHO_ONE;
    const float dmix = (t->room - x->mix) * (1.0f / (float)DRONE_BLOCK), damp = t->room_damp;
    const float r0 = RATIO[t->shim_kind][0], r1 = RATIO[t->shim_kind][1], each = t->shim_kind == SHIM_UP_DOWN ? fm_minf(0.5f, 0.7f * t->room_in) : r1 != 0.0f ? 0.72f : 1.0f;     /* (up then down is the same note again: less of each, or it'd never end) */
    float m0[4], dm[4], mix = x->mix;
    uint32_t i, j;
    if (t->room == 0.0f && mix < 0.0005f) {
        if (x->used) {                                      /* off: empty, for the next time */
            for (i = 0; i < ROOM_MEM; i++)
                mem[i] = 0;
            for (i = 0; i < ROOM_SHIFT; i++)
                sh[i] = 0;
            for (i = 0; i < ROOM_LINES; i++)
                x->lp[i] = 0.0f;
            x->out[0] = x->out[1] = x->s1 = x->s2 = x->mix = 0.0f;
            x->used = 0;
        }
        return;
    }
    x->used = 1;
    x->lfo += 6500000u;                                     /* 0.52 Hz, and its quarters */
    for (i = 0; i < 4u; i++) {
        const float to = 7.0f * fm_sin_turns((float)(x->lfo >> 8) * (1.0f / 16777216.0f) + 0.25f * (float)i);
        m0[i] = x->mod[i];
        dm[i] = (to - m0[i]) * (2.0f / (float)DRONE_BLOCK);
        x->mod[i] = to;
    }
    for (i = 0; i < DRONE_BLOCK; i += 2u) {
        const float *const io[2] = {l + i, r + i};
        float in[2], y[ROOM_LINES], sum = 0.0f, a, b, s, lo, ro;
        uint32_t off = 0, v;
        /* the shimmer: the tail read back faster or slower, by two heads that take turns while one jumps back */
        s = 0.0f;
        if (t->shim > 0.001f)
            for (v = 0; v < 2u; v++) {
                const float ratio = v ? r1 : r0;
                uint32_t h;
                if (ratio == 0.0f)
                    continue;
                x->ph[v] += (1.0f - ratio) * (1.0f / 2048.0f);
                x->ph[v] -= (float)(int32_t)x->ph[v];
                if (x->ph[v] < 0.0f)
                    x->ph[v] += 1.0f;
                for (h = 0; h < 2u; h++) {
                    float p = x->ph[v] + 0.5f * (float)h, w, back, f;
                    int32_t n;
                    p = p >= 1.0f ? p - 1.0f : p;
                    w = 1.0f - fm_fabsf(2.0f * p - 1.0f);
                    w = w * w * (3.0f - 2.0f * w);
                    back = 2.0f + p * 2048.0f;
                    n = (int32_t)back;
                    f = back - (float)n;
                    a = (float)sh[(x->w - (uint32_t)n) & (ROOM_SHIFT - 1u)];
                    b = (float)sh[(x->w - (uint32_t)n - 1u) & (ROOM_SHIFT - 1u)];
                    s += (a + (b - a) * f) * w * each;
                }
            }
        s *= one * t->shim;
        for (j = 0; j < 2u; j++) {                          /* in: down to half the rate, without its deepest bass, diffused */
            const float p = io[j][0], q = io[j][1];
            a = (x->in[j][0] + 3.0f * (x->in[j][1] + p) + q) * 0.125f;
            x->in[j][0] = p, x->in[j][1] = q;
            a += s;
            x->hp[j] += (a - x->hp[j]) * 0.018f;            /* 64 Hz */
            in[j] = (a - x->hp[j]) * t->room_in;
        }
        off = 17076u;
        for (j = 0; j < ROOM_DIFF; j++) {
            int16_t *p = mem + off + x->dat[j];
            const float old = (float)*p * one, z = in[j >> 1] + 0.6f * old;
            in[j >> 1] = old - 0.6f * z;
            *p = (int16_t)fm_clampf(z * DRONE_ECHO_ONE, -lim, lim);
            off += ROOM_DLEN[j];
            if (++x->dat[j] >= ROOM_DLEN[j])
                x->dat[j] = 0;
        }
        off = 0;
        for (j = 0; j < ROOM_LINES; j++) {
            const uint32_t len = ROOM_LEN[j];
            const float at = 10.0f + (j & 4u ? -m0[j & 3u] : m0[j & 3u]);
            uint32_t n = x->at[j] + (uint32_t)(int32_t)at;
            const float f = at - (float)(int32_t)at;
            n = n >= len ? n - len : n;
            a = (float)mem[off + n];
            n = n + 1u >= len ? 0u : n + 1u;
            b = (float)mem[off + n];
            a = (a + (b - a) * f) * one;
            x->lp[j] += (a - x->lp[j]) * damp;
            y[j] = x->lp[j] * t->room_g[j];
            sum += y[j];
            off += len;
        }
        sum *= 0.25f;
        off = 0;
        for (j = 0; j < ROOM_LINES; j++) {
            mem[off + x->at[j]] = (int16_t)fm_clampf((in[j & 1u] + y[j] - sum) * DRONE_ECHO_ONE, -lim, lim);
            off += ROOM_LEN[j];
            if (++x->at[j] >= ROOM_LEN[j])
                x->at[j] = 0;
        }
        for (j = 0; j < 4u; j++)
            m0[j] += dm[j];
        lo = (y[0] - y[2] + y[4] - y[6]) * 0.6f;
        ro = (y[1] - y[3] + y[5] - y[7]) * 0.6f;
        x->s1 += ((lo + ro) * 0.7f - x->s1) * t->shim_lp;   /* to the shimmer: what would fold over, off */
        x->s2 += (x->s1 - x->s2) * t->shim_lp;
        sh[x->w & (ROOM_SHIFT - 1u)] = (int16_t)fm_clampf(x->s2 * DRONE_ECHO_ONE, -lim, lim);
        x->w++;
        a = 1.0f - 0.55f * mix * mix;                       /* out: back to the whole rate, over the dry sound */
        l[i] = l[i] * a + (x->out[0] + lo) * 0.5f * mix * 1.3f;
        r[i] = r[i] * a + (x->out[1] + ro) * 0.5f * mix * 1.3f;
        l[i + 1u] = l[i + 1u] * a + lo * mix * 1.3f;
        r[i + 1u] = r[i + 1u] * a + ro * mix * 1.3f;
        x->out[0] = lo, x->out[1] = ro;
        mix += 2.0f * dmix;
    }
    x->mix = t->room;
    for (j = 0; j < ROOM_LINES; j++)
        x->lp[j] = fm_flush(x->lp[j]);
    x->hp[0] = fm_flush(x->hp[0]), x->hp[1] = fm_flush(x->hp[1]), x->s1 = fm_flush(x->s1), x->s2 = fm_flush(x->s2);
}

/* The echo and the freeze. The freeze stops the echo's memory (the last 740 ms) and plays it in
 * grains: each fades in as the one before fades out, from where the key's pressure points. */
DRONE_RAM_CODE static void fx_echo(drone_t *d, float *inl, float *inr)
{
    drone_fx_t *x = &d->fx;
    const master_target_t *t = &d->frame->master;
    int16_t *dl = d->mem->echo.side[0], *dr = d->mem->echo.side[1];
    const uint32_t m = DRONE_DELAY - 1u;
    float time = x->time;
    float fz = x->freeze, d0 = x->damp[0], d1 = x->damp[1];
    const float fzt = t->freeze ? 1.0f : 0.0f;
    uint32_t i, w = x->wr, age = x->g_age, half = x->g_half, old = x->g_old, new = x->g_new;
    if (t->freeze && fz < 0.001f) {                         /* a new freeze: from its own memory, nothing left over */
        half = t->grain;
        age = 0;
        old = w - 3u * half;
        new = w - 2u * half - t->scrub;
    }
    for (i = 0; i < DRONE_BLOCK; i++) {
        const int32_t whole = (int32_t)time;
        const float part = time - (float)whole;
        const uint32_t rd = w - (uint32_t)whole;
        float a = ((float)dl[rd & m] + (float)(dl[(rd - 1u) & m] - dl[rd & m]) * part) * (1.0f / DRONE_ECHO_ONE);
        float b = ((float)dr[rd & m] + (float)(dr[(rd - 1u) & m] - dr[rd & m]) * part) * (1.0f / DRONE_ECHO_ONE);
        float l = inl[i], r = inr[i], sc;
        time += (t->echo - time) * 0.0002f;                 /* as a tape head moving: the echoes bend on the way */
        fz += (fzt - fz) * 0.004f;
        d0 += (a - d0) * 0.45f;
        d1 += (b - d1) * 0.45f;
        if (!t->freeze) {
            dl[w] = (int16_t)(fm_clampf((l + r) * 0.5f + d1 * t->feedback, -3.99f, 3.99f) * DRONE_ECHO_ONE);           /* ping, */
            dr[w] = (int16_t)(fm_clampf(d0 * (0.35f + 0.65f * t->feedback), -3.99f, 3.99f) * DRONE_ECHO_ONE);         /* pong */
            w = (w + 1u) & m;
        }
        sc = t->space * (1.0f - fz);
        l += a * sc;
        r += b * sc;
        if (fz > 0.001f) {
            const float u = (float)(int32_t)age / (float)(int32_t)half;
            a = ((float)dl[old & m] + (float)(dl[new & m] - dl[old & m]) * u) * (1.0f / DRONE_ECHO_ONE);
            b = ((float)dl[(old - 480u) & m] + (float)(dl[(new - 480u) & m] - dl[(old - 480u) & m]) * u) * (1.0f / DRONE_ECHO_ONE);   /* 11 ms apart: wide */
            sc = 1.0f - 0.8f * fz;                          /* what plays on goes under it */
            l = l * sc + a * fz;
            r = r * sc + b * fz;
            old++;
            new++;
            if (++age >= half) {
                age = 0;
                half = t->grain;
                old = new;
                new = w - 2u * half - t->scrub;
            }
        }
        inl[i] = l;
        inr[i] = r;
    }
    x->time = time;
    x->g_age = age, x->g_half = half, x->g_old = old, x->g_new = new;
    x->freeze = fz, x->wr = w, x->damp[0] = fm_flush(d0), x->damp[1] = fm_flush(d1);
}

/* the level, the limiter, MASTER */
DRONE_RAM_CODE static void fx_out(drone_t *d, const float *inl, const float *inr, int32_t *lr, float gain)
{
    drone_fx_t *x = &d->fx;
    const master_target_t *t = &d->frame->master;
    float env = x->env, g = x->gain;
    uint32_t i;
    for (i = 0; i < DRONE_BLOCK; i++) {
        float l = inl[i], r = inr[i], pk, sc;
        l *= t->level;
        r *= t->level;
        pk = l - x->dc_x[0] + 0.9993f * x->dc_y[0];         /* DC out (the fold's bias): 5 Hz */
        x->dc_x[0] = l, x->dc_y[0] = l = pk;
        pk = r - x->dc_x[1] + 0.9993f * x->dc_y[1];
        x->dc_x[1] = r, x->dc_y[1] = r = pk;
        pk = fm_maxf(fm_fabsf(l), fm_fabsf(r));             /* the limiter: at once down, 60 ms back */
        env = pk > env ? pk : env + (pk - env) * 0.0004f;
        if (env > 0.89f) {
            sc = 0.89f / env;
            l *= sc;
            r *= sc;
        }
        g += (gain - g) * 0.004f;                           /* MASTER glides */
        lr[2u * i] = (int32_t)(fm_clampf(l, -0.9999f, 0.9999f) * g * 8388607.0f);
        lr[2u * i + 1u] = (int32_t)(fm_clampf(r, -0.9999f, 0.9999f) * g * 8388607.0f);
        if (d->listen) {
            d->heard[d->heard_at] = (int16_t)(fm_clampf((l + r) * 0.5f, -1.0f, 1.0f) * 32767.0f);
            d->heard_at = (d->heard_at + 1u) & (DRONE_HEARD - 1u);
        }
        if (!(i & 7u)) {
            d->scope[d->scope_at] = (int8_t)(fm_clampf(l, -1.0f, 1.0f) * 127.0f);
            d->scope_at = (d->scope_at + 1u) & (DRONE_SCOPE - 1u);
        }
    }
    x->env = env, x->gain = g;
    x->dc_y[0] = fm_flush(x->dc_y[0]), x->dc_y[1] = fm_flush(x->dc_y[1]);
}

/* calls into RAM code from the flash go through a pointer the compiler can't see through (plat.h PLAT_FAR) */
#if defined(__PI32V2__)
static inline __attribute__((always_inline)) void *far_ptr(void *f) { void *volatile h = f; return h; }
#define FAR(fn) ((__typeof__(&(fn)))far_ptr((void *)&(fn)))
#else
#define FAR(fn) (fn)
#endif

void drone_block_finish(drone_t *d, int32_t *lr, float gain)
{
    static float l[DRONE_BLOCK], r[DRONE_BLOCK];
    const master_target_t *t = &d->frame->master;
    const int16_t *sine = drone_tab(d->mem, WAVE_SINE, 0);
    FAR(fx_side)(&d->fx, t, &d->share[0], &d->share[1], sine, l, 0);
    FAR(fx_side)(&d->fx, t, &d->share[0], &d->share[1], sine, r, 1);
    FAR(fx_chorus)(&d->fx, d->mem, t->chorus, l, r);
    FAR(fx_echo)(d, l, r);
    FAR(fx_room)(d, l, r);
    FAR(fx_out)(d, l, r, lr, gain);
}

/* ------------------------------------------------------------------- MIDI --- */
void drone_midi(drone_t *d, uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t i, kind = st & 0xF0u;
    if (kind == 0x90u && d2) {
        if (d->midi_held < 127u)
            d->midi_held++;
        if (d->midi_mode == MIDI_POLY_LATCH) {              /* each note takes the next cluster, and stays */
            cluster_t *c = &d->edit[d->midi_next % DRONE_CLUSTERS];
            c->root_ct = (int16_t)clamp_ct(drone_snap(d, (int32_t)d1 - 60) * 100);
            c->on = 1;
            d->ctl.hit |= 1u << d->midi_next % DRONE_CLUSTERS;
            d->midi_next = (uint8_t)((d->midi_next + 1u) % DRONE_CLUSTERS);
        } else {
            d->midi_st = (int8_t)((int32_t)d1 - 60);
            if (d->midi_mode == MIDI_GATED)
                d->ctl.hit |= 0xF0u;                        /* (the four it brings in) */
        }
    } else if (kind == 0x80u || kind == 0x90u) {
        if (d->midi_held)
            d->midi_held--;
    } else if (kind == 0xD0u) {
        d->midi_press = (uint8_t)d1;
    } else if (kind == 0xB0u) {
        switch (d1) {
        case 1: d->midi_swarm = (uint8_t)d2; break;
        case 8: d->blend = (uint8_t)d2; break;
        case 70:
            for (i = 0; i < DRONE_CLUSTERS; i++)
                d->edit[i].morph = (uint8_t)d2;
            break;
        case 71: d->master.reso = (uint8_t)d2; break;
        case 74: d->master.cutoff = (uint8_t)d2; break;
        case 91: d->room.mix = (uint8_t)d2; break;
        case 94: d->master.space = (uint8_t)d2; break;
        case 93: d->extra.chorus = (uint8_t)d2; break;
        case 120:
        case 123:
            for (i = 0; i < DRONE_CLUSTERS; i++)
                d->edit[i].on = d->other[i].on = 0;
            d->midi_held = d->midi_next = d->midi_press = d->midi_swarm = 0;
            break;
        default: break;
        }
    }
}

/* ----------------------------------------------------------------- chords --- */
typedef struct { const char *name; uint8_t n; int8_t t[5]; } chord_t;
static const chord_t CHORD[DRONE_CHORDS] = {
    {"MAJOR", 3, {0, 4, 7}}, {"MINOR", 3, {0, 3, 7}}, {"FIFTH", 2, {0, 7}}, {"OCTAVES", 1, {0}},
    {"SUS2", 3, {0, 2, 7}}, {"SUS4", 3, {0, 5, 7}}, {"MAJ7", 4, {0, 4, 7, 11}}, {"MIN7", 4, {0, 3, 7, 10}},
    {"DOM7", 4, {0, 4, 7, 10}}, {"MAJ9", 5, {0, 4, 7, 11, 14}}, {"MIN9", 5, {0, 3, 7, 10, 14}},
    {"ADD9", 4, {0, 4, 7, 14}}, {"DIM", 3, {0, 3, 6}}, {"QUARTAL", 3, {0, 5, 10}},
};
const char *drone_chord_name(uint32_t c) { return CHORD[kind_of(c)].name; }
uint32_t drone_chord_mask(uint32_t c)
{
    uint32_t i, m = 0;
    for (i = 0; i < CHORD[kind_of(c)].n; i++)
        m |= 1u << (CHORD[kind_of(c)].t[i] % 12);
    return m;
}
/* which note each voice takes: {step in the chord, octave}. Steps past the chord's end go on an octave up */
static const int8_t VOICE[DRONE_VOICINGS][8][2] = {
    {{0, -1}, {0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}, {6, 0}},      /* close */
    {{0, -1}, {2, -1}, {1, 0}, {0, 1}, {3, 0}, {2, 1}, {1, 1}, {4, 0}},     /* open: the middle spread out */
    {{0, -2}, {0, -1}, {2, -1}, {0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}},    /* drone: a deep root and fifth under it */
};
/* the same for six voices inside a cluster: every step of a five-note chord is in each */
static const int8_t VOICE6[DRONE_VOICINGS][DRONE_OSCS][2] = {
    {{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}, {5, 0}},
    {{0, -1}, {2, -1}, {0, 0}, {1, 0}, {3, 0}, {4, 0}},
    {{0, -2}, {0, -1}, {2, 0}, {1, 0}, {3, 0}, {4, 0}},
};
/* a pure interval's distance from the keyboard's, cents: 16/15 9/8 6/5 5/4 4/3 45/32 3/2 8/5 5/3 9/5 15/8 */
static const int8_t PURE[12] = {0, 12, 4, 16, -14, -2, -10, 2, 14, -16, 18, -12};

/* the voice a {step, octave} of the chord above its root: whole semitones in *st, the cents over them returned */
static int32_t chord_voice(const chord_t *c, const int8_t *a, int just, int32_t *st)
{
    const int32_t span = c->t[c->n - 1u] >= 12 ? 24 : 12, t = c->t[(uint32_t)a[0] % c->n];     /* (ninths: two octaves) */
    *st = t + (int32_t)((uint32_t)a[0] / c->n) * span + a[1] * 12;
    return just ? PURE[mod12((uint32_t)t)] : 0;
}

/* st semitones over a note, kept to the scale. In a scale of seven notes by its place in the chord: a third is the scale's
 * third there, whichever it is, so a chord on any note of it is that note's own chord. In any other, the nearest note */
static int32_t keep(const drone_t *d, int32_t note, int32_t st)
{
    static const uint8_t PLACE_OF[12] = {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
    uint32_t m = d->scale & 0xFFFu, n = 0;
    if (!d->scale_chords)
        return st;
    for (; m; m &= m - 1u)
        n++;
    if (n != 7u || !in_scale(d, note))
        return drone_snap(d, note + st) - note;
    return drone_walk(d, note, (int32_t)PLACE_OF[mod12((uint32_t)(st + 120))] + 7 * ((int32_t)div12((uint32_t)(st + 120)) - 10)) - note;
}
/* a chord's voice over a note, as the scale leaves it: moved, it's a keyboard's semitone again */
static int32_t voice_at(const drone_t *d, int32_t note, const chord_t *c, const int8_t *a, int just, int32_t *st)
{
    const int32_t ct = chord_voice(c, a, just, st), was = *st;
    *st = keep(d, note, was);
    return *st == was ? ct : 0;
}
/* t moved by octaves to within six semitones of home */
static int32_t near(int32_t t, int32_t home)
{
    while (t - home > 6)
        t -= 12;
    while (t - home < -6)
        t += 12;
    return t;
}
int32_t drone_prog_ct(const drone_t *d, uint32_t n, uint32_t i, int32_t ct)
{
    const prog_t *p = &d->prog;
    const uint32_t at = d->ctl.prog_at & 7u;
    const chord_t *h = &CHORD[kind_of(p->chord[at])];
    const int32_t own = d->edit[n].root_ct, home = semis(own), root = drone_snap(d, p->root[at]);
    int32_t st, over;
    if (!p->steps || d->lead == n + 1u)
        return ct;
    if (p->each) {                                          /* a note a drone: the nearest of its own to where it was. Its spread stays */
        over = voice_at(d, root, h, VOICE[way_of(p->voicing)][n], p->just, &st);
        return ct + (near(root + st, home) - home) * 100 + over;
    }
    over = voice_at(d, root, h, VOICE6[way_of(p->voicing)][i], p->just, &st);
    return (near(root, home) + st) * 100 + over + own - home * 100;     /* (a drone's own detune stays) */
}
int drone_prog_valid(const prog_t *p)
{
    uint32_t i;
    if (p->steps > 8u || p->every > 7u || p->glide > 127u || p->voicing >= DRONE_VOICINGS || p->each > 1u || p->just > 1u)
        return 0;
    for (i = 0; i < 8u; i++)
        if (p->root[i] < -24 || p->root[i] > 24 || p->chord[i] >= DRONE_CHORDS || p->strike.depth[i] > 127u || p->strike.decay[i] > 127u
            || (p->strike.loop[i] & 15u) > 8u || p->strike.loop[i] >> 4 > 5u)
            return 0;
    return 1;
}
uint32_t drone_chord_mask_at(const drone_t *d, int32_t note, uint32_t c)
{
    uint32_t i, m = 0;
    int32_t st;
    for (i = 0; i < CHORD[kind_of(c)].n; i++) {
        st = keep(d, note, CHORD[kind_of(c)].t[i]);
        m |= 1u << mod12((uint32_t)(st + 24));
    }
    return m;
}
const char *drone_chord_name_at(const drone_t *d, int32_t note, uint32_t c)
{
    const uint32_t m = drone_chord_mask_at(d, note, c);
    static const struct { uint16_t m; const char *name; } ALSO[] = {      /* what a scale makes that isn't on the list */
        {0x449, "MIN7B5"}, {0x111, "AUG"}, {0x911, "MAJ7#5"}, {0x889, "MINMAJ7"}, {0x249, "DIM7"}, {0x83, "SUSB2"}, {0xC1, "SUS#4"}, {0x41, "FLAT 5TH"},
        {0x44D, "MIN9B5"}, {0x495, "DOM9"}, {0x48B, "MIN7B9"}, {0x44B, "M7B5B9"}, {0x8D, "MIN ADD9"}, {0x8B, "MIN ADDB9"}, {0x461, "QUARTAL"}, {0x841, "QUARTAL"}, {0x4A1, "7 SUS4"}};
    uint32_t i;
    if (m == drone_chord_mask(c))
        return CHORD[kind_of(c)].name;
    for (i = 0; i < DRONE_CHORDS; i++)                      /* what it has become, if that has a name */
        if (m == drone_chord_mask(i))
            return CHORD[i].name;
    for (i = 0; i < sizeof ALSO / sizeof ALSO[0]; i++)
        if (m == ALSO[i].m)
            return ALSO[i].name;
    return "IN SCALE";
}
void drone_snap_all(drone_t *d)
{
    uint32_t n, i;
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        cluster_t *c = &d->edit[n];
        const int32_t was = semis(c->root_ct), now = drone_snap(d, was);
        for (i = 0; i < DRONE_OSCS && !c->spread; i++) {    /* (with a spread, the table's shape stays) */
            osc_param_t *o = &c->osc[i];
            const int32_t st = was + o->offset_st, to = drone_snap(d, st);
            int32_t off = to - now;
            off = off > 24 ? off - 12 : off < -24 ? off + 12 : off;
            o->offset_st = (int8_t)off;
            if (to != st)
                o->fine_ct = 0;
        }
        if (now != was)
            c->root_ct = (int16_t)clamp_ct(now * 100);
    }
}

void drone_glide(drone_t *d, float seconds)
{
    d->morph_k = tau_k(seconds * 0.25f);
    d->morph_steps = (uint32_t)(seconds * DRONE_CTL_HZ) + 1u;
}

void drone_chord_all(drone_t *d, int32_t note, uint32_t chord, uint32_t voicing, int just)
{
    uint32_t n;
    int32_t st, ct;
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        ct = voice_at(d, note, &CHORD[kind_of(chord)], VOICE[way_of(voicing)][n], just, &st);
        ct += (note + st) * 100;
        while (ct > DRONE_ROOT_MAX)
            ct -= 1200;
        while (ct < DRONE_ROOT_MIN)
            ct += 1200;
        d->edit[n].root_ct = (int16_t)ct;
    }
}

void drone_chord_inside(drone_t *d, uint32_t n, int32_t note, uint32_t chord, uint32_t voicing, int just)
{
    cluster_t *c = &d->edit[n % DRONE_CLUSTERS];
    uint32_t i;
    int32_t st, ct;
    c->root_ct = (int16_t)clamp_ct(note * 100);
    d->moves.chords |= (uint8_t)(1u << n % DRONE_CLUSTERS);
    c->spread = 0;                                          /* the table steps aside: the offsets are the chord */
    for (i = 0; i < DRONE_OSCS; i++) {
        ct = voice_at(d, note, &CHORD[kind_of(chord)], VOICE6[way_of(voicing)][i], just, &st);
        while (st > 24)
            st -= 12;
        while (st < -24)
            st += 12;
        c->osc[i].offset_st = (int8_t)st;
        c->osc[i].fine_ct = (int8_t)ct;
    }
}

int drone_chord_out(drone_t *d, uint32_t n, uint32_t spread)
{
    cluster_t *c = &d->edit[n % DRONE_CLUSTERS];
    uint32_t k, i;
    int32_t st, ct;
    const uint8_t mine = (uint8_t)(1u << n % DRONE_CLUSTERS);
    const int known = d->moves.chords & mine;               /* (put there by a scale it may not be any table's) */
    d->moves.chords &= (uint8_t)~mine;
    for (k = 0; k < DRONE_CHORDS * DRONE_VOICINGS * 2u; k++) {      /* only offsets that are a chord's: anyone's own stay */
        for (i = 0; i < DRONE_OSCS; i++) {
            ct = chord_voice(&CHORD[k / (DRONE_VOICINGS * 2u)], VOICE6[k / 2u % DRONE_VOICINGS][i], (int)(k & 1u), &st);
            while (st > 24)
                st -= 12;
            if (c->osc[i].offset_st != st || c->osc[i].fine_ct != ct)
                break;
        }
        if (i < DRONE_OSCS && !known)
            continue;
        for (i = 0; i < DRONE_OSCS; i++)
            c->osc[i].offset_st = c->osc[i].fine_ct = 0;
        if (!c->spread)
            c->spread = (uint8_t)spread;
        return 1;
    }
    return 0;
}

/* ----------------------------------------------------------------- scenes --- */
static void copy(void *to, const void *from, uint32_t n)
{
    uint8_t *a = to;
    const uint8_t *b = from;
    while (n--)
        *a++ = *b++;
}

/* name, master {cutoff reso fold vowel space tension drift motion}, then a cluster a row:
 * root (semitones from C4), table, spread, wave A, wave B, morph, volume, width, cross-FM, latched */
typedef struct {
    char name[12];
    uint8_t m[8], chorus;
    int8_t ring[4];                         /* into clusters 2, 4, 6, 8 */
    int8_t c[DRONE_CLUSTERS][10];
} factory_t;
static const factory_t FACTORY[DRONE_SCENES] = {
    {"SUNRISE", {84, 20, 0, 0, 60, 64, 50, 40}, 50, {0, 0, 0, 0},
     {{-24, 1, 100, 0, 1, 40, 104, 40, 0, 1}, {-12, 0, 70, 2, 5, 60, 88, 100, 0, 1}, {-5, 0, 60, 2, 5, 70, 74, 110, 0, 1},
      {0, 3, 127, 0, 5, 50, 66, 120, 0, 1}, {4, 0, 50, 5, 6, 30, 58, 120, 0, 0}, {7, 0, 50, 5, 6, 40, 58, 120, 0, 0},
      {12, 2, 127, 0, 1, 20, 40, 127, 0, 0}, {14, 0, 60, 0, 6, 64, 44, 127, 0, 0}}},
    {"BUZZ HIVE", {92, 40, 58, 0, 34, 64, 80, 30}, 0, {0, 0, 0, 50},
     {{-24, 0, 110, 2, 3, 30, 104, 90, 0, 1}, {-24, 0, 127, 2, 4, 80, 90, 110, 44, 1}, {-17, 0, 110, 3, 2, 50, 76, 110, 0, 1},
      {-12, 0, 127, 4, 2, 40, 76, 127, 58, 1}, {-5, 5, 90, 2, 3, 20, 56, 110, 0, 0}, {0, 0, 127, 4, 6, 60, 56, 127, 70, 0},
      {7, 0, 127, 3, 4, 50, 46, 127, 0, 0}, {12, 0, 127, 2, 6, 80, 42, 127, 84, 0}}},
    {"CATHEDRAL", {100, 10, 0, 0, 96, 64, 24, 24}, 64, {0, 0, 0, 0},
     {{-36, 1, 127, 5, 5, 0, 108, 20, 0, 1}, {-12, 2, 127, 5, 0, 30, 84, 70, 0, 1}, {-5, 2, 127, 5, 0, 40, 72, 90, 0, 1},
      {0, 2, 127, 5, 0, 60, 64, 110, 0, 1}, {4, 1, 127, 5, 6, 30, 54, 110, 0, 0}, {7, 1, 127, 5, 6, 30, 54, 110, 0, 0},
      {11, 0, 40, 0, 5, 40, 48, 127, 0, 0}, {14, 0, 40, 0, 5, 40, 44, 127, 0, 0}}},
    {"GAMELAN FOG", {96, 24, 0, 0, 84, 64, 36, 70}, 30, {40, 0, 70, 0},
     {{-24, 7, 127, 0, 1, 40, 96, 60, 0, 1}, {-12, 7, 127, 0, 0, 0, 84, 100, 30, 1}, {-5, 7, 127, 0, 1, 60, 70, 110, 0, 1},
      {0, 7, 100, 0, 0, 0, 62, 120, 50, 1}, {2, 7, 90, 1, 5, 40, 52, 120, 0, 0}, {7, 7, 127, 0, 0, 0, 52, 120, 64, 0},
      {9, 7, 80, 0, 1, 60, 46, 127, 0, 0}, {12, 7, 127, 0, 0, 0, 40, 127, 80, 0}}},
    {"SUB TEMPLE", {58, 34, 20, 0, 40, 64, 40, 20}, 0, {0, 0, 0, 0},
     {{-36, 1, 127, 1, 2, 50, 118, 10, 0, 1}, {-24, 6, 127, 1, 3, 40, 100, 50, 24, 1}, {-24, 0, 80, 2, 3, 40, 88, 90, 0, 1},
      {-17, 6, 100, 1, 2, 60, 72, 90, 0, 0}, {-12, 1, 127, 0, 3, 40, 72, 70, 0, 0}, {-12, 0, 90, 2, 4, 50, 66, 120, 40, 0},
      {-5, 0, 90, 2, 1, 40, 54, 120, 0, 0}, {0, 0, 90, 4, 2, 40, 48, 127, 0, 0}}},
    {"VOWEL CHOIR", {106, 16, 0, 64, 70, 64, 64, 50}, 90, {0, 0, 0, 0},
     {{-24, 0, 70, 6, 2, 30, 96, 60, 0, 1}, {-12, 0, 90, 6, 2, 50, 92, 110, 0, 1}, {-5, 0, 90, 6, 2, 50, 82, 110, 0, 1},
      {0, 0, 90, 6, 4, 60, 76, 120, 0, 1}, {3, 0, 90, 6, 4, 60, 66, 120, 0, 1}, {7, 0, 90, 6, 4, 60, 64, 120, 0, 0},
      {10, 0, 90, 6, 0, 30, 54, 127, 0, 0}, {14, 0, 90, 6, 0, 30, 50, 127, 0, 0}}},
    {"RUST BELT", {74, 60, 84, 30, 30, 70, 90, 60}, 0, {0, 80, 0, 60},
     {{-36, 0, 127, 3, 2, 60, 110, 60, 0, 1}, {-24, 5, 127, 3, 4, 50, 92, 100, 72, 1}, {-23, 0, 127, 2, 3, 40, 78, 120, 0, 1},
      {-12, 7, 60, 3, 2, 60, 66, 120, 90, 0}, {-6, 7, 60, 2, 4, 50, 58, 120, 0, 0}, {-1, 0, 127, 4, 3, 40, 54, 127, 96, 0},
      {6, 7, 40, 3, 6, 50, 46, 127, 0, 0}, {11, 0, 127, 2, 4, 60, 40, 127, 100, 0}}},
    {"UNDERTOW", {70, 30, 0, 0, 76, 64, 70, 90}, 74, {0, 0, 40, 0},
     {{-12, 6, 127, 0, 2, 30, 104, 60, 0, 1}, {-5, 6, 127, 1, 5, 40, 90, 100, 0, 1}, {0, 6, 127, 0, 5, 60, 78, 110, 0, 1},
      {3, 6, 127, 1, 2, 30, 70, 120, 20, 1}, {7, 4, 127, 0, 6, 40, 58, 120, 0, 0}, {10, 4, 127, 1, 5, 40, 54, 120, 30, 0},
      {12, 6, 127, 0, 1, 60, 50, 127, 0, 0}, {15, 6, 127, 0, 5, 60, 46, 127, 40, 0}}},
};

/* what 0.1 and 0.2 did with one MOTION knob, as each cluster's own settings: the knob's depth goes into them */
static void motion_from_v1(drone_scene_t *s)
{
    const uint32_t m = s->master.motion;
    uint32_t n;
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        motion_t *t = &s->motion[n];
        t->rate = (uint8_t)(fm_log2f(3.0f + 1.27f * (float)n) * (127.0f / 9.6439f) + 0.5f);     /* 0.03 .. 0.12 Hz */
        t->shape = SHAPE_SINE;
        t->morph = (uint8_t)(m / 2u);
        t->pan = (uint8_t)(m * 7u / 10u);
        t->level = t->pitch = t->fade_in = t->fade_out = 0;
    }
    s->master.motion = 64;
}

/* some factory clusters that move more than drift: {scene, cluster, {rate, shape, morph, pan, level, pitch}} */
static const struct { uint8_t scene, cluster; motion_t m; } MOVE[] = {
    {1, 2, {84, SHAPE_RAMP, 60, 20, 70, 0, 0, 0}},    {1, 3, {70, SHAPE_RANDOM, 90, 50, 0, 0, 0, 0}},
    {3, 1, {58, SHAPE_SINE, 20, 60, 80, 0, 0, 0}},    {3, 3, {63, SHAPE_TRI, 20, 80, 90, 0, 0, 0}},
    {5, 2, {104, SHAPE_SINE, 0, 20, 14, 22, 0, 0}},   {5, 3, {107, SHAPE_SINE, 0, 20, 14, 22, 0, 0}},
    {6, 1, {92, SHAPE_SQUARE, 0, 60, 60, 0, 0, 0}},   {6, 2, {80, SHAPE_RANDOM, 110, 70, 40, 0, 0, 0}},
    {7, 1, {50, SHAPE_SINE, 40, 90, 90, 0, 0, 0}},    {7, 2, {46, SHAPE_SINE, 40, 90, 90, 0, 0, 0}},
};

/* how each factory scene comes, goes and echoes: {fade in, fade out, echo time} */
static const uint8_t ROOM[DRONE_SCENES][5] =   /* and its reverb: {mix, decay, shimmer, kind, tone} */
    {{52, 70, 0, 0, 60}, {24, 40, 0, 0, 70}, {70, 96, 44, SHIM_OCTAVE, 70}, {64, 88, 40, SHIM_FIFTH, 60}, {34, 62, 0, 0, 50},
     {60, 84, 46, SHIM_OCT_FIFTH, 74}, {26, 48, 0, 0, 60}, {74, 104, 40, SHIM_DOWN, 44}};
static const uint8_t SWEEP[DRONE_SCENES][6] =  /* and its sweep: {rate, to cutoff, resonance, fold, vowel, shape} */
    {{30, 26, 24, 0, 0, SHAPE_SINE}, {44, 30, 40, 24, 0, SHAPE_TRI}, {26, 22, 20, 0, 0, SHAPE_SINE}, {34, 24, 30, 0, 0, SHAPE_SINE},
     {32, 34, 40, 14, 0, SHAPE_SINE}, {38, 16, 16, 0, 44, SHAPE_TRI}, {50, 44, 50, 30, 20, SHAPE_RANDOM}, {24, 40, 36, 0, 0, SHAPE_SINE}};
static const uint8_t FEEL[DRONE_SCENES][3] = {{7, 7, 0}, {4, 5, 70}, {7, 8, 127}, {6, 8, 110}, {6, 7, 0}, {6, 7, 104}, {3, 4, 62}, {8, 9, 120}};

/* moves_t in a scene: a byte in each of the first eleven oscillators' spare one */
static void moves_put(drone_scene_t *s, const moves_t *m)
{
    uint32_t i;
    for (i = 0; i < DRONE_CLUSTERS * DRONE_OSCS; i++)
        s->cluster[i / DRONE_OSCS].osc[i % DRONE_OSCS].rsv = i < DRONE_MOVES ? ((const uint8_t *)m)[i] : 0;
}
static void moves_get(moves_t *m, const drone_scene_t *s)
{
    uint32_t i;
    for (i = 0; i < DRONE_MOVES; i++)
        ((uint8_t *)m)[i] = s->cluster[i / DRONE_OSCS].osc[i % DRONE_OSCS].rsv;
}

void drone_scene_factory(uint32_t i, drone_scene_t *s)
{
    const factory_t *f = &FACTORY[i % DRONE_SCENES];
    uint32_t n, q;
    s->version = DRONE_SCENE_VERSION;
    s->extra.chorus = f->chorus;
    s->extra.grain = 0;
    s->extra.echo = FEEL[i % DRONE_SCENES][2];
    copy(&s->room, ROOM[i % DRONE_SCENES], 5);
    s->room.rsv[0] = s->room.rsv[1] = s->room.rsv[2] = 0;
    copy(s->name, f->name, sizeof s->name);
    copy(&s->master, f->m, sizeof s->master);
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        const int8_t *c = f->c[n];
        cluster_t *t = &s->cluster[n];
        t->root_ct = (int16_t)(c[0] * 100);
        t->table = (uint8_t)c[1], t->spread = (uint8_t)c[2];
        t->wave_a = (uint8_t)c[3], t->wave_b = (uint8_t)c[4], t->morph = (uint8_t)c[5];
        t->vol = (uint8_t)c[6], t->width = (uint8_t)c[7], t->xfm = (uint8_t)c[8], t->on = (uint8_t)c[9];
        t->ring = (uint8_t)(n & 1u ? f->ring[n / 2u] : 0);
        for (q = 0; q < DRONE_OSCS; q++) {
            osc_param_t *o = &t->osc[q];
            o->offset_st = o->fine_ct = o->pan = 0;
            o->vol = 100;
            o->wave = WAVE_CLUSTER;
            o->rsv = 0;
        }
    }
    {
        moves_t v;
        for (n = 0; n < sizeof v; n++)
            ((uint8_t *)&v)[n] = 0;
        copy(&v.rate, SWEEP[i % DRONE_SCENES], 6);
        moves_put(s, &v);
    }
    motion_from_v1(s);
    for (n = 0; n < sizeof MOVE / sizeof MOVE[0]; n++)
        if (MOVE[n].scene == i % DRONE_SCENES)
            s->motion[MOVE[n].cluster] = MOVE[n].m;
    for (n = 0; n < DRONE_CLUSTERS; n++) {
        s->motion[n].fade_in = FEEL[i % DRONE_SCENES][0];
        s->motion[n].fade_out = FEEL[i % DRONE_SCENES][1];
    }
}

int drone_scene_upgrade(const void *old, uint32_t size, drone_scene_t *s)
{
    uint8_t *room = (uint8_t *)&s->room;
    uint32_t i;
    copy(s, old, size);
    for (i = 0; i < sizeof s->room; i++)
        room[i] = 0;                                        /* no reverb, as it was */
    if (s->version != (size == DRONE_SCENE_V1_SIZE ? 1u : 2u) || s->master.motion > 127u)
        return 0;
    if (s->version == 1u)
        motion_from_v1(s);
    s->version = DRONE_SCENE_VERSION;
    return drone_scene_valid(s);
}

int drone_scene_valid(const drone_scene_t *s)
{
    const uint8_t *m = &s->master.cutoff;
    uint32_t i, q;
    if (s->version != DRONE_SCENE_VERSION || s->name[sizeof s->name - 1u])
        return 0;
    if (s->extra.chorus > 127u || s->extra.grain > 127u || s->extra.echo > 127u)
        return 0;
    {
        moves_t v;
        const uint8_t *b = (const uint8_t *)&v;
        moves_get(&v, s);
        for (i = 0; i < 11u; i++)
            if (b[i] > 127u)
                return 0;
        if (v.kind >= DRONE_GAPS || v.shape >= DRONE_SHAPES || v.smooth > 127u || v.steps > 8u || v.every > 5u)
            return 0;
        for (i = 0; i < 32u; i++) {
            const int32_t most = i < 24u ? 64 : DRONE_LANE_NOTES, at = v.lane[i / 8u][i % 8u];
            if (at < -most || at > most)
                return 0;
        }
    }
    if (s->room.mix > 127u || s->room.decay > 127u || s->room.shimmer > 127u || s->room.kind >= DRONE_SHIMS || s->room.tone > 127u)
        return 0;
    for (i = 0; i < 8u; i++)
        if (m[i] > 127u)
            return 0;
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        const cluster_t *c = &s->cluster[i];
        const motion_t *t = &s->motion[i];
        if (t->rate > 127u || t->shape >= DRONE_SHAPES || t->morph > 127u || t->pan > 127u || t->level > 127u || t->pitch > 127u || t->fade_in > DRONE_FADES
            || t->fade_out > DRONE_FADES)
            return 0;
        if (c->root_ct < DRONE_ROOT_MIN || c->root_ct > DRONE_ROOT_MAX || c->table >= SPREAD_TABLE_COUNT || c->spread > 127u
            || c->wave_a >= DRONE_WAVES || c->wave_b >= DRONE_WAVES || c->morph > 127u || c->vol > 127u || c->width > 127u
            || c->xfm > 127u || c->ring > 127u || c->on > 1u)
            return 0;
        for (q = 0; q < DRONE_OSCS; q++) {
            const osc_param_t *o = &c->osc[q];
            if (o->offset_st < -24 || o->offset_st > 24 || o->fine_ct < -50 || o->fine_ct > 50 || o->vol > 127u
                || o->pan < -64 || o->pan > 63 || (o->wave >= DRONE_WAVES && o->wave != WAVE_CLUSTER))
                return 0;
        }
    }
    return 1;
}

void drone_scene_capture(const drone_t *d, drone_scene_t *s)
{
    s->version = DRONE_SCENE_VERSION;
    copy(&s->master, &d->master, sizeof s->master);
    s->extra = d->extra;
    s->room = d->room;
    copy(s->motion, d->motion, sizeof s->motion);
    copy(s->cluster, d->edit, sizeof s->cluster);
    moves_put(s, &d->moves);
}

void drone_scene_recall(drone_t *d, const drone_scene_t *s, float seconds)
{
    copy(d->edit, s->cluster, sizeof d->edit);
    copy(&d->master, &s->master, sizeof d->master);
    d->extra = s->extra;
    d->room = s->room;
    moves_get(&d->moves, s);
    copy(d->motion, s->motion, sizeof d->motion);
    d->blend = 0;
    drone_glide(d, seconds);                                /* `seconds` is four time constants: 98 % there */
}

void drone_scene_blend(drone_t *d, const drone_scene_t *b)
{
    copy(d->other, b->cluster, sizeof d->other);
    copy(&d->other_master, &b->master, sizeof d->other_master);
    d->other_extra = b->extra;
    d->other_room = b->room;
    moves_get(&d->other_moves, b);
    copy(d->other_motion, b->motion, sizeof d->other_motion);
    d->blend = 64;
}

void drone_mutate(drone_t *d)
{
    static const int8_t TO[8] = {-12, -5, 0, 0, 3, 4, 7, 12};
    static uint32_t r = 0x1234567u;
    uint32_t tries, any = 0;
    for (tries = 0; tries < DRONE_CLUSTERS; tries++)
        any |= d->edit[tries].on;
    for (tries = 0; tries < 64u; tries++) {                 /* (of a drone that sounds, and not to the note it has: it's to be heard) */
        r = r * 1664525u + 1013904223u + d->ctl.seq;
        {
            cluster_t *c = &d->edit[(r >> 13) % DRONE_CLUSTERS];
            osc_param_t *o = &c->osc[1u + (r >> 21) % (DRONE_OSCS - 1u)];
            const int32_t root = semis(c->root_ct), st = drone_snap(d, root + TO[(r >> 27) & 7u]) - root;
            if (st != o->offset_st && (c->on || !any)) {
                o->offset_st = (int8_t)st;
                return;
            }
        }
    }
}

void drone_init(drone_t *d, drone_mem_t *mem)
{
    static int16_t shift[ROOM_SHIFT];                       /* (not in the pool, which is nearly full: one engine at a time shimmers) */
    drone_scene_t s;
    uint8_t *p = (uint8_t *)d;
    uint32_t i;
    for (i = 0; i < sizeof *d; i++)
        p[i] = 0;
    d->mem = mem;
    d->shift = shift;
    for (i = 0; i < ROOM_SHIFT; i++)
        shift[i] = 0;
    build_tables(mem);
    drone_mailbox_init(&d->mail);
    d->ctl.rng = 0x2545F491u;
    drone_scene_factory(0, &s);
    drone_scene_recall(d, &s, 0.0f);
    copy(d->other, d->edit, sizeof d->other);
    copy(&d->other_master, &d->master, sizeof d->other_master);
    d->other_extra = d->extra;
    d->other_room = d->room;
    d->other_moves = d->moves;
    copy(d->other_motion, d->motion, sizeof d->other_motion);
    for (i = 0; i < DRONE_CLUSTERS; i++) {
        d->edit[i].on = d->other[i].on = 0;                 /* it starts silent */
        d->ctl.lfo[i] = i * 0x1D000000u;
    }
    for (i = 0; i < DRONE_NOSC; i++) {
        float v, pan;
        osc_aim(&d->edit[i / DRONE_OSCS], i % DRONE_OSCS, 1.0f, &d->ctl.oct[i], &v, &pan);
        d->osc[i].phase = i * 0x9E3779B9u;                  /* scattered: 48 oscillators never start in step */
        d->ctl.drift[i] = d->ctl.drift_to[i] = rnd(&d->ctl);
    }
    d->master.cutoff = s.master.cutoff;
    drone_set_release(d, 0.8f);
    drone_set_lead(d, 0.0f, 0.5f);
    d->ctl.under = 1.0f;
    d->scale = 0xFFFu;
    d->fx.time = 300.0f * DRONE_SR * 0.001f;
    for (i = 0; i < 4u; i++)
        drone_control_tick(d);                              /* two whole frames: the first claim finds one */
}
