#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""store_safe: the flash rules SLOPLER keeps so the SloppyLoops store survives beside it (docs/STORE-SAFE.md), checked on
a whole 1 MiB image before and after a run (the host simulator's flash_dump, or fm1-live's --flash file).

  store_safe.py seed OUT.bin [--legacy LEGACY.bin]   a seed image: every sector of [0x97000, 0x100000) filled with a
                                                     pattern of its own (so any erase or write shows), the key sector
                                                     blank but for one SLW1 record; --legacy: start from that image
  store_safe.py check BEFORE.bin AFTER.bin [--json OUT.json] [--host]
                                                     the sectors that changed must all be SLOPLER's own (WRITES), none
                                                     in the store's keep slot B, R or the key sector; exit 1 otherwise.
                                                     --host: the host simulator's flash_dump holds only the data
                                                     windows, the crash log, the debug stats and the store's objects:
                                                     the rest (staging, 0xFE000, the key sector) is not compared there
                                                     (the emulator run, fm1-live's whole 1 MiB, compares every byte)

The rules (coverage-100/COVERAGE-100.md "What covered means", fm1-picker sloppy_catalog.picker_slot): a firmware is
slot-native when its extents + every write leave a picker slot ([0x9F000|0xBD000] + 0x1C000) whole; the launcher gate
admits it when no write reaches R [0xF4000, 0xFA000) or the key sector 0xFF000.
"""
import json
import struct
import sys
import zlib

SECTOR = 4096
KEEP = (0xBD000, 0xD9000)          # picker slot B: the store's keep slot
SLOT_A = (0x9F000, 0xBB000)
R = (0xF4000, 0xFA000)
KEY = (0xFF000, 0x100000)
OFF_LIMITS = (0xE0000, 0xE9000)    # no picker slot may overlap it (staging, crash log, debug stats)
# SLOPLER's own writes (app.h APP_STORE_MAP, kit.c POOL_LO..POOL_HI, base: crash log + debug stats in the staging area)
WRITES = [
    ("pool", 0x97000, 0xB9000),
    ("project", 0xB9000, 0xBB000),
    ("slots", 0xBB000, 0xBD000),
    ("wifi", 0xDA000, 0xDC000),
    ("panel", 0xDC000, 0xDE000),
    ("ble", 0xDE000, 0xE0000),
    ("staging", 0xE0000, 0xE5000),       # fm1-base's own: the update's staging (erased at the boot after an install,
                                          # ota_boot_cleanup), backup's journal, the crash log, the debug stats
    ("melody", 0xE5000, 0xE7000),
    ("pattern", 0xFC000, 0xFE000),
]


def slw1(seq=1, ssid=b"sloppy-emu", pmk=bytes(range(32))):
    r = bytearray(128)
    r[:4] = b"SLW1"
    r[4], r[5] = 1, len(ssid)
    r[6:8] = struct.pack("<H", 128)
    r[8:12] = struct.pack("<I", seq)
    r[12:12 + len(ssid)] = ssid
    r[44:76] = pmk
    r[124:128] = struct.pack("<I", zlib.crc32(bytes(r[:124])))
    return bytes(r)


def seed(out, legacy=None, slw=None):
    img = bytearray(open(legacy, "rb").read()) if legacy else bytearray(b"\xff" * 0x100000)
    assert len(img) == 0x100000
    lo = 0x97000
    for s in range(lo, 0xFF000, SECTOR):
        if legacy and not (KEEP[0] <= s < KEEP[1] or R[0] <= s < R[1]):
            continue                    # (a legacy image keeps its own data; only B and R get the stand-ins)
        v = (s >> 12) & 0xFF
        # the store stand-in in B, the launcher stand-in in R, elsewhere a pattern no app data looks like
        b = 0x5B if KEEP[0] <= s < KEEP[1] else 0x4C if R[0] <= s < R[1] else (v ^ 0xA5)
        img[s:s + SECTOR] = bytes([b, v]) * (SECTOR // 2)
    img[KEY[0]:KEY[1]] = b"\xff" * SECTOR
    img[KEY[0]:KEY[0] + 128] = slw or slw1()
    open(out, "wb").write(img)


def changed(a, b):
    return [s for s in range(0, len(a), SECTOR) if a[s:s + SECTOR] != b[s:s + SECTOR]]


def runs(secs):
    out = []
    for s in secs:
        if out and out[-1][1] == s:
            out[-1][1] = s + SECTOR
        else:
            out.append([s, s + SECTOR])
    return out


HOST_BLIND = [(0xE0000, 0xE2000), (0xFE000, 0x100000)]


def check(before, after, js=None, host=False):
    a, b = open(before, "rb").read(), open(after, "rb").read()
    ch = changed(a, b)
    if host:
        ch = [s for s in ch if not any(lo <= s < hi for lo, hi in HOST_BLIND)]
    bad = []
    named = {}
    for s in ch:
        if s < 0x97000:
            continue                    # the app area: the package itself (an install writes it; not a run)
        hit = [n for n, lo, hi in WRITES if lo <= s < hi]
        if KEEP[0] <= s < KEEP[1]:
            bad.append((s, "the store's keep slot B"))
        elif R[0] <= s < R[1]:
            bad.append((s, "R"))
        elif KEY[0] <= s < KEY[1]:
            bad.append((s, "the key sector"))
        elif not hit:
            bad.append((s, "not one of SLOPLER's write regions"))
        else:
            named.setdefault(hit[0], []).append(s)
    res = {
        "changed": [[hex(x), hex(y)] for x, y in runs([s for s in ch if s >= 0x97000])],
        "by_region": {k: len(v) for k, v in named.items()},
        "bad": [[hex(s), why] for s, why in bad],
        "keep_slot_b_same": a[KEEP[0]:KEEP[1]] == b[KEEP[0]:KEEP[1]],
        "r_same": a[R[0]:R[1]] == b[R[0]:R[1]],
        "key_sector_same": True if host else a[KEY[0]:KEY[1]] == b[KEY[0]:KEY[1]],
        "compared": "host image: data windows + objects (not staging 0xE0000-0xE1FFF, 0xFE000, the key sector)" if host else "every byte of 1 MiB",
    }
    # the gate's own question: with every write region as the footprint, which picker slot is left whole?
    fp = [(lo, hi) for _, lo, hi in WRITES] + [OFF_LIMITS]
    res["picker_slot_left"] = next((hex(s) for s in (SLOT_A[0], KEEP[0])
                                    if not any(lo < s + 0x1C000 and s < hi for lo, hi in fp)), None)
    res["ok"] = not bad and res["keep_slot_b_same"] and res["r_same"] and res["key_sector_same"] and res["picker_slot_left"] == hex(KEEP[0])
    if js:
        json.dump(res, open(js, "w"), indent=1)
    print(json.dumps(res, indent=1))
    return 0 if res["ok"] else 1


def main(argv):
    if len(argv) >= 3 and argv[1] == "seed":
        legacy = argv[argv.index("--legacy") + 1] if "--legacy" in argv else None
        seed(argv[2], legacy)
        return 0
    if len(argv) >= 4 and argv[1] == "check":
        return check(argv[2], argv[3], argv[argv.index("--json") + 1] if "--json" in argv else None, "--host" in argv)
    raise SystemExit(__doc__)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
