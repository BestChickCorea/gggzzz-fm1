// SPDX-License-Identifier: MPL-2.0
#include "PluginProcessor.h"
#include "PluginEditor.h"

static const char *const PUNCHES[9] = {"Cross-FM", "Ring", "-1 Octave", "-2 Octaves", "Swarm", "Filter", "Freeze", "Spin", "Sag"};
static constexpr uint64_t HOLD = (uint64_t)(hive::kRate * 0.040);        // a press lasts this long, so the firmware's 16 ms look always sees it

ValueParam::ValueParam(const juce::String &id, const juce::String &nm, Cell &c, std::atomic<bool> &a, int l, int h, int s, bool li, Text t, Back b)
    : AudioProcessorParameterWithID(juce::ParameterID{id, 1}, nm), cell(c), lo(l), hi(h), start(s), any(a), list(li), text(std::move(t)), back(std::move(b))
{
    cell.value = start;
}
void ValueParam::setValue(float v)
{
    const int w = whole(v);
    if (cell.value.exchange(w) != w) {
        cell.send = true;
        any = true;
    }
}

ValueParam *HiveProcessor::add(juce::AudioProcessorParameterGroup *g, const juce::String &id, const juce::String &nm, Cell &c, int lo, int hi, int start, bool list, ValueParam::Text t, ValueParam::Back b)
{
    auto p = std::make_unique<ValueParam>(id, nm, c, any, lo, hi, start, list, std::move(t), std::move(b));
    auto *at = p.get();
    params.push_back(at);
    if (g) g->addChild(std::move(p));
    else addParameter(p.release());
    return at;
}
HiveProcessor::HiveProcessor() : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    int np = 0, ns = 0;
    const auto *P = hive::places(np);
    const auto *S = hive::specs(ns);
    cells = std::vector<Cell>((size_t)np);
    seen.assign((size_t)np, 0);
    const auto pct = [](int hi) { return [hi](int v) { return juce::String(juce::roundToInt(v * 100.0 / hi)) + "%"; }; };
    const auto unpct = [](int hi) { return [hi](const juce::String &t, int &v) { if (!t.containsAnyOf("0123456789")) return false; v = juce::jlimit(0, hi, juce::roundToInt(t.getDoubleValue() * hi / 100.0)); return true; }; };
    const auto onOff = [](int v) { return juce::String(v ? "On" : "Off"); };
    const auto unOnOff = [](const juce::String &t, int &v) { v = t.trim().equalsIgnoreCase("on") || t.getIntValue() > 0; return true; };

    using Group = juce::AudioProcessorParameterGroup;
    auto play = std::make_unique<Group>("play", "Play", " | ");
    master = add(play.get(), "master", "Master", cMaster, 0, 4096, 2800, false, pct(4096), unpct(4096));
    add(play.get(), "scene", "Scene", cScene, 0, 7, 0, true, [](int v) { return juce::String(v + 1); }, [](const juce::String &t, int &v) { if (t.getIntValue() < 1) return false; v = juce::jmin(7, t.getIntValue() - 1); return true; });
    follow = add(play.get(), "follow_tempo", "Follow tempo", cFollow, 0, 1, 1, true, onOff, unOnOff);
    for (int i = 0; i < 9; i++)
        add(play.get(), "punch." + juce::String(i + 1), juce::String("Punch-in ") + PUNCHES[i], cPunch[i], 0, 127, 0, false, pct(127), unpct(127));
    addParameterGroup(std::move(play));

    static const char *const TITLES[9] = {"", "Filter and tone", "Effects", "Movement", "Runner", "Progression", "Chord and scale", "Solo", "Settings"};
    for (int g = 0; g < 8 + 8; g++) {                        // drones 1 to 8, then the rest
        const bool drone = g < 8;
        const juce::String nm = drone ? "Drone " + juce::String(g + 1) : juce::String(TITLES[g - 7]);
        auto grp = std::make_unique<Group>(drone ? "drone" + juce::String(g + 1) : "part" + juce::String(g - 7), nm, " | ");
        for (int i = 0; i < np; i++) {
            const auto &s = S[P[i].spec];
            if (drone ? s.group != 0 || P[i].a != g : s.group != g - 7) continue;
            if (s.pairs && !(P[i].a & 1)) { cells[(size_t)i].value = P[i].start; continue; }      // (only 2, 4, 6 and 8 take these)
            // in a program notes come from a track, so they play the drones; on the FM-1 they transpose until you choose
            const bool isNotes = juce::String(s.key) == "setup.midi_notes";
            auto *p = add(grp.get(), P[i].id, P[i].name, cells[(size_t)i], s.lo, s.hi, isNotes ? 2 : P[i].start, s.format == 14,
                [&s, isSpeed = juce::String(s.key) == "clock.speed"](int v) {
                    const auto t = juce::String(hive::valueText(s, v));     // (by its own clock, and by the project's: drone_engine.c's DIV)
                    static const char *const STEP[8] = {"2 bars", "1 bar", "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16"};
                    return isSpeed ? t + " or " + STEP[v >> 4 & 7] : t;
                },
                [&s](const juce::String &t, int &v) { return hive::valueFromText(s, t.toStdString(), v); });
            if (isNotes) notes = p, p->cell.send = true, any = true;
        }
        addParameterGroup(std::move(grp));
    }
    synth = std::make_unique<hive::Synth>();
    hive_reader(synth->raw(), 1);
    startTimerHz(30);
}
HiveProcessor::~HiveProcessor() { stopTimer(); }
juce::AudioProcessorEditor *HiveProcessor::createEditor() { return new HiveEditor(*this); }

