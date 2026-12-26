#!/bin/sh
# the performance keys, measured: tests/perf.txt in the simulator, then the WAVs checked
cd "$(dirname "$0")/.."
mkdir -p ../build/perf
./build/host/slopler_host tests/perf.txt ../build/perf || exit 1
python3 - <<'PY'
import wave, numpy as np, sys
def load(n):
    w = wave.open(f'../build/perf/out:{n}.wav'); x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, w.getnchannels())
    return x[:, 0].astype(float), w.getframerate()
bad = 0
x, sr = load('roll16')
period = int(sr * 60 / 96 / 4)                        # a 1/16 at 96 BPM (the firmware truncates too)
a, b = x[:len(x) - period], x[period:]
m = np.abs(a).max() + 1
err = np.abs(a - b)[2 * 64:].max() / m                 # (the seams are faded: their few samples differ a little)
rms = np.sqrt((x ** 2).mean())
print(f'roll 1/16: period {period}, repeat error {err:.3f} of the peak, rms {rms:.0f}')
if rms < 100 or np.mean(np.abs(a - b) < 0.02 * m) < 0.95: bad += 1; print('  FAIL: not a repeat of a 1/16')
x, sr = load('tape')
first, last = np.sqrt((x[:sr // 10] ** 2).mean()), np.sqrt((x[-sr // 5:] ** 2).mean())
print(f'tape stop: start rms {first:.0f}, the last 0.2 s rms {last:.0f}')
if not (first > 100 and last < 5): bad += 1; print('  FAIL: tape stop not silent at the end')
x, sr = load('reverse'); live, _ = load('live')
print(f'reverse: rms {np.sqrt((x ** 2).mean()):.0f}')
if np.sqrt((x ** 2).mean()) < 100: bad += 1; print('  FAIL: reverse silent')
print('perf: all passed' if not bad else f'perf: {bad} failed')
sys.exit(1 if bad else 0)
PY
