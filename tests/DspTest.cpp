#include "LowCut.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <vector>

using namespace lowpasss;
namespace {
constexpr double tau = 6.283185307179586;
int rate = 0;
float cutoff = 0;

void check(bool valid, const char *message) {
    if (!valid) {
        std::cerr << "FAIL  " << rate << " Hz, cutoff " << cutoff << " Hz: " << message << '\n';
        std::exit(1);
    }
}

struct Tone {
    double db, phase;
};

// Fit sine and cosine jointly, including the cross term for fractional frequencies.
// Measuring only RMS over a non-integer period would bias the knee and slope tests.
Tone tone(int sr, float hz, float fc) {
    LowCut cut;
    cut.prepare(sr);
    cutoff = fc;
    double ss = 0, cc = 0, sc = 0, ys = 0, yc = 0;
    for (int i = 0; i < sr + sr / 2; ++i) {
        const float x = .8f * float(std::sin(tau * hz * i / sr));
        const auto y = cut.next({x, -x}, fc, false);
        check(y.l == -y.r, "Opposite channels lost symmetry");
        if (i < sr / 2)
            continue;
        const double phase = tau * hz * (i - cut.latency()) / sr;
        const double s = std::sin(phase), c = std::cos(phase);
        ss += s * s;
        cc += c * c;
        sc += s * c;
        ys += y.l * s;
        yc += y.l * c;
    }
    const double det = ss * cc - sc * sc;
    const double a = (cc * ys - sc * yc) / det;
    const double b = (ss * yc - sc * ys) / det;
    return {20 * std::log10(std::hypot(a, b) / .8), std::atan2(b, a) * 360 / tau};
}

void response(int sr, float fc) {
    const auto knee = tone(sr, fc, fc);
    const auto half = tone(sr, fc / 2, fc);
    const auto pass = tone(sr, fc * 2, fc);
    const auto octave = knee.db - half.db;
    std::cout << sr << " Hz   fc " << fc << " Hz   knee " << knee.db << " dB   octave " << octave
              << " dB   pass " << pass.db << " dB   phase " << pass.phase << " deg\n";
    check(std::abs(knee.db + 3.0103) < .12, "Cutoff calibration");
    check(std::abs(octave - 27.) < .5, "First-octave attenuation");
    check(std::abs(pass.db) < .2, "Passband level at twice cutoff");
    check(std::abs(pass.phase) < (fc < 15 ? 15. : 3.), "Passband phase at twice cutoff");
}

void aliases(int sr) {
    LowCut cut;
    cut.prepare(sr);
    cutoff = 25.f;
    float error = 0;
    const double frequency = double(sr) / (sr / 2000) - 20.;
    for (int i = 0; i < sr; ++i) {
        const float x = .8f * float(std::sin(tau * frequency * i / sr));
        Pair dry;
        auto y = cut.next({x, x}, cutoff, false, &dry);
        if (i >= sr / 2)
            error = std::max(error, (dry - y).peak());
    }
    check(error < 1.e-6f, "Downsampling alias near 20 Hz");
}

void stream(LowCut &cut, int sr) {
    rate = sr;
    cutoff = 25;
    cut.prepare(sr);
    const int lag = int(std::lround(45. * sr / 1000.));
    check(cut.latency() == lag, "Incorrect PDC");
    // Impulses off the analysis grid also exercise the fractional-rate padding.
    for (bool bypass : {false, true}) {
        cut.reset();
        const int hit = sr / 8 + 7;
        for (int i = 0; i < hit + lag + 127; ++i) {
            const auto impulse = Pair{1.f, -.25f};
            Pair dry;
            const auto y = cut.next(i == hit ? impulse : Pair{}, cutoff, bypass, &dry);
            const auto expected = i == hit + lag ? impulse : Pair{};
            check((dry - expected).peak() == 0, "Dry delay misalignment");
            if (bypass)
                check((dry - y).peak() == 0, "Impulse bypass did not null");
            if (i == hit + lag)
                check(y.l > .95f && y.r < -.23f, "Impulse attack loss");
            if (i < hit + lag)
                check(y.peak() == 0, "Pre-echo before onset in silence");
        }
    }

    std::mt19937 rng(982);
    std::vector<Pair> input(sr);
    const auto noise = [&] { return std::clamp(float(int(rng() % 3001) - 1500) / 1000.f, -1.f, 1.f); };
    for (auto &pair : input)
        pair = {noise(), noise()};
    for (bool bypass : {true, false}) {
        cut.reset();
        for (int i = 0; i < sr; ++i) {
            cutoff = i % 4093 == 0 ? std::numeric_limits<float>::quiet_NaN() : (i / 1024) % 2 ? 80.f : 5.f;
            const bool off = bypass || (i / 4000) % 3 == 1;
            const Pair expected = i < lag ? Pair{} : input[i - lag];
            Pair dry;
            const Pair y = cut.next(input[i], cutoff, off, &dry);
            check((dry - expected).peak() == 0, "Aligned dry does not match input");
            check(std::isfinite(y.l) && std::isfinite(y.r) && y.peak() <= 1.000001f, "Sample peak");
            if (bypass || (off && i % 4000 > sr / 200 + 4))
                check((y - dry).peak() == 0, "Bypass did not settle to exact dry");
        }
    }
    // A reset during a partial frame must discard all FIR, delay and fade history.
    cut.next({1.f, -1.f}, 30.f, false);
    cut.reset();
    cutoff = 30;
    for (int i = 0; i < sr / 2; ++i) {
        Pair dry;
        auto y = cut.next({}, cutoff, false, &dry);
        check(dry.peak() == 0 && y.peak() == 0, "Nonzero history after reset");
    }
    std::cout << "Streaming passed at " << sr << " Hz, " << lag << " samples\n";
}

// An invalid left input sample must not corrupt the valid right channel or subsequent history.
void finiteInput() {
    rate = 48000;
    cutoff = 25;
    LowCut test, clean;
    test.prepare(rate);
    clean.prepare(rate);
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                         -std::numeric_limits<float>::infinity()};
    for (int i = 0; i < rate; ++i) {
        const float x = .4f * float(std::sin(tau * 19 * i / rate));
        const int j = i % 571;
        Pair dry, ref;
        const auto a = test.next({j < 3 ? bad[j] : x, -x}, cutoff, false, &dry);
        const auto b = clean.next({j < 3 ? 0.f : x, -x}, cutoff, false, &ref);
        check(a.l == b.l && a.r == b.r && dry.l == ref.l && dry.r == ref.r,
              "Nonfinite input contaminated stream");
    }
}

