#!/bin/bash
# Replaces a real copy of Blackglass with a real newer one, from a server on this Mac. Usage: mac.sh <Blackglass.app>
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); APP=$(cd "$1" && pwd)
export PATH="$(brew --prefix openssl@3)/bin:$PATH" # the one of macOS cannot sign with this kind of key
WORK=$(cd "$(mktemp -d)" && pwd -P); SERVER=http://127.0.0.1:8123/
mkdir -p "$WORK/make" "$WORK/srv" "$WORK/new" "$WORK/Apps"
version() { /usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$1/Contents/Info.plist"; }

(cd "$WORK/make" && qmake "$HERE/updatetest.pro" && make -j4) > "$WORK/make.log" 2>&1 || { tail -40 "$WORK/make.log"; exit 1; }

# Installed: the version just built. Offered: the same, called 99.0.0
ditto "$APP" "$WORK/Apps/Blackglass.app"
ditto -c -k --keepParent "$APP" "$WORK/srv/otherversion.zip"
ditto "$APP" "$WORK/new/Blackglass.app"
/usr/libexec/PlistBuddy -c 'Set :CFBundleShortVersionString 99.0.0' "$WORK/new/Blackglass.app/Contents/Info.plist"
codesign --force --deep --sign - "$WORK/new/Blackglass.app"
ditto -c -k --keepParent "$WORK/new/Blackglass.app" "$WORK/srv/good.zip"
/usr/libexec/PlistBuddy -c 'Set :CFBundleDisplayName Other' "$WORK/new/Blackglass.app/Contents/Info.plist"
ditto -c -k --keepParent "$WORK/new/Blackglass.app" "$WORK/srv/broken.zip"

ln -s "$HERE/../../libs/mac/lib" "$WORK/Frameworks" # where the program looks for OpenSSL

KEY=$(bash "$HERE/feeds.sh" "$WORK/srv" "$SERVER" 2> "$WORK/feeds.log") || { cat "$WORK/feeds.log"; exit 1; }
(cd "$WORK/srv" && exec python3 -m http.server 8123 --bind 127.0.0.1 > /dev/null 2>&1) & WEB=$!
trap 'kill $WEB 2>/dev/null || true' EXIT
# Its first start is slow on Mac
for _ in $(seq 60); do curl -sf -o /dev/null "${SERVER}good.json" && break; sleep 1; done

INSTALLED="$WORK/Apps/Blackglass.app"
echo "Before: $(version "$INSTALLED")"
defaults write io.github.imperialcrise.blackglass.Blackglass updatetest -string kept
"$WORK/make/updatetest" "$SERVER" "$KEY" "$INSTALLED"

echo "After: $(version "$INSTALLED")"
test "$(version "$INSTALLED")" = 99.0.0
codesign --verify --deep --strict "$INSTALLED"
test "$(defaults read io.github.imperialcrise.blackglass.Blackglass updatetest)" = kept
defaults delete io.github.imperialcrise.blackglass.Blackglass updatetest
ls -d "$HOME"/.Trash/Blackglass*.app || echo "Trash not readable from here"

# The new one opens by itself once the old one has quit
for _ in $(seq 30); do
    PID=$(pgrep -f "$INSTALLED/Contents/MacOS/Blackglass" || true)
    if [ -n "$PID" ]; then echo "Opened again by itself"; sleep 3; screencapture -x build/updated.png || true; kill $PID; exit 0; fi
    sleep 1
done
echo "The new version did not open"; exit 1
