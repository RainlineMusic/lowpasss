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
    addParameter(slope = new juce::AudioParameterChoice(
                     juce::ParameterID{"slope", 2}, "Slope",
                     juce::StringArray{"12 dB/oct", "24 dB/oct", "36 dB/oct"}, 1,
                     juce::AudioParameterChoiceAttributes().withAutomatable(false)));
    slope->addListener(this);
}
Processor::~Processor() { slope->removeListener(this); }
void Processor::parameterValueChanged(int, float) {
    const auto sr = activeRate.load();
    if (sr > 0)
        setLatencySamples(delaySamples(sr, slope->getIndex()));
}
void Processor::reset() {
    for (auto &cut : cuts)
        cut.reset();
    selected = -1;
    fadeLeft = 0;
}
bool Processor::isBusesLayoutSupported(const BusesLayout &b) const {
    const auto &out = b.getMainOutputChannelSet();
    return b.getMainInputChannelSet() == out &&
           (out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono());
}
void Meter::prepare(double sr) {
    filter = {};
    phase = 0;
    decimation = std::max(1, (int)std::round(sr / 1200));
    rate.store((float)(sr / decimation));
    alpha = 1 - std::exp(-2.f * juce::MathConstants<float>::pi * 285.f / (float)sr);
}
void Meter::feed(Pair x, Pair y) noexcept {
    for (int j = 0; j < 6; j += 2) {
        x = filter[j] = filter[j] + (x - filter[j]) * alpha;
        y = filter[j + 1] = filter[j + 1] + (y - filter[j + 1]) * alpha;
    }
    if (++phase < decimation)
        return;
    phase = 0;
    const auto slots = fifo.write(1);
    slots.forEach([&](int i) { samples[i] = {x, y}; });
}
void Processor::prepareToPlay(double sr, int) {
    for (int m = 0; m < 3; ++m)
        cuts[m].prepare(sr, m);
    selected = -1;
    fadeLeft = 0;
    fadeLength = std::max(1, int(std::lround(.005 * sr)));
    activeRate.store(sr);
    meter.prepare(sr);
    setLatencySamples(cuts[slope->getIndex()].latency());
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
    const int mode = slope->getIndex();
    if (selected < 0) {
        selected = mode;
        weights = {};
        weights[mode] = 1.f;
    }
    if (selected != mode) {
        selected = mode;
        startWeights = weights;
        fadeLeft = fadeLength;
    }
    const bool visible = meter.watching.load(std::memory_order_relaxed);
    for (int i = 0; i < b.getNumSamples(); ++i) {
        const Pair input{l[i], r ? r[i] : l[i]};
        Pair dry{}, y{};
        if (fadeLeft > 0) {
            const float u = smooth(1.f - float(--fadeLeft) / float(fadeLength));
            for (int m = 0; m < 3; ++m)
                weights[m] = startWeights[m] * (1.f - u) + (m == mode ? u : 0.f);
        }
        for (int m = 0; m < 3; ++m) {
            Pair aligned;
            const auto wet = cuts[m].next(input, hz, off, &aligned);
            if (weights[m] > 0) {
                y = y + wet * weights[m];
                dry = dry + aligned * weights[m];
            }
        }
        l[i] = y.l;
        if (r)
            r[i] = y.r;
        if (visible)
            meter.feed(dry, y);
    }
}
void Processor::getStateInformation(juce::MemoryBlock &b) {
    juce::MemoryOutputStream s(b, false);
    s.writeInt(0x4c505301);
    s.writeFloat(frequency->convertTo0to1(frequency->get()));
    s.writeBool(bypass->get());
    s.writeInt(slope->getIndex());
}
void Processor::setStateInformation(const void *data, int bytes) {
    if (bytes < 9)
        return;
    juce::MemoryInputStream s(data, (size_t)bytes, false);
    if (s.readInt() != 0x4c505301)
        return;
    float v = s.readFloat();
    if (!std::isfinite(v))
        return;
    frequency->setValueNotifyingHost(juce::jlimit(0.f, 1.f, v));
    bypass->setValueNotifyingHost(s.readBool() ? 1.f : 0.f);
    // Older projects contain just the nine-byte frequency/bypass state.
    const int choice = bytes >= 13 ? s.readInt() : 1;
    slope->setValueNotifyingHost(choice >= 0 && choice <= 2 ? .5f * choice : .5f);
}
} // namespace lowpasss
juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new lowpasss::Processor; }
