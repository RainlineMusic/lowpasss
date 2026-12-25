#include "Processor.h"

namespace lowpasss {
Processor::Processor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)) {
    juce::NormalisableRange<float> range(5, 80, .1f);
    range.setSkewForCentre(25);
    addParameter(frequency =
                     new juce::AudioParameterFloat(juce::ParameterID{"cutoff", 1}, "Frequency", range, 25,
                                                   juce::AudioParameterFloatAttributes().withLabel("Hz")));
    addParameter(bypass = new juce::AudioParameterBool(juce::ParameterID{"bypass", 1}, "Bypass", false));
    setLatencySamples(delaySamples(44100.));
}
void Processor::reset() {
    cut.reset();
    meter.filter = {};
    meter.phase = 0;
    meter.active = false;
    meter.quiet.store(true);
    meter.generation.fetch_add(1);
}
bool Processor::isBusesLayoutSupported(const BusesLayout &b) const {
    const auto &out = b.getMainOutputChannelSet();
    return b.getMainInputChannelSet() == out &&
           (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono());
}
void Meter::prepare(double sr) {
    filter = {};
    phase = 0;
    active = playing = false;
    quiet.store(true);
    quietThreshold = std::max(1, int(sr * .001));
    decimation = std::max(1, (int)std::round(sr / 2400));
    rate.store((float)(sr / decimation));
    alpha = 1 - std::exp(-2.f * juce::MathConstants<float>::pi * poleHz / (float)sr);
}
void Meter::feed(Pair x, Pair y) noexcept {
    for (int j = 0; j < 2 * stages; j += 2) {
        x = filter[j] = filter[j] + (x - filter[j]) * alpha;
        y = filter[j + 1] = filter[j + 1] + (y - filter[j + 1]) * alpha;
    }
    if (++phase < decimation)
        return;
    phase = 0;
    const auto slots = fifo.write(1);
    slots.forEach([&](int i) { samples[i] = {x, y}; });
}
void Processor::prepareToPlay(double sr, int blockSize) {
    if (!std::isfinite(sr) || sr < 1.)
        sr = 44100.;
    cut.prepare(sr);
    meter.prepare(sr);
    meter.grace.store(std::clamp(float(1.35 * blockSize / sr), .035f, .32f));
    meter.generation.fetch_add(1);
    setLatencySamples(cut.latency());
}
void Processor::processBlock(juce::AudioBuffer<float> &b, juce::MidiBuffer &) { run(b, bypass->get()); }
void Processor::processBlockBypassed(juce::AudioBuffer<float> &b, juce::MidiBuffer &) { run(b, true); }
void Processor::run(juce::AudioBuffer<float> &b, bool off) {
    juce::ScopedNoDenormals noDenormals;
    if (b.getNumChannels() < 1)
        return;
    auto *l = b.getWritePointer(0);
    auto *r = b.getNumChannels() > 1 ? b.getWritePointer(1) : nullptr;
    const float hz = frequency->get();
    const bool visible = meter.watching.load(std::memory_order_relaxed);
    bool stopped = false;
    if (visible) {
        if (auto* head = getPlayHead()) {
            if (const auto info = head->getPosition()) {
                stopped = meter.playing && !info->getIsPlaying();
                meter.playing = info->getIsPlaying();
            }
        }
    }
    if (visible && (!meter.active || stopped)) {
        meter.silence = meter.quietThreshold;
        meter.filter = {};
        meter.phase = 0;
    }
    meter.active = visible;
    for (int i = 0; i < b.getNumSamples(); ++i) {
        const Pair input{l[i], r ? r[i] : l[i]};
        Pair dry{};
        const auto y = cut.next(input, hz, off, &dry);
        l[i] = y.l;
        if (r)
            r[i] = y.r;
        if (visible) {
            meter.silence = input.peak() > 1.e-7f ? 0 : std::min(meter.quietThreshold, meter.silence + 1);
            meter.feed(dry, y);
        }
    }
    if (visible && b.getNumSamples() > 0) {
        meter.quiet.store(stopped || meter.silence >= meter.quietThreshold);
        if (stopped)
            meter.generation.fetch_add(1);
    }
}
void Processor::getStateInformation(juce::MemoryBlock &b) {
    juce::MemoryOutputStream s(b, false);
    s.writeInt(0x4c505301);
    s.writeFloat(frequency->convertTo0to1(frequency->get()));
    s.writeBool(bypass->get());
}
void Processor::setStateInformation(const void *data, int bytes) {
    if (data == nullptr || bytes < 9)
        return;
    juce::MemoryInputStream s(data, (size_t)bytes, false);
    if (s.readInt() != 0x4c505301)
        return;
    float v = s.readFloat();
    if (!std::isfinite(v))
        return;
    frequency->setValueNotifyingHost(juce::jlimit(0.f, 1.f, v));
    bypass->setValueNotifyingHost(s.readBool() ? 1.f : 0.f);
    // Versions 0.6.x append a slope choice. Preserve cutoff and bypass only.
}
} // namespace lowpasss
juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new lowpasss::Processor; }
