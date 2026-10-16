#!/usr/bin/env bash
# Build on macOS (Apple Silicon or Intel), make a double-clickable .app, verify.
# Needs: cmake, a C compiler, and SDL2 (brew install sdl2).
set -euo pipefail
cd "$(dirname "$0")/.."

if command -v brew >/dev/null 2>&1; then
  SDL2_PREFIX="$(brew --prefix sdl2 2>/dev/null || true)"
  [ -n "$SDL2_PREFIX" ] && export CMAKE_PREFIX_PATH="$SDL2_PREFIX"
fi

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(sysctl -n hw.ncpu)"

APP="Retro 4K.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
cp build/retro4k "$APP/Contents/MacOS/Retro4K"

cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Retro 4K</string>
  <key>CFBundleDisplayName</key><string>Retro 4K</string>
  <key>CFBundleIdentifier</key><string>io.github.jakepibot.retro4k</string>
  <key>CFBundleExecutable</key><string>Retro4K</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0.0</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>LSApplicationCategoryType</key><string>public.app-category.games</string>
</dict>
</plist>
PLIST

# ad-hoc signature so Gatekeeper will let it run after one manual approval
codesign --force --deep --sign - "$APP" 2>/dev/null || echo "note: ad-hoc signing unavailable"

echo "== verifying the bundled binary =="
./scripts/verify.sh "$APP/Contents/MacOS/Retro4K"

echo
echo "app: $(pwd)/$APP"
