#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
local_dir="$source_dir/../../.local/cs20"
sdk=${CS20_SDK_PATH:-"$local_dir/sdk-4.2.5.0"}
build=${CS20_BENCHMARK_BUILD_DIR:-"$local_dir/benchmark-build"}
mkdir -p "$build"
c++ -std=c++17 -Wall -Wextra -pthread -isystem "$sdk/include" \
    "$source_dir/benchmark.cpp" -L"$sdk/lib" -Wl,-rpath,"$sdk/lib" -lSynexensSDK \
    -o "$build/cs20-benchmark"
c++ -std=c++17 -O2 -Wall -Wextra -shared -fPIC "$source_dir/skip_calibration_download.cpp" -ldl \
    -o "$build/libcs20-skip-calibration-download.so"
printf 'Built %s\n' "$build/cs20-benchmark"
