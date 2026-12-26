// tests/packfuzz.c: damaged compressed cartridges must be refused or expanded, and never read or write out of bounds (build with ASan and
// UBSan: tests/run_pack_tests.sh). The checksum is made right again after the damage, or nothing
// would get past it. Then the long sounds, block by block in any order, as the SPU reads them. With 0 rounds: undamaged, the blocks in any order must be those
// that expanding the whole sound gives.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v32pack.h"
#include "qoa/qoa.h"
static uint32_t  seed  = 1;
static uint32_t  dice (uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return (seed % n); }
static int  blocks (const v32pack_late *l, const uint8_t *data, int tries, const uint8_t *right)
{
    v32pack_sound  *s  = v32pack_open (l -> method, data + l -> at, l -> size, l -> samples);
    int             wrong  = 0;
    if (!s)  return (1);
    uint32_t  size  = v32pack_block (s);
    while (tries--)
    {
        uint32_t  b  = dice ((l -> samples - 1) / size + 1), n  = l -> samples - b * size;
        n  = n < size ? n : size;
        uint8_t  *out  = malloc (n * 4);
        if (!v32pack_read (s, b, out) || (right && memcmp (out, right + (size_t) b * size * 4, n * 4)))  wrong++;
        free (out);
    }
    v32pack_close (s);
    return (wrong);
}

int  main (int argc, char **argv)
{
    int  rounds  = atoi (argv[1]), fine  = 0, refused  = 0;
    for (int f = 2; f < argc; f++)
    {
        FILE        *in  = fopen (argv[f], "rb");
        size_t       n, whole;
        const char  *why;
        fseek (in, 0, SEEK_END); n  = ftell (in); rewind (in);
        uint8_t  *good  = malloc (n);
        if (fread (good, 1, n, in) != n)  return (2);
        fclose (in);
        if (!rounds)
        {
            static v32pack_late  late[V32PACK_SOUNDS];
            uint8_t  *out  = v32pack_expand_most (good, n, &whole, &why, late);
            int       sounds  = 0, wrong  = out == NULL;
            for (int i = 0; out && i < V32PACK_SOUNDS; i++)
                if (late[i].method)
                {
                    uint8_t  *right  = malloc ((size_t) late[i].samples * 4);
                    wrong += !v32pack_sound_all (late[i].method, good + late[i].at, late[i].size, right, late[i].samples) || blocks (&late[i], good, late[i].method == V32PACK_RICE ? 40 : 400, right);
                    sounds++;
                    free (right);
                }
            printf ("%s: %d sounds read in any order, %d wrong\n", argv[f], sounds, wrong);
            if (wrong || !sounds)  return (1);
            free (out);
        }
        for (int r = 0; r < rounds; r++)
        {
            size_t    m  = dice (4) ? n : dice (n / 4 + 1) * 4;                  // sometimes cut short
            uint8_t  *bad  = malloc (m ? m : 1);                                 // its own block, so that ASan sees its end
            memcpy (bad, good, m);
            if (m)  for (int k = 1 + dice (6); k; k--)
            {
                size_t  at  = dice (3) ? dice (m) : dice (m < 600 ? m : 600);
                bad[at]  = dice (3) ? dice (256) : bad[at] ^ 1 << dice (8);
            }
            if (m >= 128)
            {
                uint32_t  c  = v32pack_file_crc (bad, m);
                for (int k = 0; k < 4; k++)  bad[124 + k]  = c >> 8 * k;
            }
            static v32pack_late  late[V32PACK_SOUNDS];
            uint8_t  *out  = r % 2 ? v32pack_expand (bad, m, &whole, &why) : v32pack_expand_most (bad, m, &whole, &why, late);
            if (out)  fine++; else  refused++;
            for (int i = 0; out && !(r % 2) && i < V32PACK_SOUNDS; i++)
                if (late[i].method && late[i].samples < 1 << 24)  blocks (&late[i], bad, 12, NULL);
            free (out);
            free (bad);
        }
        free (good);
    }
    printf ("%d expanded, %d refused\n", fine, refused);
    return (0);
}
