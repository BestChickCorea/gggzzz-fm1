// SPDX-License-Identifier: MPL-2.0
// One Hivegrind FM1: the firmware (shim.h), at any sample rate, with its controls by number. No plugin framework here, so
// tests/synth_test.cpp can run it by itself. Not thread-safe: PluginProcessor sees that one thread at a time is in it.
#pragma once
#include "shim.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hive {

struct Spec { const char *key; int scope, format, lo, hi, pairs, group; const char *choices; };
struct Place { const char *id, *name; int spec, a, b, start; };
const Spec *specs(int &n);
const Place *places(int &n);
const char *firmwareVersion();
const char *const *factoryScenes();

std::string valueText(const Spec &, int v);                      // as the FM-1's screen writes it
bool valueFromText(const Spec &, const std::string &, int &v);   // and back: exactly, else the nearest number

constexpr double kRate = 44117.647;                              // the FM-1's own

class Resampler {                                                // the FM-1's rate to the program's: 64 taps, 512 phases
public:
    static constexpr int kTaps = 64, kPhases = 512;
    void prepare(double hostRate);
    double step = 1.0;                                           // firmware frames for each of the program's
    int latency = 0;                                             // in the program's samples
    int need(int n) const;                                       // firmware frames to push before pull(n)
    void push(const float *l, const float *r, int n);
    void pull(float *l, float *r, int n);
private:
    std::vector<float> table, bufL, bufR;
    double at = 0.0;                                             // where the next output is, in the buffer
    int have = 0;
};

using Objects = std::vector<std::pair<int, std::vector<uint8_t>>>;       // what the firmware saved: scenes, settings

class Synth {
public:
    enum Act { Scene = 1, Save, Undo, Redo, Panic, Punch, Mutate };
    struct State { uint32_t hash = 0; int scene = 0, load = 0; bool dirty = false, clock = false; int punch = 0; };

    explicit Synth(const Objects &saved = {}, int master = 2800);
    ~Synth();
    Synth(const Synth &) = delete;
    Synth &operator=(const Synth &) = delete;

    bool dead() const { return !fw || hive_dead(fw); }
    void prepare(double hostRate) { rs.prepare(hostRate); }
    int latency() const { return rs.latency; }
    void render(float *l, float *r, int n);                      // at the program's rate
    void run(int ms);                                            // time passes, unheard
    uint64_t frames() const { return total; }                    // the firmware's, since it started

    struct Change { int place, value; };
    void set(const Change *, int n);                             // any number; the firmware's own limits hold
    void restore(const int16_t *values, int scene);              // a whole sound, as readAll gave it
    void readAll(int16_t *values);                               // every place
    State state();
    bool act(Act, int a = 0, int b = 0);
    hive_t *raw() const { return fw; }
    Objects objects();
private:
    int ask(int cmd, const uint8_t *body, int n);                // -> the answer's body length, in ans + 5
    hive_t *fw = nullptr;
    Resampler rs;
    uint64_t total = 0;
    std::array<uint8_t, 8192> ans{};
};
}
