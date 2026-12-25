#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "LowCut.h"

namespace lowpasss {
struct SpectrumSample {
    Pair before, after;
};
struct Meter {
    static constexpr int size = 4096;
    std::array<SpectrumSample, size> samples{};
    juce::AbstractFifo fifo{size};
    std::atomic<float> rate{1000};
    std::atomic<bool> watching{false};
    int decimation = 48, phase = 0;
    float alpha = 0;
    std::array<Pair, 6> filter{};
    void prepare(double sr);
    void feed(Pair dry, Pair wet) noexcept;
};

class Processor final : public juce::AudioProcessor {
  public:
    Processor();
    juce::AudioParameterFloat *frequency;
    juce::AudioParameterBool *bypass;
    Meter meter;
    const juce::String getName() const override { return "lowpasss"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.4; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String &) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor *createEditor() override;
    bool isBusesLayoutSupported(const BusesLayout &) const override;
    void prepareToPlay(double, int) override;
    void releaseResources() override {}
    void reset() override { cut.reset(); }
    juce::AudioProcessorParameter *getBypassParameter() const override { return bypass; }
    void processBlock(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;
    void processBlockBypassed(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;
    void getStateInformation(juce::MemoryBlock &) override;
    void setStateInformation(const void *, int) override;

  private:
    LowCut cut;
    void run(juce::AudioBuffer<float> &, bool);
};
} // namespace lowpasss
