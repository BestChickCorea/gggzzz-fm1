// SPDX-License-Identifier: MPL-2.0
// The plugin as a music program uses it: notes, automation both ways, tempo, saved projects, the panel. And its picture.
#include "../src/PluginEditor.h"
#include <cstdio>
static int ok, bad;
static void yes(const char *what, bool a) { if (a) ok++; else { bad++; std::printf("FAIL %s\n", what); } }
struct Head final : juce::AudioPlayHead {
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setBpm(bpm); p.setPpqPosition(ppq); p.setIsPlaying(on); return p; }
    double bpm = 120, ppq = 0; bool on = false;
};
struct Host final : juce::AudioProcessorListener {
    explicit Host(HiveProcessor &q, double r = 48000, int b = 512) : p(q), rate(r), block(b) { p.setPlayHead(&head); p.setRateAndBufferSizeDetails(r, b); p.prepareToPlay(r, b); p.addListener(this); }
    ~Host() override { p.removeListener(this); p.setPlayHead(nullptr); }
    void audioProcessorParameterChanged(juce::AudioProcessor *, int, float) override { told++; }
    void audioProcessorChanged(juce::AudioProcessor *, const ChangeDetails &) override { again++; }
    double run(double secs, juce::MidiBuffer m = {})
    {
        double e = 0; long n = 0;
        for (double t = 0; t < secs; t += block / rate) {
            juce::AudioBuffer<float> a(2, block);
            p.processBlock(a, m);
            m.clear();
            if (head.on) head.ppq += head.bpm / 60.0 * block / rate;
            for (int i = 0; i < block; i++) e += a.getSample(0, i) * a.getSample(0, i);
            n += block;
        }
        juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
        return std::sqrt(e / (double)n);
    }
    HiveProcessor &p; double rate; int block; Head head; int told = 0, again = 0;
};
static ValueParam *find(HiveProcessor &p, const juce::String &id) { for (auto *q : p.getParameters()) if (auto *v = dynamic_cast<ValueParam *>(q)) if (v->paramID == id) return v; std::printf("no %s\n", id.toRawUTF8()); std::exit(1); }
static void put(HiveProcessor &p, const juce::String &id, int v) { auto *q = find(p, id); q->setValueNotifyingHost(q->norm(v)); }
static int get(HiveProcessor &p, const juce::String &id) { return find(p, id)->cell.value.load(); }
static juce::MidiBuffer midi(const juce::MidiMessage &m) { juce::MidiBuffer b; b.addEvent(m, 7); return b; }

