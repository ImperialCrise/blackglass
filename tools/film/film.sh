#!/bin/bash
# Builds the notch film on Linux/WSL or macOS, and writes its raw frames in <output>.
# Usage: film.sh <Qt> <SDL2 headers> <output folder> <font.ttf>...
set -e
QT=$1; SDL=$2; OUT=$3; shift 3
HERE=$(cd "$(dirname "$0")" && pwd); APP=$HERE/../../app
mkdir -p "$OUT"
g++ -std=c++17 -O2 -Wall -Wextra -fPIC -I"$APP" -I"$SDL/SDL2" -I"$SDL/x86_64-linux-gnu" -I"$QT/include" -I"$QT/include/QtCore" -I"$QT/include/QtGui" \
    "$HERE/notch.cpp" "$APP/settings/phrases.cpp" "$APP/streaming/menu/notchmenu.cpp" "$APP/streaming/menu/notchnews.cpp" "$APP/streaming/menu/notchsound.cpp" "$APP/streaming/menu/diagnosis.cpp" -L"$QT/lib" -Wl,-rpath,"$QT/lib" -lQt6Gui -lQt6Core -o "$OUT/notch"
export QT_QPA_PLATFORM=offscreen
for scene in menu modes question; do "$OUT/notch" $scene "$@" > "$OUT/$scene.rgb" & done
wait
