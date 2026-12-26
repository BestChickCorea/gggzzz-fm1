// SPDX-License-Identifier: MPL-2.0
// The plugin's window: the FM-1, drawn as the emulator's (web/emulator.html), and a strip above it for what a program adds.
#pragma once
#include "PluginProcessor.h"

class HiveEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit HiveEditor(HiveProcessor &);
    ~HiveEditor() override;
    void paint(juce::Graphics &) override;
    void resized() override;
private:
    struct Knob; struct Push; struct Plate; struct Screen; struct Panel;
    void timerCallback() override;
    HiveProcessor &hive;
    HiveProcessor::Look now;
    std::unique_ptr<Panel> panel;
    juce::Label notesLabel;
    juce::ComboBox notes;
    juce::ToggleButton follow{"Follow the project's tempo"};
    juce::TextButton guide{"Guide"};
    uint32_t count = 0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HiveEditor)
};
