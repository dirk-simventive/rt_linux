# CS20 barn laptop handoff — 2026-12-16

The HP EliteBook 840 G2 can record native depth with Live detection enabled
at about 22 fps on mains and battery. Use Live for the next field rehearsal.
Prioritise playback, power management and reproducibility before further tuning.
Keep the generic kernel. PREEMPT_RT, ROS 2 and EtherCAT remain deferred.

## Working installation on the EliteBook

The checkout at `~/github/rt_linux` started at `1f6f82e`. The **working
software is a separate transfer snapshot** at `~/github/barn`. Its recorder,
preview and Live sources differ from that checkout. Preserve the working
snapshot before replacing anything. A Git pull alone cannot reproduce it.

```bash
cd ~/github/barn
bash drivers/cs20/run.sh --live   # Space saves four seconds, Q quits
# Or, after closing Live, use the plain recorder
bash drivers/cs20/run.sh
```

Takes go to `~/github/recordings/cs20/`. Keep the SDK, binaries, calibration
cache, device identifiers and takes local. The local `battery-live.sh`
launcher also logs battery and CPU samples under `.local/cs20/` in the snapshot.

- Core i5-5200U, two physical cores, four threads, 8 GB RAM, SATA SSD.
  Ubuntu 24.04.5, kernel `7.0.0-44-generic`, OpenCV 4.6.0, SDK 4.2.5.0.
- Bench CS20 over USB 2.0 at 480 Mb/s via V4L2. Depth only, 320×240,
  integration 580, SDK filter master on. Keep `uvcvideo nodrop=0`.
