#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""slopler_emu: SLOPLER's real .fwsc in fm1-live (fm1-native's emulator) with the emulated WiFi outside it: a WPA2 access
point, DHCP, DNS and a TCP proxy to a local HTTP server (fm1-native lemu-019 radio_host.py), the unit's flash a 1 MiB
file we seed and read back. EMULATOR ONLY: nothing here talks to an FM-1.

  slopler_emu.py OUTDIR --fwsc PKG [--chip p25q80|uc25hq80] [--ms 20000] [--keys 'T:PLAY,...'] [--mirror DIR]
                 [--image SEED.bin] [--ssid S --password P]

Writes OUTDIR/flash.before.bin, flash.bin (after), radio.trace, http.json, result.json, lcd.ppm.
"""
import argparse
import http.server
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

RIG = os.environ.get("FM1_RIG", "/srv/hand/work/cfw/launcher/fm1-native/lemu-019")
LIVE = os.environ.get("FM1_LIVE", os.path.join(RIG, "bin", "fm1-live"))
sys.path.insert(0, RIG)
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import radio_host  # noqa: E402
import store_safe  # noqa: E402
import hashlib  # noqa: E402


def pmk_of(ssid, password):
    return hashlib.pbkdf2_hmac("sha1", password.encode(), ssid, 4096, 32)


def http_server(root, requests, handler=None):
    class H(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def log_message(self, *a):
            pass

        def do_GET(self):
            if handler:
                code, body = handler(self.path)
            else:
                fn = os.path.join(root, self.path.lstrip("/").split("?")[0]) if root else None
                code, body = (200, open(fn, "rb").read()) if fn and os.path.isfile(fn) else (404, b"404\n")
            self.send_response(code)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            requests.append({"path": self.path, "code": code, "bytes": len(body), "wall": round(time.time(), 2)})
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def base_image(fwsc, chip, out):
    """the flash an install of the package leaves (fm1-live writes it from the .fwsc into a new --flash file)"""
    if os.path.exists(out):
        os.remove(out)
    subprocess.run([LIVE, "--fwsc", fwsc, "--flash", out, "--flash-chip", chip, "--midi", "none", "--bench", "300"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300, env=dict(os.environ, FM1_BENCH_NOKEYS="1"))
    return open(out, "rb").read()


def run(outdir, fwsc, chip="p25q80", ms=20000, keys="", mirror=None, image=None, ssid=b"sloppy-emu",
        password="sloppyloops", handler=None, env=None, radio=True):
    os.makedirs(outdir, exist_ok=True)
    flash = os.path.abspath(os.path.join(outdir, "flash.bin"))
    if image is None:
        img = bytearray(base_image(fwsc, chip, flash))
        tmp = os.path.join(outdir, "seed-overlay.bin")
        store_safe.seed(tmp, slw=store_safe.slw1(1, ssid, pmk_of(ssid, password)))
        ov = open(tmp, "rb").read()
        img[0x97000:] = ov[0x97000:]           # the package's own data sectors give way to the seed (B, R, SLW1)
        image = bytes(img)
    open(os.path.join(outdir, "flash.before.bin"), "wb").write(image)
    open(flash, "wb").write(image)
    requests = []
    srv = http_server(mirror, requests, handler)
    cfg = {"ssid": ssid, "pmk": pmk_of(ssid, password), "http_port": srv.server_address[1], "stall_paths": []}
    log = open(os.path.join(outdir, "host.jsonl"), "w")
    net = radio_host.Net(cfg, lambda e: log.write(json.dumps(e if isinstance(e, dict) else {"ev": e}) + "\n"))
    d = tempfile.mkdtemp()
    r_in, r_out = os.path.join(d, "radio_in"), os.path.join(d, "radio_out")
    for p in (r_in, r_out):
        os.mkfifo(p)
    trace = open(os.path.join(outdir, "radio.trace"), "w")

    def radio_loop():
        rd, wr = open(r_out, "r"), open(r_in, "w")
        for line in rd:
            line = line.strip()
            if not line or line.startswith("#"):
                trace.write(line + "\n")
                continue
            try:
                reply = net.sent(line)
            except Exception as ex:  # noqa: BLE001
                trace.write("# host error %r\n" % ex)
                reply = []
            trace.write(line[:240] + "\n" + "".join("  " + r[:240] + "\n" for r in reply))
            trace.flush()
            wr.write("".join(r + "\n" for r in reply) + ".\n")
            wr.flush()
    if radio:
        threading.Thread(target=radio_loop, daemon=True).start()
    e = dict(os.environ)
    e["FM1_BENCH_KEYS"] = keys or ""
    if not keys:
        e["FM1_BENCH_NOKEYS"] = "1"
    e["FM1_BENCH_PANEL"] = os.path.join(outdir, "panel.ppm")
    e["FM1_BENCH_JSON"] = os.path.join(outdir, "bench.json")
    e.update(env or {})
    t0 = time.time()
    p = subprocess.run([LIVE, "--fwsc", fwsc, "--flash", flash, "--flash-chip", chip, "--midi", "none",
                        *(["--radio-pipe", "%s,%s" % (r_in, r_out)] if radio else []), "--bench", str(ms)],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=e, timeout=int(os.environ.get("SLP_EMU_WALL", "600")))
    out = p.stdout.decode("latin1")
    open(os.path.join(outdir, "live.log"), "w").write(out)
    srv.shutdown()
    trace.close()
    log.close()
    res = {"chip": chip, "rc": p.returncode, "wall_s": round(time.time() - t0, 1), "http": requests,
           "radio_counts": getattr(net, "counts", {}), "tail": out.splitlines()[-6:]}
    json.dump(res, open(os.path.join(outdir, "result.json"), "w"), indent=1)
    return res


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("outdir")
    ap.add_argument("--fwsc", required=True)
    ap.add_argument("--chip", default="p25q80")
    ap.add_argument("--ms", type=int, default=20000)
    ap.add_argument("--keys", default="")
    ap.add_argument("--mirror")
    a = ap.parse_args()
    r = run(a.outdir, a.fwsc, a.chip, a.ms, a.keys, a.mirror)
    print(json.dumps({k: r[k] for k in ("chip", "rc", "wall_s", "radio_counts", "tail")}, indent=1))
