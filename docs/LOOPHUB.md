# SLOPLER and the loop hub: the contract (v1, 25-12-2026)

A Slopler owner pulls any public hub loop onto the FM-1, and it plays **in time and in key**: the hub delivers the
loop already at the song's tempo (whole bars, sample-exact) and, on request, in the song's key. The FM-1 never
time-stretches or pitch-shifts: it plays what it gets at its own tempo, at ratio 1.

The FM-1 talks only to the device mirror `http://fm1.sloppyloops.io` (plain HTTP/1.0, port 80; Caddy proxies the two
paths below to hub-api). Everything it uses is behind hub-api's `loop_hub` flag (`LOOP_HUB=1`): with it off, both
paths answer 404 and SLOPLER says "NO HUB".

## Trust: signed answers, SHA-256 per file

Plain HTTP can be changed on the way, so every answer carries a trailer the FM-1 checks before it uses a byte:

```
body ... | "SLS1" | u32 body_len | 64-byte Ed25519 signature
```

The signature is over the message `SLS1\n<binding>\n<hex sha256(body)>` where `<binding>` is the request as the FM-1
made it (below), so an answer for another loop, tempo, key or page is refused. The key is the **loops device key**
(hub-api env `LOOPS_DEVICE_KEY`, a 32-byte Ed25519 seed in hex; never in the repo). Its public key is compiled into
SLOPLER (`app/hubkey.h`). Tests and the emulator use the dev key in `tools/hubkey-dev.txt` (a test key, public on
purpose). This is the catalog pattern of `deploy/prod/fm1-device-publish.sh` (Ed25519 over a body that names
SHA-256s), signed per answer because tempo and key are the listener's, so the variants cannot all be pre-signed.
The catalog key itself never goes on the server.

The FM-1 hashes the body as it arrives (SHA-256), writes it to the pool, and only after the signature checks does it
write the kit's first 16 bytes (the SLK1 commit, docs/KIT.md). A bad or cut answer leaves nothing that plays.

## 1. The index: `GET /api/loops/device?bpm=<bpm x100>&key=<0..11|x>&scale=<name|x>&tag=<tag|x>&page=<n>`

Binding: `index|<bpm>|<key>|<scale>|<tag>|<page>` (the query's values as sent, `x` for "any").
Answer: `application/octet-stream`, little-endian:

```
0   4   "SLX1"
4   2   version (1)
6   2   entries in this page (0..16)
8   2   page
10  2   pages
12  4   total loops matching
16  ... entries x 64 bytes
        0   16  id, ASCII (the loop's /l/<id>), zero-padded
        16  4   bpm x 100 (the loop's own, exact: bars x 4 beats at this bpm == its length)
        20  1   bars (1..64)
        21  1   key 0..11 (C..B), 255 = atonal (drums, fx: never transposed)
        22  1   scale: index in KEY_SCALE_NAMES (hub-api loops/share.ts), 255 = none
        23  1   role bits: 1 drums, 2 bass, 4 keys, 8 pad, 16 lead, 32 vocal, 64 fx
        24  24  name, ASCII (the user's, folded to ASCII), zero-padded
        48  4   SLK size at the loop's own tempo and key at 22050 Hz (for "fits": the FM-1 asks with max=)
        52  1   slices (0..16)
        53  11  0
```

Order: the loops **in the asked key** first, by scale family (a minor-family scale: minor, dorian, phrygian, harmonic,
pent-minor, blues; a major one: major, mixolydian, pent-major): the same root in the same family, or the relative root
across families (C minor with Eb major); atonal loops with them. Then the same root in the other family, then the other
keys. Within each, the nearest tempo first (|log2(loop/asked)|), then the newest. (Every loop comes at the asked tempo
anyway: the key is what the listener can't change.) 16 a page. Only public loops (consent, not hidden by a report:
loop-hub p1) whose metadata says `bars` is a whole number >= 1 and whose length is exact (loop-hub-meta's invariant).
`scale` is any of hub-api's KEY_SCALE_NAMES (loops/share.ts) or `x`.

## 2. One loop as a kit: `GET /api/loops/<id>/slk?bpm=<bpm x100>&semis=<-6..6>&max=<bytes>`

Binding: `slk|<id>|<bpm>|<semis>|<max>`.
Answer: one SLK1 kit (docs/KIT.md) of one sample, then the trailer. `Content-Length` = kit + 72.

- The audio: loop-hub-meta's renderer (`/api/loops/:id/wav?bpm=&key=`'s, pitch-preserving tempo, formant-safe
  transposition, max +-6 semitones), mono, at the target tempo: **exactly bars x 4 x 60 / bpm x rate samples**
  (rounded once, the same rounding as the meta lane's samples_per_bar). `semis` = 0 for atonal loops whatever is asked.
- The rate: the highest of 22050, 16000, 11025 Hz whose kit fits `max` bytes (the FM-1's free pool). None fits:
  `413` with the body `bars-that-fit=<n>` (the FM-1 then asks again with `&bars=<n>`, the first n bars, n a divisor).
- Slices: the loop's stored slice points (loop-hub-meta), scaled to the new length, at most 16, mark[0] = 0; none
  stored: 2 x bars equal slices (eighths of a bar for 1 bar).
- Kit header (all existing SLK1 fields as sdpack writes them, plus, in the reserved bytes 44..63):
  `44 u8 bars`, `45 u8 key (after transposition; 255 atonal)`, `46 u8 scale`, `47 u8 flags (bit 0: from the hub)`,
  `48 u32 bpm x 100`, `52 12 bytes: the loop id's first 12 characters, zero-padded` (the header ends at 63: the
  first sample entry starts at 64; the whole id is bound by the signature through the request). Byte 40 (BPM x 10) is the same tempo rounded. Sample flags bit 0
  (loop) set. Name = the loop's name, cut to 24 / 16.
- Encoding: IMA ADPCM exactly as tools/sdpack.py `ima_encode` (nearest nibble, checkpoint every 128 samples), overview
  as `overview()`, CRC-32 as sdpack. hub-api's TypeScript packer must give byte-identical kits to sdpack.py for the same
  PCM: golden fixtures in its tests.
- Deterministic (same request, same bytes): cached by (id, meta_version, bpm, semis, rate, bars).

## 3. On the FM-1 (as built: app/net.c, app/hub.c)

- HOME's PRESET (the part's library): the demo's two samples, then the index for the song (bpm = SLOPLER's tempo,
  key/scale = MELODY's; asked again 2 s after either changes, and every 5 minutes).
- Landing on a loop: its preview (`bars=1`, `max` = the 16 KB preview buffer) plays at once, in time and in key.
- Resting 1.5 s on it: the kit for the song's tempo and key (`semis`: the loop's root onto the song's, a major-family
  loop onto the relative major of MELODY's minor-family scale; atonal: 0) into the part's pool space (`max` = the
  longest free run there); 413: asked again with `bars=` the hub's answer. Kept, the part plays it LOOP SYNCED (its
  exact bpm x100 from byte 48, so ratio 1 at the asked tempo: no drift).
- Tempo changed later: the part keeps playing it synced (varispeed, as any synced loop); browsing to it again gets it
  at the new tempo, in key.

## Errors the FM-1 shows (one word each)
NO WIFI, NO HUB (404: flag off), NO ROOM (413 even at 1 bar), BAD SIG, BAD SIZE, CUT (connection lost: try again),
SLOW (no byte for 5 s).
