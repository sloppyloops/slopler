#!/bin/sh
# the loop hub's answers damaged on the way (plain HTTP): each one refused, nothing kept, no commit (no "SLK1" written in
# the pool), the flash store-safe. tools/hubsim.py --faults; tests/hub-fault.txt.
cd "$(dirname "$0")/.."
O=../build/hub-faults; mkdir -p $O
KEEP='/api/loops/PadC100xx/slk?bpm=9600&semis=3&max=139264'
fails=0
run() {   # NAME FAULTS_JSON NET_KITS_WANTED
    D=$O/$1; mkdir -p $D
    python3 ../tools/store_safe.py seed $D/seed.bin
    echo "$2" > $D/faults.json
    python3 ../tools/hubsim.py --faults $D/faults.json --log $D/hub.jsonl > $D/hubsim.txt 2>&1 &
    H=$!
    i=0; until grep -q "hubsim on" $D/hubsim.txt 2>/dev/null; do sleep .2; i=$((i+1)); [ $i -gt 100 ] && break; done
    PORT=$(sed -n 's/hubsim on //p' $D/hubsim.txt)
    { cat tests/hub-fault.txt; [ -n "$3" ] && echo "expect net_kits $3"; } > $D/script.txt
    SLOPLER_HUB=127.0.0.1:$PORT ./build/host/slopler_host $D/script.txt $D > $D/log.txt 2>&1; rc=$?
    kill $H
    python3 - $D <<'P'; r2=$?
import sys
d = sys.argv[1]
a, b = open(d + '/seed.bin', 'rb').read(), open(d + '/after.bin', 'rb').read()
commits = [hex(s) for s in range(0x97000, 0xB9000, 4096) if b[s:s + 4] == b'SLK1']
sys.exit(1 if commits else 0)
P
    python3 ../tools/store_safe.py check $D/seed.bin $D/after.bin --host > $D/store-safe.txt; r3=$?
    grep -vq '"fault": null' $D/hub.jsonl; r4=$?   # the damaged answer was really asked for (else the case proves nothing)
    if [ $rc = 0 ] && [ $r2 = 0 ] && [ $r3 = 0 ] && [ $r4 = 0 ]; then echo "  ok   $1"; else echo "FAIL  $1 (script $rc, commit $r2, store-safe $r3, fault asked $r4): $D"; grep "^FAIL" $D/log.txt; fails=$((fails+1)); fi
}
run body-bit-flipped "{\"$KEEP\": \"flip:3000\"}"
run kit-header-flipped "{\"$KEEP\": \"flip:44\"}"
run signature-bad "{\"$KEEP\": \"sig\"}"
run cut-short "{\"$KEEP\": \"cut:30000\"}"
run another-answer-replayed "{\"$KEEP\": \"replay:/api/loops/HatsX128x/slk?bpm=9600&semis=0&max=139264\"}"
run loop-gone "{\"/api/loops/PadC100xx/slk\": \"404\"}"
run index-tampered "{\"/api/loops/device\": \"flip:30\"}" 0
run no-hub "{\"/api/loops/device\": \"404\"}" 0
[ $fails = 0 ] && echo "hub-faults: all refused" || { echo "hub-faults: $fails FAILED"; exit 1; }
