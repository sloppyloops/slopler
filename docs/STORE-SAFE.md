# SLOPLER beside the SloppyLoops store (store-safe, 25-12-2026)

The SloppyLoops store keeps a copy of itself on the FM-1 in a picker slot: A [0x9F000, 0xBB000) or B [0xBD000, 0xD9000)
(112 KiB each, fm1-picker `sloppy_catalog.PICKER_SLOTS`). Boot's launcher lives in R [0xF4000, 0xFA000) and the WiFi
record (SLW1) in the key sector 0xFF000. Until 25-12 SLOPLER's sample pool ran 0x97000..0xD5FFF (252 KiB) and its project
and slot table sat at 0xD8000 / 0xD6000: across both picker slots, so the first sample it loaded erased the store.

## The rule it keeps

**Slot-native** (coverage-100/COVERAGE-100.md "What covered means"): the firmware's extents and every write it makes leave
a whole picker slot, here **B**, and none reach R or the key sector (the launcher gate's rule too).

## The layout

| region | what | written by |
|---|---|---|
| 0x004000.. (the package) | the app, 336,508 B | the install only |
| 0x097000..0x0B8FFF | the sample pool, 136 KiB (34 sectors) | net.c, only through kit.c `safe_erase_begin` / `safe_write` |
| 0x0B9000..0x0BAFFF | the project (A/B) | storage.c |
| 0x0BB000..0x0BCFFF | the slot table (A/B) | storage.c |
| **0x0BD000..0x0D8FFF** | **the store's keep slot B: never touched** | nobody |
| 0x0DA000..0x0DBFFF | the WiFi record (SLW1 taken in once) | storage.c |
| 0x0DC000..0x0DDFFF | the panel | storage.c |
| 0x0DE000..0x0DFFFF | Bluetooth | storage.c |
| 0x0E0000..0x0E4FFF | fm1-base's own: the update's staging (erased at the boot after an install), the crash log, the debug stats | fm1-base |
| 0x0E5000..0x0E6FFF | the melody (A/B) | storage.c |
| 0x0FC000..0x0FDFFF | the tracks (A/B) | storage.c |
| 0x0F4000..0x0F9FFF (R), 0x0FF000 (key) | Boot's launcher, the WiFi record | never written (the key sector is read: SLW1) |

Picker slot A is inside the pool, so a store kept in A is lost when the pool fills: the catalog must say "keeps the store
in slot B" (fm1-picker `picker_slot` returns 0xBD000 for this footprint).

The layout before is read once (app.c `legacy_load`: storage.c's record checked, the highest seq) and kept at the new
place; a pool sample past 0xB9000 falls back to the demo's. Nothing is written in the old places again.

## Proof

| what | where | result |
|---|---|---|
| a guard on every pool erase/write: refuses B, R, the key sector, counts it (`expect store_refused 0`) | app/kit.c `store_safe` | every test: 0 refused |
| host simulator, a seeded image, every load (preview, keep, 413 -> fewer bars, a new tempo) and save, then a sector diff | tests/hub.sh (tools/store_safe.py check --host) | only pool, project, slots, melody, tracks changed; B and R byte-identical |
| the same against hub-api's real routes (PR #4174) | `HUBAPI=... tests/hub.sh` | same |
| 8 damaged answers: nothing kept, no SLK1 commit in the pool, store-safe | tests/hub-faults.sh | 8/8 refused |
| the old layout moved: B byte-identical after the move | tests/legacy.sh (an old build's host sim) | the new build wrote 0xB9000 and 0xBB000 only |
| **the real .fwsc in fm1-live on P25Q80 (85 60 14) and UC25HQ80 (B3 60 14)**: a seeded 1 MiB image, a journey through every save, a second boot, every byte compared | tools/emu/store_emu.py | both chips: B, R, the key sector byte-identical; changed only project, slots, WiFi, Bluetooth, melody, tracks, fm1-base's staging; the second boot kept tempo 120 and the sample |

Not in the emulator: the pool's own writes, which come only over WiFi, and fm1-live's emulated radio does not carry
fm1-base's own WiFi driver (its channel hook is the m-apps loader's; the unit tuned twice and never sent a frame). They
are proven in the host simulator (same code) and bounded by the guard above.
