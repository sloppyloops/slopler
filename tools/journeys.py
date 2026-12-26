#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""journeys: build SLOPLER's host simulator (plain and ASan/UBSan) and run the user-journey scripts
(app/tests/journeys/*.txt) against it, with a summary table. app/tests/run_journeys.sh calls this.

  journeys.py [--asan] [--no-build] [--keep-going] [PATTERN ...]

  --asan       also build build/host/slopler_host_asan (-fsanitize=address,undefined: tools/cc_sanitize.sh) and run
               every journey on it too (a sanitizer report fails the journey)
  --no-build   use the simulators already built
  PATTERN      only the journeys whose name contains one of these

A journey is a host script (base/host/plat_host.c's language). Its header comments may say:
  # needs: server          slopler-serve runs (on build/journeys/fixtures/serve) while it runs; run alone, as the
                           simulator talks to 127.0.0.1:47400
  # timeout: SECONDS       (default 120)
A journey NAME.txt may have NAME.check.py next to it: run after it as `python3 NAME.check.py OUTDIR` (WAV analysis);
a nonzero exit fails the journey. Every other journey runs with SLOPLER_SERVER=127.0.0.2 (no server reachable),
so a slopler-serve someone runs on this machine does not change what it sees.
Output: build/journeys/out/NAME[-asan]/ (the WAVs, the shots, log.txt).
"""
import glob
import os
import re
import signal
import subprocess
import sys
import time

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
APP = os.path.join(ROOT, "app")
BASE = os.path.join(ROOT, "base")
HOST = os.path.join(APP, "build", "host")
PLAIN = os.path.join(HOST, "slopler_host")
ASAN = os.path.join(HOST, "slopler_host_asan")
JDIR = os.path.join(APP, "tests", "journeys")
OUT = os.path.join(ROOT, "build", "journeys")
FIX = os.path.join(OUT, "fixtures")
SUPP = os.path.join(APP, "tests", "ubsan.supp")

SAN_ENV = {
    "ASAN_OPTIONS": "detect_leaks=0:abort_on_error=0:halt_on_error=1",
    "UBSAN_OPTIONS": f"print_stacktrace=1:halt_on_error=0:suppressions={SUPP}",
}
SAN_RE = re.compile(r"(ERROR: AddressSanitizer|runtime error:|SUMMARY: (Address|UndefinedBehavior)Sanitizer)")


def build(asan):
    """the plain simulator; with asan, the sanitized one first (renamed), then the plain one again"""
    def one(cc):
        env = dict(os.environ)
        if cc:
            env["CC"] = cc
        r = subprocess.run([sys.executable, "tools/build.py", "../app", "--host"], cwd=BASE, env=env,
                           capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stdout[-3000:] + r.stderr[-3000:])
            raise SystemExit("journeys: the host build failed")
    if asan:
        one(os.path.join(TOOLS, "cc_sanitize.sh"))
        if os.path.exists(ASAN):
            os.remove(ASAN)                  # (a new inode: macOS kills a signed binary overwritten in place)
        os.rename(PLAIN, ASAN)
    one(None)


def fixtures():
    """made once (and again when tools/journey_fixtures.py changes): a fuzz run may be reading them meanwhile"""
    stamp = os.path.join(FIX, "serve", "NETHIT.wav")
    gen = os.path.join(TOOLS, "journey_fixtures.py")
    if os.path.exists(stamp) and os.path.getmtime(stamp) >= os.path.getmtime(gen):
        return
    subprocess.run([sys.executable, os.path.join(TOOLS, "journey_fixtures.py"), FIX], check=True,
                   stdout=subprocess.DEVNULL)


def header(path):
    h = {"needs": "", "timeout": 120}
    for line in open(path):
        m = re.match(r"#\s*(needs|timeout):\s*(\S+)", line)
        if m:
            h[m.group(1)] = int(m.group(2)) if m.group(1) == "timeout" else m.group(2)
    return h


class Server:
    def __init__(self):
        self.p = None

    def __enter__(self):
        self.p = subprocess.Popen([sys.executable, os.path.join(TOOLS, "slopler_serve.py"), os.path.join(FIX, "serve"),
                                   "--quiet", "--pace", "100000", "--prepare"], cwd=APP)
        time.sleep(6)                        # (--prepare packs every kit before it answers)
        return self

    def __exit__(self, *a):
        self.p.send_signal(signal.SIGTERM)
        try:
            self.p.wait(5)
        except subprocess.TimeoutExpired:
            self.p.kill()


def run_script(exe, script, outdir, timeout=120, server=False, sanitized=False):
    """one script on one simulator: (status, oks, fails, first failure, seconds, the log). status: PASS, FAIL, CRASH,
    SANITIZER, TIMEOUT, ERROR (an unknown command, a missing file)"""
    os.makedirs(outdir, exist_ok=True)
    env = dict(os.environ)
    if not server:
        env["SLOPLER_SERVER"] = "127.0.0.2"
    if sanitized:
        env.update(SAN_ENV)
    t0 = time.time()
    try:
        r = subprocess.run([exe, script, outdir], cwd=APP, env=env, capture_output=True, text=True, timeout=timeout,
                           errors="replace")
        log, rc = r.stdout + r.stderr, r.returncode
    except subprocess.TimeoutExpired as e:
        log = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        return "TIMEOUT", 0, 0, f"no end after {timeout} s", time.time() - t0, log
    dt = time.time() - t0
    open(os.path.join(outdir, "log.txt"), "w").write(log)
    oks = len(re.findall(r"^\s+ok ", log, re.M))
    fails = [l for l in log.splitlines() if l.startswith("FAIL") or " FAIL " in l]
    san = [l for l in log.splitlines() if SAN_RE.search(l)]
    if rc < 0:
        return "CRASH", oks, len(fails), f"signal {-rc}" + (f": {san[0]}" if san else ""), dt, log
    if san:
        return "SANITIZER", oks, len(fails), san[0].strip().replace(ROOT + "/", "")[:160], dt, log
    bad = [l for l in log.splitlines() if re.match(r"line \d+: ", l) or "cannot write" in l or "no such file" in l]
    if bad:
        return "ERROR", oks, len(fails), bad[0][:160], dt, log
    if rc != 0 or fails:
        return "FAIL", oks, len(fails), (fails[0] if fails else f"exit {rc}")[:160], dt, log
    return "PASS", oks, 0, "", dt, log


def main(argv):
    asan = "--asan" in argv
    do_build = "--no-build" not in argv
    pats = [a for a in argv if not a.startswith("--")]
    if do_build:
        build(asan)
    fixtures()
    scripts = sorted(glob.glob(os.path.join(JDIR, "*.txt")))
    if pats:
        scripts = [s for s in scripts if any(p in os.path.basename(s) for p in pats)]
    exes = [("plain", PLAIN)] + ([("asan", ASAN)] if asan else [])
    rows = []
    for s in scripts:
        name = os.path.splitext(os.path.basename(s))[0]
        h = header(s)
        for kind, exe in exes:
            outdir = os.path.join(OUT, "out", name + ("-asan" if kind == "asan" else ""))
            if h["needs"] == "server":
                with Server():
                    st = run_script(exe, s, outdir, h["timeout"] * (3 if kind == "asan" else 1), True, kind == "asan")
            else:
                st = run_script(exe, s, outdir, h["timeout"] * (3 if kind == "asan" else 1), False, kind == "asan")
            status, oks, nf, why, dt, _ = st
            chk = os.path.join(JDIR, name + ".check.py")
            if status == "PASS" and kind == "plain" and os.path.exists(chk):
                r = subprocess.run([sys.executable, chk, outdir], capture_output=True, text=True)
                open(os.path.join(outdir, "check.txt"), "w").write(r.stdout + r.stderr)
                oks += len(re.findall(r"^\s+ok ", r.stdout, re.M))
                if r.returncode:
                    status, nf = "FAIL", nf + 1
                    why = next((l for l in (r.stdout + r.stderr).splitlines() if l.startswith("FAIL")), "check failed")
            rows.append((name, kind, status, oks, nf, dt, why))
            print(f"{status:9} {name}{' (asan)' if kind == 'asan' else ''}  {why}", flush=True)
    w = max([len(r[0]) for r in rows] + [7])
    print()
    print(f"{'journey':{w}}  {'build':5}  {'result':9}  {'ok':>4}  {'fail':>4}  {'sec':>5}  first failure")
    print("-" * (w + 60))
    for name, kind, status, oks, nf, dt, why in rows:
        print(f"{name:{w}}  {kind:5}  {status:9}  {oks:4}  {nf:4}  {dt:5.1f}  {why}")
    bad = [r for r in rows if r[2] != "PASS"]
    print(f"\n{len(rows) - len(bad)} of {len(rows)} passed" + (f", {len(bad)} failed" if bad else ""))
    return 1 if bad or not rows else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
