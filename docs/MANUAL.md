# SLOPLER manual

SLOPLER turns the FM-1 into a sampler: **a kit of four parts**, each playing one sample. The samples come
from your library over WiFi, and you browse them with one knob. A step sequencer works by pick and place.
It boots with a demo: a break on parts 1 and 3, a chord stab on parts 2 and 4.

## The keys

| Keys | |
|---|---|
| **White keys** | the current part's slices, 1 to 16, with velocity. A sample without slices plays across the keys, chromatically. Whatever you play is **the pick**. |
| **Black keys 1–4** | the four parts: pick one, and hear it |
| **Black keys 5–11**, held | act on what is sounding now (all parts, the last half second of the mix, in time): ROLL 1/8, 1/16, 1/32 repeat the last 1/8 (1/16, 1/32) of a beat at the tempo; REVERSE plays the mix backwards from the press; HALF SPEED an octave down; TAPE STOP slows it to a standstill; DELAY THROW sends the part into the delay |

**A slice's own values.** Hold a slice and turn LEVEL, DECAY or REVERB: that slice gets its own value. Hold the
slice and press HOME to give it the part's values again.

## The buttons

| Button | |
|---|---|
| **HOME, FX, SEQ, GLO** | the four pages |
| **PLAY** | start / stop the sequencer |
| **REC** | record what you play into the running sequencer (to the nearest step) |
| **EDIT** | mute / unmute the current part |
| **LFO** | tap tempo |
| **ARP** | MELODY (below); again: TUNE ↔ 808 |
| **ENV** | SONG: the melody's patterns in a row, or this one round and round |
| **OCT- / OCT+** | the octave; on SEQ, the page of 16 steps |
| **SAVE** | save now. SLOPLER also saves by itself, a few seconds after a change, while stopped. |
| **MASTER** | the volume |

## The pages

Every page has six controls. **ALGO** and **PRESET** are on the first row, **K1 to K4** on the second.

**HOME (the part):**

| Control | |
|---|---|
| ALGO, PLAYS AS | LOOP SYNCED · LOOP · WHOLE, ONCE · AT HITS (its cuts) · 2..16 EVEN SLICES. A new sample plays WHOLE, ONCE: turn up once for its cuts |
| PRESET, SAMPLE | **the library** (below) |
| K1 | level |
| K2 | decay (FULL, or 4 s down to 20 ms) |
| K3 | the kit's pitch (all four parts) |
| K4 | reverb send |
| SELECT | the slice (heard) |

The waveform shows the part's sample, its slices, and every playhead.

**FX:**

| Control | |
|---|---|
| ALGO, COLOUR | the kit's colour: off, drive, fold or crush, on all four parts |
| PRESET | its amount |
| K1 | the part's delay send |
| K2 | the delay's time, in beats (1/16 to 1/2, dotted, triplet) |
| K3 | the delay's feedback |
| K4 | the reverb's size |

The picture shows a sine through the colour, and this part's echoes over its reverb tail.

**SEQ (the four tracks, pick and place):**

