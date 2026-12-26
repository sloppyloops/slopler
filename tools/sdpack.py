#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""sdpack: audio files -> a SLOPLER kit (docs/KIT.md).

  sdpack.py OUT.slk FILE [FILE ...]      up to 8 samples (any format ffmpeg reads; WAV without it)
  sdpack.py OUT.slk --demo               the built-in demo kit: a break and a stab, synthesised here
options:
  --name NAME          the kit's name (default: the first file's)
  --rate HZ            the samples' rate (default 22050; 11025..44100)
  --slices auto|N|Ns   auto: at onsets (up to 16); N: N equal parts; Ns: N parts, each cut moved to the
                       strongest onset near it (a loop's grid, tightened)
  --bpm BPM            the kit's tempo (a loop's), shown and used by the FM-1's sync
  --c NAME             also write OUT.h: the kit as a C array called NAME (the firmware's demo)
  --info               print what is inside (also: sdpack.py --info KIT.slk)

Needs numpy; ffmpeg for anything but WAV. The ADPCM encoder picks, for each sample, the nibble that
lands nearest (the same steps as sdcore's engine/ima.h, which decodes it bit for bit).
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import wave
import zlib

import numpy as np

HEADER = 1024
ENTRY = 120
MAX_SAMPLES = 8
MAX_SLICES = 16
BLOCK = 128
OVERVIEW = 240

STEPS = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
         97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
         724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
         4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
         18500, 20350, 22385, 24623, 27086, 29794, 32767]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8]


# ---------------------------------------------------------------------------------------- ADPCM ---
def _deltas():
    """per step index, the 16 nibbles' signed changes (the decoder's d with its sign)"""
    out = []
    for s in STEPS:
        row = []
        for n in range(16):
            d = s >> 3
            if n & 4: d += s
            if n & 2: d += s >> 1
            if n & 1: d += s >> 2
            row.append(-d if n & 8 else d)
        out.append(row)
    return out


DELTAS = _deltas()


