#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 4 ]]; then
    echo "Usage: $0 METHOD STREAM INTEGRATION_TIME OUTPUT_DIR" >&2
    echo "Example: $0 callback depthir 580 ../../recordings/cs20/bench-callback-depthir-580" >&2
    exit 2
fi
source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
local_dir="$source_dir/../../.local/cs20"
sdk=${CS20_SDK_PATH:-"$local_dir/sdk-4.2.5.0"}
build=${CS20_BENCHMARK_BUILD_DIR:-"$local_dir/benchmark-build"}
[[ -x "$build/cs20-benchmark" && -f "$build/libcs20-skip-calibration-download.so" ]] || "$source_dir/build_benchmark.sh"
output=$(realpath -m -- "$4")
cd -- "$sdk/bin"
export LD_LIBRARY_PATH="$sdk/lib:$sdk/thirdpart/opencv440/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# Skip the SDK calibration download (about 21 s at 6 frames/s); see README.md.
# Set CS20_SKIP_CALIBRATION_DOWNLOAD=0 to use the unmodified SDK start-up.
if [[ "${CS20_SKIP_CALIBRATION_DOWNLOAD:-1}" != 0 ]]; then
    export LD_PRELOAD="$build/libcs20-skip-calibration-download.so${LD_PRELOAD:+:$LD_PRELOAD}"
fi
exec "$build/cs20-benchmark" "$1" "$2" "$3" 300 "$output"
