#!/usr/bin/env bash
# Package the built Live binary for one single-frequency camera, without
# SDK files, caches or recordings.
set -euo pipefail
cd "$(dirname "$0")/../.."
local_dir="$PWD/.local/cs20"
build=${CS20_BUILD_DIR:-"$local_dir/build"}
stage=$(mktemp -d "$local_dir/package-XXXXXXXX")
mkdir "$stage/barn-single"
cp "$build/cs20-live" drivers/cs20/pair.py drivers/cs20/start-single drivers/cs20/README.md "$stage/barn-single/"
tar -C "$stage" -czf "$stage/barn-single.tar.gz" barn-single
mv "$stage/barn-single.tar.gz" "$local_dir/barn-single.tar.gz"
rm -rf "$stage"
echo "$local_dir/barn-single.tar.gz"
