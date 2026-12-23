#!/usr/bin/env python3
"""Start one or both barn CS20 viewers with separate SDK working directories."""
import argparse
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess
import time

HERE = Path(__file__).resolve().parent
PACKAGED = (HERE / "cs20-live").is_file()
ROOT = Path.home() / "github/barn" if PACKAGED else HERE.parents[1]
LOCAL = ROOT / ".local/cs20"
SDK = Path(os.getenv("CS20_SDK_PATH", LOCAL / "sdk-4.2.5.0")).resolve()
BUILD = Path(os.getenv("CS20_BUILD_DIR", HERE if PACKAGED else LOCAL / "build")).resolve()
CACHE = HERE / "cache" if PACKAGED else LOCAL / "pair"
OUTPUT = ROOT.parent / "recordings/cs20"
LIVE = BUILD / "cs20-live"
HOOK = BUILD / "libcs20-skip-calibration-download.so"


def environment():
    env = dict(os.environ, LD_LIBRARY_PATH=f"{SDK}/lib:{SDK}/thirdpart/opencv440/lib",
               CS20_STREAM="depth", CS20_DEPTH_MASK="0", CS20_INTEGRATION_TIME="290",
               CS20_SDK_FILTER="master-only")
    env.pop("LD_PRELOAD", None)
    if env.get("DISPLAY"):
        env["QT_QPA_PLATFORM"] = "xcb"
    return env


def start(mode, channel=None, frames=None):
    work = CACHE / mode
    work.mkdir(parents=True, exist_ok=True)
    shutil.copytree(SDK / "bin/YamlConfig", work / "YamlConfig", dirs_exist_ok=True)
    env = environment()
    env["CS20_FREQUENCY"] = mode
    env.pop("CS20_PAIR_FD", None)
    # Only the original dual bench camera needs the EEPROM workaround.
    if mode == "dual":
        env["LD_PRELOAD"] = str(HOOK)
    command = [LIVE, OUTPUT]
    if channel is None:
        if frames is not None:
            command.extend(["--frames", str(frames)])
        return subprocess.call(command, cwd=work, env=env)
    env["CS20_PAIR_FD"] = str(channel.fileno())
    return subprocess.Popen(command, cwd=work, env=env, pass_fds=(channel.fileno(),))


def coordinate(channels, output):
    """Publish a measurement only once both writers have finalized their files."""
    ready, finished = set(), set()
    pending = None
    if len(channels) != 2:
        raise ValueError("Both cameras are required")
    closing = False
    last_exposure = 0

    def broadcast(message):
        for channel in channels:
            channel.sendall(message.encode())

    while True:
        readable, _, _ = select.select(channels, [], [], 1)
        if pending and time.monotonic() > timeout:
            raise TimeoutError(f"Pair incomplete in {pending}")
        for channel in readable:
            event = channel.recv(32)
            if not event:
                raise ConnectionError("Camera viewer disconnected. Paired capture stopped.")
            if event == b"ready":
                ready.add(channel)
                if len(ready) == 2:
                    broadcast("ready")
            elif event == b"quit":
                closing = True
            elif event == b"done" and pending:
                finished.add(channel)
                if len(finished) == 2:
                    pending.rename(output / pair_id)
                    print(f"Saved both cameras in {output / pair_id}", flush=True)
                    pending = None
                    finished.clear()
                    broadcast("saved")
            elif pending is None and len(ready) == 2 and not closing:
                if event == b"exposure" and time.monotonic() - last_exposure > 0.3:
                    last_exposure = time.monotonic()
                    broadcast("exposure")
                elif event == b"record":
                    # Linux steady_clock and Python monotonic share CLOCK_MONOTONIC.
                    start_ns = time.monotonic_ns() + 200_000_000
                    stamp = time.strftime("%Y%m%d-%H%M%S", time.localtime(time.time() + 0.2))
                    suffix = 0
                    while True:
                        pair_id = f"{stamp}-{suffix}-pair"
                        pending = output / (".pending-" + pair_id)
                        if not (output / pair_id).exists() and not pending.exists():
                            break
                        suffix += 1
                    pending.mkdir()
                    timeout = time.monotonic() + 12
                    broadcast(f"start {start_ns} {pair_id}")
        if closing and not pending:
            broadcast("quit")
            return


def run_pair():
    channels, viewers = [], []
    try:
        for mode in ("single", "dual"):
            if viewers:
                time.sleep(2)
            parent, child = socket.socketpair(type=socket.SOCK_SEQPACKET)
            channels.append(parent)
            with child:
                viewers.append(start(mode, child))
        print("Wait for both previews. Right Arrow or Space records both, E cycles exposure, Q closes both.", flush=True)
        coordinate(channels, OUTPUT)
        results = [viewer.wait() for viewer in viewers]
        return int(any(results))
    finally:
        for channel in channels:
            channel.close()
        for viewer in viewers:
            if viewer.poll() is None:
                viewer.terminate()
                viewer.wait()


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--check", action="store_true", help="check dependencies without opening cameras")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("camera", nargs="?", choices=("single", "dual", "both"),
                      help="camera selection (default: both)")
    mode.add_argument("--single", dest="selected", action="store_const", const="single",
                      help="open only the single-frequency camera")
    mode.add_argument("--dual", dest="selected", action="store_const", const="dual",
                      help="open only the dual-frequency camera")
    parser.add_argument("--frames", type=int, help="finite single-viewer test without recording")
    args = parser.parse_args(argv)
    args.camera = args.selected or args.camera or "both"
    if args.frames is not None and (args.camera == "both" or args.frames <= 0):
        parser.error("--frames requires single or dual and a positive frame count")
    return args


def main():
    args = parse_args()
    binaries = [LIVE] if args.camera == "single" else [LIVE, HOOK]
    for path in (SDK / "bin/YamlConfig", *binaries):
        if not path.exists():
            raise SystemExit(f"Missing {path}")
    for binary in binaries:
        deps = subprocess.check_output(["ldd", binary], env=environment(), text=True)
        if "not found" in deps:
            raise SystemExit(deps)
    if Path("/sys/module/uvcvideo/parameters/nodrop").read_text().strip() != "0":
        raise SystemExit("Set uvcvideo nodrop=0 before capture")
    if args.check:
        print("SDK, libraries and nodrop OK")
        return 0
    OUTPUT.mkdir(parents=True, exist_ok=True)
    if args.camera != "both":
        return start(args.camera, frames=args.frames)
    try:
        return run_pair()
    except OSError as error:
        print(error, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
