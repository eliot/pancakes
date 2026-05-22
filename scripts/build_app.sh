#!/usr/bin/env bash
# Build Pancakes.app — a real macOS app bundle wrapping the SwiftPM binary.
#
# SwiftPM produces a bare executable; macOS launches it as a background
# process unless it lives inside an .app bundle. This script builds the
# binary, then composes the bundle layout and copies the binary + Info.plist
# in. Run with:
#
#     scripts/build_app.sh             # debug
#     scripts/build_app.sh release     # release
#
# Output: build/Pancakes.app

set -euo pipefail

CONFIG="${1:-debug}"
case "$CONFIG" in
    debug|release) ;;
    *) echo "usage: $0 [debug|release]" >&2; exit 2 ;;
esac

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

echo "[1/3] swift build ($CONFIG)…"
swift build -c "$CONFIG"

BIN="$ROOT/.build/$CONFIG/Pancakes"
APP="$ROOT/build/Pancakes.app"

echo "[2/3] composing $APP"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/Pancakes"
cp "$ROOT/Sources/Pancakes/Info.plist" "$APP/Contents/Info.plist"
chmod +x "$APP/Contents/MacOS/Pancakes"

# App icon. CFBundleIconFile in Info.plist points at "Pancakes" (no
# extension); the file itself lives under Contents/Resources.
if [ -f "$ROOT/resources/Pancakes.icns" ]; then
    cp "$ROOT/resources/Pancakes.icns" "$APP/Contents/Resources/Pancakes.icns"
fi

echo "[3/3] codesigning ad-hoc"
codesign --force --sign - --timestamp=none "$APP" >/dev/null 2>&1 || true

echo "ok: $APP"
