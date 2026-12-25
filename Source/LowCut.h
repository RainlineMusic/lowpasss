#pragma once
#include <algorithm>
#include <array>
#include "KernelBank.h"
#include "Bank12.h"
#include "Bank36.h"
#include <cmath>
#include <vector>

namespace lowpasss {
struct Pair {
    float l{}, r{};
    Pair operator+(Pair x) const { return {l + x.l, r + x.r}; }
    Pair operator-(Pair x) const { return {l - x.l, r - x.r}; }
    Pair operator*(float s) const { return {l * s, r * s}; }
    float peak() const { return std::max(std::abs(l), std::abs(r)); }
    float power() const { return .5f * (l * l + r * r); }
};
inline float smooth(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3 - 2 * x);
}
// Mode indices match the persisted Slope choice.
inline constexpr std::array<int, 3> delayMs{35, 45, 70};
inline int delaySamples(double rate, int mode) {
    return static_cast<int>(std::lround((rate * delayMs[mode]) / 1000.));
}
inline float nominal(float f, float hz, int mode = 1) {
    if (mode != 1)
        return 1.f / std::sqrt(1.f + std::pow(hz / f, mode == 0 ? 4.94f : 13.f));
    const float q = hz / f;
    const float base = .41421356237f * q * q * q * q * q * q;
    const float shape = .5f * std::clamp((.9f - f / hz) / .32f, 0.f, 1.f);
    const float w = .5f * std::clamp((hz - 15.f) / 5.f, 0.f, 1.f);
    return (1 - w) / (1 + base) + w / (1 + base * std::pow(q, shape));
}

// 0.5 ms analysis frames; all full-rate samples are preserved in the dry path.
class LowCut {
    static constexpr int capacity = 768;
    int delay = 87, lead = 82, mode = 1;
    static constexpr int history = 480;
    int pad = 0, padIndex = 0;
    std::array<Pair, 142> extra{};
    float frameScale = 1, frequency = 0;
    int activeHistory = history;
    struct Frame {
        Pair mean{}, low{}, filtered{}, bass{}, b{};
        float energy{}, peak{}, limit = 1, predicted = 1, onset{}, strength{};
    };
    std::array<Frame, capacity> frames{};
    std::vector<Pair> audio;
    // Five convolved box windows strongly reject images at the frame rate.
    std::vector<float> window;
    void analyse() {
        Pair s{};
        for (int j = 0; j < 5; ++j)
            for (int i = 0; i < hop; ++i)
                s = s + sample(j - 4, i) * window[j * hop + i];
        at(-2).low = s;
        // Correct the small passband droop of the five moving averages.
        at(-3).filtered = at(-3).low + (at(-3).low * 2 - at(-2).low - at(-4).low) * (5.f / 24.f);
    }
    // Cubic interpolation between frame centres. Evaluate the same
    // correction for the safety bound and the final subtraction.
    Pair interpolate(int t, int i) {
        float u = (i + .5f) / hop - .5f;
        if (u < 0) {
            --t;
            u += 1;
        }
        auto a = at(t - 1).b, b = at(t).b, c = at(t + 1).b, d = at(t + 2).b;
        return b + ((c - a) + ((a * 2 - b * 5 + c * 4 - d) + (b * 3 - a - c * 3 + d) * u) * u) * (.5f * u);
    }
    int block = 0, pos = 0, hop = 1;
    float rate = 48000, mix = 1;
    bool initial = true;
    Frame &at(int offset) { return frames[(block + offset + capacity) % capacity]; }
    Pair &sample(int offset, int i) { return audio[((block + offset + capacity) % capacity) * hop + i]; }
    static float ceiling(float x, float c, float p) {
        if (std::abs(c) < 1.e-12f)
            return 1;
        return std::clamp((p + std::copysign(1.f, c) * x) / std::abs(c), 0.f, 1.f);
    }

