// Load the native module directly to check latency before and after activation.
// The host queries the first value before JUCE's prepareToPlay is called.
#ifdef NDEBUG
#undef NDEBUG
#endif
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"

#include <cstdio>
#include <algorithm>
#include <cassert>
#include <vector>
#include <cmath>
using namespace Steinberg;
using namespace Steinberg::Vst;
int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
#ifdef _WIN32
    auto module = LoadLibraryA(argv[1]);
    if (!module) {
        printf("LoadLibrary error %lu\n", GetLastError());
        return 2;
    }
    auto entry = reinterpret_cast<bool (*)()>(GetProcAddress(module, "InitDll"));
    auto factory = reinterpret_cast<IPluginFactory *(*)()>(GetProcAddress(module, "GetPluginFactory"));
    auto finish = reinterpret_cast<bool (*)()>(GetProcAddress(module, "ExitDll"));
    assert(entry && factory && finish && entry());
#else
    auto module = dlopen(argv[1], RTLD_NOW);
    if (!module) {
        puts(dlerror());
        return 2;
    }
    auto entry = (bool (*)(void *))dlsym(module, "ModuleEntry");
    assert(entry(module));
    auto factory = reinterpret_cast<IPluginFactory *(*)()>(dlsym(module, "GetPluginFactory"));
    auto finish = reinterpret_cast<bool (*)()>(dlsym(module, "ModuleExit"));
    assert(factory && finish);
#endif
    auto f = factory();
    assert(f);
    PClassInfo info{};
    assert(!f->getClassInfo(0, &info));
    puts(info.name);
    IComponent *c = nullptr;
    assert(!f->createInstance(info.cid, IComponent_iid, (void **)&c));
    assert(!c->initialize(nullptr));
    IAudioProcessor *d = nullptr;
    assert(!c->queryInterface(IAudioProcessor_iid, (void **)&d));
    for (int sr : {48000, 44100, 96000, 192000, 48000, 32000, 88200, 176400, 44100, 48000}) {
        SpeakerArrangement layout = SpeakerArr::kStereo;
        assert(!d->setBusArrangements(&layout, 1, &layout, 1));
        assert(!c->activateBus(kAudio, kInput, 0, true));
        assert(!c->activateBus(kAudio, kOutput, 0, true));
        ProcessSetup setup{kRealtime, kSample32, 512, (double)sr};
        assert(!d->setupProcessing(setup));
        auto pre = d->getLatencySamples();
        assert(!c->setActive(true));
        auto active = d->getLatencySamples();
        assert(!d->setProcessing(true));
        float in[2][512]{}, out[2][512]{};
        float *inp[] = {in[0], in[1]}, *outp[] = {out[0], out[1]};
        AudioBusBuffers inputs{}, outputs{};
        inputs.numChannels = outputs.numChannels = 2;
        inputs.channelBuffers32 = inp;
        outputs.channelBuffers32 = outp;
        ProcessData data{};
        data.numInputs = data.numOutputs = 1;
        data.inputs = &inputs;
        data.outputs = &outputs;
        data.numSamples = 512;
        int peak = -1;
        float top = 0;
        for (int n = 0; n < 40; ++n) {
            in[0][31] = in[1][31] = n == 0 ? .9f : 0.f;
            assert(!d->process(data));
            for (int i = 0; i < 512; i++)
                if (std::abs(out[0][i]) > top) {
                    top = std::abs(out[0][i]);
                    peak = n * 512 + i - 31;
                }
        }
        printf("sr=%d setup=%u activated=%u actual=%d max=%f\n", sr, pre, active, peak, top);
        assert(pre == active && peak == int(active) && peak == int(std::lround(45. * sr / 1000)));
        d->setProcessing(false);
        c->setActive(false);
    }
    d->release();
    c->terminate();
    c->release();
    f->release();
    finish();
#ifdef _WIN32
    FreeLibrary(module);
#else
    dlclose(module);
#endif
}
