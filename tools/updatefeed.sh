#!/bin/bash
# Tells the apps already installed that a new version is out, once its release is on GitHub.
# Usage: updatefeed.sh <version> <Blackglass.zip> <notes.json> <output file>
# notes.json: {"en": ["…"], "fr": ["…"]}. The key stays on this computer: without it, nobody can send an update.
set -euo pipefail
VERSION=$1; ZIP=$2; NOTES=$3; OUT=$4; KEY=${BLACKGLASS_UPDATE_KEY:-$HOME/.blackglass/updates.pem}
URL=${BLACKGLASS_UPDATE_URL:-https://github.com/ImperialCrise/blackglass/releases/download/v$VERSION/Blackglass.zip}
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
SHA=$(openssl dgst -sha256 -r "$ZIP" | cut -d' ' -f1); SIZE=$(wc -c < "$ZIP" | tr -d ' ')
{ printf '{"app":"io.github.imperialcrise.blackglass","arch":"arm64","system":"13.0","version":"%s","url":"%s","size":%s,"sha256":"%s","notes":' "$VERSION" "$URL" "$SIZE" "$SHA"
  cat "$NOTES"; printf '}'; } > "$WORK/content"
openssl pkeyutl -sign -rawin -inkey "$KEY" -in "$WORK/content" -out "$WORK/signature"
openssl pkey -in "$KEY" -pubout -out "$WORK/public"
openssl pkeyutl -verify -rawin -pubin -inkey "$WORK/public" -in "$WORK/content" -sigfile "$WORK/signature" >/dev/null
mkdir -p "$(dirname "$OUT")"
printf '{"content":"%s","signature":"%s"}\n' "$(openssl base64 -A -in "$WORK/content")" "$(openssl base64 -A -in "$WORK/signature")" > "$OUT"
echo "Blackglass $VERSION, $SIZE bytes, $SHA"
