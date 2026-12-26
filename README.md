# SLOPLER

A sampler and slicer firmware for the M-VAVE FM-1 that pulls any loop from the
[SloppyLoops](https://sloppyloops.io) loop hub, in time and in key.

Browse the loop hub from the FM-1 itself: every loop arrives at your tempo and in your key, in whole bars, and plays
locked to the sequencer. The keys play slices or one sample across the keyboard; the black keys roll, reverse and
stutter; a step sequencer with ratchets, chance and per-step pitch plays the slices back. Drive, fold, crush, delay
and reverb, an LFO, MELODY (a tune and an 808 always in key), and every slice with its own settings.
SLOPLER leaves the SloppyLoops store on your FM-1 intact ([docs/STORE-SAFE.md](docs/STORE-SAFE.md)).

![SLOPLER browsing the loop hub](docs/img/screen-hub.png)

## Docs

- [docs/MANUAL.md](docs/MANUAL.md): playing it
- [docs/LOOPHUB.md](docs/LOOPHUB.md): how it talks to the hub (signed answers, Ed25519)
- [docs/KIT.md](docs/KIT.md): the `.slk` kit format
- [docs/STORE-SAFE.md](docs/STORE-SAFE.md): the flash layout
- [docs/DESIGN.md](docs/DESIGN.md): design notes

## Build

```bash
git clone --recursive https://github.com/sloppyloops/slopler
```

`base/` is [fm1-base](https://github.com/charlesvestal/fm1-base) (our fork
[sloppyloops/fm1-base](https://github.com/sloppyloops/fm1-base), branch `slopler`, adds one IP protocol for the
app's own WiFi stack). The app lives in `app/`; `app/tests/` has the host simulator tests and `tools/emu/` the
emulator harness.

## Status

Pre-release. SLOPLER is not in the SloppyLoops store catalog yet.

## License

MPL-2.0 (see [LICENSE](LICENSE)), like fm1-base. Built on fm1-base (Charles Vestal) and felucca-bsp (Leo Kuroshita);
the hub's signatures are checked with TweetNaCl's Ed25519 (public domain).