// Project the settled output onto the input lines over an integer second.
// Slow beats must not trigger transient protection, even with a sustained treble tone.
void beats(int sr, int first, int second, bool treble = false) {
    rate = sr;
    cutoff = 30;
    LowCut cut;
    cut.prepare(sr);
    const int frequencies[] = {first, second, 997};
    const int count = treble ? 3 : 2;
    double re[3]{}, im[3]{}, energy = 0;
    for (int i = 0; i < 2 * sr; ++i) {
        const double phase = tau * i / sr;
        double x = 0;
        for (int k = 0; k < count; ++k)
            x += (k == 2 ? .025 : .47) * std::cos(phase * frequencies[k]);
        const double y = cut.next({float(x), float(x)}, cutoff, false).l;
        if (i < sr)
            continue;
        energy += y * y;
        for (int k = 0; k < count; ++k) {
            re[k] += y * std::cos(phase * frequencies[k]);
            im[k] += y * std::sin(phase * frequencies[k]);
        }
    }
    double wanted = 0;
    for (int k = 0; k < count; ++k)
        wanted += (re[k] * re[k] + im[k] * im[k]) * 2 / sr;
    check(wanted > 0 && energy - wanted < 1.e-6 * wanted, "Excess modulation on sustained bass tones");
}

// An isolated treble hit over steady sub-bass must not open the cut.
void bassContinuity() {
    constexpr int sr = 48000;
    rate = sr;
    cutoff = 30;
    LowCut bass, hits, mix;
    double sum = 0;
    for (auto *cut : {&bass, &hits, &mix})
        cut->prepare(sr);
    auto render = [](LowCut &cut, float x) { return cut.next({x, x}, 30.f, false).l; };
    for (int i = 0; i < 2 * sr; ++i) {
        double t = double(i) / sr;
        double u = double(i % (sr / 4)) / sr;
        double env = .5 - .5 * std::cos(.5 * tau * std::clamp(std::min(u, .012 - u) / .002, 0., 1.));
        float a = float(.1 * std::cos(tau * 19 * t));
        float b = float(.84 * env * std::cos(tau * 1000 * t));
        const double err = render(mix, a + b) - render(bass, a) - render(hits, b);
        if (i >= sr)
            sum += err * err;
    }
    check(sum / sr < 1.e-7, "Treble bursts modulate steady sub-bass");
}
} // namespace

int main() {
    LowCut reused;
    for (int sr : {8000, 11025, 22050, 384000, 32000, 44100, 48000, 88200, 96000, 176400, 192000}) {
        stream(reused, sr);
        if (sr < 32000 || sr > 192000)
            continue;
        aliases(sr);
        for (float f : {5.f, 10.f, 15.f, 20.f, 25.f, 26.5f, 30.f, 40.f, 60.f, 80.f})
            response(sr, f);
        if (sr == 44100 || sr == 48000) {
            for (float f : {5.1f, 5.5f, 6.5f, 7.5f, 12.5f, 15.9f, 16.f, 34.3f, 79.5f})
                response(sr, f);
        }
        check(tone(sr, 10, 25).db < -35., "10 Hz rejection");
        check(tone(sr, 15, 25).db < -18., "15 Hz rejection");
        check(tone(sr, 20, 25).db < -7.5, "20 Hz rejection");
        check(std::abs(tone(sr, 40, 25).db) < .3, "40 Hz preservation");
        check(std::abs(tone(sr, 60, 25).db) < .08, "60 Hz preservation");
    }
    for (int sr : {44100, 48000, 96000}) {
        beats(sr, 17, 31);
        beats(sr, 25, 31);
        beats(sr, 25, 31, true);
        beats(sr, 41, 47);
        beats(sr, 45, 55);
    }
    bassContinuity();
    finiteInput();
    std::cout << "All lowpasss DSP regressions passed\n";
}
