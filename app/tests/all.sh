#!/bin/sh
# every host-side test of SLOPLER, in one go (the simulator built first: cd base && python3 tools/build.py ../app --host).
# OLD=path/to/an/old/slopler_host also runs tests/legacy.sh (the move out of the keep slot). Exit 1 on any failure.
cd "$(dirname "$0")/.."
mkdir -p build ../build/all; f=0
t() { printf "%-28s" "$1"; shift; if "$@" > ../build/all/last.txt 2>&1; then echo ok; else echo FAIL; tail -5 ../build/all/last.txt; f=$((f+1)); fi; }
t "core (sdcore)" sh -c "cd core/tests && sh run.sh"
t "crypto (sha, ed25519)" sh -c "cc -O2 -o build/crypto_test tests/c/crypto_test.c && build/crypto_test"
t "tcp + dns (the FM-1's own)" sh -c "cc -O2 -Wno-unused-function -o build/tcp_test tests/c/tcp_test.c && build/tcp_test"
for s in smoke tempo tour pattern melody link; do t "script $s" ./build/host/slopler_host tests/$s.txt ../build/all; done
t "perf keys" sh tests/perf.sh
t "heartbeat (USB driver)" sh tests/heartbeat.sh
t "loop hub (store-safe)" sh tests/hub.sh
t "loop hub faults" sh tests/hub-faults.sh
t "loop hub keep cut" sh tests/hub-keepcut.sh
[ -n "$OLD" ] && t "legacy layout moved" sh tests/legacy.sh "$OLD"
[ $f = 0 ] && echo "all: passed" || { echo "all: $f FAILED"; exit 1; }
