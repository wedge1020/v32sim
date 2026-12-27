# Compressed cartridges (format 1.1)

**A trial, not an official format.** The number after the 1 belongs to Vircon32's author, who has not been asked yet: do not publish files of this kind as `.v32`
cartridges for everybody until that is settled. The stock emulator refuses them ("made for a more recent version of Vircon32"); `v32pack unpack` makes the ordinary cartridge.

A cartridge or BIOS whose program, textures and sounds are compressed one by one. v32sim, v32emu and whatever else uses `core/load.c` expand it into the ordinary ROM
when it is put in, and go on with that. A program cannot find out.

## v32pack

`make` builds `bin/v32pack` (C library only).

    v32pack pack   GAME.v32 GAME-packed.v32              lossless
    v32pack pack --lossy=qoa    GAME.v32 GAME-web.v32    long sounds as QOA: a fifth of their size
    v32pack pack --lossy=vorbis GAME.v32 GAME-web.v32    long sounds as Ogg Vorbis: about a twelfth. --lossy=vorbis:Q, -1 to 10, for the quality (4)
    v32pack unpack GAME-packed.v32 GAME.v32
    v32pack list   GAME.v32

- Vorbis needs `oggenc` (package vorbis-tools, for instance `brew install vorbis-tools`) or an `ffmpeg` with libvorbis, which Homebrew's is not. Only to pack, not to play.
- `--from=SECONDS` (5): only sounds at least this long become lossy. Effects, and the single waves that V32SYNTH plays, have to stay exact.
- `--least=DECIBELS` (20): a sound that QOA would bring below this signal to noise ratio stays lossless. It does not apply to Vorbis, whose errors are shaped to be
  hard to hear, so that the number says little about them.
- Every part gets the method that makes it smallest. The result is expanded again and compared before it is written.
- A sound's length never changes, so loop points stay right. What is lossy stays so: keep the original cartridge.

## Which method

| | V32Racer (270.7 MB) | ARCAVITA (239.7 MB) |
|---|---|---|
| lossless | 188.2 MB | 114.2 MB |
| QOA | 52.7 MB | 40.7 MB |
| Vorbis | 23.6 MB | 19.6 MB |

Program, textures and short sounds are expanded when the cartridge goes in. **Sounds of two seconds (88,200 samples) or more stay compressed**: the SPU expands about a
tenth of a second at a time, just before it is played, also from the middle of a sound. That costs the host some hundredths of a millisecond a frame, no cycles of the
console, and a program cannot tell. Ten seconds after a sound was last on a channel its samples are given back, so that V32Racer with Vorbis takes 90 MB of memory
instead of 528. A program can go to any place in a sound at once. (In lossless files of 20261226, method 2, the first jump far ahead takes up to a tenth of a second.)

## The file

Numbers are little endian words, as in every V32 file. The 128 byte header is that of format 1.0, but for:

| Word | |
|---|---|
| 3 | 1 (Vircon32 revision) |
| 24 to 29 | where the three sections are and how large, **in this file** |
| 30 | `PCK2`, 0x324B4350. A file of revision 1 without it is refused as before |
| 31 | CRC-32 of this whole file, with this word as 0. Files marked `PCK1`, from the first trial, have another checksum here, which is not looked at |

Then the program, the textures and the sounds, one behind the other. Each has the header it always had (`V32-VBIN` and words, `V32-VTEX`, width and height, `V32-VSND` and
samples: so the expanded size is known), and then: method, number of bytes, the bytes, zeros up to a multiple of 4.

| Method | |
|---|---|
| 0 stored | as it is |
| 1 deflate | RFC 1951, without a zlib or gzip header |
| 2 rice | sounds: below |
| 3 qoa | sounds: a complete QOA file, stereo ([qoaformat.org](https://qoaformat.org)). Integers only: the same samples on every host |
| 4 vorbis | sounds: a complete Ogg Vorbis file at 44100 Hz with exactly as many samples. Computed with floats: the last bit may differ between hosts, which no program can see |
| 5 rice, with a table | sounds: a word for each block of 4096 samples, the bit where it begins (counted from the end of the table, so the first is 0); then as method 2. For sounds of 88,200 samples or more; since 20261227 |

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

A block begins at the bit where the one before it ends. The table of method 5 has to agree with that, or the file is damaged. A sound of more than 512 MB compressed gets no table.

## In other programs

`core/pack.c`, `core/vorbis.c`, `core/v32pack.h` and `core/stb/` need only the C library. `v32pack_expand()` gives the ordinary ROM, `v32pack_expand_most()` leaves the long
sounds, which `v32pack_open()` and `v32pack_read()` give block by block. Tests: `tests/run_pack_tests.sh`.

A cartridge is compressed last, once it is a finished `.v32`: compilers, assemblers, converters and `packrom` need not know of it.
