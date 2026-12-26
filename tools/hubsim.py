#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""hubsim: the loop hub's two device routes exactly as docs/LOOPHUB.md says, on this machine, for SLOPLER's host
simulator and the emulator (SLOPLER_HUB=127.0.0.1:PORT). Its loops are synthesised here (numpy), so any tempo and key
is made exactly (the real hub time-stretches and transposes a recording; the bytes on the wire are the same shape).
Every answer is signed with the DEV key (tools/hubkey-dev.txt). EMULATOR / HOST ONLY: nothing published.

  hubsim.py [--port 0] [--faults FAULTS.json] [--log OUT.jsonl]     prints "hubsim on PORT" once it listens

FAULTS: {"<path prefix>": "flip:<byte>" | "cut:<bytes>" | "sig" | "404" | "stall" | "wrongbars" | "replay:<path>"}.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import numpy as np
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sdpack  # noqa: E402

SCALES = ["major", "minor", "dorian", "mixolydian", "phrygian", "harmonic", "pent-major", "pent-minor", "blues"]
SEED = bytes.fromhex(re.search(r"^seed (\w+)", open(os.path.join(HERE, "hubkey-dev.txt")).read(), re.M).group(1))
KEY = Ed25519PrivateKey.from_private_bytes(SEED)
RATES = (22050, 16000, 11025)

# the hub's public loops: id, name, own bpm, bars, key (255 atonal), scale index (255 none), roles, kind, created
LOOPS = [
    ("DrumA90xx", "DUSTY BREAK", 90.0, 2, 255, 255, 1, "drums", 6),
    ("BassAm120", "SUB BASS AM", 120.0, 4, 9, 1, 2, "bass", 5),
    ("PadC100xx", "GLASS PAD C", 100.0, 2, 0, 0, 8, "pad", 4),
    ("KeysEm96x", "RHODES EM", 96.0, 1, 4, 1, 4, "keys", 3),
    ("LongD100x", "LONG DRONE D", 100.0, 8, 2, 1, 8, "pad", 2),
    ("HatsX128x", "HATS 128", 128.0, 1, 255, 255, 1, "drums", 1),
]


def length(bars, bpm100, rate):
    return int(round(bars * 4 * 60 * 100 / bpm100 * rate))


