// SPDX-License-Identifier: MPL-2.0
#include "PluginEditor.h"
using juce::Colour;
static constexpr int W = 1000, H = 610, STRIP = 58;
static const Colour yellow(0xffffd414), black(0xff17150a), print(0xff2a2b2e), lamp(0xff7fd0ff);
static juce::Font font(float size, bool bold = true) { return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain)); }
static const char *const BTN[14] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ", "PLAY/STOP", "REC", "OCT-", "OCT+"};
static const char *const DOES[14] = {"effects", "ALL", "fades", "motion", "zoom", "setup", "drones", "hold key", "LATCH", "chord", "perform", "UNDO", "", ""};
static const int WHITE[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
static const int SHARP[11] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25};
static const char *const DO_[11] = {"X-FM", "RING", "-1 OCT", "-2 OCT", "SWARM", "FILTER", "FREEZE", "SPIN", "SAG", "MUTATE", "PANIC"};
static const char *const NOTE[12] = {"F", "F#", "G", "G#", "A", "A#", "B", "C", "C#", "D", "D#", "E"};
static int whiteOf(int k) { for (int i = 0; i < 16; i++) if (WHITE[i] == k) return i; return -1; }
static juce::String noteName(int k) { return juce::String(NOTE[k % 12]) + juce::String(3 + (k + 5) / 12); }
enum { PLAY, STEPS, NOTES };                     // what the keys are now

static void ring(juce::Graphics &g, const juce::Component &c, juce::Rectangle<float> r, float round)
{
    if (c.hasKeyboardFocus(false)) { g.setColour(Colour(0xff1f3fc0)); g.drawRoundedRectangle(r.reduced(1.5f), round, 3.0f); }
}

// ---- a knob: MASTER (role -1) stops at its ends, the rest turn for ever ----
struct HiveEditor::Knob final : juce::Component, juce::SettableTooltipClient {
    Knob(HiveProcessor &p, int r, const juce::String &name) : hive(p), role(r)
    {
        setTitle(name);
        setDescription(role < 0 ? "Volume. Arrow keys turn it" : "Arrow keys turn it");
        setWantsKeyboardFocus(true);
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        setRepaintsOnMouseActivity(false);
    }
    void turn(int d)
    {
        if (role < 0) {
            auto *m = hive.master;
            m->beginChangeGesture();
            m->setValueNotifyingHost(m->norm(juce::jlimit(m->lo, m->hi, m->cell.value.load() + d * 64)));
            m->endChangeGesture();
        } else
            hive.panel(HiveProcessor::Turn, role, d);
        angle += (float)d * 15.0f;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        last = e.position.y;
        acc = 0;
        if (role < 0) hive.master->beginChangeGesture();
        e.source.enableUnboundedMouseMovement(true);
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        const float d = last - e.position.y;
        last = e.position.y;
        if (role < 0) {
            auto *m = hive.master;
            fine += d * 16.0f;
            const int step = (int)fine;
            fine -= (float)step;
            if (step) m->setValueNotifyingHost(m->norm(juce::jlimit(m->lo, m->hi, m->cell.value.load() + step)));
            return;
        }
        for (acc += d; std::abs(acc) >= 8.0f;) { const int s = acc > 0 ? 1 : -1; acc -= 8.0f * (float)s; turn(s); }
    }
    void mouseUp(const juce::MouseEvent &e) override { e.source.enableUnboundedMouseMovement(false); if (role < 0) hive.master->endChangeGesture(); }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override
    {
        const float d = std::abs(w.deltaY) > std::abs(w.deltaX) ? w.deltaY : w.deltaX;
        wheel += (w.isReversed ? -d : d) * 10.0f;
        while (std::abs(wheel) >= 1.0f) { const int s = wheel > 0 ? 1 : -1; wheel -= (float)s; turn(s); }
    }
    bool keyPressed(const juce::KeyPress &k) override
    {
        if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey) return turn(1), true;
        if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey) return turn(-1), true;
        if (k == juce::KeyPress::pageUpKey) return turn(5), true;
        if (k == juce::KeyPress::pageDownKey) return turn(-5), true;
        return false;
    }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { repaint(); }
    void paint(juce::Graphics &g) override
    {
        const auto r = getLocalBounds().toFloat().reduced(4.0f);
        g.setColour(juce::Colours::black.withAlpha(0.25f));
        g.fillEllipse(r.translated(0, 3).expanded(1));
        g.setGradientFill(juce::ColourGradient(Colour(0xff3a3d42), r.getX() + r.getWidth() * 0.35f, r.getY() + r.getHeight() * 0.3f, Colour(0xff0c0d0f), r.getRight(), r.getBottom(), true));
        g.fillEllipse(r);
        g.setColour(juce::Colours::white.withAlpha(0.05f));
        const auto c = r.getCentre();
        for (int i = 0; i < 36; i++) { const float a = (float)i * juce::MathConstants<float>::twoPi / 36.0f; g.drawLine({c.getPointOnCircumference(r.getWidth() * 0.36f, a), c.getPointOnCircumference(r.getWidth() * 0.43f, a)}, 1.6f); }
        const float a = juce::degreesToRadians(role < 0 ? -135.0f + 270.0f * hive.master->getValue() : angle);
        g.setColour(role < 0 ? Colour(0xffff5a3c) : Colour(0xffe9e9e9));
        g.drawLine({c.getPointOnCircumference(r.getWidth() * 0.22f, a), c.getPointOnCircumference(r.getWidth() * 0.44f, a)}, 3.2f);
        if (hasKeyboardFocus(false)) { g.setColour(Colour(0xff1f3fc0)); g.drawEllipse(r.expanded(2), 3.0f); }
    }
    HiveProcessor &hive;
    const int role;
    float last = 0, acc = 0, angle = 0, wheel = 0, fine = 0;
};

