#!/bin/sh
# LINK over the WiFi, both ends real: this firmware's simulator and SLOPLER for the Brick (its test build, ../../Slopler-Brick),
# over UDP with a third of all packets lost. Every key must arrive once, and nothing may hang when the WiFi goes.
# Usage: air.sh [LOSS] [cable]: with cable, the cable is plugged in half way instead.
cd "$(dirname "$0")/../.."; B="${BRICK:-../Slopler-Brick}"; L="${1:-0.33}"; D=$(mktemp -d); P=$((20000 + $$ % 20000))
mkdir -p $D/brick/Samples $D/fm1; ln -s "$(cd $B && pwd)"/build/Samples/* $D/brick/Samples/
cat > $D/brick.txt <<X
wait 50
tap SELECT 2
expect hits0 >-1
expect undos 0
airserve $((P + 1)) 120
expect airon 0
expect airheld 0
expect fxon 0
expect hits0 40
expect airseq >88
expect playing 0
expect mute 1
X
python3 app/tests/air_relay.py $P $((P + 1)) $L & R=$!; trap 'kill $R 2>/dev/null; rm -rf "$D"' EXIT
"$B"/build/host-san/slopler $D/brick.txt $D/brick > $D/brick.log 2>&1 & S=$!
i=0; until grep -q serving $D/brick.log; do sleep .2; i=$((i + 1)); [ $i -gt 50 ] && break; done
{ cat <<X
wait 300
tap GLO
shot out:glo.png
tap SEL
wait 1500
expect link 1
wait 300
shot out:linked.png
tapkey b3
wait 1200
shot out:drums.png
tap SEQ
turn K1 1
wait 100
shot out:steps.png
tap SEQ
X
i=0; while [ $i -lt 40 ]; do echo "tapkey w$((i % 16)) 90"; echo "wait $((i % 5 * 15))"; i=$((i + 1)); done
cat <<X
tap EDIT
wait 120
tap EDIT
wait 120
tap EDIT
turn K1 -6
wait 400
key b9 down 99
key b7 down 99
wait 200
expect held_out 2
wait 1200
key b9 up
key b7 up
# a computer on the USB, to charge from: its MIDI is nothing to us, the WiFi plays on
usb plug
wait 200
midi F8 00 00
midi 90 30 64
midi BF 01 40
wait 200
expect link 1
expect hits_all 0
X
if [ "$2" = cable ]; then cat <<X
# the Brick's own cable, half way: that is the way from now on
midi BF 01 0A
midi BF 02 2D
midi BF 03 0B
midi BF 04 0A
midi BF 05 14
midi BF 06 00
midi BF 07 02
expect link 1
midi BF 08 00
wait 60
midi FE 00 00
expect link 1
expect bpm 130
tapkey b1
midi FE 00 00
tapkey w0 90
midi FE 00 00
expect_out USB 91 24 5A
wait 700
expect link 1
wait 1800
expect link 0
X
else cat <<X
key b9 down 99
key b7 down 99
wait 300
tap ENV
wait 4500
expect link 0
expect held_out 0
X
fi
} > $D/fm1.txt
SLOPLER_AIR_PORT=$P app/build/host/slopler_host $D/fm1.txt $D/fm1 > $D/fm1.log 2>&1; f=$?
wait $S; s=$?; grep -E "FAIL|rror" $D/fm1.log; grep -v serving $D/brick.log | sed "s,$D/,,"; for q in $D/fm1/*.png; do cp "$q" "app/build/air-${q##*:}"; done 2>/dev/null
[ $f = 0 ] && [ $s = 0 ] && echo "air: PASS (loss $L) $2" || { echo "air: FAILED"; exit 1; }