def ima_encode(x):
    """int16 samples -> (nibbles bytes, checkpoints bytes, decoded int16 array)"""
    n = len(x)
    nib = bytearray((n + 1) // 2)
    ck = bytearray(4 * ((n + BLOCK - 1) // BLOCK))
    dec = np.empty(n, dtype=np.int16)
    pred, index = 0, 0
    xs = x.tolist()
    for i in range(n):
        if i % BLOCK == 0:
            struct.pack_into("<hBB", ck, 4 * (i // BLOCK), pred, index, 0)
        target = xs[i]
        row = DELTAS[index]
        best, bestd = 0, 1 << 30
        for code in range(16):
            p = pred + row[code]
            p = -32768 if p < -32768 else 32767 if p > 32767 else p
            d = p - target
            if d < 0: d = -d
            if d < bestd:
                best, bestd = code, d
                if d == 0: break
        p = pred + row[best]
        pred = -32768 if p < -32768 else 32767 if p > 32767 else p
        index += INDEX[best]
        index = 0 if index < 0 else 88 if index > 88 else index
        nib[i >> 1] |= best << (4 * (i & 1))
        dec[i] = pred
    return bytes(nib), bytes(ck), dec


def ima_decode(nib, ck, n, start=0):
    """the reference decoder (tests): samples start .. n from the checkpoint of start's block"""
    b = start // BLOCK
    pred, index, _ = struct.unpack_from("<hBB", ck, 4 * b)
    out = []
    for i in range(b * BLOCK, n):
        code = nib[i >> 1] >> (4 * (i & 1)) & 15
        p = pred + DELTAS[index][code]
        pred = -32768 if p < -32768 else 32767 if p > 32767 else p
        index = min(88, max(0, index + INDEX[code]))
        if i >= start:
            out.append(pred)
    return np.array(out, dtype=np.int16)


# ---------------------------------------------------------------------------------------- audio ---
def read_audio(path, rate):
    """mono float32 at rate"""
    if shutil.which("ffmpeg"):
        r = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-ac", "1", "-ar", str(rate), "-f", "f32le", "-"],
                           capture_output=True)
        if r.returncode != 0:
            raise SystemExit(f"sdpack: ffmpeg could not read {path}: {r.stderr.decode(errors='replace').strip()}")
        return np.frombuffer(r.stdout, dtype=np.float32).copy()
    with wave.open(path, "rb") as w:
        ch, width, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 2:
        a = np.frombuffer(raw, dtype="<i2").astype(np.float32) / 32768.0
    elif width == 3:
        b = np.frombuffer(raw, dtype=np.uint8).reshape(-1, 3)
        v = (b[:, 0].astype(np.int32) | b[:, 1].astype(np.int32) << 8 | b[:, 2].astype(np.int32) << 16)
        a = (np.where(v >= 1 << 23, v - (1 << 24), v)).astype(np.float32) / 8388608.0
    elif width == 4:
        a = np.frombuffer(raw, dtype="<i4").astype(np.float32) / 2147483648.0
    elif width == 1:
        a = (np.frombuffer(raw, dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
    else:
        raise SystemExit(f"sdpack: {path}: {width * 8}-bit WAV (install ffmpeg)")
    a = a.reshape(-1, ch).mean(axis=1)
    return resample(a, sr, rate)


def resample(a, src, dst):
    """windowed-sinc resampling (no ffmpeg): good enough for drums at these rates"""
    if src == dst or len(a) == 0:
        return a.astype(np.float32)
    n_out = int(len(a) * dst / src)
    t = np.arange(n_out) * (src / dst)
    cutoff = min(1.0, dst / src) * 0.95
    taps = 16
    i0 = np.floor(t).astype(np.int64)
    out = np.zeros(n_out, dtype=np.float64)
    for k in range(-taps + 1, taps + 1):
        idx = i0 + k
        ok = (idx >= 0) & (idx < len(a))
        x = t - idx
        w = cutoff * np.sinc(cutoff * x) * (0.5 + 0.5 * np.cos(np.pi * x / taps))
        out[ok] += a[idx[ok]] * w[ok]
    return out.astype(np.float32)


def tidy(a, rate):
    """silence trimmed (-60 dB at the ends, 2 ms kept before the first sound), peak at -1 dBFS"""
    if len(a) == 0:
        return a
    loud = np.nonzero(np.abs(a) > 0.001 * max(1e-9, float(np.max(np.abs(a)))))[0]
    if len(loud):
        a = a[max(0, loud[0] - rate // 500): loud[-1] + 1]
    peak = float(np.max(np.abs(a))) if len(a) else 0.0
    if peak > 0:
        a = a * (0.891 / peak)
    return a


# --------------------------------------------------------------------------------------- slices ---
def onset_strength(a, rate):
    """spectral flux, one value per hop (~5.8 ms at 22.05 kHz), and the hop"""
    hop = max(64, rate // 172)
    win = 4 * hop
    if len(a) < win:
        return np.zeros(1), hop
    w = np.hanning(win).astype(np.float32)
    frames = np.lib.stride_tricks.sliding_window_view(np.pad(a, (win // 2, win)), win)[::hop]
    mag = np.log1p(100.0 * np.abs(np.fft.rfft(frames * w, axis=1)))
    flux = np.maximum(0.0, np.diff(mag, axis=0, prepend=mag[:1])).sum(axis=1)
    return flux, hop


def onsets(a, rate, most=MAX_SLICES):
    """sample indices where hits begin (the first is 0), the strongest `most`"""
    flux, hop = onset_strength(a, rate)
    if len(flux) < 3:
        return [0]
    k = max(3, int(0.15 * rate / hop))                      # adaptive threshold over ~150 ms
    pad = np.pad(flux, (k, k), mode="edge")
    med = np.array([np.median(pad[i:i + 2 * k + 1]) for i in range(len(flux))])
    thr = med + 0.1 * float(np.max(flux))
    gap = max(1, int(0.06 * rate / hop))                    # hits at least 60 ms apart
    peaks = []
    for i in range(1, len(flux) - 1):
        if flux[i] > thr[i] and flux[i] >= flux[i - 1] and flux[i] >= flux[i + 1]:
            if peaks and i - peaks[-1][0] < gap:
                if flux[i] > peaks[-1][1]:
                    peaks[-1] = (i, flux[i])
                continue
            peaks.append((i, float(flux[i])))
    strongest = sorted(peaks, key=lambda p: -p[1])[:most - 1]
    out = [0]
    for i, _ in sorted(strongest):
        s = refine(a, max(0, i * hop - 3 * hop), rate)
        s = settle(a, s, rate)
        if s - out[-1] > int(0.03 * rate):
            out.append(s)
    return out


def refine(a, s, rate):
    """a cut from the flux (which fires as the attack enters its window, up to ~20 ms early) moved to
    where the sound actually rises: the first sample within 30 ms over a quarter of that stretch's
    peak, then 2 ms back (the attack whole)"""
    seg = np.abs(a[s:s + rate * 30 // 1000])
    if len(seg) == 0:
        return s
    over = np.nonzero(seg >= 0.25 * float(seg.max()))[0]
    at = s + (int(over[0]) if len(over) else 0)
    return max(0, at - rate // 500)


def settle(a, s, rate):
    """a cut moved back to the quietest spot within 3 ms before it (no click at the slice's start)"""
    lo = max(0, s - rate * 3 // 1000)
    seg = np.abs(a[lo:s + 1])
    return lo + int(np.argmin(seg)) if len(seg) else s


def slices_for(a, rate, spec):
    n = len(a)
    if spec == "auto":
        m = onsets(a, rate)
        return m if len(m) >= 2 else [0]
    snap = spec.endswith("s")
    count = int(spec[:-1] if snap else spec)
    if count < 2:
        return [0]
    count = min(count, MAX_SLICES)
    grid = [n * k // count for k in range(count)]
    if snap:                                                # each line to the strongest onset within 1/3 slice
        flux, hop = onset_strength(a, rate)
        reach = n // count // 3
        for k in range(1, count):
            lo, hi = max(0, grid[k] - reach) // hop, min(n - 1, grid[k] + reach) // hop
            if hi > lo:
                j = lo + int(np.argmax(flux[lo:hi + 1]))
                grid[k] = settle(a, refine(a, max(0, j * hop - 3 * hop), rate), rate)
        grid = sorted(set(grid))
    return grid


# -------------------------------------------------------------------------------------- the kit ---
def overview(dec):
    out = bytearray(2 * OVERVIEW)
    n = len(dec)
    for c in range(OVERVIEW):
        seg = dec[c * n // OVERVIEW: max(c * n // OVERVIEW + 1, (c + 1) * n // OVERVIEW)]
        lo, hi = (int(seg.min()) >> 8, int(seg.max()) >> 8) if len(seg) else (0, 0)
        struct.pack_into("<bb", out, 2 * c, max(-128, min(127, lo)), max(-128, min(127, hi)))
    return bytes(out)


def build(samples, name, bpm):
    """samples: [{name, pcm(int16), rate, marks, root, loop}] -> kit bytes"""
    if not 1 <= len(samples) <= MAX_SAMPLES:
        raise SystemExit(f"sdpack: 1..{MAX_SAMPLES} samples, not {len(samples)}")
    data = bytearray()
    entries = []
    for s in samples:
        nib, ck, dec = ima_encode(s["pcm"])
        ov = overview(dec)

        def put(b):
            off = HEADER + len(data)
            data.extend(b)
            data.extend(b"\0" * (-len(data) % 4))
            return off
        o_nib, o_ck, o_ov = put(nib), put(ck), put(ov)
        marks = (s["marks"] + [0] * MAX_SLICES)[:MAX_SLICES]
        nsl = len(s["marks"]) if len(s["marks"]) >= 2 else 0
        e = struct.pack("<IIIII BBH 16I 16s I 12x", o_nib, len(dec), s["rate"], o_ck, o_ov, nsl, s["root"],
                        1 if s["loop"] else 0, *marks, s["name"].encode("ascii", "replace")[:16],
                        zlib.crc32(dec.astype("<i2").tobytes()))
        assert len(e) == ENTRY
        entries.append(e)
    total = HEADER + len(data)
    head = bytearray(HEADER)
    struct.pack_into("<4sHHII24sHBB", head, 0, b"SLK1", 1, HEADER, total, 0, name.encode("ascii", "replace")[:24],
                     int(round(bpm * 10)) if bpm else 0, len(samples), 0)
    for i, e in enumerate(entries):
        head[64 + i * ENTRY: 64 + (i + 1) * ENTRY] = e
    kit = head + data
    struct.pack_into("<I", kit, 12, zlib.crc32(bytes(kit[16:])))
    return bytes(kit)


def parse(kit):
    magic, ver, hsize, total, crc, name, bpm10, ns, flags = struct.unpack_from("<4sHHII24sHBB", kit, 0)
    if magic != b"SLK1" or ver != 1 or hsize != HEADER or total != len(kit):
        raise ValueError("not a SLK1 kit (or cut short)")
    if zlib.crc32(kit[16:]) != crc:
        raise ValueError("CRC does not match")
    out = {"name": name.rstrip(b"\0").decode(), "bpm": bpm10 / 10, "size": total, "samples": []}
    for i in range(ns):
        f = struct.unpack_from("<IIIII BBH 16I 16s I", kit, 64 + i * ENTRY)
        nsl = f[5]
        out["samples"].append({"name": f[24].rstrip(b"\0").decode(), "len": f[1], "rate": f[2],
                               "seconds": round(f[1] / f[2], 3), "slices": nsl, "root": f[6], "loop": bool(f[7] & 1),
                               "marks": list(f[8:8 + max(nsl, 1)]), "nib": f[0], "ckpt": f[3], "overview": f[4],
                               "pcm_crc": f[25]})
    return out


# ------------------------------------------------------------------------------------- the demo ---
def demo(rate):
    """an original two-bar break at 96 BPM and a minor-chord stab, synthesised (no one's recording)"""
    rng = np.random.default_rng(7)
    bpm = 96.0
    sixteenth = 60.0 / bpm / 4
    n = int(32 * sixteenth * rate)
    out = np.zeros(n + rate, dtype=np.float64)

    def kick(t):
        f = 45 + 110 * np.exp(-t * 28)
        return np.sin(2 * np.pi * np.cumsum(f) / rate) * np.exp(-t * 9) + 0.3 * np.exp(-t * 300) * rng.standard_normal(len(t))

    def snare(t):
        noise = rng.standard_normal(len(t))
        noise = np.convolve(noise, [0.5, 0, -0.5], mode="same")           # thinner: a band, not a hiss
        return 0.7 * noise * np.exp(-t * 18) + 0.5 * np.sin(2 * np.pi * 185 * t) * np.exp(-t * 30)

    def hat(t, open_=False):
        noise = np.diff(rng.standard_normal(len(t) + 1))
        return 0.25 * noise * np.exp(-t * (14 if open_ else 60))

    pattern = {"k": [0, 6, 10, 16, 19, 26], "s": [4, 12, 20, 28], "g": [7, 15, 23, 30], "h": list(range(0, 32, 2)), "o": [14, 30]}
    for kind, steps in pattern.items():
        for st in steps:
            at = int(st * sixteenth * rate)
            dur = int((0.6 if kind == "k" else 0.35 if kind in "so" else 0.09) * rate)
            t = np.arange(dur) / rate
            v = {"k": kick(t), "s": snare(t), "g": 0.35 * snare(t), "h": hat(t), "o": hat(t, True)}[kind]
            out[at:at + dur] += v
    brk = np.tanh(1.3 * out[:n])
    t = np.arange(int(0.9 * rate)) / rate                    # the stab: a minor chord, saws through a closing filter
    stab = np.zeros(len(t))
    for f in (220.0, 261.63, 329.63, 440.0):
        ph = (f * t) % 1.0
        stab += 2 * ph - 1
    lp, y, cut = 0.0, np.zeros(len(t)), 0.4 * np.exp(-t * 6) + 0.02
    for i in range(len(t)):
        lp += (stab[i] - lp) * cut[i]
        y[i] = lp
    stab = y * np.minimum(1, t * 200) * np.exp(-t * 3.5)
    return bpm, brk.astype(np.float32), stab.astype(np.float32)


def to_pcm(a):
    return np.clip(np.round(a * 32767.0), -32768, 32767).astype(np.int16)


def c_array(kit, name):
    lines = [f"/* {name}: a SLOPLER kit (tools/sdpack.py), {len(kit)} bytes. Generated: do not edit. */",
             "#include <stdint.h>",
             f"static const uint8_t {name}[{len(kit)}] __attribute__((aligned(4))) = {{"]
    for i in range(0, len(kit), 24):
        lines.append("    " + ", ".join(f"0x{b:02x}" for b in kit[i:i + 24]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("files", nargs="*")
    ap.add_argument("--demo", action="store_true")
    ap.add_argument("--name")
    ap.add_argument("--rate", type=int, default=22050)
    ap.add_argument("--slices", default="auto")
    ap.add_argument("--bpm", type=float, default=0.0)
    ap.add_argument("--c")
    ap.add_argument("--info", action="store_true")
    a = ap.parse_args(argv)
    if a.info and not a.files and not a.demo and os.path.exists(a.out):
        print(json.dumps(parse(open(a.out, "rb").read()), indent=1))
        return 0
    if not 11025 <= a.rate <= 44100:
        raise SystemExit("sdpack: --rate 11025..44100")
    samples = []
    if a.demo:
        bpm, brk, stab = demo(a.rate)
        brk, stab = tidy(brk, a.rate), tidy(stab, a.rate)
        samples.append({"name": "BREAK", "pcm": to_pcm(brk), "rate": a.rate, "marks": slices_for(brk, a.rate, a.slices),
                        "root": 60, "loop": True})
        samples.append({"name": "STAB", "pcm": to_pcm(stab), "rate": a.rate, "marks": [0], "root": 57, "loop": False})
        a.bpm = a.bpm or bpm
        name = a.name or "DEMO"
    else:
        if not a.files:
            raise SystemExit("sdpack: no files (or --demo)")
        for f in a.files:
            x = tidy(read_audio(f, a.rate), a.rate)
            if len(x) == 0:
                raise SystemExit(f"sdpack: {f}: no sound")
            base = os.path.splitext(os.path.basename(f))[0]
            samples.append({"name": base.upper()[:16], "pcm": to_pcm(x), "rate": a.rate,
                            "marks": slices_for(x, a.rate, a.slices), "root": 60, "loop": a.bpm > 0})
        name = a.name or os.path.splitext(os.path.basename(a.files[0]))[0].upper()
    kit = build(samples, name[:24], a.bpm)
    with open(a.out, "wb") as f:
        f.write(kit)
    if a.c:
        with open(os.path.splitext(a.out)[0] + ".h", "w") as f:
            f.write(c_array(kit, a.c))
    info = parse(kit)
    if a.info:
        print(json.dumps(info, indent=1))
    else:
        print(f"{a.out}: {info['name']}, {len(info['samples'])} samples, {len(kit)} bytes: " +
              ", ".join(f"{s['name']} {s['seconds']} s / {s['slices']} slices" for s in info["samples"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
