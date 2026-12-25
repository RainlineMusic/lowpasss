#include "Spectrum.h"
#include "LowpasssFonts.h"
#if !JUCE_MAC
#include <juce_opengl/juce_opengl.h>
#endif

namespace lowpasss {
#if JUCE_MAC
struct MacPlot;
void removePlot(MacPlot*);
bool updatePlot(MacPlot*&, void*, float, float, float, float, const float*, const float*, int, bool);
#endif
namespace {
using Rect = juce::Rectangle<float>;
using Point = juce::Point<float>;
using Stroke = juce::PathStrokeType;
using Gradient = juce::ColourGradient;
juce::Colour grey(int n, float opacity = 1.f) {
    return juce::Colour::greyLevel(n / 255.f).withAlpha(opacity);
}
constexpr int points = Spectrum::points;
constexpr float width = 960, height = 540;
const Rect graph{58, 84, 870, 390};
const Rect power{886, 11, 52, 50};
constexpr float right = 928, bottom = 474;
float xHz(float f) { return graph.getX() + graph.getWidth() * Spectrum::position(f); }
float yDb(float db) { return graph.getY() - db * graph.getHeight() / 84.f; }
Rect labelAt(float x) { return {std::clamp(x - 48.f, 9.f, width - 105.f), 478, 96, 44}; }
bool major(int f) {
    for (auto tick : {5, 10, 15, 20, 25, 30, 40, 50, 60, 80, 100, 120})
        if (f == tick)
            return true;
    return false;
}
} // namespace

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
    Processor &p;
#if !JUCE_MAC
    juce::OpenGLContext gl;
#endif
    Spectrum spectrum;
#if JUCE_MAC
    MacPlot* plot = nullptr;
    bool layered = false;
    inline static int openEditors = 0;
    double analysedAt = 0;
    bool present(bool changed) {
        auto* peer = getPeer();
        if (!peer) return false;
        auto& root = peer->getComponent();
        auto r = root.getLocalArea(this, graph * scale());
        return updatePlot(plot, peer->getNativeHandle(), r.getX(), r.getY(), r.getWidth(), r.getHeight(),
                          spectrum.before.data(), spectrum.after.data(), points+1, changed);
    }
#endif
    unsigned generation = 0;
    bool dragging = false, pressed = false, powerHot = false, lineHot = false;
    float startX = 0, startValue = 0;
    float hover = 0, grip = 0, enabled = 1, lastHz = -1;
    double lastTime = 0;
    float scale() const { return std::min(getWidth() / width, getHeight() / height); }
    Point local(Point point) const { return point / scale(); }
    float cutoffX() const { return xHz(p.frequency->get()); }
    using Face = juce::Typeface::Ptr;
    const Face regular = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeMedium_ttf,
                                                                 LowpasssFonts::ManropeMedium_ttfSize);
    const Face digits = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeBold_ttf,
                                                                LowpasssFonts::ManropeBold_ttfSize);
    const Face brand = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeExtraBold_ttf,
                                                               LowpasssFonts::ManropeExtraBold_ttfSize);
    juce::TextEditor input;
    bool editing = false, sizing = true, dirtySize = false;
    int seenWidth = 0;
    double saveAfter = 0, pollAfter = 0;
    // Editors share the message thread. The file also covers other host processes.
    static int& sharedWidth() {
        static int value = 0;
        return value;
    }
    static juce::File sizeFile() {
        auto root = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        root = root.getChildFile("Application Support");
       #endif
        return root.getChildFile("Rainline Music/ibenji sauce/window-width.txt");
    }
    static int readWidth() {
        const int w = sizeFile().loadFileAsString().getIntValue();
        return w >= 640 && w <= 3840 ? w : 0;
    }
    void saveWidth() {
        if (dirtySize && sharedWidth() == seenWidth) {
            auto f = sizeFile();
            if (f.getParentDirectory().createDirectory().wasOk())
                f.replaceWithText(juce::String(seenWidth));
        }
        dirtySize = false;
    }
    void applyWidth(int saved) {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        auto* display = getPeer() ? displays.getDisplayForRect(getScreenBounds()) : displays.getPrimaryDisplay();
        const auto area = display ? display->userBounds.toNearestInt() : juce::Rectangle<int>(0, 0, 1920, 1080);
        const int maxWidth = std::clamp(std::min(area.getWidth()-32, (area.getHeight()-72)*16/9),640,3840);
        const int w = std::clamp(saved ? saved : juce::roundToInt(area.getHeight() * .55f / 9.f) * 16,640,maxWidth);
        seenWidth = saved;
        sizing = true;
        setSize(w, juce::roundToInt(w * 9.f / 16.f));
        sizing = false;
    }
    void syncWidth(double now) {
        if (dirtySize && now >= saveAfter)
            saveWidth();
        if (now >= pollAfter && !dirtySize) {
            pollAfter = now + .6;
            // Do not read an older on-disk width during another editor's drag.
            if (now >= lastResize() + .5) {
                if (int w = readWidth())
                    sharedWidth() = w;
            }
        }
        if (seenWidth != sharedWidth()) {
            dirtySize = false;
            applyWidth(sharedWidth());
        }
    }
    static double& lastResize() {
        static double t = 0;
        return t;
    }
    void positionInput() {
        const float k = scale();
        const auto mid = labelAt(cutoffX()).getCentreX();
        const float inset = p.frequency->get() < 10 ? 6.5f : 0.f;
        input.setBounds(Rect((mid-51-inset)*k,479*k,69*k,40*k).toNearestInt());
        input.applyFontToAllText(juce::Font(juce::FontOptions(digits).withHeight(30*k)).withExtraKerningFactor(.012f));
    }
    void beginEntry() {
        endDrag();
        editing = true;
        input.setText(juce::String(p.frequency->get(),1),false);
        positionInput();
        input.setVisible(true);
        if (isShowing()) input.grabKeyboardFocus();
        input.selectAll();
        repaint();
    }
    void finishEntry(bool commit) {
        if (!editing) return;
        editing = false;
        const auto value = input.getText().replaceCharacter(',', '.');
        input.setVisible(false);
        if (commit && value.containsAnyOf("0123456789") && value.retainCharacters(".").length() <= 1)
            change(value.getFloatValue());
        repaint();
    }
    void text(juce::Graphics &g, const juce::String &s, Rect box, float size, int shade,
              int align = juce::Justification::centred, Face face = {}, float spacing = 0.f) const {
        g.setColour(grey(shade));
        g.setFont(juce::Font(juce::FontOptions(face ? face : regular).withHeight(size))
                      .withExtraKerningFactor(spacing));
        g.drawText(s, box, align, false);
    }
    void spectrumPath(juce::Graphics &g, const Spectrum::Trace &data, bool output) const {
        if (*std::max_element(data.begin(), data.end()) < -87)
            return;
        const float dx = graph.getWidth() / points;
        juce::Path edge;
        edge.preallocateSpace(points * 5 + 4);
        Point last{graph.getX(), yDb(data[0])};
        edge.startNewSubPath(last);
        for (int i = 1; i <= points; ++i) {
            const Point current{graph.getX() + dx * i, yDb(data[i])};
            edge.quadraticTo(last, (last + current) * .5f);
            last = current;
        }
        edge.lineTo(last);
        auto fill = edge;
        fill.lineTo(right, bottom + 100);
        fill.lineTo(graph.getX(), bottom + 100);
        fill.closeSubPath();
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(graph.toNearestInt());
        Gradient fade(grey(250, output ? .39f : .19f), 0, graph.getY(), grey(175, 0), 0, bottom, false);
        fade.addColour(.37, grey(215, output ? .205f : .098f));
        fade.addColour(.74, grey(176, output ? .065f : .032f));
        g.setGradientFill(fade);
        g.fillPath(fill);
       #if !JUCE_MAC
        if (output) {
            for (float w : {13.f, 8.f, 4.5f, 2.7f}) {
                g.setColour(grey(240, w > 6 ? .022f : .055f));
                g.strokePath(edge, Stroke(w, Stroke::curved));
            }
        }
       #endif
        g.setColour(grey(output ? 246 : 137));
        g.strokePath(edge, Stroke(output ? 1.55f : 1.10f, Stroke::curved));
    }
    void paintGrid(juce::Graphics &g, Rect label) const {
        Gradient back(juce::Colour(0xff17181a), width * .53f, 135, juce::Colour(0xff0c0d0f), width * .53f,
                      600, true);
        g.setGradientFill(back);
        g.fillAll();
        for (int d = 0; d <= 84; d += 6) {
            const float y = yDb(-float(d));
            const bool strong = d % 12 == 0;
            g.setColour(grey(240, strong ? .096f : .038f));
            g.fillRect(graph.getX(), y - .4f, graph.getWidth(), .8f);
            if (strong)
                text(g, juce::String(-d), {6, y - 11, 39, 22}, 16.6f, 158, juce::Justification::centredRight);
        }
        for (int f = 5; f <= 120; ++f) {
            const bool strong = major(f);
            if (!strong && ((f > 50 && f % 5) || (f > 25 && f % 2)))
                continue;
            const auto x = xHz((float)f);
            const auto grid = grey(240, strong ? .09f : .039f);
            Gradient grad(grid.withAlpha(0.f), 0, 48, grid.withAlpha(0.f), 0, bottom + 11, false);
            grad.addColour(.105, grid);
            grad.addColour(.94, grid);
            g.setGradientFill(grad);
            g.fillRect(x - .4f, 48.f, .8f, bottom - 37);
            if (strong && !label.expanded(14, 0).contains(x, 499.f))
                text(g, juce::String(f), {x - 19, 486, 38, 28}, 17.f, 172);
        }
    }
    void paintPower(juce::Graphics &g) const {
        const auto centre = power.getCentre();
        const float r = pressed ? 17.f : 19.f + 1.5f * hover;
        const auto circle = Rect(2 * r, 2 * r).withCentre(centre);
        const float light = pressed ? .025f : .034f + .082f * hover;
        Gradient button(grey(255, light), 0, circle.getY(), grey(230, light * .26f), 0, circle.getBottom(),
                        false);
        g.setGradientFill(button);
        g.fillEllipse(circle);
        g.setColour(grey(244, .09f + hover * .18f));
        g.drawEllipse(circle, .85f);
        const auto x = centre.x, y = centre.y + (pressed ? 1.f : 0.f);
        juce::Path icon;
        icon.addCentredArc(x, y + .9f, 8.35f, 8.35f, 0, .59f, 5.693f, true);
        icon.startNewSubPath(x, y - 9.5f);
        icon.lineTo(x, y - .75f);
        g.setColour(grey(255, .32f + .62f * enabled + (.06f + .32f * (1.f - enabled)) * hover));
        g.strokePath(icon, Stroke(1.75f, Stroke::curved, Stroke::rounded));
    }
    void paintFilter(juce::Graphics &g, float hz, float x) const {
        const auto y = yDb(-3.0103f);
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(graph.expanded(2).toNearestInt());
            juce::Path curve;
            // One straight 27 dB/oct segment, tangent to the rounded passband.
            curve.startNewSubPath(graph.getX(), yDb(-3.0103f + 27.f * std::log2(5.f / hz)));
            curve.lineTo(x, y);
            const float dx = graph.getWidth() * std::log(2.f) / std::log(24.f);
           #if JUCE_MAC
            for (float xx = x + 3; xx < std::min(right, x + 240.f); xx += 3)
           #else
            for (float xx = x + 1; xx < right; xx += 1)
           #endif
                curve.lineTo(xx, yDb(-3.0103f * std::exp(-27.f * (xx - x) / (dx * 3.0103f))));
            curve.lineTo(right, yDb(-3.0103f * std::exp(-27.f * (right - x) / (dx * 3.0103f))));
            g.setColour(grey(0, .27f + .21f * enabled));
            g.strokePath(curve, Stroke(3.35f, Stroke::curved));
            g.setColour(grey(253, .28f + .68f * enabled));
            g.strokePath(curve, Stroke(1.58f, Stroke::curved));
        }
        const float opacity = .30f + .48f * enabled + .19f * grip;
        g.setColour(grey(0, .35f));
        g.fillRect(x - 1, graph.getY(), 2.f, bottom + 6 - graph.getY());
        g.setColour(grey(245, opacity));
        g.fillRect(x - .52f, graph.getY(), 1.04f, bottom + 6 - graph.getY());
        const float r = 5.55f + grip * 1.35f;
        const float glow = 12.f + grip * 9.f;
        g.setGradientFill(Gradient(grey(255, .09f + grip * .19f), x, y, grey(255, 0.f), x + glow, y, true));
        g.fillEllipse(x - glow, y - glow, glow * 2, glow * 2);
        g.setColour(grey(14));
        g.fillEllipse(x - r - 1, y - r - 1, r * 2 + 2, r * 2 + 2);
        g.setColour(grey(155 + int(100 * enabled)));
        g.drawEllipse(x - r, y - r, r * 2, r * 2, 1.9f);
        if (grip > .01f) {
            g.setColour(grey(250, grip));
            g.fillEllipse(x - 2, y - 2, 4, 4);
        }
        const float mid = labelAt(x).getCentreX();
        const auto number = juce::String(hz, 1);
        const float inset = hz < 10 ? 6.5f : 0.f;
        if (!editing)
            text(g, number, {mid - 49 - inset, 479, 67, 40}, 30, 147 + int(105 * enabled),
             juce::Justification::centredRight, digits, .012f);
        text(g, "Hz", {mid + 26 - inset, 487, 28, 28}, 18.5f, 124 + int(54 * enabled),
             juce::Justification::centredLeft);
    }
    void discardQueue() {
        auto stale = p.meter.fifo.read(p.meter.fifo.getNumReady());
        juce::ignoreUnused(stale);
    }

  public:
    explicit Editor(Processor &proc) : AudioProcessorEditor(proc), p(proc) {
        setOpaque(true);
        setResizable(true, false);
        getConstrainer()->setFixedAspectRatio(width / height);
        setResizeLimits(640, 360, 3840, 2160);
        addChildComponent(input);
        input.setMultiLine(false);
        input.setBorder(juce::BorderSize<int>(0));
        input.setIndents(0,0);
        input.setJustification(juce::Justification::centredRight);
        input.setInputRestrictions(6,"0123456789.,");
        input.setOpaque(false);
        for (auto id : {juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId,
                        juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId})
            input.setColour(id,juce::Colours::transparentBlack);
        input.setColour(juce::TextEditor::textColourId,grey(252));
        input.setColour(juce::TextEditor::highlightColourId,grey(240,.23f));
        input.setColour(juce::TextEditor::highlightedTextColourId,grey(255));
        input.setColour(juce::CaretComponent::caretColourId,grey(245));
        input.onReturnKey = [this]{ finishEntry(true); };
        input.onEscapeKey = [this]{ finishEntry(false); };
        input.onFocusLost = [this]{ finishEntry(true); };
        if (!sharedWidth()) sharedWidth() = readWidth();
        applyWidth(sharedWidth());
        setWantsKeyboardFocus(true);
        setTitle("ibenji sauce");
        enabled = p.bypass->get() ? 0.f : 1.f;
        generation = p.meter.generation.load();
        discardQueue();
#if !JUCE_MAC
        gl.setComponentPaintingEnabled(true);
        gl.setContinuousRepainting(false);
        gl.attachTo(*this);
#endif
        p.meter.watching.store(true);
       #if JUCE_MAC
        ++openEditors;
        startTimerHz(60);
       #else
        startTimerHz(45);
       #endif
    }
    void resized() override {
        if (editing) positionInput();
        if (sizing || getWidth() < 640 || getWidth() > 3840 || std::abs(getHeight()-getWidth()*9.f/16) > 2)
            return;
        dirtySize = true;
        seenWidth = sharedWidth() = getWidth();
        lastResize() = juce::Time::getMillisecondCounterHiRes() * .001;
        saveAfter = lastResize()+.22;
    }
    ~Editor() override {
        input.onFocusLost = nullptr;
        saveWidth();
        stopTimer();
       #if JUCE_MAC
        --openEditors;
        removePlot(plot);
       #endif
        p.meter.watching.store(false);
#if !JUCE_MAC
        gl.detach();
#endif
        endDrag();
    }
