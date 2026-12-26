#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""store_emu: SLOPLER's real .fwsc in fm1-live on BOTH flash parts (P25Q80 85 60 14, UC25HQ80 B3 60 14), from a seeded
1 MiB image (a store stand-in in the keep slot B, a launcher stand-in in R, the SLW1 record in the key sector, a pattern
in every other data sector so any erase or write shows): a journey that makes every save SLOPLER makes without a network
(the project, the tracks, the melody, the slot table, the WiFi record from SLW1, the Bluetooth record), then a second
boot from that flash; then every byte of the 1 MiB compared (tools/store_safe.py check). The pool's own writes come only
over WiFi, which this emulator does not carry for fm1-base's own stack: the host simulator proves them (tests/store.sh,
tests/hub.sh) and kit.c's store_safe refuses any write outside the pool. EMULATOR ONLY.

  store_emu.py FWSC OUTDIR
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, ".."))
import slopler_emu as se  # noqa: E402
import store_safe  # noqa: E402

# ms:key (fm1-live FM1_BENCH_KEYS): the SEQ page, two steps; tap tempo 120 on LFO; HOME's PRESET onto the demo's other
# sample (the slot table); MELODY (ARP): its key up one (the melody); rest 7 s (the autosave)
JOURNEY = ",".join([
    "2000:SEQ", "2080:SEQ^", "2400:F3@100", "2480:F3^", "2800:C4@100", "2880:C4^",
    "3400:LFO", "3480:LFO^", "3900:LFO", "3980:LFO^", "4400:LFO", "4480:LFO^", "4900:LFO", "4980:LFO^",
    "5600:HOME", "5680:HOME^", "6000:e6:1", "7600:ARP", "7680:ARP^", "8000:e1:1", "8600:HOME", "8680:HOME^",
])


def main(fwsc, out):
    res = {}
    for chip in ("p25q80", "uc25hq80"):
        d = os.path.join(out, chip)
        r1 = se.run(os.path.join(d, "run1"), fwsc, chip, 16000, JOURNEY, radio=False)
        img = open(os.path.join(d, "run1", "flash.bin"), "rb").read()
        r2 = se.run(os.path.join(d, "run2"), fwsc, chip, 5000, "", image=img, radio=False)
        before = os.path.join(d, "run1", "flash.before.bin")
        after = os.path.join(d, "run2", "flash.bin")
        chk = os.path.join(d, "store-safe.json")
        rc = store_safe.check(before, after, chk)
        c = json.load(open(chk))
        res[chip] = {"ok": rc == 0, "runs": [r1["rc"], r2["rc"]], "tail1": r1["tail"][-1:], "tail2": r2["tail"][-1:],
                     "changed": c["changed"], "by_region": c["by_region"], "bad": c["bad"],
                     "keep_slot_b_same": c["keep_slot_b_same"], "r_same": c["r_same"], "key_sector_same": c["key_sector_same"],
                     "panel": [os.path.join(d, "run1", "panel.ppm"), os.path.join(d, "run2", "panel.ppm")]}
    json.dump(res, open(os.path.join(out, "store-emu.json"), "w"), indent=1)
    print(json.dumps({k: {x: v[x] for x in ("ok", "runs", "by_region", "bad", "keep_slot_b_same", "r_same", "key_sector_same")} for k, v in res.items()}, indent=1))
    return 0 if all(v["ok"] and v["runs"] == [0, 0] for v in res.values()) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
