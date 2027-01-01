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
