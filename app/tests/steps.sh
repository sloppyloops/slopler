#!/bin/sh
# LINK, what a held step, SELECT, ALGO, OCT and SAVE do on the Brick: both ends real, as in air.sh. Usage: steps.sh [LOSS]
cd "$(dirname "$0")/../.."; B="${BRICK:-../Slopler-Brick}"; L="${1:-0.33}"; D=$(mktemp -d); P=$((20000 + $$ % 20000))
mkdir -p $D/brick/Samples $D/fm1; ln -s "$(cd $B && pwd)"/build/Samples/* $D/brick/Samples/
cat > $D/brick.txt <<X
wait 50
tap SELECT 2
expect fr_h_4 9
expect fr_h_6 0
expect fr_h_7 0
airserve $((P + 1)) 40
expect airheld 0
expect fr_h_4 10
expect fr_r_65 2
expect fr_v_65 >60
expect fr_h_6 1
expect fr_h_7 1
expect nslices 8
expect fr_b_0 2
expect sy 0
X
python3 app/tests/air_relay.py $P $((P + 1)) $L & R=$!; trap 'kill $R 2>/dev/null; rm -rf "$D"' EXIT
"$B"/build/host-san/slopler $D/brick.txt $D/brick > $D/brick.log 2>&1 & S=$!
i=0; until grep -q serving $D/brick.log; do sleep .2; i=$((i + 1)); [ $i -gt 50 ] && break; done
cat > $D/fm1.txt <<X
wait 300
tap GLO
tap SEL
wait 1500
expect link 1
# a hat put down and held: K2 makes it a roll; let go, it stays
tapkey b3
tap SEQ
wait 100
shot out:hats.png
key w1 down 90
wait 200
turn K2 1
wait 250
shot out:held.png
key w1 up
wait 200
# put down and tapped away
tapkey w3
wait 200
tapkey w3
wait 200
# percussion, two further; the tune has steps too
turn ALGO 1
turn ALGO 1
wait 60
tapkey w2
wait 200
tapkey b0
tapkey w5
wait 200
shot out:tune-steps.png
tap SEQ
# bigger slices on the keys; a bar more
tapkey b2
tap OCT+
wait 400
shot out:size.png
press SAVE
tap OCT+
release SAVE
wait 500
shot out:bars.png
X
SLOPLER_AIR_PORT=$P app/build/host/slopler_host $D/fm1.txt $D/fm1 > $D/fm1.log 2>&1; f=$?
wait $S; s=$?; grep -E "FAIL|rror" $D/fm1.log; grep -v serving $D/brick.log | sed "s,$D/,,"; for q in $D/fm1/*.png; do cp "$q" "app/build/steps-${q##*:}"; done 2>/dev/null
[ $f = 0 ] && [ $s = 0 ] && echo "steps: PASS (loss $L) $2" || { echo "steps: FAILED"; exit 1; }
