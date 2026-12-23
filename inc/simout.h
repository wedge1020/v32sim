// simout.h: put ahead of every source of the libraries (cc -include, see `make core`). What they print goes to streams the
// host chooses (HOOKS_out: the real ones, unless the program has its own), and what would end the simulator ends a command.
#ifndef V32_SIMOUT_H
#define V32_SIMOUT_H
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
FILE  *v32_stdout (void);
FILE  *v32_stderr (void);
static inline FILE  *v32_real_stdout (void)  { return (stdout); }
static inline FILE  *v32_real_stderr (void)  { return (stderr); }
#undef   stdout
#undef   stderr
#define  stdout          v32_stdout ()
#define  stderr          v32_stderr ()
#define  printf(...)     fprintf (stdout, __VA_ARGS__)
#define  puts(s)         fprintf (stdout, "%s\n", (s))
#define  putchar(c)      fputc ((c), stdout)
#ifdef V32_DEBUGLIB
_Noreturn void  v32dbg_exit (int);
#define  exit(status)    v32dbg_exit (status)
#endif
#endif
