#include "defines.h"
#include "cpumath.h"
#include "devhost.h"
#include "portable.h"

void  process_args (int32_t  argc, int8_t **argv)
{
    int32_t    opt                 = 0;
    int32_t    option_index        = 0;

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // getopt(3) long options and mapping to short options
    //
    struct option long_options[]   = {
       { "biosfile",       required_argument, 0, 'B' },
       { "break",          required_argument, 0, 'b' },
       { "colors",         no_argument,       0, 'c' },
       { "command-file",   required_argument, 0, 'C' },
       { "deref-addr",     no_argument,       0, 'd' },
       { "debug",          no_argument,       0, 'D' },
       { "bios-asm-debug", required_argument, 0, 16  },
       { "cart-asm-debug", required_argument, 0, 17  },
       { "bios-c-debug",   required_argument, 0, 18  },
       { "cart-c-debug",   required_argument, 0, 19  },
       { "debug-dir",      required_argument, 0, 20  },
       { "source",         no_argument,       0, 21  },
       { "entry-point",    required_argument, 0, 'E' },
       { "errorcheck",     no_argument,       0, 'e' },
       { "langmode",       required_argument, 0, 'L' },
       { "memcfile",       required_argument, 0, 'M' },
       { "no-debug",       no_argument,       0, 'n' },
       { "profile",        no_argument,       0, 'p' },
       { "run",            no_argument,       0, 'r' },
       { "bios-start",     no_argument,       0, 'S' },
       { "watch-for",      required_argument, 0, 'w' },
       { "verbose",        no_argument,       0, 'v' },
       { "version",        no_argument,       0, 'V' },
       { "v32kbd",         optional_argument, 0, 22  },
       { "kbd-input",      required_argument, 0, 23  },
       { "v32mouse",       optional_argument, 0, 60  },
       { "fast",           no_argument,       0, 24  },
       { "turbo",          optional_argument, 0, 218 },
       { "gpu-eager",      no_argument,       0, 219 },
       { "kbd-sync",       no_argument,       0, 220 },
       { "warn-halt",      no_argument,       0, 221 },
       { "dirty-ram",      optional_argument, 0, 226 },
       { "halt-status",    required_argument, 0, 222 },
       { "frame-us",       required_argument, 0, 25  },
       { "max-frames",     required_argument, 0, 26  },
       { "console-color",  required_argument, 0, 29  },
       { "cursor-color",   required_argument, 0, 30  },
       { "tty",            no_argument,       0, 28  },
       { "console",        no_argument,       0, 27  },
       { "dump",           required_argument, 0, 31  },
       { "fixed-clock",    optional_argument, 0, 32  },
       { "seed",           required_argument, 0, 33  },
       { "fixed-rng",      optional_argument, 0, 227 },
       { "host-math",      no_argument,       0, 228 },
       { "profile-out",    required_argument, 0, 34  },
       { "profile-format", required_argument, 0, 35  },
       { "profile-top",    required_argument, 0, 36  },
       { "fixed-cycles",   no_argument,       0, 37  },
       { "batch",          no_argument,       0, 'q' },
       { "quiet",          no_argument,       0, 'q' },
       { "profile-by",     required_argument, 0, 38  },
       { "symbol-file",    required_argument, 0, 39  },
       { "v32trace",       required_argument, 0, 40  },
       { "v32trace-meta",  required_argument, 0, 41  },
       { "v32trace-labels",required_argument, 0, 42  },
       { "v32trace-norestart", no_argument,   0, 43  },
       { "v32trace-continue", no_argument,    0, 225 },
       { "frame-stats",    required_argument, 0, 44  },
       { "frame-stats-skip", required_argument, 0, 45 },
       { "input",          required_argument, 0, 46  },
       { "input-port",     required_argument, 0, 47  },
       { "frame-stats-top",required_argument, 0, 206 },
       { "stats",          required_argument, 0, 44  },
       { "stats-skip",     required_argument, 0, 45  },
       { "stats-top",      required_argument, 0, 206 },
       { "stats-format",   required_argument, 0, 207 },
       { "input2",         required_argument, 0, 208 },
       { "profile-event",  required_argument, 0, 209 },
       { "time-breakdown", no_argument,       0, 213 },
       { "frame-log",      required_argument, 0, 214 },
       { "gpu-trace",      required_argument, 0, 210 },
       { "spu-trace",      required_argument, 0, 211 },
       { "audio",          required_argument, 0, 240 },
       { "trace-dump",     required_argument, 0, 212 },
       { "highlight",      required_argument, 0, 201 },
       { "screengrid",     optional_argument, 0, 202 },
       { "noextra",        no_argument,       0, 203 },
       { "v32dev-doorbell",optional_argument, 0, 215 },
       { "v32dev-host",    required_argument, 0, 216 },
       { "v32dev-host-force", no_argument,    0, 217 },
       { "screenshot-at",  required_argument, 0, 204 },
       { "screenshot-file",required_argument, 0, 205 },
       { "heap",           optional_argument, 0, 223 },
       { "expect-reach",   required_argument, 0, 224 },
       { "exit-status",    no_argument,       0, 'x' },
       { "help",           no_argument,       0, 'h' },
       { 0,                0,                 0,  0  }
    };

    ////////////////////////////////////////////////////////////////////////////////////
    //
    // Process command-line arguments, via getopt(3)
    //
    opt                            = getopt_long ((int) argc, (char **) argv,
                                                  "B:b:C:cdDeE:L:M:nqprSw:vVhx", long_options,
                                                  &option_index);
    while (opt                    != -1)
    {
        switch (opt)
        {
            case 'B':
                biosfile           = optarg;
                break;

            case 'b':   // kept as given: labels are not loaded yet; main() hands each one to cmd_break_spec()
                if (nbreak_specs  >= MAX_BREAK_SPECS)
                {
                    fprintf (stderr, "[ERROR] -b: at most %d breakpoints on the command line\n", MAX_BREAK_SPECS);
                    exit (1);
                }
                break_specs[nbreak_specs]  = optarg;
                nbreak_specs       = nbreak_specs + 1;
                break;

            case 'C':
                commandfile        = optarg;
                break;

            case 'c':
                colorflag          = TRUE;
                break;

            case 'D':
                debug              = stderr;
                break;

            case 'd':
                derefaddr          = TRUE;
                break;

            case 'e':
                errorcheck         = TRUE;
                break;

            case 'E':
                rom_offset         = strtol (optarg, NULL, 16);
                break;

            case 16: // bios-asm-debug
                biosasmdebug       = (int8_t *) ralloc (sizeof (int8_t),
                                                        strlen (optarg) + 1,
                                                        FLAG_NONE);
                strcpy (biosasmdebug, optarg);
                biosasmdebugflag   = TRUE;
                break;

            case 17: // cart-asm-debug
                cartasmdebug       = (int8_t *) ralloc (sizeof (int8_t),
                                                        strlen (optarg) + 1,
                                                        FLAG_NONE);
                strcpy (cartasmdebug, optarg);
                cartasmdebugflag   = TRUE;
                break;

            case 18: // bios-c-debug
                bioscdebug         = (int8_t *) ralloc (sizeof (int8_t),
                                                        strlen (optarg) + 1,
                                                        FLAG_NONE);
                strcpy (bioscdebug, optarg);
                bioscdebugflag     = TRUE;
                break;

            case 21: // source
                sourceflag         = TRUE;
                break;

            case 20: // debug-dir
                debugdir           = optarg;
                break;

            case 19: // cart-c-debug
                cartcdebug         = (int8_t *) ralloc (sizeof (int8_t),
                                                        strlen (optarg) + 1,
                                                        FLAG_NONE);
                strcpy (cartcdebug, optarg);
                cartcdebugflag     = TRUE;
                break;

            case 'L':
                if (0             == strcmp (optarg, "C"))
                {
                    modeflag       = FLAG_C;
                    sourceflag     = TRUE;
                }
                else if (0        == strcmp (optarg, "lua"))
                {
                    modeflag       = FLAG_LUA;
                }
                else if (0        == strcmp (optarg, "src"))
                {
                    modeflag       = FLAG_SRC;
                    sourceflag     = TRUE;
                }
                else
                {
                    fprintf (stderr, "[ERROR] -L: unknown mode '%s' (use C, lua or src)\n", optarg);
                    exit (1);
                }
                break;

            case 'M':
                memcfile           = optarg;
                break;

            case 'n':
                biosasmdebugflag   = MU;
                bioscdebugflag     = MU;
                cartasmdebugflag   = MU;
                cartcdebugflag     = MU;
                break;

            case 'p':
                profileflag        = TRUE;
                break;

            case 'r':
                runflag            = TRUE;
                break;

            case 'S':
                rom_offset         = BIOS_START_OFFSET;
                break;

            case 'w':
                runflag            = TRUE;
                watch_word         = strtol (optarg, NULL, 16);
                break;

            case 'v':
                verbose            = stderr;
                break;

            case 'V':
                fprintf (stdout, "v32sim %s\n", VERSION);
                exit (0);
                break;

            case 22: // v32kbd[=PORT]
                kbdport            = (optarg != NULL) ? atoi (optarg) : V32KBD_PORT;
                if ((kbdport < 0) || (kbdport >= V32_NUM_GAMEPADS))
                {
                    fprintf (stderr, "[ERROR] --v32kbd: gamepad port must be 0-3\n");
                    exit (1);
                }
                break;

            case 60: // v32mouse[=PORT]
                mouseport          = (optarg != NULL) ? atoi (optarg) : V32MOUSE_PORT;
                if ((mouseport < 0) || (mouseport >= V32_NUM_GAMEPADS))
                {
                    fprintf (stderr, "[ERROR] --v32mouse: gamepad port must be 0-3\n");
                    exit (1);
                }
                break;

            case 23: // kbd-input
                kbdinput           = optarg;
                break;

            case 24: // fast
                frame_us           = 0;
                break;

            case 219: // gpu-eager: paint every draw at once (the old behaviour, for comparison)
                gpu_eager          = TRUE;
                break;

            case 220: // kbd-sync: hold a v32kbd event until the program has read the previous one
                v32io_kbd_sync (1);
                break;

            case 226: // dirty-ram[=WORD|random]: junk in RAM when the BIOS hands over to the cartridge
                dirty_ram          = 1;
                if (optarg        != NULL)
                {
                    if (0         == strcasecmp (optarg, "random"))
                    {
                        dirty_ram  = 2;
                    }
                    else
                    {
                        char  *rest = NULL;
                        dirty_word = (uint32_t) strtoll (optarg, &rest, 0);
                        if ((*optarg == '\0') || (*rest != '\0'))
                        {
                            fprintf (stderr, "[ERROR] --dirty-ram: use a word (0xFFFFFFFF, -1, 5) or 'random'\n");
                            exit (1);
                        }
                    }
                }
                break;

            case 221: // warn-halt
                warn_halt          = TRUE;
                break;

            case 223: // heap[=PROG.asm]
                heap_on            = TRUE;
                heap_asm_arg       = optarg;
                break;

            case 224: // expect-reach=LABEL[,LABEL...]
                expect_reach_arg   = optarg;
                break;

            case 222: // halt-status=N
                halt_status        = atoi (optarg);
                if ((halt_status < 1) || (halt_status > 255))
                {
                    fprintf (stderr, "[ERROR] --halt-status: N must be 1-255 (0 is the status of a clean end)\n");
                    exit (1);
                }
                break;

            case 218: // turbo: --fast, and the shortcuts of turbo.c / gpu.c
                frame_us           = 0;
                turbo_mode         = TRUE;
                gpu_turbo          = TRUE;
                if ((optarg != NULL) && (strcmp (optarg, "report") == 0))
                {
                    turbo_report   = TRUE;
                }
                else if (optarg != NULL)
                {
                    fprintf (stderr, "[ERROR] --turbo takes no value except 'report' (got '%s')\n", optarg);
                    exit (1);
                }
                break;

            case 25: // frame-us
                frame_us           = (uint32_t) strtoul (optarg, NULL, 10);
                break;

            case 26: // max-frames
                max_frames         = (uint32_t) strtoul (optarg, NULL, 10);
                break;

            case 32: // fixed-clock[=YEAR,DAY,SECONDS]
                fixed_clock        = TRUE;
                fixed_year         = 2026;
                fixed_day          = 0;              // days count from 0 (January 1st), as on the console
                fixed_secs         = 0;
                if (optarg        != NULL)
                {
                    if (sscanf (optarg, "%u,%u,%u", &fixed_year, &fixed_day, &fixed_secs) != 3)
                    {
                        fprintf (stderr, "[ERROR] --fixed-clock: use YEAR,DAY,SECONDS (e.g. 2026,0,0)\n");
                        exit (1);
                    }
                    // the console's own limits (V32Console::SetCurrentDate / SetCurrentTime)
                    if (fixed_year    >  32767) fixed_year = 32767;
                    if (fixed_day     >  365)   fixed_day  = 365;
                    if (fixed_secs    >  86399) fixed_secs = 86399;
                }
                break;

            case 44: // frame-stats
                frame_stats_out    = optarg;
                break;

            case 45: // frame-stats-skip
                frame_stats_skip   = (uint32_t) strtoul (optarg, NULL, 10);
                break;

            case 46: // input
                pad_input          = optarg;
                break;

            case 213: time_breakdown = TRUE;  break;
            case 215: // v32dev-doorbell[=MS]
                memc_doorbell = TRUE;
                if (optarg != NULL)  memc_doorbell_ms = (uint32_t) strtoul (optarg, NULL, 0);
                break;

            case 216: // v32dev-host=N=SPEC
                if (devhost_add (optarg) != 0)  exit (1);
                break;
            case 217: devhost_force = TRUE;  break;

            case 214: frame_log_out = optarg;  break;
            case 210: gpu_trace_out = optarg;  break;
            case 211: spu_trace_out = optarg;  break;
            case 240: audio_out = optarg;  break;
            case 212: exit (gputrace_dump (optarg));

            case 209: // profile-event
                {
                    int  k  = 0;

                    for (k = 0; k < PROFEV_N; k = k + 1)
                    {
                        if (0 == strcmp (optarg, profile_event_name[k]))  break;
                    }
                    if (k == PROFEV_N)
                    {
                        fprintf (stderr, "[ERROR] --profile-event: instr, gpu-draw, gpu-portwrite, spu-write or cycles\n");
                        exit (1);
                    }
                    profile_event  = (uint8_t) k;
                }
                break;

            case 208: // input2
                pad_input2         = optarg;
                break;

            case 207: // stats-format
                if      (0 == strcasecmp (optarg, "json"))  frame_stats_json = TRUE;
                else if (0 == strcasecmp (optarg, "csv"))   frame_stats_json = FALSE;
                else
                {
                    fprintf (stderr, "[ERROR] --stats-format: csv or json (got '%s')\n", optarg);
                    exit (1);
                }
                break;

            case 206: // frame-stats-top
                frame_stats_top    = (uint32_t) strtoul (optarg, NULL, 10);
                break;

            case 201: // highlight
                if (cli_highlight (optarg) != 0)  exit (1);
                break;

            case 202: // screengrid[=SPEC]
                if (cli_screengrid (optarg) != 0)  exit (1);
                break;

            case 203: // noextra
                gpu_noextra (1);
                break;

            case 204: // screenshot-at
                if (shots_set_frames (optarg) != 0)
                {
                    fprintf (stderr, "[ERROR] --screenshot-at: '%s' is not N, FIRST-LAST or FIRST-LAST/STEP, separated by commas\n", optarg);
                    exit (1);
                }
                break;

            case 205: // screenshot-file
                shots_set_file (optarg);
                break;

            case 47: // input-port
                pad_input_port     = (uint8_t) strtoul (optarg, NULL, 10);
                break;

            case 34: // profile-out
                profile_out        = optarg;
                break;

            case 35: // profile-format
                if (0             == strcmp (optarg, "bin"))
                {
                    profile_bin    = TRUE;
                }
                else if (0        != strcmp (optarg, "text"))
                {
                    fprintf (stderr, "[ERROR] --profile-format: use text or bin\n");
                    exit (1);
                }
                else
                {
                    profile_bin    = FALSE;
                }
                break;

            case 36: // profile-top
                profile_top        = (uint32_t) strtoul (optarg, NULL, 10);
                break;

            case 37: // fixed-cycles
                fixed_cycles       = TRUE;
                break;

            case 'q': // batch
                batchflag          = TRUE;
                break;

            case 38: // profile-by
                if (0             == strcmp (optarg, "function"))
                {
                    profile_by_function = TRUE;
                }
                else if (0        != strcmp (optarg, "address"))
                {
                    fprintf (stderr, "[ERROR] --profile-by: use address or function\n");
                    exit (1);
                }
                else
                {
                    profile_by_function = FALSE;
                }
                break;

            case 40: // v32trace
                v32trace_out       = optarg;
                break;

            case 41: // v32trace-meta
                v32trace_meta_file = optarg;
                break;

            case 42: // v32trace-labels
                v32trace_label_file = optarg;
                break;

            case 43: // v32trace-norestart
                v32trace_norestart = TRUE;
                break;

            case 225: // v32trace-continue
                v32trace_continue = TRUE;
                break;

            case 39: // symbol-file
                symbolfile         = optarg;
                break;

            case 33: // seed
                rng_seed_set       = TRUE;
                rng_seed           = (uint32_t) strtoul (optarg, NULL, 0);
                break;

            case 227: // fixed-rng
                rng_fixed          = TRUE;
                rng_seed_set       = TRUE;
                rng_seed           = (optarg != NULL) ? (uint32_t) strtoul (optarg, NULL, 0) : 1;
                if ((rng_seed & 0x7FFFFFFF) == 0)
                {
                    rng_seed       = 1;                       // the generator never holds 0
                }
                break;

            case 228: // host-math
                v32_host_math      = 1;
                break;

            case 29: // console-color
                if (gpu_console_set_color (optarg) != 0)
                {
                    fprintf (stderr, "[ERROR] --console-color: use none, 16, 256, true or auto\n");
                    exit (1);
                }
                break;

            case 30: // cursor-color
                if (gpu_console_set_cursor (optarg) != 0)
                {
                    fprintf (stderr, "[ERROR] --cursor-color: a color name, #RRGGBB, or off\n");
                    exit (1);
                }
                break;

            case 28: // tty
                v32io_tty (TRUE);
                runflag            = TRUE;
                break;

            case 27: // console
                consoleflag        = TRUE;
                break;

            case 31: // dump (repeatable: each one prints after the run, in the order given)
                if (ndump         >= DUMP_MAX)
                {
                    fprintf (stderr, "[ERROR] at most %d --dump options\n", DUMP_MAX);
                    exit (1);
                }
                dumpspec[ndump]    = optarg;
                ndump              = ndump + 1;
                break;

            case 'x':
                exitflag           = TRUE;
                break;

            case 'h':
                usage ((int8_t *) argv[0]);
                break;

            case '?':   // getopt_long() has already named the offending option
                fprintf (stderr, "Try '%s --help' for more information.\n", argv[0]);
                exit (1);
                break;
        }
        opt                        = getopt_long ((int) argc, (char **) argv,
                                                  "B:b:C:cdDeE:L:M:nqprSw:vVhx", long_options,
                                                  &option_index);
    }

    // An output option given without its file name takes the next argument, often the cartridge
    // (`--frame-stats bin/game.v32`), and would write over it. Refuse before anything runs.
    {
        const char *const  outname[] = { "frame-stats", "frame-log", "gpu-trace", "spu-trace", "profile-out", "audio" };
        const char        *outfile[6];
        int                k;

        outfile[0]                 = (const char *) frame_stats_out;
        outfile[1]                 = (const char *) frame_log_out;
        outfile[2]                 = (const char *) gpu_trace_out;
        outfile[3]                 = (const char *) spu_trace_out;
        outfile[4]                 = (const char *) profile_out;
        outfile[5]                 = (const char *) audio_out;
        for (k = 0; k < 6; k++)
        {
            if (v32_is_vircon_file (outfile[k]))
            {
                fprintf (stderr, "[ERROR] --%s '%s': that is a Vircon32 file (cartridge, BIOS, memory card, ROM, texture or sound), "
                         "not an output file. Did you leave out the output file name? (--%s=FILE)\n",
                         outname[k], outfile[k], outname[k]);
                exit (1);
            }
        }
    }

    if (optind                    <  argc)
    {
        cartfile                   = *(argv+optind);
        if (strcmp ((char *) cartfile, "-") == 0)
        {
            cartfile               = NULL;     // '-': no cartridge, the BIOS runs alone
        }
    }
}
