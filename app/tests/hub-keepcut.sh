#!/bin/sh
# a keep cut mid-download (WiFi lost, the hub gone): the part keeps playing the loop it had, whole, nothing committed
# over it, the flash store-safe. tools/hubsim.py --faults; tests/hub-keepcut.txt. Also: a browse that passes the demo
# entries on its way does not take them (they are taken only when the browse rests on one).
cd "$(dirname "$0")/.."
D=../build/hub-keepcut; rm -rf $D; mkdir -p $D
python3 ../tools/store_safe.py seed $D/seed.bin
echo '{"/api/loops/DrumA90xx/slk?bpm=9600&semis=0&max=16384&bars=1": "cut:8000", "/api/loops/DrumA90xx/slk?bpm=9600&semis=0&max=": "cut:30000"}' > $D/faults.json
python3 ../tools/hubsim.py --faults $D/faults.json --log $D/hub.jsonl > $D/hubsim.txt 2>&1 &
H=$!
i=0; until grep -q "hubsim on" $D/hubsim.txt 2>/dev/null; do sleep .2; i=$((i+1)); [ $i -gt 100 ] && break; done
PORT=$(sed -n 's/hubsim on //p' $D/hubsim.txt)
SLOPLER_HUB=127.0.0.1:$PORT ./build/host/slopler_host tests/hub-keepcut.txt $D > $D/log.txt 2>&1; rc=$?
kill $H
grep "^FAIL" $D/log.txt
grep -q '"fault": "cut:30000"' $D/hub.jsonl || { echo "keepcut: the cut keep was never asked"; exit 1; }
[ $rc = 0 ] || { echo "keepcut: the script failed: $D/log.txt"; exit 1; }
python3 ../tools/store_safe.py check $D/seed.bin $D/after.bin --host > $D/store-safe.txt || { cat $D/store-safe.txt; exit 1; }
echo "keepcut: the part kept its loop"
