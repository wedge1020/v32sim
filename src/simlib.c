#ifdef V32_DEBUGLIB
#include <setjmp.h>                               // first: see core/v32core.c
#include "defines.h"
#include "devhost.h"
#include "cpu.h"
#include "v32debug.h"

////////////////////////////////////////////////////////////////////////////////////////
//
// simlib.c: the debugger as a library (inc/v32debug.h). In place of main.c, args.c, pace.c, the terminal (v32io.c) and
// the reading of commands (input.c). Its CPU is decode.c, as in the simulator; the state moves between it and the core's
// own CPU (core/cpu.c) when the debugger is entered and left, which can be between any two instructions.
//
////////////////////////////////////////////////////////////////////////////////////////

uint32_t        frame_us  = 0;                    // the host does the pacing
v32_stats       v32hw_stats;

static int      ready;                            // the simulator's state has been set up
static int      active;
static int      fetched;                          // sim_before() has been done for the next instruction...
static int      wanting;                          // ...and a command is wanted before it runs
static FILE    *out;
static FILE    *nowhere;
static char    *text;
static size_t   room;
static char     labels_of[1024];                  // the cartridge whose labels are loaded
static jmp_buf  back;
static int      inside;

//
// what is printed is kept in a temporary file until the host asks for it
//
FILE  *v32_stdout (void)  { return ((out != NULL) ? out : v32_real_stdout ()); }
FILE  *v32_stderr (void)  { return ((active && (out != NULL)) ? out : v32_real_stderr ()); }

const char *v32dbg_output (size_t *length)
{
    long    n  = (out != NULL) ? ftell (out) : 0;

    *length  = 0;
    if (n <= 0)
    {
        return ("");
    }
    if ((size_t) n >= room)
    {
        room  = (size_t) n + 4096;
        text  = realloc (text, room);
        if (text == NULL)  { room  = 0;  return (""); }
    }
    fflush (out);
    rewind (out);
    *length  = fread (text, 1, (size_t) n, out);
    text[*length]  = '\0';
    rewind (out);
    return (text);
}

//
// exit() in a command: back to the host
//
_Noreturn void  v32dbg_exit (int status)
{
    (void) status;
    if (inside)
    {
        longjmp (back, 1);
    }
    (exit) (status);
}

////////////////////////////////////////////////////////////////////////////////////////
//
// the hooks of the core that are main.c's or pace.c's in the simulator. The table makes the linker take every group from
// here, not from hooks_none.c
//
void  pace_frame (uint64_t t)  { (void) t; }

void  v32dbg_note_stats (void)                    // a frame is ending (corehooks.c)
{
    uint32_t  c[4];
    int32_t   left  = ISYSPORTGET(GPU_RemainingPixels);

    perf_last_frame (c);
    v32hw_stats.frame     = frames_run + 1;
    v32hw_stats.cycles    = ISYSPORTGET(TIM_CycleCounter);
    v32hw_stats.pixels    = V32_MAXPIX - ((left < 0) ? 0 : left);
    v32hw_stats.draws     = (int) c[0];
    v32hw_stats.dropped   = (int) c[1];
    v32hw_stats.clears    = (int) c[2];
    v32hw_stats.textures  = (int) c[3];
    v32hw_stats.sounds    = spu_channels_playing ();
    v32hw_stats.waited    = waitflag;
}

const void *const v32dbg_hooks[]  =
{
    profile_frame, heap_frame, runctl_frame, debug_unload, framestats_frame, perf_new_frame, turbo_reset, v32trace_frame,
    gputrace_frame, shots_frame, padscript_frame, audio_frame, ft_now, state_wr32
};

//
// the terminal: there is none
//
static void  no_terminal (void)  { fprintf (v32_stdout (), "[ERROR] there is no terminal here to take keys from\n"); }
int   v32io_kbd_source   (const char *spec)  { (void) spec;  no_terminal ();  return (-1); }
void  v32io_term_suspend (void)  {}
void  v32io_term_resume  (void)  {}
void  v32io_shutdown     (void)  {}

////////////////////////////////////////////////////////////////////////////////////////
//
// setting up: what main() does before its loop, for a console that is running already
//
static void  streams (void)                       // v32_power_on() has set these to stderr
{
    devnull  = nowhere;
    verbose  = debug  = nowhere;
    display  = v32_stdout ();
}

static void  forget_run (void)                    // the call stack and the stops that belong to the run before
{
    while (tpoint != NULL)
    {
        linked_l  *t  = tpoint;

        tpoint  = tpoint -> next;
        rfree (t);
    }
    next_tpoint  = NULL;
    seek_word    = 0xFFFFFFFF;
    nextflag     = FALSE;
    ignoreflag   = FALSE;
    retflag      = FALSE;
    srcdebug_cancel ();
    runctl_reset ();
}

static void  labels (void)
{
    if ((cartfile == NULL) || (0 == strcmp (labels_of, (char *) cartfile)))
    {
        return;
    }
    snprintf (labels_of, sizeof (labels_of), "%s", (char *) cartfile);
    source_forget ();
    load_labels (cartfile, V32_PAGE_CART, FLAG_SEARCH | FLAG_ASM);
    load_labels (cartfile, V32_PAGE_CART, FLAG_SEARCH | FLAG_C);
    sym_load_cart (cartfile);
    locals_load_cart (cartfile);
}

