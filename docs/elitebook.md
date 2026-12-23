# HP EliteBook 840 barn laptop

Use Ubuntu Desktop 24.04 LTS amd64 with the generic kernel. The HP has
8 GB RAM and a roughly 238 GiB SSD. See the [measured configuration and handoff](cs20-elitebook.md). Keep the generic kernel available for capture if
you later add PREEMPT_RT for deployment tests.

## Install Ubuntu

1. On the development laptop, check the desktop ISO against Canonical's
   signed checksums from https://releases.ubuntu.com/24.04/. In Disks,
   select a spare USB stick of at least 8 GB by model and capacity, choose
   **Restore Disk Image**, select the ISO and check the target again.
   Restoring erases that stick. Eject it after writing.
2. Connect AC power to the HP. Back up any Windows files and recovery
   information you need. Disconnect other storage. Insert the installer,
   power on and tap Esc repeatedly. Select F9 (Boot Device Options),
   then the UEFI USB entry. Leave Secure Boot enabled initially.
3. Choose **Try Ubuntu**. Check Wi-Fi, keyboard, touchpad, display,
   battery reporting and SSD visibility in Disks. Check the camera
   appears with `lsusb -d 2222:6666`, then unplug it.
4. Start the interactive installer. Use the default desktop selection.
   Only choose **Erase disk and install Ubuntu** if ready to lose Windows
   and its recovery partitions. Confirm the target is the HP internal SSD.
   Set the time zone, create a local account, restart and remove the stick
   when prompted.
5. Connect to the network. Run `sudo apt update` and
   `sudo apt upgrade`, then reboot. Check `cat /etc/os-release` and
   `uname -r`. Kernel revisions may differ after updates.

## Prepare for measurements

Follow [camera setup](platform-preparation.md#4-cs20-depth-camera).
The existing EliteBook installation lives in `~/github/barn`. Preserve it
when testing the maintained build. Follow the [handoff](cs20-elitebook.md)
for launch commands and the distinction between the two builds.

Reboot, connect the bench CS20 directly and check that
`cat /sys/module/uvcvideo/parameters/nodrop` prints 0.
Launch the recorder or Live from its installation directory.
Disable automatic suspend during capture in Settings → Power and keep
the lid open. Check battery charge, clock and free disk space before leaving.

## Acceptance test

- Follow the [bench handoff](../drivers/cs20/benchmark.md#resume-at-the-next-cs20-bench-session).
  Use the original bench unit. It still uses default intrinsics pending
  factory calibration. For another camera, check calibration before using
  the default shortcut.
- Record a moving target and use **Play last**. Check for torn frames.
  In Live, press Right Arrow or Space for six seconds of recording. The original
  barn snapshot still uses Space for four seconds. Check frame counts and
  queue drops. Compare with plain recording if the HP struggles.
- Check takes in `~/github/recordings/cs20` for depth.u16le, frames.csv,
  camera.txt and summary.txt. Confirm uvcvideo_nodrop=0 and
  calibration_download_hook=loaded in camera.txt.
- Repeat on battery with Wi-Fi off. Copy an entire take to the development
  laptop and verify replay before the first barn visit. Keep the originals
  until the copy is verified.
