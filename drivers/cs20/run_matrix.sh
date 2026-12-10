#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: $0 NEW_OUTPUT_ROOT" >&2
    exit 2
fi
source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(realpath -m -- "$1")
mkdir -p "$root"
for integration in 180 400 580; do
    for stream in depth depthir; do
        for method in callback poll demo-poll; do
            out="$root/$method-$stream-$integration"
            bash "$source_dir/run_benchmark.sh" "$method" "$stream" "$integration" "$out"
            python3 "$source_dir/analyze_benchmark.py" "$out"
        done
    done
done
echo "Completed 18 runs under $root"