// ---- something held: a button or a key. The right mouse button holds it until it's pressed again ----
struct HiveEditor::Push final : juce::Component {
    Push(HiveProcessor &p, int i) : hive(p), which(i)
    {
        static const char *const SAY[14] = {"FX: effects", "SEL: all drones", "ENV: fades", "LFO: motion", "EDIT: zoom", "GLO: setup", "HOME: drones", "SAVE: then hold a scene's key", "ARP: latch", "SEQ: chord", "PLAY STOP: perform", "REC: undo", "octave down", "octave up"};
        setTitle(SAY[i]);
        setDescription("Space presses it. Right-click holds it down");
        setWantsKeyboardFocus(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void set(bool on) { if (on != isDown) { isDown = on; hive.panel(HiveProcessor::Button, which, on); repaint(); } }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (e.mods.isPopupMenu()) { latched = !latched; set(latched); return; }
        latched = false;
        set(true);
    }
    void mouseUp(const juce::MouseEvent &) override { if (!latched) set(false); }
    bool keyPressed(const juce::KeyPress &k) override { if (k != juce::KeyPress::spaceKey && k != juce::KeyPress::returnKey) return false; byKey = true; set(true); return true; }
    bool keyStateChanged(bool) override { if (byKey && !juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey) && !juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::returnKey)) { byKey = false; set(false); return true; } return false; }
    void focusGained(FocusChangeType) override { repaint(); }
    void focusLost(FocusChangeType) override { if (byKey) byKey = false, set(false); repaint(); }
    void light(int l) { if (l != lit) { lit = l; repaint(); } }
    void paint(juce::Graphics &g) override
    {
        auto r = getLocalBounds().toFloat().withTrimmedBottom(3);
        if (isDown) r = r.translated(0, 2);
        g.setColour(Colour(0xff121316));
        g.fillRoundedRectangle(r.translated(0, isDown ? 0.5f : 2.0f), 7);
        g.setGradientFill(juce::ColourGradient(isDown ? Colour(0xff2a2d32) : Colour(0xff41454c), 0, 0, isDown ? Colour(0xff2a2d32) : Colour(0xff3a3e45), 0, r.getBottom(), false));
        g.fillRoundedRectangle(r, 7);
        const bool oct = which > 11;
        g.setFont(font(which == 10 ? 9.0f : 11.0f));
        g.setColour(lit == 2 ? lamp : lit == 1 ? Colour(0xff9fb6c6) : Colour(0xffe7e9ec));
        g.drawText(BTN[which], oct ? r : r.withHeight(r.getHeight() * 0.56f).translated(0, 3), juce::Justification::centred);
        g.setFont(font(9.0f));
        g.setColour(Colour(0xffffe98a));
        if (!oct) g.drawText(DOES[which], r.withTrimmedTop(r.getHeight() * 0.55f), juce::Justification::centred);
        if (latched) { g.setColour(yellow); g.drawRoundedRectangle(r.reduced(1), 7, 2.5f); }
        ring(g, *this, r, 7);
    }
    HiveProcessor &hive;
    const int which;
    bool isDown = false, latched = false, byKey = false;
    int lit = 0;
};