    std::array<float, 132 + 560 + 1> taps{};
    // Precomputed filters live on a 2 kHz grid. Warp the requested
    // frequency for the actual integer hop, then interpolate coefficients.
    void update(float hz) {
        const float target = std::clamp(hz * frameScale, 5.f, 80.f);
        if (frequency == target)
            return;
        frequency = frequency == 0 || std::abs(target - frequency) < .0002f
                        ? target
                        : frequency + .045f * (target - frequency);
        const float index = mode != 2          ? frequency - 5.f
                            : frequency < 10.f ? 4.f * (frequency - 5.f)
                                               : frequency + 10.f;
        const int row = std::min(mode == 2 ? 89 : 74, int(index));
        const float w = index - float(row);
        activeHistory = mode == 2 ? (frequency >= 25.f ? 280 : 560) : (frequency >= 16.f ? 280 : history);
        auto coefficients = [&](int r) -> const float * {
            return mode == 0 ? kernels12[r] : mode == 1 ? kernels[r] : kernels36[r];
        };
        auto a = coefficients(row), b = coefficients(row + 1);
        for (int i = 0; i <= lead + activeHistory; ++i) {
            const auto v = a[i];
            taps[i] = v + (b[i] - v) * w;
        }
    }
    static constexpr float hold = 21;
    // A treble attack over a continuous bass note should not duck the
    // subsonic correction. Use a smoothed bass track and require the
    // same sinusoidal recurrence before and across the candidate attack.
    bool continuousBass() {
        auto bass = [&](int i) { return at(i).bass; };
        // Fit a single coefficient to the earlier 16 ms. A sinusoid
        // satisfies x[n] + x[n-2D] = 2 cos(wD) x[n-D].
        float xx = 0, xy = 0, yy = 0;
        for (int i = -67; i <= -36; i += 2) {
            auto a = bass(i) + bass(i - 16), b = bass(i - 8);
            xx += b.power();
            yy += a.power();
            xy += .5f * (a.l * b.l + a.r * b.r);
        }
        if (xx < 1.e-10f || xy < 0 || yy - xy * xy / xx > .0008f * xx)
            return false;
        const float coef = std::min(2.f, xy / xx);
        float err = 0;
        for (int i = -35; i <= -3; i += 2)
            err += (bass(i) + bass(i - 16) - bass(i - 8) * coef).power();
        return err < .008f * xx;
    }
    // Slow beating can have high energy contrast without an attack. Compare
    // fourth differences over adjacent 16 ms windows at the analysis rate.
    bool hasAttackDetail(int end) {
        float total = 0, change = 0, previous = 0;
        auto detail = [&](int i) {
            return (at(i).mean + at(i - 4).mean) - (at(i - 1).mean + at(i - 3).mean) * 4.f +
                   at(i - 2).mean * 6.f;
        };
        for (int i = end - 31; i <= end; ++i) {
            auto v = detail(i);
            change += v.power();
            previous += detail(i - 32).power();
            total += at(i).energy;
        }
        // Reject sustained upper partials: stationary sinusoids obey a two-pole recurrence
        // regardless of the initial phase or frequency.
        if (change <= .001f * total)
            return false;
        if (change > 2.f * previous)
            return true;
        float xx = 0, xy = 0, yy = 0;
        Pair a = detail(end - 33), b = detail(end - 32);
        for (int i = end - 31; i <= end; ++i) {
            auto c = detail(i);
            auto d = a + c;
            xx += b.power();
            yy += d.power();
            xy += .5f * (b.l * d.l + b.r * d.r);
            a = b;
            b = c;
        }
        return (yy - xy * xy / std::max(xx, 1.e-25f)) > total * .001f;
    }
    // Aggregate pairs of frames for a 1 ms onset clock. The shorter
    // confirmation window leaves enough time to stop cross-attack leakage.
    void detect() {
        if (block % 2 == 0)
            return;
        auto en = [&](int i) { return (at(2 * i - 1).energy + at(2 * i).energy) * .5f; };
        auto mean = [&](int i) { return (at(2 * i - 1).mean + at(2 * i).mean) * .5f; };
        constexpr int centre = -10;
        auto rise = [&](int n) {
            float v = 0;
            for (int i = 0; i < 8; ++i)
                v += en(n + i) - en(n - 1 - i);
            return v * .125f;
        };
        float v = rise(centre);
        if (v < 1.e-11f || v <= rise(centre - 1) || v < rise(centre + 1))
            return;
        for (int i = 2; i <= 3; ++i)
            if (v < rise(centre + i) || v <= rise(centre - i))
                return;
        float top = 0, base = 0, curvature = 0;
        for (int i = 0; i < 8; ++i)
            top += en(centre + i);
        for (int i = -24; i < -6; ++i)
            base += en(centre + i);
        base /= 18;
        top /= 8;
        if (top < 8 * base || v < .35f * top)
            return;
        for (int i = -8; i <= 8; ++i)
            curvature += (mean(centre + i - 1) + mean(centre + i + 1) - mean(centre + i) * 2).power();
        if (curvature < .0055f * top || (top < 1000.f * base && !hasAttackDetail(-4)) || continuousBass())
            return;
        for (int i = -32; i < -7; ++i)
            if (at(2 * (centre + i) - 1).onset > 0 && at(2 * (centre + i) - 1).strength > .33f * top)
                return;
        int j = centre;
        for (int i = centre - 1; i >= centre - 8; --i)
            if (en(i) < en(j))
                j = i;
        j -= 8;
        auto &f = at(2 * j - 1);
        f.onset = smooth((top - 8 * base) / (.39f * top)) * smooth(v / (.55f * top));
        f.strength = top;
    }
    Pair estimate(int t) {
        float protect = 0;
        int boundary = lead + 1;
        float gate = 1;
        for (int i = -48; i <= std::min(lead, -t); ++i) {
            auto onset = at(t + i).onset;
            if (onset <= 0)
                continue;
            if (i >= 0 && boundary > lead) {
                boundary = i;
                gate = 1 - onset * smooth(i / 10.f);
            }
            protect = std::max(protect, onset * smooth((i + hold * 2) / 8.f) * smooth((8.f - i) / 8.f));
        }
        // For the far edge of the FIR only, an abrupt and still rising
        // signal can be seen before the main detector confirms the onset.
        if (boundary > lead && protect == 0) {
            float past = 0, now = 0;
            for (int i = -54; i < -24; ++i)
                past += at(i).energy;
            for (int i = -19; i <= 0; ++i)
                now += at(i).energy;
            float detail = 0;
            for (int i = -19; i <= 0; ++i)
                detail += (at(i).mean + at(i - 4).mean - at(i - 2).mean * 2).power();
            if (now > 1.e-9f && now > 3.f * past && detail > .0025f * now &&
                (now >= 1000.f * past || hasAttackDetail(0)) && !continuousBass()) {
                float guard = smooth((now - 3.f * past) / (.52f * now));
                int pos = 0;
                for (int i = -20; i < 0; ++i)
                    if (at(i).energy > .06f * now) {
                        pos = i;
                        break;
                    }
                boundary = std::max(3, pos - t - 10);
                gate = 1 - guard * smooth(boundary / 12.f);
            }
        }
        Pair sub{};
        // For preview only, omit future taps beyond the newest filtered frame.
        for (int i = std::max(-lead, t + 3); i <= activeHistory; ++i)
            sub = sub + at(t - i).filtered * (taps[i + lead] * (i <= -boundary ? gate : 1.f));
        return sub * (1 - protect);
    }
    void tick() {
        analyse();
        // Cache a triangular average solely for the bass continuity test.
        Pair sum{};
        for (int k = 0; k < 23; ++k)
            sum = sum + at(-3 - k).filtered * float(12 - std::abs(11 - k));
        at(-3).bass = sum * (1.f / 144.f);
        detect();

        const int t = -delay;
        auto &f = at(t);
        at(t + 2).b = estimate(t + 2);
        float p = 0;
        for (int i = -140; i <= std::min(delay, 140); ++i)
            p = std::max(p, at(t + i).peak);
        p = std::max(f.peak, std::min(1.f, 1.01742f * p));
        for (int i = 0; i < hop; ++i) {
            const auto x = sample(t, i);
            const auto c = interpolate(t, i);
            f.limit = std::min({f.limit, ceiling(x.l, c.l, p), ceiling(x.r, c.r, p)});
        }
        // Stereo-linked constraints apply to the correction only.
        const int j = t - 2;
        auto &g = at(j);
        auto bound = [&](int n) { return std::min({at(n - 1).limit, at(n).limit, at(n + 1).limit}); };
        float left = .5f * (bound(j - 1) + bound(j));
        float right = .5f * (bound(j) + bound(j + 1));

        // Preview the correction inside the existing delay. A tapered bound
        // softens changes near peaks. It can only tighten the exact limits.
        const int rad = mode == 2 ? 5 : 8;
        const int future = j + rad;
        const Pair approx = estimate(future);
        auto &early = at(future);
        float forecast = 1;
        if (early.peak + approx.peak() > p) {
            for (int i = 0; i < hop; ++i) {
                auto v = sample(future, i);
                forecast = std::min({forecast, ceiling(v.l, approx.l, p), ceiling(v.r, approx.r, p)});
            }
        }
        early.predicted = forecast;
        auto edgeLimit = [&](int n) {
            float a = 1;
            for (int i = j - rad; i <= future; ++i) {
                float w = smooth(float(i < n ? n - i - 1 : i - n) / rad);
                float v = i > t ? at(i).predicted : at(i).limit;
                a = std::min(a, v + (1.f - v) * w);
            }
            return a;
        };
        left = std::min(left, edgeLimit(j));
        right = std::min(right, edgeLimit(j + 1));

        for (int i = 0; i < hop; ++i) {
            float u = (i + .5f) / hop;
            auto &x = sample(j, i);
            const auto c = interpolate(j, i) * (left + (right - left) * u);
            output[i] = x - c;
            if (x.peak() < 1.e-12f && g.peak == 0)
                output[i] = x;
        }
    }
    std::vector<Pair> output;

