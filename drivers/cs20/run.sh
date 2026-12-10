#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
local_dir="$source_dir/../../.local/cs20"
sdk=${CS20_SDK_PATH:-"$local_dir/sdk-4.2.5.0"}
build=${CS20_BUILD_DIR:-"$local_dir/build"}
output=${1:-"$source_dir/../../../recordings/cs20"}
output=$(realpath -m -- "$output")
# The SDK writes its calibration cache relative to the working directory.
cd -- "$sdk/bin"
# Default to the best measured stationary profile. Keep per-run overrides.
export CS20_STREAM="${CS20_STREAM:-depth}"
export CS20_INTEGRATION_TIME="${CS20_INTEGRATION_TIME:-580}"
export CS20_SDK_FILTER="${CS20_SDK_FILTER:-master-only}"
export CS20_SKIP_TORN="${CS20_SKIP_TORN:-0}"
export LD_LIBRARY_PATH="$sdk/lib:$sdk/thirdpart/opencv440/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$build/cs20-recorder" "$output"
