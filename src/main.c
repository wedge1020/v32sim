#include "defines.h"
#include <unistd.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/sysctl.h>
#endif
#include "devhost.h"
#include "command.h"


////////////////////////////////////////////////////////////////////////////////////////
//
// default_bios(): the BIOS to load when -B is not given. In order: $V32BIOS; the stock
// install (DEFAULT_BIOS); the StubBios shipped with v32sim (StubBios.v32 beside the
// binary, bios/StubBios.v32 of a checkout, the per-user and system installs). When none
// of them exists, DEFAULT_BIOS (so the error names the stock path).
//
static int  bios_exists (const char *path)
{
    return ((path != NULL) && (path[0] != '\0') && (access (path, R_OK) == 0));
}

static const char  *g_argv0  = NULL;      // argv[0], for the systems that cannot say where the binary is

// exe_path(): the full path of this binary into OUT; 0 when it cannot be found. /proc/self/exe
// exists on Linux only: macOS, FreeBSD and the others each have their own way, and OpenBSD and
// Haiku have none, so argv[0] (a path, or a name looked up in PATH) is the last resort.
static int  exe_path (char *out, size_t size)
{
    char       tmp[4096];
    ssize_t    n     = 0;
    const char *path = NULL;
    char       *copy = NULL;
    char       *dir  = NULL;
    char       *save = NULL;

    n  = readlink ("/proc/self/exe", out, size - 1);
    if (n <= 0)  n  = readlink ("/proc/curproc/file", out, size - 1);
    if (n <= 0)  n  = readlink ("/proc/curproc/exe",  out, size - 1);
    if (n > 0)  { out[n]  = '\0';  return (1); }

#if defined(__APPLE__)
    {
        uint32_t  len  = (uint32_t) sizeof (tmp);
        if ((_NSGetExecutablePath (tmp, &len) == 0) && (realpath (tmp, out) != NULL))  return (1);
    }
#elif defined(__FreeBSD__)
    {
        int     mib[4]  = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
        size_t  len     = sizeof (tmp);
        if ((sysctl (mib, 4, tmp, &len, NULL, 0) == 0) && (realpath (tmp, out) != NULL))  return (1);
    }
#endif

    if ((g_argv0 == NULL) || (g_argv0[0] == '\0'))  return (0);
    if (strchr (g_argv0, '/') != NULL)
        return (realpath (g_argv0, out) != NULL);

    path  = getenv ("PATH");
    if (path == NULL)  return (0);
    copy  = strdup (path);
    if (copy == NULL)  return (0);
    for (dir = strtok_r (copy, ":", &save); dir != NULL; dir = strtok_r (NULL, ":", &save))
    {
        snprintf (tmp, sizeof (tmp), "%s/%s", (dir[0] != '\0') ? dir : ".", g_argv0);
        if ((access (tmp, X_OK) == 0) && (realpath (tmp, out) != NULL))  { free (copy);  return (1); }
    }
    free (copy);
    return (0);
}

static const char  *default_bios (void)
{
    static char         buf[4096];
    static const char  *rel[] = { "StubBios.v32", "../bios/StubBios.v32", "bios/StubBios.v32",
                                  "../lib/v32sim/bios/StubBios.v32", NULL };
    const char         *env    = getenv ("V32BIOS");
    const char         *home   = getenv ("HOME");
    char                exe[4096];
    char               *slash  = NULL;
    int                 i      = 0;

    if (bios_exists (env))           return (env);
    if (bios_exists (DEFAULT_BIOS))  return (DEFAULT_BIOS);

    if (exe_path (exe, sizeof (exe)))
    {
        slash   = strrchr (exe, '/');
        if (slash != NULL)
        {
            slash[1]  = '\0';
            for (i = 0; rel[i] != NULL; i++)
            {
                snprintf (buf, sizeof (buf), "%s%s", exe, rel[i]);
                if (bios_exists (buf))  return (buf);
            }
        }
    }
    if (home != NULL)
    {
        snprintf (buf, sizeof (buf), "%s/.local/lib/v32sim/bios/StubBios.v32", home);
        if (bios_exists (buf))  return (buf);
    }
    if (bios_exists (STUB_BIOS_SYSTEM))  return (STUB_BIOS_SYSTEM);
    return (DEFAULT_BIOS);
}

