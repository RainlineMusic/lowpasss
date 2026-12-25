# lowpasss

Rainline Music · 0.6.1 · experimental subsonic high-pass for mono and stereo masters

Drag the line or click the graph to choose the cutoff from 5 to 80 Hz. Double-click to return to 25 Hz. The wheel and arrow keys step by 1 Hz. Hold Shift for fine adjustment. The power icon and B toggle bypass. Frequency and bypass support host automation.

Drag the short horizontal bar on the rising curve up to soften the slope or down to steepen it. The mouse wheel over the bar and the up/down arrows also change the slope. Double-click the bar to restore 24. Near 5 Hz the bar moves to the right of the knee. Hover to see the latency.

| Slope | Delay | Samples at 44.1 kHz | Samples at 48 kHz | Measured change from 30 to 15 Hz at a 30 Hz cutoff |
|---|---:|---:|---:|---:|
| 12 dB/oct | 35 ms | 1544 | 1680 | 11.99 dB |
| 24 dB/oct | 45 ms | 1985 | 2160 | 26.47 dB |
| 36 dB/oct | 70 ms | 3087 | 3360 | 35.85 dB |

The labels describe nominal profiles. The 24 setting retains the 0.5.0 nominal response and is used for existing projects by default. Actual slopes vary with frequency. Changing modes updates host latency, so the slope is a manual choice. The plugin keeps all three processing histories warm and crossfades over 5 ms. A host may briefly resynchronise during a change. For null tests, select the mode before playback and verify that the host has applied delay compensation. Compare identical renders at unity gain without dithering. Bypass should null after alignment. In active mode the local peak and attack protection can leave low-level broadband differences.

The grey and white spectra show the aligned input and output from 5 to 120 Hz. The thin white curve is the nominal response. The actual attenuation depends on the audio. The OpenGL-backed editor uses custom drawing throughout. Spectrum FFTs run outside the audio callback.

## Processing

A 2 kHz analysis path estimates the subsonic correction with an asymmetric FIR. The dry path stays at full sample rate. The FIR uses 31, 41 or 66 ms of lookahead and up to 280 ms of history. A fifth-order sinc decimator and cubic interpolation handle rate conversion. Frequency changes interpolate precomputed coefficients. The steep profile uses a finer grid at 5–10 Hz. The graph shows the smooth design target. Expect deviations near the bottom of the range and on transients.

Version 0.6.1 rejects slow bass beating and checks for a sustained upper tone before engaging attack protection. If the bass note continues under a high-frequency hit, a separate continuity test can keep the cut engaged. A short preview inside the existing latency smooths changes in peak protection. Both protections remain signal-dependent and can produce intermodulation.

Strong onsets reduce the influence of future samples. This can leave more sub energy near attacks. Pre-ringing remains possible on complex material. Stereo-linked peak protection scales only the correction. For input within full scale it allows up to about 0.15 dB of local sample peak growth, capped at 0 dBFS. It does not control intersample peaks or repair existing overs.

The plugin reports the current mode delay rounded to the nearest sample. Enable plugin delay compensation. Bypass retains this delay and crossfades over 5 ms.

## Build

CMake 3.22+, C++20 and JUCE 9.0.7. CMake downloads the pinned source archive unless a local JUCE directory is present. Use Visual Studio 2022 on Windows or Xcode on macOS.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target dsp_test lowpasss_VST3 --parallel 3
ctest --test-dir build -C Release --output-on-failure
```

On macOS add the lowpasss_AU target. Binaries land in build/lowpasss_artefacts/Release. The [build workflow](https://github.com/RainlineMusic/lowpasss/actions/workflows/build.yml) packages Windows x64 VST3 on push. A manual run also builds universal macOS VST3 and AU. These builds do not include a commercial signature or notarization.

For the portable signal tests configure with `-DDSP_ONLY=ON` and build only dsp_test. The tests cover delay alignment, bypass, impulse behaviour, cutoff calibration, alias rejection and sample peak bounds at 32, 44.1, 48, 88.2, 96, 176.4 and 192 kHz.

The coefficient bank is included. To regenerate the banks, run `python tools/design.py` and `python tools/slopes.py` with NumPy and SciPy installed. Set OPENBLAS_NUM_THREADS=1 to avoid excessive threading. Small numeric differences between solvers are expected.

The editor embeds subsets of Manrope (Medium, Bold and ExtraBold). See [SIL Open Font License](Assets/OFL.txt).
