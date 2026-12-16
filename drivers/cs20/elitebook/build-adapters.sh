#!/usr/bin/env bash
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
out="$here/../../../.local/cs20"
mkdir -p "$out/native"
read -ra flags <<< "$(pkg-config --cflags opencv4)"
c++ -O2 -std=c++17 -shared -fPIC "${flags[@]}" "$here/live-threads.cpp" -lopencv_core -o "$out/live-threads.so"
read -ra libs <<< "$(pkg-config --libs opencv4)"
for adapter in native fast; do
    c++ -O2 -std=c++17 -shared -fPIC "${flags[@]}" "$here/native/$adapter.cpp" "${libs[@]}" -ldl -o "$out/native/$adapter.so"
done
