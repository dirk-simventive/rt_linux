# CS20 stationary acquisition benchmark

This benchmark is separate from the live recorder and detection code. It saves
unaltered SDK output under a new directory and never edits an existing take.
Keep the camera and a textured, stationary scene fixed for each 300-frame run.
Close the normal recorder first because the SDK camera handle is exclusive.

Build from the repository root:

```bash
bash drivers/cs20/build_benchmark.sh
```

The full comparison matrix is 18 independent 300-frame captures:

```bash
bash drivers/cs20/run_matrix.sh ../recordings/cs20/bench-stationary-$(date +%Y%m%d-%H%M%S)
```

It covers callback, immediate-copy polling, and the manufacturer's polling plus
depth-colorization path, with depth and depth+IR streams at 180, 400, and 580
integration units. The SDK timestamp is zero on this camera, so callback runs
count observer deliveries and poll runs skip identical copied depth planes by
content fingerprint. The poll count is therefore 300 distinct depth images.

To run one configuration manually, use:

```bash
bash drivers/cs20/run_benchmark.sh callback depth 580 ../recordings/cs20/bench-callback-depth-580
bash drivers/cs20/run_benchmark.sh callback depthir 580 ../recordings/cs20/bench-callback-depthir-580
bash drivers/cs20/run_benchmark.sh poll depth 580 ../recordings/cs20/bench-poll-depth-580
bash drivers/cs20/run_benchmark.sh poll depthir 580 ../recordings/cs20/bench-poll-depthir-580
bash drivers/cs20/run_benchmark.sh demo-poll depth 580 ../recordings/cs20/bench-demo-poll-depth-580
bash drivers/cs20/run_benchmark.sh demo-poll depthir 580 ../recordings/cs20/bench-demo-poll-depthir-580
```

`demo-poll` follows the manufacturer's demo's `GetLastFrameData` loop and calls
its `GetDepthColor` operation on the SDK-owned depth pointer before making the
benchmark's copy. It compares the buffer access path and SDK colorization cost.
It does not reproduce the manufacturer's OpenCV window rendering. `poll` copies
immediately after the SDK call. `callback` registers `ISYFrameObserver` and
copies the descriptor-derived plane bytes before the callback returns.

Repeat the matrix at 180, 400, and 580 integration units only if each value
lies in the range printed by the SDK. The connected unit currently reports a
range of 0–580. These values cover a short, mid-range, and maximum exposure.
Record the camera and scene setup in a notebook alongside the run. Only SDK
4.2.5.0 is installed locally, so the version matrix needs another SDK package
before it can be run.

Each run includes `layout.csv`, with descriptor types, dimensions, byte offsets,
buffer lengths, and unaccounted trailing bytes. SDK 4.2.5.0's public frame
descriptor has no stride field; packed row-major planes are inferred as
`width * height * bytesPerPixel`, as in the manufacturer demo. `raw` stream runs
write `raw.u16le` and log every reported RAW descriptor separately. These files
help determine whether RAW planes arrive as multiple subframes, but they are not
depth images and must not be passed to the depth analyzer.

Analyze a depth or depth+IR run:

```bash
python3 drivers/cs20/analyze_benchmark.py ../recordings/cs20/bench-callback-depthir-580
```

The analyzer builds a per-pixel temporal median from valid values (`0` no
return, `1` saturated), reports per-frame depth deviations over 50 mm and newly
invalid pixels separately, and saves `frame_metrics.csv`, `analysis.txt`, and
`analysis.png`. The default frame corruption label is an explicitly adjustable
operational threshold: either metric exceeds 5% of pixels valid in the reference.
The raw metrics remain available, so another threshold can be used without
recapturing. Compare plot peaks near ±1585 and ±3170 mm. The median is only a
reference for a stationary scene, not external ground truth.

## Stationary bench results

Each completed run captured 300 packed 320 × 240 depth frames on SDK 4.2.5.0.
The table uses the default 50 mm depth tolerance and 5% frame threshold.

