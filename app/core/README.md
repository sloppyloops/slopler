# sdcore: the shared sample engine

One engine, two instruments:

- **Sample Drum** (Erica Synths hardware, our own firmware: synthhacker `sampledrum/fw`)
- **SLOPLER** (M-VAVE FM-1, network sampler: `~/dev/playground/slopler`)

Voices, the Fraction-style slicer (rules, rolls, locks, pattern), envelopes, drive / fold / crush,
delay and plate reverb. Portable C99: no hardware, no libc, no libm, no allocation, float32 only,
built with `-ffp-contract=off` so every target computes the same numbers.

`engine/` was imported with its history from synthhacker `sampledrum/fw/engine` at e2e4dad.

## Rules for changes

1. **The golden renders stay identical** (`tests/golden_test.c`): with the default configuration
   (48 kHz, PCM16 samples, two instances) Sample Drum's output is the same bit for bit. A change
   that must alter the sound is its own commit that re-records the hashes and says why.
2. Everything a target needs differently is a compile-time setting with Sample Drum's value as the
   default (`SD_RATE`, `SD_INSTANCES`, the delay's length, sample formats ...), never a fork.
3. `tests/run.sh` passes with clang (Mac) and gcc (Pi / hand).

## Using it

Both firmwares carry it as a git subtree at the same path's contents:

    git subtree add  --prefix=core ~/dev/playground/sdcore main --squash   # once
    git subtree pull --prefix=core ~/dev/playground/sdcore main --squash   # take improvements
    git subtree push --prefix=core ~/dev/playground/sdcore <branch>        # give improvements back