int main(int argc, char **argv)
{
    const juce::ScopedJuceInitialiser_GUI gui;
    {
        HiveProcessor p; Host h(p);
        yes("silent when it's put on a track", h.run(1) < 1e-6);
        h.run(1, midi(juce::MidiMessage::noteOn(1, 60, 0.8f)));
        yes("a note sounds", h.run(1) > 0.003);
        h.run(12, midi(juce::MidiMessage::noteOff(1, 60)));
        yes("and stops when it's let go", h.run(1) < 0.0005);
        put(p, "drone.on.1", 1); h.run(2);
        yes("automation starts a drone", h.run(1) > 0.003);
        put(p, "filter.cutoff", 20); h.run(.2);
        yes("a value stays where the program put it", get(p, "filter.cutoff") == 20);
        h.told = 0;
        p.panel(HiveProcessor::Key, 2, 100); p.panel(HiveProcessor::Key, 2, 0); h.run(.5);      // the second white key: drone 2, tapped
        yes("a tap on the panel starts a drone, and the program is told", get(p, "drone.on.2") == 1 && h.told > 0);
        h.again = 0; put(p, "scene", 3); h.run(1);
        yes("a scene moves the controls, and the program reads them again", h.again > 0 && get(p, "filter.cutoff") != 20);
    }
    {   // a tap that begins and ends inside one long block is still a tap
        HiveProcessor p; Host h(p, 44100, 4096); h.run(.5);
        p.panel(HiveProcessor::Key, 0, 100); p.panel(HiveProcessor::Key, 0, 0); h.run(.5);
        yes("a quick tap, in long blocks", get(p, "drone.on.1") == 1);
        const int was = find(p, "filter.cutoff")->cell.value;
        p.panel(HiveProcessor::Button, 0, 1); p.panel(HiveProcessor::Button, 0, 0); h.run(.3);       // FX: KNOB 1 is the cutoff
        p.panel(HiveProcessor::Turn, 3, -5); h.run(.3);
        yes("a knob on the panel moves its control", get(p, "filter.cutoff") != was);
    }
    {   // two in one project; and a project kept, closed and opened again
        HiveProcessor a, b; Host ha(a), hb(b);
        put(a, "scene", 2); ha.run(.5); put(a, "drone.on.4", 1); put(a, "drone.root.4", -700); put(a, "filter.resonance", 77); put(a, "scale.kind", 2); put(a, "master", 3000); put(a, "punch.5", 90);
        ha.run(2);
        yes("the other copy is silent", hb.run(1) < 1e-6 && get(b, "filter.resonance") != 77);
        juce::MemoryBlock m, again; a.getStateInformation(m);
        b.setStateInformation(m.getData(), (int)m.getSize());
        bool now = true; for (auto *q : a.getParameters()) now &= get(b, dynamic_cast<ValueParam *>(q)->paramID) == dynamic_cast<ValueParam *>(q)->cell.value.load();
        yes("an opened project has every value at once", now);
        hb.run(3);
        int off = 0; for (auto *q : a.getParameters()) { auto *v = dynamic_cast<ValueParam *>(q); if (get(b, v->paramID) != v->cell.value.load()) off++, std::printf("%s: %d, was %d\n", v->paramID.toRawUTF8(), get(b, v->paramID), v->cell.value.load()); }
        yes("and the firmware agrees", off == 0);
        yes("and it sounds", hb.run(1) > 0.002);
        b.setStateInformation("rubbish", 7); b.setStateInformation("{\"hivegrind\":1}", 15); hb.run(.2);
        yes("a damaged project doesn't break it", get(b, "drone.on.4") == 0);
    }
    {   // the scenes saved in it go with the project
        HiveProcessor a, b; Host ha(a), hb(b);
        put(a, "filter.cutoff", 11); ha.run(.3);

        a.panel(HiveProcessor::Button, 7, 1); a.panel(HiveProcessor::Button, 7, 0); ha.run(.3);      // SAVE, then the ninth white key held
        a.panel(HiveProcessor::Key, 14, 100); ha.run(1.2); a.panel(HiveProcessor::Key, 14, 0); ha.run(.5);
        put(a, "filter.cutoff", 100); put(a, "scene", 4); ha.run(.5);
        juce::MemoryBlock m; a.getStateInformation(m); b.setStateInformation(m.getData(), (int)m.getSize()); hb.run(.3);
        put(b, "scene", 0); hb.run(.5);
        yes("a scene saved on the panel is in the project", get(b, "filter.cutoff") == 11);
    }
    {   // the project's tempo: strikes on the beat, heard as peaks
        for (const auto &[bpm, speed, want] : {std::tuple{90.0, 56, 1.0}, std::tuple{140.0, 56, 1.0}, std::tuple{120.0, 88, 0.5}, std::tuple{100.0, 64, 2.0 / 3}}) {
            HiveProcessor p; Host h(p, 48000, 256); h.head.bpm = bpm; h.run(.2);
            put(p, "drone.on.1", 1); put(p, "strike.amount.1", 127); put(p, "strike.decay.1", 14); put(p, "strike.steps.1", 1); put(p, "strike.loop.1", 1); put(p, "reverb.mix", 0); put(p, "fx.echo", 0); put(p, "motion.to_level.1", 0); put(p, "clock.speed", speed);
            for (auto id : {"sound.tension", "sound.drift", "sound.all_motion", "sound.buzz_fold", "fx.chorus"}) put(p, id, 0);      // (one plain note: only the strikes move)
            h.run(1); h.head.on = true; h.run(4);
            std::vector<float> env; float peak = 0;
            for (int i = 0; i < (int)(48000 * 12 / 256); i++) { juce::AudioBuffer<float> a(2, 256); juce::MidiBuffer m; p.processBlock(a, m); h.head.ppq += bpm / 60 * 256 / 48000; env.push_back(a.getMagnitude(0, 256)); peak = juce::jmax(peak, env.back()); }
            std::vector<double> hits; bool low = true;
            for (size_t i = 0; i < env.size(); i++) { if (low && env[i] > peak * .5f) hits.push_back((double)i * 256 / 48000), low = false; if (env[i] < peak * .2f) low = true; }
            std::vector<double> gaps; for (size_t i = 1; i < hits.size(); i++) gaps.push_back(hits[i] - hits[i - 1]);      // (the middle one: a quiet hit can be missed)
            std::sort(gaps.begin(), gaps.end());
            const double beats = gaps.empty() ? 0 : gaps[gaps.size() / 2] * bpm / 60;
            std::printf("  at %.0f BPM a hit every %.3f beats (%d hits), %.3f asked for\n", bpm, beats, (int)hits.size(), want);
            yes("strikes keep the project's tempo", hits.size() > 4 && std::abs(beats / want - 1) < .02);
            put(p, "strike.amount.1", 0); h.head.on = false; h.run(.1);
        }
    }
    {   // the panel, drawn
        HiveProcessor p; Host h(p);
        std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        for (int i = 1; i <= 8; i++) put(p, "drone.on." + juce::String(i), 1);
        h.run(4); juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        const auto img = e->createComponentSnapshot(e->getLocalBounds(), true, 2.0f);
        int lit = 0; for (int x = 0; x < img.getWidth(); x += 3) for (int y = 0; y < img.getHeight(); y += 3) { const auto c = img.getPixelAt(x, y); lit += c.getBlue() > 200 && c.getRed() < 160; }
        yes("its lights are lit", lit > 100);
        if (argc > 1) { juce::File f(juce::File::getCurrentWorkingDirectory().getChildFile(argv[1])); f.deleteFile(); juce::FileOutputStream o(f); juce::PNGImageFormat().writeImageToStream(img, o); }
        e->setSize(500, 334); e.reset(); h.run(.2);
    }
    {   // nothing playing: the panel still works
        HiveProcessor p; std::unique_ptr<juce::AudioProcessorEditor> e(p.createEditor());
        juce::MessageManager::getInstance()->runDispatchLoopUntil(600);
        p.panel(HiveProcessor::Key, 0, 100); p.panel(HiveProcessor::Key, 0, 0);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(600);
        yes("the panel works before anything plays", get(p, "drone.on.1") == 1);
    }
    std::printf("the plugin: %d checks passed, %d failed\n", ok, bad);
    return bad != 0;
}