| Acquisition | Integration 180 | Integration 580 |
| --- | ---: | ---: |
| Callback | 6/300 | 14/300 |
| Immediate-copy poll | 2/300 | 4/300 |
| Manufacturer-style poll + colorization | 9/300 | 7/300 |

All three paths recorded large deviations with the camera and scene stationary.
The worst frame in each completed run had 53–87% of reference-valid pixels
more than 50 mm from the temporal median. Across the completed runs, only
5.5–20.1% of those depth-error samples fell within ±75 mm of one of
±1585 or ±3170 mm. The histogram peaks support a range-wrap hypothesis for
some pixels. The offsets alone leave most deviations unexplained.

The production callback now copies the borrowed SDK depth buffer before
taking the recorder's queue lock. The recorder and benchmark compile with
this change. The stationary captures characterize the benchmark paths and
do not establish whether the production change improves recordings.

The interrupted callback depth+IR capture at integration 180 contains 33
complete depth planes and 33 IR planes, with empty timing and descriptor
logs. None of its depth frames exceeded the threshold against its own
median. The shorter sample and missing metadata prevent a like-for-like
comparison. Integration 400 was outside the scope of this first pass. The follow-up
measurements below include complete depth+IR and RAW runs.

## Follow-up capture and mitigation

The follow-up bench scene had substantially more depth variation than the
earlier stationary runs. Each row is a separate 300-frame callback run at
320 × 240, with deviations measured against that take's own temporal median.
There were no application callback queue overflows.

| Stream | Integration | SDK software filter | Flagged | Mean pixels with depth error >50 mm |
| --- | ---: | --- | ---: | ---: |
| Depth + IR | 180 | Not logged | 300/300 | 37.09% |
| Depth | 180 | Not logged | 300/300 | 29.34% |
| Depth | 180 | Off, confirmed | 300/300 | 22.36% |
| Depth | 580 | Off, confirmed | 194/300 | 8.25% |
| Depth | 580 | Off, repeat | 295/300 | 12.06% |
| Depth | 580 | On, confirmed | 78/300 | 5.36% |

Depth + IR returned 150 byte-identical adjacent IR pairs out of 299, with
different depth planes for all of those pairs. That does not establish a
one-to-one mapping between new native acquisitions and SDK callback
deliveries.

The separate 300-frame RAW callback run returned one 640 × 1920
`uint16` descriptor per callback with no trailing bytes. The SDK's
320 × 240 resolution request is separate from the packed RAW dimensions
reported in `layout.csv`. RAW had the same short and long delivery
intervals as processed depth (median 44.4 and 166.5 ms). The gaps therefore
also occur on the RAW path. The observation does not identify their
cause or validate the contents of the RAW payload.

Set `CS20_BENCHMARK_SDK_FILTER=on` or `off` to request and verify the master
switch for a benchmark run. The benchmark restores the previous switch
state on normal shutdown. The analyzer now reports host delivery timing
and adjacent identical IR/depth planes when those inputs are available.

Use `--median-window 5` to evaluate a trailing five-frame median on a fixed
scene. It requires a majority of valid samples per pixel and reports the
comparison without writing a filtered recording. On the best filtered run,
the median reduced flagged frames from 74 to 67 of the same 296 frames.
The median window covered about 178 ms at the median. On the depth+IR run
it left all 296 comparable frames flagged. This is insufficient evidence
for adding temporal filtering to moving-camera detection.

A local outlier cutoff also separated the earlier stationary captures but
would have rejected every frame in several recent recorded takes. There is
no validated universal cutoff for the live scene.

