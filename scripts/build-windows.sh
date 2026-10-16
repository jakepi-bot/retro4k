#!/usr/bin/env bash
# Cross-build for Windows from Linux with mingw-w64, then verify under wine.
# Needs: x86_64-w64-mingw32-gcc, and the vendored SDL2 in third_party/.
set -euo pipefail
cd "$(dirname "$0")/.."
cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=toolchains/mingw64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win -j"$(nproc)"
SDL2_DLL="third_party/sdl2-mingw/SDL2-2.32.10/x86_64-w64-mingw32/bin/SDL2.dll"
echo "binary: $(pwd)/build-win/retro4k.exe"
echo "runtime: $SDL2_DLL (must sit next to the exe)"

if command -v wine >/dev/null 2>&1; then
  RUN="$(mktemp -d)"; trap 'rm -rf "$RUN"' EXIT
  cp build-win/retro4k.exe "$SDL2_DLL" "$RUN/"
  ( cd "$RUN" && WINEDEBUG=-all wine retro4k.exe --list-games )
  echo "verified under wine"
fi