void HiveProcessor::prepareToPlay(double r, int)
{
    const juce::ScopedLock l(lock);
    rate = r;
    synth->prepare(r);
    playing = false;
    setLatencySamples(synth->latency());
}

// ---- the panel's keys, buttons and knobs ----
void HiveProcessor::panel(Kind k, int which, int a, int press)
{
    const auto w = fifo.write(1);
    if (w.blockSize1 > 0) events[(size_t)w.startIndex1] = {(uint8_t)k, (uint8_t)which, (int16_t)a, (int16_t)press};
    else if (w.blockSize2 > 0) events[(size_t)w.startIndex2] = {(uint8_t)k, (uint8_t)which, (int16_t)a, (int16_t)press};
}
void HiveProcessor::takeEvents()
{
    const uint64_t t = synth->frames();
    auto *fw = synth->raw();
    if (fifo.getNumReady() > 0) {
        const auto r = fifo.read(fifo.getNumReady());
        r.forEach([&](int i) {
            const Event e = events[(size_t)i];
            if (e.kind == Button && e.which < 14) {
                auto &h = btn[e.which];
                if (e.a) down |= 1u << e.which, h = {t, 0}, hive_buttons(fw, down);
                else h.up = juce::jmax(t, h.at + HOLD);
            } else if (e.kind == Key && e.which < 27) {
                auto &h = key[e.which];
                if (e.a) { if (!h.at || h.up) h = {juce::jmax<uint64_t>(t, 1), 0}; hive_key(fw, e.which, (uint32_t)e.a, (uint32_t)e.press); }
                else h.up = juce::jmax(t, h.at + HOLD);
            } else if (e.kind == Turn && e.which < 7)
                hive_encoder(fw, e.which, e.a);
        });
    }
    for (int i = 0; i < 14; i++)
        if (btn[i].up && t >= btn[i].up) btn[i] = {}, down &= ~(1u << i), hive_buttons(fw, down);
    for (int i = 0; i < 27; i++)
        if (key[i].up && t >= key[i].up) key[i] = {}, hive_key(fw, (uint32_t)i, 0, 0);
}

// ---- the program's controls into the firmware, and the firmware's back ----
void HiveProcessor::takeParams()
{
    if (!any.exchange(false)) return;
    if (cMaster.send.exchange(false)) hive_master(synth->raw(), (uint32_t)cMaster.value.load());
    if (cScene.send.exchange(false) && !synth->act(hive::Synth::Scene, cScene.value.load()))
        cScene.send = true, any = true;                      // (it's saving: in a moment)
    for (int i = 0; i < 9; i++)
        if (cPunch[i].send.exchange(false)) synth->act(hive::Synth::Punch, i, cPunch[i].value.load());
    hive::Synth::Change c[64];
    int n = 0;
    for (size_t i = 0; i < cells.size(); i++)
        if (cells[i].send.exchange(false)) {
            c[n++] = {(int)i, cells[i].value.load()};
            if (n == 64) synth->set(c, n), n = 0;
        }
    if (n) synth->set(c, n);
    fresh = true;
}
static void heard(Cell &c, int v)
{
    int was = c.value.load();
    if (was != v && !c.send.load() && c.value.compare_exchange_strong(was, v)) c.tell = true;
}
void HiveProcessor::readBack()
{
    const auto s = synth->state();
    if (s.hash != hash || fresh) {
        hash = s.hash;
        fresh = false;
        synth->readAll(seen.data());
        for (size_t i = 0; i < cells.size(); i++) heard(cells[i], seen[i]);
    }
    heard(cScene, s.scene);
}
void HiveProcessor::publish()
{
    const uint64_t t = synth->frames();
    if (t - stated > (uint64_t)(hive::kRate * 0.03)) stated = t, readBack();
    if (!watched || t - looked < (uint64_t)(hive::kRate * 0.025)) return;
    const juce::SpinLock::ScopedTryLockType l(lookLock);
    if (!l.isLocked()) return;
    looked = t;
    const auto was = shown.p.blits;
    hive_panel(synth->raw(), &shown.p);
    if (shown.p.blits != was || !shown.count) hive_screen(synth->raw(), shown.screen.data());
    shown.count++;
}
void HiveProcessor::look(Look &out)
{
    const juce::SpinLock::ScopedLockType l(lookLock);
    out = shown;
}

