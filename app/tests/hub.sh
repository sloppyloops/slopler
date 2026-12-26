#!/bin/sh
# the loop hub in the host simulator: tools/hubsim.py (the contract's two routes, signed with the dev key) on a local
# port, SLOPLER_HUB pointing at it, tests/hub.txt from a seeded image; then the requests checked (tempo, key: semis) and
# the flash checked store-safe (tools/store_safe.py). Then the faults: tests/hub-faults.sh.
# HUBAPI=path/to/opengroove/hub-api (with its node_modules): the same against hub-api's REAL device routes
# (tools/e2e/hubapi_serve.mts: the PR's code with the same fixture loops), requests read from its own log instead.
cd "$(dirname "$0")/.."
O=../build/hub${HUBAPI:+api}; mkdir -p $O; rm -f $O/hub.jsonl
python3 ../tools/store_safe.py seed $O/seed.bin || exit 1
if [ -n "$HUBAPI" ]; then
    cp ../tools/e2e/hubapi_serve.mts "$HUBAPI/.e2e-serve.mts"
    (cd "$HUBAPI" && DEV_SEED=$(sed -n 's/^seed //p' "$OLDPWD/../tools/hubkey-dev.txt") HUBAPI_LOG="$OLDPWD/$O/hub.jsonl" exec npx tsx ./.e2e-serve.mts) > $O/hubsim.txt 2>&1 &
    H=$!
    PAT="hubapi on"
else
    python3 ../tools/hubsim.py --log $O/hub.jsonl > $O/hubsim.txt 2>&1 &
    H=$!
    PAT="hubsim on"
fi
i=0; until grep -q "$PAT" $O/hubsim.txt 2>/dev/null; do sleep .2; i=$((i+1)); [ $i -gt 150 ] && break; done
PORT=$(sed -n "s/$PAT //p" $O/hubsim.txt)
SLOPLER_HUB=127.0.0.1:$PORT ./build/host/slopler_host tests/hub.txt $O > $O/log.txt 2>&1; rc=$?
kill $H; pkill -f "$O/hub.jsonl" 2>/dev/null
grep "^FAIL" $O/log.txt
[ $rc = 0 ] || { echo "hub: the script failed (rc $rc): $O/log.txt"; exit 1; }
python3 - $O <<'P' || exit 1
import json, sys
o = sys.argv[1]
r = [json.loads(l) for l in open(o + '/hub.jsonl')]
slk = [x for x in r if '/slk' in x['path'] and x['code'] == 200]
bad = []
def has(s): return any(s in x['path'] for x in slk)
if not has('/api/loops/PadC100xx/slk?bpm=9600&semis=3&'): bad.append('PadC100xx not asked at 96 BPM, +3 (C major onto C phrygian: its relative major)')
if not has('/api/loops/BassAm120/slk?bpm=12000&semis=3&'): bad.append('BassAm120 not asked at 120, +3 (A minor onto C minor)')
if not has('/api/loops/HatsX128x/slk?bpm=9600&semis=0&'): bad.append('HatsX128x (atonal) not asked at 96 with semis 0')
if not any('/api/loops/LongD100x/slk' in x['path'] and '&bars=2' in x['path'] and 'max=16384' not in x['path'] for x in slk): bad.append('LongD100x not asked again for fewer bars after the 413')
if not any(x['path'].startswith('/api/loops/device?bpm=12000&') for x in r): bad.append('no list at 120 BPM after the tempo changed')
print('hub: requests', len(r), '(slk 200:', len(slk), ')'); [print('  FAIL', b) for b in bad]
sys.exit(1 if bad else 0)
P
python3 ../tools/store_safe.py check $O/seed.bin $O/after.bin --json $O/store-safe.json --host > $O/store-safe.txt || { cat $O/store-safe.txt; echo "hub: NOT store-safe"; exit 1; }
echo "hub: all passed (store-safe: $(python3 -c "import json;d=json.load(open('$O/store-safe.json'));print(d['by_region'])"))"
