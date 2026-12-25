#pragma once
#include <algorithm>
#include <array>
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
inline float nominal(float f, float hz) {
    const float q = hz / f;
    return 1.f / (1.f + .41421356237f * q * q * q * q * q * q);
}

// 1 ms analysis frames; all full-rate samples are preserved in the dry path.
class LowCut {
    static constexpr int radius = 142, delay = radius + 35, capacity = 512;
    struct Frame {
        Pair mean{}, low{}, filtered{}, b{};
        float energy{}, peak{}, limit = 1, onset{}, strength{};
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
    float rate = 48000, frequency = 25, mix = 1;
    bool initial = true;
    Frame &at(int offset) { return frames[(block + offset + capacity) % capacity]; }
    Pair &sample(int offset, int i) { return audio[((block + offset + capacity) % capacity) * hop + i]; }
    static float ceiling(float x, float c, float p) {
        if (std::abs(c) < 1.e-12f)
            return 1;
        return std::clamp((p + std::copysign(1.f, c) * x) / std::abs(c), 0.f, 1.f);
    }

    // Find a local maximum of the eight-frame energy rise. Look far
    // enough past that maximum to place the guard ahead of its leading edge.
    void detect() {
        constexpr int centre = -16;
        auto rise = [&](int n) {
            float v = 0;
            for (int i = 0; i < 8; ++i)
                v += at(n + i).energy - at(n - 1 - i).energy;
            return v * .125f;
        };
        float v = rise(centre);
        if (v < 1.e-11f || v <= rise(centre - 1) || v < rise(centre + 1))
            return;
        for (int i = 2; i <= 7; ++i)
            if (v < rise(centre + i) || v <= rise(centre - i))
                return;
        float top = 0, base = 0, curvature = 0;
        for (int i = 0; i < 8; ++i)
            top += at(centre + i).energy;
        for (int i = -24; i < -6; ++i)
            base += at(centre + i).energy;
        base /= 18;
        top /= 8;
        if (top < 8 * base || v < .35f * top)
            return;
        for (int i = -8; i <= 8; ++i)
            curvature +=
                (at(centre + i - 1).mean + at(centre + i + 1).mean - at(centre + i).mean * 2).power();
        if (curvature < .0055f * top)
            return;
        for (int i = -32; i < -7; ++i)
            if (at(centre + i).onset > 0 && at(centre + i).strength > .33f * top)
                return;
        int j = centre;
        for (int i = centre - 1; i >= centre - 8; --i)
            if (at(i).energy < at(j).energy)
                j = i;
        j -= 8;
        auto &f = at(j);
        f.onset = smooth((top - 8 * base) / (.39f * top)) * smooth(v / (.55f * top));
        f.strength = top;
    }
    Pair estimate(int t) {
        // Sixth-order target. Lowpass complement is an exponentially
        // damped cosine + sine. Recurrence avoids per-tap transcendentals.
        const float k = 5.4246f * frequency * hop / rate;
        const float decay = std::exp(-.5f * k), a = decay * std::cos(.8660254f * k),
                    b = decay * std::sin(.8660254f * k);
        float real = 1.f;
        float re = 1, im = 0, sum = 1;
        Pair sub = at(t).filtered;
        int boundary = radius + 1;
        float protect = 0;
        for (int i = -21; i <= radius; ++i) {
            const auto onset = at(t + i).onset;
            if (onset <= 0)
                continue;
            if (i >= 0 && boundary > radius)
                boundary = i;
            protect = std::max(protect, onset * smooth((i + 21.f) / 4.f) * smooth((4.f - i) / 4.f));
        }
        for (int i = 1; i <= radius; ++i) {
            float next = re * a - im * b;
            im = re * b + im * a;
            re = next;
            real *= decay * decay;
            float w = .5f * (real + re + 1.7320508f * im) * smooth((radius + 1 - i) / 24.f);
            sum += 2 * w;
            float future = i >= boundary ? 1 - at(t + boundary).onset * smooth(boundary / 5.f) : 1;
            sub = sub + (at(t - i).filtered + at(t + i).filtered * future) * w;
        }
        return sub * ((1 - protect) / sum);
    }
    void tick(float hz) {
        analyse();
        detect();
        frequency += (hz - frequency) * .085f;
        const int t = -delay;
        auto &f = at(t);
        at(t + 2).b = estimate(t + 2);
        float p = 0;
        for (int i = -70; i <= 70; ++i)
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
    void prepare(double sr) {
        rate = (float)sr;
        hop = std::max(1, (int)std::round(sr / 1000.));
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
        frames = {};
        std::fill(audio.begin(), audio.end(), Pair{});
        std::fill(output.begin(), output.end(), Pair{});
        block = pos = 0;
        initial = true;
    }
    int latency() const { return (delay + 3) * hop; }
    Pair next(Pair x, float hz, bool bypass, Pair *aligned = nullptr) {
        hz = std::clamp(hz, 5.f, 80.f);
        if (initial) {
            frequency = hz;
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
            tick(hz);
            pos = 0;
            block = (block + 1) % capacity;
            at(0) = Frame{};
        }
        return y;
    }
};
} // namespace lowpasss