The Linux SDK repeatedly logged `PBDownload MD5 failed` followed by the
download thread exiting. The writable SDK `parameters` directory was empty.
Synexens documents a separate internal reference download for each
resolution. A direct USB connection and a successful reference download
are the next controlled comparison, before changing the detection pipeline.
The link to the observed errors is unverified.
[Synexens Viewer manual](https://support.tofsensors.com/GUI/credimensionviewer_user_guide_v4.2.4-EN.pdf#page=8)

## Root cause of the tearing: incomplete USB frames

Measured on 2026-12-10 with SDK 4.2.5.0, Linux 7.0, a static scene,
integration 580, and SDK software filtering on.

**Transport.** The SDK first tries direct libusb access to the camera.
Without write access to the USB device node, that attempt fails with
`EACCES` (`uvc_find_device error:-4` in the SDK log). The SDK then reads
`/dev/videoN` through the kernel `uvcvideo` driver. The camera streams
over a USB 2.0 bulk endpoint. Each V4L2 buffer holds one 640 × 480 uint16
phase sub-image (614400 bytes). The kernel delivered 45.1 buffers/s
(median interval 22.2 ms), and the SDK delivered 22.54 depth frames/s
(44.4 ms). A RAW callback holds four sub-images (640 × 1920). Successive
RAW callbacks replace one pair of sub-images and carry the other pair over,
so each sub-image contributes to two consecutive depth frames.

**Failure.** Occasionally the host receives a frame with part of its data
missing. `uvcvideo` then returns the buffer with `V4L2_BUF_FLAG_ERROR` and a
short `bytesused`; the observed shortfall was 288–4192 bytes. With the
kernel default `nodrop=1`, the buffer reaches the application. The SDK
ignores the flag and reconstructs depth from it.

**Evidence.**

- In the depth-only runs, 15 of 16 corruption events were pairs of
  consecutive frames with the same damage mask (intersection over union
  about 0.95).
- In RAW captures, each event was one sub-image that was correct down to a
  row and different from there to the end of the image.
- In a 700-callback RAW capture traced with `strace`, five torn sub-images
  matched the five error-flagged V4L2 buffers at a constant time offset
  (1.68 ± 0.04 s). The two other torn sub-images occurred during the
  calibration download window, where the trace did not decode every
  buffer.
- Shifting each torn sub-image by the reported number of missing bytes
  reduced its mean deviation from the temporal median from 8.6–15.6 counts
  to 0.6–0.7 counts, the noise level. The data after the loss point is
  therefore intact but displaced. The displacement corrupts the phase and
  produces row bands of depth errors near ±1585 and ±3170 mm.

**Fix.** With `uvcvideo nodrop=0`, the kernel requeues flagged buffers.
The SDK then skips the affected depth output and leaves a gap of about
133 ms. It keeps the phase order.

| Condition | Flagged depth frames per 900 | Mean pixels >50 mm | Torn RAW sub-images |
| --- | ---: | ---: | ---: |
| `nodrop=1`, four runs | 9, 12, 4, 4 | 0.31–0.75% | 7 of 700 callbacks |
| `nodrop=0`, two runs | 0, 0 | 0.06% | 0 of 700 callbacks |

With `nodrop=0`, about 20 pixels per frame still differ by about ±1585 mm.
They are the same roughly 200 pixels on depth edges with a median step of
1.4 m. These are mixed pixels, not tearing. The kernel still discarded
about one incomplete frame per 25 s. Moving scenes have not yet been
tested with `nodrop=0`.

## EEPROM calibration and slow start

At startup the SDK looks for a calibration cache in
`<working directory>/parameters/320_240_<serial>`. It accepts the cache
only if the file's MD5 matches an MD5 stored in the camera EEPROM (I²C
device 0x50, addresses 0x400–0x40f). Without a valid cache, a thread reads
the 771-byte calibration protobuf (EEPROM 0x418–0x71a) one register at a
time.

On the bench unit, that block contains bytes with the value 0xFF at fixed
addresses in two dependent tables. Two runs read the same bytes, and every
register read reported success. The MD5 check therefore fails on every
launch (`PBDownload MD5 failed`). The SDK then uses a default calibration
of a reference unit that is built into the library.

