# Rockman Preamp 0.1.0
Experimental JHS 424-inspired preamp, not a measured circuit emulation. Original DSP; no code copied from audited projects. Two asymmetric stages, approximate two-band shelf EQ between them, master attenuation, fixed 4x oversampling. Generic JUCE editor. Gain ranges (30/24 dB), EQ (+/-12 dB), clipping thresholds and topology are provisional. No cabinet simulation.

## Windows 11 x64
Install Visual Studio 2022 with Desktop development with C++, CMake and Git. From a developer terminal:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```
First configure downloads JUCE 8.0.6. Find the VST3 bundle under `build/RockmanPreamp_artefacts/Release/VST3/`. Copy the complete bundle to `C:\Program Files\Common Files\VST3`, rescan in REAPER Preferences > Plug-ins > VST. Check JUCE licensing before distribution.

## DSP-only tests (no JUCE)
```
cmake -S . -B core-build -DROCKMAN_CORE_ONLY=ON
cmake --build core-build
ctest --test-dir core-build --output-on-failure
```
Tests cover silence, finite output, extreme settings and master mute across four rates. They do not validate aliasing, fidelity, host behavior or the JUCE wrapper. Windows build and REAPER testing remain pending. No third-party repositories modified.

## Project consolidation

The original [424-preamp project](https://github.com/konradsobotadha-coder/424-preamp) and Rockman Preamp are now maintained as one project in this repository. The original 424 repository contained a single README and no additional source files, releases or open issues. Its original content is preserved in [docs/424-preamp-original.md](docs/424-preamp-original.md), with the original history retained at [commit `25ac414`](https://github.com/konradsobotadha-coder/424-preamp/commit/25ac41409973e9934d1cb301f637d86a318b9bdb). Rockman Preamp is the canonical repository for future development, releases and issue tracking.