int32_t   main (int32_t  argc, char **argv)
{
    ////////////////////////////////////////////////////////////////////////////////////
    //
    // declare and initialize variables
    //
    uint8_t   chk                   = FALSE;
    uint8_t   processflag           = FALSE;
    uint32_t  value                 = 0;
    uint8_t   step                  = SIM_GO;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // initialize variables
    //
    g_argv0                         = (argc > 0) ? argv[0] : NULL;
    biosfile                        = NULL;
    cartfile                        = NULL;
    memcfile                        = NULL;
    commandfile                     = NULL;
    rom_offset                      = BIOS_START_OFFSET;
    cpu_instruction                 = 0;
    cpu_immediate                   = 0;
    fetch_fault                     = 0;
    sys_error_ip_set                = FALSE;
    modeflag                        = FLAG_ASM;
    sourceflag                      = FALSE;
    branchflag                      = FALSE;
    biosasmdebugflag                = FALSE;
    bioscdebugflag                  = FALSE;
    cartasmdebugflag                = FALSE;
    cartcdebugflag                  = FALSE;
    profileflag                     = FALSE;
    runflag                         = FALSE;
    colorflag                       = FALSE;
    nextflag                        = FALSE;
    seek_word                       = 0xFFFFFFFF;
    watch_word                      = 0xFFFFFFFF;
    derefaddr                       = FALSE;
    haltflag                        = FALSE;
    exitstatus                      = 0;
    exitflag                        = FALSE;
    ndump                           = 0;
    symbolfile                      = NULL;
    consoleflag                     = FALSE;
    kbdinput                        = NULL;
    kbdport                         = -1;
    mouseport                       = -1;
    frame_us                        = 1000000 / 60;
    waitflag                        = FALSE;
    errorcheck                      = FALSE;
    sys_error                       = ERROR_NONE;
    sys_reg_show                    = FALSE;
    action                          = INPUT_INIT;
    token_label                     = NULL;
    bpoint                          = NULL;
    dpoint                          = NULL;
    lpoint                          = NULL;
    mpoint                          = NULL;
    ppoint                          = NULL;
    csub                            = NULL;
    tpoint                          = NULL;
    next_tpoint                     = NULL;
    profcount                       = 0;
    profcountsub                    = 0;
    wpoint                          = NULL;  // Watchpoint list

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Set CART starting offset as a break point
    //
    //tmp                             = listnode (LIST_MEM, CART_START_OFFSET);
    //tpoint                          = list_add (tpoint, tmp);

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Open /dev/null
    //
    devnull                         = fopen ("/dev/null", "w");
    if (devnull                    == NULL)
    {
        fprintf (stderr, "[error] could not open '/dev/null' for writing!\n");
        exit (2);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // if verbose has not been redirected, point it at devnull
    //
    if (verbose                    == NULL)
    {
        verbose                     = devnull;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // if debug has not been redirected, point it at devnull
    //
    if (debug                      == NULL)
    {
        debug                       = devnull;
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Process command-line arguments
    //
    process_args ((int32_t) argc, (int8_t **) argv);
    runctl_init ();             // --batch decides where acknowledgements go

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Open the indicated V32 file
    //
    if (cartfile                   == NULL)
    {
        DPRINTF(verbose, "[v32sim] started without specifying V32 cartridge file!\n");
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Set up 'biosfile'
    //
    if (biosfile                   == NULL)
    {
        const char  *found          = default_bios ();
        biosfile                    = (int8_t *) ralloc (sizeof (int8_t),
                                                         strlen (found) + 1,
                                                         FLAG_NONE);
        if (biosfile               == NULL)
        {
            fprintf (stderr, "[ERROR] Allocation for '%s' failed\n", "biosfile");
            exit (STRING_ALLOC_FAIL);
        }
        strcpy (biosfile, found);
        DPRINTF(verbose, "[v32sim] BIOS: %s\n", biosfile);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Our registers will be in a data_t array
    //
    init_registers ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Allocate Vircon32 IOPorts (a 2D array of ports)
    //
    init_ioports ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Allocate Vircon32 memory regions (RAM, BIOS, CART, MEMC)
    //
    init_memory ();

    ////////////////////////////////////////////////////////////////////////////////////
    //
    gpu_reset ();
    spu_reset ();

    // Initialize BIOS (load contents into memory), optionally loading any debug data
    //
    chk                             = load_memory (V32_PAGE_BIOS, biosfile);
    if ((chk == FALSE) && (biosfile != NULL))
    {
        exit (ROM_FORMAT_ERROR);        // the console refuses a malformed BIOS; the reason is on stderr
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // load any debug file labels pertaining to page being loaded (the debug file is
    // searched for next to the V32 file, unless -n was given or the file was named
    // explicitly with a --*-debug option)
    //
    if (((biosasmdebugflag != MU) && (biosasmdebug == NULL))  &&
        (chk                       == TRUE)  &&
        (biosfile                  != NULL))
    {
        load_labels (biosfile, V32_PAGE_BIOS, FLAG_SEARCH | FLAG_ASM);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // load any debug file labels pertaining to page being loaded
    //
    if (((bioscdebugflag != MU) && (bioscdebug == NULL))  &&
        (chk                       == TRUE)  &&
        (biosfile                  != NULL))
    {
        load_labels (biosfile, V32_PAGE_BIOS, FLAG_SEARCH | FLAG_C);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Initialize CART (load contents into memory), optionally loading any debug data
    //
    chk                             = load_memory (V32_PAGE_CART, cartfile);
    if ((chk == FALSE) && (cartfile != NULL))
    {
        exit (ROM_FORMAT_ERROR);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // load any debug file labels pertaining to page being loaded
    //
    if (((cartasmdebugflag != MU) && (cartasmdebug == NULL)) &&
        (chk                       == TRUE) &&
        (cartfile                  != NULL))
    {
        load_labels (cartfile, V32_PAGE_CART, FLAG_SEARCH | FLAG_ASM);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // load any debug file labels pertaining to page being loaded
    //
    if (((cartcdebugflag != MU) && (cartcdebug == NULL)) &&
        (chk                       == TRUE) &&
        (cartfile                  != NULL))
    {
        load_labels (cartfile, V32_PAGE_CART, FLAG_SEARCH | FLAG_C);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // data symbols (the C globals of the cartridge), unless debug files are off (-n)
    //
    if ((cartasmdebugflag != MU) && (chk == TRUE) && (cartfile != NULL))
    {
        sym_load_cart (cartfile);
        locals_load_cart (cartfile);
    }
    if (symbolfile != NULL)
    {
        if (sym_load_file (symbolfile) == 0)
        {
            fprintf (stderr, "[WARNING] --symbol-file: no usable symbols in '%s'\n", symbolfile);
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // If a BIOS assembly debug file was specified, process it here
    //
    if (biosasmdebug               != NULL)
    {
        load_labels (biosasmdebug, 0, FLAG_NONE | FLAG_ASM);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // If a BIOS C debug file was specified, process it here
    //
    if (bioscdebug                 != NULL)
    {
        load_labels (bioscdebug,   0, FLAG_NONE | FLAG_C);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // If a CART assembly debug file was specified, process it here
    //
    if (cartasmdebug               != NULL)
    {
        load_labels (cartasmdebug, 0, FLAG_NONE | FLAG_ASM);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // If a CART C debug file was specified, process it here
    //
    if (cartcdebug                 != NULL)
    {
        load_labels (cartcdebug,   0, FLAG_NONE | FLAG_C);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Initialize MEMC (load contents into memory)
    //
    devhost_env ();                 // V32DEV_SERVER and V32DEV_CH0..3 (a --v32dev-host option wins for its channel)
    chk                             = load_memory (V32_PAGE_MEMC, memcfile);
    if ((memcfile                  != NULL) &&
        (chk                       == FALSE))
    {
        exit (FILE_POSITION_ERROR);
    }
    if ((devhost_configured () == TRUE) && (devhost_strict () == TRUE) && ((memcfile == NULL) || (devhost_ok () == FALSE) || (memc_mailbox () == FALSE)))
    {
        fprintf (stderr, "[ERROR:DEVHOST] --v32dev-host needs a memory card (-M FILE) that can be a v32dev mailbox\n");
        exit (1);
    }
    devhost_stdin (runflag);
    memc_power_on ();   // a live v32dev mailbox is synchronized before the first instruction

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // v32io keyboard, on the requested gamepad port, and its host input
    //
    if (kbdport                    >= 0)
    {
        v32io_kbd_attach (kbdport);
    }
    if (mouseport                  >= 0)
    {
        v32mouse_attach (mouseport);
    }
    if ((v32io_tty_on () == TRUE) && (kbdinput == NULL))
    {
        if (isatty (STDIN_FILENO) == 0 || isatty (STDOUT_FILENO) == 0)
        {
            fprintf (stderr, "[ERROR] --tty needs a terminal on stdin and stdout\n");
            exit (1);
        }
        kbdinput  = (int8_t *) "stdin";
    }
    if (kbdinput                   != NULL)
    {
        if (kbdport                <  0)
        {
            v32io_kbd_attach (V32KBD_PORT);
        }
        v32io_kbd_source ((const char *) kbdinput);
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Load commands from command-file
    //
    // (Unless running unprompted, the command file is read by prompt().)

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Breakpoints from -b: the labels are loaded now, so each one can be told apart
    //
    for (value = 0; value < (uint32_t) nbreak_specs; value = value + 1)
    {
        cmd_break_spec ((const char *) break_specs[value]);
    }
    nbreak_specs                    = 0;
    expect_reach_init ();           // --expect-reach: the labels are loaded now
    heap_init ();                   // --heap: the symbols of the cartridge are loaded now

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // arm the signal handler to trap SIGINT signals (useful for getting out of
    // run mode or continues
    //
    signal (SIGINT, sigint);
    signal (SIGSEGV, sigcrash);
    signal (SIGBUS,  sigcrash);
    signal (SIGFPE,  sigcrash);
    signal (SIGABRT, sigcrash);

    v32trace_init ();
    v32trace_ready ();
    addrprof_init ();
    perf_skip_frames (frame_stats_skip);   // --stats-skip applies to the session counters too
    padscript_init ();     // --input / V32_INPUT: the gamepad is set before the first frame      // the page sizes are known once the BIOS, cart and card are loaded

    /*
    fprintf (stdout, "rom_offset: %.8X\n", rom_offset);
    */
    if ((runflag                      == FALSE) &&
        (batchflag                    == FALSE))
    {
        fprintf (stdout, "Vircon32 Simulator / Debugger  (v32sim %s)\n", VERSION);
        fprintf (stdout, "=======================================\n");
        fprintf (stdout, "[ OFFSET ] [HEXVALUES] [OPC] [DST]\n");
    }

    if (runflag                       == TRUE)
    {
        v32io_term_resume ();
    }

    audio_open ();                       // --audio: the file exists even if no frame ends
    while ((action                    != INPUT_QUIT) &&
           (haltflag                  == FALSE))
    {
        step                           = sim_before ();
        if (step                      == SIM_END)
        {
            break;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Single-step mode: commands, until one of them moves the CPU
        //
        if (step                      == SIM_PROMPT)
        {
            do
            {
                sim_show ();
                processflag            = prompt (REG(IR));
            }
            while (processflag        == FALSE);

            if (runflag               == TRUE)
            {
                v32io_term_resume ();
            }
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // 'quit' (or the end of the input, or a failed 'expect' in batch mode): do not
        // run one more instruction
        //
        if (action                    == INPUT_QUIT)
        {
            break;
        }

        sim_after ();
    }

    if ((frame_limit == TRUE) && (exitstatus == 0) && (exitflag == TRUE) && (shots_complete () == FALSE))
    {
        exitstatus                  = 2;
    }
    if ((check_failures > 0) && (exitstatus == 0))
    {
        exitstatus                  = 1;     // an expect failed, or an until timed out
    }
    if ((script_errors > 0) && (exitstatus == 0) && (batchflag == TRUE))
    {
        exitstatus                  = 4;     // a command of the script could not be understood
    }
    if ((halted_by_hlt == TRUE) && (halt_status >= 0) && (exitstatus == 0))
    {
        exitstatus                  = (uint8_t) halt_status;   // --halt-status: HLT is told apart from a clean 0
    }
    expect_reach_end ();                     // --expect-reach: EXPECT MISSED, if the labels were not reached
    if (expect_missed                == TRUE)
    {
        exitstatus                  = 1;     // an expect failed (it outranks the frame limit, a system error, HLT)
    }
    if (quit_status_set              == TRUE)
    {
        exitstatus                  = quit_status;
    }
    if ((turbo_mode == TRUE) && (turbo_report == TRUE))
    {
        fprintf (stderr, "[turbo] fast-forwarded %llu spin-loop cycles, dropped %llu queued GPU draws\n",
                 (unsigned long long) spin_skipped, (unsigned long long) gpu_skipped);
    }
    shots_report ();
    gputrace_close ();
    ft_write ();
    addrprof_write ();
    framestats_write ();
    heap_report ();
    v32trace_write ();
    if (consoleflag == TRUE)
    {
        gpu_console_show (stdout);
    }
    v32io_shutdown ();
    memc_save ();   // flush any memory card changes to its file

    for (uint32_t d = 0; d < ndump; d = d + 1)          // every --dump, in the order given (before 20261213-dev only the last one counted)
    {
        if ((dump_words (dumpspec[d]) != 0) && (exitstatus == 0) && (quit_status_set == FALSE))
        {
            exitstatus              = 5;     // --dump could not print what was asked
        }
    }
    if (batchflag                    == FALSE)
    {
        fprintf (stdout, "------------------------------------\n");
        fprintf (stdout, "IP: 0x%.8X\n", REG(IP));
        fprintf (stdout, "IR: 0x%.8X\n", REG(IR));
        fprintf (stdout, "IV: 0x%.8X\n", REG(IV));
        fprintf (stdout, "------------------------------------\n");
        if (displayshow  (dpoint, 0)  != 0)
        {
            fprintf (stdout, "------------------------------------\n");
        }
        fprintf (stdout, "SYSTEM HALTED\n");
    }
    fflush (stdout);

    rfree (reg);
    rfree (memory);
    rfree (ioports);

    if ((devnull                      != NULL) &&
        (devnull                      != stderr))
    {
        fclose (devnull);
    }

    if ((verbose                      != NULL) &&
        (verbose                      != stderr) &&
        (verbose                      != devnull))
    {
        fclose (verbose);
    }

    return ((int32_t) exitstatus);
}
