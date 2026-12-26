# SLK1: a SLOPLER kit

One file holds what a bank holds: up to 8 samples in IMA ADPCM, their slices and their waveform
pictures. `tools/sdpack.py` writes it. The FM-1 receives it over the network, writes it into a bank
in its flash, and plays it in place. All numbers are little-endian.

```
offset  size  field
0       4     "SLK1"
4       2     version (1)
6       2     header size (1024)
8       4     total size in bytes (header + data)
12      4     CRC-32 (zlib's) of bytes 16 .. total: the whole kit but these first 16 bytes
16      24    name, ASCII, zero-padded
40      2     BPM x 10 (0: not known)
42      1     number of samples (1..8)
43      1     flags (0)
44      20    0
64      8 x 120  sample entries (unused ones all zero)
1024 .. total    data: each sample's nibbles, its checkpoints and its overview, 4-aligned
```

## Sample entry (120 bytes)

```
0    4   nibbles' offset (from the kit's start)
4    4   length in samples
8    4   rate (Hz)
12   4   checkpoints' offset: one 4-byte checkpoint per 128 samples (sdcore engine/ima.h)
16   4   overview's offset: 240 pairs of int8 (min, max), the sample from start to end
20   1   slices (0 = none, 2..16)
21   1   root note (MIDI, for chromatic play; 60)
22   2   flags: bit 0 loop (a loop: its BPM is the kit's)
24   64  slice starts: 16 x u32 sample index (slice k starts at mark[k]; mark[0] = 0)
88   16  name, ASCII, zero-padded
104  4   CRC-32 of the sample decoded (int16 LE PCM): the packer's own decode, for tests to
         prove the device's decoder gives the same samples
108  12  0
```

## Why this shape

- **The header comes last when the kit is written to flash.** The FM-1 erases the bank, writes the
  data from byte 16 on, checks the CRC over what it reads back, and only then writes the first 16
  bytes (the magic). A power cut or a lost download leaves no "SLK1" there, so the bank reads as
  empty and the other bank stays the one playing.
- **The ADPCM is read in place,** through the flash's XIP window, so nothing is copied to RAM. The
  checkpoints let a voice start anywhere by decoding at most 128 samples.
- **Slices are sample indices,** turned into fractions of the sample when a kit loads. The sdcore
  engine keeps them as fractions of start..end, so a crop keeps the cuts where they were.
