#ifndef  _V32PACK_H
#define  _V32PACK_H

////////////////////////////////////////////////////////////////////////////////////////
//
// v32pack.h: compressed cartridges (docs/PACKED-ROM.md). pack.c needs nothing but the C
// library, so that a program that only wants to read such a file can take the two as they are.
//
////////////////////////////////////////////////////////////////////////////////////////

#include <stddef.h>
#include <stdint.h>

#define  V32PACK_REVISION   1              // header word 3: format 1.1
#define  V32PACK_MARK       0x314B4350     // header word 30: "PCK1"

enum { V32PACK_STORED, V32PACK_DEFLATE, V32PACK_RICE, V32PACK_QOA, V32PACK_VORBIS, V32PACK_METHODS };

// samples a block of a Rice sound has, and how many of them share a parameter
#define  V32PACK_BLOCK      4096
#define  V32PACK_PART       256

// nonzero if this is a compressed BIOS or cartridge (its header says so; the rest may still be damaged)
int       v32pack_is (const void *data, size_t size);

// the ROM as it was before it was compressed, byte for byte (but for sounds in QOA or Vorbis, which are lossy), in memory from malloc(); NULL, with the reason in *why, if
// the file is damaged, uses a method that is not known here, or there is not enough memory
uint8_t  *v32pack_expand (const void *data, size_t size, size_t *result, const char **why);

// parts of it, for tools
uint32_t  v32pack_crc     (uint32_t before, const uint8_t *data, size_t size);                 // before: 0, or of what came before
int       v32pack_inflate (const uint8_t *in, size_t insize, uint8_t *out, size_t outsize);     // each must be used up: 1, else 0
int       v32pack_unrice  (const uint8_t *in, size_t insize, uint8_t *out, uint32_t samples);
int       v32pack_unqoa    (const uint8_t *in, size_t insize, uint8_t *out, uint32_t samples);
int       v32pack_unvorbis (const uint8_t *in, size_t insize, uint8_t *out, uint32_t samples);      // in vorbis.c, or the program's own
int32_t   v32pack_guess   (const int32_t *x, uint32_t i, int order);

#endif
