#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
dir=.local/cs20/tracker
mkdir -p "$dir"
matlab -batch "addpath('drivers/cs20/tracker'); buildTracker"
bash drivers/cs20/tracker/link.sh
