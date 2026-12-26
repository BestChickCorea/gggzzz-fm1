// SPDX-License-Identifier: MPL-2.0
// Hivegrind FM1 as a plugin: the firmware, played, automated and saved by a music program.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Synth.h"

// One control as the program sees it. The value is the firmware's own whole number.
struct Cell {
    std::atomic<int> value{0};
    std::atomic<bool> send{false};               // the program moved it: for the firmware
    std::atomic<bool> tell{false};               // the firmware moved it: for the program
};
class ValueParam final : public juce::AudioProcessorParameterWithID {
public:
    using Text = std::function<juce::String(int)>;
    using Back = std::function<bool(const juce::String &, int &)>;
    ValueParam(const juce::String &id, const juce::String &name, Cell &, std::atomic<bool> &any, int lo, int hi, int start, bool list, Text, Back);
    float getValue() const override { return norm(cell.value.load()); }
    void setValue(float) override;
    float getDefaultValue() const override { return norm(start); }
    int getNumSteps() const override { return hi - lo + 1; }
    bool isDiscrete() const override { return list; }
    bool isBoolean() const override { return list && hi - lo == 1; }
    juce::String getText(float v, int max) const override { return text(whole(v)).substring(0, max > 0 ? max : 1024); }
    float getValueForText(const juce::String &t) const override { int v = cell.value.load(); return back(t, v) ? norm(v) : getValue(); }
    float norm(int v) const { return (float)(v - lo) / (float)(hi - lo); }
    int whole(float v) const { return lo + juce::roundToInt(juce::jlimit(0.0f, 1.0f, v) * (float)(hi - lo)); }
    Cell &cell;
    const int lo, hi, start;
    bool touched = false;                        // (the message thread's: a gesture under way)
    juce::uint32 last = 0;
private:
    std::atomic<bool> &any;
    const bool list;
    Text text;
    Back back;
};

class HiveProcessor final : public juce::AudioProcessor, private juce::Timer {
public:
    HiveProcessor();
    ~HiveProcessor() override;

    void prepareToPlay(double, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout &l) const override { return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainInputChannelSet().isDisabled(); }
    void processBlock(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorEditor *createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return std::numeric_limits<double>::infinity(); }     // (drones stay)
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String &) override {}
    void getStateInformation(juce::MemoryBlock &) override;
    void setStateInformation(const void *, int) override;

    // ---- for the panel (the message thread) ----
    enum Kind { Button, Key, Turn };
    void panel(Kind, int which, int a, int press = 0);       // Button: 1 down. Key: velocity, 0 up. Turn: detents
    struct Look { hive_panel_t p{}; std::array<uint16_t, 240 * 240> screen{}; juce::String said; uint32_t count = 0; };
    void look(Look &);                                       // what it shows now
    ValueParam *master = nullptr, *follow = nullptr, *notes = nullptr;
    std::atomic<bool> watched{false};
    float zoom = 0.9f;                                       // the window's size, kept with the project

private:
    struct Event { uint8_t kind, which; int16_t a, press; };
    ValueParam *add(juce::AudioProcessorParameterGroup *, const juce::String &id, const juce::String &name, Cell &, int lo, int hi, int start, bool list, ValueParam::Text, ValueParam::Back);
    void takeEvents();
    void takeParams();
    void readBack();
    void publish();
    void clockStart(double ppq, bool playing);
    void timerCallback() override;

    juce::CriticalSection lock;                              // who has it is in the firmware
    std::unique_ptr<hive::Synth> synth;
    double rate = 48000.0;
    std::vector<Cell> cells;                                 // every place, then these:
    Cell cMaster, cScene, cFollow, cPunch[9];
    std::atomic<bool> any{false};
    std::vector<ValueParam *> params;
    std::vector<int16_t> seen;
    uint32_t hash = 0;
    bool fresh = true;
    uint64_t looked = 0, stated = 0;

    juce::AbstractFifo fifo{1024};
    std::array<Event, 1024> events{};
    uint32_t down = 0;
    struct Held { uint64_t at = 0, up = 0; } btn[14], key[27];

    bool playing = false;
    double nextPpq = 0.0;
    std::atomic<juce::uint32> lastBlock{0};

    juce::SpinLock lookLock;
    Look shown;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HiveProcessor)
};
