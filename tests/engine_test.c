/* SPDX-License-Identifier: MPL-2.0 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "drone_engine.h"
static drone_t d, e;
static drone_mem_t md, me;
static int fails;
static void ok(int c, const char *w) { printf("  %s %s\n", c ? "ok  " : "FAIL", w); fails += !c; }
static double t_ms;
static void block(drone_t *x, int32_t *lr, int two)
{
    drone_block_begin(x);
    if (two) {
        drone_render_pairs(x, 0, DRONE_PAIRS - DRONE_CPU1_PAIRS, &x->share[0]);
        drone_render_pairs(x, DRONE_PAIRS - DRONE_CPU1_PAIRS, DRONE_PAIRS, &x->share[1]);
    } else {
        memset(&x->share[1], 0, sizeof x->share[1]);
        drone_render_pairs(x, 0, DRONE_PAIRS, &x->share[0]);
    }
    drone_block_finish(x, lr, 1.0f);
}
static void run(drone_t *x, double sec, float *out, double *peak, double *rms)
{
    static int32_t lr[2 * DRONE_BLOCK];
    double p = 0, s = 0; long n = (long)(sec * DRONE_SR / DRONE_BLOCK), i; int k;
    for (i = 0; i < n; i++) {
        for (t_ms += DRONE_BLOCK * 1000.0 / DRONE_SR; t_ms >= 1.0; t_ms -= 1.0) drone_control_tick(x);
        block(x, lr, 1);
        for (k = 0; k < 256; k++) { double v = lr[k] / 8388607.0; if (fabs(v) > p) p = fabs(v); s += v * v; if (out) out[i * 256 + k] = (float)v; }
    }
    if (peak) *peak = p;
    if (rms) *rms = sqrt(s / (n * 256.0));
}
static void wav(const char *f, const float *x, long n)
{
    FILE *o = fopen(f, "wb"); uint32_t h[11] = {0x46464952, 36 + n * 2, 0x45564157, 0x20746d66, 16, 0x20001, 44118, 44118 * 4, 0x100004, 0x61746164, n * 2}; long i;
    fwrite(h, 4, 11, o); for (i = 0; i < n; i++) { int16_t s = (int16_t)(x[i] * 32767); fwrite(&s, 2, 1, o); } fclose(o);
}
int main(int argc, char **argv)
{
    static const double R[8][6] = {{0}, {.5, .25, 1, 0, 1.5, 2}, {1, 2, 3, 4, 5, 6}, {1, .5, 1.25, 1.5, 1.875, 2.25}, {1, .75, 1.2, 1.5, 1.75, 2},
        {1, 2. / 3, 1.5, 1.125, 27. / 16, 81. / 64}, {1, .5, 1. / 3, .25, .4, 4. / 7}, {1, sqrt(2), sqrt(3), sqrt(5), M_E, M_PI}};
    double worst = 0, pk, rms; int i, j; char b[160];
    drone_scene_t s, s2;
    static int32_t a1[256], a2[256];
    for (i = 1; i < 8; i++) for (j = 0; j < 6; j++) if (R[i][j] > 0) worst = fmax(worst, fabs(log2(R[i][j]) - kSpreadTables[i][j]) * 1200);
    sprintf(b, "spread tables against their ratios: worst %.3f cents", worst); ok(worst < 0.02, b);
    drone_init(&d, &md);
    run(&d, 1, 0, &pk, 0); ok(pk < 1e-6, "silent at the start");

    /* pitch: every root, no drift; the increment against exact maths, and the phase accumulator's own count */
    drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); memset(&s.extra, 0, sizeof s.extra); memset(&s.room, 0, sizeof s.room); memset(s.motion, 0, sizeof s.motion); s.master.tension = 64; s.master.cutoff = 127;
    worst = 0;
    for (i = -48; i <= 36; i += 7) {
        for (j = 0; j < 8; j++) { s.cluster[j].root_ct = i * 100; s.cluster[j].spread = 127; s.cluster[j].table = j; s.cluster[j].on = 1; }
        drone_scene_recall(&d, &s, 0); run(&d, 1.5, 0, 0, 0);
        for (j = 0; j < 48; j++) { double hz = 261.625565 * pow(2, i / 12.0 + kSpreadTables[j / 6][j % 6]), got = d.osc[j].inc * (double)DRONE_SR / 4294967296.0;
            if (hz < 8000) worst = fmax(worst, fabs(1200 * log2(got / hz))); }
    }
    sprintf(b, "pitch over 7 octaves, all tables: worst %.3f cents", worst); ok(worst < 0.1, b);

    /* two shares give what one core gives, to the bit; with cross-FM, morph, swaps */
    drone_init(&d, &md); drone_init(&e, &me);
    drone_scene_factory(6, &s); for (j = 0; j < 8; j++) s.cluster[j].on = 1;
    drone_scene_recall(&d, &s, 1); drone_scene_recall(&e, &s, 1);
    { int same = 1; long n; for (n = 0; n < 700; n++) { for (j = 0; j < 3; j++) { drone_control_tick(&d); drone_control_tick(&e); }
        if (n == 300) { drone_scene_factory(1, &s2); drone_scene_recall(&d, &s2, 1); drone_scene_recall(&e, &s2, 1); }
        block(&d, a1, 1); block(&e, a2, 0); same &= !memcmp(a1, a2, sizeof a1); }
      ok(same, "two cores' shares and one core's: the same samples"); }

    /* aliasing: a saw at 3.5 kHz, all energy off its harmonics */
    drone_init(&d, &md); drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); memset(&s.extra, 0, sizeof s.extra); memset(&s.room, 0, sizeof s.room); memset(s.motion, 0, sizeof s.motion); s.master.tension = 64; s.master.cutoff = 127;
    for (j = 0; j < 8; j++) s.cluster[j].on = 0;
    s.cluster[0].on = 1; s.cluster[0].root_ct = 3600; s.cluster[0].spread = 0; s.cluster[0].wave_a = s.cluster[0].wave_b = WAVE_SAW; s.cluster[0].width = 0;
    for (j = 1; j < 6; j++) s.cluster[0].osc[j].vol = 0;
    drone_scene_recall(&d, &s, 0); run(&d, 5, 0, 0, 0);
    { static float x[2 * 44160]; double f0 = d.osc[0].inc * (double)DRONE_SR / 4294967296.0, tot = 0, har = 0; long n = 44032, k; int h; run(&d, 1.0, x, 0, 0);
      int pass;
      for (k = 0; k < n; k++) tot += x[2 * k] * x[2 * k];
      for (pass = 0; pass < 4; pass++)      /* fit each harmonic and take it away; again, for what leaked between them */
          for (h = 0; h * f0 < 22000; h++) { double c = 0, q = 0, w = 2 * M_PI * h * f0 / DRONE_SR, g = h ? 2.0 / n : 1.0 / n;
              for (k = 0; k < n; k++) { c += x[2 * k] * cos(w * k); q += x[2 * k] * sin(w * k); }
              for (k = 0; k < n; k++) x[2 * k] -= (float)(g * (c * cos(w * k) + q * sin(w * k))); }
      for (k = 0; k < n; k++) har += x[2 * k] * x[2 * k];
      { double db = 10 * log10(fmax(har, 1e-12) / tot); sprintf(b, "a saw at 2.1 kHz: everything but its harmonics %.0f dB down", -db); ok(db < -55, b); } }

    /* every scene: sounds, doesn't clip, and a WAV to listen to */
    for (i = 0; i < 8; i++) {
        float *x = malloc(sizeof *x * 2 * 44200 * 8); double st = 0; long k, n = 2 * 44032L * 6;
        drone_init(&d, &md); drone_scene_factory(i, &s); drone_scene_recall(&d, &s, 0.1f); run(&d, 6.0, x, &pk, &rms);
        for (k = 88000; k + 2 < n; k++) st = fmax(st, fabs(x[k + 2] - 2 * x[k] + (k >= 2 ? x[k - 2] : 0)));
        sprintf(b, "%-12s peak %5.1f dB, rms %5.1f dB", s.name, 20 * log10(pk), 20 * log10(rms)); ok(pk < 0.95 && rms > 0.03, b);
        if (argc > 1) { char f[200]; sprintf(f, "%s/scene%d.wav", argv[1], i + 1); wav(f, x, n); }
        free(x);
    }
    /* solo: one oscillator, its cluster latched or not */
    drone_init(&d, &md); drone_scene_factory(1, &s); for (j = 0; j < 8; j++) s.cluster[j].on = j < 2; drone_scene_recall(&d, &s, 0.1f); run(&d, 2, 0, 0, 0);
    d.solo = 1 + 6 * 4 + 2; run(&d, 1.5, 0, 0, &rms); { int n = 0; for (j = 0; j < 48; j++) n += d.frame->osc[j].gl > 8 || d.frame->osc[j].gr > 8; ok(n == 1 && d.frame->osc[26].gl > 100 && rms > 0.002, "solo: one oscillator of the 48, its cluster not latched"); }
    d.solo = 0; run(&d, 3, 0, 0, 0); { int n = 0; for (j = 0; j < 48; j++) n += d.frame->osc[j].gl > 8 || d.frame->osc[j].gr > 8; ok(n == 12, "solo let go: the two latched clusters again"); }
    /* the freeze: every grain size and place; it holds with everything else silent, and lets go */
    for (i = 0; i < 4; i++) {
        drone_init(&d, &md); drone_scene_factory(2, &s); s.extra.grain = i * 42; drone_scene_recall(&d, &s, 0.1f); run(&d, 3, 0, 0, 0);
        d.punch[PUNCH_FREEZE] = 48 + i * 26; run(&d, 0.5, 0, 0, 0); for (j = 0; j < 8; j++) d.edit[j].on = 0;
        run(&d, 6, 0, 0, 0); run(&d, 1, 0, &pk, &rms); { double held = rms; d.punch[PUNCH_FREEZE] = 0; run(&d, 9, 0, 0, 0); run(&d, 1, 0, 0, &rms);
        sprintf(b, "freeze, %3.0f ms grains: holds at %.0f dB, then gone", 2000 * d.frame->master.grain / DRONE_SR, 20 * log10(held)); ok(held > 0.02 && pk < 0.95 && rms < 0.002, b); }
    }
    /* chorus and ring mod do something, and stay in range */
    for (i = 0; i < 2; i++) { double r0, p0; static float x0[88200], x1[88200]; double df = 0; drone_init(&d, &md); drone_init(&e, &me); drone_scene_factory(1, &s); s.extra.chorus = 0; memset(&s.master.drift, 0, 2); memset(s.motion, 0, sizeof s.motion); for (j = 0; j < 8; j++) s.cluster[j].ring = 0;
        drone_scene_recall(&d, &s, 0); if (i) s.cluster[1].ring = 127; else s.extra.chorus = 127; drone_scene_recall(&e, &s, 0); t_ms = 0; run(&d, 1.5, 0, 0, 0); run(&d, 0.9, x0, &p0, &r0); t_ms = 0; run(&e, 1.5, 0, 0, 0); run(&e, 0.9, x1, &pk, &rms);
        for (j = 0; j < 79000; j++) df += (x0[j] - x1[j]) * (x0[j] - x1[j]);
        df = sqrt(df / 79000);
        sprintf(b, "%s: %.1f dB louder, %.0f%% of the sound changed", i ? "ring mod" : "chorus", 20 * log10(rms / r0), 100 * df / r0); ok(fabs(20 * log10(rms / r0)) < 3 && df / r0 > 0.1 && pk < 0.95, b); }
    /* movement: each depth does its own thing */
    for (i = 0; i < 4; i++) { static const char *W[4] = {"morph", "pan", "level", "pitch"}; int lo = 1 << 30, hi = 0, v; long nn; drone_init(&d, &md); drone_scene_factory(0, &s); memset(s.motion, 0, sizeof s.motion); s.master.drift = 0; s.master.motion = 64;
        s.motion[0].rate = 100; (&s.motion[0].morph)[i] = 127; s.cluster[0].morph = 64; drone_scene_recall(&d, &s, 0); run(&d, 3, 0, 0, 0);
        for (nn = 0; nn < 1200; nn++) { static int32_t lr[256]; for (t_ms += 2.9014; t_ms >= 1; t_ms -= 1) drone_control_tick(&d); block(&d, lr, 1); v = i == 0 ? d.frame->cluster[0].morph : i == 3 ? (int)(d.frame->osc[0].inc >> 4) : i == 1 ? d.frame->osc[0].gl : d.frame->osc[0].gl + d.frame->osc[0].gr; if (v < lo) lo = v; if (v > hi) hi = v; }
        sprintf(b, "motion to %s: %d .. %d", W[i], lo, hi); ok(i == 3 ? fabs(1200 * log2((double)hi / lo) - 400) < 25 : lo < hi / 8, b); }
    /* chords: every one, every voicing, both ways, checked note by note */
    { int bad = 0, v, q, ju; for (i = 0; i < (int)DRONE_CHORDS; i++) for (v = 0; v < DRONE_VOICINGS; v++) for (ju = 0; ju < 2; ju++) for (q = -7; q < 20; q++) {
        uint32_t m = drone_chord_mask(i), got = 0, in = 0; drone_chord_all(&d, q, i, v, ju); drone_chord_inside(&d, 4, q, i, v, ju);
        for (j = 0; j < 8; j++) { int ct = j == 4 ? q * 100 : d.edit[j].root_ct, near = (int)floor((ct + 50) / 100.0), k = ((near - q) % 12 + 12) % 12; bad += !(m >> k & 1) || abs(ct - near * 100) > (ju ? 18 : 0); got |= 1u << k; }
        for (j = 0; j < 6; j++) { int k = ((d.edit[4].osc[j].offset_st) % 12 + 12) % 12; bad += !(m >> k & 1) || abs(d.edit[4].osc[j].offset_st) > 24; in |= 1u << k; }
        bad += in != m || d.edit[4].spread;
        bad += !drone_chord_out(&d, 4, 77) || d.edit[4].spread != 77; for (j = 0; j < 6; j++) bad += d.edit[4].osc[j].offset_st || d.edit[4].osc[j].fine_ct;
        d.edit[4].osc[2].offset_st = 5; bad += drone_chord_out(&d, 4, 9) || d.edit[4].osc[2].offset_st != 5; d.edit[4].osc[2].offset_st = 0; }
      sprintf(b, "14 chords x 3 voicings x 27 roots, equal and pure: %d wrong notes", bad); ok(!bad, b); }
    /* a scene saved by 0.2 */
    { uint8_t old[DRONE_SCENE_V1_SIZE]; drone_scene_factory(3, &s); memcpy(old, &s, sizeof old); old[0] = 1; old[16 + 7] = 80; ok(drone_scene_upgrade(old, sizeof old, &s2) && s2.motion[0].morph == 40 && s2.motion[7].pan == 56 && s2.master.motion == 64 && !memcmp(s2.cluster, s.cluster, sizeof s.cluster), "a scene saved by 0.2 reads in, its movement kept"); old[0] = 7; ok(!drone_scene_upgrade(old, sizeof old, &s2), "a broken one is refused"); }
    /* fades: the time to 98 %, in and out; and as it was where nothing is set */
    { static const int V[4] = {0, 2, 7, 9}; for (i = 0; i < 4; i++) for (j = 0; j < 2; j++) { long nn = 0; double sec, want; drone_init(&d, &md); d.motion[0].fade_in = d.motion[0].fade_out = V[i]; d.edit[0].on = 1; if (j) { for (nn = 0; nn < 100000; nn++) drone_control_tick(&d); d.edit[0].on = 0; }
        for (nn = 0; nn < 400000 && (j ? d.ctl.gate[0] > 0.0183f : d.ctl.gate[0] < 0.9817f); nn++) drone_control_tick(&d);
        sec = nn / 1000.0; want = drone_fade_s(V[i], j); sprintf(b, "fade %s of %.1f s: %.2f s", j ? "out" : "in", want, sec); ok(fabs(sec / want - 1) < 0.08, b); } }
    /* the reverb: its decay by its own clock; level kept however long; every shimmer at its worst ends, and is at its pitches */
    for (i = 0; i < 3; i++) { static const int V[3] = {40, 68, 100}; double r1, r2; drone_scene_factory(1, &s); memset(&s.extra, 0, sizeof s.extra); memset(&s.master, 0, sizeof s.master); s.master.tension = 64; s.master.cutoff = 127; memset(s.motion, 0, sizeof s.motion); memset(&s.room, 0, sizeof s.room);
        for (j = 0; j < 8; j++) { s.motion[j].fade_out = 1; }
        s.room.mix = 127; s.room.decay = V[i]; s.room.tone = 127; s.cluster[0].root_ct = -1200; drone_init(&d, &md); drone_scene_recall(&d, &s, 0); t_ms = 0; run(&d, 6, 0, 0, 0); for (j = 0; j < 8; j++) d.edit[j].on = 0;
        { double sec = drone_decay_s(V[i]), got; run(&d, 0.3 + sec * 0.1, 0, 0, 0); run(&d, 0.2, 0, 0, &r1); run(&d, sec * 0.4 - 0.2, 0, 0, 0); run(&d, 0.2, 0, 0, &r2); got = sec * 0.4 * 60 / (20 * log10(r1 / r2)); sprintf(b, "reverb set to %.1f s: 60 dB in %.1f", sec, got); ok(got > sec * 0.55 && got < sec * 1.25, b); } }
    for (i = 0; i < DRONE_SHIMS; i++) { static float x[2 * 45000]; static const double UP[DRONE_SHIMS] = {2, 1.5, 3, 4, .5, .5}; double p1, r1, r2, c = 0, q = 0, c0 = 0, q0 = 0; long k; drone_init(&d, &md); drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); s.master.tension = 64; s.master.cutoff = 127; memset(&s.extra, 0, sizeof s.extra); memset(s.motion, 0, sizeof s.motion);
        for (j = 0; j < 8; j++) { s.cluster[j].on = j == 0; s.cluster[j].spread = 0; s.cluster[j].morph = 0; s.cluster[j].wave_a = WAVE_SINE; s.cluster[j].root_ct = 0; s.motion[j].fade_out = 1; } s.room.mix = 127; s.room.decay = 100; s.room.shimmer = 127; s.room.kind = i; s.room.tone = 127;
        drone_scene_recall(&d, &s, 0); t_ms = 0; run(&d, 10, 0, 0, 0); run(&d, 1, x, 0, 0);
        { double top = 0, base = 0, df; for (df = -6; df <= 6; df += .5) { double f = 261.6256 * UP[i] + df; c = q = 0; for (k = 0; k < 44000; k++) { double w = .5 - .5 * cos(2 * M_PI * k / 44000); c += w * x[2 * k] * cos(2 * M_PI * f * k / DRONE_SR); q += w * x[2 * k] * sin(2 * M_PI * f * k / DRONE_SR); } top = fmax(top, hypot(c, q)); }
          for (df = 25; df <= 45; df += 1) { double f = 261.6256 * UP[i] * 1.06 + df; c0 = q0 = 0; for (k = 0; k < 44000; k++) { double w = .5 - .5 * cos(2 * M_PI * k / 44000); c0 += w * x[2 * k] * cos(2 * M_PI * f * k / DRONE_SR); q0 += w * x[2 * k] * sin(2 * M_PI * f * k / DRONE_SR); } base = fmax(base, hypot(c0, q0)); }
          sprintf(b, "shimmer %-9s at x%.2f: %.0f dB over what's beside it", drone_shim_name(i), UP[i], 20 * log10(top / base)); ok(top > base * 4, b); }
        d.room.decay = 127; drone_scene_factory(2, &s); s.room = d.room; for (j = 0; j < 8; j++) { s.cluster[j].on = 1; s.motion[j].fade_out = 1; } s.master.space = 127; drone_scene_recall(&d, &s, 0); run(&d, 40, 0, &p1, 0); for (j = 0; j < 8; j++) d.edit[j].on = 0; d.master.space = 0; run(&d, 20, 0, 0, 0); run(&d, 1, 0, 0, &r1); run(&d, 25, 0, 0, 0); run(&d, 1, 0, 0, &r2);
        sprintf(b, "  at its worst: peak %.2f, then %.0f dB, 27 s on %.0f dB", p1, 20 * log10(r1 + 1e-9), 20 * log10(r2 + 1e-9)); ok(p1 < 0.95 && r2 < r1 * 0.2, b); }
    { double r1; d.punch[PUNCH_PANIC] = 127; run(&d, 0.1, 0, 0, 0); d.punch[PUNCH_PANIC] = 0; run(&d, 3, 0, 0, 0); run(&d, 0.5, 0, 0, &r1); sprintf(b, "PANIC lets the reverb out: %.0f dB after 3 s", 20 * log10(r1 + 1e-9)); ok(r1 < 0.001, b); }
    { uint8_t old[DRONE_SCENE_V2_SIZE]; drone_scene_factory(5, &s); memcpy(old, &s, sizeof old); old[0] = 2; ok(drone_scene_upgrade(old, sizeof old, &s2) && s2.room.mix == 0 && !memcmp(s2.motion, s.motion, sizeof s.motion) && !memcmp(s2.cluster, s.cluster, sizeof s.cluster), "a scene from before the reverb reads as it was, without one"); }
    /* the gaps: which drones are down; no click; by themselves at their speed, and with a MIDI clock on its beat */
    ok(drone_gap_down(GAP_UP, 4, 3) == 2 && drone_gap_down(GAP_DOWN, 0, 3) == 4 && drone_gap_down(GAP_UP_DOWN, 3, 3) == 2 && drone_gap_down(GAP_ODD_EVEN, 1, 4) == 10 && drone_gap_down(GAP_PUMP, 9, 5) == 31 && drone_gap_down(GAP_SOLO, 1, 4) == 13 && !drone_gap_down(GAP_UP, 3, 0), "the gaps' patterns");
    { int bad = 0; for (i = 0; i < 500; i++) for (j = 1; j < 9; j++) { uint32_t m = drone_gap_down(GAP_RANDOM, i, j); bad += !m || m >> j || (m & (m - 1)); } ok(!bad, "the random one: always one of them"); }
    { static float x[2 * 45000]; double step[2], low = 1, r[40]; long k; int g; for (g = 0; g < 2; g++) { drone_init(&d, &md); drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); s.master.tension = 64; s.master.cutoff = 127; memset(&s.extra, 0, sizeof s.extra); memset(&s.room, 0, sizeof s.room); memset(s.motion, 0, sizeof s.motion);
        for (j = 0; j < 8; j++) { s.cluster[j].on = j == 0; s.cluster[j].spread = 0; s.cluster[j].morph = 0; s.cluster[j].wave_a = WAVE_SINE; s.cluster[j].root_ct = -1200; } drone_scene_recall(&d, &s, 0); memset(&d.moves, 0, sizeof d.moves); d.moves.gap = g ? 127 : 0; d.moves.kind = GAP_PUMP; d.moves.speed = 80; t_ms = 0; run(&d, 3, 0, 0, 0); run(&d, 1, x, 0, 0);
        step[g] = 0; for (k = 2; k < 44000; k++) step[g] = fmax(step[g], fabs(x[2 * k] - 2 * x[2 * k - 2] + x[2 * k - 4])); }
        for (i = 0; i < 40; i++) { r[i] = 0; for (k = 0; k < 1100; k++) r[i] = fmax(r[i], fabs(x[2 * (i * 1100 + k)])); low = fmin(low, r[i]); }
        sprintf(b, "a full gap: down to %.4f, its edge %.1f times the sine's own bend", low, step[1] / step[0]); ok(low < 0.002 && step[1] < step[0] * 12, b); }
    { uint32_t s0, ms, n = 0; double t = 0; drone_init(&d, &md); d.moves.gap = 127; d.moves.speed = 5 << 4; for (ms = 0; ms < 4000; ms++) { while (t <= ms) { if (!n) drone_clock(&d, 0xFA); drone_clock(&d, 0xF8); n++; t += 60000.0 / 120 / 24; } drone_control_tick(&d); } s0 = d.ctl.step;
        for (; ms < 8000; ms++) { while (t <= ms) { drone_clock(&d, 0xF8); n++; t += 60000.0 / 120 / 24; } drone_control_tick(&d); } sprintf(b, "a MIDI clock at 120: %u eighths in 4 s", d.ctl.step - s0); ok(d.ctl.step - s0 == 16 && d.ctl.clk_on, b);
        for (ms = 0; ms < 1500; ms++) drone_control_tick(&d);
        s0 = d.ctl.step;
        for (ms = 0; ms < 10000; ms++) drone_control_tick(&d);
        sprintf(b, "it stops: %u steps in 10 s of its own, set to %.0f a minute", d.ctl.step - s0, drone_steps_min(80)); ok(!d.ctl.clk_on && fabs((d.ctl.step - s0) * 6 - drone_steps_min(80)) < 7, b); }
    { float lo = 9, hi = 0, klo = 9, khi = 0; drone_init(&d, &md); d.master.cutoff = 64; d.master.reso = 64; d.master.motion = 64; memset(&d.moves, 0, sizeof d.moves); d.moves.rate = 80; d.moves.to[0] = d.moves.to[1] = 64; for (i = 0; i < 20000; i++) { drone_control_tick(&d); drone_block_begin(&d); if (i > 3000) { const master_target_t *m = &d.frame->master; lo = fmin(lo, m->g); hi = fmax(hi, m->g); klo = fmin(klo, m->k); khi = fmax(khi, m->k); } }
        sprintf(b, "the sweep at half: the filter over %.1f octaves, its damping %.2f to %.2f", log2(hi / lo), klo, khi); ok(log2(hi / lo) > 4 && log2(hi / lo) < 5 && khi - klo > 0.8, b); }
    { drone_init(&d, &md); d.moves = (moves_t){.gap = 100, .speed = 90, .swell = 80, .len = 70, .kind = GAP_SOLO, .rate = 60, .to = {50, 40, 30, 20}, .shape = SHAPE_RANDOM}; memcpy(s.name, "X", 2); drone_scene_capture(&d, &s); memset(&d.moves, 0, sizeof d.moves); drone_scene_recall(&d, &s, 0); ok(drone_scene_valid(&s) && d.moves.gap == 100 && d.moves.kind == GAP_SOLO && d.moves.to[3] == 20 && d.moves.shape == SHAPE_RANDOM, "a scene keeps the gaps and the sweep"); s.cluster[0].osc[4].rsv = 99; ok(!drone_scene_valid(&s), "and a bad pattern is refused"); }
    /* SOLO: in tune, no click at a note's start or end */
    { static float x[2 * 45000]; double c = 0, q = 0, f, best = 0, at = 0, st = 0, ref = 0; long k; drone_init(&d, &md); drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); s.master.tension = 64; s.master.cutoff = 127; memset(&s.extra, 0, sizeof s.extra); memset(&s.room, 0, sizeof s.room); memset(s.motion, 0, sizeof s.motion);
        for (j = 0; j < 8; j++) { s.cluster[j].on = 0; s.cluster[j].spread = 0; s.cluster[j].morph = 0; s.cluster[j].wave_a = WAVE_SINE; s.cluster[j].root_ct = 0; } drone_scene_recall(&d, &s, 0); memset(&d.moves, 0, sizeof d.moves); d.lead = 3; t_ms = 0; run(&d, 0.5, 0, 0, 0); d.lead_ct = 900; d.lead_on = 1; run(&d, 1, x, 0, 0);
        for (k = 2; k < 44000; k++) { double v = fabs(x[2 * k] - 2 * x[2 * k - 2] + x[2 * k - 4]); if (k < 8000) st = fmax(st, v); else ref = fmax(ref, v); }
        for (f = 436; f < 444; f += 0.1) { c = q = 0; for (k = 10000; k < 40000; k++) { c += x[2 * k] * cos(2 * M_PI * f * k / DRONE_SR); q += x[2 * k] * sin(2 * M_PI * f * k / DRONE_SR); } if (hypot(c, q) > best) best = hypot(c, q), at = f; }
        sprintf(b, "SOLO plays A4 at %.1f Hz; its start %.1f times the sine's own bend", at, st / ref); ok(fabs(at - 440) < 0.35 && st < ref * 6, b); }
    /* the scale: nearest notes, steps along it, every chord on every root inside it, everything snapped */
    drone_init(&d, &md); d.scale = 2741; ok(drone_snap(&d, 0) == 0 && drone_snap(&d, 1) == 0 && drone_snap(&d, -2) == -3 && drone_snap(&d, 6) == 5 && drone_walk(&d, 0, 2) == 4 && drone_walk(&d, 4, 1) == 5 && drone_walk(&d, 0, -1) == -1 && drone_walk(&d, 0, 7) == 12 && drone_walk(&d, 0, -14) == -24 && drone_walk(&d, 3, 0) == 3, "the scale: nearest notes and steps along it");
    d.scale_chords = 1; ok(!strcmp(drone_chord_name_at(&d, 2, 0), "MINOR") && !strcmp(drone_chord_name_at(&d, 0, 0), "MAJOR") && !strcmp(drone_chord_name_at(&d, 7, 6), "DOM7") && !strcmp(drone_chord_name_at(&d, -1, 0), "DIM"), "chords in C major: D minor, C major, G7, B dim");
    { static const int8_t N[7] = {0, 2, 3, 5, 7, 8, 10}; static const char *const Q[7] = {"MIN7", "MIN7B5", "MAJ7", "MIN7", "MIN7", "MAJ7", "DOM7"}; int bad = 0, none = 0, k; d.scale = 1453; for (k = 0; k < 28; k++) bad += !!strcmp(drone_chord_name_at(&d, N[k % 7], k < 7 ? 7 : k < 14 ? 6 : k < 21 ? 8 : 7), Q[k % 7]); for (k = 0; k < 7; k++) for (i = 0; i < (int)DRONE_CHORDS; i++) none += !strcmp(drone_chord_name_at(&d, N[k], i), "IN SCALE"); sprintf(b, "sevenths in C minor are C minor's own, whatever was asked for: %d wrong; %d of 98 without a name", bad, none); ok(!bad, b); d.scale = 2741; }
    { int bad = 0, r, c, v, k; static const uint16_t M[4] = {2741, 397, 1365, 1u << 7}; for (k = 0; k < 4; k++) { d.scale = M[k]; for (c = 0; c < (int)DRONE_CHORDS; c++) for (v = 0; v < 3; v++) for (r = -20; r < 20; r++) { int root = drone_snap(&d, r); drone_chord_inside(&d, 2, root, c, v, r & 1); for (j = 0; j < 6; j++) bad += !(d.scale >> ((root + d.edit[2].osc[j].offset_st + 1200) % 12) & 1) || abs(d.edit[2].osc[j].offset_st) > 24; bad += !drone_chord_out(&d, 2, 50) || d.edit[2].spread != 50 || d.edit[2].osc[5].offset_st;
            drone_chord_all(&d, root, c, v, 0); for (j = 0; j < 8; j++) bad += !(d.scale >> ((d.edit[j].root_ct / 100 + 1200) % 12) & 1); } } sprintf(b, "every chord on every root stays in four scales, and comes out again: %d wrong", bad); ok(!bad, b); }
    { int bad = 0, k; for (k = 0; k < 8; k++) { drone_scene_factory(k, &s); for (j = 0; j < 8; j++) { s.cluster[j].spread = 0; for (i = 0; i < 6; i++) s.cluster[j].osc[i].offset_st = (int8_t)(i * 9 - 24 + j % 3); } drone_scene_recall(&d, &s, 0); d.scale = 397; drone_snap_all(&d); for (j = 0; j < 8; j++) for (i = 0; i < 6; i++) bad += !(d.scale >> ((d.edit[j].root_ct / 100 + d.edit[j].osc[i].offset_st + 1200) % 12) & 1) || abs(d.edit[j].osc[i].offset_st) > 24; } ok(!bad, "SNAP ALL puts every note in"); }
    /* the runner: its steps by the clock, its filter lane, and its pitch lane a chord of the scale at every step */
    { float g[2] = {0, 0}; int bad = 0, seen = 0, k; drone_init(&d, &md); d.scale = 2741; d.scale_chords = 1; memset(d.motion, 0, sizeof d.motion); memset(&d.moves, 0, sizeof d.moves); d.master.drift = d.master.motion = 0; d.master.cutoff = 64; d.moves.speed = 127; d.moves.steps = 4; d.moves.lane[LANE_CUTOFF][1] = 64; for (j = 0; j < 4; j++) d.moves.lane[LANE_PITCH][j] = (int8_t)(j * 2 - 3); drone_chord_inside(&d, 0, 0, 0, 0, 0); d.edit[0].on = 1; for (k = 0; k < 3000; k++) drone_control_tick(&d);
        for (k = 0; k < 4000; k++) { drone_control_tick(&d); if (d.ctl.beat > 0.8f) { seen |= 1 << d.ctl.run; g[d.ctl.run == 1] = d.ctl.run_v[0]; for (j = 0; j < 6; j++) { double st = (d.ctl.oct[j] + d.ctl.run_at[j]) * 12; bad += fabs(st - round(st)) > 0.02 || !(2741 >> (((int)round(st) + 1200) % 12) & 1); } } }
        sprintf(b, "the runner: four steps, the filter from %.2f to %.2f, %d notes out of the scale", g[0], g[1], bad); ok(seen == 15 && !bad && g[1] > 0.98 && fabs(g[0]) < 0.02, b); }
    { drone_init(&d, &md); memset(&d.moves, 0, sizeof d.moves); for (i = 0; i < 32; i++) d.moves.lane[i / 8][i % 8] = (int8_t)(i < 24 ? 64 - i * 5 : i - 28); d.moves.smooth = 9; d.moves.steps = 5; d.moves.every = 5; d.moves.chords = 0xF1; { moves_t m = d.moves; memcpy(s.name, "X", 2); drone_scene_capture(&d, &s); memset(&d.moves, 0, sizeof d.moves); drone_scene_recall(&d, &s, 0); ok(drone_scene_valid(&s) && !memcmp(&m, &d.moves, sizeof m), "a scene keeps the runner"); } }
    /* the progression: its chords in turn, each drone near its own register; whole or a note each; in the scale, under the runner; off, all as it was */
    { static const int8_t R[4] = {0, 9, 5, 7}; int bad = 0, far = 0, seen = 0, k, m, had; float was[DRONE_NOSC]; for (m = 0; m < 2; m++) { drone_init(&d, &md); drone_scene_factory(0, &s); drone_scene_recall(&d, &s, 0); memset(d.motion, 0, sizeof d.motion); memset(&d.moves, 0, sizeof d.moves); d.master.motion = d.master.drift = 0; for (j = 0; j < 8; j++) { d.edit[j].on = 1; if (m) d.edit[j].spread = 0; } for (k = 0; k < 2000; k++) drone_control_tick(&d); memcpy(was, d.ctl.oct, sizeof was);
          d.scale = 2741; d.scale_chords = 1; d.moves.speed = 127; d.prog = (prog_t){.steps = 4, .every = 2, .each = m}; memcpy(d.prog.root, R, 4); d.moves.lane[LANE_PITCH][1] = 2; d.moves.lane[LANE_PITCH][4] = -3;
          for (k = 0; k < 6000; k++) { drone_control_tick(&d); if (d.ctl.beat < 0.8f || k < 500) continue; seen |= 1 << d.ctl.prog_at; had = 0; for (j = 0; j < 48; j++) { double st = (d.ctl.oct[j] + d.ctl.run_at[j]) * 12; int pc = ((int)round(st) + 1200) % 12; bad += fabs(st - round(st)) > 0.02 || !(2741 >> pc & 1); had |= 1 << pc; if (m) far += fabs(d.ctl.oct[j] * 12 - d.edit[j / 6].root_ct / 100.0) > 6.1; }
              if (!d.moves.lane[LANE_PITCH][d.ctl.run]) bad += had != (int)(drone_chord_mask_at(&d, R[d.ctl.prog_at], 0) << (R[d.ctl.prog_at] % 12) | drone_chord_mask_at(&d, R[d.ctl.prog_at], 0) >> (12 - R[d.ctl.prog_at] % 12)) % 4096; }
          d.prog.steps = 0; memset(&d.moves, 0, sizeof d.moves); for (k = 0; k < 2000; k++) drone_control_tick(&d); for (j = 0; j < 48; j++) bad += fabs(was[j] - d.ctl.oct[j]) > 0.0005; }
      sprintf(b, "a progression C Am F G in C major, whole and shared out, under a pitch lane: %d wrong, %d out of register", bad, far); ok(!bad && !far && seen == 15, b); }
    /* strikes: up in a few ms without a click, down in the time set, by each drone's own loop; and what was struck rings out */
    { static float x[2 * 90000]; int k, n[3] = {0, 0, 0}, was[3]; double pre = 0, hit = 0, top = 0, dly = 0, e1 = 0, e2 = 0; drone_init(&d, &md); drone_scene_factory(0, &s); memset(&s.master, 0, sizeof s.master); s.master.tension = 64; s.master.cutoff = 127; memset(&s.extra, 0, sizeof s.extra); memset(&s.room, 0, sizeof s.room); memset(s.motion, 0, sizeof s.motion);
      for (j = 0; j < 8; j++) { s.cluster[j].on = 0; s.cluster[j].spread = 0; s.cluster[j].morph = 0; s.cluster[j].wave_a = WAVE_SINE; s.cluster[j].root_ct = 1200; } drone_scene_recall(&d, &s, 0); memset(&d.moves, 0, sizeof d.moves);
      d.prog.strike.depth[2] = 127; d.prog.strike.decay[2] = 73; d.edit[2].on = 1; t_ms = 0; run(&d, 3, x, &pre, 0); pre = 0; run(&d, 0.5, 0, &pre, 0); d.hit[2]++; run(&d, 2, x, 0, 0);
      for (k = 0; k < 4000; k++) top = fmax(top, fabs(x[2 * k])); for (k = 0; k < 4000 && fabs(x[2 * k]) < top * 0.8; k++) ; dly = k * 1000 / DRONE_SR;
      for (k = 0; k < 400; k++) hit = fmax(hit, fabs(x[2 * k + 2] - x[2 * k])); for (k = 4400; k < 5300; k++) e1 = fmax(e1, fabs(x[2 * k])); for (k = 26400; k < 27300; k++) e2 = fmax(e2, fabs(x[2 * k]));
      { double sec = 22000 / DRONE_SR * 60 / (20 * log10(e1 / e2)); sprintf(b, "a strike: silent before (%.0e), up in %.1f ms, its steepest step %.2f of its height, gone in %.2f s (set: %.2f)", pre, dly, hit / top, sec, drone_ring_s(73)); ok(pre < 1e-4 && dly < 9 && hit / top < 0.12 && fabs(sec / drone_ring_s(73) - 1) < 0.06, b); }
      d.hit[2]++; run(&d, 0.1, 0, 0, 0); d.edit[2].on = 0; run(&d, 0.1, 0, &pre, 0); run(&d, 3, 0, 0, 0); run(&d, 0.2, 0, &hit, 0); ok(pre > 0.02 && hit < 1e-4, "switched off, it rings out, and then it's silent");
      d.moves.speed = 127; for (j = 0; j < 3; j++) d.edit[j].on = d.prog.strike.steps[j] = 1, d.prog.strike.depth[j] = 64; d.prog.strike.loop[0] = 5; d.prog.strike.loop[1] = 3 | 1 << 4; d.prog.strike.loop[2] = 0; memset(was, 0, sizeof was); d.ctl.step = 119, d.ctl.hit_step = 119, d.ctl.beat = 0;
      { uint32_t st = d.ctl.step; int bad = 0, l; static const int L[3] = {5, 6, 8}; memset(d.ctl.env, 0, sizeof d.ctl.env); while (d.ctl.step < 240) { drone_control_tick(&d); for (j = 0; j < 3; j++) { l = d.ctl.env[j] == 1.0f; if (l && !was[j]) n[j]++, bad += d.ctl.step % L[j]; was[j] = l; } st = d.ctl.step; } (void)st; sprintf(b, "loops of 5, of 3 twice as slow, and of 8: struck %d, %d and %d times in 120 steps, %d off the beat", n[0], n[1], n[2], bad); ok(abs(n[0] - 24) < 2 && abs(n[1] - 20) < 2 && abs(n[2] - 15) < 2 && !bad, b); }
      { int even = 1; d.moves.speed = 1; drone_glide(&d, 0); d.ctl.env[0] = 0; for (k = 0; k < 3000; k++) drone_control_tick(&d); d.ctl.env[0] = 0; even = fabs(drone_struck(&d, 0) - (1 - d.ctl.dep[0])) < 0.01; ok(even && drone_struck(&d, 4) == 0, "at half, half of the drone holds between"); }
    }
    /* a drone that comes from silence starts on its note; one that sounds glides there as long as it's told */
    { double off[3]; int k; for (k = 0; k < 3; k++) { memset(&d, 0, sizeof d); drone_init(&d, &md); drone_scene_factory(0, &s); memset(s.motion, 0, sizeof s.motion); s.master.drift = 0;
        for (j = 0; j < 8; j++) { s.cluster[j].on = 0; s.cluster[j].spread = 0; s.cluster[j].root_ct = -2400; s.cluster[j].xfm = s.cluster[j].ring = 0; } if (k) s.cluster[4].on = 1; if (k == 2) s.cluster[5].on = 1, s.cluster[4].on = 0, s.cluster[5].xfm = 80;
        drone_scene_recall(&d, &s, 0); memset(&d.moves, 0, sizeof d.moves); run(&d, 4, 0, 0, 0);
        d.edit[4].root_ct = 700; d.edit[4].on = 1; drone_glide(&d, 5); run(&d, 0.02, 0, 0, 0);
        off[k] = 1200 * log2(d.osc[24].inc * (double)DRONE_SR / 4294967296.0 / 261.625565) - 700; }
      sprintf(b, "switched on with a new note, on it at once (%.1f cents off); sounding, or heard through the next one, it glides (%.0f, %.0f)", off[0], off[1], off[2]); ok(fabs(off[0]) < 3 && off[1] < -2000 && off[2] < -2000, b); }

    /* the echo's time, by an impulse of sound: the first repeat's place */
    for (i = 0; i < 3; i++) { static const int V[3] = {40, 0, 127}; static float x[2 * 45000]; long k, at = 0; double top = 0; drone_init(&d, &md); d.extra.echo = V[i]; d.master.space = 100; d.master.cutoff = 127; run(&d, 2, 0, 0, 0);
        d.mem->echo.side[0][d.fx.wr] = 20000; d.fx.wr = (d.fx.wr + 1) & (DRONE_DELAY - 1); run(&d, 0.8, x, 0, 0); for (k = 0; k < 35000; k++) if (fabs(x[2 * k]) > top) { top = fabs(x[2 * k]); at = k; }
        sprintf(b, "echo at %.0f ms: heard at %.1f", drone_echo_ms(V[i]), at * 1000 / DRONE_SR); ok(fabs(at * 1000 / DRONE_SR - drone_echo_ms(V[i])) < 0.2 && top > 0.1, b); }
    /* everything on, every punch-in held, then panic */
    drone_scene_factory(6, &s); for (j = 0; j < 8; j++) s.cluster[j].on = 1;
    drone_scene_recall(&d, &s, 0.1f); for (j = 0; j < 9; j++) d.punch[j] = 127; for (j = 0; j < 8; j++) d.touch[j] = 127;
    run(&d, 4, 0, &pk, 0); { int fin = isfinite(d.fx.lp1[0]) && isfinite(d.fx.env) && isfinite(d.fx.time); sprintf(b, "all 48 with every punch-in: peak %.2f, still finite", pk); ok(pk <= 1.0 && fin, b); }
    memset(d.punch, 0, sizeof d.punch); memset(d.touch, 0, sizeof d.touch); for (j = 0; j < 8; j++) d.edit[j].on = 0; d.master.space = 0;
    run(&d, 8, 0, 0, 0); run(&d, 1, 0, &pk, 0); sprintf(b, "let go: silent again (peak %.1e)", pk); ok(pk < 1e-3, b);
    drone_scene_capture(&d, &s2); memcpy(s2.name, s.name, 12); ok(drone_scene_valid(&s2), "a captured scene is valid"); s2.cluster[3].table = 9; ok(!drone_scene_valid(&s2), "a bad one is refused");
    printf(fails ? "%d FAILED\n" : "engine: all passed\n", fails); return fails;
}
