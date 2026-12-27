////////////////////////////////////////////////////////////////////////////////////////
//
// v32pack: compress a Vircon32 ROM, and give it back as it was (docs/PACKED-ROM.md)
//
//     v32pack pack   GAME.v32 GAME-packed.v32
//     v32pack pack --lossy=vorbis GAME.v32 GAME-web.v32
//     v32pack unpack GAME-packed.v32 GAME.v32
//     v32pack list   GAME.v32
//
// Built with core/pack.c and core/vorbis.c, which have the reading half, and nothing else: no
// library. QOA is encoded by Dominic Szablewski's qoa.h (MIT, tools/qoa/), Vorbis by the
// program ffmpeg, if it has libvorbis, or else oggenc. Every compressed file is expanded again and compared before it is written.
//
////////////////////////////////////////////////////////////////////////////////////////

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "v32pack.h"
#include "version.h"
#define  QOA_IMPLEMENTATION
#define  QOA_NO_STDIO
#include "qoa/qoa.h"
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

static void  fail (const char *what, const char *name)
{
    fprintf (stderr, "v32pack: %s%s%s\n", name ? name : "", name ? ": " : "", what);
    exit (1);
}

static void *need (size_t n)
{
    void *p  = calloc (n ? n : 1, 1);
    if (!p)  fail ("not enough memory", NULL);
    return (p);
}

