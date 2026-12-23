#!/bin/bash
# Builds Blackglass.app for Apple Silicon Macs and puts it in build/Blackglass.zip.
# ARCHS="x86_64 arm64" also includes Intel Macs.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
ARCHS=${ARCHS:-arm64}
OUT="$ROOT/build"

cd "$ROOT"
python3 setup-deps.py
rm -rf "$OUT"
mkdir -p "$OUT/obj"

cd "$OUT/obj"
qmake "$ROOT/moonlight-qt.pro" QMAKE_APPLE_DEVICE_ARCHS="$ARCHS"
make -j"$(sysctl -n hw.logicalcpu)" release

macdeployqt app/Blackglass.app -qmldir="$ROOT/app/gui" -appstore-compliant
find app/Blackglass.app -name '*.dSYM' -prune -exec rm -rf {} +
# Local signature: enough for your own Mac, without an Apple developer account
codesign --force --deep --sign - app/Blackglass.app
codesign --verify --deep --strict app/Blackglass.app

mv app/Blackglass.app "$OUT/Blackglass.app"
cd "$OUT"
ditto -c -k --keepParent Blackglass.app Blackglass.zip
