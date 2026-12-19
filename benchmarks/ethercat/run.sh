#!/bin/bash
# Run as the ordinary bench user with a temporary FIFO priority allowance.
set -euo pipefail
out=$1
exe=$2
mkdir "$out"
"$exe" direct 30 100 > "$out/direct.csv"
sleep 2
"$exe" prepared 30 100 > "$out/prepared.csv"
sleep 2
# Synthetic normal-priority CPU load: 16 ms of CPU every 50 ms.
python3 - <<'PY' &
import time
start = time.monotonic()
for i in range(800):
    until = time.process_time() + 0.016
    while time.process_time() < until:
        pass
    time.sleep(max(0, start + (i+1)*0.05 - time.monotonic()))
PY
load=$!
trap 'kill "$load" 2>/dev/null || true' EXIT
"$exe" prepared 30 100 > "$out/loaded.csv"
kill -0 "$load"