- **Tap a white key:** places the pick on that step (tap again: it's gone).
- **Hold SEL:** the white keys are pads again, to audition and pick without leaving the grid.
- **Hold a step:** K1 its slice, K2 velocity, K3 pitch, K4 ratchets, PRESET its chance.
- **ALGO:** rotates the track.
- **PRESET → FILL:** writes the track from the sample's own timing; **←** clears it.
- **K1 to K4:** tempo, swing, this part's length (tracks of different lengths drift: polymeter), and the step (1/8, 1/16, 1/32).

**MELODY (the ARP button): a tune and an 808, always in key**

The white keys are the steps of the scale, so there is no wrong note. **REC** and PLAY: what you play stays in the pattern.
The sampler's four tracks play on under it, and the held black keys (rolls, reverse, half, tape stop) act on all of it.
Black keys 1–4 go back to the parts.

| Control | |
|---|---|
| ARP | the other voice: TUNE or 808 |
| ALGO | the sound: BRASS, SUPER SAW, DARK, PLUCK, PAD; the 808 CLEAN, DIRTY, ANGRY |
| PRESET | right: a new idea. Left: back to what was there; again: empty (and that can be undone too) |
| K1, K2 | level, decay |
| K3, K4 | the key; the scale: PHRYGIAN, HARMONIC MINOR, MINOR, RAGA |
| SELECT | the pattern, 1 to 8. While it plays, the next one starts when this one is round. An empty one starts with an idea of its own, in the same key |
| ENV | SONG: all patterns that have something, in a row |
| SEL | undo the last idea |
| EDIT | mutes the voice in hand |

Hold one 808 key and press another: it slides there. A pattern is one bar, or two when it has notes in the second (or
the longest of the sampler's tracks does). The patterns hold the melody; the sampler's tracks are the same under all of them.

**GLOBAL:**

| Control | |
|---|---|
| ALGO, KIT | (kits came from slopler-serve, retired 25-12: the hub's loops are on HOME → PRESET) |
| PRESET | MIDI channel |
| K1 | clock: internal or MIDI |
| K2 | the kit's tuning (cents) |

The page also shows the four parts' samples, the hub, a load's progress, and the CPU (load, peak, late blocks, cores).

## The library (HOME → PRESET): the loop hub

Turn PRESET and the part's sample changes. After the demo's two samples come the **loop hub's** public loops, listed for
the song you play: in its key first (MELODY's key and scale; drum loops with them), then the nearest tempo.

1. **The name shows at once.** The browse starts from the sample the part has.
2. **Its first bar plays right away,** at the song's tempo and in its key (a newer turn replaces it).
3. **Rest on it for a second and a half** and the whole loop loads and is kept. The part plays the preview meanwhile,
   and its last sample stays until the new one is checked whole.

A kept hub loop comes **at your tempo, in your key, whole bars**: the hub stretches and transposes it before it is
sent, so the part plays it **LOOP SYNCED** at its own speed, and it stays in time with the sequencer and the other
parts. Change the tempo later and it follows (sped up or slowed down, as any synced loop); browse to it again to get
it at the new tempo, in key. Drum loops are never transposed.

There is nothing to save. The four parts' samples share **136 KB** of flash (the rest of that memory is the
SloppyLoops store's: SLOPLER leaves it alone, so the store stays on your FM-1). The hub sends a loop at the best
quality that fits the room there is (22, 16 or 11 kHz); when even that is too long it sends **fewer whole bars**
("KEPT, CLIPPED"): never a loop cut mid-bar.

**The network.** SLOPLER joins the WiFi the SloppyLoops site set your FM-1 up for (or the one joined over USB:
`fm1_remote.py wifi join NAME PASSWORD`) and asks fm1.sloppyloops.io. Every answer is signed by the hub and checked on
the FM-1 before anything is kept: a damaged or changed download is refused ("LOAD FAILED: BAD SIG"), and what played
before keeps playing. The words you may see: NO WIFI, NO HUB, NO ROOM, BAD SIG, CUT (try again), SLOW.

(Until 25-12 SLOPLER loaded from **slopler-serve** on your own network; that is retired: tools/legacy/.)

## With the Brick (SLOPLER on the TrimUI Brick)

Plug the FM-1's USB into the Brick. There is nothing to choose: the screen says BRICK, the FM-1's own sound stops and its
keys play the Brick. Tempo, key and scale come from there, and the keys light up with what is in the song: red is sounding.
Pull the cable, or close SLOPLER on the Brick, and within two seconds the FM-1 plays alone again, in the same tempo and key.

**Without a cable:** both on WiFi (the same, or the FM-1's router behind the one the Brick is on) and SLOPLER open on the Brick, press **GLOBAL**, then **SEL**. Everything below works the
same. **GLOBAL** again: alone. When the WiFi drops, the FM-1 plays on alone and joins again if the Brick is back within twelve
seconds; what was held is let go. A cable to the Brick wins; a cable to a computer or charger changes nothing.

| | Alone, on MELODY | On the Brick |
|---|---|---|
| Black 1–4 | the four parts | TUNE, 808, SAMPLE, DRUMS: what the white keys play |
| White keys | steps of the scale | the same (TUNE 15, 808 8); the sample's slices; the drums |
| Black 5–7, held | rolls 1/8, 1/16, 1/32 of the mix | the same rolls, of what is in hand: the drum, the 808, else the sample |
| Black 8–11, held | reverse, half speed, tape stop, delay throw | the same; the delay throw is the Brick's ECHO |
| SELECT | the pattern | the pattern |
| PRESET | right a new idea, left back | the same |
| ALGO | the sound | the vibe; with DRUMS: which drum (kick, snare, hat, extra, perc) the steps and rolls are |
| K1, K2 | level, decay | loud, decay |
| K3, K4 | key, scale | room, echo (key and scale are the Brick's) |
| ENV | SONG | SONG |
| SEL | undo | undo |
| EDIT | the voice in hand off / on | the same |
| ARP | TUNE ↔ 808 | the same |
| SEQ | the steps | the steps of the tune, the 808, the sample or a drum; OCT: the bar. **A step held:** K1–K4 are that hit's loudness, roll, chance and slice (note, sound); SELECT its size, ALGO its pitch, PRESET backwards. A hit tapped is gone |
| OCT −, + | octave | with SAMPLE: smaller, bigger slices on the keys, up to the whole sample |
| SAVE held, OCT −, + | – | a bar less, a bar more (a copy) |
| FX | the effects' page | the held effects: on the sample, or on everything |
| PLAY, REC | play, record | the Brick's |

## MIDI

- **Notes in:**
  - **OMNI:** notes play the current part.
  - **Channel N:** parts 1 to 4 listen on N, N+1, N+2, N+3.
- **Note numbers:** C2 (36) and up are the slices. A part without slices plays the note's pitch.
- **Out:** the keys send their notes over USB and Bluetooth MIDI. The internal clock sends clock, start and stop.
- **CLOCK → MIDI:** SLOPLER follows clock, start and stop coming in.
