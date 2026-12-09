# CPU-202 Lab (VST3)

A macOS/Windows VST3 instrument for auditioning the CPU-202-inspired oscillator and filter work inside a DAW. The project is separate from the FM-1 firmware build and does not alter firmware defaults.

## Build (macOS)

Requires CMake 3.22+, Xcode command-line tools and an internet connection for the JUCE source checkout.

```sh
cmake -S tools/cpu202-vst3 -B build/cpu202-vst3 -DCMAKE_BUILD_TYPE=Release
cmake --build build/cpu202-vst3 --config Release --target CPU202Lab_VST3
```

The VST3 bundle is produced under `build/cpu202-vst3/CPU202Lab_artefacts/Release/VST3/`. The standalone target can also be built with `--target CPU202Lab_Standalone`. The CI build targets macOS 14.4 and produces a universal arm64/x86_64 binary.

## Controls

- Saw / pulse oscillator, pulse width and sub oscillator
- SVF / four-stage OTA cascade filter
- Cutoff, resonance and drive
- Amp attack, decay, sustain and release
- Output level
- MIDI note input; monophonic voice

## DSP scope

The OTA mode ports the firmware candidate's four-stage TPT recurrence and delayed resonance-feedback topology to floating point. Its coefficient is solved at runtime using the same per-stage -3 dB cascade calibration target as `tools/gen_tables.py`. The SVF mode is a floating-point trapezoidal SVF using the firmware's two Butterworth Q targets.

This is an audition instrument, not a bit-exact emulator of the FM-1 target. The firmware's fixed-point quantisation, oscillator implementation, envelope/modulation plumbing, sample-rate constraints and hardware output path are not reproduced exactly. The host oscillator uses polyBLEP waveforms to reduce aliasing. Compare the sound and behaviour with the FM-1 and reference MC-202 recordings before drawing hardware-equivalence conclusions.

JUCE 8.0.2 is fetched from its upstream repository at configure time. The macOS 14.4 deployment target enables JUCE's ScreenCaptureKit-based window snapshot implementation when building with the macOS 15 SDK. This project is GPL-3.0-only, consistent with the repository's top-level licence.
