# Platform preparation

How to prepare a Linux machine as a milking-robot control platform: an
EtherCAT master on a dedicated network port, the ROS 2 EtherCAT stack, and
the CS20 depth camera. The first targets are the development laptop and a
fitlet3. The long-term goal is a reproducible install in production, so
every step here should become a scripted, version-pinned step (see
[Toward a reproducible install](#toward-a-reproducible-install)).

The dated files in [`notes/`](../notes/) are the history of how each piece
was brought up. This document is the current procedure. Camera details are in
[`drivers/cs20/README.md`](../drivers/cs20/README.md) and
[`drivers/cs20/benchmark.md`](../drivers/cs20/benchmark.md).

## Status labels

Each step carries one of these labels:

- **Verified**: run on hardware; the date, kernel and evidence are named.
- **Configured**: present on the development laptop and inspected on
  2026-12-11, but not re-tested end to end since the kernel update.
- **Reconstructed**: written from upstream instructions or from memory of
  an earlier session. It has not been run in this form yet.

## Deployment path

```text
Simulink-generated C++ controller
  → ros2_control controller   (../milking-robot)
  → ethercat_driver_ros2      (ICube Robotics)
  → IgH EtherLab master       (kernel modules + /dev/EtherCAT0)
  → dedicated Ethernet port
  → EK1100 → EL2008 → EL1809  (bench I/O)
```

The CS20 camera is a separate USB path: the Synexens SDK reads frames from
`/dev/videoN` through the kernel `uvcvideo` driver.

## Target platforms

| Platform | EtherCAT port | Notes |
| --- | --- | --- |
| Development laptop | `enp131s0`, Realtek RTL8125 2.5GbE | Ubuntu 24.04.5, kernel `7.0.0-44-generic` (was `6.17.0-35` during bring-up). Wi-Fi carries normal networking. |
| fitlet3 | To be decided | Check the NIC models (`lspci -nn \| grep -i ether`). If one is an Intel i210/i211, EtherLab's native `igb` driver can replace the generic driver later. |

Any platform needs one Ethernet port reserved for EtherCAT only. Nothing
else may configure that port.

## 1. Base operating system

1. Install Ubuntu 24.04 LTS and ROS 2 Jazzy (`/opt/ros/jazzy`). **Configured.**
2. Install the latency tools: `sudo apt install rt-tests`. **Verified.**
3. Secure Boot: it is disabled on the laptop (`mokutil --sb-state`). With
   Secure Boot enabled, self-built kernel modules must be signed with an
   enrolled MOK key. DKMS can do this. Decide this per platform before
   building EtherLab. **Configured.**
4. Latency baseline: `sudo cyclictest -p 80 -m -i 1000 -D 300s`. On the
   generic kernel 6.17 it measured an average of about 1 µs and a maximum of
   914 µs, with no load applied. That is sufficient for development at 100 Hz–1 kHz; PREEMPT_RT
   is deferred. **Verified** (6.17, see [notes/02](../notes/02-ethercat-master-bringup.md)).
   Repeat it on every new platform, also under CPU and USB load.
5. Pin the kernel. An Ubuntu kernel update moved the laptop from 6.17 to
   7.0. As a result, a different EtherCAT master became active without
   notice (see [section 2.3](#23-make-the-pinned-modules-win)). On a
   production machine, hold the kernel packages and update them only on
   purpose:

   ```bash
   sudo apt-mark hold linux-image-generic linux-headers-generic linux-generic
   ```

   **Reconstructed.**

## 2. EtherCAT master (IgH EtherLab) on a dedicated port

The ICube `ethercat_driver_ros2` driver uses the IgH EtherLab master. The
master is a kernel module (`ec_master`) and an Ethernet driver module.
The `generic` driver works on top of the NIC's normal Linux driver and
supports any NIC, including the laptop's Realtek.

### EliteBook 840 G2 — native EtherLab, 2026-12-19

**Verified without a cable** on Ubuntu kernel `7.0.0-44-generic`. Use this
setup on the EliteBook. Sections 2.1–2.5 below describe the earlier Realtek
laptop. The EliteBook uses Intel `e1000e` and Ubuntu's existing `ec_master`
and `ec_generic` modules, both 1.6.8. No ROS 2, ICube or DKMS is needed.

Build matching userspace tools only. The local checkout under
`.local/etherlab/ethercat-1.6.8` is upstream tag `1.6.8`, commit
`2543cc55bd13833ddefb6cd9ec24a064cde68959`. With autoconf, automake,
libtool and the compiler toolchain installed, run from that checkout:

```bash
bash bootstrap
./configure --prefix=/usr/local/etherlab --disable-kernel --enable-tool --enable-userlib --disable-initd
make -j3
make DESTDIR="$PWD/../stage" install
```

The staged `usr/local/etherlab` tree was installed under `/usr/local/etherlab`
with root ownership. The staged `usr/lib/systemd/system/ethercat.service`
was installed in `/etc/systemd/system/`. The CLI is symlinked into
`/usr/local/bin/`. The service runs `ethercatctl` with these settings in
`/usr/local/etherlab/etc/ethercat.conf`:

```sh
MASTER0_DEVICE="enp0s25"
DEVICE_MODULES="generic"
UPDOWN_INTERFACES="enp0s25"
```

`/etc/NetworkManager/conf.d/99-ethercat.conf` sets `managed=0` in
`[device-ethercat]` with `match-device=interface-name:enp0s25`.
`/etc/udev/rules.d/99-EtherCAT.rules` grants the local operator ownership
of `EtherCAT0` with mode `0600`. Reload NetworkManager configuration,
udev rules and systemd units after installing these files.

After reboot, start manually with `sudo systemctl start ethercat.service`.
After kernel upgrades, recheck both module versions against `ethercat version`.
The unprivileged `ethercat master` query showed Idle, main device attached,
link down and zero slaves before cabling. With drives inhibited, connect
the powered chain, verify link up and check `ethercat slaves -v`.

**Verified after connection** with all nine slaves in PREOP. Positions 0–4
are EK1100, EL2008, EL1809, EL4102 and EL3058. Positions 5–8 are Nanotec
PD4-Ex-E-65-1 drives running FIR-v1825-B577172. All four report 64-bit DC,
a 1 ms interpolation period and one interpolation record maximum. The
default drive RxPDO includes 6040, 607A, 3202 and 6060 (hex). The TxPDO
includes 6041, 6064 and 6061. Velocity offset 60B1 is absent from this map.

All four SII DC sections contain a record with a 1,000,000 ns cycle,
250,000 ns shift and apparent AssignActivate 0x0330. Cross-check against
the matching vendor ESI before configuration, as the SII mode names appeared
inconsistent. No DC activation, CSP latching or motion was tested.
On position 5, reading 6007 returned object absent. Verify communication
fault behaviour against the installed firmware before motion tests.

### 2.1 Reserve the port

NetworkManager must not manage the EtherCAT port. **Configured** on the
laptop:

```ini
# /etc/NetworkManager/conf.d/99-ethercat.conf
[keyfile]
unmanaged-devices=interface-name:enp131s0
```

`nmcli dev` then reports `enp131s0:unmanaged`. The generic driver also needs
the interface to be up before the master starts. **Configured** on the laptop as a
oneshot unit, enabled in `multi-user.target`:

```ini
# /etc/systemd/system/ethercat-link.service
[Unit]
Description=Bring up EtherCAT network interface
Before=ethercat.service

[Service]
Type=oneshot
ExecStart=/usr/sbin/ip link set enp131s0 up
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
```

For a production image, use a stable interface name or match on the MAC
address, so the unit does not depend on how the kernel names the interface.

### 2.2 Build EtherLab from a pinned version

Decision (2026-12-11): build EtherLab from a pinned tag of `stable-1.6` and
install it with DKMS, so that the kernel modules and the user tools always come from
one version and are rebuilt when the kernel changes.

What has been run so far: `stable-1.5` does not build on kernel 6.17.
`stable-1.6` (1.6.9, `1.6.9-4-g46cc20e6`) built and ran on 6.17 with
**Verified** (2025-06-08):

```bash
./bootstrap
./configure --prefix=/usr/local/etherlab \
            --disable-8139too --disable-eoe --enable-generic
make all modules
sudo make modules_install install
sudo depmod
```

That source tree is no longer on the laptop. The 1.6.9 modules exist only
under `/lib/modules/6.17.0-35-generic/ethercat/`.

DKMS procedure: **Reconstructed**, to be confirmed at the next build.

1. Clone `https://gitlab.com/etherlab.org/ethercat.git`, check out the
   chosen tag, and record the commit here.
2. Check whether the tree has DKMS support. If it does not, add a local
   `dkms.conf` that runs the configure line above, builds `master/` and
   `devices/` (`ec_master`, `ec_generic`), and installs them under
   `updates/dkms`.
3. `sudo dkms add`, `sudo dkms install`, and `sudo make install` for the
   user tools under `/usr/local/etherlab`.
4. Use the same tag on every platform.

### 2.3 Make the pinned modules win

Ubuntu's kernel 7.0 ships its own IgH modules in the package
`linux-modules-7.0.0-44-generic`:

```text
/lib/modules/7.0.0-44-generic/kernel/ubuntu/igh-ecat/master/ec_master.ko.zst    (1.6.8)
/lib/modules/7.0.0-44-generic/kernel/ubuntu/igh-ecat/devices/ec_generic.ko.zst
```

On the laptop today, `modinfo ec_master` reports **1.6.8**, while
`/usr/local/etherlab/bin/ethercat version` reports **1.6.9**. The master
and its tool therefore come from different versions. This combination has
not been run on hardware. After installing the pinned build, check that
both report the same version and that the module path is the DKMS one:

```bash
modinfo -n ec_master                     # expect .../updates/dkms/ec_master.ko*
modinfo -F version ec_master
/usr/local/etherlab/bin/ethercat version
```

If the Ubuntu module still wins, make DKMS's `updates/` take precedence
(`/etc/depmod.d/`) and run `sudo depmod`. **Reconstructed.**

### 2.4 Configure the master

The start script reads
`/usr/local/etherlab/etc/sysconfig/ethercat`, **not**
`/etc/sysconfig/ethercat`. **Verified.**

```sh
MASTER0_DEVICE="<MAC address of the EtherCAT port>"
DEVICE_MODULES="generic"
```

Pitfall: the file can contain the variable twice. The last assignment wins.
`DEVICE_MODULES=""` further down once disabled `ec_generic`. The master
then stayed in `Waiting for device(s)` even though the link was up.
**Verified.**

### 2.5 Device access and service

- udev rule, **configured** on the laptop:

  ```text
  # /etc/udev/rules.d/99-EtherCAT.rules
  KERNEL=="EtherCAT[0-9]*", MODE="0666"
  ```

  For production, give the device to a dedicated group, for example
  `MODE="0660", GROUP="ethercat"`, so that only the control user can open it.
- Start manually: `sudo /usr/local/etherlab/etc/init.d/ethercat start`.
  **Verified.**
- `ethercat.service` (calls `ethercatctl start`) exists but is **disabled**
  on the laptop. For automatic start: `sudo systemctl enable ethercat.service`,
  and add a drop-in
  `/etc/systemd/system/ethercat.service.d/50-dependencies.conf` with
  `[Unit] Requires=ethercat-link.service` and
  `After=ethercat-link.service network.target`. **Reconstructed.**
- After a boot, slaves can show as `???` / `0x00000000`. Run
  `sudo ethercat rescan` before starting ROS. **Verified.** A production
  setup should do this, and check that the expected slave list is present,
  in a unit that runs before the controller starts.

### 2.6 Verify the bus

```bash
sudo ethtool enp131s0        # Link detected: yes (100Mb/s full duplex to the EK1100)
ethercat master              # Phase: Idle, Main device (attached), Link: UP
ethercat slaves
```

Expected for the bench stack (see
[`artifacts/ethercat_scan_ek1100_el2008_el1809/`](../artifacts/ethercat_scan_ek1100_el2008_el1809/)):

```text
0  0:0  PREOP  +  EK1100 EtherCAT-Koppler (2A E-Bus)
1  0:1  PREOP  +  EL2008 8K. Dig. Ausgang 24V, 0.5A
2  0:2  PREOP  +  EL1809 16K. Dig. Eingang 24V, 3ms
```

**Verified** on kernel 6.17 with EtherLab 1.6.9. Not yet run on 7.0.

## 3. ICube ethercat_driver_ros2 and the ros2_control stack

The workspace and the ICube checkout from the bring-up are no longer on the
laptop. The steps below are **reconstructed**. The `jazzy` branch of the
ICube repository has CI for Jazzy, even though parts of its documentation
still refer to Humble.

```bash
mkdir -p ~/ros2_ws/src && cd ~/ros2_ws/src
git clone -b jazzy https://github.com/ICube-Robotics/ethercat_driver_ros2.git
git -C ethercat_driver_ros2 rev-parse HEAD    # record the commit here
ln -s ~/github/milking-robot milking-robot    # package beckhoff_io_demo
cd ~/ros2_ws
source /opt/ros/jazzy/setup.bash
rosdep install --ignore-src --from-paths src -y -r
colcon build --symlink-install --cmake-args -DCMAKE_BUILD_TYPE=Release
source install/setup.bash
```

The driver finds EtherLab under `/usr/local/etherlab`. Check this at the
build and record any CMake variable needed to point it elsewhere.

Bench configuration lives in `../milking-robot`:

- `urdf/beckhoff_io.ros2_control.xacro`: hardware plugin
  `ethercat_driver/EthercatDriver`, `master_id` 0, `control_frequency` 100.
  The EL2008 (position 1) and EL1809 (position 2) are used as
  `ethercat_generic_plugins/GenericEcSlave`.
- `config/el2008.yaml`, `config/el1809.yaml`: PDO mapping. Interface names
  must match the Xacro exactly (`DO.1`…`DO.8`, `DI.1`…`DI.16`).

Run and verify, with EL2008 output 1 wired to EL1809 input 1:

```bash
ros2 launch beckhoff_io_demo bringup.launch.py
ros2 control list_hardware_interfaces
ros2 control list_controllers              # gpio_controller active
```

The output LED blinks and the input follows it. **Verified** with the GPIO toggle
controller (kernel 6.17, EtherLab 1.6.9; see
[notes/03](../notes/03-controller.md)). The generated Simulink pulse
generator (`milking-robot` commit `4d081ca`) has not yet been run on hardware.

## 4. CS20 depth camera

For the barn laptop, see the [EliteBook installation and measured results](cs20-elitebook.md).

DFRobot SEN0579, reported by the SDK as `Synexens CS20 DUAL-FREQ`. USB ID
`2222:6666` (`lsusb` shows “MacAlly USB 2.0 Camera”). The `/dev/videoN`
number is assigned dynamically.

### 4.1 Kernel setting: `uvcvideo nodrop=0` (required)

With the kernel default `nodrop=1`, `uvcvideo` passes incomplete USB frames
to the application. The SDK reconstructs depth from them anyway, and the
result is torn depth in pairs of consecutive frames. With `nodrop=0`, the
kernel requeues those buffers and the SDK skips the frame (a gap of about
133 ms) instead. **Verified** 2026-12-10 on kernel 7.0: zero flagged frames
in two 900-frame static runs (see
[the root cause](../drivers/cs20/benchmark.md#root-cause-of-the-tearing-incomplete-usb-frames)).

```bash
echo 0 | sudo tee /sys/module/uvcvideo/parameters/nodrop                     # now
echo 'options uvcvideo nodrop=0' | sudo tee /etc/modprobe.d/uvcvideo-nodrop.conf  # persistent
cat /sys/module/uvcvideo/parameters/nodrop                                   # expect 0
```

The setting applies to every UVC camera on the host. **Configured** on the
laptop. The recorder warns at startup if the value is not `0` and logs it as
`uvcvideo_nodrop` in `camera.txt`.

### 4.2 USB transport: leave the SDK on V4L2

The SDK first tries libusb. Without write access to the USB device node it
fails (`uvc_find_device error:-4`) and falls back to `/dev/videoN`
through `uvcvideo`. The `nodrop=0` fix applies to that kernel path. Do not add a
udev rule that gives the SDK raw USB access unless the libusb path has been
evaluated for incomplete frames first.

### 4.3 SDK and recorder

1. Install the OpenCV 4 development package: `sudo apt install libopencv-dev`.
   **Configured** (4.6.0).
2. Extract the Synexens Linux x86-64 SDK 4.2.5.0 to
   `.local/cs20/sdk-4.2.5.0/` in this repository, with `bin`, `include` and
   `lib` directly inside it. The directory is Git-ignored. Keep it out of
   `/tmp`. **Configured.**
3. Build and run from the repository root. **Verified.**

   ```bash
   bash drivers/cs20/build.sh
   bash drivers/cs20/run.sh
   ```

   `run.sh` uses the measured best settings: depth only, integration 580,
   SDK software filter master switch on. It writes takes to `../recordings/cs20/`.
4. Calibration-download hook. By default `run.sh` preloads
   `libcs20-skip-calibration-download.so`. Without it, the SDK delivers
   6 frames/s for about 21 s while it reads an EEPROM calibration that fails its
   MD5 check on the bench unit. **Verified** 2026-12-10. The hook writes
   nothing to the camera. Disable it with
   `CS20_SKIP_CALIBRATION_DOWNLOAD=0` for any camera whose EEPROM calibration
   is valid; otherwise the hook replaces that camera's calibration with the SDK default.

Known limitation: the recorded intrinsics are the SDK's built-in default
calibration, not the bench unit's own. The factory calibration has been requested from the
manufacturer. Keep serial numbers, calibration dumps and recordings out of Git (in
`.local/cs20/` and `../recordings/cs20/`).

### 4.4 Verify the camera

```bash
lsusb -d 2222:6666
cat /sys/module/uvcvideo/parameters/nodrop     # 0
bash drivers/cs20/run.sh
```

In the preview, the frame rate is about 22.5 frames/s from the first
frame. In the newest take, `camera.txt` contains `uvcvideo_nodrop=0` and
`calibration_download_hook=loaded`.

## 5. Platform acceptance checklist

Run on every new machine, and after every kernel or package update.

| Check | Command | Expected |
| --- | --- | --- |
| Kernel | `uname -r` | The pinned version |
| Master module = tools | `modinfo -F version ec_master`; `ethercat version` | Same pinned EtherLab version |
| Module source | `modinfo -n ec_master` | DKMS path, not `kernel/ubuntu/igh-ecat` |
| Port reserved | `nmcli -t dev` | EtherCAT port `unmanaged` |
| Master up | `ethercat master` | Main device attached, Link UP |
| Bus | `ethercat slaves` | Expected slave list, no `???` |
| Device access | `ls -l /dev/EtherCAT0` | Accessible to the control user |
| ROS stack | `ros2 control list_controllers` | Controller active, loopback works |
| Latency | `cyclictest -p 80 -m -i 1000 -D 300s` under load | Max within the cycle budget |
| UVC setting | `cat /sys/module/uvcvideo/parameters/nodrop` | `0` |
| Camera | `lsusb -d 2222:6666`; `run.sh` | Full frame rate from the first frame |

## Toward a reproducible install

Next steps, not yet started:

1. Turn sections 1–4 into one idempotent setup (a shell script in this
   repository or an Ansible role) that writes every configuration file shown here.
   Run it on the fitlet3 first, as a fresh install.
2. Pin and record versions in one place: Ubuntu point release, kernel,
   EtherLab tag, ICube commit, ROS 2 package snapshot, Synexens SDK.
3. Store the SDK archive and pinned sources in an internal artifact store,
   not in Git.
4. Make the checklist above a script that fails loudly.
5. Measure whether PREEMPT_RT is needed (on Ubuntu 24.04 through Ubuntu Pro,
   or a self-built kernel) with cyclictest and the real controller under load.
6. On Intel NICs, evaluate EtherLab's native `igb` driver against `generic`.
7. Run the control stack as a non-root user with the `ethercat` group and
   real-time scheduling limits (`/etc/security/limits.d/`).
8. Later: a prebuilt image for production units.

## Open items

- Kernel 7.0 + Ubuntu's 1.6.8 module + 1.6.9 tools: untested on hardware.
  The pinned DKMS build (section 2.2) replaces this combination.
- EtherLab source and ICube workspace must be rebuilt. Record the commits in
  this document when that is done.
- Generated Simulink controller: not yet run on EtherCAT hardware.
- CS20 motion check on the EliteBook with `nodrop=0` flagged no row tears
  in 1,318 frames. Visual replay, longer battery testing and factory calibration
  remain pending. See the [EliteBook handoff](cs20-elitebook.md).
