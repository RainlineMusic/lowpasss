#include "LowCut.h"
#include <iostream>
#include <cstdlib>
#include <random>

using namespace lowpasss;
static void check(bool valid, const char *message) {
    if (!valid) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}
static double gain(int sr, float hz, float fc, int mode = 1) {
    LowCut cut;
    cut.prepare(sr, mode);
    double sum = 0;
    for (int i = 0; i < 2 * sr; ++i) {
        float x = .8f * float(std::sin(6.283185307179586 * hz * i / sr));
        auto y = cut.next({x, -x}, fc, false);
        check(y.l == -y.r, "Stereo symmetry");
        if (i >= sr)
            sum += y.power();
    }
    return 10 * std::log10(sum / (sr * .32));
}
static void rejectAliases(int sr) {
    LowCut cut;
    cut.prepare(sr);
    float error = 0;
    for (int i = 0; i < sr * 2; ++i) {
        float x = .8f * float(std::sin(6.283185307179586 * (double(sr) / (sr / 2000) - 20.) * i / sr));
        Pair dry;
        auto y = cut.next({x, x}, 25, false, &dry);
        if (i >= sr)
            error = std::max(error, (dry - y).peak());
    }
    check(error < 1.e-6f, "Downsampling alias near 20 Hz");
}
static void testMode(int sr, int mode) {
    LowCut cut;
    cut.prepare(sr, mode);
    const int ms[] = {35, 45, 70};
    const int delay = int(std::lround(sr * ms[mode] / 1000.));
    check(cut.latency() == delay, "Incorrect PDC");
    for (bool off : {true, false}) {
        cut.reset();
        for (int i = 0; i < sr; ++i) {
            const bool hit = i == sr / 4;
            const bool delayed = i == sr / 4 + delay;
            Pair dry;
            const auto y = cut.next(hit ? Pair{1.f, -.25f} : Pair{}, 30.f, off, &dry);
            check(dry.l == (delayed ? 1.f : 0.f), "Dry misalignment");
            if (off)
                check((y - dry).peak() == 0, "Bypass misalignment");
            if (delayed)
                check(y.l > .95f, "Impulse attack loss");
            if (i < sr / 4 + delay)
                check(y.peak() == 0, "Signal ahead of a silent onset");
        }
    }
    for (float fc : {5.f, 6.5f, 10.f, 15.f, 20.f, 25.f, 30.f, 40.f, 60.f, 80.f}) {
        const double knee = gain(sr, fc, fc, mode);
        check(std::abs(knee + 3.01) < .24, "Mode knee");
        const double octave = knee - gain(sr, .5f * fc, fc, mode);
        if (mode == 0)
            check(octave > 9.5 && octave < 13., "Gentle slope");
        if (mode == 2)
            check(octave > 33. && octave < 39., "Steep slope");
        if (mode == 1 && fc == 30)
            check(std::abs(octave - 26.47) < .15, "Legacy response");
    }
}
// Project the settled output onto the input lines over an integer second.
// Slow beats must not trigger transient protection, even with a sustained treble tone.
static void checkBeats(int mode, int first, int second, bool treble = false) {
    constexpr int sr = 48000;
    LowCut cut;
    cut.prepare(sr, mode);
    const int frequencies[] = {first, second, 997};
    const int count = treble ? 3 : 2;
    double re[3]{}, im[3]{}, energy = 0;
    for (int i = 0; i < 2 * sr; ++i) {
        const double phase = 6.283185307179586 * i / sr;
        double x = 0;
        for (int k = 0; k < count; ++k)
            x += (k == 2 ? .025 : .47) * std::cos(phase * frequencies[k]);
        const double y = cut.next({float(x), float(x)}, 30.f, false).l;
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
static void checkBassContinuity() {
    constexpr int sr = 48000;
    LowCut bass, hits, mix;
    double sum = 0;
    for (auto *cut : {&bass, &hits, &mix})
        cut->prepare(sr, 1);
    auto render = [](LowCut &cut, float x) { return cut.next({x, x}, 30.f, false).l; };
    for (int i = 0; i < 2 * sr; ++i) {
        double t = double(i) / sr;
        double u = double(i % (sr / 4)) / sr;
        double env = .5 - .5 * std::cos(3.141592653589793 * std::clamp(std::min(u, .012 - u) / .002, 0., 1.));
        float a = float(.1 * std::cos(6.283185307179586 * 19 * t));
        float b = float(.84 * env * std::cos(6.283185307179586 * 1000 * t));
        const double err = render(mix, a + b) - render(bass, a) - render(hits, b);
        if (i >= sr)
            sum += err * err;
    }
    check(sum / sr < 1.e-7, "Treble bursts modulate steady sub-bass");
}
int main() {
    checkBassContinuity();
    for (int mode = 0; mode < 3; ++mode) {
        checkBeats(mode, 17, 31);
        checkBeats(mode, 25, 31);
        checkBeats(mode, 25, 31, true);
        checkBeats(mode, 41, 47);
        checkBeats(mode, 45, 55);
    }
    std::mt19937 rng(982);
    for (int sr : {32000, 44100, 48000, 88200, 96000, 176400, 192000}) {
        for (int mode = 0; mode < 3; ++mode)
            testMode(sr, mode);
        LowCut cut;
        cut.prepare(sr);
        const int lag = cut.latency();
        check(lag == (int)std::lround(sr * .045), "Latency out of bounds");
        for (int i = 0; i < 2 * sr; ++i) {
            Pair x = i == sr / 2 ? Pair{1, -.56f} : Pair{};
            auto y = cut.next(x, 25, false);
            if (i == sr / 2 + lag)
                check(y.l > .95f, "Impulse attack");
            if (i < sr / 2 + lag)
                check(y.peak() == 0, "Pre-echo in silence");
        }
        cut.reset();
        std::vector<Pair> input(sr);
        for (int i = 0; i < sr; ++i) {
            auto u = [&]() { return std::clamp(float(int(rng() % 3001) - 1500) / 1000.f, -1.f, 1.f); };
            input[i] = {u(), u()};
            auto dry = i < lag ? Pair{} : input[i - lag];
            check((cut.next(input[i], 25, true) - dry).peak() == 0, "Bypass alignment");
        }
        cut.reset();
        for (int i = 0; i < sr; ++i) {
            Pair dry;
            auto y = cut.next(input[i], (i / 1024) % 2 ? 80.f : 5.f, (i / 4000) % 3 == 1, &dry);
            check((dry - (i < lag ? Pair{} : input[i - lag])).peak() == 0, "Meter alignment");
            check(std::isfinite(y.l) && std::isfinite(y.r) && y.peak() <= 1.000001f, "Sample peak");
        }
        rejectAliases(sr);
        // The crossover should follow the requested Hz, including
        // fractional automation and the non-integer 44.1 kHz family.
        for (float f : {5.f, 7.5f, 10.f, 12.5f, 16.f, 20.f, 25.f, 26.5f, 30.f, 40.f, 60.f, 79.5f, 80.f}) {
            const double level = gain(sr, f, f);
            std::cout << sr << " " << f << " " << level << std::endl;
            check(std::abs(level + 3.01) < .24, "Cutoff calibration");
        }
        check(gain(sr, 10, 25) < -35, "10 Hz rejection");
        check(gain(sr, 15, 25) < -18, "15 Hz rejection");
        check(gain(sr, 20, 25) < -7.5, "20 Hz rejection");
        check(std::abs(gain(sr, 25, 25) + 3) < .15, "Cutoff calibration");
        check(std::abs(gain(sr, 40, 25)) < .3, "40 Hz preservation");
        check(std::abs(gain(sr, 60, 25)) < .08, "60 Hz preservation");
        std::cout << sr << " Hz passed, latency " << lag << " samples\n";
    }
}
