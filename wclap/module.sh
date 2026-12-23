#!/bin/bash
# module.sh <build folder> <bundle folder>: module.wasm and the files next to it, from the top-level CMakeLists.txt.
# circuit-forge's scripts/build-port.sh calls this, then builds the editor from wclap/CMakeLists.txt.
set -euo pipefail
cd "$(dirname "$0")/.."
# clap-wrapper can't be configured twice in one folder
[ -f "$1/build.ninja" ] || cmake -S . -B "$1" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCOPY_AFTER_BUILD=OFF \
    -DCIRCUIT_FORGE="$CIRCUIT_FORGE" -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/wasi-sdk-threads.cmake" \
    -DWASI_SDK_PREFIX="$WASI_SDK_PREFIX"
ninja -C "$1" -j"${JOBS:-6}" six-sines_wclap
cp -R "$1/six-sines_assets/six-sines.wclap/." "$2/"
