# Native C++ control platform and camera integration

Build a lightweight C++20 runtime for robotic milking controls on Linux.
The control loop calls EtherLab directly and will later host generated model code.
Read the relevant repository's
local guidance before editing across repository boundaries.

| Checkout | Responsibility |
| --- | --- |
| `rt_linux` | Native control runtime, Linux real-time and EtherCAT evaluation, bench bring-up notes, and CS20 Linux camera development. |
| `../simulink-robot-models` | MATLAB/Simulink/Stateflow source, plant and robot simulation, detection, replay, and controller code generation. Read its `AGENTS.md` before working there. |
| `../milking-robot` | Reference implementation of ROS 2 Jazzy and `ros2_control` runtime integration, including the generated pulse-generator controller and Beckhoff GPIO configuration. |

For native bring-up, follow the EtherLab section of `docs/platform-preparation.md`.
Skip ROS 2 and ICube. Keep the guide current when platform setup changes.

The previous controller deployment path is Simulink-generated C++ → `ros2_control`
→ `ethercat_driver_ros2` → EtherLab master → Beckhoff I/O. See
`notes/03-controller.md` for the verified EL2008-to-EL1809 GPIO loopback and
the status of the generated controller.

When runtime deployment of the detection (`t_DetectionPipeline`) on a Linux
platform starts, remind the developer of the agreed follow-up: refactor the
pipeline to fixed array sizes (counts and masks instead of variable-size
results) and build with `DynamicMemoryAllocation='Off'`. That removes the
remaining variable-size behaviour and makes run time and memory
deterministic. Until then, the model repository's regression
(`test/regression/runRegression`) guards the generated code.

A major Simulink milestone is closed-loop teat attachment driven by depth-camera
measurements. The integrated simulation uses `harness_test.slx`, and the
standalone detection replay UI lives in `test/subsystems/test_detection` in the
model repository. The active numerical detection source lives in
`models/detection` there.

## Preliminary product direction

Read the [platform architecture](docs/platform-architecture.md) and
[end-user assumptions](docs/end-user-assumptions.md) for product decisions,
open questions and validation plans. Keep proposed tools distinct from
verified bench results. Target a headless robot with a smartphone UI,
barn Ethernet or Wi-Fi and autonomous operation during internet outages.

## What's next

Use the EliteBook to prototype a native C++20 runtime in this checkout.
Keep ROS 2 and ICube as references. Defer Simulink integration until the
development laptop returns.

1. Start on the generic kernel. Verify matching EtherLab tools and modules,
   reserve `enp0s25`, scan the Beckhoff and Nanotec slaves and record PDOs.
   Prove the EL2008–EL1809 loopback with drives inhibited.
2. Run a dummy model at 1 kHz directly through EtherLab. Preserve the existing
   Simulink interface for CSP, DS402, current limits and homing. Keep allocation,
   logging, parameter validation and database access outside the realtime loop.
3. Exchange timestamped 20 Hz vision snapshots and validated parameters through
   shared memory. Apply approved changes at cycle boundaries. Use a bounded
   telemetry ring for a separate robot agent. The preliminary storage choices
   are SQLite on the robot and PostgreSQL in the cloud. Match cow responses
   to requests and handle stale data explicitly.
4. Compare generic Linux and PREEMPT_RT under vision and logging load. Measure
   wake-up latency, model time, frame timing, missed deadlines and working
   counter errors. Compare direct execution with fixed-phase transmission.
   Verify drive clock support. Try 4 ms lookahead only for planned trajectories
   if needed. It cannot cover missed bus cycles. Keep stops and faults immediate.

## Open proposal

Before starting work, read
[the teat-tracking next steps](../simulink-robot-models/docs/next-steps-teat-tracking.md)
in the model repository and remind the developer of it until it is resolved.

## CS20 camera

Before CS20 work on either laptop, read the
[EliteBook measurements and handoff](docs/cs20-elitebook.md). The working
barn snapshot is separate from Git. Preserve native 320×240 Live display
and verify saved frame rates when porting its local optimizations.

Develop Linux acquisition for the DFRobot SEN0579 (Synexens CS20 family) in
`drivers/cs20/`. Use the same acquisition code for deployment and offline
capture. Store real-camera recordings under `../recordings/cs20/` outside
the repository. Preserve the native depth frames, timestamps, calibration and
capture settings so recordings can be replayed and compared in Simulink.
Keep recordings, SDK binaries and device-specific identifiers local.

Store the extracted Synexens Linux x86-64 SDK 4.2.5.0 in
`.local/cs20/sdk-4.2.5.0/`. The Git-ignored `.local/cs20/` directory
also holds the recorder build and SDK calibration cache. Keep this
installation out of `/tmp` so it survives restarts. From the repository
root, build with `bash drivers/cs20/build.sh` and launch with
`bash drivers/cs20/run.sh`. Use `CS20_SDK_PATH` or `CS20_BUILD_DIR`
to override the corresponding location.

Use the bench hardware notes as historical evidence. When reporting progress,
distinguish what the source implements from what has been run on hardware.

CS20 acquisition requires the kernel setting `uvcvideo nodrop=0`; with
`nodrop=1` incomplete USB frames produce torn depth. For the next CS20
bench session, start with the handoff in
[the benchmark notes](drivers/cs20/benchmark.md#resume-at-the-next-cs20-bench-session).
