#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""slopler-serve: kits for SLOPLER over the local network (UDP). RETIRED 25-12: SLOPLER loads from the loop hub now
(docs/LOOPHUB.md); kept only for tests/legacy.sh, which drives a build from before (dawless-wip-2512).

  slopler_serve.py FOLDER [FOLDER ...] [--name NAME] [--port 47400] [--rate 22050] [--slices auto]

Every audio file is a sample the FM-1 can browse into any of its four parts (each sent as a one-sample kit, with a
short low-rate preview to audition at once); every sub-folder of a FOLDER is also a kit (up to 8 files, in name
order: GLOBAL loads its first four into the four parts); .slk files are served as they are. Kits are packed with sdpack (tools/sdpack.py) when first asked
for, and kept in FOLDER/.slopler-cache, made again when a file changes. A kit's name is its folder's (or file's).
SLOPLER finds the server by a broadcast; nothing to type on the FM-1.

The protocol: UDP, every datagram "SLN1" + a type byte, little-endian fields.
  FM-1 -> server  H                                 who serves kits?
  server -> FM-1  h name[24] kits:u16
  FM-1 -> server  L first:u16                       the list from entry `first`
  server -> FM-1  l first:u16 count:u8 then count x (id:u16 size:u32 crc:u32 psize:u32 pcrc:u32 samples:u8 name[24])
  FM-1 -> server  G id:u16 off:u32 len:u16 [cap:u32]   an entry's bytes (len <= 1024; id | 0x8000: its preview's;
                                                    id | 0x4000: its version clipped to cap bytes, cap given)
  FM-1 -> server  O id:u16                          an entry's picture, at once (to draw while it loads)
  server -> FM-1  o id:u16 len:u32 rate:u32 slices:u8 overview[480]   (its first sample's)
  FM-1 -> server  K id:u16 cap:u32                  the entry clipped to fit cap bytes (the end cut; where the FM-1's
                                                    pool has less room than the whole needs)
  server -> FM-1  k id:u16 cap:u32 size:u32 crc:u32
  server -> FM-1  g id:u16 off:u32 len:u16 bytes
"""
import argparse
import hashlib
import os
import socket
import struct
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sdpack  # noqa: E402

AUDIO = (".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg", ".m4a")
PER_LIST = 10                                  # entries per 'l' datagram (8 + 10 * 43 = 438 bytes: the FM-1 takes 1 KB frames)
PREVIEW_RATE = 11025
PREVIEW_SECONDS = 1.5
PREVIEW_MAX = 16384
MAX_KIT = 0xB9000 - 0x97000                    # the FM-1's sample pool (app/kit.c POOL_LO .. POOL_HI: 136 KiB, store-safe)


class Kit:
    def __init__(self, name, sources, folder):
        self.name, self.sources, self.folder = name, sources, folder
        self.data = None
        self.stamp = None

    def key(self):
        h = hashlib.sha1()
        for s in self.sources:
            st = os.stat(s)
            h.update(f"{os.path.basename(s)}:{st.st_size}:{int(st.st_mtime)}".encode())   # (not the path: a cache copied along stays good)
        return h.hexdigest()[:16]

    def bytes(self, opts):
        k = self.key()
        if self.data is not None and self.stamp == k:
            return self.data
        if len(self.sources) == 1 and self.sources[0].lower().endswith(".slk"):
            self.data = open(self.sources[0], "rb").read()
        else:
            cache = os.path.join(self.folder, ".slopler-cache")
            os.makedirs(cache, exist_ok=True)
            path = os.path.join(cache, f"{k}-{opts.rate}-{opts.slices}.slk")
            if os.path.exists(path):
                self.data = open(path, "rb").read()
            else:
                samples = []
                for s in self.sources[:sdpack.MAX_SAMPLES]:
                    x = sdpack.tidy(sdpack.read_audio(s, opts.rate), opts.rate)
                    if len(x) == 0:
                        continue
                    base = os.path.splitext(os.path.basename(s))[0]
                    samples.append({"name": base.upper()[:16], "pcm": sdpack.to_pcm(x), "rate": opts.rate,
                                    "marks": sdpack.slices_for(x, opts.rate, opts.slices), "root": 60, "loop": False})
                self.data = shrink(samples, self.name, opts)
                with open(path, "wb") as f:
                    f.write(self.data)
        self.stamp = k
        self.prev = None
        return self.data

    def clipped(self, opts, cap):
        """the kit cut to fit cap bytes, kept for the next asks (the FM-1 asks the same cap for every chunk)"""
        cache = getattr(self, "clips", None)
        if cache is None or self.stamp != self.key():
            self.clips = cache = {}
        if cap not in cache:
            d = self.bytes(opts)
            cache[cap] = d if len(d) <= cap else clip_to(d, cap)
        return cache[cap]

    def preview(self, opts):
        if getattr(self, "prev", None) is None or self.stamp != self.key():
            self.prev = preview_of(self.bytes(opts))
        return self.prev


def preview_of(kit):
    """a kit's first sample, its first PREVIEW_SECONDS at PREVIEW_RATE: a one-sample kit under PREVIEW_MAX to audition"""
    info = sdpack.parse(kit)
    s = info["samples"][0]
    nib = kit[s["nib"]:s["ckpt"]]
    ck = kit[s["ckpt"]:s["overview"]]
    pcm = sdpack.ima_decode(nib, ck, s["len"]).astype("float32") / 32767.0
    y = sdpack.resample(pcm, s["rate"], PREVIEW_RATE)[: int(PREVIEW_SECONDS * PREVIEW_RATE)]
    marks = [int(m * PREVIEW_RATE / s["rate"]) for m in s["marks"] if m * PREVIEW_RATE / s["rate"] < len(y)] or [0]
    p = sdpack.build([{"name": s["name"][:16], "pcm": sdpack.to_pcm(y), "rate": PREVIEW_RATE, "marks": marks,
                       "root": s["root"], "loop": s["loop"]}], info["name"][:24], info["bpm"])
    assert len(p) <= PREVIEW_MAX
    return p


def clip_to(kit, cap):
    """the kit with its samples' ends cut (each in proportion) so the whole is at most cap bytes; its tempo, cuts and
    names kept (cuts past the new end dropped)"""
    info = sdpack.parse(kit)
    samples = []
    for s in info["samples"]:
        nib, ck = kit[s["nib"]:s["ckpt"]], kit[s["ckpt"]:s["overview"]]
        samples.append({"name": s["name"][:16], "pcm": sdpack.ima_decode(nib, ck, s["len"]), "rate": s["rate"],
                        "marks": [m for m in s["marks"]], "root": s["root"], "loop": s["loop"]})
    fixed = sdpack.HEADER + len(samples) * (2 * sdpack.OVERVIEW + 16)
    per = 0.5 + 4.0 / sdpack.BLOCK
    budget = int((cap - fixed) / per) - 256
    total = sum(len(s["pcm"]) for s in samples)
    if budget < 1024:
        raise ValueError("no room")
    if total > budget:
        keep = budget / total
        for s in samples:
            s["pcm"] = s["pcm"][: max(64, int(len(s["pcm"]) * keep))]
            s["marks"] = [m for m in s["marks"] if m < len(s["pcm"])] or [0]
    out = sdpack.build(samples, info["name"][:24], info["bpm"])
    assert len(out) <= cap, (len(out), cap)
    return out


def shrink(samples, name, opts):
    """the kit packed to fit both banks: its samples at a lower rate (down to 11025 Hz) when they are over, then cut
    (each in proportion) when even that is too long. The size is known before encoding: 4 bits a sample, a 4-byte
    checkpoint per 128, and per sample its overview and alignment."""
    fixed = sdpack.HEADER + len(samples) * (2 * sdpack.OVERVIEW + 16)
    per = 0.5 + 4.0 / sdpack.BLOCK
    total = sum(len(s["pcm"]) for s in samples)
    budget = int((MAX_KIT - fixed) / per) - 256
    if total > budget:
        rate = max(11025, min(opts.rate, int(opts.rate * budget / total)))
        if rate < opts.rate:
            for s in samples:
                x = s["pcm"].astype("float32") / 32767.0
                y = sdpack.resample(x, s["rate"], rate)
                s["marks"] = [int(m * rate / s["rate"]) for m in s["marks"]]
                s["pcm"], s["rate"] = sdpack.to_pcm(y), rate
        total = sum(len(s["pcm"]) for s in samples)
        if total > budget:
            keep = budget / total
            for s in samples:
                s["pcm"] = s["pcm"][: int(len(s["pcm"]) * keep)]
                s["marks"] = [m for m in s["marks"] if m < len(s["pcm"])] or [0]
    kit = sdpack.build(samples, name[:24], 0)
    assert len(kit) <= MAX_KIT, f"{name}: {len(kit)} B over {MAX_KIT}"
    return kit


def scan(folders):
    """the entries: every audio (or .slk) file, and every folder of them as a kit"""
    entries, kits = [], []
    for folder in folders:
        folder = os.path.abspath(folder)
        for root, dirs, files in os.walk(folder):
            dirs[:] = sorted(d for d in dirs if not d.startswith("."))
            audio = sorted(f for f in files if f.lower().endswith(AUDIO + (".slk",)) and not f.startswith("."))
            for f in audio:
                entries.append(Kit(os.path.splitext(f)[0].upper(), [os.path.join(root, f)], folder))
            if root != folder and len([f for f in audio if not f.lower().endswith(".slk")]) >= 2:
                kits.append(Kit(os.path.basename(root).upper(), [os.path.join(root, f) for f in audio
                                                                    if not f.lower().endswith(".slk")], folder))
    return entries + kits


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folders", nargs="+")
    ap.add_argument("--name", default=socket.gethostname().split(".")[0].upper()[:24])
    ap.add_argument("--port", type=int, default=47400)
    ap.add_argument("--rate", type=int, default=22050)
    ap.add_argument("--slices", default="auto")
    ap.add_argument("--pace", type=float, default=48.0, help="KB/s at most to one FM-1 (its radio's comfort)")
    ap.add_argument("--prepare", action="store_true", help="pack every kit now (not when first asked)")
    ap.add_argument("--quiet", action="store_true")
    o = ap.parse_args(argv)
    kits = scan(o.folders)
    if not kits:
        raise SystemExit("slopler-serve: no audio found in " + ", ".join(o.folders))
    log = (lambda *a: None) if o.quiet else (lambda *a: print(*a, flush=True))
    # the list needs each kit's size and CRC: packed now (cached after the first run)
    for k in kits:
        t = time.time()
        d, pv = k.bytes(o), k.preview(o)
        log(f"  {k.name:24s} {len(d) // 1024:4d} KB  {d[42]} samples  preview {len(pv) // 1024} KB  ({time.time() - t:.1f} s)")
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    s.bind(("0.0.0.0", o.port))
    log(f"slopler-serve '{o.name}': {len(kits)} kits on UDP {o.port}")
    sent_at = {}                               # per FM-1: when its byte budget refills (pacing)
    while True:
        b, addr = s.recvfrom(2048)
        if len(b) < 5 or b[:4] != b"SLN1":
            continue
        t = b[4:5]
        if t == b"H":
            s.sendto(b"SLN1h" + o.name.encode("ascii", "replace")[:24].ljust(24, b"\0") + struct.pack("<H", len(kits)), addr)
            log(f"hello from {addr[0]}")
        elif t == b"L" and len(b) >= 7:
            first = struct.unpack_from("<H", b, 5)[0]
            part = kits[first:first + PER_LIST]
            out = bytearray(b"SLN1l" + struct.pack("<HB", first, len(part)))
            for i, k in enumerate(part):
                d, pv = k.bytes(o), k.preview(o)
                crc, pcrc = struct.unpack_from("<I", d, 12)[0], struct.unpack_from("<I", pv, 12)[0]
                out += struct.pack("<HIIIIB", first + i, len(d), crc, len(pv), pcrc, d[42]) + \
                    k.name.encode("ascii", "replace")[:24].ljust(24, b"\0")
            s.sendto(bytes(out), addr)
        elif t == b"O" and len(b) >= 7:
            kid = struct.unpack_from("<H", b, 5)[0]
            if kid >= len(kits):
                continue
            d = kits[kid].bytes(o)
            e = 64
            nib, ln, rate, ck, ov, nsl = struct.unpack_from("<IIIIIB", d, e)
            s.sendto(b"SLN1o" + struct.pack("<HIIB", kid, ln, rate, nsl) + d[ov:ov + 480], addr)
        elif t == b"K" and len(b) >= 11:
            kid, cap = struct.unpack_from("<HI", b, 5)
            if kid >= len(kits):
                continue
            try:
                d = kits[kid].clipped(o, cap)
            except ValueError:
                d = b""
            crc = struct.unpack_from("<I", d, 12)[0] if d else 0
            s.sendto(b"SLN1k" + struct.pack("<HIII", kid, cap, len(d), crc), addr)
            log(f"{addr[0]} clips {kits[kid].name} to {cap // 1024} KB: {len(d) // 1024} KB")
        elif t == b"G" and len(b) >= 13:
            kid, off, ln = struct.unpack_from("<HIH", b, 5)
            pv, cl, kid = kid & 0x8000, kid & 0x4000, kid & 0x3FFF
            if kid >= len(kits) or ln > 1024 or (cl and len(b) < 17):
                continue
            if cl:
                try:
                    d = kits[kid].clipped(o, struct.unpack_from("<I", b, 13)[0])
                except ValueError:
                    continue
            else:
                d = kits[kid].preview(o) if pv else kits[kid].bytes(o)
            chunk = d[off:off + ln]
            # pacing: at most o.pace KB/s to one FM-1 (a datagram waits for its budget); a preview goes at once
            now = time.monotonic()
            if pv:
                s.sendto(b"SLN1g" + struct.pack("<HIH", kid | pv | cl, off, len(chunk)) + chunk, addr)
                continue
            due = max(now, sent_at.get(addr[0], now))
            if due > now:
                time.sleep(due - now)
            sent_at[addr[0]] = due + len(chunk) / (o.pace * 1024.0)
            s.sendto(b"SLN1g" + struct.pack("<HIH", kid | pv | cl, off, len(chunk)) + chunk, addr)
            if off == 0 and not pv:
                log(f"{addr[0]} loads {kits[kid].name} ({len(d) // 1024} KB)")


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        pass
