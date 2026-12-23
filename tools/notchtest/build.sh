#!/bin/bash
# Builds and runs the menu tests on Linux/WSL.
# Usage: build.sh <Qt> <SDL2 headers> <output folder> <font.ttf>...
set -e
QT=$1; SDL=$2; OUT=$3; shift 3
HERE=$(cd "$(dirname "$0")" && pwd); APP=$HERE/../../app; MENU=$APP/streaming/menu
FLAGS="-std=c++17 -O2 -Wall -Wextra -fPIC -I$APP -I$SDL/SDL2 -I$SDL/x86_64-linux-gnu -I$QT/include -I$QT/include/QtCore -I$QT/include/QtGui"
LINK="-L$QT/lib -Wl,-rpath,$QT/lib -lQt6Gui -lQt6Core"
mkdir -p "$OUT"
"$QT/libexec/rcc" "$HERE/languages.qrc" -o "$OUT/languages.cpp"
PHRASES="$APP/settings/phrases.cpp"
g++ $FLAGS "$HERE/render.cpp" "$OUT/languages.cpp" "$MENU/notchmenu.cpp" $PHRASES $LINK -o "$OUT/render" &
g++ $FLAGS "$HERE/gestures.cpp" $PHRASES "$MENU/notchmenu.cpp" "$MENU/notchcontroller.cpp" "$MENU/notchlayer_none.cpp" $LINK -o "$OUT/gestures" &
g++ $FLAGS -fsyntax-only "$MENU/notchdemo.cpp" &
wait %1; wait %2; wait %3
export QT_QPA_PLATFORM=offscreen
"$OUT/gestures"
"$OUT/render" "$OUT" "$@"