def kit_size(n):
    """sdpack's kit of one sample of n samples: the header, the nibbles, the checkpoints, the overview (each 4-aligned)"""
    return 1024 + ((n + 1) // 2 + 3) // 4 * 4 + 4 * ((n + 127) // 128) + 480


def render(loop, bpm100, semis, rate, bars):
    """the loop at bpm100 / 100, transposed semis, `bars` bars: exactly length() samples, and its hits (slices)"""
    lid, name, own, lbars, key, scale, roles, kind, _ = loop
    n = length(bars, bpm100, rate)
    beat = 60.0 * 100 / bpm100 * rate
    t = np.arange(n) / rate
    rng = np.random.default_rng(abs(hash(lid)) % 2**32)
    x = np.zeros(n)
    hits = []
    ratio = 2 ** (semis / 12)
    if kind == "drums":
        step = beat / (4 if "HATS" in name else 2)
        for i in range(int(n / step)):
            a = int(round(i * step))
            hits.append(a)
            m = min(n - a, int(0.2 * rate))
            tt = np.arange(m) / rate
            f = 50 + 120 * np.exp(-tt * 30) if i % 4 == 0 else 180
            x[a:a + m] += (0.7 * np.sin(2 * np.pi * np.cumsum(np.full(m, f) if np.isscalar(f) else f) / rate) * (i % 4 == 0)
                           + 0.3 * rng.standard_normal(m)) * np.exp(-tt * (12 if i % 4 == 0 else 40))
    else:
        root = 440.0 * 2 ** ((key - 9) / 12) / 2 * ratio
        if kind == "bass":
            root /= 2
        notes = [0, 3, 7, 10] if scale in (1, 4, 5, 7) else [0, 4, 7, 11]
        per = beat if kind != "pad" else beat * 4
        for i in range(int(np.ceil(n / per))):
            a, b = int(round(i * per)), min(n, int(round((i + 1) * per)))
            hits.append(a)
            tt = np.arange(b - a) / rate
            f = root * 2 ** (notes[i % len(notes)] / 12)
            env = np.minimum(1, tt * 200) * (np.exp(-tt * 3) if kind != "pad" else 1.0) * np.minimum(1, (b - a - np.arange(b - a)) / 200)
            x[a:b] += 0.4 * env * (np.sin(2 * np.pi * f * tt) + 0.3 * np.sin(4 * np.pi * f * tt))
    pcm = np.clip(np.round(x * 32767 * 0.8), -32768, 32767).astype(np.int16)
    marks = [h for h in hits if h < n][:16]
    if len(marks) < 2:
        marks = [int(round(i * n / (2 * bars))) for i in range(2 * bars)][:16]
    return pcm, marks


def slk(loop, bpm100, semis, maxb, bars):
    """the signed body for /slk: (code, body bytes)"""
    lid, name, own, lbars, key, scale, roles, kind, _ = loop
    bars = bars or lbars
    if key == 255:
        semis = 0
    for rate in RATES:
        n = length(bars, bpm100, rate)
        est = kit_size(n)
        if est <= maxb:
            pcm, marks = render(loop, bpm100, semis, rate, bars)
            kit = bytearray(sdpack.build([{"name": name[:16], "pcm": pcm, "rate": rate, "marks": marks, "root": 60, "loop": True}],
                                         name[:24], bpm100 / 100))
            assert len(kit) == est, (len(kit), est)
            nkey = 255 if key == 255 else (key + semis) % 12
            kit[44:48] = bytes([bars, nkey, scale, 1])
            struct.pack_into("<I", kit, 48, bpm100)
            kit[52:64] = lid.encode()[:12].ljust(12, b"\0")
            struct.pack_into("<I", kit, 12, __import__("zlib").crc32(bytes(kit[16:])))
            return 200, bytes(kit)
    # nothing fits: the bars that would at the lowest rate
    fit = max([b for b in range(1, lbars + 1) if lbars % b == 0 and kit_size(length(b, bpm100, RATES[-1])) <= maxb], default=0)
    return 413, b"bars-that-fit=%d" % fit


def sign(binding, body):
    msg = b"SLS1\n" + binding.encode() + b"\n" + hashlib.sha256(body).hexdigest().encode()
    return body + b"SLS1" + struct.pack("<I", len(body)) + KEY.sign(msg)


MAJOR_FAMILY = {"major", "mixolydian", "pent-major"}


def key_rank(l, key, scale):
    """hub-api deviceIndex.ts keyRank: 0 in key (same family, or the relative root across families; atonal), 1 the
    same root in the other family, 2 another key"""
    if key == "x" or l[4] == 255:
        return 0
    qf = None if scale == "x" else ("major" if scale in MAJOR_FAMILY else "minor")
    mf = None if l[5] == 255 else ("major" if SCALES[l[5]] in MAJOR_FAMILY else "minor")
    d = (l[4] - int(key)) % 12
    if qf is None or mf is None:
        return 0 if d in (0, 3, 9) else 2
    if qf == mf:
        return 0 if d == 0 else 2
    if (qf == "minor" and d == 3) or (qf == "major" and d == 9):
        return 0
    return 1 if d == 0 else 2


def index(bpm100, key, scale, tag, page):
    def score(l):
        return (key_rank(l, key, scale), round(abs(np.log2(l[2] * 100 / bpm100)), 9), -l[8])
    loops = sorted((l for l in LOOPS if tag == "x" or l[7] == tag), key=score)
    pages = max(1, (len(loops) + 15) // 16)
    chunk = loops[page * 16:(page + 1) * 16]
    out = bytearray(b"SLX1" + struct.pack("<HHHHI", 1, len(chunk), page, pages, len(loops)))
    for l in chunk:
        lid, name, own, bars, k, sc, roles, kind, _ = l
        e = bytearray(64)
        e[0:16] = lid.encode().ljust(16, b"\0")
        struct.pack_into("<IBBBB", e, 16, int(round(own * 100)), bars, k, sc, roles)
        e[24:48] = name.encode().ljust(24, b"\0")
        struct.pack_into("<IB", e, 48, kit_size(length(bars, int(round(own * 100)), 22050)), min(16, 2 * bars))
        out += e
    return bytes(out)


class Hub:
    def __init__(self, faults=None, log=None):
        self.faults = faults or {}
        self.log = log
        self.requests = []
        self.cache = {}

    def answer(self, path):
        u = urllib.parse.urlparse(path)
        q = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}
        fault = next((f for p, f in self.faults.items() if path.startswith(p)), None)
        if fault == "404":
            return 404, b"404\n", fault
        try:
            if u.path == "/api/loops/device":
                bpm, key, scale, tag, page = int(q["bpm"]), q["key"], q["scale"], q["tag"], int(q["page"])
                if not 4000 <= bpm <= 30000:
                    return 400, b"bpm\n", fault
                body = index(bpm, key, scale, tag, page)
                binding = f"index|{q['bpm']}|{key}|{scale}|{tag}|{q['page']}"
                return 200, sign(binding, body), fault
            m = re.match(r"^/api/loops/([0-9A-Za-z]{6,32})/slk$", u.path)
            if m:
                loop = next((l for l in LOOPS if l[0] == m.group(1)), None)
                if not loop:
                    return 404, b"loop not found\n", fault
                bpm, semis, maxb, bars = int(q["bpm"]), int(q["semis"]), int(q["max"]), int(q.get("bars", 0))
                if fault == "wrongbars":
                    bars = loop[3]
                ck = (loop[0], bpm, semis, maxb, bars)
                if ck not in self.cache:
                    self.cache[ck] = slk(loop, bpm, semis, maxb, bars)
                code, body = self.cache[ck]
                if code != 200:
                    return code, body, fault
                binding = f"slk|{loop[0]}|{q['bpm']}|{q['semis']}|{q['max']}"
                if fault and fault.startswith("replay:"):     # a signed answer of another request, sent for this one
                    return self.answer(fault[7:])[:2] + (fault,)
                return 200, sign(binding, body), fault
        except (KeyError, ValueError) as ex:
            return 400, (repr(ex) + "\n").encode(), fault
        return 404, b"404\n", fault


def serve(port=0, faults=None, log=None):
    hub = Hub(faults, log)

    class H(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, *a):
            pass

        def do_GET(self):
            code, body, fault = hub.answer(self.path)
            if fault == "sig" and code == 200:
                body = body[:-1] + bytes([body[-1] ^ 1])
            if fault and fault.startswith("flip:") and code == 200:
                at = int(fault[5:])
                body = body[:at] + bytes([body[at] ^ 0x40]) + body[at + 1:]
            if fault == "stall":
                time.sleep(30)
            self.send_response(code)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            out = body[:int(fault[4:])] if fault and fault.startswith("cut:") else body
            try:
                self.wfile.write(out)
            except OSError:
                pass
            rec = {"path": self.path, "code": code, "bytes": len(body), "sent": len(out), "fault": fault, "t": round(time.time(), 3)}
            hub.requests.append(rec)
            if log:
                log.write(json.dumps(rec) + "\n")
                log.flush()
    srv = ThreadingHTTPServer(("127.0.0.1", port), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv, hub


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--faults")
    ap.add_argument("--log")
    a = ap.parse_args()
    faults = json.load(open(a.faults)) if a.faults else {}
    srv, hub = serve(a.port, faults, open(a.log, "w") if a.log else None)
    print("hubsim on %d" % srv.server_address[1], flush=True)
    try:
        while True:
            time.sleep(3600)
    except KeyboardInterrupt:
        pass