#if JUCE_MAC
    bool wantsLayerBackedView() const override { return true; }
#endif
    void timerCallback() override {
        const auto time = juce::Time::getMillisecondCounterHiRes();
        const float dt = lastTime > 0 ? std::clamp(float((time - lastTime) * .001), .001f, .12f) : 1.f / 45;
        lastTime = time;
        syncWidth(time * .001);
       #if JUCE_MAC
        if (!isShowing()) {
            discardQueue();
            spectrum.clear();
            analysedAt = 0;
            return;
        }
       #endif
        advance(dt);
    }
    void advance(float dt) {
        const auto gen = p.meter.generation.load();
        bool changed = gen != generation;
        if (changed) {
            generation = gen;
            discardQueue();
            spectrum.forgetHistory();
        }
       #if JUCE_MAC
        // Rate-limit analysis, never mouse handling. A slow host drops
        // display frames rather than queuing an additional paint per window.
        const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
        const double period = openEditors > 1 ? .029 : .014;
        if (changed || now - analysedAt >= period) {
            const auto elapsed = float(std::clamp(now - analysedAt, .001, .12));
            const bool fresh = spectrum.advance(p.meter, analysedAt ? elapsed : dt);
            analysedAt = now;
            const bool visible = present(fresh || changed || !layered);
            changed = changed || visible != layered || (!visible && fresh);
            layered = visible;
        }
       #else
        changed |= spectrum.advance(p.meter, dt);
       #endif
        auto ease = [&](float &v, bool on) {
            const float target = on ? 1.f : 0.f;
            if (v == target)
                return;
            changed = true;
            v += (target - v) * (1.f - std::exp(-dt / .066f));
            if (std::abs(target - v) < .004f)
                v = target;
        };
        ease(hover, powerHot);
        ease(grip, lineHot || dragging);
        ease(enabled, !p.bypass->get());
        const float hz = p.frequency->get();
        if (editing && hz != lastHz) positionInput();
        if (changed || hz != lastHz)
            repaint();
        lastHz = hz;
    }
    void paint(juce::Graphics &g) override {
        g.fillAll(juce::Colour(0xff0c0d0f));
        g.addTransform(juce::AffineTransform::scale(scale()));
        const float hz = p.frequency->get(), x = xHz(hz);
        paintGrid(g, labelAt(x));
        text(g, "ibenji sauce", {29, 10, 260, 47}, 35.5f, 248, juce::Justification::centredLeft, brand, -.028f);
        if (enabled < .5f)
            text(g, "BYPASS", {791, 20, 88, 32}, 14.6f, 153, juce::Justification::centredRight, regular,
                 .10f);
        paintPower(g);
       #if JUCE_MAC
        if (!layered)
       #endif
        {
            spectrumPath(g, spectrum.before, false);
            spectrumPath(g, spectrum.after, true);
        }
        paintFilter(g, hz, x);
    }
    void endDrag() {
        if (dragging) {
            dragging = false;
            p.frequency->endChangeGesture();
        }
    }
    void setHz(float hz) {
        const auto v = p.frequency->convertTo0to1(std::clamp(hz, 5.f, 80.f));
        if (v != p.frequency->convertTo0to1(p.frequency->get()))
            p.frequency->setValueNotifyingHost(v);
        repaint();
    }
    void change(float hz) {
        p.frequency->beginChangeGesture();
        setHz(hz);
        p.frequency->endChangeGesture();
    }
    void toggle() {
        p.bypass->beginChangeGesture();
        p.bypass->setValueNotifyingHost(p.bypass->get() ? 0.f : 1.f);
        p.bypass->endChangeGesture();
        repaint();
    }
    void mouseMove(const juce::MouseEvent &e) override {
        const auto pt = local(e.position);
        powerHot = power.contains(pt);
        lineHot = pt.y >= 64 && (std::abs(pt.x - cutoffX()) < 11 || labelAt(cutoffX()).contains(pt));
        setMouseCursor(powerHot     ? juce::MouseCursor::PointingHandCursor
                       : labelAt(cutoffX()).contains(pt) ? juce::MouseCursor::IBeamCursor
                       : pt.y >= 64 ? juce::MouseCursor::LeftRightResizeCursor
                                    : juce::MouseCursor::NormalCursor);
    }
    void mouseExit(const juce::MouseEvent &) override { lineHot = powerHot = false; }
    void mouseDown(const juce::MouseEvent &e) override {
        if (!e.mods.isLeftButtonDown())
            return;
        const auto pt = local(e.position);
        finishEntry(true);
        if (power.contains(pt)) {
            pressed = powerHot = true;
            repaint();
            return;
        }
        if (pt.y < 64)
            return;
        if (e.getNumberOfClicks() > 1) {
            if (labelAt(cutoffX()).contains(pt)) beginEntry();
            else change(25);
            return;
        }
        dragging = true;
        startX = pt.x;
        startValue = Spectrum::position(p.frequency->get());
        if (!labelAt(cutoffX()).contains(pt) && std::abs(pt.x - cutoffX()) > 10)
            startValue = std::clamp((pt.x - graph.getX()) / graph.getWidth(), 0.f, Spectrum::position(80.f));
        p.frequency->beginChangeGesture();
        mouseDrag(e);
    }
    void mouseDrag(const juce::MouseEvent &e) override {
        const auto pt = local(e.position);
        if (pressed) {
            powerHot = power.contains(pt);
            return;
        }
        if (!dragging)
            return;
        const float factor = e.mods.isShiftDown() ? .15f : 1.f;
        startValue = std::clamp(startValue + factor * (pt.x - startX) / graph.getWidth(), 0.f,
                                Spectrum::position(80.f));
        startX = pt.x;
        setHz(Spectrum::hzAt(startValue));
    }
    void mouseUp(const juce::MouseEvent &e) override {
        endDrag();
        mouseMove(e);
        if (pressed && powerHot)
            toggle();
        pressed = false;
        repaint();
    }
    void mouseWheelMove(const juce::MouseEvent &e, const juce::MouseWheelDetails &w) override {
        if (editing || dragging || pressed || w.deltaY == 0 || local(e.position).y < 64)
            return;
        change(p.frequency->get() + std::copysign(e.mods.isShiftDown() ? .1f : 1.f, w.deltaY));
    }
    bool keyPressed(const juce::KeyPress &k) override {
        if (editing || dragging || pressed || k.getModifiers().isCommandDown() || k.getModifiers().isAltDown())
            return false;
        const int c = k.getKeyCode();
        if (c == juce::KeyPress::leftKey || c == juce::KeyPress::rightKey) {
            change(p.frequency->get() + (c == juce::KeyPress::leftKey ? -1.f : 1.f) *
                                            (k.getModifiers().isShiftDown() ? .1f : 1.f));
            return true;
        }
        if (k.getTextCharacter() == 'b' || k.getTextCharacter() == 'B') {
            toggle();
            return true;
        }
        return false;
    }
};
juce::AudioProcessorEditor *Processor::createEditor() { return new Editor(*this); }
} // namespace lowpasss
