#!/usr/bin/env python3
"""Start the barn single/dual CS20 pair with separate SDK working directories."""
import argparse
import os
from pathlib import Path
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


def start(mode, channel):
    work = CACHE / mode
    work.mkdir(parents=True, exist_ok=True)
    shutil.copytree(SDK / "bin/YamlConfig", work / "YamlConfig", dirs_exist_ok=True)
    env = environment()
    env.update(CS20_FREQUENCY=mode, CS20_PAIR_FD=str(channel.fileno()))
    # Only the original dual bench camera needs the EEPROM workaround.
    if mode == "dual":
        env["LD_PRELOAD"] = str(HOOK)
    return subprocess.Popen([LIVE, OUTPUT], cwd=work, env=env, pass_fds=(channel.fileno(),))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="check dependencies without opening cameras")
    args = parser.parse_args()
    for path in (SDK / "bin/YamlConfig", LIVE, HOOK):
        if not path.exists():
            raise SystemExit(f"Missing {path}")
    for binary in (LIVE, HOOK):
        deps = subprocess.check_output(["ldd", binary], env=environment(), text=True)
        if "not found" in deps:
            raise SystemExit(deps)
    if Path("/sys/module/uvcvideo/parameters/nodrop").read_text().strip() != "0":
        raise SystemExit("Set uvcvideo nodrop=0 before capture")
    if args.check:
        print("SDK, libraries and nodrop OK")
        return 0
    OUTPUT.mkdir(parents=True, exist_ok=True)
    left, right = socket.socketpair()
    with left, right:
        single = start("single", left)
        time.sleep(2)
        dual = start("dual", right)
    print("Wait for both previews. Space records both, E cycles exposure, Q closes each.", flush=True)
    results = [single.wait(), dual.wait()]
    return int(any(results))


if __name__ == "__main__":
    raise SystemExit(main())
