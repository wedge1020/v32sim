////////////////////////////////////////////////////////////////////////////////////////
//
// vorbis.c: Ogg Vorbis sounds of a compressed cartridge (pack.c), by Sean Barrett's
// stb_vorbis (public domain, core/stb/). The one method whose samples are not exactly the same
// on every host: it computes with floats and the host's sin() and cos().
//
////////////////////////////////////////////////////////////////////////////////////////

#ifndef  STB_VORBIS_INCLUDE_STB_VORBIS_H         // a program that has its own: #include this file after it
#define  STB_VORBIS_NO_STDIO
#define  STB_VORBIS_NO_PUSHDATA_API

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-value"
#ifndef __clang__
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
#include "stb/stb_vorbis.c"
#pragma GCC diagnostic pop
#endif
#include <stdlib.h>
#include "v32pack.h"

typedef struct
{
    stb_vorbis  *v;
    uint32_t     next;                                       // the sample that comes next
} ogg_t;

void *v32pack_vorbis_open (const uint8_t *in, size_t  insize)
{
    int     error  = 0;
    ogg_t  *o      = calloc (1, sizeof *o);

    if (!o)  return (NULL);
    o -> v  = insize < 0x7FFFFFFF ? stb_vorbis_open_memory (in, (int) insize, &error, NULL) : NULL;
    if (o -> v && stb_vorbis_get_info (o -> v).sample_rate == 44100)  return (o);
    v32pack_vorbis_close (o);
    return (NULL);
}

int  v32pack_vorbis_read (void *from, uint32_t  at, uint8_t *out, uint32_t  samples)
{
    ogg_t  *o  = from;
    short   some[2 * 1024];
    int     n, i;

    if (at != o -> next)
    {
        o -> next  = 0xFFFFFFFF;
        if (!stb_vorbis_seek (o -> v, at))  return (0);
        o -> next  = at;
    }
    while (samples)
    {
        n  = stb_vorbis_get_samples_short_interleaved (o -> v, 2, some, 2 * (samples < 1024 ? samples : 1024));
        if (n <= 0)  return (0);
        samples     -= n;
        o -> next   += n;
        for (i = 0; i < 2 * n; i++, out += 2)  { out[0]  = some[i] & 0xFF; out[1]  = (some[i] >> 8) & 0xFF; }
    }
    return (1);
}

void  v32pack_vorbis_close (void *from)
{
    ogg_t  *o  = from;
    if (o && o -> v)  stb_vorbis_close (o -> v);
    free (o);
}
