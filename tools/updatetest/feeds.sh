#!/bin/bash
# Makes the fake updates of test.cpp in a new folder.
# Usage: feeds.sh <folder> <server address>. The folder holds good.zip and, on Mac, otherversion.zip and broken.zip.
# Prints the public key.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); D=$1; SERVER=$2
openssl genpkey -algorithm ED25519 -out "$D/key.pem" 2>/dev/null
openssl genpkey -algorithm ED25519 -out "$D/thief.pem" 2>/dev/null
printf '{"en":["First","Second"],"pt":["Um","Dois"]}' > "$D/notes.json"
export BLACKGLASS_UPDATE_KEY=$D/key.pem

# feed <list> <version> <archive described> <archive sent>
feed() { BLACKGLASS_UPDATE_URL=$SERVER$4 bash "$HERE/../updatefeed.sh" "$2" "$D/$3" "$D/notes.json" "$D/$1.json" >&2; }
content() { sed 's/.*"content":"\([^"]*\)".*/\1/' "$D/good.json" | openssl base64 -d -A; }
# The good list with something else in it, signed with the right key
rewrite() {
    content | sed "$2" > "$D/content"
    openssl pkeyutl -sign -rawin -inkey "$D/key.pem" -in "$D/content" -out "$D/signature"
    printf '{"content":"%s","signature":"%s"}' "$(openssl base64 -A -in "$D/content")" "$(openssl base64 -A -in "$D/signature")" > "$D/$1.json"
}

feed good 99.0.0 good.zip good.zip
feed same 1.1 good.zip good.zip
feed older 1.0.9 good.zip good.zip
feed gone 99.0.0 good.zip nothing.zip
rewrite elsewhere 's#"url":"[^"]*"#"url":"https://example.com/good.zip"#'
rewrite future 's#"system":"[^"]*"#"system":"99.0"#'
rewrite otherapp 's#"app":"[^"]*"#"app":"com.example.other"#'
BLACKGLASS_UPDATE_KEY=$D/thief.pem feed otherkey 99.0.0 good.zip good.zip
CHANGED=$(content | sed 's/99\.0\.0/98.0.0/' | openssl base64 -A)
sed "s#\"content\":\"[^\"]*\"#\"content\":\"$CHANGED\"#" "$D/good.json" > "$D/changed.json"
echo 'not json' > "$D/junk.json"
head -c 300000 /dev/zero | tr '\0' ' ' > "$D/huge.json"

SIZE=$(wc -c < "$D/good.zip" | tr -d ' ')
cp "$D/good.zip" "$D/altered.zip"
printf 'XYZ' | dd of="$D/altered.zip" bs=1 seek=$((SIZE / 2)) conv=notrunc 2>/dev/null
head -c $((SIZE - 100)) "$D/good.zip" > "$D/short.zip"
{ cat "$D/good.zip"; printf 'more'; } > "$D/long.zip"
for name in altered short long; do feed $name 99.0.0 good.zip $name.zip; done
for name in otherversion broken; do
    if [ -f "$D/$name.zip" ]; then feed $name 99.0.0 $name.zip $name.zip; fi
done
openssl pkey -in "$D/key.pem" -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n'