struct HiveEditor::Plate final : juce::Component {
    Plate(HiveProcessor &p, int i) : hive(p), k(i), white(whiteOf(i)) { setMouseCursor(juce::MouseCursor::PointingHandCursor); name(PLAY); }
    void name(int m)
    {
        mode = m;
        int s = 0;
        while (s < 11 && SHARP[s] != k) s++;
        fn = white >= 0 ? juce::String() : mode == NOTES ? juce::String(NOTE[k % 12]) : juce::String(DO_[juce::jmin(s, 10)]);
        cap = white < 0 ? juce::String() : mode == NOTES ? noteName(k) : white > 7 ? (mode == STEPS ? "STEP " : "SCENE ") + juce::String(white - 7) : "DRONE " + juce::String(white + 1);
        setTitle(white >= 0 ? cap : fn);
        setDescription("Drag up while holding to press harder. Right-click holds it down");
        repaint();
    }
    void set(bool on, float p = 0)
    {
        if (!on && !isDown) return;
        const int pr = juce::roundToInt(p * 1000.0f);
        if (on && isDown && pr == press) return;
        isDown = on, press = on ? pr : 0;
        hive.panel(HiveProcessor::Key, k, on ? 100 : 0, press);
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (e.mods.isPopupMenu()) { latched = !latched; set(latched); return; }
        if (latched) { latched = false; return; }            // (let go of it on the way up)
        set(true);
    }
    void mouseDrag(const juce::MouseEvent &e) override { if (isDown && !latched) set(true, juce::jlimit(0.0f, 1.0f, ((float)-e.getDistanceFromDragStartY() - 6.0f) / 90.0f)); }
    void mouseUp(const juce::MouseEvent &) override { if (!latched) set(false); }
    void light(int l) { if (l != lit) { lit = l; repaint(); } }
    void paint(juce::Graphics &g) override
    {
        auto r = getLocalBounds().toFloat().withTrimmedBottom(4);
        g.setColour(Colour(0xff1d1f23));
        g.fillRoundedRectangle(r.translated(0, isDown ? 2.0f : 3.0f), 14);
        if (isDown) r = r.translated(0, 2);
        g.setGradientFill(juce::ColourGradient(isDown ? Colour(0xff5a5f68) : Colour(0xff53575f), 0, 0, isDown ? Colour(0xff5a5f68) : Colour(0xff474b53), 0, r.getBottom(), false));
        g.fillRoundedRectangle(r, 14);
        if (press) { g.setColour(yellow.withAlpha(0.4f)); const float h = (r.getHeight() - 8) * (float)press / 1000.0f; g.fillRoundedRectangle(r.reduced(4).withTop(r.getBottom() - 4 - h), 10); }
        const auto bar = juce::Rectangle<float>(26, 4).withCentre(r.getCentre());
        if (lit == 2) { g.setColour(lamp.withAlpha(0.35f)); g.fillRoundedRectangle(bar.expanded(5, 4), 6); }
        g.setColour(lit == 2 ? lamp : lit == 1 ? Colour(0xff3e5f75) : Colour(0xff2b2e33));
        g.fillRoundedRectangle(bar, 2);
        g.setColour(Colour(0xffdfe3e8));
        g.setFont(font(10.0f));
        g.drawText(fn, r.withHeight(26), juce::Justification::centred);
        if (latched) { g.setColour(yellow); g.drawRoundedRectangle(r.reduced(1.5f), 14, 3); }
    }
    HiveProcessor &hive;
    const int k, white;
    juce::String fn, cap;
    int mode = PLAY, lit = 0, press = 0;
    bool isDown = false, latched = false;
};

