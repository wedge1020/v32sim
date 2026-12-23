// v32debug.h: v32sim's debugger for a program that runs the console through core/v32core.h, and that cannot wait for a
// command: it calls v32dbg_run_frame() instead of v32_run_frame(), and hands over command lines when the run has stopped.
//
// Link libv32debug.a (make core), libv32devices.a, libv32core.a, in this order.
//
//   v32dbg_enter ();                             the debugger's CPU takes over where the core's is, stopped
//   for (;;) {                                   once per frame:
//       switch (v32dbg_run_frame ()) ...
//       text = v32dbg_output (&n);               what there is to show
//       if (v32dbg_stopped () && a line was typed)  v32dbg_command (line);
//   }
#ifndef V32DEBUG_H
#define V32DEBUG_H
#include <stddef.h>

enum { V32DBG_FRAME,                              // a frame has ended
       V32DBG_STOPPED,                            // a command is wanted
       V32DBG_HALTED,                             // the program ran HLT. Commands can still look at it
       V32DBG_LEFT };                             // 'quit': the core's CPU has the console again

int         v32dbg_enter     (void);              // 0, or 1: the console is off. Labels come from the files beside the ROM's name
void        v32dbg_leave     (void);
int         v32dbg_active    (void);
void        v32dbg_restarted (void);              // after v32_power_on(): goes on if it was active, breakpoints included
int         v32dbg_stopped   (void);
int         v32dbg_run_frame (void);              // to the end of the frame, or to a stop within it
void        v32dbg_command   (const char *line);  // while stopped. An empty line repeats the last step
void        v32dbg_stop      (void);              // stop at the next instruction
const char *v32dbg_where    (void);              // while stopped: "main.c:12 in main", or "" if no source is known
const char *v32dbg_output    (size_t *length);    // text since the last call, for the user
#endif
