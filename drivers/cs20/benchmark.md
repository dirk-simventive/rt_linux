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
comparison. Integration 400, completed depth+IR runs, and RAW capture are
still open. The root cause of the apparent frame tearing is unresolved.
