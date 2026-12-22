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
// global variables - important file and memory/register resources
//
FILE     *display;
FILE     *devnull;
FILE     *debug;
FILE     *verbose;
int8_t   *biosfile;
int8_t   *cartfile;
int8_t   *memcfile;
int8_t   *commandfile;
uint8_t   command_started          = FALSE;
int8_t   *biosasmdebug;
int8_t   *cartasmdebug;
int8_t   *bioscdebug;
uint8_t   sourceflag;          // show source line overlay
int8_t   *debugdir;          // extra place to look for debug files
int8_t   *cartcdebug;
data_t   *reg;
int8_t   *token_label;

////////////////////////////////////////////////////////////////////////////////////////
//
// Variables related to IOPorts and memory
//
data_t   **ioports;
vtex_t    *bios_vtex;  // for managing textures and regions within textures
vtex_t    *cart_vtex;  // for managing textures and regions within textures
gamepad_t *gamepad;
mem_t     *memory;
int8_t     sys_error;
uint8_t    sys_reg_show;

////////////////////////////////////////////////////////////////////////////////////////
//
// flags
//
uint8_t   action;
uint8_t   modeflag;
uint8_t   biosasmdebugflag;
uint8_t   bioscdebugflag;
uint8_t   cartasmdebugflag;
uint8_t   cartcdebugflag;
uint8_t   profileflag;
uint8_t   runflag;
uint8_t   colorflag;
uint8_t   branchflag;
uint8_t   ignoreflag;
uint8_t   retflag;
uint8_t   nextflag;
uint64_t  insn_count;          // instructions executed (the source-level steps tell progress by it)
uint8_t   derefaddr;
uint8_t   errorcheck;
uint8_t   haltflag;
uint8_t   exitstatus;      // process exit status: 0 HLT, 2 frame limit, 3 system error (-x)
uint8_t   consoleflag;     // --console: print the text screen when the run ends
int8_t   *break_specs[MAX_BREAK_SPECS];  // -b arguments, resolved once the labels are loaded
int32_t   nbreak_specs;
int8_t   *dumpspec[DUMP_MAX];  // --dump=N[@ADDR|@LABEL]: print N RAM words after the run (each --dump, in order)
uint32_t  ndump;
uint8_t   dirty_ram;                             // --dirty-ram: 1 a word, 2 random words; back to 0 once done
uint32_t  dirty_word                         = 0xFFFFFFFF;
uint8_t   warn_halt;
int32_t   halt_status = -1;
uint8_t   halted_by_hlt;
uint8_t   exitflag;        // -x: the exit status reports how the program ended
int8_t   *symbolfile;      // --symbol-file=FILE: data symbols (v32cc NAME.asm.sym format)
int8_t   *kbdinput;        // --kbd-input: host source of v32kbd keys
int32_t   mouseport;       // --v32mouse: gamepad port of the mouse, -1 = none
int32_t   kbdport;         // --v32kbd: gamepad port of the keyboard, -1 = none
uint8_t   waitflag;
uint8_t   wordsize;
uint32_t  next_bt_lvl;
uint32_t  profcount;
uint32_t  profcountsub;
uint32_t  profcountopcode[64];
uint32_t  rom_offset;
uint32_t  cpu_instruction;      // the console's Instruction register: what the last fetch left there
uint32_t  cpu_immediate;        // and ImmediateValue, which an instruction without an immediate keeps
uint8_t   fetch_fault;          // the next instruction cannot be fetched: 1 its word, 2 its immediate word
uint32_t  sys_error_ip;         // IP as the console had it when an error was raised, when not IP+1/+2
uint8_t   sys_error_ip_set;
uint32_t  seek_word;
uint32_t  watch_word;
linked_l *bpoint; // breakpoint list
linked_l *dpoint; // display list
linked_l *lpoint; // label list
linked_l *mpoint; // tracking allocated memory
linked_l *ppoint; // subroutine profiling list
linked_l *csub;   // current subroutine
linked_l *tpoint; // backtrace list
linked_l *next_tpoint;  // position for next (when nexting over subroutine)
wpoint_t *wpoint; // watchpoint list