While the download runs, for about 21 s after streaming starts, the SDK
delivers depth at a fixed 6 frames/s (166 ms). After that it delivers
22.5 frames/s. This accounts for the 166 ms intervals in the earlier
results. With an accepted cache, delivery was 22.5 frames/s from the first
frame.

A diagnostic substituted the unit's own calibration through an
`LD_PRELOAD` shim. The erased bytes were replaced by estimates, and the
EEPROM MD5 read was overridden in the process; nothing was written to the
camera. In four interleaved runs, the substitution did not change the
tearing.

### Skipping the download

`skip_calibration_download.cpp` is an `LD_PRELOAD` hook that answers the
register reads and writes made from `SYDeviceCS20::PBDownloadThread` in
the process: reads return 0xFF, writes are dropped. The MD5 check fails
at once, and the SDK uses the same default calibration as without the
hook. Nothing is written to the camera; the thread's register switch
(0x10:0x340 to 0x0800 and back) is also skipped. Each hooked run answered
774 accesses (1 read and 2 writes of 0x10:0x340, and 771 EEPROM reads).

In six interleaved runs of 1250 depth frames on 2026-12-10, with
`nodrop=0`, stationary scene, SDK filter on:

| Arm | First interval | Full rate from | Corrupted frames | Kernel-dropped frames |
| --- | --- | --- | --- | --- |
| No hook, 3 runs | 166–168 ms | 20.0–20.7 s | 0, 0, 0 | 32 in 152 s (12.6/min) |
| Hook, 3 runs | 44 ms | first frame | 0, 0, 0 | 50 in 170 s (17.7/min) |

The difference in dropped frames is not significant (Poisson rate test,
p ≈ 0.15). Runs within each arm ranged from 6 to 24 per minute. The hook
does not access the camera while streaming. With `nodrop=0` the SDK skips
a dropped frame, which shows as a 66–200 ms delivery gap rather than
corrupted depth. A further 900-frame raw capture with the hook showed no
torn sub-images.

The default calibration is still not this unit's own. Using the correct
intrinsics requires the factory calibration file from the manufacturer or
an accepted local cache.

## Dual-frequency acquisition timing on two hosts, 2026-12-21

The same original dual-frequency unit had occasional long gaps on the
development laptop and frequent ones on the EliteBook. The single-frequency
unit held 24.4 Hz with no interval over 100 ms on either host. Each host
had 120 s of measured callbacks per camera.

The local handoff diagnostic at checkout `86c6274` used SDK 4.2.5.0,
integration 290, `uvcvideo nodrop=0`, the dual calibration bypass and a
warm single cache. The development laptop (Core Ultra 9 275HX, Linux
7.0.0-44-generic) had the dual unit directly on USB 3-3 and the single
through a hub on 3-1.2, both at 480 Mb/s on the same xHCI bus.
These are headless SDK callback measurements with ioctl tracing.
No preview, detection or recording ran.

Each row covers 20 s of dual callbacks. In paired runs both processes used
the indicated mode. The single ran for 30 s and its measured window covered
the entire dual window on the development laptop, starting 3.3–4.0 s earlier
and ending 6.0–6.7 s later. Gaps are callback intervals over 100 ms.

| Dual run | EliteBook Hz | Dev Hz | EliteBook p95 ms | Dev p95 ms | Dev max ms | EliteBook gaps | Dev gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Alone before | 19.3 | 22.4 | 110.1 | 45.4 | 133.2 | 30 | 1 |
| Paired depth, filter on | 16.3 | 22.4 | 131.7 | 45.4 | 132.7 | 56 | 1 |
| Paired RAW | 18.1 | 22.4 | 127.0 | 45.5 | 131.7 | 41 | 1 |
| Paired depth, filter off | 17.1 | 22.5 | 123.1 | 45.5 | 46.3 | 50 | 0 |
| Paired depth, filter on again | 17.7 | 22.4 | 118.4 | 45.3 | 112.0 | 46 | 1 |
| Alone after | 18.7 | 22.2 | 118.9 | 45.4 | 133.1 | 32 | 3 |

