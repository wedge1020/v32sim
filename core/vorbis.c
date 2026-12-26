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
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "stb/stb_vorbis.c"
#pragma GCC diagnostic pop
#endif
#include "v32pack.h"

int  v32pack_unvorbis (const uint8_t *in, size_t  insize, uint8_t *out, uint32_t  samples)
{
    short        some[2 * 1024];
    uint32_t     at     = 0;
    int          error  = 0, n, i;
    stb_vorbis  *v      = insize < 0x7FFFFFFF ? stb_vorbis_open_memory (in, (int) insize, &error, NULL) : NULL;

    if (!v)  return (0);
    if (stb_vorbis_get_info (v).sample_rate == 44100)
        while ((n = stb_vorbis_get_samples_short_interleaved (v, 2, some, 2 * 1024)) > 0)
        {
            if ((uint32_t) n > samples - at)  { at  = 0xFFFFFFFF; break; }
            at  += n;
            for (i = 0; i < 2 * n; i++, out += 2)  { out[0]  = some[i] & 0xFF; out[1]  = (some[i] >> 8) & 0xFF; }
        }
    stb_vorbis_close (v);
    return (at == samples);
}