////////////////////////////////////////////////////////////////////////////////////////
//
// initialize our opcodes array with the available instructions
//
opcode_t  lookup[64]                =
{
    { "HLT"  }, { "WAIT"  }, { "JMP"   }, { "CALL" },
    { "RET"  }, { "JT"    }, { "JF"    }, { "IEQ"  },
    { "INE"  }, { "IGT"   }, { "IGE"   }, { "ILT"  },
    { "ILE"  }, { "FEQ"   }, { "FNE"   }, { "FGT"  },
    { "FGE"  }, { "FLT"   }, { "FLE"   }, { "MOV"  },
    { "LEA"  }, { "PUSH"  }, { "POP"   }, { "IN"   },
    { "OUT"  }, { "MOVS"  }, { "SETS"  }, { "CMPS" },
    { "CIF"  }, { "CFI"   }, { "CIB"   }, { "CFB"  },
    { "NOT"  }, { "AND"   }, { "OR"    }, { "XOR"  },
    { "BNOT" }, { "SHL"   }, { "IADD"  }, { "ISUB" },
    { "IMUL" }, { "IDIV"  }, { "IMOD"  }, { "ISGN" },
    { "IMIN" }, { "IMAX"  }, { "IABS"  }, { "FADD" },
    { "FSUB" }, { "FMUL"  }, { "FDIV"  }, { "FMOD" },
    { "FSGN" }, { "FMIN"  }, { "FMAX"  }, { "FABS" },
    { "FLR"  }, { "CEIL"  }, { "ROUND" }, { "SIN"  },
    { "ACOS" }, { "ATAN2" }, { "LOG"   }, { "POW"  }
};

static uint8_t  decodeflags         = FLAG_NONE;

////////////////////////////////////////////////////////////////////////////////////////
//
// dirty_the_ram(): --dirty-ram. The console zeroes its RAM at power-on and the StandardBios
// leaves it like that, but any other BIOS may have used it: a cartridge that counts on zeros
// works with one BIOS and fails with the next. Every word below the stack pointer is set once,
// before the cartridge's first instruction.
//
static void  dirty_the_ram (void)
{
    uint32_t  addr                     = 0;
    uint32_t  word                     = 0x2545F491;

    for (addr                          = 0;
         addr                          < (uint32_t) REG(SP);
         addr                          = addr + 1)
    {
        if (dirty_ram                 == 2)  // xorshift32: the same words in every run
        {
            word                       = word ^ (word << 13);
            word                       = word ^ (word >> 17);
            word                       = word ^ (word << 5);
        }
        memory_set (addr, (int32_t) ((dirty_ram == 2) ? word : dirty_word), FALSE);
    }
    dirty_ram                          = 0;
}

