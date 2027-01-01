# Rockman 424 Analyzer v0.1.5 (experimental)

Native C++20/JUCE 8.0.11 desktop measurement application for Windows x64. Built separately from the VST3; the existing plugin files are unchanged. ASIO enabled on Windows using the bundled JUCE headers; install SSL's official SSL 12 ASIO driver independently. No claim of hardware compatibility until physical testing. Check JUCE and ASIO licensing before distributing binaries.

## Build
Install Visual Studio 2022 Desktop development with C++, CMake, Git.
```powershell
cmake -S Analyzer -B analyzer-build -G "Visual Studio 17 2022" -A x64
cmake --build analyzer-build --config Release --parallel 4
ctest --test-dir analyzer-build -C Release --output-on-failure
```
The Actions workflow builds and uploads the executable as an artifact if successful.

## Audio device and explicit routing (v0.1.4)
- Start the app without an attached interface: no audio device is opened until **Audio device settings** is clicked.
- In SSL's case select the installed SSL ASIO driver, select the shared SSL 12 device, click **Open device**, choose the sample rate/buffer and click **Apply format** if needed; then close device settings. There is deliberately no built-in test-tone button in device settings.
- Select the **MEASUREMENT INPUT** (return from the pedal) and **GENERATOR OUTPUT** (send to the pedal) independently. Dropdowns list actual driver-reported channel numbers and names, not an assumed SSL port layout. Prefer physical line channels; avoid monitor/headphone, digital or virtual loopback channels unless intentionally required.
- Click **Apply routing**. The app explicitly requests only those two mono channels and checks that the driver activated exactly them. Read the displayed active input/output and CONFIRMED status before arming. On any failure it stays locked, and no generator signal is emitted. Opening device settings, changing a route or restarting/changing the audio device locks the generator; select/apply again and re-arm. Recalibrate after any route or device settings change.
- Example only: if a dedicated physical line output and physical line input are available, wire the selected output to the JHS input and JHS output to the selected line input. Names and availability depend on the driver and hardware; verify in SSL 360° and on the actual interface. The app cannot detect external mixer routing or analogue wiring. Keep monitors and headphones muted and direct monitoring/loopback disabled throughout.
- Session JSON records the driver type/device, 1-based driver channel indices, channel names and buffer size used for the captured session. Routing unit tests check packed and sparse driver callback buffers, ambiguous channel rejection, silence and device-generation locking; they are not a physical SSL test.

## On-screen pedal guide (v0.1.5)
The Polish guided workflow explains routing, direct loopback calibration, connecting and engaging the JHS, setting the five physical knobs, confirming safe levels, recording, exporting and advancing. The app draws GAIN 1, GAIN 2, BASS, TREBLE and VOLUME (Master) with pointer, percentage of mechanical travel, and approximate clock position. Zero means the fully counterclockwise stop, 50% half travel, and 100% fully clockwise. The clock schematic assumes a 270-degree sweep (7:30 to 4:30) solely as a visual aid, not a verified JHS potentiometer angle. MIN/MAX and percentage take precedence. Actual controls are set manually; there is no remote knob or bypass sensing.
- The 25 gain pairs progress from 0/0 through 0/25 etc. to 100/100. BASS and TREBLE default to the midpoint (model value 0), and VOLUME defaults to 50%. EQ sliders -100..+100 correspond to physical 0..100% travel. VOLUME is normalized 0..100%.
- Keep EQ and VOLUME fixed for a comparable 25-point set. If analogue levels cause overload, stop and correct levels safely before re-calibration and a new capture.
- The measurement button remains locked until the user confirms the pedal is engaged and the five physical settings match the diagram, in addition to the prior routing, calibration and safety gates. Target changes, new steps and device changes clear confirmation and disarm the generator.
- Export saves the measured step and its frozen target positions (percentage of physical travel and approximate clock), labeled as user-confirmed rather than independently sensed. Next is unlocked only after exporting a capture matching the current step, device generation and targets. Previous can revisit a step; the workflow is manual, not a persistent completed-step database.
- Control labels follow the JHS manual: https://shop.warwick.de/media/74/69/91/1755130050/846689d28c1bf8a2_JHS_424_Manual_EN_DE_FR.pdf.pdf

## Safe setup and calibration
1. Disconnect/turn down speakers and headphones, disable direct monitoring and any loopback/DAW monitoring, set interface output to minimum. Turn phantom power off. Select ASIO in Audio device settings, then explicitly select and apply one physical input and one physical output, preferably dedicated line channels. Never use a headphone or speaker power output. Close REAPER if it holds the driver.
2. Connect selected line output directly to selected line input. Start with low hardware gain/output. Arm, calibrate: a -40 dBFS stepped sine and quiet impulse are sent. The program measures round-trip delay and frequency response in digital units. It is not a voltage calibration. Stop on any overload.
3. At minimum hardware output and with routing muted, remove loopback and connect line output to JHS input, JHS output to interface line input, using cables appropriate for the equipment. Keep output very low and increase gradually only if needed. A line output is not equivalent to a guitar pickup; no software can reproduce the impedance matching of a reamp box. The app caps peak stimulus at -18 dBFS, starts at -40 dBFS, never monitors input to output, stops on input peak >= 0.98. This does not guarantee safe analogue voltage or absence of clipping earlier in the chain.
4. Set the physical Gain positions shown by the wizard, set EQ/master physically to the annotated sliders, and arm before each capture. Sliders are metadata/model controls, not remote controls of JHS. Each step is 0/25/50/75/100% per gain. Export before advancing. Level changes on the interface invalidate calibration even if the app cannot detect them; repeat loopback if hardware settings change.
5. Signal choices: 31-frequency stepped sine (20 Hz to 20 kHz, subject to Nyquist); sine for H2-H10 THD; multitone or impulse for raw captures and FFT. Sine frequency is clamped below Nyquist. Stop cancels capture, aborted sessions cannot export. Calibration can be exported too. Export creates a unique session directory.
6. Hardware curves are displayed with loopback magnitude correction where matching calibration frequencies are available. For arbitrary sine frequencies, correction is log-frequency interpolated within the calibration grid; outside it the result is raw and the corrected CSV column is empty. The FFT uses a Hann window, zero input levels are floored. THD is H2-H10 below Nyquist, not THD+N. Measurements use stable windows, not sample-accurate phase alignment. Comparison renders the existing Rockman core with its 4x JUCE oversampling; hardware and DSP calibrations are not guaranteed equivalent.
7. WAVs use IEEE float32 mono, aligned by capture timeline (raw delay included). CSV includes frequency/gain, FFT bins and individual harmonic peaks; JSON records physical positions, test level, sample rate, delay and harmonic data. Raw captures can be used to develop more accurate measurement and training procedures.

## Limits
No physical SSL/JHS or Windows device tests in development environment. The firmware/driver is not included. Calibration is digital loopback only; changing analogue hardware gain requires recalibration. Gain steps require manual positions. No independent absolute voltage/impedance, phase response, THD+N, or automatic gain sweep. The app does not load arbitrary VST3 plugins. Windows build status is shown by GitHub Actions; a source commit is not a compiled executable.

