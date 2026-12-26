#!/bin/sh
# the move out of the keep slot: OLD (a host build of the layout before 25-12, e.g. a worktree of dawless-wip-2512)
# saves a project, tracks and a pool sample; this build reads them, keeps them at their new place, and leaves every
# byte of the keep slot B as it was. Usage: legacy.sh OLD_HOST_BINARY
cd "$(dirname "$0")/.."
OLD="$1"; O=../build/legacy; mkdir -p $O
[ -x "$OLD" ] || { echo "legacy: give the old build's host simulator"; exit 2; }
[ -d ../build/serve ] || python3 ../tools/legacy/net_fixtures.py ../build/serve || exit 1
log=../build/legacy-serve.log
python3 ../tools/legacy/slopler_serve.py ../build/serve --pace 100000 > $log 2>&1 &
srv=$!
i=0
until grep -q "kits on UDP\|entries on UDP\|slopler-serve '" $log 2>/dev/null; do sleep 1; i=$((i+1)); [ $i -gt 300 ] && break; done
"$OLD" tests/legacy-old.txt $O > $O/old.txt 2>&1; r1=$?
kill $srv
./build/host/slopler_host tests/legacy.txt $O > $O/new.txt 2>&1; r2=$?
grep "^FAIL" $O/old.txt $O/new.txt
[ $r1 = 0 ] && [ $r2 = 0 ] || { echo "legacy: a script failed ($r1 $r2)"; exit 1; }
python3 - $O <<'P' || exit 1
import sys
o = sys.argv[1]
a, b = open(o + '/legacy.bin', 'rb').read(), open(o + '/migrated.bin', 'rb').read()
same = a[0xBD000:0xD9000] == b[0xBD000:0xD9000]
ch = [hex(s) for s in range(0x97000, 0xFE000, 4096) if a[s:s + 4096] != b[s:s + 4096]]
print('legacy: keep slot B byte-identical after the move:', same, '; sectors the new build wrote:', ch)
sys.exit(0 if same else 1)
P
echo "legacy: moved, the keep slot untouched"
