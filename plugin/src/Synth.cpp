// SPDX-License-Identifier: MPL-2.0
#include "Synth.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
extern "C" void wasm_rt_init(void);

namespace hive {
#include "params.inc"
static constexpr int NSPEC = (int)(sizeof SPECS / sizeof SPECS[0]), NPLACE = (int)(sizeof PLACES / sizeof PLACES[0]);
const Spec *specs(int &n) { n = NSPEC; return SPECS; }
const Place *places(int &n) { n = NPLACE; return PLACES; }
const char *firmwareVersion() { return HIVE_FW_VERSION; }
const char *const *factoryScenes() { return FACTORY_SCENES; }

// ---- how a value reads: web/control/gz.js's text(), which reads as the firmware does (tests/synth_test.cpp asks it) ----
enum { PCT, NOTE, ST, CT, PAN, HZ, GRAIN, ECHO_, DECAY, SPEED, SPCT, DEG, DRIFT, MOTION, LIST, SEMI, NOTES, HITS, RING };
static const char *const NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static std::string fmt(const char *f, ...)
{
    char t[64];
    va_list a;
    va_start(a, f);
    std::vsnprintf(t, sizeof t, f, a);
    va_end(a);
    return t;
}
static int r5(double x) { return (int)(x + 0.5); }
static std::string noteName(int st) { const int n = st + 1200; return NAMES[n % 12] + std::to_string(n / 12 - 100 + 4); }
static std::string choice(const Spec &s, int v)
{
    const char *p = s.choices;
    for (int i = s.lo; i < v && p; i++)
        if ((p = std::strchr(p, '\n')) != nullptr) p++;
    if (!p) return std::to_string(v);
    const char *e = std::strchr(p, '\n');
    return e ? std::string(p, e) : std::string(p);
}
std::string valueText(const Spec &s, int v)
{
    switch (s.format) {
    case PCT: return fmt("%d%%", (v * 100 + 63) / 127);
    case NOTE: {
        const int st = (v + 12050) / 100 - 120, c = v - st * 100;
        return c ? noteName(st) + fmt(" %+d", c) : noteName(st);
    }
    case SEMI: return noteName(v);
    case ST: return v > 0 ? fmt("+%d ST", v) : fmt("%d ST", v);
    case CT: return v > 0 ? fmt("+%d CT", v) : fmt("%d CT", v);
    case PAN: return v ? fmt("%c %d", v < 0 ? 'L' : 'R', std::abs(v)) : "CENTRE";
    case HZ: return fmt("%.2f HZ", r5(0.01 * std::pow(2.0, v * (9.6439 / 127)) * 100) / 100.0);
    case GRAIN: return fmt("%d MS", r5(200 * std::pow(2.0, -5.3219 * (127 - v) / 127)));
    case ECHO_: return fmt("%d MS", r5(20 * std::pow(2.0, (v - 1) * (5.16993 / 126))));
    case DECAY: return fmt("%.1f S", r5(0.4 * std::pow(2.0, (v - 1) * (6.2288 / 126)) * 10) / 10.0);
    case SPEED: return fmt("%d BPM", r5(12 * std::pow(2.0, (v - 1) * (5.32193 / 126))));
    case SPCT: { const int p = (v * 100 + (v < 0 ? -32 : 32)) / 64; return p > 0 ? fmt("+%d%%", p) : fmt("%d%%", p); }
    case DEG: return v > 0 ? fmt("+%d", v) : fmt("%d", v);
    case DRIFT: return fmt("%d CT", (v * 15 + 63) / 127);
    case MOTION: return fmt("%d%%", (v * 100 + 32) / 64);
    case LIST: return choice(s, v);
    case NOTES: { int n = 0; for (int i = 0; i < 12; i++) n += v >> i & 1; return fmt("%d notes", n); }
    case HITS: { std::string t; for (int i = 0; i < 8; i++) t += v >> i & 1 ? 'X' : '-'; return t; }
    case RING: { const int h = r5(0.05 * std::pow(2.0, (v - 1) * (7.907 / 126)) * 100); return h < 100 ? fmt("0.%02d S", h) : fmt("%d.%d S", h / 100, h / 10 % 10); }
    default: return std::to_string(v);
    }
}
static std::string plain(const std::string &s)
{
    std::string t;
    for (char c : s)
        if (c != ' ') t += (char)std::toupper((unsigned char)c);
    return t;
}
bool valueFromText(const Spec &s, const std::string &x, int &v)
{
    const std::string want = plain(x);
    if (want.empty()) return false;
    for (int i = s.lo; i <= s.hi; i++)
        if (plain(valueText(s, i)) == want) { v = i; return true; }
    if (s.format == LIST || s.format == NOTE || s.format == SEMI || s.format == HITS) return false;
    char *end = nullptr;
    const double n = std::strtod(want.c_str(), &end);
    if (end == want.c_str() || !std::isfinite(n)) return false;
    double far = 1e30;
    for (int i = s.lo; i <= s.hi; i++) {
        const double d = std::fabs(std::strtod(valueText(s, i).c_str(), nullptr) - n);
        if (d < far) far = d, v = i;
    }
    return true;
}

// ---- the sample rate ----
static double bessel0(double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) t *= x / (2.0 * k) * (x / (2.0 * k)), s += t; return s; }
void Resampler::prepare(double host)
{
    const double pi = 3.14159265358979323846, beta = 8.0, half = kTaps / 2;
    host = std::clamp(host, 8000.0, 768000.0);
    step = kRate / host;
    const double cut = 0.93 * std::min(1.0, host / kRate);
    table.assign((size_t)((kPhases + 1) * kTaps), 0.0f);
    for (int p = 0; p <= kPhases; p++) {
        double sum = 0;
        for (int k = 0; k < kTaps; k++) {                        // tap k is the frame at floor(at) + k
            const double x = k - (half - 1) - (double)p / kPhases, w = x / half;
            const double sinc = std::fabs(x) < 1e-9 ? cut : std::sin(pi * cut * x) / (pi * x);
            const double h = std::fabs(w) >= 1.0 ? 0.0 : sinc * bessel0(beta * std::sqrt(1.0 - w * w)) / bessel0(beta);
            table[(size_t)(p * kTaps + k)] = (float)h;
            sum += h;
        }
        for (int k = 0; k < kTaps; k++) table[(size_t)(p * kTaps + k)] /= (float)sum;
    }
    bufL.assign(8192, 0.0f);
    bufR.assign(8192, 0.0f);
    at = 0.0;
    have = kTaps - 1;                                            // silence before the first
    latency = (int)std::lround((kTaps / 2) / step);
}
int Resampler::need(int n) const
{
    const int last = (int)std::floor(at + (n - 1) * step) + kTaps;
    return std::max(0, last - have);
}
void Resampler::push(const float *l, const float *r, int n)
{
    if ((size_t)(have + n) > bufL.size()) bufL.resize((size_t)(have + n)), bufR.resize((size_t)(have + n));
    std::memcpy(bufL.data() + have, l, (size_t)n * sizeof(float));
    std::memcpy(bufR.data() + have, r, (size_t)n * sizeof(float));
    have += n;
}
void Resampler::pull(float *l, float *r, int n)
{
    const double from = at;
    for (int i = 0; i < n; i++) {
        const double pos = from + i * step;
        const int k0 = (int)pos;
        const double fp = (pos - k0) * kPhases;
        const int p = (int)fp;
        const float f = (float)(fp - p), *a = &table[(size_t)(p * kTaps)], *b = a + kTaps, *x = &bufL[(size_t)k0], *y = &bufR[(size_t)k0];
        float sl = 0, sr = 0;
        for (int k = 0; k < kTaps; k++) {
            const float h = a[k] + f * (b[k] - a[k]);
            sl += h * x[k];
            sr += h * y[k];
        }
        l[i] = sl;
        r[i] = sr;
    }
    at = from + n * step;
    const int used = std::min((int)at, have);
    std::memmove(bufL.data(), bufL.data() + used, (size_t)(have - used) * sizeof(float));
    std::memmove(bufR.data(), bufR.data() + used, (size_t)(have - used) * sizeof(float));
    have -= used;
    at -= used;
}

