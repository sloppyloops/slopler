#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""net_fixtures: the folder app/tests/net.sh serves (build/serve), synthesised (numpy, deterministic), so the
network test runs on any machine (it used to need the Mac's own sample folder).

  net_fixtures.py OUTDIR

The order is what tests/net.txt counts on (the server lists the folder's files by name, then the sub-folders'):
  entry 0  A-NEBUL0.wav  an 11 s pad: fits the pool alone (~121 KB), clipped beside the other parts
  entry 1  B-LOOP.wav    a 2 s loop of 8 hits
  entry 2  C-THAVIL.wav  a 0.3 s hit (a small kit)
  entry 3  D-TONE.wav, entry 4 E-NOISE.wav
  KIT/     four files: GLOBAL's kit (the four parts)
"""
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from journey_fixtures import loop, noise, tone, wav  # noqa: E402

import numpy as np  # noqa: E402


def pad(seconds, seed):
    rng = np.random.default_rng(seed)
    t = np.arange(int(seconds * 22050)) / 22050
    x = sum(0.15 * np.sin(2 * np.pi * f * t + rng.uniform(0, 6)) for f in (110, 165, 220, 277))
    return x + 0.05 * rng.standard_normal(len(t))


def main(argv):
    if len(argv) != 2:
        raise SystemExit(__doc__)
    out = os.path.abspath(argv[1])
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(os.path.join(out, "KIT"))
    wav(os.path.join(out, "A-NEBUL0.wav"), pad(11.0, 1))
    wav(os.path.join(out, "B-LOOP.wav"), loop(2.0, 8, 2))
    wav(os.path.join(out, "C-THAVIL.wav"), noise(0.3, 3))
    wav(os.path.join(out, "D-TONE.wav"), tone(1.0, 220.0))
    wav(os.path.join(out, "E-NOISE.wav"), noise(0.8, 4))
    for i in range(4):
        wav(os.path.join(out, "KIT", f"k{i}.wav"), loop(1.0, 4, 10 + i))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
