# Native 1 kHz EtherLab input benchmark

Use the [EliteBook setup](../../docs/platform-preparation.md) with the nine
bench slaves connected in the documented order, drives inhibited and no other
master application. The executable checks identities and PREOP before
activating. It configures the EK1100 as reference and registers an EL1809
input. Only the coupler and digital input are requested in OP. There are no
output PDOs, drive commands, SYNC0 settings or cyclic DC corrections.

From the repository root, build and run with a fresh output directory.
This uses a temporary systemd service as the current user, with permission
to lock memory and request FIFO scheduling. No persistent scheduler changes
or CPU isolation are required.

```bash
bash benchmarks/ethercat/build.sh
dir="$PWD/.local/etherlab/timing"
out="$dir/$(date +%Y%m%d-%H%M%S)"
pkexec /usr/bin/systemd-run --quiet --wait --pipe --uid="$(id -un)" \
  -p LimitRTPRIO=80 -p LimitMEMLOCK=128M -p RuntimeMaxSec=160 \
  /bin/bash "$PWD/benchmarks/ethercat/run.sh" "$out" "$dir/cycle"
python3 benchmarks/ethercat/summarize.py "$out"/*.csv
ethercat slaves
```

Each run uses FIFO 80, locked memory, absolute monotonic deadlines and
100 µs of synthetic thread CPU work. Direct runs the work before sending,
prepared after sending. Loaded repeats prepared with a normal-priority
process consuming roughly 16 ms of CPU every 50 ms. This approximates
periodic computation only. Camera USB traffic, SDK and detection are absent.

After 500 consecutive complete input exchanges, collect 30,000 samples in
memory and write CSV after releasing the master. Each WKC refers to the
preceding transmission. A cycle finishing after its next release skips
elapsed slots instead of sending catch-up frames. Times are host timestamps.
Send phase measures scheduled release to EtherLab send return. Work measures
wake to finish, including preemption. Neither measures arrival at the drive.

## EliteBook baseline, 2026-12-19

Kernel 7.0.0-44-generic, EtherLab 1.6.8, no explicit affinity or isolation.
Each row covers 30,000 measured cycles. Times in µs from scheduled release.

| Run | Max wake | Mean send | p99.9 send | Max send | Max finish | Skipped | Bad WKC |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Direct | 183.56 | 151.42 | 227.72 | 305.32 | 305.40 | 0 | 0 |
| Prepared | 127.86 | 45.41 | 115.06 | 144.85 | 246.38 | 0 | 0 |
| Prepared with synthetic load | 128.93 | 40.56 | 138.66 | 212.03 | 323.24 | 0 | 0 |

All nine slaves returned to PREOP. These short runs establish a host timing
baseline only. Repeat under actual camera and logging load. Verify drive DC
configuration and the latch deadline separately before assessing CSP timing.

## CS20 workload, 2026-12-19

Same prepared loop and 100 µs synthetic work. The separate camera process
used the EliteBook barn snapshot, depth only at 320×240, integration 580,
SDK filtering on, calibration bypass and uvcvideo nodrop=0. Acquisition
only drained the camera queue without detection or preview. Live used the
native preview and one OpenCV thread. A local test helper triggered Space
in Live at approximately 4.7 s intervals during the recording stage.
The synthetic-load script above does not launch these camera workloads.

| Camera workload | Cycles | Max wake µs | p99.9 send µs | Max send µs | Max finish µs | Skipped | Bad WKC |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Acquisition | 30,000 | 114.68 | 63.19 | 260.43 | 378.06 | 0 | 0 |
| Live | 30,000 | 502.29 | 159.72 | 537.79 | 640.58 | 0 | 0 |
| Live recording | 30,000 | 132.05 | 128.97 | 311.64 | 493.21 | 0 | 0 |
| Live, desktop activity requested | 60,000 | 172.15 | 184.49 | 434.77 | 613.56 | 0 | 0 |

Desktop input was not instrumented. The PREOP guard rejected one immediate
restart before measurement. The last two stages used a fresh Live process
and a pause between runs. Across the four rows 27 send returns were at least
250 µs after release. The longest interval between send returns was 1.483 ms.
The EEPROM shift is not a measured latch deadline.

Acquisition delivered 644 frames during its 30 s window (21.47 fps).
Seven four-second Live takes spanning the recording stage saved 536 frames
(19.14 fps), zero queue drops and 44 within-take gaps over 100 ms. The longest
gap was 220 ms. Live averaged 16.70 processed fps over the second session
including transitions and desktop activity. No frame had all four teats
measured. Use representative scenes and matched runs with EtherCAT off to
assess the cause of the gaps. The nine slaves finished in PREOP.
