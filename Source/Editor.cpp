#include "Processor.h"
#include "LowpasssFonts.h"
#include <juce_opengl/juce_opengl.h>
#include <juce_dsp/juce_dsp.h>

namespace lowpasss {
namespace {
using Rect = juce::Rectangle<float>;
constexpr int points = 450;
float hzAt(float u) { return 5.f * std::pow(24.f, u); }
float position(float f) { return std::log(f / 5.f) / std::log(24.f); }
auto grey(int n) { return juce::Colour::greyLevel(n / 255.f); }

class Spectrum {
    static constexpr int fftSize = 4096, windowSize = 960;
    juce::dsp::FFT fft{12};
    std::array<SpectrumSample, windowSize> ring{};
    std::array<float, fftSize * 2> tmp{};
    std::array<float, windowSize> window{};
    int write = 0;

  public:
    using Trace = std::array<float, points + 1>;
    Trace before, after;
    Spectrum() {
        before.fill(-104);
        after.fill(-104);
        for (int i = 0; i < windowSize; ++i)
            window[i] = .5f - .5f * std::cos(juce::MathConstants<float>::twoPi * i / windowSize);
    }
    void push(SpectrumSample v) {
        ring[write] = v;
        write = (write + 1) % windowSize;
    }
    void analyse(float rate) {
        for (int trace = 0; trace < 2; ++trace) {
            Trace power{};
            for (int ch = 0; ch < 2; ++ch) {
                tmp.fill(0);
                for (int i = 0; i < windowSize; ++i) {
                    auto v = ring[(write + i) % windowSize];
                    auto s = trace ? v.after : v.before;
                    tmp[i] = window[i] * (ch ? s.r : s.l);
                }
                fft.performFrequencyOnlyForwardTransform(tmp.data(), true);
                for (int j = 0; j <= points; ++j) {
                    float bin = hzAt((float)j / points) * fftSize / rate;
                    int k = std::clamp((int)bin, 0, fftSize / 2 - 1);
                    float v = tmp[k] + (bin - k) * (tmp[k + 1] - tmp[k]);
                    power[j] += v * v;
                }
            }
            auto &out = trace ? after : before;
            for (int j = 0; j <= points; ++j) {
                float band = 0;
                for (int k = -3; k <= 3; ++k)
                    band += (4 - std::abs(k)) * power[std::clamp(j + k, 0, points)];
                float f = hzAt((float)j / points);
                // Undo the monitor-only three-pole decimation filter's droop.
                float db = 10 * std::log10(1.e-12f + band / (2 * windowSize * windowSize)) +
                           30 * std::log10(1 + f * f / (285 * 285));
                out[j] += (db - out[j]) * (db > out[j] ? .57f : .17f);
            }
        }
    }
};
} // namespace

class Editor final : public juce::AudioProcessorEditor, private juce::Timer {
    Processor &p;
    juce::OpenGLContext gl;
    Spectrum spectrum;
    bool dragging = false, hot = false;
    bool slopeDrag = false, slopeHot = false;
    int startSlope = 1, lastSlope = -1;
    float startY = 0;
    float startX = 0, startValue = 0;
    int emptyFrames = 0;
    float lastHz = -1;
    bool lastBypass = false;
    static constexpr float width = 880, height = 495;
    static inline const Rect graph{48, 73, 812, 354};
    static inline const Rect power{828, 5, 44, 44};
    float scale() const { return getWidth() / width; }
    float cutoffX() const { return graph.getX() + graph.getWidth() * position(p.frequency->get()); }
    Rect labelRect() const { return {std::clamp(cutoffX() - 46.f, 1.f, width - 94), 435, 92, 28}; }
    static float yDb(float db) { return graph.getY() - db * graph.getHeight() / 84; }
    // Keep a vertical drag target even when the knee reaches the left edge.
    juce::Point<float> handle() const {
        const int mode = p.slope->getIndex();
        const float x = cutoffX();
        if (x < 160.f)
            return {x + 84.f, yDb(-14.f - 10.f * mode)};
        const float hx = std::max(120.f, x - 245.f);
        const float f = hzAt((hx - graph.getX()) / graph.getWidth());
        return {hx, yDb(20.f * std::log10(nominal(f, p.frequency->get(), mode)))};
    }
    bool overSlope(juce::Point<float> pt) const {
        auto h = handle();
        return Rect(h.x - 65, h.y - 33, 85, 47).contains(pt);
    }
    using Face = juce::Typeface::Ptr;
    const Face regular = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeMedium_ttf,
                                                                 LowpasssFonts::ManropeMedium_ttfSize);
    const Face digits = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeBold_ttf,
                                                                LowpasssFonts::ManropeBold_ttfSize);
    const Face brand = juce::Typeface::createSystemTypefaceFor(LowpasssFonts::ManropeExtraBold_ttf,
                                                               LowpasssFonts::ManropeExtraBold_ttfSize);
    void text(juce::Graphics &g, const juce::String &s, Rect box, float size, int shade,
              int align = juce::Justification::centred, Face face = {}, float spacing = 0.f) const {
        g.setColour(grey(shade));
        g.setFont(juce::Font(juce::FontOptions(face ? face : regular).withHeight(size))
                      .withExtraKerningFactor(spacing));
        g.drawText(s, box, align, false);
    }
    void spectrumPath(juce::Graphics &g, const Spectrum::Trace &data, bool output) {
        juce::Path edge;
        for (int i = 0; i <= points; ++i) {
            float x = graph.getX() + graph.getWidth() * i / points;
            float y = yDb(data[i]);
            if (i == 0)
                edge.startNewSubPath(x, y);
            else
                edge.lineTo(x, y);
        }
        auto fill = edge;
        fill.lineTo(graph.getRight(), graph.getBottom() + 20);
        fill.lineTo(graph.getX(), graph.getBottom() + 20);
        fill.closeSubPath();
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(graph.toNearestInt());
        auto top = grey(output ? 214 : 155).withAlpha(output ? .40f : .24f);
        auto base = grey(output ? 100 : 82).withAlpha(output ? .015f : .025f);
        juce::ColourGradient gradient(top, 0, yDb(-22), base, 0, graph.getBottom(), false);
        g.setGradientFill(gradient);
        g.fillPath(fill);
        using Stroke = juce::PathStrokeType;
        for (float w : {9.f, 5.f, 2.7f}) {
            g.setColour(grey(output ? 245 : 170).withAlpha(output ? .042f : .026f));
            g.strokePath(edge, Stroke(w, Stroke::curved));
        }
        g.setColour(grey(output ? 243 : 124));
        g.strokePath(edge, Stroke(output ? 1.45f : 1.05f, Stroke::curved));
    }

  public:
    explicit Editor(Processor &proc) : AudioProcessorEditor(proc), p(proc) {
        setOpaque(true);
        setResizable(true, false);
        getConstrainer()->setFixedAspectRatio(width / height);
        setResizeLimits(640, 360, 1760, 990);
        setSize((int)width, (int)height);
        setWantsKeyboardFocus(true);
        setTitle("lowpasss");
        gl.setComponentPaintingEnabled(true);
        gl.setContinuousRepainting(false);
        gl.attachTo(*this);
        p.meter.watching.store(true);
        startTimerHz(30);
    }
    ~Editor() override {
        stopTimer();
        p.meter.watching.store(false);
        gl.detach();
        endDrag();
    }
    void timerCallback() override {
        const int n = p.meter.fifo.getNumReady();
        if (n) {
            auto slots = p.meter.fifo.read(n);
            slots.forEach([&](int i) { spectrum.push(p.meter.samples[i]); });
            emptyFrames = 0;
        } else if ((emptyFrames = std::min(emptyFrames + 1, 61)) <= 60) {
            for (int i = 0; i < 40; ++i)
                spectrum.push({});
        }
        if (emptyFrames <= 60)
            spectrum.analyse(p.meter.rate.load());
        else if (lastHz == p.frequency->get() && lastBypass == p.bypass->get() &&
                 lastSlope == p.slope->getIndex())
            return;
        lastHz = p.frequency->get();
        lastBypass = p.bypass->get();
        lastSlope = p.slope->getIndex();
        repaint();
    }
    void paint(juce::Graphics &g) override {
        g.addTransform(juce::AffineTransform::scale(scale()));
        const auto dark = juce::Colour(0xff0f1012);
        g.fillAll(dark);
        const bool off = p.bypass->get();
        const int mode = p.slope->getIndex();
        const float hz = p.frequency->get(), x = cutoffX();
        const auto readout = labelRect();
        // Keep grid intersections continuous under the header and scales.
        for (int d = 0; d <= 84; d += 6) {
            float y = yDb(-float(d));
            bool major = d % 12 == 0;
            g.setColour(grey(major ? 38 : 29));
            g.fillRect(0.f, y, width, major ? .72f : .54f);
        }
        for (int f = 5; f <= 120; ++f) {
            bool major = f == 5 || f == 10 || f == 15 || f == 20 || f == 25 || f == 30 || f == 40 ||
                         f == 50 || f == 60 || f == 80 || f == 100 || f == 120;
            if (!major && ((f > 50 && f % 5 != 0) || (f > 25 && f % 2 != 0)))
                continue;
            float fx = graph.getX() + position((float)f) * graph.getWidth();
            g.setColour(grey(major ? 32 : 25));
            g.fillRect(fx, 0.f, .67f, height);
            if (major && (fx + 12 < readout.getX() || fx - 12 > readout.getRight()))
                text(g, juce::String(f), {fx - 18, 437, 36, 24}, 16.6f, 180);
        }
        for (int d = 0; d <= 84; d += 12) {
            float y = yDb(-float(d));
            text(g, juce::String(-d), {0, y - 10, 36, 20}, 16.4f, 169, juce::Justification::centredRight);
        }
        text(g, "lowpasss", {22, 4, 162, 43}, 32.5f, 248, juce::Justification::centredLeft, brand, -.007f);
        for (int i = 0; i < 2; ++i) {
            float sx = 663 + 91 * i;
            g.setColour(grey(i ? 242 : 139));
            g.fillRect(sx, 27.f, 18.f, 1.55f);
            text(g, i ? "After" : "Before", {sx + 26, 15, 57, 25}, 18.3f, i ? 241 : 165,
                 juce::Justification::centredLeft);
        }
        g.setColour(grey(off ? 110 : 241));
        juce::Path button;
        button.addCentredArc(850, 27, 8.5f, 8.5f, 0, .62f, 5.663f, true);
        button.startNewSubPath(850, 17);
        button.lineTo(850, 26);
        g.strokePath(
            button, juce::PathStrokeType(1.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (off)
            text(g, "BYPASS", {152, 15, 82, 24}, 13, 165, juce::Justification::centred, regular, .08f);
        spectrumPath(g, spectrum.before, false);
        spectrumPath(g, spectrum.after, true);
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(graph.expanded(2).toNearestInt());
            juce::Path curve;
            for (int i = 0; i <= points; ++i) {
                float u = (float)i / points;
                float y = yDb(20 * std::log10(nominal(hzAt(u), hz, mode)));
                if (i == 0)
                    curve.startNewSubPath(graph.getX(), y);
                else
                    curve.lineTo(graph.getX() + u * graph.getWidth(), y);
            }
            g.setColour(grey(0).withAlpha(.38f));
            g.strokePath(curve, juce::PathStrokeType(3.2f));
            g.setColour(grey(off ? 113 : 238));
            g.strokePath(curve, juce::PathStrokeType(1.55f));
        }
        const auto h = handle();
        const bool active = slopeHot || slopeDrag;
        const int shade = off ? 123 : active ? 255 : 218;
        const Rect strip(h.x - 39, h.y - 2, 44, 4);
        g.setColour(dark.withAlpha(.95f));
        g.fillRoundedRectangle(strip.expanded(2.f), 4.f);
        g.setColour(grey(shade));
        g.fillRoundedRectangle(strip, 2.f);
        const auto label = juce::String(12 * (mode + 1)) + " dB/oct";
        const Rect cap(h.x - 74, h.y - 27, 70, 21);
        text(g, label, cap.translated(0, 1), 16, 10, juce::Justification::centredRight);
        text(g, label, cap, 16, shade, juce::Justification::centredRight);
        if (active) {
            const auto time = juce::String(delayMs[mode]) + " ms";
            const Rect below(h.x + 9, h.y + 1, 60, 21);
            text(g, time, below.translated(0, 1), 15, 10, juce::Justification::centredLeft);
            text(g, time, below, 15, off ? 120 : 218, juce::Justification::centredLeft);
        }
        g.setColour(grey(off ? 112 : 222).withAlpha(hot || dragging ? 1.f : .82f));
        g.fillRect(x - .5f, graph.getY(), 1.f, readout.getY() - graph.getY());
        const float y = yDb(-3.0103f), diameter = hot || dragging ? 14.f : 11.f;
        g.setColour(grey(off ? 136 : 249));
        g.fillEllipse(x - diameter / 2, y - diameter / 2, diameter, diameter);
        g.setColour(dark);
        g.fillEllipse(x - diameter / 2 + 1.6f, y - diameter / 2 + 1.6f, diameter - 3.2f, diameter - 3.2f);
        text(g, juce::String(hz, 1), {x - 47, 434, 62, 30}, 27, off ? 137 : 249,
             juce::Justification::centredRight, digits, .035f);
        text(g, "Hz", {x + 23, 438, 27, 24}, 18, off ? 108 : 168, juce::Justification::centredLeft);
    }
    void setSlope(int mode) {
        mode = std::clamp(mode, 0, 2);
        if (mode != p.slope->getIndex())
            p.slope->setValueNotifyingHost(.5f * mode);
        repaint();
    }
    void changeSlope(int mode) {
        p.slope->beginChangeGesture();
        setSlope(mode);
        p.slope->endChangeGesture();
    }
    void endDrag() {
        if (slopeDrag) {
            slopeDrag = false;
            p.slope->endChangeGesture();
            repaint();
        }
        if (dragging) {
            dragging = false;
            p.frequency->endChangeGesture();
            repaint();
        }
    }
    void setHz(float hz) {
        p.frequency->setValueNotifyingHost(p.frequency->convertTo0to1(std::clamp(hz, 5.f, 80.f)));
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
        auto pt = e.position / scale();
        repaint();
        slopeHot = overSlope(pt);
        hot = !slopeHot && pt.y >= 54 && (std::abs(pt.x - cutoffX()) < 10 || labelRect().contains(pt));
        setMouseCursor(slopeHot             ? juce::MouseCursor::UpDownResizeCursor
                       : power.contains(pt) ? juce::MouseCursor::PointingHandCursor
                       : pt.y >= 54         ? juce::MouseCursor::LeftRightResizeCursor
                                            : juce::MouseCursor::NormalCursor);
    }
    void mouseExit(const juce::MouseEvent &) override {
        hot = slopeHot = false;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override {
        const auto pt = e.position / scale();
        if (power.contains(pt)) {
            toggle();
            return;
        }
        if (overSlope(pt)) {
            if (e.getNumberOfClicks() > 1) {
                changeSlope(1);
                return;
            }
            startY = pt.y;
            startSlope = p.slope->getIndex();
            slopeDrag = true;
            p.slope->beginChangeGesture();
            repaint();
            return;
        }
        if (pt.y < 54)
            return;
        if (e.getNumberOfClicks() > 1) {
            change(25);
            return;
        }
        dragging = true;
        startX = pt.x;
        startValue = position(p.frequency->get());
        if (!labelRect().contains(pt) && std::abs(pt.x - cutoffX()) > 10)
            startValue = (pt.x - graph.getX()) / graph.getWidth();
        p.frequency->beginChangeGesture();
        mouseDrag(e);
    }
    void mouseDrag(const juce::MouseEvent &e) override {
        if (slopeDrag) {
            const auto delta = (e.position.y / scale() - startY) / 36.f;
            const int next = startSlope + juce::roundToInt(delta);
            const auto current = p.slope->getIndex();
            if (std::abs(startSlope + delta - current) > .56f)
                setSlope(next);
            return;
        }
        if (!dragging)
            return;
        const float factor = e.mods.isShiftDown() ? .15f : 1.f;
        setHz(hzAt(std::clamp(startValue + factor * (e.position.x / scale() - startX) / graph.getWidth(), 0.f,
                              1.f)));
    }
    void mouseUp(const juce::MouseEvent &e) override {
        endDrag();
        mouseMove(e);
    }
    void mouseWheelMove(const juce::MouseEvent &e, const juce::MouseWheelDetails &w) override {
        if (dragging || slopeDrag || w.deltaY == 0)
            return;
        if (overSlope(e.position / scale()))
            changeSlope(p.slope->getIndex() + (w.deltaY > 0 ? -1 : 1));
        else
            change(p.frequency->get() + std::copysign(e.mods.isShiftDown() ? .1f : 1.f, w.deltaY));
    }
    bool keyPressed(const juce::KeyPress &k) override {
        if (dragging || slopeDrag)
            return false;
        if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::downKey) {
            changeSlope(p.slope->getIndex() + (k.getKeyCode() == juce::KeyPress::upKey ? -1 : 1));
            return true;
        }
        if (k.getKeyCode() == juce::KeyPress::leftKey || k.getKeyCode() == juce::KeyPress::rightKey) {
            change(p.frequency->get() + (k.getKeyCode() == juce::KeyPress::leftKey ? -1.f : 1.f) *
                                            (k.getModifiers().isShiftDown() ? .1f : 1.f));
            return true;
        }
        if (k.getTextCharacter() == 'b') {
            toggle();
            return true;
        }
        return false;
    }
};
juce::AudioProcessorEditor *Processor::createEditor() { return new Editor(*this); }
} // namespace lowpasss
