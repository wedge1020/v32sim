# Compressed cartridges (format 1.1)

**A trial, not an official format.** The number after the 1 belongs to Vircon32's author, who has not been asked yet: do not publish files of this kind as `.v32`
cartridges for everybody until that is settled. The stock emulator refuses them ("made for a more recent version of Vircon32"); `v32pack unpack` makes the ordinary cartridge.

A cartridge or BIOS whose program, textures and sounds are compressed one by one. v32sim, v32emu and whatever else uses `core/load.c` expand it into the ordinary ROM
when it is put in, and go on with that. A program cannot find out.

## v32pack

`make` builds `bin/v32pack` (C library only).

    v32pack pack   GAME.v32 GAME-packed.v32              lossless
    v32pack pack --lossy=qoa    GAME.v32 GAME-web.v32    long sounds as QOA: a fifth of their size
    v32pack pack --lossy=vorbis GAME.v32 GAME-web.v32    long sounds as Ogg Vorbis (needs ffmpeg): about a twelfth. --lossy=vorbis:Q, -1 to 10, for the quality (4)
    v32pack unpack GAME-packed.v32 GAME.v32
    v32pack list   GAME.v32

- `--from=SECONDS` (5): only sounds at least this long become lossy. Effects, and the single waves that V32SYNTH plays, have to stay exact.
- `--least=DECIBELS` (20): a sound that QOA would bring below this signal to noise ratio stays lossless. It does not apply to Vorbis, whose errors are shaped to be
  hard to hear, so that the number says little about them.
- Every part gets the method that makes it smallest. The result is expanded again and compared before it is written.
- A sound's length never changes, so loop points stay right. What is lossy stays so: keep the original cartridge.

## Which method

| | Sizes | Expanding, 256 MB of music (WebAssembly in Chromium, one computer) |
|---|---|---|
| lossless | V32Racer 69 %, ARCAVITA 48 %, HULLABAHUE 10 % | about 1 s |
| QOA | V32Racer 19 %, ARCAVITA 17 % | about 1 s |
| Vorbis | V32Racer 9 %, ARCAVITA 8 % | about 2.6 s |

The page or window stands still for that long when the cartridge goes in, and at every restart. Memory is what the ordinary cartridge needs, and the file's size on top.

## The file

Numbers are little endian words, as in every V32 file. The 128 byte header is that of format 1.0, but for:

| Word | |
|---|---|
| 3 | 1 (Vircon32 revision) |
| 24 to 29 | where the three sections are and how large, **in this file** |
| 30 | `PCK1`, 0x314B4350. A file of revision 1 without it is refused as before |
| 31 | CRC-32 of the ROM as it is expanded: its format 1.0 header, then each part's header and contents. Of a Vorbis part the bytes in this file count instead of its samples |

Then the program, the textures and the sounds, one behind the other. Each has the header it always had (`V32-VBIN` and words, `V32-VTEX`, width and height, `V32-VSND` and
samples: so the expanded size is known), and then: method, number of bytes, the bytes, zeros up to a multiple of 4.

| Method | |
|---|---|
| 0 stored | as it is |
| 1 deflate | RFC 1951, without a zlib or gzip header |
| 2 rice | sounds: below |
| 3 qoa | sounds: a complete QOA file, stereo ([qoaformat.org](https://qoaformat.org)). Integers only: the same samples on every host |
| 4 vorbis | sounds: a complete Ogg Vorbis file at 44100 Hz with exactly as many samples. Computed with floats: the last bit may differ between hosts, which no program can see |

An unknown method is refused, and so is a part that would grow to more than 1032 times its size.

### Rice

After FLAC, but simpler. Bits come from the high end of each byte. For every 4096 samples (the last block may be shorter): 2 bits say what the two channels are, then the first, then the second.

| | First | Second |
|---|---|---|
| 0 | left | right |
| 1 | left | left - right |
| 2 | right | left - right |
| 3 | (left + right) / 2, rounded down | left - right |

A channel: 3 bits, the order N (0 to 4) of the polynomial through the N samples before (fewer at the start of a block) that guesses the next one; then for every 256 samples 5 bits K.
K = 31: all are as guessed. Otherwise, for each sample, the difference D as the number 2D, or -2D - 1 if it is negative: that number divided by 2^K as so many 0 bits and a 1, then its
low K bits. K is 20 at most.

## In other programs

`core/pack.c` and `core/v32pack.h` need only the C library: `v32pack_expand()`. For Vorbis add `core/vorbis.c` and `core/stb/`, or your own `v32pack_unvorbis()`.
Tests: `tests/run_pack_tests.sh`.