// ---- the program's tempo, as the MIDI clock the firmware follows ----
void HiveProcessor::clockStart(double ppq, bool now)
{
    if (now) {
        hive_midi(synth->raw(), 0xFA, 0, 0);                 // the next tick is the first
        const int into = (int)std::llround(std::ceil(ppq * 24.0 - 1e-6)) % 96;       // (begun inside a bar: catch up to it)
        for (int i = 0; i < (into + 96) % 96; i++) hive_midi(synth->raw(), 0xF8, 0, 0);
    } else
        hive_midi(synth->raw(), 0xFC, 0, 0);
    playing = now;
}
void HiveProcessor::processBlock(juce::AudioBuffer<float> &out, juce::MidiBuffer &midi)
{
    const juce::ScopedNoDenormals d;
    const juce::ScopedLock l(lock);
    const int n = out.getNumSamples();
    out.clear();
    lastBlock = juce::Time::getMillisecondCounter();
    if (out.getNumChannels() < 2 || n == 0) return;
    takeParams();

    const bool wanted = cFollow.value.load() != 0;
    double ppq = 0.0, perSample = 0.0;
    bool run = false;
    if (auto *ph = getPlayHead())
        if (const auto pos = ph->getPosition())
            if (const auto bpm = pos->getBpm(), q = pos->getPpqPosition(); bpm && q && *bpm > 1.0)
                run = wanted && pos->getIsPlaying(), ppq = *q, perSample = *bpm / 60.0 / rate;
    if (run && (!playing || std::abs(ppq - nextPpq) > 0.02)) clockStart(ppq, true);
    else if (!run && playing) clockStart(0.0, false);
    nextPpq = ppq + perSample * n;
    double tick = std::ceil(ppq * 24.0 - 1e-6);

    auto it = midi.cbegin();
    for (int at = 0; at < n;) {
        const int part = juce::jmin(64, n - at);
        for (; it != midi.cend() && ((*it).samplePosition < at + part || at + part >= n); ++it) {
            const auto m = *it;
            const auto st = m.numBytes > 0 ? m.data[0] : (uint8_t)0;
            if (st >= 0x80 && st < 0xF0) hive_midi(synth->raw(), st, m.numBytes > 1 ? m.data[1] : 0u, m.numBytes > 2 ? m.data[2] : 0u);
            else if (st >= 0xF8 && !wanted) hive_midi(synth->raw(), st, 0, 0);
        }
        for (; run && tick < (ppq + perSample * (at + part)) * 24.0 - 1e-6; tick += 1.0) hive_midi(synth->raw(), 0xF8, 0, 0);
        takeEvents();
        synth->render(out.getWritePointer(0, at), out.getWritePointer(1, at), part);
        at += part;
    }
    midi.clear();
    publish();
}

// ---- the message thread: tells the program what the firmware changed, and keeps the panel alive when nothing plays ----
void HiveProcessor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (now - lastBlock.load() > 400 && lastBlock.load() <= now) {
        const juce::ScopedLock l(lock);
        takeParams();
        for (int i = 0; i < 4; i++) takeEvents(), synth->run(8);
        publish();
    }
    int moved = 0;
    for (auto *p : params) moved += p->cell.tell.load();
    if (moved > 12) {                                        // a scene: the program reads them all again
        for (auto *p : params) p->cell.tell = false;
        updateHostDisplay(ChangeDetails().withParameterInfoChanged(true).withNonParameterStateChanged(true));
    }
    for (auto *p : params) {
        if (p->cell.tell.exchange(false)) {
            if (!p->touched) p->beginChangeGesture();
            p->touched = true;
            p->last = now;
            p->sendValueChangedMessageToListeners(p->getValue());
        } else if (p->touched && now - p->last > 300) {
            p->touched = false;
            p->endChangeGesture();
        }
    }
    uint8_t t[4096];
    uint32_t got = 0;
    if (watched) { const juce::ScopedLock l(lock); got = hive_said(synth->raw(), t, sizeof t); }
    for (uint32_t i = 0; i + 6 < got; i++)                   // F0 7D 53 52 10 flags text F7 (fm1-reader's)
        if (t[i] == 0xF0 && t[i + 1] == 0x7D && t[i + 2] == 0x53 && t[i + 3] == 0x52 && t[i + 4] == 0x10) {
            uint32_t j = i + 6;
            while (j < got && t[j] != 0xF7) j++;
            const juce::SpinLock::ScopedLockType l(lookLock);
            shown.said = juce::String::fromUTF8((const char *)t + i + 6, (int)(j - i - 6));
            i = j;
        }
}

