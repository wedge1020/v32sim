// tests/packfuzz.c: damaged compressed cartridges must be refused or expanded, and never read or write out of bounds (build with ASan and
// UBSan: tests/run_pack_tests.sh). Nearly all are refused: the checksum is the last thing looked at, after everything has been expanded.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "v32pack.h"
#include "qoa/qoa.h"
static uint32_t  seed  = 1;
static uint32_t  dice (uint32_t n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return (seed % n); }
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
            uint8_t  *out  = v32pack_expand (bad, m, &whole, &why);
            if (out)  fine++; else  refused++;
            free (out);
            free (bad);
        }
        free (good);
    }
    printf ("%d expanded, %d refused\n", fine, refused);
    return (0);
}
