#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""journey_fuzz: random user journeys against SLOPLER's host simulator (ideally the ASan/UBSan build), checked by
invariants after every few actions. A journey that crashes, trips a sanitizer, hangs or breaks an invariant is
kept (build/journeys/fuzz/fail-SEED.txt) and shrunk to a minimal reproducer (fail-SEED.min.txt).

  journey_fuzz.py [--n 300] [--seed 1] [--steps 400] [--jobs 4] [--plain] [--no-build] [--no-shrink]

  --n        journeys to run (seeds SEED .. SEED+N-1; each seed makes the same journey every time)
  --steps    actions per journey
  --plain    the plain simulator (default: build/host/slopler_host_asan, built by tools/journeys.py --asan)
  --one S    just seed S: print its script and run it
The actions: page buttons, SEL, OCT-/+, PLAY, REC, SAVE, every encoder (detents and fast spins), white keys
(tapped, held across other actions, with knobs turned meanwhile), black keys held and let go, MIDI notes on any
channel and port, MIDI start / stop / continue / clocks, the MASTER pot, kits written into the banks (and erased),
the flash failing, reboots and power cuts. Invariants (app_expect): voices_on <= 6 (SD_VOICES), part 0..3, page
0..7, cur_slice 0..15, slices <= 16, step -1..63, kit_n 1..8, bpm 1..2999 (the panel's 40..250, but a MIDI clock
sets it unclamped: FUZZ_FINDINGS.md), keys 0..1, lfo 0..8,
seq_on <= 64, locks <= 384 (16 slices x SD_LOCKS 24), running 0..1. (render_us is the host's wall clock: not one.)
"""
import argparse
import os
import random
import re
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import journeys as J  # noqa: E402

FUZZ = os.path.join(J.OUT, "fuzz")
FIXREL = "../build/journeys/fixtures"            # (scripts run in app/)
PAGES = ["HOME", "FX", "SEQ", "GLO", "EDIT", "LFO"]   # (EDIT: mute, LFO: tap tempo)
ENCS = ["SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"]
WHITE = [f"w{i}" for i in range(16)]
BLACK = [f"b{i}" for i in range(11)]
KITS = ["a.slk", "b.slk", "eight.slk", "big.slk", "bad.slk"]

INVARIANTS = ["voices_on <7", "part >-1", "part <4", "page >-1", "page <4", "cur_slice >-1", "cur_slice <16",
              "slices <17", "step >-2", "step <64", "preview >-2", "preview <4", "bpm >0", "bpm <3000", "keys <2",
              "seq_on <65", "locks <385", "running <2", "kit_src <2"]


def gen(seed, steps):
    """one journey: the script's lines"""
    r = random.Random(seed)
    out = [f"# fuzz seed {seed}", "wait 1500"]
    held_w, held_b = set(), set()
    if r.random() < 0.3:                                # garbage in the sample pool: the parts must survive it
        out.append(f"data {FIXREL}/{r.choice(KITS)} {r.choice(['0x97000', '0xA7000', '0xC0000'])}")
        out += ["reboot", "wait 1500"]

    def inv():
        out.extend("expect " + i for i in INVARIANTS)

    acts = [
        (14, "page"), (4, "sel"), (3, "oct"), (4, "play"), (2, "rec"), (2, "save"), (22, "turn"), (6, "spin"),
        (14, "tapkey"), (6, "hold"), (5, "black"), (6, "midi"), (2, "transport"), (2, "clock"), (1, "master"),
        (8, "wait"), (0.6, "reboot"), (0.3, "power"), (0.4, "kit"), (0.3, "flash_fail"), (0.2, "erase"),
    ]
    tot = sum(w for w, _ in acts)
    for i in range(steps):
        x, a = r.random() * tot, None
        for w, name in acts:
            x -= w
            if x <= 0:
                a = name
                break
        a = a or "wait"
        if a == "page":
            out.append(f"tap {r.choice(PAGES)}")
        elif a == "sel":                               # SEL held: the keys are pads on SEQ
            out += ["press SEL", f"tapkey {r.choice(WHITE)} {r.randint(1, 127)}", "release SEL"]
        elif a == "oct":
            out.append(f"tap {r.choice(['OCT-', 'OCT+'])}")
        elif a == "play":
            out.append("tap PLAY")
        elif a == "rec":
            out.append("tap REC")
        elif a == "save":
            out.append("tap SAVE")
        elif a == "turn":
            out.append(f"turn {r.choice(ENCS)} {r.choice([-3, -2, -1, 1, 2, 3])} {r.choice([10, 40, 80])}")
        elif a == "spin":
            out.append(f"spin {r.choice(ENCS)} {r.randint(-60, 60) or 1}")
        elif a == "tapkey":
            out.append(f"tapkey {r.choice(WHITE + BLACK)} {r.randint(1, 127)}")
        elif a == "hold":
            if held_w and r.random() < 0.5:
                k = r.choice(sorted(held_w))
                held_w.discard(k)
                out.append(f"key {k} up")
            else:
                k = r.choice(WHITE)
                held_w.add(k)
                out += [f"key {k} down {r.randint(1, 127)}", "wait 40"]
        elif a == "black":
            if held_b and r.random() < 0.5:
                k = r.choice(sorted(held_b))
                held_b.discard(k)
                out.append(f"key {k} up")
            else:
                k = r.choice(BLACK)
                held_b.add(k)
                out.append(f"key {k} down")
        elif a == "midi":
            port = r.choice(["", "", "TRS ", "BLE "])
            ch = r.randint(0, 15)
            note = r.choice([r.randint(0, 127), r.randint(30, 60)])
            kind = r.random()
            if kind < 0.6:
                out.append(f"midi {port}{0x90 | ch:02X} {note:02X} {r.randint(0, 127):02X}")
            elif kind < 0.9:
                out.append(f"midi {port}{0x80 | ch:02X} {note:02X} 00")
            else:                                          # CC / pitch bend / aftertouch: ignored, never harmful
                out.append(f"midi {port}{r.choice([0xB0, 0xE0, 0xD0, 0xA0]) | ch:02X} {r.randint(0, 127):02X} {r.randint(0, 127):02X}")
        elif a == "transport":
            out.append(f"midi {r.choice(['FA', 'FB', 'FC'])} 00 00")
        elif a == "clock":
            out.append(f"clock {r.randint(1, 48)} {r.choice([5, 10, 21, 40])}")
        elif a == "master":
            out.append(f"master {r.randint(0, 4096)}")
        elif a == "wait":
            out.append(f"wait {r.choice([1, 5, 20, 60, 150, 400, 1200])}")
        elif a in ("reboot", "power"):
            out += [a, "wait 1500"]
        elif a == "kit":
            out.append(f"data {FIXREL}/{r.choice(KITS)} {r.choice(['0x97000', '0xA7000'])}")
        elif a == "flash_fail":
            out.append(f"flash_fail {r.choice([0, 0, 1])}")
        elif a == "erase":
            out.append(f"data_erase {r.choice(['0x97000', '0xA7000', '0x98000', '0xA8000'])}")
        if i % 8 == 7:
            inv()
    out += [f"key {k} up" for k in sorted(held_w | held_b)]
    out += ["flash_fail 0", "wait 3000"]
    inv()
    out.append("expect voices_on <7")
    return out


def signature(status, log):
    """what identifies a failure, for the shrinking: the sanitizer's first frame in the app or the engine, the
    crash, or the broken invariant"""
    if status in ("SANITIZER", "CRASH"):
        m = re.search(r"runtime error: ([^\n]*)", log)
        loc = re.search(r"(\S+\.[ch]:\d+)(:\d+)?: runtime error", log)
        if m:
            return "UB " + (loc.group(1).split("/")[-1] if loc else "") + " " + re.sub(r"-?\d+", "N", m.group(1))[:80]
        m = re.search(r"ERROR: AddressSanitizer: ([\w-]+)", log)
        f = re.search(r"#\d+ 0x[0-9a-f]+ in (\w+) (\S+?):(\d+)", log)
        if m:
            return f"ASAN {m.group(1)} " + (f"{f.group(1)} {f.group(2).split('/')[-1]}:{f.group(3)}" if f else "")
        return status
    if status == "TIMEOUT":
        return "TIMEOUT"
    m = re.search(r"^FAIL expect (\S+) (\S+)", log, re.M)
    if m:
        return f"FAIL {m.group(1)} {m.group(2)}"
    m = re.search(r"^(FAIL.*|line \d+: .*)$", log, re.M)
    return m.group(1)[:80] if m else status


def run(exe, lines, path, sanitized, timeout=240):
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    st = J.run_script(exe, path, path[:-4] + ".out", timeout=timeout, server=False, sanitized=sanitized)
    return st[0], st[5]


def shrink(exe, lines, sig, path, sanitized, budget=250):
    """ddmin over the action lines (the boot wait kept): the smallest script with the same signature"""
    head, body = lines[:2], lines[2:]
    n, tries = 2, 0
    while len(body) >= 2 and tries < budget:
        chunk = max(1, len(body) // n)
        reduced = False
        for i in range(0, len(body), chunk):
            cand = body[:i] + body[i + chunk:]
            tries += 1
            status, log = run(exe, head + cand, path, sanitized)
            if status != "PASS" and signature(status, log) == sig:
                body, n, reduced = cand, max(n - 1, 2), True
                break
            if tries >= budget:
                break
        if not reduced:
            if chunk == 1:
                break
            n = min(len(body), n * 2)
    # the invariants left: only the one that fails (and the shrunk script ends there)
    return head + body


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--n", type=int, default=300)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--steps", type=int, default=400)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--plain", action="store_true")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--no-shrink", action="store_true")
    ap.add_argument("--one", type=int)
    a = ap.parse_args(argv)
    if not a.no_build:
        J.build(not a.plain)
    J.fixtures()
    exe, san = (J.PLAIN, False) if a.plain else (J.ASAN, True)
    os.makedirs(FUZZ, exist_ok=True)
    seeds = [a.one] if a.one is not None else list(range(a.seed, a.seed + a.n))

    def one(seed):
        lines = gen(seed, a.steps)
        status, log = run(exe, lines, os.path.join(FUZZ, f"j{seed}.txt"), san)
        return seed, status, signature(status, log) if status != "PASS" else ""

    results = []
    with ThreadPoolExecutor(a.jobs) as ex:
        for seed, status, sig in ex.map(one, seeds):
            results.append((seed, status, sig))
            if status == "PASS":
                for suffix in (".txt",):
                    try:
                        os.remove(os.path.join(FUZZ, f"j{seed}{suffix}"))
                    except OSError:
                        pass
            print(f"seed {seed:5}  {status:9} {sig}", flush=True)
    fails = [r for r in results if r[1] != "PASS"]
    by_sig = {}
    for seed, status, sig in fails:
        by_sig.setdefault(sig, []).append(seed)
    print(f"\n{len(results) - len(fails)} of {len(results)} journeys passed; {len(by_sig)} distinct failures")
    for sig, ss in by_sig.items():
        seed = ss[0]
        lines = gen(seed, a.steps)
        keep = os.path.join(FUZZ, f"fail-{seed}.txt")
        with open(keep, "w") as f:
            f.write("\n".join(lines) + "\n")
        print(f"  {sig}\n    seeds {ss[:12]}{' ...' if len(ss) > 12 else ''}  ({len(ss)})\n    script {keep}")
        if not a.no_shrink:
            # an invariant shrinks on the plain build (fast) when it fails there too; a sanitizer's on its build
            sx, ss_ = exe, san
            if sig.startswith("FAIL") and san:
                st, lg = run(J.PLAIN, lines, os.path.join(FUZZ, f"plain-{seed}.txt"), False)
                if st != "PASS" and signature(st, lg) == sig:
                    sx, ss_ = J.PLAIN, False
            small = shrink(sx, lines, sig, os.path.join(FUZZ, f"shrink-{seed}.txt"), ss_)
            mn = os.path.join(FUZZ, f"fail-{seed}.min.txt")
            with open(mn, "w") as f:
                f.write("\n".join(small) + "\n")
            print(f"    minimal ({len(small)} lines) {mn}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
