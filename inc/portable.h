// portable.h: output files whose folder does not exist yet (the same helper as v32as's inc/portable.h)
//
// v32_fopen_out (path, mode)  fopen for an output file: when it fails with ENOENT, the missing folders of PATH are
//                             created (mkdir on POSIX, _mkdir on Windows), each one, left to right, and the fopen is
//                             tried again. A plain file in the way of a folder still fails, with the usual errno.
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

static inline FILE  *v32_fopen_out (const char *path, const char *mode)
{
    FILE  *fp = fopen (path, mode);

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
