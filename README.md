# lowpasss

Rainline Music · 0.4.0 · experimental subsonic high-pass for mono and stereo masters

Drag the line or click the graph to choose the cutoff from 5 to 80 Hz. Double-click to return to 25 Hz. The wheel and arrow keys step by 1 Hz. Hold Shift for fine adjustment. The power icon and B toggle bypass. Both parameters support host automation.

The grey and white spectra show the aligned input and output from 5 to 120 Hz. The thin white curve is the nominal response. The actual attenuation depends on the audio. The OpenGL-backed editor uses custom drawing throughout. Spectrum FFTs run outside the audio callback.

## Processing

A centred low-frequency estimate is subtracted from the delayed full-rate input. A fifth-order sinc decimator suppresses aliasing into the analysis band. Cubic interpolation reconstructs the correction. The nominal high-pass magnitude is `1 / (1 + (sqrt(2) - 1) * (cutoff / frequency)^6)`. At 25 Hz, steady tones at 10, 15, 20, 25 and 40 Hz measure approximately −40, −20, −8.2, −3 and −0.21 dB respectively at 48 kHz.

Strong onsets reduce the influence of future samples. This can leave more sub energy near attacks. Pre-ringing remains possible on complex material. Stereo-linked peak protection scales only the correction. For input within full scale it allows up to about 0.15 dB of local sample peak growth, capped at 0 dBFS. It does not control intersample peaks or repair existing overs.

The plugin reports a fixed delay of 180 frames of round(sample rate / 1000) samples. At 48 kHz this is 8640 samples or 180 ms. Enable plugin delay compensation. Bypass retains this delay and crossfades over 5 ms.

## Build

CMake 3.22+, C++20 and JUCE 9.0.7. CMake downloads the pinned source archive unless a local JUCE directory is present. Use Visual Studio 2022 on Windows or Xcode on macOS.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target dsp_test lowpasss_VST3 --parallel 3
ctest --test-dir build -C Release --output-on-failure
```

On macOS add the lowpasss_AU target. Binaries land in build/lowpasss_artefacts/Release. The [build workflow](https://github.com/RainlineMusic/lowpasss/actions/workflows/build.yml) packages Windows x64 VST3 and macOS universal VST3 and AU test builds. These builds do not include a commercial signature or notarization.

For the portable signal tests configure with `-DDSP_ONLY=ON` and build only dsp_test. The tests cover delay alignment, bypass, impulse behaviour, cutoff calibration, alias rejection and sample peak bounds at four sample rates.
