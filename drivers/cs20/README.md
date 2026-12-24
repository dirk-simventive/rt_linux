# CS20 Linux acquisition

The camera is a DFRobot SEN0579. DFRobot identifies it as a CS20 and links
to the Synexens resources and SDK. Confirm the attached unit's product variant
and firmware during SDK enumeration. Keep its serial number in local capture
metadata when needed for calibration or multi-device selection.

- [DFRobot product documentation](https://wiki.dfrobot.com/sen0579/)
- [DFRobot SEN0579 SDK distribution](https://github.com/DFRobot-dl/SDK-SEN0579)
- [Synexens CS20 support](https://support.tofsensors.com/product/CS20.html)

## Linux device identification

The bench unit enumerates as USB `2222:6666`. The `lsusb` label is
“MacAlly USB 2.0 Camera”, and the USB manufacturer descriptor says Sonix.
The vendor SDK identifies the unit as `Synexens CS20 DUAL-FREQ`. The
Linux video node is assigned dynamically. Check the USB ID after reconnecting.

## Build and run

The recorder uses the Synexens Linux x86-64 SDK 4.2.5.0 and the system
OpenCV 4 development package. Extract the SDK into
`.local/cs20/sdk-4.2.5.0` under the repository root so that `bin`,
`include`, and `lib` are directly inside that directory. The SDK and
the default build directory, `.local/cs20/build`, are Git-ignored.
Set `CS20_SDK_PATH` or `CS20_BUILD_DIR` to override those locations.
Start with the camera plugged in and any other camera viewers closed.

From the `rt_linux` root:

```bash
bash drivers/cs20/build.sh
bash drivers/cs20/run.sh
```

### Skipped calibration download

`run.sh` and `run_benchmark.sh` preload
`libcs20-skip-calibration-download.so`, which both build scripts produce.
Without the hook the SDK delivers 6 frames/s for about 21 s after start
while it reads a calibration block from the camera EEPROM. That block
fails its MD5 check on the bench unit, so the SDK always ends with its
built-in default calibration. The hook answers the register accesses of
that download thread inside the process. The SDK reaches the same default
calibration without the slow period. The hook writes nothing to the camera.
Other register accesses pass through unchanged. The recorder logs
`calibration_download_hook` and `calibration_download_skipped_accesses` in
`camera.txt`; the benchmark logs them in `benchmark.txt`. Set
`CS20_SKIP_CALIBRATION_DOWNLOAD=0` to start with the unmodified SDK. Do not
use the hook on a camera whose EEPROM calibration is valid: it would
replace that camera's own calibration with the default. The hook matches
SDK 4.2.5.0 symbols and reports itself inactive if they are missing. See
[the measurements](benchmark.md#eeprom-calibration-and-slow-start).

### Required kernel setting: `uvcvideo nodrop=0`

Set the `uvcvideo` module parameter `nodrop` to `0` before acquisition.
Otherwise the SDK reconstructs depth from incomplete USB frames and
produces torn frames. See
[the root cause](benchmark.md#root-cause-of-the-tearing-incomplete-usb-frames).
Apply it immediately (until reboot), then make it persistent:

```bash
echo 0 | sudo tee /sys/module/uvcvideo/parameters/nodrop
echo 'options uvcvideo nodrop=0' | sudo tee /etc/modprobe.d/uvcvideo-nodrop.conf
```

The setting affects every UVC camera on the host. It makes the kernel
requeue frames it has flagged as incomplete instead of returning them.
The recorder and benchmark print a warning at startup when the value is
not `0`. They log it as `uvcvideo_nodrop` in `camera.txt` and
`benchmark.txt`.

1. Wait for the color depth preview. The UI shows the delivered frame rate
   over two-second windows and the live integration-time readback in
   microseconds. Black pixels represent low invalid codes in the
   preview. **Depth p1** shows the first percentile of valid depth in the
   displayed frame, in whole millimetres. It uses the active depth mask
   when enabled. The readout does not modify recorded depth.
2. Click **Record** to start a new take. Click **Stop recording** to finish it.
3. Click **Play last** to replay the newest take from this session using its
   host timestamps. Click **Return to live** to leave playback early.
4. Drag the preview window edges to resize it, or use the window manager's
   maximize control. Press **F11** for full screen and **Esc** to leave full
   screen. Press **q**, press **Esc** in windowed mode, or close the window
   to stop recording and exit.
   Each take is written to a timestamped folder under `../recordings/cs20/`.
   Pass a directory as the first argument to `run.sh` to override that root.

**Skip frames: >10% beyond 5 m** starts off. Enable it before a take to
omit entire frames with more than 10% of all pixels reporting above
5000 mm. `Input >5 m` shows the percentage for the newest incoming frame,
even when the preview holds the last accepted frame. Saved frames keep
their original timestamps, including gaps
from skipped frames. `camera.txt` logs the option and `summary.txt` logs
the number skipped. That rule is best for a controlled scene with little
out-of-range background. If a large background area reports beyond 5 m,
leave it off.

**Mask depth outside 0.18–1.5 m** starts off. It shows pixels outside
that range in black in live preview and playback. When selected before
recording, it also writes those samples as invalid depth code 0 in the new
take. Both endpoints are included. Turbo colors run from purple at 0.18 m
to dark red at 1.5 m with the mask on. With the mask off, the color scale
covers 0–5 m and the recorder saves the full depth range. The input quality
readouts and optional frame-skip rules inspect unmasked depth.

**Skip frames: widespread depth jumps** also starts off. It compares each
depth pixel with the median of its 5 × 5 neighborhood and counts differences
greater than 1000 mm when both values are at least 100 mm. If at least 10%
of all pixels meet that condition, the preview and recorder skip the frame
with this option enabled. The check leaves the depth samples of accepted
frames intact. Use it by itself when the scene has a distant background.
The metadata records both rules, and the summary counts matches for each
enabled rule plus the total number of distinct frames skipped.

Click **SDK filters** in the upper-right of the preview to open the live
filter panel. Turn on **SDK filtering** to enable the automatic Amplitude
filter, then click individual filters to add or remove them in chain order.
The panel shows the SDK's readback and reports rejected operations. **Trail**
has its own switch. Controls are locked during a take, and `camera.txt`
records the master switch, Trail, and the filter chain in SDK order.

Acquisition explicitly requests `320 × 240` depth on every launch and uses
the SDK's depth-only stream by default. Set `CS20_STREAM=depthir` to
request depth + IR. The recorder does not set an FPS target.
The first six-second bench take delivered 116 frames at 22.53 frames/s
with zero application queue drops. The host timestamps increased across the
take, and the SDK timestamp field was zero.
`depth.u16le` contains consecutive, row-major, little-endian uint16 frames.
`frames.csv` contains the host monotonic receipt time in seconds and the SDK
timestamp as supplied. `camera.txt` contains the camera intrinsics returned
by the SDK when available. `summary.txt` contains the saved frame count and
the number of frames dropped by the application's bounded callback queue.
Check `gaps_over_100ms` for pauses between consecutive saved frames even
when queue drops are zero. Rejected frames can also cause gaps. Live reports
`saved_fps` as frames divided by six seconds (`fps_basis=requested_duration`).
The plain recorder divides frame intervals by elapsed host time between the
first and last saved frames (`fps_basis=host_span`). It omits the rate when
there is no positive interval.
The C++ acquisition class keeps disk and preview work outside the SDK callback.

The recorder reports SDK filter state at startup and saves it in
`camera.txt`. To turn off the SDK trail filter if it is active, launch
with `CS20_TRAIL_FILTER_OFF=1 bash drivers/cs20/run.sh`. On the bench CS20
Dual-Freq, the SDK reported software filtering and trail filtering already
off, an empty filter list, and hardware filtering unavailable.

For motion comparisons, launch with `CS20_INTEGRATION_TIME=290 bash drivers/cs20/run.sh`
or use `580` for the measured baseline at 320 × 240. The recorder checks
the requested value against the camera's reported range and logs its readback
in `camera.txt`. The current value can carry across preview restarts. Request
the baseline explicitly when making a comparison take.

## First wall test

Use a flat matte wall that fills the image. Mount the camera perpendicular to
the wall and measure the distance along the camera's optical axis. Keep the
mount still and let the live view settle before recording 5–10 seconds.
Write down the measured distance, the measurement reference on the housing
and any obstructions or changes in lighting.

Compare per-pixel medians across the recording, masking invalid samples for the
analysis. Compare the center median to the measured distance and report the
spread across the image. A plane tilt produces a directional depth gradient.
Radial growth toward the edges can indicate a range-versus-axial-depth
convention difference. Run a second take at another known distance if needed
to separate geometry from a systematic depth error.

The current replay UI reads a MAT-file containing `recording.td` and
`recording.cords` timeseries and takes its calibration from
`td_cameraIntrinsics`. Use the CS20 calibration for real-camera tests.
When cord telemetry is unavailable, the replay adapter needs to represent
that explicitly. Preserve the existing synthetic replay behavior.

### Best tested stationary setting

For the fixed bench scene in the follow-up benchmark, the best tested
configuration was depth-only callbacks, integration 580, and SDK software
filtering enabled with the SDK's existing chain. The normal launcher uses
that configuration:

```bash
bash drivers/cs20/run.sh
```

Per-run overrides remain available through `CS20_STREAM`,
`CS20_INTEGRATION_TIME`, `CS20_SDK_FILTER`, and `CS20_SKIP_TORN`.

`master-only` sets and verifies the SDK master switch and skips the recorder's
automatic filter additions. With the optional frame skips and depth mask
off, the recorder saves the SDK depth output without application-side edits.
With `uvcvideo nodrop=1`, the stationary result still had depth corruption.
With `nodrop=0`, two 900-frame stationary depth runs had no flagged frames.
See [the benchmark](benchmark.md) for the measurements.

## Recordings made before 2026-12-10

Recordings made before the `nodrop=0` setting can contain torn depth
frames. Torn frames usually come in consecutive pairs. Recordings made
before the recorder logged `uvcvideo_nodrop` in `camera.txt` should be
treated as recorded with `nodrop=1`.

The intrinsics in `camera.txt` of all recordings to date are not this
camera's own calibration. The calibration block in the bench unit's
EEPROM fails its MD5 check. The SDK then uses a default calibration of a
reference unit that is built into the SDK library. The bench unit's
EEPROM intrinsics differ from those defaults by about 1.2% in fx, 1.6% in
fy, and 1–2 px in the principal point. The intrinsics fields of the
EEPROM block are intact. The values and a raw dump are kept locally in
`.local/cs20/eeprom-calibration/`. See
[the calibration finding](benchmark.md#eeprom-calibration-and-slow-start).

## Single-frequency detection

Live selects the detection input from the SDK camera type. The single-frequency
CS20 uses a 5×5 median where both the pixel and its local median exceed 900 mm.
This preserves missing pixels and near targets. The filter only affects detector
input. The preview and native recording retain the original depth values,
subject to their existing range mask settings. The dual-frequency path skips it.

New recordings store `cs20_frequency=single` or `dual` in `camera.txt`.
Legacy takes keep the original replay behavior unless explicitly identified
as single-frequency, for example:

```bash
CS20_REPLAY_SINGLE=1 bash drivers/cs20/run.sh --replay ../recordings/cs20/20261219-204258-0
```

On that 97-frame background sample the candidate count fell from 71 to zero.
Check distant real targets before relying on sensitivity beyond 900 mm.
For a camera with valid factory calibration use `CS20_SKIP_CALIBRATION_DOWNLOAD=0`
when starting Live.

## Standalone tracking replay

Run from the root of `rt_linux` on x86-64 Linux. The build needs the sibling
`../simulink-robot-models` checkout, MATLAB with MATLAB Coder (tested on
R2025b), g++, pkg-config and OpenCV 4 development files. The executable runs
without MATLAB, ROS or the camera SDK.

```bash
bash drivers/cs20/tracker/build.sh
take=../recordings/cs20/20261210-204739-0
tracker=.local/cs20/tracker/cs20_tracker
"$tracker" --replay "$take"
```

Space toggles pause, N advances one frame and pauses, R restarts with a
fresh track and Q exits. The final frame stays on screen. Playback uses
host timestamp intervals and processes every frame, so it can slow down.
The display reports source FPS and detection time excluding rendering.
White rings mark candidates. Green means measured and amber means predicted.
The outline connects T1–T4. ID score describes the current four-tip
identification, so a tracked constellation can persist with a low score.

For headless use, export a one-based frame to a new file, or compare the
native outputs with interpreted MATLAB (requires Python 3 and NumPy).

```bash
"$tracker" --replay "$take" --snapshot 90 .local/cs20/example.png
bash drivers/cs20/tracker/verify.sh "$take"
```

The `--csv` option emits one headerless row per frame in capture order.
Columns are T1–T4 and udder states (0 unknown, 1 predicted, 2 measured),
identification score, candidate count and XYZ triples in upright optical
mm for T1–T4, udder and 64 candidate slots. Unused positions are NaN.

The entry point follows the camera-only replay UI using the shared MATLAB
detection functions, without arm, cord or cup constraints. It uses the recorded tracker rotation and mask (legacy defaults to
180 degrees and no mask), uses the recorded pinhole intrinsics
and treats raw values 0 and 1 as missing. Existing fallback calibration
limitations still apply. The generated tracker holds one stream of state.
Its interface is fixed size, and it is built without dynamic memory: every
array has a static bound, and buildTracker fails if the generated code
contains a heap array or allocation. Below the image midline, only
candidates within 60 mm of a tracked teat are kept (td_candidateFilter), so
the candidate slots mostly hold upper-half candidates. Regenerate after model changes. Generated files and verification
outputs stay under the ignored .local/cs20/tracker folder.

For a camera-free orientation test, run
`bash drivers/cs20/run.sh --replay ../recordings/cs20/YYYYMMDD-HHMMSS-0`
with an existing take directory. Replay starts with the recorded rotation.
Press **F** to flip the current frame and reset tracking, even while paused.
The angle in the viewer is the rotation applied to the native frame.
**R** restarts playback with the selected rotation. The files stay unchanged.

## Live CS20 tracking

Building Live requires Qt 5 development files (`qtbase5-dev` on Ubuntu).
With the SDK installed, the tracker build also links the live viewer and
rebuilds the recorder and calibration hook. To reuse an existing generated
library after a C++ change, run the following from the repository root.

```bash
bash drivers/cs20/tracker/link.sh
bash drivers/cs20/run.sh --live
```

To test Right Arrow and Space with focus on the window and on the image, run
the Qt keyboard test without a camera.

```bash
g++ -std=c++17 -fPIC drivers/cs20/tracker/test_record_key.cpp \
    $(pkg-config --cflags --libs opencv4 Qt5Widgets Qt5Test) -o .local/cs20/tracker/test_record_key
QT_QPA_PLATFORM=offscreen .local/cs20/tracker/test_record_key
```

Live renders native 320×240 depth with controls in a separate footer.
Replay retains its 3× enlargement. Both Live and the plain recorder limit
OpenCV to one thread. The recorder waits 100 ms between preview updates
and 15 ms in playback. It drains the capture queue independently of how
many frames are displayed. Headless Live skips rendering.

Use the repository launcher after rebuilding. Leave the HP snapshot's
display and threading preloads out of this build. See the
[EliteBook measurements](../../docs/cs20-elitebook.md).

To check both layouts without a camera after generating the tracker headers,
run from the repository root with MATLAB on PATH.

```bash
root=$(dirname "$(dirname "$(readlink -f "$(command -v matlab)")")")
g++ -std=c++17 -I"$root/extern/include" -I.local/cs20/tracker \
    drivers/cs20/tracker/test_display.cpp $(pkg-config --cflags --libs opencv4) \
    -o .local/cs20/tracker/test_display
.local/cs20/tracker/test_display
```

### Measurement day

Close other camera applications, check that `cat /sys/module/uvcvideo/parameters/nodrop`
prints `0`, then choose one command from the repository root.

```bash
python3 drivers/cs20/pair.py --single
python3 drivers/cs20/pair.py --dual
```

Each opens only the selected camera, even with both connected. The single
uses normal calibration. Allow about 25 seconds for a cold cache before
measuring. The dual command assumes the original unit with faulty EEPROM
and uses the calibration bypass. Both start at 290 µs with the range mask
off. Press **E** between takes to cycle 290 → 145 → 580 → 290 µs.
In the updated offline package use `python3 ~/github/barn-pair/pair.py --single`
or `python3 ~/github/barn-pair/pair.py --dual`. The same flags work with
`~/github/barn-pair/start-both`. Omit the flag for synchronized capture.
The original positional arguments `single`, `dual` and `both` still work.
Individual mode saves all queued frames at the camera's delivered rate.
The camera type is recorded in `camera.txt` as `cs20_frequency`.

Drag the live window edges to resize it or use the title bar to maximize it.
**F11** toggles full screen and **Esc** leaves full screen. **Depth p1**
shows the first percentile of valid displayed depths in millimetres, including
during recording. It reads `--` when no valid pixels remain.

The live window starts with tracking on and rotates the native image 180°
for the normal physical camera position. Check that the teat tips point down
in the preview. Press **F** between takes to switch between 0° and 180°.
This also updates the intrinsics and resets tracking. The status bar shows
the current rotation. Set `CS20_UPSIDE_DOWN=0` for the previous zero-rotation
startup. The writer preserves native pixels and records the selected rotation
in `camera.txt` for replay.

1. Focus the live window and tap **Right Arrow** or **Space**. The red bar shows the remaining
   time and number of frames captured. Tracking runs continuously, even
   between takes. No lock is required to record.
2. After six seconds the green bar shows the session count, last folder,
   frame count and any queue drops. Check for drops or a low frame count.
   Additional triggers during recording are ignored.
3. Tap **Right Arrow** or **Space** for the next measurement. **R** resets tracking.
   **Q** or windowed **Esc** exits after finishing any active take.
4. TEMP teat gates: **1** toggles *one side free* (background at least
   40 mm farther beside one side of the teat), **2** the *shape checks*
   (3D fit at most 12 mm RMS, tip-to-axis gap at most 6 mm, diameter
   spread at most 0.55), and **3** the *midline filter* (drop every
   candidate below the midline unless it lies within 60 mm of a tracked
   teat). The green bar shows each gate green when on, and the terminal
   prints every change. All three start on; set `CS20_GATES=001` for
   example to start with gates 1 and 2 off, as before. The
   gates change processing only, not the recorded depth, so replay any
   take with `CS20_GATES` to compare.

In individual mode each press creates `../recordings/cs20/YYYYMMDD-HHMMSS-0/` using local time.
The suffix increments on collisions. The writer stores all queued native
depth frames received in the six-second interval starting at the trigger,
including frames skipped by the preview. It saves `depth.u16le`, `frames.csv`,
`camera.txt` and `summary.txt`. A missing summary indicates an unfinished
take. At 24.4 fps expect about 146 frames per single-frequency take
(2.25 GB for 100 takes). At 22.5 fps expect about 135 frames per dual take.
Check the first recording with the standalone replay before continuing.

For a finite test without a window, run
`bash drivers/cs20/run.sh --live --frames 225`. Set `CS20_SHOW=1` to show
the same test. Finite tests disable recording. The SDK and startup profile are
shared with the recorder. Live tracking requires `uvcvideo nodrop=0`.
The calibration bypass still uses SDK default intrinsics on the bench camera.

The viewer processes the newest queued frame and resets after a gap over
0.5 s. The summary separates discarded startup frames from subsequent
queue skips. Gaps over 65 ms are measured between processed frame receipt
timestamps and can include USB or application delays. Detection timing
excludes capture and rendering. Constellation frames can include predicted
positions. The all_measured counter requires four current matches.

With `run.sh --live` the live depth mask defaults to `CS20_DEPTH_MASK=1`. This replaces values
outside 180–1500 mm with zero before detection and display. Both endpoints
are included. Set `CS20_DEPTH_MASK=0` to disable it. The mask leaves recorded pixels and SDK settings unchanged.
`CS20_UPSIDE_DOWN=0` means no software rotation, regardless of port position.

```bash
CS20_DEPTH_MASK=1 CS20_UPSIDE_DOWN=0 bash drivers/cs20/run.sh --live
```

## Paired Live capture

**Offline barn package** — After extraction, run `bash ~/github/barn-pair/start-both --install`
once. Open **CS20 Dual Live** from Applications or the desktop, or run
`~/github/barn-pair/start-both` directly. Keep the existing barn SDK installed.

After linking Live, run `python3 drivers/cs20/pair.py --check` to verify
dependencies, then `python3 drivers/cs20/pair.py` with both cameras connected.
Use this launcher only for the single-frequency camera with normal calibration
and the known dual-frequency unit with faulty EEPROM. The launcher selects
each SDK type explicitly, separates caches and enables the bypass only on
the dual unit. It starts at 290 µs with the preview depth mask off.

Run `python3 ~/github/barn-pair/pair.py both` on the updated barn laptop.
Wait until both previews show **RIGHT/SPACE**. Tap **Right Arrow** or **Space** in either
window to record both cameras. Both writers use the same six-second host
time window starting 200 ms after the launcher receives the request.
The cameras have independent sensor clocks. Compare `host_seconds` in the
two CSV files to align frames. Frame counts may differ.

For example, one completed measurement contains both directories below.

```text
~/github/recordings/cs20/20261222-101454-0-pair/single/
~/github/recordings/cs20/20261222-101454-0-pair/dual/
```

Each has its own native depth file, frame timestamps, summary and
`camera.txt` with `cs20_frequency`, `pair_id` and `pair_start_monotonic_ns`.
For replay, select the single or dual subdirectory. The launcher renames
the hidden `.pending-...` folder only after both writers close nonempty
takes. An interrupted pair stays hidden for inspection. Check both summaries
for gaps and queue drops. If a viewer fails, restart both.

E cycles 290 → 145 → 580 → 290 µs between takes in both windows.
F flips one window. Q finishes any active pair and closes both windows.
See the [EliteBook rehearsal](../../docs/cs20-elitebook.md#two-camera-rehearsal)
for packaging and testing.