static void  take (void)                          // the state from the core's CPU
{
    int  i  = 0;

    for (i = 0; i < 16; i = i + 1)  REG(i)  = v32hw_cpu.r[i];
    rom_offset       = v32hw_cpu.pc;
    REG(IP)          = (int32_t) v32hw_cpu.pc;
    cpu_instruction  = v32hw_cpu.insn;
    cpu_immediate    = v32hw_cpu.imm;
    SYSPORTSET(TIM_CycleCounter, v32hw_cpu.cyc);
    haltflag         = v32core_halted;
    fetched          = 0;
    wanting          = 0;
}

static void  give (void)                          // ...and back
{
    int  i  = 0;

    for (i = 0; i < 16; i = i + 1)  v32hw_cpu.r[i]  = REG(i);
    v32hw_cpu.pc    = rom_offset;
    v32hw_cpu.insn  = cpu_instruction;
    v32hw_cpu.imm   = cpu_immediate;
    v32hw_cpu.cyc   = ISYSPORTGET(TIM_CycleCounter);
}

static int  told (int how)                        // v32_get_regs() and the like go on telling the truth
{
    if (active && (memory != NULL))  give ();
    return (how);
}

int  v32dbg_enter (void)
{
    if (active)              return (0);
    if (memory == NULL)      return (1);
    if (!ready)
    {
        ready        = 1;
        out          = v32_tmpfile ();
        nowhere      = fopen (V32_NOWHERE, "w");
        modeflag     = FLAG_ASM;
        seek_word    = watch_word  = 0xFFFFFFFF;
        action       = INPUT_INIT;
    }
    active      = 1;
    streams ();
    status_out  = NULL;
    perf_history (TRUE);
    forget_run ();
    labels ();
    take ();
    runflag     = FALSE;
    return (0);
}

void  v32dbg_leave (void)
{
    if (!active)  return;
    active   = 0;
    runflag  = FALSE;
    perf_history (FALSE);
    if (memory != NULL)
    {
        give ();
        v32core_halted  = haltflag;
        haltflag        = FALSE;
    }
}

const char *v32dbg_where (void)
{
    static char  where[600];

    where[0]  = '\0';
    if (v32dbg_stopped () != 0)  srcdebug_describe (rom_offset, where, sizeof (where), TRUE);
    return (where);
}

int  v32dbg_active (void)   { return (active); }
int  v32dbg_stopped (void)  { return (active && wanting); }

void  v32dbg_restarted (void)
{
    labels_of[0]  = '\0';                         // power-off took them out
    if (!active)  return;
    if (memory == NULL)
    {
        active  = 0;
        return;
    }
    streams ();
    forget_run ();
    labels ();
    take ();
    runflag  = TRUE;                              // breakpoints stop it; v32dbg_stop() does at once
}

////////////////////////////////////////////////////////////////////////////////////////
//
// running
//
void  v32dbg_stop (void)
{
    if (active)  runflag  = FALSE;
}

static int  run (void)
{
    uint32_t  frame  = frames_run;

    while (haltflag == FALSE)
    {
        if (!fetched)
        {
            fetched  = 1;
            if (sim_before () == SIM_PROMPT)
            {
                wanting  = 1;
                sim_show ();
                return (V32DBG_STOPPED);
            }
        }
        fetched  = 0;
        sim_after ();
        if (frames_run != frame)
        {
            return (V32DBG_FRAME);
        }
    }
    return (V32DBG_HALTED);
}

int  v32dbg_run_frame (void)
{
    int  how  = V32DBG_STOPPED;

    if (!active)   return (V32DBG_LEFT);
    if (wanting)   return (V32DBG_STOPPED);
    if (haltflag)                                 // nothing to run, but there is still something to look at
    {
        fetched  = 1;
        wanting  = 1;
        (void) sim_before ();
        runflag  = FALSE;
        fprintf (v32_stdout (), "[halt] the program has ended (HLT)\n");
        sim_show ();
        return (told (V32DBG_HALTED));
    }
    inside  = 1;
    if (setjmp (back) == 0)  how  = run ();
    inside  = 0;
    return (told (how));
}

void  v32dbg_command (const char *line)
{
    char     *copy  = NULL;
    uint8_t   go    = FALSE;

    if (!active || !wanting)  return;
    copy     = strdup (line);
    inside   = 1;
    if (setjmp (back) == 0)
    {
        go  = prompt_line ((uint8_t *) copy, REG(IR));
    }
    inside   = 0;
    free (copy);
    if (action == INPUT_QUIT)
    {
        action    = INPUT_INIT;
        haltflag  = FALSE;
        v32dbg_leave ();
        return;
    }
    if (go == FALSE)
    {
        told (0);                                 // it may have changed a register
        sim_show ();                              // the next command is for the same instruction
        return;
    }
    wanting  = 0;
}
#endif
