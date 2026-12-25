# ibenji sauce

Rainline Music · 1.0.2 · Adaptive subsonic high-pass for mono and stereo.

The only parameters are Frequency (5–80 Hz in 0.1 Hz steps, default 25 Hz) and Bypass. Drag the line or click on the graph. Use Shift to drag with finer control. The wheel and left/right keys move by 1 Hz, or 0.1 Hz with Shift. Double-click the frequency to type a value with a decimal point or comma. Press Enter to apply or Escape to cancel. Resizing is shared between instances and saved on this computer. Double-click the graph to return to 25 Hz. The power icon and B toggle bypass. The display spans 5–120 Hz. Grey is the aligned input, white is the output. The thin line shows a straight nominal slope with a rounded transition. Remove the older lowpasss bundles before installing this update because they share the same plug-in IDs.

## Audio

One fixed 45 ms engine runs per instance. The plug-in reports the delay rounded to the nearest sample, including 1,985 samples at 44.1 kHz and 2,160 at 48 kHz. Enable host delay compensation. Bypass retains that delay with a 5 ms crossfade. For null tests compare identical undithered renders aligned at unity gain.

The nominal 27 dB/oct profile targets a 27 dB change from the cutoff (−3.01 dB) to half the cutoff (−30.01 dB) on sustained tones. The asymmetric FIR estimates a low-frequency correction on a 2 kHz grid. It uses 41 ms of lookahead and up to 320 ms of history. The original signal stays at the session rate. Fractional cutoffs interpolate adjacent kernels. Onsets reduce the influence of future samples. Stereo-linked peak protection adjusts the correction, allowing about 0.15 dB of local sample peak growth up to full scale for inputs within full scale.

The response depends on the material. The slope is a first-octave target, not a guarantee of continued rejection at every frequency. Deep attenuation, phase near very low cutoffs and pre-ringing can vary. The adaptive stages can generate modulation products. The plug-in does not control intersample peaks or fix existing overs.

## Compatibility

Windows x64 VST3 uses OpenGL for presentation. Universal macOS VST3 and AU (deployment target 11.0) use JUCE's CoreGraphics and CAMetalLayer renderer with native fallback if Metal is unavailable. The analyzer runs outside the audio callback.

Older projects retain the cutoff and bypass. Stored slope choices are ignored. Projects with 12 or 36 dB/oct now use 45 ms and will sound different. Keep a copy of the previous plug-in and project if exact recall is needed. The plug-in identifier is unchanged.

## Build and verification

Use CMake 3.22+, C++20 and JUCE 9.0.7. CMake downloads the pinned archive unless a JUCE source folder is present. For Windows use Visual Studio 2022 and for macOS use Xcode.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target dsp_test lowpasss_VST3 --parallel 3
ctest --test-dir build -C Release --output-on-failure
```

On macOS add the lowpasss_AU target. Binaries land in build/lowpasss_artefacts/Release. The GitHub Actions workflow builds both platforms, exercises VST3 loading and state recall, checks AU editor lifetime and validates the AU. Native tests use the architecture of the runner. The AU editor check also runs under Rosetta where available. macOS CI signs ad hoc only. Distribution signing and notarization are separate release steps.

For portable DSP tests use -DDSP_ONLY=ON and build dsp_test. The repository includes the coefficient bank. Regenerate it with python tools/design.py using NumPy and SciPy. Small numeric variations between solvers are expected.

The editor embeds subsets of Manrope (Medium, Bold and ExtraBold). See [SIL Open Font License](Assets/OFL.txt).
