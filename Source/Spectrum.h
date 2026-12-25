#pragma once
#include "Processor.h"
#include <juce_dsp/juce_dsp.h>

namespace lowpasss {
// The audio thread only feeds the low-rate stereo FIFO. Everything below runs
// on the editor thread, including the time-based release when the host stops.
class Spectrum {
    static constexpr int fftSize = 2048, windowSize = 768;
    juce::dsp::FFT fft{11};
    std::array<SpectrumSample, windowSize> ring{};
    std::array<float, fftSize * 2> tmp{};
    std::array<float, windowSize> window{};
    int write = 0, remaining = 0;
    static constexpr float floorDb = -100.f;
    float idleTime = 0;

  public:
    static constexpr int points = 504;
    static float hzAt(float u) { return 5.f * std::pow(24.f, u); }
    static float position(float f) { return std::log(f / 5.f) / std::log(24.f); }
    using Trace = std::array<float, points + 1>;
    Trace before, after;
    Spectrum() {
        clear();
        for (int i = 0; i < windowSize; ++i)
            window[i] = .5f - .5f * std::cos(juce::MathConstants<float>::twoPi * i / windowSize);
    }
    void clear() {
        write = remaining = 0;
        idleTime = 0;
        ring.fill({});
        before.fill(floorDb);
        after.fill(floorDb);
    }
    void forgetHistory() {
        if (remaining)
            ring.fill({});
        write = remaining = 0;
    }
    bool advance(Meter &meter, float dt) {
        const auto rate = meter.rate.load();
        const int n = meter.fifo.getNumReady();
        const bool quiet = meter.quiet.load();
        if (n > 0) {
            const auto slots = meter.fifo.read(n);
            if (!quiet) {
                slots.forEach([&](int i) {
                    ring[write] = meter.samples[i];
                    write = (write + 1) % windowSize;
                });
                remaining = windowSize;
            }
            idleTime = 0;
        } else if (!quiet && remaining && (idleTime += dt) <= meter.grace.load()) {
            // Hold between host blocks. Never age an old FFT through silence.
            return false;
        }
        if (quiet || n == 0)
            forgetHistory();
        bool redraw = false;
        const float attack = 1.f - std::exp(-dt / .022f);
        const float release = 1.f - std::exp(-dt / .100f);
        for (int trace = 0; trace < 2; ++trace) {
            Trace power{};
            if (remaining) {
                for (int ch = 0; ch < 2; ++ch) {
                    tmp.fill(0);
                    for (int i = 0; i < windowSize; ++i) {
                        auto v = ring[(write + i) % windowSize];
                        auto s = trace ? v.after : v.before;
                        tmp[i] = window[i] * (ch ? s.r : s.l);
                    }
                    fft.performFrequencyOnlyForwardTransform(tmp.data(), true);
                    for (int j = 0; j <= points; ++j) {
                        const float bin = hzAt((float)j / points) * fftSize / rate;
                        const int k = std::clamp((int)bin, 0, fftSize / 2 - 1);
                        const float v = tmp[k] + (bin - k) * (tmp[k + 1] - tmp[k]);
                        power[j] += v * v;
                    }
                }
            }
            auto &out = trace ? after : before;
            for (int j = 0; j <= points; ++j) {
                float target = floorDb;
                if (remaining) {
                    float band = 0;
                    for (int k = -3; k <= 3; ++k)
                        band += (4 - std::abs(k)) * power[std::clamp(j + k, 0, points)];
                    const float f = hzAt((float)j / points) / Meter::poleHz;
                    const float db = 10 * std::log10(1.e-12f + band / (2 * windowSize * windowSize)) +
                                     10 * Meter::stages * std::log10(1 + f * f);
                    target = std::clamp(db, floorDb, 12.f);
                }
                // Follow attacks promptly. Limit the initial downward velocity
                // and ease into the new level instead of snapping to silence.
                float &current = out[j];
                const float delta = target - current;
                if (std::abs(delta) > .02f) {
                    redraw |= current > -88.f || target > -88.f;
                    current += delta > 0 ? delta * attack : std::max(-(remaining ? 98.f : 190.f) * dt, delta * release);
                } else
                    current = target;
            }
        }
        return redraw;
    }
};
} // namespace lowpasss