// ---- the synth ----
Synth::Synth(const Objects &saved, int master)
{
    static std::once_flag once;
    std::call_once(once, [] { wasm_rt_init(); });
    fw = hive_new();
    if (!fw) return;
    for (const auto &o : saved) hive_set_object(fw, (uint32_t)o.first, o.second.data(), (uint32_t)o.second.size());
    hive_master(fw, (uint32_t)std::clamp(master, 0, 4096));
    hive_buttons(fw, 0);
    hive_boot(fw);
    rs.prepare(48000.0);
}
Synth::~Synth() { hive_free(fw); }

void Synth::render(float *l, float *r, int n)
{
    float a[512], b[512];
    while (n > 0) {
        const int part = std::min(n, 128);
        for (int want = rs.need(part); want > 0;) {
            const int k = std::min(want, 512);
            if (fw) hive_render(fw, (uint32_t)k, a, b);
            else std::memset(a, 0, sizeof a), std::memset(b, 0, sizeof b);
            rs.push(a, b, k);
            total += (uint64_t)k;
            want -= k;
        }
        rs.pull(l, r, part);
        l += part, r += part, n -= part;
    }
}
void Synth::run(int ms)
{
    float a[512], b[512];
    for (int left = (int)(ms * kRate / 1000.0); left > 0 && fw; left -= 512) {
        hive_render(fw, 512, a, b);
        total += 512;
    }
}
int Synth::ask(int cmd, const uint8_t *body, int n)
{
    uint8_t m[320] = {0xF0, 0x7D, 0x47, 0x5A, (uint8_t)cmd};
    if (!fw || n > 300) return -1;
    if (n) std::memcpy(m + 5, body, (size_t)n);
    m[5 + n] = 0xF7;
    const int got = (int)hive_sysex(fw, m, (uint32_t)(6 + n), ans.data(), (uint32_t)ans.size());
    return got >= 6 && ans[4] == (cmd | 0x40) ? got - 6 : -1;
}
static int two(const uint8_t *p) { return p[0] << 7 | p[1]; }
void Synth::set(const Change *c, int n)
{
    uint8_t m[1 + 6 * 40];
    while (n > 0) {
        const int k = std::min(n, 40);
        m[0] = 0;                                                // (not a step for REC to take back)
        for (int i = 0; i < k; i++) {
            const Place &p = PLACES[c[i].place];
            const int v = std::clamp(c[i].value, SPECS[p.spec].lo, SPECS[p.spec].hi) + 8192;
            const uint8_t q[6] = {(uint8_t)(p.spec >> 7), (uint8_t)(p.spec & 127), (uint8_t)p.a, (uint8_t)p.b, (uint8_t)(v >> 7 & 127), (uint8_t)(v & 127)};
            std::memcpy(m + 1 + 6 * i, q, 6);
        }
        (void)ask(4, m, 1 + 6 * k);
        c += k, n -= k;
    }
}
void Synth::readAll(int16_t *values)
{
    for (int from = 0; from < NPLACE;) {
        const uint8_t q[2] = {(uint8_t)(from >> 7), (uint8_t)(from & 127)};
        const int got = ask(3, q, 2), n = (got - 2) / 2;
        if (n < 1) return;
        for (int i = 0; i < n && from + i < NPLACE; i++) values[from + i] = (int16_t)(two(&ans[(size_t)(7 + 2 * i)]) - 8192);
        from += n;
    }
}
void Synth::restore(const int16_t *values, int scene)
{
    std::vector<Change> all, notes;
    int kind = 0, own = 0;
    for (int i = 0; i < NPLACE; i++) {
        const Spec &s = SPECS[PLACES[i].spec];
        if (!std::strcmp(s.key, "scale.kind")) kind = values[i], own = s.hi;
        // choosing a scale sets its notes, and setting notes makes the scale one's own: so only one's own has them set
        (std::strcmp(s.key, "scale.notes") ? all : notes).push_back({i, values[i]});
    }
    act(Scene, std::clamp(scene, 0, 7));
    run(20);
    set(all.data(), (int)all.size());
    if (kind == own) set(notes.data(), (int)notes.size());
}
Synth::State Synth::state()
{
    State s;
    if (ask(5, nullptr, 0) < 15) return s;
    const uint8_t *d = &ans[5];
    s.hash = (uint32_t)(d[0] << 21 | d[1] << 14 | d[2] << 7 | d[3]);
    s.scene = d[4];
    s.dirty = d[5] & 1;
    s.clock = (d[5] & 16) != 0;
    s.load = d[6];
    s.punch = two(d + 13);
    return s;
}
bool Synth::act(Act what, int a, int b)
{
    const uint8_t m[3] = {(uint8_t)what, (uint8_t)a, (uint8_t)b};
    return ask(6, m, what == Punch ? 3 : what == Scene || what == Save ? 2 : 1) >= 2 && ans[6] == 0;
}
Objects Synth::objects()
{
    Objects all;
    std::vector<uint8_t> t(65536);
    for (uint32_t o = 0, n = fw ? hive_objects(fw) : 0; o < n; o++) {
        const int len = hive_object(fw, o, t.data(), (uint32_t)t.size());
        if (len > 0) all.emplace_back((int)o, std::vector<uint8_t>(t.begin(), t.begin() + len));
    }
    return all;
}
}
