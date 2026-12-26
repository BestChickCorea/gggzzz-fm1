// SPDX-License-Identifier: MPL-2.0
// The firmware as the plugin runs it, without a DAW: two at once, any sample rate, every control there and back.
#include "../src/Synth.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
using namespace hive;
static int ok, bad;
static void yes(const char *what, bool a) { if (a) ok++; else { bad++; std::printf("FAIL %s\n", what); } }
static double level(Synth &s, int n, double *r = nullptr)
{
    std::vector<float> a((size_t)n), b((size_t)n);
    s.render(a.data(), b.data(), n);
    double e = 0;
    for (float x : a) { e += x * x; if (!std::isfinite(x)) return -1; }
    if (r) *r = 0;
    return std::sqrt(e / n);
}
static int find(const char *id) { int n; const Place *p = places(n); for (int i = 0; i < n; i++) if (!std::strcmp(p[i].id, id)) return i; std::printf("no %s\n", id); std::exit(1); }
int main()
{
    int np, ns;
    const Place *P = places(np);
    const Spec *S = specs(ns);
    auto one = std::make_unique<Synth>(), two = std::make_unique<Synth>();
    one->prepare(48000); two->prepare(48000);
    yes("starts silent", level(*one, 48000) < 1e-6);
    Synth::Change on[8];
    for (int i = 0; i < 8; i++) on[i] = {find("drone.on.1") + i, 1};
    one->set(on, 8);
    level(*one, 96000);
    yes("eight drones sound", level(*one, 48000) > 0.01);
    yes("the other copy is silent", level(*two, 48000) < 1e-6);
    // a gate: every place takes its lowest, highest and first value, and reads back as the firmware left it
    std::vector<int16_t> v((size_t)np), w((size_t)np);
    two->readAll(v.data());
    int same = 0;
    for (int i = 0; i < np; i++) same += v[(size_t)i] == P[i].start;
    yes("a new one is as the table says", same == np);
    for (int i = 0; i < np; i++) {
        const Spec &s = S[P[i].spec];
        for (int x : {s.lo, s.hi}) {
            const Synth::Change c{i, x};
            two->set(&c, 1);
            two->readAll(w.data());
            const bool fixed = s.pairs && !(P[i].a & 1);
            if (!fixed && w[(size_t)i] != x) std::printf("%s to %d gives %d\n", P[i].id, x, w[(size_t)i]);
            yes("a control there and back", fixed || w[(size_t)i] == x);
        }
    }
    // every value of every control, as the firmware writes it
    for (int i = 0; i < ns; i++)
        for (int x = S[i].lo; x <= S[i].hi; x += S[i].hi - S[i].lo > 1000 ? 7 : 1) {
            const uint8_t m[] = {0xF0, 0x7D, 0x47, 0x5A, 8, (uint8_t)(i >> 7), (uint8_t)(i & 127), (uint8_t)((x + 8192) >> 7), (uint8_t)((x + 8192) & 127), 0xF7};
            uint8_t a[256];
            const uint32_t n = hive_sysex(two->raw(), m, sizeof m, a, sizeof a);
            const std::string there((char *)a + 5, (char *)a + n - 1), here = valueText(S[i], x);
            const bool skip = S[i].format == 16 || S[i].format == 17;                    // (the scale's notes and the hits: ours are plainer)
            if (!skip && there != here) std::printf("%s %d: \"%s\", the firmware's \"%s\"\n", S[i].key, x, here.c_str(), there.c_str());
            yes("a value's text", skip || there == here);
            int back = -999999;
            yes("text there and back", valueFromText(S[i], here, back) && (valueText(S[i], back) == here));
        }
    // all of a sound taken from one and given to another
    for (int own = 0; own < 2; own++) {
        one->act(Synth::Scene, 3); one->run(300);
        const Synth::Change some[] = {{find("filter.cutoff"), 33}, {find("osc.fine.3.2"), -7}, {find("scale.kind"), 2}, {find("prog.root.4"), 5}, {find("drone.root.2"), -1234}, {find("scale.notes"), 0x555}};
        one->set(some, own ? 6 : 5); one->run(100);
        one->readAll(v.data());
        Synth three(one->objects());
        three.restore(v.data(), one->state().scene); three.run(200);
        three.readAll(w.data());
        for (int i = 0; i < np; i++) if (v[(size_t)i] != w[(size_t)i]) std::printf("restored %s: %d, not %d\n", P[i].id, w[(size_t)i], v[(size_t)i]);
        yes("a whole sound, given to another copy", v == w);
        yes("and its scene", three.state().scene == 3);
    }
    // notes: a held one brings drones in and they go when it's let go (GATED PAD)
    Synth pad; pad.prepare(48000);
    const Synth::Change g{find("setup.midi_notes"), 2};
    pad.set(&g, 1); level(pad, 4800);
    hive_midi(pad.raw(), 0x90, 60, 100); level(pad, 96000);
    yes("a held note sounds", level(pad, 24000) > 0.003);
    hive_midi(pad.raw(), 0x80, 60, 0);
    for (int i = 0; i < 20; i++) level(pad, 48000);
    yes("and stops", level(pad, 48000) < 0.0005);
    // the sample rate: a sine through it comes out the same, in tune and in time
    for (double rate : {22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0}) {
        Resampler r; r.prepare(rate);
        const double f = 1000.0; const int n = (int)rate; long t = 0;
        std::vector<float> out((size_t)n), o2((size_t)n), a(4096);
        for (int i = 0; i < n; i += 100) {
            const int k = std::min(100, n - i);
            for (int q = r.need(k); q > 0;) { const int m = std::min(q, 4096); for (int j = 0; j < m; j++) a[(size_t)j] = (float)std::sin(6.283185307179586 * f * (double)t++ / kRate); r.push(a.data(), a.data(), m); q -= m; }
            r.pull(&out[(size_t)i], &o2[(size_t)i], k);
        }
        double err = 0;
        const double late = (double)(Resampler::kTaps / 2) / r.step;
        for (int i = n / 2; i < n; i++) { const double e = out[(size_t)i] - std::sin(6.283185307179586 * f * (i - late) / rate); err += e * e; }
        err = 10 * std::log10(err / (n / 2) + 1e-20);
        std::printf("  %6.0f Hz: error %.0f dB, latency %d (%.2f) samples\n", rate, err, r.latency, late);
        yes("a sine at another rate", err < -70 && std::fabs(late - r.latency) <= 0.5);
    }
    const auto t0 = std::chrono::steady_clock::now();
    double worst = 0; std::vector<float> a(128), b(128);
    for (int i = 0; i < 10 * 375; i++) { const auto q = std::chrono::steady_clock::now(); one->render(a.data(), b.data(), 128); worst = std::max(worst, std::chrono::duration<double>(std::chrono::steady_clock::now() - q).count()); }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  10 s of eight drones in %.0f ms (%.1f %% of a core), the slowest 128 samples %.2f ms of 2.67\n", took * 1e3, took * 10, worst * 1e3);
    std::printf("the firmware in the plugin: %d checks passed, %d failed\n", ok, bad);
    return bad != 0;
}