  public:
    void prepare(double sr, int slope = 1) {
        mode = std::clamp(slope, 0, 2);
        delay = delayMs[mode] * 2 - 3;
        lead = delay - 5;
        rate = float(sr);
        // Keep the frame delay below the requested sample count. Delay
        // the input by the residual so the audio and meters share PDC.
        hop = std::max(1, int(sr / 2000.));
        frameScale = float(2000. * hop / sr);
        pad = std::clamp(delaySamples(sr, mode) - (delay + 3) * hop, 0, 140);
        // Build a centred fifth-order sinc decimator once, outside processBlock.
        std::vector<double> kernel(1, 1.);
        for (int stage = 0; stage < 5; ++stage) {
            std::vector<double> next(kernel.size() + hop - 1);
            for (std::size_t j = 0; j < kernel.size(); ++j)
                for (int i = 0; i < hop; ++i)
                    next[j + i] += kernel[j] / hop;
            kernel.swap(next);
        }
        window.assign(5 * hop, 0);
        std::copy(kernel.begin(), kernel.end(), window.begin() + 2);
        audio.resize(capacity * hop);
        output.resize(hop);
        reset();
    }
    void reset() {
        extra = {};
        padIndex = 0;
        frequency = 0;
        frames = {};
        std::fill(audio.begin(), audio.end(), Pair{});
        std::fill(output.begin(), output.end(), Pair{});
        block = pos = 0;
        initial = true;
    }
    int latency() const { return (delay + 3) * hop + pad; }
    Pair next(Pair x, float hz, bool bypass, Pair *aligned = nullptr) {

        if (pad) {
            std::swap(x, extra[padIndex]);
            if (++padIndex == pad)
                padIndex = 0;
        }
        if (initial) {

            mix = bypass ? 0.f : 1.f;
            initial = false;
        }
        auto dry = sample(-delay - 3, pos);
        if (aligned)
            *aligned = dry;
        float step = 200.f / rate;
        mix = std::clamp(mix + (bypass ? -step : step), 0.f, 1.f);
        auto y = mix == 1 ? output[pos] : dry + (output[pos] - dry) * mix;
        sample(0, pos) = x;
        auto &f = at(0);
        f.peak = std::max(f.peak, x.peak());
        f.mean = f.mean + x;
        f.energy += x.power();
        if (++pos == hop) {
            f.mean = f.mean * (1.f / hop);
            f.energy /= hop;
            update(std::isfinite(hz) ? hz : 25.f);
            tick();
            pos = 0;
            block = (block + 1) % capacity;
            at(0) = Frame{};
        }
        return y;
    }
};
} // namespace lowpasss
