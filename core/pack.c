////////////////////////////////////////////////////////////////////////////////////////
//
// pack.c: compressed cartridges, the reading half (docs/PACKED-ROM.md; tools/v32pack.c writes
// them). v32pack_expand() gives back the ordinary ROM, and load_image() goes on with that: the
// machine never knows. Long sounds are left for the SPU, which reads them block by block as
// they are played (v32pack_open() and so on). Everything a file says is checked before it is believed, as cartridges
// come from anywhere.
//
////////////////////////////////////////////////////////////////////////////////////////

#include <stdlib.h>
#include <string.h>
#include "v32pack.h"

static uint32_t  word_at (const uint8_t *p)
{
    return ((uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24));
}

static void  word_put (uint8_t *p, uint32_t  v)
{
    p[0] = v & 0xFF;  p[1] = (v >> 8) & 0xFF;  p[2] = (v >> 16) & 0xFF;  p[3] = v >> 24;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// v32pack_crc(): CRC-32 as gzip and PNG have it, eight bytes at a time
//
uint32_t  v32pack_crc (uint32_t  before, const uint8_t *data, size_t  size)
{
    static uint32_t  table[8][256];
    static int       ready  = 0;
    uint32_t         c      = ~before;
    int              i, k;

    if (!ready)
    {
        for (i = 0; i < 256; i++)
        {
            uint32_t  r  = i;
            for (k = 0; k < 8; k++)  r  = (r >> 1) ^ ((r & 1) ? 0xEDB88320 : 0);
            table[0][i]  = r;
        }
        for (i = 0; i < 256; i++)
            for (k = 1; k < 8; k++)  table[k][i]  = (table[k - 1][i] >> 8) ^ table[0][table[k - 1][i] & 0xFF];
        ready  = 1;
    }
    for (; size >= 8; size -= 8, data += 8)
    {
        uint32_t  a  = word_at (data) ^ c;
        uint32_t  b  = word_at (data + 4);
        c  = table[7][a & 0xFF] ^ table[6][(a >> 8) & 0xFF] ^ table[5][(a >> 16) & 0xFF] ^ table[4][a >> 24] ^
             table[3][b & 0xFF] ^ table[2][(b >> 8) & 0xFF] ^ table[1][(b >> 16) & 0xFF] ^ table[0][b >> 24];
    }
    while (size--)  c  = (c >> 8) ^ table[0][(c ^ *data++) & 0xFF];
    return (~c);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// inflate (RFC 1951). Bits come from the low end of each byte. Codes of up to FAST bits are
// looked up; longer ones are followed a bit at a time. Past its end the input reads as zeros,
// and `over` counts them: a stream that needed any is refused
//
typedef struct
{
    const uint8_t  *p, *end;
    uint64_t        bits;
    int             n;
    uint32_t        over;
} lsb_t;

static inline void  lsb_fill (lsb_t *s)
{
    while (s -> n <= 56)
    {
        if (s -> p < s -> end)  s -> bits |= (uint64_t) *s -> p++ << s -> n;
        else                    s -> over++;
        s -> n += 8;
    }
}

static inline uint32_t  lsb_get (lsb_t *s, int  n)          // n <= 16
{
    uint32_t  v;
    if (s -> n < n)  lsb_fill (s);
    v           = (uint32_t) (s -> bits & ((1u << n) - 1));
    s -> bits >>= n;
    s -> n     -= n;
    return (v);
}

#define  FAST  10

typedef struct
{
    uint16_t  fast[1 << FAST];             // symbol << 4 | length, 0: longer or not there
    uint16_t  count[16];
    uint16_t  symbol[288];
} code_t;

// 0: not a possible set of lengths. An incomplete one is allowed only with a single code (as zlib does)
static int  code_make (code_t *c, const uint8_t *length, int  n)
{
    uint16_t  offset[16], next[16];
    int       left  = 1;
    int       i, k, used  = 0;
    uint32_t  code  = 0;

    memset (c, 0, sizeof *c);
    for (i = 0; i < n; i++)  c -> count[length[i]]++;
    c -> count[0]  = 0;
    for (i = 1; i < 16; i++)
    {
        left   = left * 2 - c -> count[i];
        used  += c -> count[i];
        if (left < 0)  return (0);
    }
    if (left > 0 && !(used == 0 || (used == 1 && c -> count[1] == 1)))  return (0);
    offset[1]  = 0;
    for (i = 1; i < 15; i++)  offset[i + 1]  = offset[i] + c -> count[i];
    for (i = 1; i < 16; i++)
    {
        code     = (code + (i > 1 ? c -> count[i - 1] : 0)) << 1;
        next[i]  = code;
    }
    for (i = 0; i < n; i++)
    {
        int  l  = length[i];
        if (!l)  continue;
        c -> symbol[offset[l]++]  = i;
        code  = next[l]++;
        if (l <= FAST)
        {
            uint32_t  r  = 0;
            for (k = 0; k < l; k++)  r |= ((code >> k) & 1) << (l - 1 - k);
            for (; r < (1u << FAST); r += 1u << l)  c -> fast[r]  = i << 4 | l;
        }
    }
    return (1);
}

static inline int  code_get (lsb_t *s, const code_t *c)      // -1: no such code
{
    uint32_t  e;
    int       code  = 0, first  = 0, index  = 0, l;

    if (s -> n < 15)  lsb_fill (s);
    e  = c -> fast[s -> bits & ((1 << FAST) - 1)];
    if (e)
    {
        s -> bits >>= e & 15;
        s -> n     -= e & 15;
        return (e >> 4);
    }
    for (l = 1; l < 16; l++)
    {
        code  |= (s -> bits >> (l - 1)) & 1;
        if (code - first < c -> count[l])
        {
            s -> bits >>= l;
            s -> n     -= l;
            return (c -> symbol[index + code - first]);
        }
        index  += c -> count[l];
        first   = (first + c -> count[l]) << 1;
        code  <<= 1;
    }
    return (-1);
}

int  v32pack_inflate (const uint8_t *in, size_t  insize, uint8_t *out, size_t  outsize)
{
    static const uint16_t  lbase[29]  = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t   lmore[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const uint16_t  dbase[30]  = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const uint8_t   dmore[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    static const uint8_t   order[19]  = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    lsb_t    s     = { in, in + insize, 0, 0, 0 };
    code_t   lit, dist;
    uint8_t  length[320];
    size_t   at    = 0;
    int      last, type, i, k;

    do
    {
        last  = lsb_get (&s, 1);
        type  = lsb_get (&s, 2);
        if (type == 0)
        {
            uint32_t  n;
            lsb_get (&s, s.n & 7);
            n  = lsb_get (&s, 16);
            if ((lsb_get (&s, 16) ^ 0xFFFF) != n || n > outsize - at)  return (0);
            // what is there: whole bytes in s.bits, but for the zeros put in after the end, and the rest of the input
            if (s.over > (uint32_t) s.n / 8 || n > s.n / 8 - s.over + (size_t) (s.end - s.p))  return (0);
            while (n && s.n)  { out[at++]  = lsb_get (&s, 8); n--; }
            memcpy (out + at, s.p, n);
            at  += n;
            s.p += n;
            continue;
        }
        if (type == 1)
        {
            for (i = 0; i < 288; i++)  length[i]  = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            code_make (&lit, length, 288);
            for (i = 0; i < 32; i++)  length[i]  = 5;
            code_make (&dist, length, 32);
        }
        else if (type == 2)
        {
            int  nlit   = lsb_get (&s, 5) + 257;
            int  ndist  = lsb_get (&s, 5) + 1;
            int  nlen   = lsb_get (&s, 4) + 4;
            if (nlit > 286 || ndist > 30)  return (0);
            memset (length, 0, sizeof length);
            for (i = 0; i < nlen; i++)  length[order[i]]  = lsb_get (&s, 3);
            if (!code_make (&lit, length, 19))  return (0);
            for (i = 0; i < nlit + ndist; )
            {
                int  c  = code_get (&s, &lit), again;
                uint8_t  what  = 0;
                if (c < 0)   return (0);
                if (c < 16)  { length[i++]  = c; continue; }
                if (c == 16)
                {
                    if (!i)  return (0);
                    what  = length[i - 1];
                    again = 3 + lsb_get (&s, 2);
                }
                else  again  = c == 17 ? 3 + (int) lsb_get (&s, 3) : 11 + (int) lsb_get (&s, 7);
                if (i + again > nlit + ndist)  return (0);
                while (again--)  length[i++]  = what;
            }
            if (!length[256] || !code_make (&lit, length, nlit) || !code_make (&dist, length + nlit, ndist))  return (0);
        }
        else  return (0);
        for (;;)
        {
            int       c  = code_get (&s, &lit);
            uint32_t  n, d;
            if (c < 0 || s.over > 8)  return (0);
            if (c < 256)
            {
                if (at == outsize)  return (0);
                out[at++]  = c;
                continue;
            }
            if (c == 256)  break;
            if (c > 285)   return (0);
            n  = lbase[c - 257] + lsb_get (&s, lmore[c - 257]);
            k  = code_get (&s, &dist);
            if (k < 0 || k > 29)  return (0);
            d  = dbase[k] + lsb_get (&s, dmore[k]);
            if (d > at || n > outsize - at)  return (0);
            if (d >= n)  memcpy (out + at, out + at - d, n);
            else if (d == 1)  memset (out + at, out[at - 1], n);
            else  for (i = 0; i < (int) n; i++)  out[at + i]  = out[at + i - d];
            at  += n;
        }
    } while (!last);
    // whole bytes that are left in s.bits were taken but not used
    return (at == outsize && s.p == s.end && s.over * 8 <= (uint32_t) s.n && s.n - s.over * 8 < 8);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// Rice sounds. Bits come from the high end of each byte. The unary part of a code counts zeros
//
typedef struct
{
    const uint8_t  *p, *end;
    uint64_t        bits;
    int             n;
    uint32_t        over;
} msb_t;

static inline void  msb_fill (msb_t *s)
{
    while (s -> n <= 56)
    {
        if (s -> p < s -> end)  s -> bits |= (uint64_t) *s -> p++ << (56 - s -> n);
        else                    s -> over++;
        s -> n += 8;
    }
}

static inline uint32_t  msb_get (msb_t *s, int  n)           // n <= 24
{
    uint32_t  v;
    if (!n)  return (0);
    if (s -> n < n)  msb_fill (s);
    v           = (uint32_t) (s -> bits >> (64 - n));
    s -> bits <<= n;
    s -> n     -= n;
    return (v);
}

static inline uint32_t  msb_zeros (msb_t *s)                // the zeros before the next one, and that one too
{
    uint32_t  q  = 0;
    for (;;)
    {
        if (s -> n < 32)  msb_fill (s);
        if (s -> bits)
        {
            int  z  = __builtin_clzll (s -> bits);
            s -> bits <<= z;
            s -> bits <<= 1;
            s -> n     -= z + 1;
            return (q + z);
        }
        q      += s -> n;
        s -> n  = 0;
        if (s -> p >= s -> end)  { s -> over  = 99; return (q); }
    }
}

// what sample i is expected to be, from the ones before it: a polynomial through the last ORDER of them. Unsigned
// arithmetic, since a damaged file can make it overflow
int32_t  v32pack_guess (const int32_t *x, uint32_t  i, int  order)
{
    const uint32_t  *u  = (const uint32_t *) x + i;
    if (i < (uint32_t) order)  order  = i;
    switch (order)
    {
        case 0:  return (0);
        case 1:  return ((int32_t) u[-1]);
        case 2:  return ((int32_t) (2 * u[-1] - u[-2]));
        case 3:  return ((int32_t) (3 * u[-1] - 3 * u[-2] + u[-3]));
        default: return ((int32_t) (4 * u[-1] - 6 * u[-2] + 4 * u[-3] - u[-4]));
    }
}

static int  rice_channel (msb_t *s, int32_t *x, uint32_t  n)
{
    int       order  = msb_get (s, 3);
    uint32_t  at, i;

    if (order > 4)  return (0);
    for (at = 0; at < n; at += V32PACK_PART)
    {
        int       k    = msb_get (s, 5);
        uint32_t  end  = at + V32PACK_PART < n ? at + V32PACK_PART : n;
        if (k > 20 && k < 31)  return (0);
        if (k == 31)                                 // all as expected
        {
            for (i = at; i < end; i++)  x[i]  = v32pack_guess (x, i, order);
            continue;
        }
        for (i = at; i < end; i++)
        {
            uint32_t  v  = msb_zeros (s) << k;
            v   |= msb_get (s, k);
            x[i] = (int32_t) ((v >> 1 ^ (0u - (v & 1))) + (uint32_t) v32pack_guess (x, i, order));
        }
        if (s -> over > 8)  return (0);
    }
    return (1);
}

static int  rice_block (msb_t *s, uint8_t *out, uint32_t  n)
{
    int32_t   a[V32PACK_BLOCK], b[V32PACK_BLOCK];
    int       how  = msb_get (s, 2);
    uint32_t  i;

    if (!rice_channel (s, a, n) || !rice_channel (s, b, n))  return (0);
    for (i = 0; i < n; i++, out += 4)
    {
        uint32_t  l  = a[i], r  = b[i];
        if (how == 1)       r  = l - r;                      // left, left - right
        else if (how == 2)  { l  = (uint32_t) a[i] + r; r  = a[i]; }            // right, left - right
        else if (how == 3)                                   // (left + right) / 2, left - right
        {
            l  = (uint32_t) a[i] * 2 + (r & 1);
            l  = (l + r) >> 1;
            r  = l - r;
        }
        out[0]  = l & 0xFF;  out[1]  = (l >> 8) & 0xFF;
        out[2]  = r & 0xFF;  out[3]  = (r >> 8) & 0xFF;
    }
    return (1);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// QOA, the Quite OK Audio format (qoaformat.org), whole files of it: integers only, so the same
// samples everywhere. Numbers are big endian. Frames of up to 256 slices a channel; a slice is
// 20 samples: how large their differences are (4 bits), then 3 bits for each
//
static uint32_t  big (const uint8_t *p)
{
    return (((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3]);
}

#define  QOA_FRAME  5120                                      // samples; only the last frame has fewer
#define  QOA_BYTES  (8 + 32 + 16 * 256)

static size_t  qoa_size (uint32_t  samples)                  // of the whole file
{
    uint32_t  rest  = samples % QOA_FRAME;
    return (8 + (size_t) (samples / QOA_FRAME) * QOA_BYTES + (rest ? 8 + 32 + 16 * ((rest + 19) / 20) : 0));
}

static int  qoa_frame (const uint8_t *in, uint8_t *out, uint32_t  n)
{
    static const uint16_t  scale[16]  = { 1, 7, 21, 45, 84, 138, 211, 304, 421, 562, 731, 928, 1157, 1419, 1715, 2048 };
    static const uint8_t   quarters[4]  = { 3, 10, 18, 28 };
    int32_t   step[16][8], past[2][4], weight[2][4];
    uint32_t  s;
    int       i, k, c;

    if (in[0] != 2 || big (in + 4) >> 16 != n)  return (0);
    for (i = 0; i < 16; i++)
        for (k = 0; k < 8; k++)
        {
            int32_t  v  = (quarters[k / 2] * scale[i] + 2) / 4;
            step[i][k]  = k & 1 ? -v : v;
        }
    in += 8;
    for (c = 0; c < 2; c++, in += 16)
        for (i = 0; i < 4; i++)
        {
            past[c][i]    = (int16_t) (in[2 * i] << 8 | in[2 * i + 1]);
            weight[c][i]  = (int16_t) (in[8 + 2 * i] << 8 | in[9 + 2 * i]);
        }
    for (s = 0; s < n; s += 20)
        for (c = 0; c < 2; c++, in += 8)
        {
            uint64_t        bits  = (uint64_t) big (in) << 32 | big (in + 4);
            const int32_t  *size  = step[bits >> 60];
            int32_t        *h     = past[c], *w  = weight[c];
            uint8_t        *to    = out + 4 * (size_t) s + 2 * c;
            int             last  = n - s < 20 ? n - s : 20;

            for (bits <<= 4, i = 0; i < last; i++, bits <<= 3, to += 4)
            {
                int64_t  guess  = (int64_t) h[0] * w[0] + (int64_t) h[1] * w[1] + (int64_t) h[2] * w[2] + (int64_t) h[3] * w[3];
                int32_t  d      = size[bits >> 61];
                int32_t  v      = (int32_t) (guess >> 13) + d;
                v  = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
                d >>= 4;
                for (k = 0; k < 4; k++)  w[k] += h[k] < 0 ? -d : d;
                h[0]  = h[1];  h[1]  = h[2];  h[2]  = h[3];  h[3]  = v;
                to[0]  = v & 0xFF;
                to[1]  = (v >> 8) & 0xFF;
            }
        }
    return (1);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// a sound block by block. QOA frames stand for themselves and are all of one size; Vorbis can be
// searched. Rice blocks follow one another, each beginning at the bit where the one before it ends:
// a table in the file says where, or it is found out while reading
//
struct v32pack_sound
{
    uint32_t        method, samples, known;                  // Rice: of so many blocks AT is known
    uint64_t       *at;                                      // the bit where each begins
    const uint8_t  *in;                                      // behind the table
    size_t          size;
    msb_t           bits;
    void           *vorbis;
};

static uint32_t  rice_blocks (uint32_t  samples) { return (samples / V32PACK_BLOCK + (samples % V32PACK_BLOCK != 0)); }

static int  rice_open (v32pack_sound *s)
{
    uint32_t  n  = rice_blocks (s -> samples), i;

    s -> at     = calloc ((size_t) n + 1, sizeof *s -> at);
    s -> known  = 1;
    if (!s -> at || s -> method == V32PACK_RICE)  return (s -> at != NULL);
    if (s -> size / 4 < n)  return (0);
    for (i = 0; i < n; i++)  s -> at[i]  = word_at (s -> in + 4 * (size_t) i);
    s -> in    += 4 * (size_t) n;
    s -> size  -= 4 * (size_t) n;
    s -> known  = n;
    return (!n || !s -> at[0]);
}

static int  rice_read (v32pack_sound *s, uint32_t  block, uint8_t *out, uint32_t  n)
{
    uint64_t  from  = s -> at[block], to;

    if (from / 8 > s -> size)  return (0);
    s -> bits  = (msb_t) { s -> in + from / 8, s -> in + s -> size, 0, 0, 0 };
    msb_get (&s -> bits, from % 8);
    if (!rice_block (&s -> bits, out, n))  return (0);
    if (block + 1 == rice_blocks (s -> samples))  return (1);
    to  = (uint64_t) (s -> bits.p - s -> in) * 8 + (uint64_t) s -> bits.over * 8 - s -> bits.n;
    if (block + 1 < s -> known)  return (s -> at[block + 1] == to);          // else the table is wrong, or the block
    s -> at[s -> known++]  = to;
    return (1);
}

v32pack_sound *v32pack_open (uint32_t  method, const uint8_t *in, size_t  insize, uint32_t  samples)
{
    v32pack_sound  *s  = calloc (1, sizeof *s);

    if (!s)  return (NULL);
    s -> method   = method;
    s -> samples  = samples;
    s -> in       = in;
    s -> size     = insize;
    if (method == V32PACK_VORBIS)  s -> vorbis  = v32pack_vorbis_open (in, insize);
    if (((method == V32PACK_RICE || method == V32PACK_RICE_AT) && rice_open (s)) || (method == V32PACK_VORBIS && s -> vorbis) ||
        (method == V32PACK_QOA && insize >= 8 && insize == qoa_size (samples) && big (in) == 0x716F6166 && big (in + 4) == samples))       // "qoaf"
    {
        return (s);
    }
    v32pack_close (s);
    return (NULL);
}

uint32_t  v32pack_block (const v32pack_sound *s) { return (s -> method == V32PACK_QOA ? QOA_FRAME : V32PACK_BLOCK); }

int  v32pack_read (v32pack_sound *s, uint32_t  block, uint8_t *out)
{
    uint32_t  whole  = v32pack_block (s), n;

    if (block > (s -> samples - 1) / whole || !s -> samples)  return (0);
    n  = s -> samples - block * whole;
    n  = n < whole ? n : whole;
    if (s -> method == V32PACK_QOA)     return (qoa_frame (s -> in + 8 + (size_t) block * QOA_BYTES, out, n));
    if (s -> method == V32PACK_VORBIS)  return (v32pack_vorbis_read (s -> vorbis, block * whole, out, n));
    while (s -> known <= block)
    {
        uint8_t  unused[V32PACK_BLOCK * 4];
        if (!rice_read (s, s -> known - 1, unused, whole))  return (0);
    }
    return (rice_read (s, block, out, n));
}

void  v32pack_close (v32pack_sound *s)
{
    if (!s)  return;
    v32pack_vorbis_close (s -> vorbis);
    free (s -> at);
    free (s);
}

int  v32pack_sound_all (uint32_t  method, const uint8_t *in, size_t  insize, uint8_t *out, uint32_t  samples)
{
    v32pack_sound  *s   = v32pack_open (method, in, insize, samples);
    int             ok  = s != NULL;
    uint32_t        at, block, whole;

    if (!ok)  return (0);
    whole  = v32pack_block (s);
    for (at = block = 0; ok && at < samples; at += whole, block++)  ok  = v32pack_read (s, block, out + (size_t) at * 4);
    if (ok && samples && (method == V32PACK_RICE || method == V32PACK_RICE_AT))                        // used up
    {
        const msb_t  *b  = &s -> bits;
        ok  = b -> p == b -> end && b -> over * 8 <= (uint32_t) b -> n && b -> n - b -> over * 8 < 8;
    }
    if (ok && method == V32PACK_VORBIS)
    {
        uint8_t  more[4];
        ok  = !v32pack_vorbis_read (s -> vorbis, samples, more, 1);
    }
    v32pack_close (s);
    return (ok);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// the file: header, then the parts one behind the other, each with the header it always had, its
// method, the bytes it takes here, and those bytes, filled up with zeros to a multiple of 4
//
int  v32pack_is (const void *data, size_t  size)
{
    const uint8_t  *p  = data;
    return (size >= 128 && size % 4 == 0 && (!memcmp (p, "V32-CART", 8) || !memcmp (p, "V32-BIOS", 8)) &&
            word_at (p + 8) == 1 && word_at (p + 12) == V32PACK_REVISION && (word_at (p + 120) == V32PACK_MARK || word_at (p + 120) == V32PACK_MARK1));
}

uint32_t  v32pack_file_crc (const uint8_t *data, size_t  size)
{
    static const uint8_t  none[4]  = { 0 };
    return (v32pack_crc (v32pack_crc (v32pack_crc (0, data, 124), none, 4), data + 128, size - 128));
}

uint8_t  *v32pack_expand (const void *data, size_t  size, size_t *result, const char **why)
{
    return (v32pack_expand_most (data, size, result, why, NULL));
}

uint8_t  *v32pack_expand_most (const void *data, size_t  size, size_t *result, const char **why, v32pack_late *late)
{
    const uint8_t  *in     = data;
    uint8_t        *out    = NULL;
    uint32_t        nt, ns, parts, i;
    uint64_t        total  = 128, length[3]  = { 0, 0, 0 };
    size_t          at     = 128;
    int             pass;

    *why  = "not a compressed ROM";
    if (!v32pack_is (data, size))  return (NULL);
    nt  = word_at (in + 88);
    ns  = word_at (in + 92);
    *why  = "too many textures or sounds";
    if (nt > 256 || ns > V32PACK_SOUNDS)  return (NULL);
    parts  = 1 + nt + ns;
    *why  = "its checksum is wrong: the file is damaged";
    if (word_at (in + 120) == V32PACK_MARK && v32pack_file_crc (in, size) != word_at (in + 124))  return (NULL);
    if (late)  memset (late, 0, V32PACK_SOUNDS * sizeof *late);

    // first only look, and add up what it comes to; then do it
    for (pass = 0; pass < 2; pass++)
    {
        uint64_t  to  = 128;
        at  = 128;
        for (i = 0; i < parts; i++)
        {
            int         kind    = i == 0 ? 0 : i <= nt ? 1 : 2;
            uint32_t    header  = kind == 1 ? 16 : 12, method, packed;
            uint64_t    raw;
            const char *sign    = kind == 0 ? "V32-VBIN" : kind == 1 ? "V32-VTEX" : "V32-VSND";

            *why  = "it ends too early";
            if (size - at < header + 8)  return (free (out), NULL);
            *why  = "a program, texture or sound does not have a valid signature";
            if (memcmp (in + at, sign, 8))  return (free (out), NULL);
            if (kind == 1)
            {
                *why  = "a texture does not have correct dimensions";
                if (word_at (in + at + 8) > 1024 || word_at (in + at + 12) > 1024)  return (NULL);
                raw  = (uint64_t) word_at (in + at + 8) * word_at (in + at + 12) * 4;
            }
            else  raw  = (uint64_t) word_at (in + at + 8) * 4;
            method  = word_at (in + at + header);
            packed  = word_at (in + at + header + 4);
            *why  = "it uses a kind of compression that is not known here. Please use a newer version";
            if (method >= V32PACK_METHODS || (method >= V32PACK_RICE && kind != 2))  return (free (out), NULL);
            *why  = "it ends too early";
            if (packed > size - at - header - 8 || ((packed + 3) & ~3u) > size - at - header - 8)  return (free (out), NULL);
            // no method may make more than 1032 bytes of one: a small file cannot ask for gigabytes
            *why  = "a size in it cannot be right";
            if (method == V32PACK_STORED ? packed != raw : raw > ((uint64_t) packed + 8) * 1032)  return (free (out), NULL);
            if (late && kind == 2 && method >= V32PACK_RICE && raw / 4 >= V32PACK_LATE)
            {
                if (pass)
                {
                    v32pack_late  l  = { method, (uint32_t) (raw / 4), at + header + 8, packed };
                    late[i - 1 - nt]  = l;
                    memcpy   (out + to, in + at, header);
                    word_put (out + to + 8, 1);
                    memset   (out + to + header, 0, 4);
                }
                raw  = 4;
            }
            else if (pass)
            {
                int  ok  = 1;
                memcpy (out + to, in + at, header);
                in += at + header + 8;
                if (method == V32PACK_STORED)        memcpy (out + to + header, in, packed);
                else if (method == V32PACK_DEFLATE)  ok  = v32pack_inflate (in, packed, out + to + header, (size_t) raw);
                else                                 ok  = v32pack_sound_all (method, in, packed, out + to + header, (uint32_t) (raw / 4));
                in   = data;
                *why  = "its compressed data is damaged";
                if (!ok)  return (free (out), NULL);
            }
            if (!pass)  length[kind]  += header + raw;
            to    += header + raw;
            at    += header + 8 + ((packed + 3) & ~3u);
        }
        *why  = "file size does not match its contents";
        if (at != size)  return (free (out), NULL);
        if (pass)  break;
        total  = to;
        *why  = "it is larger than a ROM can be";
        if (total > 0xFFFFFFFFu || total > SIZE_MAX)  return (NULL);
        *why  = "not enough memory";
        out  = malloc ((size_t) total);
        if (!out)  return (NULL);

        // the header, as format 1.0 has it
        memcpy   (out, in, 128);
        word_put (out + 12, 0);
        word_put (out + 96, 128);
        word_put (out + 100, (uint32_t) length[0]);
        word_put (out + 104, (uint32_t) (128 + length[0]));
        word_put (out + 108, (uint32_t) length[1]);
        word_put (out + 112, (uint32_t) (128 + length[0] + length[1]));
        word_put (out + 116, (uint32_t) length[2]);
        word_put (out + 120, 0);
        word_put (out + 124, 0);
    }

    *why     = NULL;
    *result  = (size_t) total;
    return (out);
}