On the development laptop the single initially ran at 9.16 Hz with a
cold cache and reached 24.4 Hz by the final 15 s of a separate 35 s warmup.
In the matrix the first kernel timestamp followed STREAMON by about 1.5 s
(dual) or 1.6 s (single). The diagnostic excluded startup and a three-second
warmup. Depth queue drop counters were already nonzero at the first sample
and never increased afterwards. RAW only logged timestamps. The SDK reported
the requested filter states and the expected dual calibration fallback.

All 7 development and 255 EliteBook long dual intervals contained a
successful dequeue following a gap over 33 ms. The kernel timestamp
median was 22.2 ms on both hosts. Development kernel rates were 44.9–45.1
buffers/s versus 41.2–43.2 on the EliteBook. On the development laptop
six kernel intervals stretched to 44.4 ms and one to 66.6 ms. All decoded
dual buffers returned full size without an error flag.

### Does the tearing fix cost frames?

Yes, when buffers go missing. With no loss the dual stream produces one
callback per two 22.19 ms phase buffers, or 22.54 Hz. That baseline is
already below the single unit's 24.4 Hz. In the development matrix, the
seven long gaps accounted for about 14 missing callbacks. A typical 133 ms
interval replaces three normal intervals. In other cases a roughly 111 ms
interval and a nearby 66 ms interval together cost two callbacks.
This is consistent with the overlapping RAW pairs described above.

A second development run used a local ioctl wrapper to log successful
V4L2 sequence numbers, byte counts and timestamps without strace. Dual
depth ran for 90 s at 22.38 Hz with the filter on. The single ran for
50 s inside that window. Eight individual dual sequence numbers were
missing. Each skip coincided with roughly double the normal kernel buffer
interval. All seven callback gaps over 100 ms contained a skip. The other
skip fell in a 66 ms interval. All eight skips occurred outside the
single's measured window, four during its startup before its first buffer.
The single had no sequence gaps. All delivered buffers were full size.

Across the dual run, 2,013 callback intervals spanned 89.945 s, enough
for 2,027 intervals at the measured phase cadence. Summing the excess
duration of intervals over 55 ms gives the same 14 lost callback periods.
The stream kept its normal cadence between losses.

As a cross-check, applying two lost callbacks per long gap to the EliteBook
summary predicts about 18.3 Hz (22.54 − 2 × 255 / 120), close to the observed
17.9 Hz mean. This estimate cannot account exactly for clustered losses
or longer stalls. Only summary data were available from that host.

The evidence links the lower throughput to missing phase buffers upstream
of depth processing. Earlier captures with error delivery enabled directly
linked short buffers to tearing. With `nodrop=0` those rejected bytes and
flags are invisible to the SDK, so sequence gaps alone cannot prove every
omission was a short transfer. Keep the fix enabled. The large difference
between hosts and the gaps with the dual alone argue against a fixed camera
rate limit or a requirement for two simultaneous streams. USB saturation,
cabling, controller scheduling and device-side loss remain unresolved.
For the next EliteBook test, correlate sequence gaps with kernel UVC error
and short-frame diagnostics, holding camera, cable and port fixed before
varying the port or controller. Compare startup separately from steady use.

## Resume at the next CS20 bench session

1. Check that `cat /sys/module/uvcvideo/parameters/nodrop` prints `0` and
   that new recordings log `uvcvideo_nodrop=0`.
2. Validate `nodrop=0` with camera or target motion in the recorder.
3. Check that `camera.txt` logs `calibration_download_hook=loaded`; the
   slow start is skipped by default (see
   [Skipping the download](#skipping-the-download)).
4. Request the factory calibration for the unit and quote the EEPROM MD5,
   which is kept locally. Until it is available, the recorded intrinsics
   are the SDK default, not this unit's.

The 18-run stationary matrix described above was designed to localize
the tearing. It is no longer required for that purpose.
