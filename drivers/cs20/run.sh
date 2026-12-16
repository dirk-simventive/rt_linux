#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
local_dir="$source_dir/../../.local/cs20"
sdk=${CS20_SDK_PATH:-"$local_dir/sdk-4.2.5.0"}
build=${CS20_BUILD_DIR:-"$local_dir/build"}
root="$source_dir/../../../recordings/cs20"
if [[ ${1:-} == --replay ]]; then
    exec "$local_dir/tracker/cs20_tracker" "$@"
fi
output=${1:-"$root"}
output=$(realpath -m -- "$output")
# The SDK writes its calibration cache relative to the working directory.
cd -- "$sdk/bin"
# Default to the best measured stationary profile. Keep per-run overrides.
export CS20_STREAM="${CS20_STREAM:-depth}"
export CS20_INTEGRATION_TIME="${CS20_INTEGRATION_TIME:-580}"
export CS20_SDK_FILTER="${CS20_SDK_FILTER:-master-only}"
export CS20_SKIP_TORN="${CS20_SKIP_TORN:-0}"
export LD_LIBRARY_PATH="$sdk/lib:$sdk/thirdpart/opencv440/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# Skip the SDK calibration download (about 21 s at 6 frames/s); see README.md.
# Set CS20_SKIP_CALIBRATION_DOWNLOAD=0 to use the unmodified SDK start-up.
if [[ "${CS20_SKIP_CALIBRATION_DOWNLOAD:-1}" != 0 ]]; then
    if [[ ! -f "$build/libcs20-skip-calibration-download.so" ]]; then
        echo "Missing $build/libcs20-skip-calibration-download.so; run drivers/cs20/build.sh" >&2
        exit 1
    fi
    export LD_PRELOAD="$build/libcs20-skip-calibration-download.so${LD_PRELOAD:+:$LD_PRELOAD}"
fi
if [[ ${1:-} == --live ]]; then
    shift
    live_root=$(realpath -m -- "$root")
    if [[ ${CS20_LIVE_SINGLE:-1} == 1 ]]; then
        export LD_PRELOAD="$local_dir/live-threads.so${LD_PRELOAD:+:$LD_PRELOAD}"
    fi
    # Native 320x240 preview for this transferred Live executable only.
    if [[ ${CS20_NATIVE_VIEW:-1} == 1 ]]; then
        view_adapter=native
        if [[ ${CS20_CACHE_VIEW:-0} == 1 ]]; then view_adapter=fast; fi
        export LD_PRELOAD="$local_dir/native/$view_adapter.so${LD_PRELOAD:+:$LD_PRELOAD}"
    fi
    exec "$build/cs20-live" "$live_root" "$@"
fi
exec "$build/cs20-recorder" "$output"
