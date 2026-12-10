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

## Resume at the next CS20 bench session

**Pending task: run the full 18-run stationary matrix.** The original
matrix stopped during its first depth+IR run. The later spot checks used
different settings and do not complete that matrix.

- The latest static take saved 46 frames over about two seconds with no
  queue drops or skipped frames. The worst frame differed by more than
  50 mm over about 63% of reference-valid pixels, with affected pixels
  spread across most rows. Errors came in bursts, including a late burst.
  The take is too short to establish warm-up degradation.
- In that take, the single-pixel minimum ranged from 32 to 544 mm while
  the new viewer's first percentile ranged from 549 to 561 mm. The
  readout change does not alter saved depth or affect camera acquisition.
- A temporary probe obtained eight frames through the SDK's
  `GetLastFrameDataSafety` API. A subsequent operator test still showed
  tearing. The probe did not establish buffer immutability or a measured
  improvement. Keep it outside the baseline matrix.
- The usual recorder launch uses depth-only callbacks, integration 580,
  and SDK software filtering with the existing chain. Frame skipping is
  off by default. The matrix runs the independent benchmark.

Close the recorder, fix the camera and target, and record the USB setup,
ambient conditions, and time since power-on. Check the SDK log and cache
for the 320 × 240 reference download. Record whether it succeeded for
this setup and keep the SDK version, resolution, scene, and software
filter fixed for the full matrix. Use the best-tested filter-on state
as the controlled baseline:

```bash
bash drivers/cs20/build_benchmark.sh
CS20_BENCHMARK_SDK_FILTER=on bash drivers/cs20/run_matrix.sh \
  "../recordings/cs20/bench-stationary-$(date +%Y%m%d-%H%M%S)"
```

This runs callback, immediate-copy polling, and manufacturer-style polling
for depth and depth+IR at 180, 400, and 580 integration units, with 300
saved frames per run. Compare flagged frames, depth and invalid-pixel
deviations, host delivery intervals, and row-band patterns. Preserve
partial outputs if a run fails and rerun that condition in a new directory.
Test warm-up separately with an uninterrupted fixed-scene capture and
compare early and late windows under the same settings. If the SDK
reference download still fails, record that before interpreting any
change in tearing.
