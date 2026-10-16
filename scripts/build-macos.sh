#!/usr/bin/env bash
# Build on macOS, produce a self-contained, double-clickable Retro 4K.app, and
# prove it depends on nothing outside itself.
#
# SDL2 is built from source as a STATIC library on purpose. Linking Homebrew's
# dylib produced an .app that aborted at launch on any Mac lacking that exact
# path:
#   Library not loaded: /opt/homebrew/opt/sdl2-compat/lib/libSDL2-2.0.0.dylib
#
# Needs: cmake, pkg-config, curl, a C compiler, and python3 (python3 is only
# used to regenerate the icon if assets/Retro4K.icns is missing).
set -euo pipefail
cd "$(dirname "$0")/.."

SDL2_VER="2.32.10"
WORK="${RUNNER_TEMP:-${TMPDIR:-/tmp}}/retro4k-sdl2"
PREFIX="$WORK/prefix"
JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"

if [ ! -f "$PREFIX/lib/libSDL2.a" ]; then
  echo "==> building SDL2 $SDL2_VER as a static library"
  mkdir -p "$WORK"
  cd "$WORK"
  if [ ! -d "SDL2-$SDL2_VER" ]; then
    curl -fsSL -o sdl2.tar.gz \
      "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VER/SDL2-$SDL2_VER.tar.gz"
    tar xzf sdl2.tar.gz
  fi
  cmake -S "SDL2-$SDL2_VER" -B sdl2-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TEST=OFF
  cmake --build sdl2-build -j"$JOBS"
  cmake --install sdl2-build
  cd - >/dev/null
  echo "    libSDL2.a: $(wc -c < "$PREFIX/lib/libSDL2.a") bytes"
fi

export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
export CMAKE_PREFIX_PATH="$PREFIX"

echo "==> building retro4k against static SDL2"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DR4K_SDL2_STATIC=ON
cmake --build build -j"$JOBS"

APP="Retro 4K.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp build/retro4k "$APP/Contents/MacOS/Retro4K"

echo "==> icon"
if [ ! -f assets/Retro4K.icns ] && command -v python3 >/dev/null 2>&1; then
  python3 scripts/make-icon-icns.py
fi
[ -f assets/Retro4K.icns ] || { echo "FAIL: assets/Retro4K.icns is missing"; exit 1; }
cp assets/Retro4K.icns "$APP/Contents/Resources/"

cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Retro 4K</string>
  <key>CFBundleDisplayName</key><string>Retro 4K</string>
  <key>CFBundleIdentifier</key><string>io.github.jakepibot.retro4k</string>
  <key>CFBundleExecutable</key><string>Retro4K</string>
  <key>CFBundleIconFile</key><string>Retro4K.icns</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0.1</string>
  <key>CFBundleVersion</key><string>2</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>LSApplicationCategoryType</key><string>public.app-category.games</string>
</dict>
</plist>
PLIST

echo "==> ad-hoc signing"
codesign --force --deep --sign - "$APP"

echo "==> dependency audit (this is the check that catches the launch crash)"
python3 tools/verify-macho.py --bundle "$APP" "$APP/Contents/MacOS/Retro4K"

echo "==> running the game itself"
./scripts/verify.sh "$APP/Contents/MacOS/Retro4K"

echo
echo "app: $(pwd)/$APP"
