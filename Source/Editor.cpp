#include "Processor.h"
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
    float startX = 0, startValue = 0;
    int emptyFrames = 0;
    float lastHz = -1;
    bool lastBypass = false;
    static constexpr float width = 800, height = 432;
    static inline const Rect graph{49, 66, 719, 322};
    static inline const Rect power{742, 6, 46, 44};
    float scale() const { return getWidth() / width; }
    float cutoffX() const { return graph.getX() + graph.getWidth() * position(p.frequency->get()); }
    Rect labelRect() const { return {std::clamp(cutoffX() - 37.f, 10.f, width - 84), 394, 74, 26}; }
    static float yDb(float db) { return graph.getY() - db * graph.getHeight() / 84; }
    static void text(juce::Graphics &g, juce::String s, Rect box, float size, int shade,
                     int align = juce::Justification::centred, bool bold = false, float spacing = 0) {
        g.setColour(grey(shade));
        g.setFont(juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain))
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
        auto top = grey(output ? 225 : 148).withAlpha(output ? .56f : .38f);
        auto base = grey(output ? 118 : 87).withAlpha(output ? .05f : .09f);
        juce::ColourGradient gradient(top, 0, yDb(-9), base, 0, graph.getBottom(), false);
        g.setGradientFill(gradient);
        g.fillPath(fill);
        using Stroke = juce::PathStrokeType;
        for (float w : {9.f, 5.f, 2.7f}) {
            g.setColour(grey(output ? 245 : 170).withAlpha(output ? .042f : .026f));
            g.strokePath(edge, Stroke(w, Stroke::curved));
        }
        g.setColour(grey(output ? 240 : 139));
        g.strokePath(edge, Stroke(output ? 1.45f : 1.15f, Stroke::curved));
    }

  public:
    explicit Editor(Processor &proc) : AudioProcessorEditor(proc), p(proc) {
        setOpaque(true);
        setResizable(true, false);
        getConstrainer()->setFixedAspectRatio(width / height);
        setResizeLimits(560, 302, 1600, 864);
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
        else if (lastHz == p.frequency->get() && lastBypass == p.bypass->get())
            return;
        lastHz = p.frequency->get();
        lastBypass = p.bypass->get();
        repaint();
    }
    void paint(juce::Graphics &g) override {
        g.fillAll(grey(19));
        g.addTransform(juce::AffineTransform::scale(scale()));
        juce::ColourGradient bg(grey(31), 0, 60, grey(17), 0, height, false);
        g.setGradientFill(bg);
        g.fillRect(Rect(0, 0, width, height));
        const bool off = p.bypass->get();
        const float hz = p.frequency->get(), x = cutoffX();
        text(g, "lowpasss", {22, 6, 160, 40}, 24, 242, juce::Justification::centredLeft, true, -.045f);
        for (int i = 0; i < 2; ++i) {
            float sx = 574 + 81 * i;
            g.setColour(grey(i ? 242 : 131));
            g.fillRect(sx, 26.f, 16.f, 1.6f);
            text(g, i ? "After" : "Before", {sx + 22, 15, 53, 24}, 14, i ? 232 : 173,
                 juce::Justification::centredLeft);
        }
        g.setColour(grey(64));
        g.fillRect(731.f, 17.f, 1.f, 20.f);
        g.setColour(grey(off ? 110 : 241));
        juce::Path button;
        button.addCentredArc(765, 27, 8.5f, 8.5f, 0, .62f, 5.663f, true);
        button.startNewSubPath(765, 17);
        button.lineTo(765, 26);
        g.strokePath(button,
                     juce::PathStrokeType(1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (off)
            text(g, "BYPASS", {128, 14, 80, 25}, 13, 165, juce::Justification::centred, false, .1f);
        const auto readout = labelRect();
        for (int d = 0; d <= 84; d += 6) {
            float y = yDb(-float(d));
            bool major = d % 12 == 0;
            g.setColour(grey(major ? 55 : 39));
            g.fillRect(graph.getX(), y, graph.getWidth(), major ? .85f : .6f);
            if (major)
                text(g, juce::String(-d), {3, y - 10, 35, 20}, 13, 157, juce::Justification::centredRight);
        }
        for (int f : {5, 6, 7, 8, 9, 10, 12, 15, 20, 25, 30, 40, 50, 60, 70, 80, 90, 100, 120}) {
            float fx = graph.getX() + position((float)f) * graph.getWidth();
            bool major = f == 5 || f == 10 || f == 15 || f == 20 || f == 25 || f == 30 || f == 40 ||
                         f == 50 || f == 60 || f == 80 || f == 100 || f == 120;
            g.setColour(grey(major ? 51 : 38));
            g.fillRect(fx, graph.getY(), .7f, graph.getHeight());
            if (major && (fx + 13 < readout.getX() || fx - 13 > readout.getRight()))
                text(g, juce::String(f), {fx - 18, 395, 36, 24}, 14, 177);
        }
        spectrumPath(g, spectrum.before, false);
        spectrumPath(g, spectrum.after, true);
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(graph.expanded(2).toNearestInt());
            juce::Path curve;
            for (int i = 0; i <= points; ++i) {
                float u = (float)i / points;
                float y = yDb(20 * std::log10(nominal(hzAt(u), hz)));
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
        g.setColour(grey(off ? 105 : 225).withAlpha(hot || dragging ? 1.f : .74f));
        g.fillRect(x - .55f, graph.getY(), 1.1f, readout.getY() - graph.getY());
        const float y = yDb(-3.0103f), diameter = hot || dragging ? 14.f : 11.f;
        g.setColour(grey(off ? 136 : 249));
        g.fillEllipse(x - diameter / 2, y - diameter / 2, diameter, diameter);
        g.setColour(grey(26));
        g.fillEllipse(x - 2.5f, y - 2.5f, 5, 5);
        g.setColour(grey(off ? 132 : 239));
        g.fillRoundedRectangle(readout, 4);
        text(g, juce::String(hz, 1) + " Hz", readout, 15, 20, juce::Justification::centred, true);
    }
    void endDrag() {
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
        hot = pt.y >= 54 && (std::abs(pt.x - cutoffX()) < 10 || labelRect().contains(pt));
        setMouseCursor(power.contains(pt) ? juce::MouseCursor::PointingHandCursor
                       : pt.y >= 54       ? juce::MouseCursor::LeftRightResizeCursor
                                          : juce::MouseCursor::NormalCursor);
    }
    void mouseExit(const juce::MouseEvent &) override {
        hot = false;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override {
        const auto pt = e.position / scale();
        if (power.contains(pt)) {
            toggle();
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
        if (!dragging)
            return;
        const float factor = e.mods.isShiftDown() ? .15f : 1.f;
        setHz(hzAt(std::clamp(startValue + factor * (e.position.x / scale() - startX) / graph.getWidth(), 0.f,
                              1.f)));
    }
    void mouseUp(const juce::MouseEvent &) override { endDrag(); }
    void mouseWheelMove(const juce::MouseEvent &e, const juce::MouseWheelDetails &w) override {
        if (!dragging && w.deltaY != 0)
            change(p.frequency->get() + std::copysign(e.mods.isShiftDown() ? .1f : 1.f, w.deltaY));
    }
    bool keyPressed(const juce::KeyPress &k) override {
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
