# Preliminary product architecture

The first target is one headless milking robot on one farm. The farmer uses
a smartphone for setup, operation and notifications. The robot makes its
own operating decisions even when the phone, network or cloud is unavailable.

This is a design proposal. [End-user assumptions](end-user-assumptions.md)
records the installation requirements and remaining field questions.
[Platform preparation](platform-preparation.md) covers bench setup. Start
with its EtherLab section and skip ROS 2 and ICube for the native prototype.

## Components and interfaces

```text
Smartphone ── HTTPS / WebSocket ── Cloud API ── PostgreSQL ── Grafana
    │                                 │
    │ local API                   MQTT over TLS + HTTPS uploads
    │                                 │
    └─────────────────────────── Robot agent ── SQLite
                                      │
                            shared memory and bounded queues
                                      │
CS20 ── Vision snapshots ────── C++20 controller ── EtherLab ── I/O and drives
```

| Component | Responsibility | First implementation to evaluate |
| --- | --- | --- |
| Controller | Execute the model, enforce operating limits and own physical state | Native C++20 at 1 kHz, direct EtherLab |
| Vision | Publish timestamped detections independently of the control cycle | C++ at approximately 20 Hz |
| Robot agent | Serve the local API, validate requests, manage cow records, log and synchronize | Go and SQLite under systemd |
| Cloud | Authorize users, route requests, store history, detect lost connections and send push notifications | Go, Mosquitto and PostgreSQL on one VPS |
| App | Setup, status, settings, cow records, history and one-way alarms | Compare a progressive web app with Flutter on Android and iPhone |

Keep native services under systemd on the robot. Docker Compose is a
candidate for the cloud and development environments. Start with PostgreSQL
for both operational records and telemetry summaries. Grafana can query it
for engineering dashboards. Defer a separate time-series database until
measured load justifies one.

### Control boundary

Start with a dummy model on the generic kernel. Compare PREEMPT_RT under
vision and logging load before choosing a production kernel. Introduce
generated Simulink code after validating the native runtime.

Use versioned, fixed-size shared-memory messages with explicit field layouts
and synchronization. Publish the latest status and vision snapshots, match
cow replies to request IDs and reject stale inputs. Define freshness limits
per input. Keep allocation, parsing, database access and network waits out of
the control loop. A full telemetry ring must count dropped samples and let
control continue.

## Installation and access

The dedicated EtherCAT port stays isolated. The only farm uplinks are a
second Ethernet port with DHCP and barn Wi-Fi. All cloud connections originate
from the robot. Farmers need no port forwarding, VPN or robot SIM.

1. Scan a commissioning QR code and connect to the robot's temporary
   protected Wi-Fi access point. Require a unique one-time pairing secret
   and local confirmation. Provision a separate device identity for the cloud.
2. Check Ethernet first. If unavailable, let the farmer select the barn
   Wi-Fi network and enter its password. Confirm connectivity before leaving
   setup mode. Allow retry after incorrect credentials.
3. Link the owner account, invite other operators as needed, enable push and
   send a test notification. Verify access both locally and over mobile data.
4. Provide a physical way to reopen protected pairing for network recovery.
   Test phone replacement, revocation and ownership transfer.

The app uses the cloud remotely and the robot API on the farm network.
Direct Wi-Fi is for commissioning and recovery. Previously authorized phones
need credentials the robot can verify offline. Define expiry and revocation
behaviour before enabling offline commands. Keep API semantics consistent
across paths and show connection mode and data age.

Prototype discovery, local TLS, Wi-Fi switching, offline startup and push
on both phone platforms before selecting the app framework. Verify Linux
access-point support and recovery if the radio cannot serve both modes at once.

## Requests, state and alarms

Use versioned JSON initially. Scope MQTT topics by farm and robot. Restrict
each robot to its own topics and check user permissions per operation.
Record the requester, requested change and outcome.

| Flow | Behaviour |
| --- | --- |
| Setting | Validate range and revision in the agent. The controller checks machine state and applies an approved value at an allowed cycle boundary. Show requested and actual vacuum setpoints separately. |
| Machine request | Send a unique ID, short expiry and expected cow and session where applicable. Reject duplicates, stale requests and mismatches. Never retain or replay commands after reconnect. Report the observed outcome. |
| Alarm | Notify on a stop or urgent need for assistance. No farmer acknowledgement or escalation workflow. A local fault may still require inspection and reset. |
| Connectivity | Start with a heartbeat every 30 seconds. Mark stale data after 60 seconds and notify once after three minutes without contact. Test these thresholds and an optional recovery notice. |

Expose controlled stop, disable new milkings, release and bounded hold
requests through the local state machine. Never expose raw outputs. Define
safe release, hold time limits and behaviour on loss of communication in
the machine risk assessment before enabling physical actions. Emergency stop,
local intervention and animal protection must work without the app.
A phone notification cannot guarantee a timely response.

## Offline data and fleet growth

Support at least two hours without internet. Keep operational cow data,
settings, calibration and milking results locally. Define conservative
eligibility rules for missing or stale treatment records. Persist events and
results with stable IDs until the cloud confirms storage. Deduplicate retries.
On reconnect send current status and active alarms first, then reconcile
records and upload history in batches. Distinguish past faults from active ones.

Keep high-rate traces in a local circular buffer. Save selected fault windows
for replay. Upload summaries and milking results routinely, stream live data
when viewed and transfer large diagnostics separately over HTTPS. Size storage
from measured traffic, initially targeting seven days of ordinary history.
Bound disk use and protect operational records from diagnostic uploads.

Use farm, robot, cow and session IDs from day one. A cow belongs to a farm.
Before adding a second robot to a farm, resolve concurrent edits, treatment
updates and milking eligibility during outages. Evaluate local coordination
then. Test cloud backup restoration and tenant isolation before adding farms.

## Releases and recovery

Use hosted CI such as GitHub Actions for builds and tests. A dedicated build
server can wait. Keep MATLAB generation and regression on the licensed
development machine initially. Record source revisions, generated model,
kernel, matching EtherLab modules, SDK, binaries, protocol and schema
versions in a release manifest. Deploy cloud and app changes separately
with compatibility for older robots.

Evaluate hosted Mender for signed A/B system images on a spare production
SSD. RAUC is an alternative if we manage distribution ourselves. Keep the
updater independent of the robot agent. Verify bootloader support first.

1. Approve and sign a hardware-compatible release. Verify it on the robot
   and stage it in the inactive slot. Preserve identity, calibration,
   configuration and databases on persistent storage.
2. Wait for an approved maintenance window. Inhibit new entries and verify
   the machine is empty and safe locally before rebooting.
3. Check controller timing, EtherCAT topology and PDOs, vision, configuration,
   database compatibility and watchdogs while inhibited. Commit only after
   local checks pass. Roll back failed boots or checks. Require separate
   authorization to resume operation.
4. Test interrupted installation, failed startup, rollback with persistent
   data and operation without internet. Keep migrations backward compatible.
   Pilot on the bench, then one robot, then groups with a pause on regressions.

Peripheral firmware needs separate vendor-specific recovery procedures.
Optional engineering VPN access is independent of normal operation and
must never route to the fieldbus.

## Prototype order

1. Discover slaves, verify inhibited loopback and measure the dummy loop.
2. Add the agent and test a harmless parameter change and telemetry locally.
3. Prove smartphone setup, local recovery and a two-hour outage with simulated
   cows. Check notification delivery, stale commands and duplicate uploads.
4. Add cloud history and test signed updates and recovery on spare hardware
   before planning a farm pilot.
