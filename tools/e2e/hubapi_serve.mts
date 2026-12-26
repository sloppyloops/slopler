// SPDX-License-Identifier: MPL-2.0
// The loop hub's REAL device routes (opengroove hub-api, hub-api/src/http/routes/loopDevice.ts, PR #4174) on a local port
// with fixture loops, for SLOPLER's host simulator (tests/hubapi.sh): the same two routes the FM-1 will call on
// fm1.sloppyloops.io, signed with the DEV key. Run from opengroove's hub-api dir: tsx THIS_FILE  (prints "hubapi on PORT")
import { Hono } from "hono";
import { serve } from "@hono/node-server";
import { loopDeviceRoutes } from "./src/http/routes/loopDevice.ts";
import { fixtureDeviceSource } from "./src/loops/deviceSource.ts";
import { loopLengthSamples } from "./src/loops/slk.ts";

const seed = process.env.DEV_SEED!;
const meta = (id: string, name: string, bpm: number, bars: number, key: number, scale: number, roles: number, ago: number) => ({
  id, name, bpm100: bpm * 100, bars, key, scale, roles, slices: [], meta_version: 1,
  length: loopLengthSamples(bpm * 100, bars, 44100), created_at: new Date(Date.UTC(2026, 11, 20) - ago * 3600e3).toISOString(),
});
// a loop's audio as the renderer would give it: hits on the beats, a pitch per key (exact length at any tempo)
const pcm = (o: { bpm100: number; semis: number; rate: number }, m: ReturnType<typeof meta>) => {
  const n = loopLengthSamples(o.bpm100, m.bars, o.rate), beat = (60 * 100 / o.bpm100) * o.rate, out = new Int16Array(n);
  const f = 110 * 2 ** (((m.key > 11 ? 0 : m.key) + o.semis) / 12);
  for (let i = 0; i < n; i++) { const t = (i % beat) / o.rate; out[i] = Math.round(Math.sin(2 * Math.PI * f * i / o.rate) * Math.exp(-t * 6) * 14000); }
  return { samples: out, rate: o.rate };
};
const loops = [
  meta("DrumA90xx", "DUSTY BREAK", 90, 2, 255, 255, 1, 6), meta("BassAm120", "SUB BASS AM", 120, 4, 9, 1, 2, 5),
  meta("PadC100xx", "GLASS PAD C", 100, 2, 0, 0, 8, 4), meta("KeysEm96x", "RHODES EM", 96, 1, 4, 1, 4, 3),
  meta("LongD100x", "LONG DRONE D", 100, 8, 2, 1, 8, 2), meta("HatsX128x", "HATS 128", 128, 1, 255, 255, 1, 1),
].map((m) => ({ meta: m, pcm }));
import { appendFileSync } from "node:fs";
const log = process.env.HUBAPI_LOG;
const app = new Hono<any>();
app.use("*", async (c, next) => { await next(); if (log) appendFileSync(log, JSON.stringify({ path: c.req.path + (new URL(c.req.url).search), code: c.res.status }) + "\n"); });
app.use("*", async (c, next) => { c.set("deps", { config: { LOOP_HUB: "1", LOOPS_DEVICE_KEY: seed }, loopDevice: fixtureDeviceSource(loops) }); await next(); });
app.onError((e: any, c) => c.text(String(e.message ?? e), e.status ?? 500));
app.route("/", loopDeviceRoutes());
const s = serve({ fetch: app.fetch, port: 0, hostname: "127.0.0.1" }, (info) => console.log(`hubapi on ${info.port}`));
void s;
