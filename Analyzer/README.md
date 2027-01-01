# Rockman 424 Analyzer v0.1.0 (experimental)

Native C++20/JUCE 8.0.11 desktop measurement application for Windows x64. Built separately from the VST3; the existing plugin files are unchanged. ASIO enabled on Windows using the bundled JUCE headers; install SSL's official SSL 12 ASIO driver independently. No claim of hardware compatibility until physical testing. Check JUCE and ASIO licensing before distributing binaries.

## Build
Install Visual Studio 2022 Desktop development with C++, CMake, Git.
```powershell
cmake -S Analyzer -B analyzer-build -G "Visual Studio 17 2022" -A x64
cmake --build analyzer-build --config Release --parallel 4
ctest --test-dir analyzer-build -C Release --output-on-failure
```
The Actions workflow builds and uploads the executable as an artifact if successful.

## Safe setup and calibration
1. Disconnect/turn down speakers and headphones, disable direct monitoring and any loopback/DAW monitoring, set interface output to minimum. Turn phantom power off. Select ASIO in Audio settings, one physical input and one physical output, preferably dedicated line channels. Never use a headphone or speaker power output. Close REAPER if it holds the driver.
2. Connect selected line output directly to selected line input. Start with low hardware gain/output. Arm, calibrate: a -40 dBFS stepped sine and quiet impulse are sent. The program measures round-trip delay and frequency response in digital units. It is not a voltage calibration. Stop on any overload.
3. At minimum hardware output and with routing muted, remove loopback and connect line output to JHS input, JHS output to interface line input, using cables appropriate for the equipment. Keep output very low and increase gradually only if needed. A line output is not equivalent to a guitar pickup; no software can reproduce the impedance matching of a reamp box. The app caps peak stimulus at -18 dBFS, starts at -40 dBFS, never monitors input to output, stops on input peak >= 0.98. This does not guarantee safe analogue voltage or absence of clipping earlier in the chain.
4. Set the physical Gain positions shown by the wizard, set EQ/master physically to the annotated sliders, and arm before each capture. Sliders are metadata/model controls, not remote controls of JHS. Each step is 0/25/50/75/100% per gain. Export before advancing. Level changes on the interface invalidate calibration even if the app cannot detect them; repeat loopback if hardware settings change.
5. Signal choices: 31-frequency stepped sine (20 Hz to 20 kHz, subject to Nyquist); sine for H2-H10 THD; multitone or impulse for raw captures and FFT. Sine frequency is clamped below Nyquist. Stop cancels capture, aborted sessions cannot export. Calibration can be exported too. Export creates a unique session directory.
6. Hardware curves are displayed with loopback magnitude correction where matching calibration frequencies are available. For arbitrary sine frequencies, correction is log-frequency interpolated within the calibration grid; outside it the result is raw and the corrected CSV column is empty. The FFT uses a Hann window, zero input levels are floored. THD is H2-H10 below Nyquist, not THD+N. Measurements use stable windows, not sample-accurate phase alignment. Comparison renders the existing Rockman core with its 4x JUCE oversampling; hardware and DSP calibrations are not guaranteed equivalent.
7. WAVs use IEEE float32 mono, aligned by capture timeline (raw delay included). CSV includes frequency/gain, FFT bins and individual harmonic peaks; JSON records physical positions, test level, sample rate, delay and harmonic data. Raw captures can be used to develop more accurate measurement and training procedures.

## Limits
No physical SSL/JHS or Windows device tests in development environment. The firmware/driver is not included. Calibration is digital loopback only; changing analogue hardware gain requires recalibration. Gain steps require manual positions. No independent absolute voltage/impedance, phase response, THD+N, or automatic gain sweep. The app does not load arbitrary VST3 plugins. Windows build status is shown by GitHub Actions; a source commit is not a compiled executable.
