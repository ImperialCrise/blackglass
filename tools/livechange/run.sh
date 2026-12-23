#!/bin/bash
# Checks that a connection can be closed and opened again at once, as when the bitrate changes
cd "$(dirname "$0")/../../moonlight-common-c/moonlight-common-c" || exit 1
B=${OUT:-$(mktemp -d)}
FLAGS="-g -O1 -std=gnu11 -D_GNU_SOURCE -DHAS_SOCKLEN_T -DHAS_FCNTL -DHAS_POLL -DHAS_MSGHDR_FLAGS -DHAS_INET_PTON -DHAS_INET_NTOP -DHAS_GETADDRINFO -DHAS_GETNAMEINFO -Isrc -Ienet/include -Inanors -Inanors/deps -Inanors/deps/obl $CHECK"
LIB="$(ls src/*.c | grep -v Pairing) nanors/rs.c nanors/deps/obl/oblas_common.c nanors/deps/obl/oblas_lite.c $(ls enet/*.c | grep -v win32)"
mkdir -p $B/o; for f in $LIB; do echo "$f"; done | xargs -P 8 -I{} sh -c "gcc -w $FLAGS -c {} -o $B/o/\$(echo {} | tr / _).o" || exit 1
for p in client pc; do gcc -w $FLAGS ../../tools/livechange/$p.c $B/o/*.o -o $B/$p -lcrypto -lssl -lpthread -lm || exit 1; done
$B/pc > $B/pc.txt 2>&1 & PC=$!; trap "kill $PC" EXIT; sleep 0.5
timeout 50 $B/client rtspenc://127.0.0.1:58010 3 > $B/client.txt 2>&1; R=$?
grep -E "^(==|!!|all|FAILED)" $B/client.txt; echo "-- PC"; cat $B/pc.txt; exit $R
