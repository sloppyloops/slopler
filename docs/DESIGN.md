# SLOPLER: a network sampler for the FM-1 (design draft, 11-12-2026)

Our first own firmware: a sampler that loads its kits over WiFi, with a slicer on board.
Built on fm1-base (`base/`, submodule, MPL-2.0) and felucca-bsp. Licence: MPL-2.0.

## 1. What already exists (research summary)

| Firmware | How samples get in | Format | User capacity | Slicer | Licence |
|---|---|---|---|---|---|
| CHOPPAH (profikid/fm1-break-choppah) | USB SysEx from a web page; baked in | IMA ADPCM 22.05k | ~344 KB (~31 s) | grid, snapped to onsets (offline, in the browser) | MPL |
| LOOM-8 (charlesvestal/fm1-loom) | USB SysEx; SD-card build | IMA ADPCM 4-48k | 200 KB | stored points + full editor on the device | MPL files, GPL build |
| SLOOP (isod89/sloop-fm1) | USB SysEx | IMA ADPCM | 4 x 80 KB | on-device AUTO (onsets) + grid | GPL |
| Cut-A-Dor | USB; baked in | IMA ADPCM 16k | 3 x 80 KB | minimal | GPL |

Gaps nobody fills:
- No firmware loads samples over the network. They all need Chrome, a USB cable and SysEx.
- Nobody loads while playing, because flash writes stall the audio.
- Only SLOOP slices automatically on the device, and it is GPL.
- Flash caps every one of them at about 30 s. With network loading, the flash becomes a cache in front of a big library.

## 2. Platform constraints (measured by fm1-base and fm1-radio)

- **Flash (1 MiB):** boot 16 KB, app slot 0x4000-0x97000 (581 KB), data area 0x97000-0xE0000 (292 KB), XDATA1 0xE5000-0xFC000 (92 KB). Note that 0xF4000-0xFA000 inside XDATA1 is R, reserved for SloppyLoops Boot and the thin launcher: **never write it**.
- **JieLi WiFi (TCP/HTTP, DNS):**
  - Costs about 300 KB of flash, leaving about 170 KB of code for the app.
  - Static RAM: only a few KB are left.
  - Heap: 272 KB, of which about 100 KB is WiFi's baseline. That leaves about 170 KB for the app, and about 20 KB must always stay free or sends fail.
  - Take the big blocks once at boot, because the heap fragments after a WiFi restart.
- **fm1-base's own WiFi:** +19 KB, but UDP only (no TCP, no DNS). It cannot reach a web server.
- **Flash writes with WiFi up:** the network runs cooperatively from the main loop. Do one erase slice or a few page writes per pass, never seconds of flash work (the access point drops the unit). The new base has `FM1B_ERASE_SLICED`, which erases in ~1 ms windows with the audio running.
- **Throughput:** pace downloads at ≤ ~48 KB/s. At full speed, data corruption and drops were seen. Plain HTTP means a CRC on everything.
- **No WiFi model in the emulator.** The host simulator has a stand-in. fm1-radio's browser build lets the page do the `fetch()` and feed the app's ring. That is the pattern for testing here.

## 3. SloppyLoops store/boot facts (from Claw, 11-12)

- The bootloader has no WiFi.
- The store app (WiFi, runs from RAM) and the thin launcher (in R at 0xF4000; one plain HTTP GET of a signed store) do.
- **WiFi credentials (SLW1)** are already on 200+ units through the website onboarding: 128 B records at 0xFF000, newest `seq` wins.

  | Offset | Field |
  |---|---|
  | 0 | "SLW1" |
  | 4 | version |
  | 5 | ssid_len |
  | 6 | record length (u16) |
  | 8 | seq (u32) |
  | 12 | SSID[32] |
  | 44 | PMK[32] |
  | 124 | CRC-32 |

  => **Zero-setup WiFi for the sampler**: read SLW1 and join with the PMK, given as a 64-hex PSK. Spec v0.3 moves this to a WIFI record in R (§2.6.4); read both.
- **Conflict:** the store's flash slots are 0x9F000 and 0xBD000 (112 KiB each), inside our data area. A sampler that uses the data area overwrites the stored store. The thin launcher (R) can fetch the store again, but it is still emulator-only.
- "Bootloader fetches the kit for the app" is possible only through the store app, needs a parked spec change. Not for v1.

## 4. Design

