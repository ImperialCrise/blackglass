#!/bin/bash
# Draws app/blackglass.icns and the two Windows icons from the .svg files, on Windows with Edge and ffmpeg. Usage: icon.sh <empty folder>
set -e
cd "$(dirname "$0")"
OUT=$(cygpath -m "$1")
EDGE="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
draw() {
    mkdir -p "$OUT/$1"
    printf '<style>*{margin:0}</style>%s' "$(cat "$1.svg")" > "$OUT/$1/icon.html"
    "$EDGE" --headless=new --disable-gpu --hide-scrollbars --user-data-dir="$(cygpath -w "$OUT/$1")\\edge" --default-background-color=00000000 \
        --window-size=1024,1024 --screenshot="$(cygpath -w "$OUT/$1")\\1024.png" "file:///$OUT/$1/icon.html" 2> /dev/null
    for size in 16 20 24 32 40 48 64 128 256 512; do
        ffmpeg -v error -y -i "$OUT/$1/1024.png" -vf "scale=$size:$size:flags=area" "$OUT/$1/$size.png"
    done
}
draw icon
draw tray
node icns.js "$OUT/icon" ../../app/blackglass.icns
node ico.js "$OUT/icon" ../../pc/companion/ui/companion.ico
node ico.js "$OUT/tray" ../../pc/companion/ui/tray.ico