////////////////////////////////////////////////////////////////////////////////////////
//
// fetch_instruction(): update IP, IR, IV (and decodeflags) from rom_offset
//
static void  fetch_instruction (void)
{
    // --dirty-ram: the BIOS has just handed over to the cartridge
    if ((dirty_ram                    != 0) &&
        (((uint32_t) REG(IP) >> 28)   == 2))
    {
        dirty_the_ram ();
    }

    REG(IP)                            = rom_offset;
    fetch_fault                        = 0;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // The usual case, kept short: the instruction (and its immediate word) lie inside a
    // loaded ROM/RAM page. Anything else (the memory card page, which counts accesses,
    // or a fetch that fails) takes the general path below.
    //
    {
        uint32_t      ip      = (uint32_t) rom_offset;
        uint32_t      offset  = ip & 0x0FFFFFFF;
        const mem_t  *m       = memory + ((ip & V32_PAGE_MASK) >> 28);

        if (__builtin_expect (((ip & V32_PAGE_MASK) != (V32_PAGE_MEMC << 28)) &&
                              (m -> data != NULL) && (offset + 1 < m -> size), 1))
        {
            const data_t  *d  = m -> data + offset;

            REG(IR)  = d -> value.i32;
            if ((REG(IR) & IMMVAL_MASK) == IMMVAL_MASK)
            {
                decodeflags  = FLAG_IMMEDIATE;
                REG(IV)      = (d + 1) -> value.i32;
            }
            else
            {
                decodeflags  = FLAG_NONE;
                REG(IV)      = 0x00000000;
            }
            return;
        }
    }

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // An unreadable address is not an error until the CPU tries to FETCH from it (jumps
    // do not check their target). The console then reports the error on that fetch:
    // R1 = the address after the failed word, R2 and R3 = the instruction and immediate
    // registers as the PREVIOUS instruction left them. Here the fault is only noted; it
    // is raised when the instruction would run. IR and IV show those registers meanwhile.
    //
    if (memory_chk (REG(IP), FLAG_READ, TRUE) == FALSE)
    {
        fetch_fault                    = 1;
        REG(IR)                        = cpu_instruction;
        REG(IV)                        = cpu_immediate;
        decodeflags                    = FLAG_NONE;
        return;
    }

    REG(IR)                            = IMEMGET(REG(IP)); // current instruction
    if ((REG(IR) & IMMVAL_MASK)       == IMMVAL_MASK)
    {
        decodeflags                    = FLAG_IMMEDIATE;
        if (memory_chk (REG(IP) + 1, FLAG_READ, TRUE) == FALSE)
        {
            fetch_fault                = 2;
            REG(IV)                    = cpu_immediate;
            return;
        }
        REG(IV)                        = IMEMGET(REG(IP) + 1);
    }
    else
    {
        REG(IV)                        = 0x00000000;
        decodeflags                    = FLAG_NONE;
    }
}

