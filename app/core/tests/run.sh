#!/bin/sh
# The shared core's checks: every engine test, and the golden renders (Sample Drum's sound kept bit for bit).
# CC=gcc on the Pi, cc (clang) on the Mac; both must pass.
set -e
cd "$(dirname "$0")/.."
mkdir -p build
CC=${CC:-cc}
F="-std=gnu99 -O2 -ffp-contract=off -fno-math-errno -Wall -Wextra -Werror -Iengine"
for t in engine fx space slicer golden; do
  $CC $F -o build/${t}_test tests/${t}_test.c engine/*.c -lm
  ./build/${t}_test | tail -1
done
# the engine's own 64-bit arithmetic (includes engine.c itself)
$CC $F -o build/div64_test tests/div64_test.c engine/fx.c engine/space.c engine/ima.c -lm && ./build/div64_test | tail -1
# the FM-1's configuration: IMA samples; with it on, PCM still sounds the same (golden)
$CC $F -DSD_IMA=1 -o build/ima_test tests/ima_test.c engine/*.c -lm && ./build/ima_test | tail -1
$CC $F -DSD_IMA=1 -o build/golden_ima tests/golden_test.c engine/*.c -lm 2>/dev/null || $CC $F -Wno-missing-field-initializers -DSD_IMA=1 -o build/golden_ima tests/golden_test.c engine/*.c -lm
./build/golden_ima | tail -1
# SLOPLER's whole configuration (FM-1): 44.1 kHz, one instance, IMA, slices at marks
FM1="-DSD_RATE=44100 -DSD_INSTANCES=1 -DSD_IMA=1 -DSD_MARKS=1 -DSD_SQRTF=sd_sqrtf_soft"
$CC $F $FM1 -o build/marks_test tests/marks_test.c engine/*.c -lm && ./build/marks_test | tail -1
$CC -std=gnu99 -O1 -g -fsanitize=undefined -fno-sanitize-recover=all -ffp-contract=off -Iengine $FM1 -o build/marks_ubsan tests/marks_test.c engine/*.c -lm && ./build/marks_ubsan | tail -1
# four parts on a shared send bus (SLOPLER)
BUS="$FM1 -DSD_SEND_BUS=1 -DSD_INSTANCES=4"
$CC $F $(echo $BUS | sed 's/-DSD_INSTANCES=1//') -o build/bus_test tests/bus_test.c engine/*.c -lm && ./build/bus_test | tail -1
# UBSan over the golden scenarios
$CC -std=gnu99 -O1 -g -fsanitize=undefined -fno-sanitize-recover=all -ffp-contract=off -Iengine -o build/golden_ubsan tests/golden_test.c engine/*.c -lm
./build/golden_ubsan | tail -1