- Bench unit uses the calibration-download bypass and SDK default intrinsics.
  Factory calibration remains pending. For a camera with valid calibration,
  set `CS20_SKIP_CALIBRATION_DOWNLOAD=0`. See [camera setup](platform-preparation.md#4-cs20-depth-camera).

## What improved performance

| EliteBook test | Before | After |
| --- | ---: | ---: |
| Recorder, normal preview, default → one OpenCV thread | 14.41 fps | 19.21 fps |
| Recorder, reduced preview, default → one OpenCV thread | 19.84 fps | 21.87 fps |
| Live, 200 processed frames, default → one OpenCV thread | 13.33 fps | 19.92 fps |
| Offline rendering, 500 frames, 3× vs native display | 10.09 ms | 3.47 ms |

The recorder uses `-O2`, `cv::setNumThreads(1)` and a 100 ms OpenCV event
wait during preview (15 ms during playback). Optimization alone left the
preview at 12–18 fps. The recorder drains the full frame queue between draws.
The original headless callback benchmark measured 22.23 fps over 300 frames.

Live now displays **320×240 at 1:1**, with a separate footer below the image.
The maintained viewer uses the native resolution for detection and storage. Live writes all queued frames in the
take interval before masking, rotating or detecting on the latest frame.
Use saved host timestamps and queue counts to assess capture. The SDK
timestamps were zero on this unit.

The transferred Live binary lacks the generated build inputs on this laptop.
Its launcher uses local shared libraries (`live-threads.so` and
`native/native.so` under `.local/cs20/`) to limit OpenCV threads and adapt
drawing. These depend on this binary and OpenCV ABI. The local switches
`CS20_LIVE_SINGLE=0` and `CS20_NATIVE_VIEW=0` disable them individually.
Leave `CS20_CACHE_VIEW` off. Caching helped offline, but the Live comparison
had different detection workloads and showed no reliable gain.

## Saved data on hardware

| Test | Saved frames | FPS | Gaps over 100 ms | Queue drops |
| --- | ---: | ---: | ---: | ---: |
| Recorder, about 60 s including motion | 1,318 | 22.00 | 16 | 0 |
| Live on mains, six 4 s takes | 524 / 540 nominal | 21.83 | 8 | 0 |
| Live on battery, four 4 s takes | 352 / 360 nominal | 22.00 | 4 | 0 |

Live rates use total saved frames divided by requested duration. The recorder
rate uses first and last host timestamps. These are separate short runs.
Zero queue drops can coexist with acquisition gaps. The offline row-shear
check flagged 0 of 1,318 frames at the 0.45 threshold (maximum 0.158).
Visual review is still due. Battery monitoring covered only 75 seconds,
with peak CPU package temperature 56 °C and no observed CPU0 core throttling.
Battery endurance remains unknown.

## Maintained source and remaining checks

The recorder matches the source on `origin/barn-cs20-source`. The maintained
Live viewer implements threading, native projection and footer layout in C++
without the snapshot adapters. Use [the tracker link instructions](../drivers/cs20/README.md#live-cs20-tracking)
with generated inputs on the development laptop.

On the development laptop, replay of all 344 frames of the 20261210-204739-0
take gave identical detection CSV output before and after the port. A single
offline pass with one OpenCV thread measured 2.31 ms per frame for the old
3× Result::display and 0.30 ms for the native version. This excludes the
depth percentile, take bar, window system and acquisition.

On 2026-12-17 the development laptop ran Live with the preview enabled
for 225 processed frames at 22.34 fps. It discarded 21 startup frames,
skipped zero thereafter and reported two gaps over 65 ms. Mean detection
time was 5.11 ms. The calibration bypass was loaded and `nodrop=0`.
This finite run did not save a take or validate motion.

Keep the HP snapshot intact. Test the rebuilt programs separately on the HP
and compare saved frame rates, gaps and drops on mains and battery against
the table above. Verify orientation, timestamps, calibration metadata and
native depth on a full transferred take before retiring the snapshot.

## Resume on the barn laptop

1. Reboot and verify `nodrop=0`, Codex sandbox operation and both launchers
   from the terminal. Add desktop shortcuts for Recorder, Live and recordings.
2. Prevent automatic suspend during capture (battery idle timeout was 15 min).
   The touchpad once failed after resume. Reloading `psmouse` restored it.
3. Run a longer battery rehearsal with Wi-Fi off, moving targets and frequent
   takes. Inspect gaps, queue drops and playback, then verify a full take on
   the development laptop before the first barn visit.

## Two-camera rehearsal

On 2026-12-22 the development laptop ran the extracted barn package with
both real cameras at 290 µs. Software-generated Right Arrow events directed
to the OpenCV windows started two six-second measurements. Each pair had
a shared monotonic start, correct camera labels, increasing timestamps,
complete 320×240 depth files, zero queue drops and no saved gaps over 100 ms.

| Trigger window | Single frames | Dual frames | First frame offset between cameras |
| --- | ---: | ---: | ---: |
| Single | 147 | 135 | 17.7 ms |
| Dual | 146 | 135 | 8.2 ms |

The windows share a host time interval. The sensors run independently.
Physical keyboard operation and saved throughput with this build on the
EliteBook still need a field check. Keep the existing barn snapshot in place.
The transfer
package reuses its SDK and stores calibration caches in its own directory.

On the development laptop with generated tracker inputs, run:

```bash
bash drivers/cs20/tracker/link.sh
bash drivers/cs20/package_pair.sh
```

Copy `.local/cs20/barn-pair.tar.gz` to the EliteBook's `~/github/`.
Close the existing viewers, plug the two cameras into separate laptop USB
ports and run on the EliteBook desktop:

```bash
cd ~/github
tar -xzf barn-pair.tar.gz
bash barn-pair/start-both --install
./barn-pair/start-both --check
```

After this one-time setup, open **CS20 Dual Live** from Applications or the
desktop. If Ubuntu asks, right-click the desktop icon and select **Allow
Launching**. The executable `~/github/barn-pair/start-both` also works
directly. Keep the extracted folder in place. No network, Codex or MATLAB
session is needed. The launcher uses the existing barn SDK, Python 3 and
system OpenCV libraries. Close both viewers with Q before unplugging.

Use the known single unit and the original dual unit with faulty EEPROM.
Only the dual process loads the fallback hook. Wait for both previews.
Tap Right Arrow or Space once and verify both recording bars. Repeat at each exposure
using E between takes. Press Q once to close both viewers. For each take in
`~/github/recordings/cs20`, check `cs20_frequency` and `sdk_integration_time`
in `camera.txt`, then compare `saved_fps`, `queue_drops` and
`gaps_over_100ms` in `summary.txt` against single-camera runs.
Each completed `*-pair` folder contains `single/` and `dual/`. The two cameras share a host start time and have
independent frame clocks. If either stream stalls, check USB topology with
`lsusb -t` and try different ports before repeating.
