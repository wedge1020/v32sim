// portable.h: output files whose folder does not exist yet (the same helper as v32as's inc/portable.h)
//
// v32_fopen_out (path, mode)  fopen for an output file: when it fails with ENOENT, the missing folders of PATH are
//                             created (mkdir on POSIX, _mkdir on Windows), each one, left to right, and the fopen is
//                             tried again. A plain file in the way of a folder still fails, with the usual errno.
//                             It never truncates a Vircon32 file: when PATH exists and starts with the signature of a
//                             cartridge, BIOS, memory card, program ROM, texture or sound (V32-CART, V32-BIOS, V32-MEMC,
//                             V32-VBIN, V32-VTEX, V32-VSND), it says so on stderr and fails with EEXIST. That is the
//                             file a mistyped option would destroy: `--frame-stats bin/game.v32` (the CSV name left
//                             out) took the cartridge as the CSV file and wrote over it.
// v32_mkparents (path)        the same folder creation without opening anything, for open (O_CREAT) and for libraries
//                             that open the file themselves; returns 0 when the folder exists afterwards (or PATH has none)
#ifndef V32_PORTABLE_H
#define V32_PORTABLE_H

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define v32_mkdir1(d)  _mkdir (d)
#else
#define v32_mkdir1(d)  mkdir ((d), 0777)
#endif

// strrchr (path, '/'), for paths of Windows as well: typed there, or in the .debug files of a program built there
static inline char  *v32_last_slash (const char *path)
{
    const char  *a  = strrchr (path, '/');
    const char  *b  = strrchr (path, '\\');

    return ((char *) (((b != NULL) && ((a == NULL) || (b > a))) ? b : a));
}

static inline int  v32_mkparents (const char *path)
{
    char    *dir;
    size_t   n, i;
    int      rc = 0;

    if (path == NULL)
    {
        return (-1);
    }
    n = strlen (path);
    while (n > 0 && path[n - 1] != '/' && path[n - 1] != '\\')
    {
        n--;
    }
    if (n <= 1)
    {
        return (0);                             // no folder part, or only the root
    }
    if ((dir = (char *) malloc (n + 1)) == NULL)
    {
        return (-1);
    }
    memcpy (dir, path, n);
    dir[n] = '\0';

    // each prefix that ends at a separator, left to right (an existing one fails with EEXIST, which is fine)
    for (i = 1; i < n; i++)
    {
        if ((dir[i] == '/' || dir[i] == '\\') && dir[i - 1] != ':' && dir[i - 1] != '/' && dir[i - 1] != '\\')
        {
            dir[i] = '\0';
            (void) v32_mkdir1 (dir);
            dir[i] = path[i];
        }
    }
    {
        struct stat  st;

        rc = (stat (dir, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR) ? 0 : -1;
    }
    free (dir);
    return (rc);
}

// v32_tmpfile: tmpfile () in the user's folder for such files. Windows' own may want to make it in the root of the drive,
// where only an administrator can
#ifdef _WIN32
#define V32_NOWHERE  "NUL"
static inline FILE  *v32_tmpfile (void)
{
    char  *name  = _tempnam (NULL, "v32");
    FILE  *f     = (name != NULL) ? fopen (name, "w+bTD") : NULL;       // D: gone when it is closed

    free (name);
    return (f);
}
#else
#define V32_NOWHERE  "/dev/null"
static inline FILE  *v32_tmpfile (void)  { return (tmpfile ()); }
#endif

// 1 when the file at PATH exists and starts with a Vircon32 signature (see v32_fopen_out)
static inline int  v32_is_vircon_file (const char *path)
{
    static const char *const  sig[] = { "CART", "BIOS", "MEMC", "VBIN", "VTEX", "VSND" };
    char                      hdr[8];
    FILE                     *fp;
    size_t                    n;
    size_t                    i;

    if (path == NULL || (fp = fopen (path, "rb")) == NULL)
    {
        return (0);
    }
    n  = fread (hdr, 1, sizeof (hdr), fp);
    fclose (fp);
    if (n != sizeof (hdr) || memcmp (hdr, "V32-", 4) != 0)
    {
        return (0);
    }
    for (i = 0; i < sizeof (sig) / sizeof (sig[0]); i++)
    {
        if (memcmp (hdr + 4, sig[i], 4) == 0)
        {
            return (1);
        }
    }
    return (0);
}

static inline FILE  *v32_fopen_out (const char *path, const char *mode)
{
    FILE  *fp;

    if (mode != NULL && (mode[0] == 'w' || mode[0] == 'a') && v32_is_vircon_file (path))
    {
        fprintf (stderr, "[ERROR] '%s' is a Vircon32 file (cartridge, BIOS, memory card, ROM, texture or sound): "
                 "not writing output over it. Was the file name of an output option left out?\n", path);
        errno = EEXIST;
        return (NULL);
    }
    fp = fopen (path, mode);

    if (fp != NULL || errno != ENOENT || path == NULL)
    {
        return (fp);
    }
    if (v32_mkparents (path) != 0)
    {
        errno = ENOENT;
        return (NULL);
    }
    return (fopen (path, mode));
}

#endif
