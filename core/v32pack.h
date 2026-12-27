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
#define  V32PACK_MARK       0x324B4350     // header word 30: "PCK2"
#define  V32PACK_MARK1      0x314B4350     // "PCK1", the first trial of 20261226: only its checksum is another one, which is not looked at

enum { V32PACK_STORED, V32PACK_DEFLATE, V32PACK_RICE, V32PACK_QOA, V32PACK_VORBIS, V32PACK_RICE_AT, V32PACK_METHODS };       // RICE_AT: Rice, with a table of where its blocks are

// samples a block of a Rice sound has, and how many of them share a parameter
#define  V32PACK_BLOCK      4096
#define  V32PACK_PART       256

// nonzero if this is a compressed BIOS or cartridge (its header says so; the rest may still be damaged)
int       v32pack_is (const void *data, size_t size);

// the ROM as it was before it was compressed, byte for byte (but for sounds in QOA or Vorbis, which are lossy), in memory from malloc(); NULL, with the reason in *why, if
// the file is damaged, uses a method that is not known here, or there is not enough memory
uint8_t  *v32pack_expand (const void *data, size_t size, size_t *result, const char **why);

// The same, but sounds of at least V32PACK_LATE samples that are in a method for sounds are not expanded: in the ROM each is a single
// sample of silence, and LATE (V32PACK_SOUNDS of them) says where it is in DATA. The others have method 0 there
#define  V32PACK_SOUNDS     1024
#define  V32PACK_LATE       88200
typedef struct
{
    uint32_t  method, samples;
    size_t    at, size;
} v32pack_late;
uint8_t  *v32pack_expand_most (const void *data, size_t size, size_t *result, const char **why, v32pack_late *late);

// one such sound, a block of v32pack_block() samples at a time, in any order. IN has to stay where it is. Rice without a
// table: the first time that a block further on is wanted, those before it have to be read. NULL, 0: it is damaged
typedef struct v32pack_sound  v32pack_sound;
v32pack_sound  *v32pack_open  (uint32_t method, const uint8_t *in, size_t insize, uint32_t samples);
uint32_t        v32pack_block (const v32pack_sound *s);
int             v32pack_read  (v32pack_sound *s, uint32_t block, uint8_t *out);          // the last block may be shorter
void            v32pack_close (v32pack_sound *s);

// parts of it, for tools
uint32_t  v32pack_crc     (uint32_t before, const uint8_t *data, size_t size);                 // before: 0, or of what came before
uint32_t  v32pack_file_crc (const uint8_t *data, size_t size);                                 // of a compressed ROM, with header word 31 as 0
int       v32pack_inflate (const uint8_t *in, size_t insize, uint8_t *out, size_t outsize);     // each must be used up: 1, else 0
int       v32pack_sound_all (uint32_t method, const uint8_t *in, size_t insize, uint8_t *out, uint32_t samples);
int32_t   v32pack_guess   (const int32_t *x, uint32_t i, int order);

// in vorbis.c: SAMPLES samples from AT on. 0: it cannot be read there
void     *v32pack_vorbis_open  (const uint8_t *in, size_t insize);
int       v32pack_vorbis_read  (void *v, uint32_t at, uint8_t *out, uint32_t samples);
void      v32pack_vorbis_close (void *v);

#endif
