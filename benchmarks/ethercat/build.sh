#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
prefix=${ETHERLAB_PREFIX:-/usr/local/etherlab}
mkdir -p .local/etherlab/timing
g++ -std=c++20 -O2 -Wall -Wextra -Werror benchmarks/ethercat/cycle.cpp \
    -I"$prefix/include" -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lethercat \
    -o .local/etherlab/timing/cycle
