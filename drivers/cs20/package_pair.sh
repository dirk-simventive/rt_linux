#!/usr/bin/env bash
# Package the built Live binary without SDK files, caches or recordings.
set -euo pipefail
cd "$(dirname "$0")/../.."
local_dir="$PWD/.local/cs20"
build=${CS20_BUILD_DIR:-"$local_dir/build"}
stage=$(mktemp -d "$local_dir/package-XXXXXXXX")
mkdir "$stage/barn-pair"
cp "$build/cs20-live" "$build/libcs20-skip-calibration-download.so" \
   drivers/cs20/pair.py drivers/cs20/start-both drivers/cs20/README.md "$stage/barn-pair/"
tar -C "$stage" -czf "$stage/barn-pair.tar.gz" barn-pair
mv "$stage/barn-pair.tar.gz" "$local_dir/barn-pair.tar.gz"
echo "$local_dir/barn-pair.tar.gz"