### Architecture
```
 sample source (any audio)            FM-1 (SLOPLER)
 ┌──────────────────────┐   HTTP/1.0  ┌───────────────────────────────────────────┐
 │ slopler-serve / site │ ──────────► │ net task: GET, Range resume, CRC          │
 │  decode, resample,   │  kits/*.slk │   └─► RAM ring 16 KB ─► main loop:        │
 │  onsets, ADPCM,      │  index.json │        sliced erase + 256 B page writes   │
 │  waveform overview   │             │        into the INACTIVE bank             │
 └──────────────────────┘             │ engine: 8 voices, ADPCM read from flash   │
                                      │   (XIP, checkpoint per 128 samples)       │
                                      │ slicer: grid / AUTO onsets / manual nudge │
                                      └───────────────────────────────────────────┘
```

### Kit format "SLK1"
- **Header:** magic, version, name, BPM, number of samples. Per sample: rate, length, root, loop mode, slices (up to 32 points as u32 sample offsets) and a 240-column min/max waveform overview.
- **Data:** IMA ADPCM mono with a checkpoint every 128 samples (predictor and index). This is LOOM-8's idea, written fresh under MPL.
- **Integrity:** a CRC-32 over the whole kit, and the header committed last, so a power cut or an interrupted download leaves the old kit intact.
- The server avoids the "AT at 0xF06" pattern in XDATA sectors.

### Flash layout (proposal)
- Bank A 0x98000-0xBB000 (140 KB) and bank B 0xBB000-0xDE000 (140 KB). Settings sit at 0xDE000 and 0xDF000 (A/B), and the platform's objects go in XDATA2.
- One kit plays from the active bank while the next one downloads into the other. The switch happens at a bar or at a key press.
- That gives about 12.7 s of 22.05 kHz audio per bank, or one 25 s kit if both banks are joined (no loading while playing then).
- XDATA1 (minus R) is left alone in v1.

### On the device
- **Keys:** the 16 white keys play the slices (two banks of 16 with OCT). Chromatic mode plays one sample across the keys.
- **Black keys:** performance FX (roll 1/8, 1/16, 1/32, reverse, stutter, tape stop, gate, filter).
- **Screen:** the waveform with slice markers. SELECT picks a slice; the knobs set its start and end, pitch and decay, reverse and loop.
- **Slicer modes:**
  - GRID: 2-32 slices.
  - AUTO: our own onset detector over the ADPCM, with a sensitivity setting.
  - MANUAL: nudge points, add or remove them, zoom.
- **Browser page:** the kit list from `index.json`, LOAD into the inactive bank, a progress bar, and SWAP.
- MIDI in over USB and TRS: notes to slices, CCs to parameters.

### Sample source
- `server/slopler_serve.py` runs on the Mac, the Pi or hand. Point it at a folder of WAV/MP3/AIFF files. It builds and caches `.slk` kits and serves `index.json` and the kits over plain HTTP. It also advertises itself on the LAN with a UDP broadcast, so no URL needs typing.
- Later: kits hosted on fm1.sloppyloops.io (HEAD lane), and a phone page to drop files.

### Testing
- **Host simulator:**
  - The net layer is stubbed to read kits from a local folder.
  - Scripted tests cover the kit parser, the CRC and torn writes, the bank swap, the ADPCM decoder against a Python reference, and the slicer.
- **Browser build:** like fm1-radio, the page fetches the kit and feeds the ring.
- **Real WiFi:** only verifiable on a unit. By our rule, that comes last, as one numbered checklist once everything else is green.

## 5. Measured (12-12-2026)

- **Device build** (JieLi clang, pi32v2, via Docker on the Mac): image 244 KB of 581; RAM 63 of 96 KB;
  pool 289 of 344 KB (210 KB of it delay + reverb). All fm1-base gates pass: no soft double, own
  Bluetooth stack (nothing of JieLi's), register access through felucca-bsp only.
- **fm1-emu, cycle-accurate (`FM1_STRICT=1`)**, the real `.fwsc`: keys, MIDI notes and the sequencer
  play. Worst case (drive at 4x oversampling, fold, crush, delay, reverb, rolls on every one of 16
  steps): **CPU 35 %, 0 late blocks** (docs/img/emu-stress-global.png).
- **Host simulator** (`tests/smoke.txt`, `tests/kit.txt`): pages, slice locks, sequencer, save and
  reboot, a 216 KB kit across both banks, a damaged kit refused by its CRC.

## 6. The network: decided

JieLi's WiFi needs ~276 KB of the pool, which delay and reverb hold, and it can't sit beside
Bluetooth MIDI. fm1-base's own WiFi stack costs ~19 KB and runs beside Bluetooth, but speaks UDP
only. So SLOPLER loads kits over UDP from **slopler-serve** on the local network (the Pi is always
on; it can relay kits from sloppyloops.io). The WiFi credentials come from the website onboarding's
SLW1 record (SSID + PMK), which is exactly what the own stack keeps (`wn_net`: SSID + PMK).
