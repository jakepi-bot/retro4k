#!/usr/bin/env bash
# Build for Linux and verify. Needs libsdl2-dev + cmake + a C compiler.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./scripts/verify.sh ./build/retro4k
echo "binary: $(pwd)/build/retro4k"