static uint32_t  get (const uint8_t *p) { return ((uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24); }
static void      put (uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

typedef struct { uint8_t *data; size_t size, room; uint64_t bits; int n; } out_t;

static void  byte (out_t *o, int b)
{
    if (o -> size == o -> room)
    {
        o -> room  = o -> room ? o -> room * 2 : 65536;
        o -> data  = realloc (o -> data, o -> room);
        if (!o -> data)  fail ("not enough memory", NULL);
    }
    o -> data[o -> size++]  = b;
}
static void  bytes (out_t *o, const uint8_t *p, size_t n) { while (n--)  byte (o, *p++); }

// ---- deflate: hash chains with one step of looking ahead, and a code of its own for each block ----
#define WINDOW   32768
#define CHAIN    2048
#define SYMBOLS  32768                     // a block

static void  low (out_t *o, uint32_t v, int n)
{
    o -> bits |= (uint64_t) v << o -> n;
    for (o -> n += n; o -> n >= 8; o -> n -= 8, o -> bits >>= 8)  byte (o, o -> bits & 0xFF);
}

static const uint32_t *sort_by;
static int  by_count (const void *a, const void *b)
{
    int  x  = *(const int *) a, y  = *(const int *) b;
    return (sort_by[x] != sort_by[y] ? (sort_by[x] < sort_by[y] ? -1 : 1) : x - y);
}

// lengths of a Huffman code of at most MOST bits, then the codes, turned round as deflate has them
static void  make_code (const uint32_t *count, int n, int most, uint8_t *length, uint16_t *code)
{
    int       order[288], parent[576], depth[576], used  = 0, i, k;
    uint32_t  weight[576], per[33]  = { 0 }, next[33];

    memset (length, 0, n);
    for (i = 0; i < n; i++)  if (count[i])  order[used++]  = i;
    for (i = 0; used < 2 && i < n; i++)  if (!count[i])  order[used++]  = i;       // two at least: every decoder takes that
    sort_by  = count;
    qsort (order, used, sizeof *order, by_count);
    for (i = 0; i < used; i++)  weight[i]  = count[order[i]];
    int  leaf  = 0, node  = used, top  = used;
    while (top < 2 * used - 1)
    {
        weight[top]  = 0;
        for (k = 0; k < 2; k++)
        {
            int  least  = leaf < used && (node == top || weight[leaf] <= weight[node]) ? leaf++ : node++;
            weight[top] += weight[least];
            parent[least]  = top;
        }
        top++;
    }
    depth[top - 1]  = 0;
    for (i = top - 2; i >= 0; i--)
    {
        depth[i]  = depth[parent[i]] + 1;
        if (i < used)  per[depth[i] < 32 ? depth[i] : 32]++;
    }
    // too long ones are cut, and shorter ones made longer until all fit again
    uint32_t  room  = 1u << most, taken  = 0;
    for (i = most + 1; i <= 32; i++)  { per[most] += per[i]; per[i]  = 0; }
    for (i = 1; i <= most; i++)  taken += per[i] << (most - i);
    while (taken > room)
    {
        for (i = most - 1; !per[i]; i--)  ;
        per[i]--;
        per[i + 1] += 2;
        per[most]--;
        taken--;
    }
    k  = 0;                                                  // the rarest are first, and get the longest
    for (i = most; i > 0; i--)  for (uint32_t j = 0; j < per[i]; j++)  length[order[k++]]  = i;
    uint32_t  c  = 0;
    for (i = 1; i <= most; i++)  { next[i]  = c; c  = (c + per[i]) << 1; }
    for (i = 0; i < n; i++)
    {
        uint32_t  v, r  = 0;
        if (!length[i])  { code[i]  = 0; continue; }
        v  = next[length[i]]++;
        for (k = 0; k < length[i]; k++)  r |= ((v >> k) & 1) << (length[i] - 1 - k);
        code[i]  = r;
    }
}

static const uint16_t  lbase[30]  = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258, 999 };
static const uint8_t   lmore[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint32_t  dbase[31]  = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577, 99999 };
static const uint8_t   dmore[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static uint16_t  block_length[SYMBOLS], block_far[SYMBOLS];  // far 0: length is a byte as it is
static uint32_t  block_n;
static uint8_t   of_length[259], of_far[WINDOW + 1];

static void  block (out_t *o, int last)
{
    static const uint8_t  order[19]  = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint32_t  lit[288]  = { 0 }, dist[30]  = { 0 }, small[19]  = { 0 }, i;
    uint8_t   length[320], dlength[30], slength[19], run[320], runmore[320];
    uint16_t  code[288], dcode[30], scode[19];
    int       nlit  = 286, ndist  = 30, nlen  = 19, runs  = 0, at, all;

    for (i = 0; i < block_n; i++)
        if (block_far[i])  { lit[257 + of_length[block_length[i]]]++; dist[of_far[block_far[i]]]++; }
        else               lit[block_length[i]]++;
    lit[256]  = 1;
    make_code (lit, 286, 15, length, code);
    make_code (dist, 30, 15, dlength, dcode);
    while (nlit > 257 && !length[nlit - 1])  nlit--;
    while (ndist > 1 && !dlength[ndist - 1])  ndist--;
    memcpy (length + nlit, dlength, ndist);
    all  = nlit + ndist;
    for (at = 0; at < all; )
    {
        int  r  = 1, v  = length[at];
        while (at + r < all && length[at + r] == v)  r++;
        if (!v && r >= 3)
        {
            if (r > 138)  r  = 138;
            run[runs]  = r < 11 ? 17 : 18;
            runmore[runs++]  = r < 11 ? r - 3 : r - 11;
        }
        else if (at && v && length[at - 1] == v && r >= 3)
        {
            if (r > 6)  r  = 6;
            run[runs]  = 16;
            runmore[runs++]  = r - 3;
        }
        else  { r  = 1; run[runs]  = v; runmore[runs++]  = 0; }
        at  += r;
    }
    for (at = 0; at < runs; at++)  small[run[at]]++;
    make_code (small, 19, 7, slength, scode);
    while (nlen > 4 && !slength[order[nlen - 1]])  nlen--;
    low (o, last, 1);
    low (o, 2, 2);
    low (o, nlit - 257, 5);
    low (o, ndist - 1, 5);
    low (o, nlen - 4, 4);
    for (at = 0; at < nlen; at++)  low (o, slength[order[at]], 3);
    for (at = 0; at < runs; at++)
    {
        low (o, scode[run[at]], slength[run[at]]);
        if (run[at] >= 16)  low (o, runmore[at], run[at] == 16 ? 2 : run[at] == 17 ? 3 : 7);
    }
    for (i = 0; i < block_n; i++)
    {
        int  l  = block_length[i], d  = block_far[i];
        if (!d)  { low (o, code[l], length[l]); continue; }
        at  = of_length[l];
        low (o, code[257 + at], length[257 + at]);
        low (o, l - lbase[at], lmore[at]);
        at  = of_far[d];
        low (o, dcode[at], dlength[at]);
        low (o, d - dbase[at], dmore[at]);
    }
    low (o, code[256], length[256]);
    block_n  = 0;
}

static void  symbol (out_t *o, int length, int far)
{
    if (block_n == SYMBOLS)  block (o, 0);
    block_length[block_n]  = length;
    block_far[block_n++]   = far;
}

static out_t  deflate (const uint8_t *in, size_t n)
{
    enum { HASH = 1 << 16 };
    out_t   o     = { 0 };
    size_t *head  = need (HASH * sizeof *head), *prev  = need (WINDOW * sizeof *prev);       // position + 1
    size_t  at, done  = 0;
    int     had  = 0, hadfar  = 0;                           // the match of the byte before, not yet written

    for (int i = 3, k = 0; i < 259; i++)  { while (i >= lbase[k + 1])  k++; of_length[i]  = k; }
    for (int i = 1, k = 0; i <= WINDOW; i++)  { while ((uint32_t) i >= dbase[k + 1])  k++; of_far[i]  = k; }
    for (at = 0; at < n; at++)
    {
        int     best  = 0, far  = 0, most  = n - at < 258 ? n - at : 258, tries  = had >= 32 ? CHAIN / 4 : CHAIN;
        if (most >= 3)
        {
            uint32_t  h  = ((in[at] | in[at + 1] << 8 | (uint32_t) in[at + 2] << 16) * 2654435761u) >> 16;
            size_t    c  = head[h];
            prev[at % WINDOW]  = c;
            head[h]  = at + 1;
            if (at >= done && had < 258)
                for (best = had > 2 ? had : 2; c && at + 1 - c <= WINDOW && tries--; c = prev[(c - 1) % WINDOW])
                {
                    const uint8_t *a  = in + at, *b  = in + c - 1;
                    int  l  = 0;
                    if (best < most && b[best] == a[best] && b[best - 1] == a[best - 1])
                    {
                        while (l < most && a[l] == b[l])  l++;
                        if (l > best)  { best  = l; far  = at + 1 - c; if (l == most)  break; }
                    }
                }
            if (!far || (best == 3 && far > 4096))  best  = far  = 0;
        }
        if (at < done)  continue;                            // inside a match: only remembered
        if (had && best <= had)                              // the one before was good
        {
            symbol (&o, had, hadfar);
            done  = at - 1 + had;
            had   = 0;
            if (at >= done)  { at--; continue; }
            continue;
        }
        if (at && had)  symbol (&o, in[at - 1], 0);
        if (best)  { had  = best; hadfar  = far; }
        else       { had  = 0; symbol (&o, in[at], 0); }
    }
    if (had)  symbol (&o, had, hadfar);
    block (&o, 1);
    if (o.n)  low (&o, 0, 8 - o.n);
    free (head);
    free (prev);
    return (o);
}

// ---- sounds ----
static void  high (out_t *o, uint32_t v, int n)
{
    while (n > 16)  { n -= 16; high (o, v >> n & 0xFFFF, 16); }
    v &= (1u << n) - 1;
    o -> bits  = o -> bits << n | v;
    for (o -> n += n; o -> n >= 8; o -> n -= 8)  byte (o, o -> bits >> (o -> n - 8) & 0xFF);
}

typedef struct { int order; uint8_t k[V32PACK_BLOCK / V32PACK_PART]; uint32_t left[V32PACK_BLOCK]; uint64_t bits; } plan_t;

static void  plan (const int32_t *x, uint32_t n, plan_t *best)
{
    static plan_t  p;
    best -> bits  = UINT64_MAX;
    for (p.order = 0; p.order < 5; p.order++)
    {
        p.bits  = 3;
        for (uint32_t at = 0; at < n; at += V32PACK_PART)
        {
            uint32_t  end  = at + V32PACK_PART < n ? at + V32PACK_PART : n, any  = 0;
            uint64_t  sum  = 0, least  = UINT64_MAX;
            for (uint32_t i = at; i < end; i++)
            {
                uint32_t  d  = (uint32_t) x[i] - (uint32_t) v32pack_guess (x, i, p.order);
                p.left[i]  = d << 1 ^ (0u - (d >> 31));
                any  |= p.left[i];
                sum  += p.left[i];
            }
            int  k  = 31, mid  = 0;
            if (!any)  least  = 0;
            else
            {
                while (mid < 20 && (uint64_t) (end - at) << (mid + 1) < sum)  mid++;      // near the mean; try around it
                for (int j = mid > 2 ? mid - 2 : 0; j <= mid + 2 && j <= 20; j++)
                {
                    uint64_t  c  = (uint64_t) (end - at) * (j + 1);
                    for (uint32_t i = at; i < end; i++)  c += p.left[i] >> j;
                    if (c < least)  { least  = c; k  = j; }
                }
            }
            p.k[at / V32PACK_PART]  = k;
            p.bits  += 5 + least;
        }
        if (p.bits < best -> bits)  *best  = p;
    }
}

static void  channel (out_t *o, const plan_t *p, uint32_t n)
{
    high (o, p -> order, 3);
    for (uint32_t at = 0; at < n; at += V32PACK_PART)
    {
        uint32_t  end  = at + V32PACK_PART < n ? at + V32PACK_PART : n;
        int       k    = p -> k[at / V32PACK_PART];
        high (o, k, 5);
        for (uint32_t i = at; k < 31 && i < end; i++)
        {
            uint32_t  q  = p -> left[i] >> k;
            for (; q >= 16; q -= 16)  high (o, 0, 16);
            high (o, 1, q + 1);
            high (o, p -> left[i], k);
        }
    }
}

// With a table of where the blocks begin if it is so long that it stays compressed while it is played: a program can go to any place in it at once
static out_t  rice (const uint8_t *in, uint32_t samples, int *method)
{
    static int32_t  x[4][V32PACK_BLOCK];
    static plan_t   p[4];
    static const int  first[4]  = { 0, 0, 1, 3 }, second[4]  = { 1, 2, 2, 2 };
    out_t  o  = { 0 }, table  = { 0 };
    *method  = V32PACK_RICE;
    for (uint32_t at = 0; at < samples; at += V32PACK_BLOCK)
    {
        uint8_t   four[4];
        uint64_t  bit  = (uint64_t) o.size * 8 + o.n;
        put (four, (uint32_t) bit);
        bytes (&table, four, 4);
        if (samples >= V32PACK_LATE)  *method  = bit > UINT32_MAX ? V32PACK_RICE : V32PACK_RICE_AT;
        uint32_t  n  = samples - at < V32PACK_BLOCK ? samples - at : V32PACK_BLOCK;
        int       how  = 0;
        for (uint32_t i = 0; i < n; i++, in += 4)
        {
            int  l  = (int16_t) (in[0] | in[1] << 8), r  = (int16_t) (in[2] | in[3] << 8);
            x[0][i]  = l;  x[1][i]  = r;  x[2][i]  = l - r;  x[3][i]  = (l + r - ((l + r) & 1)) / 2;
        }
        for (int i = 0; i < 4; i++)  plan (x[i], n, &p[i]);
        for (int i = 1; i < 4; i++)  if (p[first[i]].bits + p[second[i]].bits < p[first[how]].bits + p[second[how]].bits)  how  = i;
        high (&o, how, 2);
        channel (&o, &p[first[how]], n);
        channel (&o, &p[second[how]], n);
    }
    if (o.n)  high (&o, 0, 8 - o.n);
    if (*method == V32PACK_RICE)  { free (table.data); return (o); }
    bytes (&table, o.data, o.size);
    free (o.data);
    return (table);
}

// ---- files ----
static uint8_t *file_in (const char *name, size_t *size)
{
    FILE     *f  = fopen (name, "rb");
    size_t    room  = 1 << 20, n;
    uint8_t  *p;
    if (!f)  fail ("cannot be opened", name);
    p  = need (room);
    for (*size = 0; (n = fread (p + *size, 1, room - *size, f)) > 0; )
        if ((*size += n) == room && !(p = realloc (p, room *= 2)))  fail ("not enough memory", NULL);
    if (ferror (f))  fail ("cannot be read", name);
    fclose (f);
    return (p);
}

static void  file_out (const char *name, const uint8_t *p, size_t size)
{
    FILE  *f  = fopen (name, "wb");
    if (!f)  fail ("cannot be written", name);
    int  bad  = fwrite (p, 1, size, f) != size;
    if (fclose (f) || bad)  { remove (name); fail ("cannot be written", name); }
}

static const char *const methods[]  = { "stored", "deflate", "rice", "qoa", "vorbis", "rice, with a table" };

// ---- lossy sounds, if asked for ----
static int     lossy;                                        // 0, V32PACK_QOA or V32PACK_VORBIS
static double  quality  = 4, from  = 5, least  = 20;         // Vorbis -q; seconds a sound has at least; decibels QOA must reach

// signal to noise in decibels
static double  closeness (const uint8_t *a, const uint8_t *b, uint32_t samples)
{
    double  s  = 0, n  = 0;
    for (uint32_t i = 0; i < 2 * samples; i++, a += 2, b += 2)
    {
        double  x  = (int16_t) (a[0] | a[1] << 8), d  = x - (int16_t) (b[0] | b[1] << 8);
        s += x * x;
        n += d * d;
    }
    return (n == 0 ? 999 : s == 0 ? 0 : 10 * log10 (s / n));
}

static out_t  qoa (const uint8_t *in, uint32_t samples)
{
    out_t      o  = { 0 };
    qoa_desc   d  = { 0 };
    unsigned   n  = 0;
    short     *s  = need ((size_t) samples * 4);
    for (uint32_t i = 0; i < 2 * samples; i++)  s[i]  = (int16_t) (in[2 * i] | in[2 * i + 1] << 8);
    d.channels    = 2;
    d.samplerate  = 44100;
    d.samples     = samples;
    o.data  = qoa_encode (s, &d, &n);
    o.size  = o.data ? n : 0;
    free (s);
    return (o);
}

static uint8_t *file_in (const char *name, size_t *size);
static void     file_out (const char *name, const uint8_t *p, size_t size);

// through two files in this folder, with names that need no quoting. Both programs use libvorbis; not every ffmpeg has it (Homebrew's
// has not), and ffmpeg's own Vorbis encoder is no replacement
#ifdef _WIN32
#define  QUIET  " 2>NUL"
#else
#define  QUIET  " 2>/dev/null"
#endif
static int  encoder  = -1;                                   // 0: ffmpeg, 1: oggenc

static int  vorbis_run (int which, const uint8_t *in, uint32_t samples, out_t *o, const char *quiet)
{
    char   pcm[64], ogg[64], line[400];
    snprintf (pcm, sizeof pcm, "v32pack-%d.pcm", (int) getpid ());
    snprintf (ogg, sizeof ogg, "v32pack-%d.ogg", (int) getpid ());
    if (which)  snprintf (line, sizeof line, "oggenc -Q -r -B 16 -C 2 -R 44100 --raw-endianness 0 -s 0 -q %.2f -o %s %s%s", quality, ogg, pcm, quiet);
    else        snprintf (line, sizeof line, "ffmpeg -nostdin -v error -y -f s16le -ar 44100 -ac 2 -i %s -map_metadata -1 -fflags +bitexact -flags:a +bitexact -c:a libvorbis -q:a %.2f %s%s", pcm, quality, ogg, quiet);
    file_out (pcm, in, (size_t) samples * 4);
    int    bad  = system (line);
    FILE  *f    = bad ? NULL : fopen (ogg, "rb");
    remove (pcm);
    if (f)  { fclose (f); o -> data  = file_in (ogg, &o -> size); }
    remove (ogg);
    return (f != NULL);
}

// before any work is done: a tenth of a second of silence through each, and back
static void  vorbis_find (void)
{
    static uint8_t  silence[4410 * 4], back[4410 * 4];
    for (int i = 0; i < 2 && encoder < 0; i++)
    {
        out_t  o  = { 0 };
        if (vorbis_run (i, silence, 4410, &o, QUIET) && v32pack_sound_all (V32PACK_VORBIS, o.data, o.size, back, 4410))  encoder  = i;
        free (o.data);
    }
    if (encoder < 0)
        fail ("--lossy=vorbis needs one of these programs, and neither works here:\n"
              "    oggenc                  macOS: brew install vorbis-tools   Debian, Ubuntu: apt install vorbis-tools   OpenBSD: pkg_add vorbis-tools\n"
              "    ffmpeg with libvorbis   (ffmpeg -encoders lists what yours has)\n"
              "--lossy=qoa needs neither", NULL);
}

static out_t  vorbis (const uint8_t *in, uint32_t samples)
{
    out_t  o  = { 0 };
    if (!vorbis_run (encoder, in, samples, &o, ""))  fail (encoder ? "oggenc did not work" : "ffmpeg did not work", NULL);
    return (o);
}

// One line a part, and the parts that are there. FULL: all of it is a ROM as it should be
static void  parts (const uint8_t *in, size_t size, const char *name, int packed, out_t *o, int say)
{
    uint32_t  nt  = get (in + 88), ns  = get (in + 92), sizes[3]  = { 0 };
    size_t    at  = 128;
    if (nt > 256 || ns > 1024)  fail ("too many textures or sounds", name);
    for (uint32_t i = 0; i < 1 + nt + ns; i++)
    {
        int       kind    = i == 0 ? 0 : i <= nt ? 1 : 2, method  = 0;
        uint32_t  header  = kind == 1 ? 16 : 12;
        uint64_t  raw, here;
        char      what[40], note[40]  = "";
        if (size - at < header || memcmp (in + at, kind == 0 ? "V32-VBIN" : kind == 1 ? "V32-VTEX" : "V32-VSND", 8))  fail ("is damaged", name);
        raw  = kind == 1 ? (uint64_t) get (in + at + 8) * get (in + at + 12) * 4 : (uint64_t) get (in + at + 8) * 4;
        snprintf (what, sizeof what, kind == 0 ? "program" : kind == 1 ? "texture %u" : "sound %u", kind == 1 ? i - 1 : i - 1 - nt);
        if (packed)
        {
            method  = get (in + at + header);
            here    = get (in + at + header + 4);
            at     += header + 8 + ((here + 3) & ~3ull);
        }
        else
        {
            if (raw > size - at - header)  fail ("is damaged", name);
            const uint8_t *p  = in + at + header;
            here  = raw;
            if (o)
            {
                out_t   best  = deflate (p, raw);
                method  = V32PACK_DEFLATE;
                if (kind == 2)
                {
                    int    which;
                    out_t  r  = rice (p, raw / 4, &which);
                    if (r.size < best.size)  { free (best.data); best  = r; method  = which; }
                    else  free (r.data);
                }
                int  tried  = kind == 2 && lossy && raw / 4 >= from * 44100;
                if (tried)
                {
                    out_t     l     = lossy == V32PACK_QOA ? qoa (p, raw / 4) : vorbis (p, raw / 4);
                    uint8_t  *back  = need (raw);
                    int       good  = l.size && raw <= ((uint64_t) l.size + 8) * 1032 && v32pack_sound_all (lossy, l.data, l.size, back, raw / 4);
                    double    db    = good ? closeness (p, back, raw / 4) : 0;
                    if (good && l.size < best.size && (lossy != V32PACK_QOA || db >= least))
                    {
                        free (best.data);
                        best    = l;
                        method  = lossy;
                        if (lossy == V32PACK_QOA)  snprintf (note, sizeof note, ", %.0f dB", db);
                    }
                    else
                    {
                        if (good && l.size < best.size)  snprintf (note, sizeof note, ", as QOA has only %.0f dB", db);
                        free (l.data);
                    }
                    free (back);
                }
                if (best.size >= raw)  method  = V32PACK_STORED;
                size_t   before  = o -> size;
                uint8_t  two[8];
                here  = method ? best.size : raw;
                put (two, method);
                put (two + 4, here);
                bytes (o, in + at, header);
                bytes (o, two, 8);
                bytes (o, method ? best.data : p, here);
                while (o -> size % 4)  byte (o, 0);
                sizes[kind] += o -> size - before;
                free (best.data);
            }
            at  += header + raw;
        }
        if (say)  printf ("%-12s %11llu -> %11llu  %5.1f%%  %s%s\n", what, (unsigned long long) raw, (unsigned long long) here, raw ? 100.0 * here / raw : 0, method < V32PACK_METHODS ? methods[method] : "?", note);
    }
    if (at != size)  fail ("has something behind its last part", name);
    if (o)
    {
        uint8_t  *h  = o -> data;
        put (h + 12, V32PACK_REVISION);
        put (h + 96, 128);
        put (h + 100, sizes[0]);
        put (h + 104, 128 + sizes[0]);
        put (h + 108, sizes[1]);
        put (h + 112, 128 + sizes[0] + sizes[1]);
        put (h + 116, sizes[2]);
        put (h + 120, V32PACK_MARK);
        put (h + 124, v32pack_file_crc (h, o -> size));
    }
}

static int  usage (FILE *f, int status)
{
    fputs ("v32pack pack   ROM.v32 PACKED.v32    compress a cartridge or BIOS, without loss (format 1.1: v32sim and v32emu, not the stock emulator)\n"
           "   --lossy=qoa | --lossy=vorbis[:Q]  long sounds too, no longer exactly the same but far smaller. Q: -1 to 10 (4); needs oggenc, or\n"
           "                                     ffmpeg with libvorbis\n"
           "   --from=SECONDS                    only sounds at least this long (5): short effects and waves of synthesizers stay as they are\n"
           "   --least=DECIBELS                  QOA: a sound that would come out worse than this stays as it is (20)\n"
           "v32pack unpack PACKED.v32 ROM.v32    the ROM as it was, byte for byte (lossy sounds: as they are now)\n"
           "v32pack list   ROM.v32               what is in it, and how large\n"
           "v32pack --version\n", f);
    return (status);
}

int  main (int argc, char **argv)
{
    size_t       size, whole;
    uint8_t     *in, *back;
    const char  *why;

    if (argc == 2 && !strcmp (argv[1], "--version"))  { printf ("v32pack %s\n", VERSION); return (0); }
    if (argc == 2 && (!strcmp (argv[1], "--help") || !strcmp (argv[1], "-h")))  return (usage (stdout, 0));
    int  k  = 1;
    for (int i = 1; i < argc; i++)                           // the options, out of the way
    {
        char  c;
        if (!strcmp (argv[i], "--lossy=qoa"))          lossy  = V32PACK_QOA;
        else if (!strcmp (argv[i], "--lossy=vorbis"))  lossy  = V32PACK_VORBIS;
        else if (sscanf (argv[i], "--lossy=vorbis:%lf%c", &quality, &c) == 1 && quality >= -1 && quality <= 10)  lossy  = V32PACK_VORBIS;
        else if (sscanf (argv[i], "--from=%lf%c", &from, &c) == 1)    ;
        else if (sscanf (argv[i], "--least=%lf%c", &least, &c) == 1)  ;
        else if (!strncmp (argv[i], "--", 2))  { fprintf (stderr, "v32pack: %s: not an option\n", argv[i]); return (usage (stderr, 2)); }
        else  argv[k++]  = argv[i];
    }
    argc  = k;
    int  pack  = argc == 4 && !strcmp (argv[1], "pack"), unpack  = argc == 4 && !strcmp (argv[1], "unpack"), list  = argc == 3 && !strcmp (argv[1], "list");
    if (!pack && !unpack && !list)  return (usage (stderr, 2));

    in  = file_in (argv[2], &size);
    if (size < 128 || (memcmp (in, "V32-CART", 8) && memcmp (in, "V32-BIOS", 8)))  fail ("is not a Vircon32 ROM", argv[2]);
    int  packed  = v32pack_is (in, size);
    if (packed)
    {
        if (pack)  fail ("is compressed already", argv[2]);
        if (!(back = v32pack_expand (in, size, &whole, &why)))  fail (why, argv[2]);
        if (unpack)  file_out (argv[3], back, whole);
        else         parts (in, size, argv[2], 1, NULL, 1);
        printf ("%zu -> %zu bytes\n", unpack ? size : whole, unpack ? whole : size);
        return (0);
    }
    if (unpack)  fail ("is not compressed", argv[2]);
    if (list)    { parts (in, size, argv[2], 0, NULL, 1); return (0); }

    if (get (in + 8) != 1 || get (in + 12) != 0)  fail ("is not of format 1.0", argv[2]);
    if (lossy == V32PACK_VORBIS)  vorbis_find ();
    out_t  o  = { 0 };
    bytes (&o, in, 128);
    parts (in, size, argv[2], 0, &o, 1);
    back  = v32pack_expand (o.data, o.size, &whole, &why);
    if (!back)  fail (why, argv[2]);
    // lossless: all of it the same. Lossy: the lengths, and all but the samples, which were compared one by one
    if (whole != size || memcmp (back, in, lossy ? get (in + 112) : size))  fail ("its header is not as usual, and would not come back the same: not compressed", argv[2]);
    file_out (argv[3], o.data, o.size);
    printf ("%zu -> %zu bytes, %.1f%%\n", size, o.size, 100.0 * o.size / size);
    return (0);
}
