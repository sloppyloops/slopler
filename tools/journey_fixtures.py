#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""journey_fixtures: the kits and the server folder the user-journey tests use (app/tests/journeys), synthesised
here (numpy, no audio files, no ffmpeg), packed with tools/sdpack.py. Deterministic: the same bytes every run.

  journey_fixtures.py OUTDIR          (run_journeys.sh: build/journeys/fixtures)

OUTDIR gets:
  a.slk      "JRNY-A": 3 samples (LOOP 16 equal slices, TONE, NOISE), ~60 KB: bank A
  b.slk      "JRNY-B": 1 sample (8 slices), ~40 KB: bank B
  eight.slk  "JRNY-8": 8 samples (the most a kit holds), 4 slices each: sample cycling
  big.slk    "JRNY-BIG": one sample of ~13 s, > 128 KB: bank A running on into bank B
  bad.slk    a.slk with one byte flipped past its header (the CRC refuses it)
  serve/     slopler-serve's folder: NETA/, NETB/ (folders), NETBIG/ (> 128 KB), NETHIT.wav (a file kit): 4 kits
"""
import os
import shutil
import subprocess
import sys
import wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
RATE = 22050


def wav(path, x, rate=RATE):
    pcm = np.clip(np.round(x * 32767.0), -32768, 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())


def loop(seconds, hits, seed):
    """a loop of `hits` evenly spaced decaying hits, each its own pitch (slices that sound different)"""
    rng = np.random.default_rng(seed)
    n = int(seconds * RATE)
    out = np.zeros(n)
    step = n // hits
    for i in range(hits):
        t = np.arange(step) / RATE
        f = 80.0 * (1.0 + i * 0.37)
        out[i * step:(i + 1) * step] = (0.6 * np.sin(2 * np.pi * f * t) + 0.2 * rng.standard_normal(step) * np.exp(-t * 40)) * np.exp(-t * 6)
    return out


def tone(seconds, f):
    t = np.arange(int(seconds * RATE)) / RATE
    return 0.5 * np.sin(2 * np.pi * f * t) * np.minimum(1.0, t * 100) * np.minimum(1.0, (seconds - t) * 20)


def noise(seconds, seed):
    rng = np.random.default_rng(seed)
    t = np.arange(int(seconds * RATE)) / RATE
    return 0.4 * rng.standard_normal(len(t)) * np.exp(-t * 3)


def pack(out, files, name, slices):
    subprocess.run([sys.executable, os.path.join(HERE, "sdpack.py"), out, *files, "--name", name, "--slices", str(slices)],
                   check=True, stdout=subprocess.DEVNULL)


def main(argv):
    if len(argv) != 2:
        raise SystemExit(__doc__)
    out = os.path.abspath(argv[1])
    src = os.path.join(out, "src")
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(src)

    def w(name, x):
        p = os.path.join(src, name)
        wav(p, x)
        return p
    pack(os.path.join(out, "a.slk"), [w("loop.wav", loop(2.4, 16, 1)), w("tone.wav", tone(1.0, 220.0)),
                                      w("noise.wav", noise(1.0, 2))], "JRNY-A", 16)
    pack(os.path.join(out, "b.slk"), [w("bloop.wav", loop(3.0, 8, 3))], "JRNY-B", 8)
    pack(os.path.join(out, "eight.slk"), [w(f"s{i}.wav", loop(0.5, 4, 10 + i)) for i in range(8)], "JRNY-8", 4)
    pack(os.path.join(out, "big.slk"), [w("long.wav", loop(13.0, 16, 4))], "JRNY-BIG", 16)
    kit = bytearray(open(os.path.join(out, "a.slk"), "rb").read())
    kit[0x1800] ^= 0xFF                      # a byte of the first sample's data: the CRC refuses the kit
    open(os.path.join(out, "bad.slk"), "wb").write(kit)
    for k, x in (("NETA", loop(1.0, 8, 20)), ("NETB", tone(1.5, 330.0)), ("NETBIG", loop(13.0, 16, 21))):
        os.makedirs(os.path.join(out, "serve", k))
        wav(os.path.join(out, "serve", k, k.lower() + ".wav"), x)
    wav(os.path.join(out, "serve", "NETHIT.wav"), noise(0.3, 22))
    for f in ("a", "b", "eight", "big"):
        p = os.path.join(out, f + ".slk")
        print(f"{p}: {os.path.getsize(p)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