struct HiveEditor::Screen final : juce::Component {
    Screen() { setTitle("The FM-1's screen"); setAccessible(true); }
    void show(const std::array<uint16_t, 57600> &s)
    {
        juce::Image::BitmapData b(img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < 240; y++)
            for (int x = 0; x < 240; x++) {
                const uint16_t w = s[(size_t)(y * 240 + x)], v = (uint16_t)((w & 0xff) << 8 | w >> 8);
                const int r = v >> 11, gg = v >> 5 & 63, bb = v & 31;
                b.setPixelColour(x, y, Colour((uint8_t)(r << 3 | r >> 2), (uint8_t)(gg << 2 | gg >> 4), (uint8_t)(bb << 3 | bb >> 2)));
            }
        repaint();
    }
    void paint(juce::Graphics &g) override
    {
        const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
        g.setImageResamplingQuality(std::abs(s - std::round(s)) < 0.02f ? juce::Graphics::lowResamplingQuality : juce::Graphics::highResamplingQuality);
        g.drawImage(img, getLocalBounds().toFloat());
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override { return std::make_unique<juce::AccessibilityHandler>(*this, juce::AccessibilityRole::staticText); }
    juce::Image img{juce::Image::RGB, 240, 240, true};
};

struct HiveEditor::Panel final : juce::Component {
    explicit Panel(HiveProcessor &p)
    {
        const auto knob = [&](int role, int x, int y, const juce::String &name, bool small = false) {
            auto *k = knobs.add(new Knob(p, role, name));
            const int s = small ? 50 : 60;
            k->setBounds(x - 4, y - 4, s + 8, s + 8);
            addAndMakeVisible(k);
            labels.push_back({{x + s / 2 - 50, y + s + 7, 100, 14}, name});
        };
        knob(-1, 48, 40, "MASTER"), knob(0, 168, 40, "SELECT"), knob(2, 48, 150, "PRESETS"), knob(1, 168, 150, "ALGORITHM");
        for (int i = 0; i < 4; i++) knob(3 + i, 652 + 80 * i, 40, "KNOB " + juce::String(i + 1), true);
        for (int i = 0; i < 14; i++) {
            auto *b = buttons.add(new Push(p, i));
            if (i < 12) b->setBounds(648 + 56 * (i % 6), i < 6 ? 180 : 232, 54, 37);
            else b->setBounds(i == 12 ? 52 : 170, 262, 62, 33);
            addAndMakeVisible(b);
        }
        for (int i = 0; i < 27; i++) {
            auto *k = keys.add(new Plate(p, i));
            const int w = whiteOf(i);
            if (w >= 0) k->setBounds(44 + 57 * w, 462, 50, 112);
            else k->setBounds(juce::jmin(44 + 57 * whiteOf(i - 1) + 31, W - 64), 376, 44, 74);
            addAndMakeVisible(k);
        }
        screen.setBounds(380, 40, 240, 240);
        addAndMakeVisible(screen);
        setSize(W, H);
    }
    void paint(juce::Graphics &g) override
    {
        g.setGradientFill(juce::ColourGradient(Colour(0xffebe3cf), 0, 0, Colour(0xffddd3bb), 0, (float)H, false));
        g.fillAll();
        g.setColour(Colour(0xff16181b));
        g.fillRoundedRectangle(368, 28, 264, 264, 8);
        g.setColour(Colour(0xff2c2f35));
        g.fillRoundedRectangle(26, 360, 948, 236, 22);
        g.setColour(print);
        g.setFont(font(11.0f));
        for (const auto &l : labels) g.drawText(l.second, l.first, juce::Justification::centred);
        g.setFont(font(11.0f));
        g.setColour(Colour(0xff6b6556));
        g.drawText("48 OSCILLATORS, 8 DRONES", 380, 300, 240, 16, juce::Justification::centred);
        g.setFont(font(9.5f));
        for (auto *k : keys)
            if (k->white >= 0) { g.setColour(k->mode == NOTES ? yellow : Colour(0xffc4cad2)); g.drawText(k->cap, k->getX() - 4, 575, 58, 14, juce::Justification::centred); }
    }
    void show(const hive_panel_t &p)
    {
        const bool notes = (p.lit >> 4 & 1) || (p.lit >> 9 & 1) || (p.lit && !((p.lit | p.dim) >> 1 & 1));
        const int m = notes ? NOTES : p.page == 12 ? STEPS : PLAY;
        if (m != mode) { mode = m; for (auto *k : keys) k->name(m); repaint(); }
        for (int i = 0; i < 14; i++) buttons[i]->light(p.lit >> i & 1 ? 2 : p.dim >> i & 1 ? 1 : 0);
        for (int i = 0; i < 27; i++) keys[i]->light(p.lit_keys >> i & 1 ? 2 : p.dim_keys >> i & 1 ? 1 : 0);
    }
    juce::OwnedArray<Knob> knobs;
    juce::OwnedArray<Push> buttons;
    juce::OwnedArray<Plate> keys;
    Screen screen;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> labels;
    int mode = PLAY;
};

HiveEditor::HiveEditor(HiveProcessor &p) : AudioProcessorEditor(p), hive(p), panel(std::make_unique<Panel>(p))
{
    addAndMakeVisible(*panel);
    notesLabel.setText("MIDI notes", juce::dontSendNotification);
    notesLabel.setColour(juce::Label::textColourId, black);
    notes.addItem("Move every drone", 1);
    notes.addItem("Each latches a drone", 2);
    notes.addItem("Bring drones in while held", 3);
    notes.setTitle("What MIDI notes do");
    notes.setColour(juce::ComboBox::backgroundColourId, juce::Colours::white);
    notes.setColour(juce::ComboBox::textColourId, black);
    notes.setColour(juce::ComboBox::arrowColourId, black);
    notes.setColour(juce::ComboBox::outlineColourId, black.withAlpha(0.4f));
    notes.onChange = [this] { auto *q = hive.notes; const int v = notes.getSelectedId() - 1; if (v >= 0 && v != q->cell.value.load()) q->beginChangeGesture(), q->setValueNotifyingHost(q->norm(v)), q->endChangeGesture(); };
    follow.setColour(juce::ToggleButton::textColourId, black);
    follow.setColour(juce::ToggleButton::tickColourId, black);
    follow.setColour(juce::ToggleButton::tickDisabledColourId, black.withAlpha(0.5f));
    follow.onClick = [this] { auto *q = hive.follow; q->beginChangeGesture(); q->setValueNotifyingHost(follow.getToggleState() ? 1.0f : 0.0f); q->endChangeGesture(); };
    guide.setColour(juce::TextButton::buttonColourId, black);
    guide.setColour(juce::TextButton::textColourOffId, yellow);
    guide.onClick = [] { juce::URL("https://bestchickcorea.github.io/hivegrind-fm1/manual/#plugin").launchInDefaultBrowser(); };
    for (juce::Component *c : std::initializer_list<juce::Component *>{&notesLabel, &notes, &follow, &guide}) addAndMakeVisible(c);
    const float z = hive.zoom;
    setResizable(true, true);
    setResizeLimits(W / 2, (H + STRIP) / 2, W * 2, (H + STRIP) * 2);
    getConstrainer()->setFixedAspectRatio((double)W / (H + STRIP));
    setSize(juce::roundToInt(W * z), juce::roundToInt((H + STRIP) * z));
    hive.watched = true;
    startTimerHz(30);
    timerCallback();
}
HiveEditor::~HiveEditor() { hive.watched = false; }
void HiveEditor::resized()
{
    const float s = (float)getWidth() / W;
    hive.zoom = s;
    panel->setTransform(juce::AffineTransform::scale(s).translated(0, STRIP * s));
    const auto at = [s](int x, int y, int w, int h) { return juce::Rectangle<int>(juce::roundToInt(x * s), juce::roundToInt(y * s), juce::roundToInt(w * s), juce::roundToInt(h * s)); };
    notesLabel.setFont(font(13.0f * s));
    notesLabel.setBounds(at(352, 14, 86, 30));
    notes.setBounds(at(436, 15, 204, 28));
    follow.setBounds(at(660, 14, 230, 30));
    guide.setBounds(at(904, 14, 80, 30));
}
void HiveEditor::paint(juce::Graphics &g)
{
    const float s = (float)getWidth() / W;
    g.fillAll(yellow);
    g.addTransform(juce::AffineTransform::scale(s));
    g.setColour(black);
    g.setFont(font(27.0f));
    g.drawText("Hivegrind FM1", 18, 10, 200, 36, juce::Justification::centredLeft);
    g.setFont(font(12.0f));
    g.setColour(Colour(0xff575231));
    g.drawText(juce::String("firmware ") + hive::firmwareVersion(), 214, 17, 130, 28, juce::Justification::centredLeft);
}
void HiveEditor::timerCallback()
{
    if (notes.getSelectedId() != hive.notes->cell.value.load() + 1) notes.setSelectedId(hive.notes->cell.value.load() + 1, juce::dontSendNotification);
    follow.setToggleState(hive.follow->cell.value.load() != 0, juce::dontSendNotification);
    const auto blits = now.p.blits;
    const auto said = now.said;
    hive.look(now);
    if (!now.count || now.count == count) return;
    if (!count || now.p.blits != blits) panel->screen.show(now.screen);
    count = now.count;
    panel->show(now.p);
    panel->knobs[0]->repaint();
    if (now.said != said) {
        panel->screen.setDescription(now.said);
        if (auto *h = panel->screen.getAccessibilityHandler()) h->notifyAccessibilityEvent(juce::AccessibilityEvent::textChanged);
        juce::AccessibilityHandler::postAnnouncement(now.said, juce::AccessibilityHandler::AnnouncementPriority::medium);
    }
}