// ---- the project: every control by its name, and what the firmware saved (its scenes and settings) ----
void HiveProcessor::getStateInformation(juce::MemoryBlock &out)
{
    int np = 0;
    const auto *P = hive::places(np);
    auto *o = new juce::DynamicObject(), *v = new juce::DynamicObject(), *s = new juce::DynamicObject();
    const juce::var all(o);
    for (int i = 0; i < np; i++) v->setProperty(P[i].id, cells[(size_t)i].value.load());
    {
        const juce::ScopedLock l(lock);
        for (const auto &b : synth->objects()) s->setProperty(juce::String(b.first), juce::Base64::toBase64(b.second.data(), b.second.size()));
    }
    o->setProperty("hivegrind", 1);
    o->setProperty("firmware", hive::firmwareVersion());
    o->setProperty("scene", cScene.value.load());
    o->setProperty("master", cMaster.value.load());
    o->setProperty("follow_tempo", cFollow.value.load());
    juce::Array<juce::var> punch;
    for (auto &c : cPunch) punch.add(c.value.load());
    o->setProperty("punch", punch);
    o->setProperty("zoom", zoom);
    o->setProperty("values", juce::var(v));
    o->setProperty("saved", juce::var(s));
    const auto text = juce::JSON::toString(all, true);
    out.replaceAll(text.toRawUTF8(), text.getNumBytesAsUTF8());
}
void HiveProcessor::setStateInformation(const void *data, int size)
{
    if (!data || size <= 0) return;
    const auto all = juce::JSON::parse(juce::String::fromUTF8((const char *)data, size));
    if ((int)all.getProperty("hivegrind", 0) < 1) return;
    int np = 0, ns = 0;
    const auto *P = hive::places(np);
    const auto *S = hive::specs(ns);
    hive::Objects saved;
    if (auto *s = all["saved"].getDynamicObject())
        for (const auto &q : s->getProperties()) {
            juce::MemoryOutputStream b;
            if (juce::Base64::convertFromBase64(b, q.value.toString()) && b.getDataSize() < 65536)
                saved.emplace_back(q.name.toString().getIntValue(), std::vector<uint8_t>((const uint8_t *)b.getData(), (const uint8_t *)b.getData() + b.getDataSize()));
        }
    std::vector<int16_t> v((size_t)np);
    const auto values = all["values"];
    for (int i = 0; i < np; i++)
        v[(size_t)i] = (int16_t)juce::jlimit(S[P[i].spec].lo, S[P[i].spec].hi, (int)values.getProperty(P[i].id, P[i].start));
    const int scene = juce::jlimit(0, 7, (int)all.getProperty("scene", 0)), loud = juce::jlimit(0, 4096, (int)all.getProperty("master", 2800));
    const auto held = all["punch"];
    const auto *punch = held.getArray();
    auto next = std::make_unique<hive::Synth>(saved, loud);
    next->restore(v.data(), scene);
    hive_reader(next->raw(), 1);
    const auto put = [](Cell &c, int x) { c.value = x; c.send = false; c.tell = false; };
    zoom = juce::jlimit(0.5f, 2.0f, (float)(double)all.getProperty("zoom", 0.9));
    {
        const juce::ScopedLock l(lock);
        for (int i = 0; i < np; i++) put(cells[(size_t)i], v[(size_t)i]);
        put(cScene, scene), put(cMaster, loud), put(cFollow, (int)all.getProperty("follow_tempo", 1) != 0);
        for (int i = 0; i < 9; i++) {
            put(cPunch[i], punch && i < punch->size() ? juce::jlimit(0, 127, (int)punch->getUnchecked(i)) : 0);
            if (cPunch[i].value.load()) next->act(hive::Synth::Punch, i, cPunch[i].value.load());
        }
        next->prepare(rate);
        synth.swap(next);
        for (auto &b : btn) b = {};
        for (auto &k : key) k = {};
        down = 0, looked = stated = 0, playing = false, fresh = true;
    }
    updateHostDisplay(ChangeDetails().withParameterInfoChanged(true));
}
juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new HiveProcessor(); }
