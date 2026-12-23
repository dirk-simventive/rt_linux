#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
dir=.local/cs20/tracker
sdk=${CS20_SDK_PATH:-"$PWD/.local/cs20/sdk-4.2.5.0"}
build=${CS20_BUILD_DIR:-"$PWD/.local/cs20/build"}
root=$(dirname "$(dirname "$(readlink -f "$(command -v matlab)")")")
flags=(-std=c++17 -Wall -Wextra -O3 -I"$root/extern/include" -I"$dir")
read -ra opencv <<< "$(pkg-config --cflags --libs opencv4)"
g++ "${flags[@]}" drivers/cs20/tracker/replay.cpp "$dir/cs20Step.a" "${opencv[@]}" -o "$dir/cs20_tracker"
if [[ -f "$sdk/include/SYSDKInterface.h" ]]; then
    bash drivers/cs20/build.sh
    read -ra qt <<< "$(pkg-config --cflags --libs Qt5Widgets)"
    g++ "${flags[@]}" -fPIC -pthread -isystem "$sdk/include" drivers/cs20/tracker/live.cpp \
        "$dir/cs20Step.a" "${opencv[@]}" "${qt[@]}" -L"$sdk/lib" -Wl,-rpath,"$sdk/lib" -lSynexensSDK -o "$build/cs20-live"
fi