//
// show_fetch_fault(): what the debugger shows for an instruction that cannot be fetched
//
static void  show_fetch_fault (void)
{
    fprintf (stdout, "<cannot fetch: 0x%.8X is not readable (InvalidMemoryRead when it runs)>\n",
                     REG(IP) + fetch_fault - 1);
}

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
    linked_l *btmp                  = NULL;
    uint8_t   chk                   = FALSE;
    uint8_t   errorflag             = FLAG_NONE;
    uint8_t   processflag           = FALSE;
    uint32_t  value                 = 0;
    uint32_t  old_count             = 0;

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
    wordsize                        = 4;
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
            v32io_kbd_attach (0);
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
        ////////////////////////////////////////////////////////////////////////////////
        //
        // --expect-reach: the instruction about to run is at one of the labels
        //
        if ((expect_reach_arg           != NULL) && (expect_reach_check (rom_offset) == TRUE))
        {
            break;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Check for breakpoint
        //
        btmp                           = bpoint;
        while (btmp                   != NULL)
        {
            linked_l  *bnext           = btmp -> next;      // a one-shot (tbreak) leaves the list

            value                      = btmp -> RAW;
            if (rom_offset            == value)
            {
                char  where[600];

                srcdebug_describe (value, where, sizeof (where), TRUE);
                if (colorflag         == TRUE)
                {
                    fprintf (stdout, "\e[1;31m");
                }
                if (where[0]          != '\0')
                {
                    status_printf ("[%s] triggered on 0x%.8X (%s)\n",
                                   (btmp -> space == BP_TEMP) ? "tbreak" : "breakpoint", value, where);
                }
                else
                {
                    status_printf ("[%s] triggered on 0x%.8X\n",
                                   (btmp -> space == BP_TEMP) ? "tbreak" : "breakpoint", value);
                }
                if (colorflag         == TRUE)
                {
                    fprintf (stdout, "\e[m");
                }
                runflag                = FALSE;
                if (btmp -> space     == BP_TEMP)
                {
                    list_grab (&bpoint, btmp);
                    rfree (btmp);
                }
            }
            btmp                       = bnext;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Check for instruction opcode (watchfor trigger)
        //
        if (watch_word                == REG(IR))
        {
            if (colorflag             == TRUE)
            {
                fprintf (stdout, "\e[1;31m");
            }
            status_printf ("[watchfor] trigger encountered (0x%.8X)\n", watch_word);
            if (colorflag             == TRUE)
            {
                fprintf (stdout, "\e[m");
            }
            runflag                    = FALSE;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Check for delayed break to single-step via seek_word (argument)
        //
        if (rom_offset                == seek_word)
        {
            runflag                    = FALSE;
            seek_word                  = 0xFFFFFFFF;  // a 'next' stops there once, not at every later pass
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Update the InstructionPointer and InstructionRegister
        //
        fetch_instruction ();

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Running unprompted (-r): there is no prompt to feed the command file, so run
        // it now that the first instruction is fetched, then fetch again (it may have
        // moved IP)
        //
        if ((commandfile              != NULL) && (runflag == TRUE) && (command_started == FALSE))
        {
            DPRINTF(verbose, "LOADING COMMAND-FILE\n");
            load_command ();
            fetch_instruction ();
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Source-level stepping (step and next in the source modes, finish, until): the engine looks at the
        // instruction about to run and says whether the line has changed
        //
        if ((srcdebug_stepping       == TRUE) && (srcdebug_check () == TRUE))
        {
            runflag                    = FALSE;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Error checking (-e, set errorchk=true) while running: stop BEFORE an instruction
        // that would raise a hardware error. The -v trace below has always done this; without
        // the trace the check was never made, so a 'continue' ran straight into the error
        // (fixed in 20261203-dev). The prompt then shows the instruction with its [!]ERROR[!]
        // mark; the next step or continue executes it.
        //
        if ((errorcheck               == TRUE) &&
            (runflag                  == TRUE) &&
            (verbose                  != stderr))
        {
            if (fetch_fault           != 0)
            {
                runflag                = FALSE;
            }
            else if (decode (REG(IR), REG(IV), FREG(IV), decodeflags | FLAG_ERROR) == FALSE)
            {
                runflag                = FALSE;
            }
            sys_error                  = ERROR_NONE;     // the check only looked; nothing failed yet
            if (runflag               == FALSE)
            {
                status_printf ("[errorchk] the next instruction would raise a CPU error\n");
            }
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // If verbosity is enabled and we are in continuation mode
        //
        if ((verbose                  == stderr) &&
            (runflag                  == TRUE))
        {
            put_word (REG(IR), FLAG_DISPLAY);

            ////////////////////////////////////////////////////////////////////////////
            //
            // If enabled, check for error generating instruction
            //
            if ((errorcheck           == TRUE) &&
                (fetch_fault          == 0))
            {
                errorflag              = decode (REG(IR), REG(IV), FREG(IV),
                                                 decodeflags    | FLAG_ERROR);

                ////////////////////////////////////////////////////////////////////////
                //
                // If errorflag is false (there is a detected problem), kick back
                // to te prompt, set up error highlighting.
                //
                if (errorflag         == FALSE)
                {
                    runflag            = FALSE;
                    decodeflags        = decodeflags            | FLAG_ERROR;
                }
            }
            else if ((errorcheck      == TRUE) &&
                     (fetch_fault     != 0))
            {
                runflag                = FALSE;   // the error check stops before a failing fetch too
            }

            ////////////////////////////////////////////////////////////////////////////
            //
            // Display the current instruction
            //
            if (fetch_fault           != 0)
            {
                show_fetch_fault ();
            }
            else
            {
                decode   (REG(IR), REG(IV), FREG(IV), decodeflags | FLAG_DISPLAY);
            }
            if ((FLAG_IMMEDIATE       == (decodeflags & FLAG_IMMEDIATE)) &&
                (fetch_fault          == 0))
            {
                put_word (REG(IV), FLAG_DISPLAY);
                fprintf  (stdout, "\n");
            }
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Single-step mode
        //
        if (runflag                   == FALSE)
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // if enabled, display the profile count
            //
                /*
            if (profileflag           == TRUE)
            {
                if (colorflag         == TRUE)
                {
                    fprintf (stdout, "\e[1;34m");
                }

                if (IMEMGET(REG(IP)-1) == RET)
                {
                    fprintf (stdout, "[profiling] subroutine instruction count: %u\n", csub -> COUNT);
                }

                if (colorflag         == TRUE)
                {
                    fprintf (stdout, "\e[m");
                }
            }
                */

            ////////////////////////////////////////////////////////////////////////////
            //
            // Display the prompt (a source-level step that a breakpoint or watchpoint
            // interrupted is over)
            //
            srcdebug_cancel ();
            do
            {
                if (batchflag         == FALSE)
                {
                    source_overlay (REG(IP));

                    if (sys_reg_show      == TRUE)
                    {
                        show_sysregs ();
                        switch ((REG(IP) & 0x30000000) >> 28)
                        {
                            case V32_PAGE_RAM:
                                fprintf (stdout, " [RAM]");
                                break;
                            case V32_PAGE_BIOS:
                                fprintf (stdout, "[BIOS]");
                                break;
                            case V32_PAGE_CART:
                                fprintf (stdout, "[CART]");
                                break;
                            case V32_PAGE_MEMC:
                                fprintf (stdout, "[MEMC]");
                                break;
                        }

                        fprintf (stdout, "[%.8X]: ", REG(IP));
                    }
                    else
                    {
                        put_word (REG(IR), FLAG_DISPLAY);
                    }

                    ////////////////////////////////////////////////////////////////////////
                    //
                    // If enabled, check for error generating instruction
                    //
                    if ((errorcheck       == TRUE) &&
                        (fetch_fault      == 0))
                    {
                        errorflag          = decode (REG(IR), REG(IV), FREG(IV),
                                                     decodeflags    | FLAG_ERROR);

                        if (errorflag     == FALSE)
                        {
                            decodeflags    = decodeflags            | FLAG_ERROR;
                        }
                    }
                    if (fetch_fault       != 0)
                    {
                        show_fetch_fault ();
                    }
                    else
                    {
                        decode (REG(IR), REG(IV), FREG(IV), decodeflags | FLAG_DISPLAY);
                    }

                    if ((FLAG_IMMEDIATE   == (decodeflags & FLAG_IMMEDIATE)) &&
                        (fetch_fault      == 0))
                    {
                        if (sys_reg_show  == TRUE)
                        {
                            switch ((REG(IP) & V32_PAGE_MASK) >> 28)
                            {
                                case V32_PAGE_RAM:
                                    fprintf (stdout, " [RAM]");
                                    break;
                                case V32_PAGE_BIOS:
                                    fprintf (stdout, "[BIOS]");
                                    break;
                                case V32_PAGE_CART:
                                    fprintf (stdout, "[CART]");
                                    break;
                                case V32_PAGE_MEMC:
                                    fprintf (stdout, "[MEMC]");
                                    break;
                            }
                            fprintf  (stdout, "[%.8X]: 0x%.8X", (REG(IP) + 1), REG(IV));
                        }
                        else
                        {
                            put_word (REG(IV), FLAG_DISPLAY | FLAG_IMMEDIATE);
                        }
                        fprintf  (stdout, "\n");
                    }


                }
                processflag            = FALSE;

                if (batchflag         == FALSE)
                {
                    displayshow  (dpoint, 0);
                }

                ////////////////////////////////////////////////////////////////////////
                //
                // Display the prompt and obtain input
                //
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

        ////////////////////////////////////////////////////////////////////////////////
        //
        // process the current instruction
        //
        if (ignoreflag                == FALSE)
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // Clear the system error variable
            //
            sys_error                  = ERROR_NONE;
            sys_error_ip_set           = FALSE;

            ////////////////////////////////////////////////////////////////////////////
            //
            // The console counts the cycle first, then fetches and runs the instruction
            //
            cycle_begin ();

            if (fetch_fault           != 0)
            {
                ////////////////////////////////////////////////////////////////////////
                //
                // The fetch fails: InvalidMemoryRead, with the instruction register
                // updated only if its own word was read (fault 2)
                //
                sys_error              = ERROR_MEMORY_READ;
                if (fetch_fault       == 2)
                {
                    cpu_instruction    = REG(IR);
                }
            }
            else
            {
                ////////////////////////////////////////////////////////////////////////
                //
                // Execute the current instruction
                //
                cpu_instruction        = REG(IR);
                if (decodeflags & FLAG_IMMEDIATE)
                {
                    cpu_immediate      = REG(IV);
                }
                if (addrprof_active   == TRUE)
                {
                    addrprof_count (REG(IP));
                }
                if (v32trace_on == TRUE)
                {
                    v32trace_instr ((uint32_t) REG(IP));
                }
                insn_count             = insn_count + 1;
                decode_process (REG(IR), REG(IV), FREG(IV), decodeflags | FLAG_PROCESS);
                if (heap_on           == TRUE)
                {
                    heap_poll ();           // --heap: the exact peak, not only at frame ends
                }

                // Check for watchpoint triggers
                if ((wpoint          != NULL) && (wpoint_check () == TRUE))
                {
                    runflag            = FALSE;
                }
            }
        }
        else
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // 'ignore': the instruction does not run, so it cannot raise an error.
            // The error check (-e) at the prompt decodes it to mark it, which leaves
            // sys_error set; before 20261203-dev that sent an ignored instruction to
            // the error handler anyway.
            //
            sys_error                  = ERROR_NONE;
            sys_error_ip_set           = FALSE;
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // check for and react to system error
        //
        if (sys_error                 != ERROR_NONE)
        {
            ////////////////////////////////////////////////////////////////////////////
            //
            // Per Vircon32  specifications, when a system  error occurs,
            // the  system  error   value,  InstructionPointer (REG(IP)),
            // InstructionRegister (REG(IR)), and ImmediateValue REG(IV),
            // are stored in R0, R1, R2,  and R3 respectively, the SP and
            // BP registers wiped, and flow  redirected to the BIOS error
            // handler at 0x10000000.
            //
            // (The instruction that raised the error has been counted as a
            // cycle, as on the console; the frame then ends, see below.)
            //
            if (v32trace_on            == TRUE)
            {
                v32trace_cpu_error (sys_error, (uint32_t) REG(IP));   // before the registers are overwritten
            }
            if (exitflag               == TRUE)
            {
                fprintf (stderr, "[v32sim] system error %d at IP=0x%.8X\n", (int) sys_error, REG(IP));
                exitstatus             = 3;
                haltflag               = TRUE;
                continue;
            }
            // R1 is the IP as the CPU has it when the error is raised: just past the
            // instruction (and its immediate) or, for a failed fetch, past the word
            // that could not be read; a RET that underflows has already loaded IP.
            // R2 and R3 are the console's instruction and immediate registers, so R3
            // is whatever immediate was fetched last (an instruction without one
            // does not clear it).
            //
            REG(R0)                    = sys_error;
            if (sys_error_ip_set      == TRUE)
            {
                REG(R1)                = sys_error_ip;
            }
            else if (fetch_fault      != 0)
            {
                REG(R1)                = REG(IP) + fetch_fault;
            }
            else
            {
                REG(R1)                = REG(IP) + (((REG(IR) & IMMVAL_MASK) != 0) ? 2 : 1);
            }
            REG(R2)                    = cpu_instruction;
            REG(R3)                    = cpu_immediate;

            REG(SP)                    = 0x003FFFFF;   // the last word of RAM, as at reset
            REG(BP)                    = 0x003FFFFF;

            REG(IP)                    = BIOS_ERROR_OFFSET;
            rom_offset                 = BIOS_ERROR_OFFSET;

            sys_error                  = ERROR_NONE;
            sys_error_ip_set           = FALSE;
            branchflag                 = FALSE;        // an aborted RET/CALL leaves nothing pending
            retflag                    = FALSE;
            runflag                    = FALSE;

            ////////////////////////////////////////////////////////////////////////////
            //
            // An error ends the frame (the console unwinds out of its cycle loop): the
            // handler's first instruction runs at the start of the next frame
            //
            update_frame ();

            continue; // kick to next iteration
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // update the Cycle Counter
        //
        if (ignoreflag                == FALSE)
        {
            update_cycle ();
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // update profcount if CPU instruction profiling is enabled
        //
        if (profileflag                == TRUE)
        {
            profcount                   = profcount + 1;
            if (csub                   != NULL)
            {
                csub -> COUNT           = csub -> COUNT + 1;
            }
        }

        ////////////////////////////////////////////////////////////////////////////////
        //
        // Increment rom_offset but only if we have not branched
        //
        if (branchflag                == TRUE)
        {
            if (turbo_mode            == TRUE)
            {
                turbo_spin_observe ();       // --turbo: a loop that repeats exactly is fast-forwarded
            }
            branchflag                 = FALSE;
            if (retflag               == TRUE)
            {
                retflag                = FALSE;

                // Only stop if the backtrace depth matches the saved depth
                if ((nextflag         == TRUE) &&
                    (tpoint           == next_tpoint))
                {
                    runflag            = FALSE;
                }

                ////////////////////////////////////////////////////////////////////////
                //
                // if profiling is enabled, remove entry from subroutine profile list
                //
                if ((profileflag      == TRUE) &&
                    (runflag          == FALSE))
                {
                    if (colorflag     == TRUE)
                    {
                        fprintf (stdout, "\e[1;34m");
                    }

                    ////////////////////////////////////////////////////////////////////
                    //
                    // display stats of recently returned subroutine
                    //
                    csub -> CYCLES     = csub -> CYCLES + csub -> COUNT;
                    csub -> FRAMES     = csub -> CYCLES / V32_CYCLES_PER_FRAME;
                    csub -> time       = (float) csub -> CYCLES / (float) (V32_FRAMES_PER_SECOND * V32_CYCLES_PER_FRAME);
                    csub -> CYCLES     = csub -> CYCLES % V32_CYCLES_PER_FRAME;
                    if (csub -> label != NULL)
                    {
                        fprintf (display, "[profiling subroutine %s] ", csub -> label);
                    }
                    else
                    {
                        fprintf (display, "[profiling subroutine 0x%.8X] ", csub -> RAW);
                    }
                    fprintf (display, "total cycles: %u, frames: %u, overall runtime: %.3fs\n",    csub -> CYCLES, csub -> FRAMES, csub -> time);

                    if (colorflag     == TRUE)
                    {
                        fprintf (stdout, "\e[m");
                    }
                }

                ////////////////////////////////////////////////////////////////////////
                //
                // csub: revert pointer to previous function (obtain offset from
                // the backtrace list)
                //
                // old_count stores the number of cycles used in the returned
                // subroutine: we add these to the parent subroutine cycles
                //
                if ((tpoint           != NULL) &&
                    (csub             != NULL))
                {
                    csub -> ACTIVE     = FALSE;
                    old_count          = csub -> COUNT;
                    csub               = find_value (ppoint, tpoint -> RAW);
                    csub -> COUNT      = csub -> COUNT + old_count;
                }
            }
        }
        else
        {
            rom_offset                 = rom_offset   + 1;
            if ((REG(IR) & 0x02000000)   >  0)
            {
                rom_offset             = rom_offset   + 1;
            }
            ignoreflag                 = FALSE;
        }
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
