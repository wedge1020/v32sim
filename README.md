# v32sim

[Spanish version / en español](README.es.md) | [French version / en français](README.fr.md)

**Command-line reference:** [docs/USAGE.md](docs/USAGE.md) (every option, environment variable and exit status), or `man v32sim`.

**v32sim**  is  a text-based  debugger  and  simulator for  the  Vircon32
Fantasy  Console.  Its  purpose  is   to  make  the  machine  observable:
single-step  the  CPU  instruction  by instruction,  inspect  and  modify
registers, memory, and IOPorts,  set breakpoints and watchpoints, profile
execution,  and  drive  the  machine from  command  files  for  automated
testing.

It is not a player: there is  no window and  no live audio (--audio=FILE writes the sound to a WAV file). It models
the CPU, the memory system, the IOPorts, a software GPU (so `screenshot`
can write the screen to a PNG), and an SPU (channel and sound state, and
the mixed samples)  closely enough to study,  debug, and hack Vircon32
software — and to automate cart testing.

## Current State

- All 64 CPU instructions are implemented and are checked by running the same
  cartridges on v32sim and on the stock console logic (`tests/run_gaps.sh`,
  `run_fuzz.sh`, `run_romcheck.sh`, `run_clock.sh`, `run_memcard.sh`; see [docs/V32SIMGAPS.md](docs/V32SIMGAPS.md)): the timer and RNG, the
  stack, the memory bus, error timing, one word per cycle for `MOVS`/`SETS`/`CMPS`,
  GPU port clamping and ROM validation match the console. Only host-undefined
  behavior (`INT_MIN / -1`, and shift counts >= 32 on hosts other than x86-64) and pixel-level rendering differ
- Registers (R0-R15 with their aliases, plus system registers IP/IR/IV) and
  the four memory pages (RAM, BIOS, CART, MEMCARD) behave as the hardware does
- System errors (invalid memory/port access, division by zero, etc.) record
  the machine state into R0-R3, reset SP/BP to the last word of RAM, and
  redirect execution to the BIOS error handler at `0x10000000`
- IOPort groups: TIM (with leap years), RNG, INP (gamepads), CAR, MEM, GPU, SPU
- **GPU**: a software renderer with a 640x360 framebuffer: clear, draw, zoom,
  rotate, roto-zoom, blending (alpha/add/subtract), multiply color, and the
  per-frame pixel budget (`GPU_RemainingPixels`); `screenshot` writes it to a PNG
- **SPU**: 16 channels with sound selection, volume, speed, loop and position
  state advance every frame, and VSND data from the BIOS and cartridge is
  loaded and mixed; `--audio=FILE` writes the result as a WAV file
- **Memory card**: the `V32-MEMC` header and size are validated; changes reach
  the file at the end of every frame (so a killed simulator loses at most one
  frame), as the DesktopEmulator does. A card formatted for **v32dev** keeps a
  live mailbox, so programs using the v32dev library (storage, serial, ...)
  talk to a real `v32dev.py serve` host process (see *Memory Card and v32dev*)
- **v32io keyboard**: a `v32kbd` on any gamepad port, fed from the prompt
  (`kbd type`, `kbd key`) or from the host (a terminal, pipe, FIFO or file),
  see *The v32io Keyboard*
- **v32io mouse**: a `v32mouse` on another gamepad port, driven from the prompt
  (`mouse move`, `mouse click`), see *The v32io Mouse*
- **Watchpoints** on registers, IOPorts, and memory words, compared with a
  number or with another register/IOPort/memory word; edge-triggered
- **Save / restore** of the whole machine state
- **Live assembler**: `asm` assembles one instruction and patches it into
  memory, or runs it once
- **Source-level debugging** (V32DBG): `step`/`next` (in the source modes), `finish` and `until` step by source
  line, `break`/`tbreak FILE:LINE`, `list`, and `bt` with function names and lines, for
  Lua, C and assembly; see [Source-Level Debugging](#source-level-debugging)
- **Source overlay**: the assembly, C or Lua source line for the current IP is
  printed at the prompt
- Command front end built on **flex/bison** (`lexer.l`, `parser.y`), and a second
  flex/bison pair for the assembler (`asm_lexer.l`, `asm_parser.y`): commands may
  be abbreviated, `#` starts a comment, and syntax errors report the offending
  token and column
- `ignore` skips the current instruction; a **SIGSEGV/SIGBUS/SIGFPE/SIGABRT**
  handler prints the simulator state before dying
- Experimental **Lua mode** (`--langmode=lua`): memory words are inspected for
  Lua value tags (strings, tables, functions, nil/true/false) when displaying
  with `/B` or `/s` (every other format shows the word as it is)
- **Scripting** (`--batch`): symbols (labels and C globals) wherever a number is
  accepted, `run N`, `until "TEXT"`, `expect`, `quit N`, exit statuses, `console FILE`
  and `console --attrs`, signed `watch/d`, and profiles by function; see
  [Scripting](#scripting)
- **Debug files** (labels and line numbers) are loaded automatically (see
  [Debug Files](#debug-files)); `-n` turns that off

- **Central tool repository**: the scripts, stock-emulator ("oracle") tools and test harnesses that other Vircon32 projects
  use to test, debug, profile and simulate their programs live here too: see [docs/TOOLS.md](docs/TOOLS.md),
  [docs/TESTING.md](docs/TESTING.md), [docs/PROFILING.md](docs/PROFILING.md), and for an agent working in another project
  [docs/AGENTS-SNIPPET.md](docs/AGENTS-SNIPPET.md); `AGENTS.md` is for working on v32sim itself
- **Locals** (`locals`, `info locals`; V32DBG section 4): the variables of the selected frame with their types and values, from
  the `NAME.vbin.vars` that `v32as -g` writes for `v32cc -g` and `v32lua -g` output
- **Scripted gamepad by cartridge frame** (`--input`, the `V32_INPUT` syntax of the V32TRACE recorders)
- **Frame statistics** (`--frame-stats=FILE`): per-frame CPU and GPU load as CSV, with a mean / p95 / max summary

## Table of Contents

- [Project Layout](#project-layout)
- [Requirements](#requirements)
- [Building](#building)
- [Installing](#installing)
- [Usage](#usage)
- [Memory Map](#memory-map)
- [The Debugger](#the-debugger)
- [Commands](#commands)
- [Source-Level Debugging](#source-level-debugging)
- [Memory Card and v32dev](#memory-card-and-v32dev)
- [The v32io Mouse](#the-v32io-mouse)
- [The v32io Keyboard](#the-v32io-keyboard)
- [The Text Console](#the-text-console)
- [Running Unattended](#running-unattended)
- [Speed and Turbo Mode](#speed-and-turbo-mode)
- [Scripting](#scripting)
- [Tests](#tests)
- [IOPORTS](#ioports)
- [Known Limitations and Planned Features](#known-limitations-and-planned-features)

## Project Layout

```
.
├── Makefile              build definitions
├── README.md             this file (README.es.md, README.fr.md: Spanish and French translations)
├── LICENSE
├── TODO.md
├── core/                 the console itself (v32core): the simulator, v32emu and V32toC share it
├── devices/              v32kbd, v32mouse and the v32dev host, shared with v32emu
│   ├── gpu.c spu.c ioports.c memory.c memc.c gamepad.c load.c update_sys.c   the hardware, ROM loading, the end of a frame
│   ├── hooks.h hooks_none.c   what the hardware calls that is not hardware, and empty versions for programs without it
│   ├── cpumath.c math/   float instructions with the same result on every host
│   └── v32core.h v32core.c cpu.c   the interface for other programs, with their CPU (`make core`: obj/lib/libv32core.a)
├── src/                  the simulator: debugger, tools, command line, its CPU (decode.c)
│   ├── lexer.l           flex scanner for prompt / command-file lines
│   ├── parser.y          bison grammar; fills in a parsed command (cmd_t)
│   ├── command.c         command table, abbreviations, and all executors
│   ├── asm_lexer.l       flex scanner of the live assembler (prefix `asm`)
│   ├── asm_parser.y      bison grammar of the live assembler (prefix `asm`)
│   ├── assembly.c        mnemonic table, symbols, instruction encoding
│   ├── savestate.c       save / restore of the machine state
│   ├── source.c          assembly / C / Lua source-line overlay
│   ├── srcdebug.c        source-level debugging: line table, line steps/finish/until,
│                         frames and bt, break FILE:LINE, list
│   ├── watchpoint.c      register / IOPort / memory watchpoints
│   ├── args.c help.c     command-line options, the usage text and the in-session `help`
│   └── input.c           prompt loop, readline, command-file input, debug files
├── inc/                  all headers (command.h, version.h, ...)
├── obj/                  objects, dependency files, and the generated
│                         lexer.c / parser.c / parser.h and the asm_* equivalents
├── bin/                  the compiled v32sim binary (generated)
├── bios/                 StubBios.v32 (the bundled BIOS, source in bios/src/) and debuggerBIOS.v32; see bios/README.md
├── gen/                  flex/bison output, checked in (`make gen`), for builds without flex/bison
├── tools/                scripts and oracle tools for testing other projects (docs/TOOLS.md); v32sim-statediff.py compares two `save` files
│   └── oracle/           C++ tools on the stock ConsoleLogic: v32orun (refrun v32run vrun v32prof v32peek v32shot wrap it) sysprof
├── tests/                the test suites (see Tests below), cartridge sources, differential cases (tests/gaps)
├── docs/                 USAGE.md (command-line reference, with the Spanish and French USAGE.es.md / USAGE.fr.md),
│                         TOOLS, TESTING, PROFILING, PERFORMANCE, the specs and status documents;
│                         agents/ (one card per tool), proposals/ (open requests to the other projects)
├── man/                  man pages: v32sim.1 (v32sim.es.1, v32sim.fr.1)
├── AGENTS.md CLAUDE.md   notes for agents (CLAUDE.md imports AGENTS.md)
└── cart/                 cartridge data files
```

## Requirements

- A C compiler (GCC or Clang)
- **GNU readline** — prompt line editing, cursor keys, and command history
  (on macOS the history facility is part of readline; on Linux `libhistory`
  is a separate library — the Makefile handles both)
- **flex** and **bison** (any reasonably recent version; the grammar avoids
  version-specific directives, so macOS's stock bison 2.3 / flex 2.5.35 work)
- libm (standard on Linux and macOS)

POSIX regex is no longer used, and PNG output has no library dependency (the
screenshot writer is built in).

## Building

```
make            # default build          -> bin/v32sim
make LTO=       # without link-time optimization (default: -O2 -flto when the compiler has it; OPT=-O3 etc.)
make debug      # -DDEBUG -g -O0 build   -> bin/v32sim
make asan       # AddressSanitizer + UBSan build, for hunting memory errors
make gen        # refresh gen/ (the flex/bison output) after editing a .l or .y file
make version    # stamp inc/version.h's version into TODO.md and the man pages' .TH lines (VERSION=X, or V=X, writes X into inc/version.h first)
make test       # tests/run_kbd_sync_tests.sh, run_cli_tests.sh, run_stubbios_tests.sh, run_v32dev_server_tests.sh: need no toolchain
make check TC=DIR [V32IO=DIR] [SRCMARK=FILE]   # every suite from one toolchain directory (tools/v32sim-check.sh)
make test-harness                              # tests/run_harness_tests.sh (V32TC, V32BIOS, ORACLE in the environment)
make oracle COMPUTERSOFTWARE=DIR               # build the stock-console-logic tools (tools/oracle/build.sh)
make archive    # ../v32sim-project-YYYYMMDD.zip (the date of VERSION) of the cleaned tree, with .github and .gitignore
make dist       # v32sim-<version>-<os>-<arch>.zip for <Program Files>/Vircon32/v32tools: v32sim, docs/v32sim/, tools/v32sim/ (run make first)
make clean      # remove obj/ contents (including generated parser) and bin/v32sim
```

**Release zips on your own computer.** `make release-build` makes this system's release zip, tests it and puts it in
`build/dist/`, as the release workflow does; `make release-upload` adds it to the release on GitHub, with its checksum
(it asks first, and needs `gh`). This is for when GitHub has no Mac free: the workflow's macOS zips are optional. On a
Mac, `MAC_ARCH=x86_64` or `arm64` makes the other kind; but Homebrew's libraries are of one kind, so make each zip on
its kind of Mac. `make archive` copies these zips to `../` too.

Without flex and bison the checked-in `gen/` output is used (as `tools/build-nogen.sh` does).
Do not add `-ffast-math` or `-march=native`: the GPU and the float instructions must give the same last bit on every host.

Object files  and dependency files  land in  `obj/`; the binary  lands in
`bin/v32sim`. Header  dependencies are  tracked, so  editing a  header in
`inc/` rebuilds every  source that includes it. Object  files are **not**
rebuilt when flags change — run `make clean` when switching between the
default, `debug`, and `asan` builds.

## Installing

```
make install      # the binary to ~/bin/bin.<arch>/ (or ~/bin/, created when missing); the tools/ tree to ~/.local/lib/v32sim/tools;
                  # the man page (gzipped) to ~/.local/share/man/man1
make sysinstall   # the binary to /usr/local/bin/; the tools/ tree to /usr/local/Vircon32/v32tools/v32sim/tools;
                  # the man page (gzipped) to /usr/local/share/man/man1
                  # (both also install the bundled BIOS: ~/.local/lib/v32sim/bios/, /usr/local/Vircon32/v32tools/v32sim/bios/)
make uninstall    # and make sysuninstall
```

`sysinstall` takes `PREFIX` (default `/usr/local`), `VROOT` (default `$(PREFIX)/Vircon32/v32tools`), `MANDIR` (default
`$(PREFIX)/share/man/man1`) and `DESTDIR`; `install` takes `USRLIB` (default `~/.local/lib/v32sim`) and `USRMAN` (default
`~/.local/share/man/man1`). `DEST_LANG=en|es|fr` installs that language's page (`man/v32sim.es.1` ...) as `v32sim.1`, so `man v32sim` shows
it; unset or `all` installs the English one. The tools in `tools/` look for `v32sim` beside themselves (`../bin/v32sim`, in a checkout),
then on `$PATH`; other projects reach them through `$V32SIM_HOME/tools`. Both targets remove what an older version installed in
`share/v32sim`.

The release zips (`make dist`) unpack into `<Program Files>/Vircon32/v32tools` (or `/usr/local/Vircon32/v32tools`): `v32sim` at the top, the README, the user manual and the man pages in English, Spanish and French under `docs/v32sim/`, the helper scripts under `tools/v32sim/` (they find the binary through `$V32SIM` or `$PATH`). Windows (x86_64) is an optional, experimental build: it is made in MSYS2's POSIX environment and its zip carries the MSYS runtime DLLs beside `v32sim.exe`; it is published only when that build succeeded. The rest of `docs/` (design, status and proposal documents) is English only.

## Usage

```
Usage: v32sim [OPTION]... [CARTFILE.v32]
Debugger/Simulator for Vircon32 Fantasy Console (version VERSION)

Mandatory arguments to long options are mandatory for short options too.

 -B, --biosfile=FILE       load this BIOS V32 file as BIOS
 -b, --break=OFFSET|LABEL|FILE:LINE
                           set a breakpoint (repeatable); a name that is a known label is that label even when
                           it is also hex (add, face), otherwise a hex OFFSET; FILE:LINE as 'break' does
 -C, --command-file=FILE   load this file with sim commands
 -c, --colors              enable colorized output
 -d, --deref-addr          output address of dereference
 -D, --debug               enable simulator debug output (development)
 -e, --errorcheck          stop before an instruction that would raise a CPU error
     --bios-asm-debug=FILE load BIOS asm labels from FILE
     --bios-c-debug=FILE   load BIOS C labels from FILE
     --cart-asm-debug=FILE load CART asm labels from FILE
     --cart-c-debug=FILE   load CART C labels from FILE
     --debug-dir=DIR       also look for debug files in DIR (first)
     --source              show the source line for each stop (asm; C with -L C)
 -E, --entry-point=OFFSET  set simulator entry point
 -L, --langmode=MODE       label/source mode: C, lua (Lua values in memory dumps) or src (any
                           language); the source line is shown at each stop with --source
 -M, --memcfile=FILE       load this file as a MEMCARD
 -n, --no-debug            do not process any debug files
 -p, --profile             enable instruction profiling
 -r, --run                 do not enable single-step mode
 -S, --bios-start          start at the BIOS code start (the default)
 -w, --watch-for=OPCODE    run until OPCODE is encountered
 -v, --verbose             enable more verbose output
 -V, --version             display version information and exit
     --v32kbd[=PORT]       emulate a v32kbd keyboard on gamepad PORT (default 2)
     --kbd-input=SOURCE    host key source: stdin, fd:N, FIFO/pipe/file (implies --v32kbd)
     --kbd-sync            v32kbd: deliver the next key event only after the program has read the gamepad
                           since the last one (the default replaces it, as the real keyboard does)
     --dirty-ram[=WORD]    fill RAM with WORD (default 0xFFFFFFFF; 'random': junk) when the BIOS hands over to the
                           cartridge: finds programs that count on RAM being zero
     --warn-halt           say on stderr when the program executes HLT (the emulator then stops)
     --halt-status=N       exit status N (1-255) when the run ends at HLT (and nothing else went wrong)
     --v32mouse[=PORT]     emulate a v32mouse on gamepad PORT (default 3); drive it with the
                           'mouse' command
     --fast                do not throttle to real time (frames run as fast as possible)
     --turbo[=report]      --fast, plus: spin loops that cannot change anything are fast-forwarded and a full GPU
                           pixel queue is dropped instead of painted (screenshots may then be incomplete; README "Turbo mode");
                           =report prints what was skipped to stderr at exit
     --gpu-eager           paint every GPU command at once instead of when a screenshot or save needs the pixels
                           (same pictures; for comparing, and for timing the painting itself)
     --frame-us=N          wall-clock microseconds per frame (default 16666; 0 = --fast)
     --max-frames=N        stop after N frames
     --fixed-clock[=Y,D,S] TIM_CurrentDate/Time start at year Y, day D (0 = Jan 1st), S seconds
                           (default 2026,0,0) instead of the host clock (reproducible runs)
     --seed=N              seed the RNG_CurrentValue generator with N at startup
     --fixed-rng[=N]       as --seed=N (default 1), and seeds the program writes to RNG_CurrentValue become N too: the
                           same random numbers however it seeds the generator
     --host-math           float instructions and rotated drawing as this computer's C library and CPU do them, not the
                           same on every host (for comparing with a ConsoleLogic built here)
     --tty                 full-screen interactive mode: the text console on this terminal, keys
                           to a v32kbd (port 2 unless --v32kbd=N); Ctrl-] = debugger,
                           Ctrl-\ = real time <-> as fast as possible (--fast)
     --console-color=MODE  text console colors: none, 16, 256, true, auto (--tty: auto)
     --cursor-color=COLOR  recolor the cursor block (BIOS character 20) on the text console
     --console             print the BIOS-font text screen when the run ends
     --dump=N[@ADDR]       (or ADDR:N) after the run print N RAM words (signed, one per line) from ADDR
                           (hex, or a label; NAME also tries global_NAME), default RAM start
     --profile-out=FILE    when the run ends write how many times each instruction address was
                           executed (needs no prompt and no -p); debug labels add a third column
     --profile-format=FMT  text (default) or bin (V32PROF1 header, then LE32 address,count pairs)
     --profile-top=N       print the N hottest addresses to stderr when the run ends
     --profile-event=KIND  what the profile counts: instr (default), gpu-draw, gpu-portwrite, spu-write, cycles
     --time-breakdown      at exit, where v32sim's own wall-clock time goes per frame (cpu / gpu / spu / output)
     --frame-log=FILE      write that breakdown for every frame to FILE (also without --time-breakdown)
     --v32dev-doorbell[=MS] v32dev mailbox: header flag bit 1, per-channel reply counters at header words 10..13, and a store to
                           a cart part's c2h_head rings: flush, give the host MS ms (2) to answer, import its reply, go on
     --v32dev-host=N=SPEC  serve channel N of the card's v32dev mailbox natively: storage:FILE[,bytes][,ro][,sector=N][,create=S],
                           serial:stdio|echo[,hup=N]|tcp=PORT[,in=FILE][,out=FILE][,hangup]; --v32dev-host-force formats over other data.
                           Environment: V32DEV_SERVER=1 serves V32DEV_CH0..3 (a SPEC each; the option wins) with the mailbox in memory only
     --audio=FILE          write the sound the program makes to a WAV file (44100 Hz stereo)
     --gpu-trace=FILE      record the program's GPU port writes by frame (binary, docs/TRACE-FORMAT.md); --spu-trace=FILE: SPU
     --trace-dump=FILE     print a trace file as text and exit
     --profile-by=KIND     address (default) or function: with function, --profile-top and the text
                           --profile-out add up the addresses of each function (the closest label)
     --input=SCRIPT        hold gamepad buttons by cartridge frame: BUTTON[+BUTTON]@FIRST-LAST,... or @FILE (V32_INPUT
                           syntax, frame 0 = the cart's first; V32TRACE input=); --input-port=N (default 0)
     --input2=SCRIPT       the same for gamepad 2 (port 1; V32TRACE input2=, @FILE reads its V32_INPUT2= line)
     --screenshot-at=FRAMES  write the screen after these cartridge frames (N, A-B, A-B/STEP, comma
                           separated); frame 0 is the first one the cartridge runs, after the BIOS hands over
                           (--max-frames counts from power-on, but the run goes on until the last one)
     --screenshot-file=PAT   file name for those; %d = the frame (default v32sim-shot-%05d.png)
     --screengrid[=SPEC]     grid over screenshots: DX[xDY],color=C,alpha=N,labels|nolabels (default 40x40)
     --highlight=T:R[:COLOR] outline texture T region R (or bios:R) in screenshots; comma separated
     --noextra             no grid and no outlines in screenshots
     --frame-stats=FILE    write one CSV row per frame (cycles, CPU %, GPU pixels, GPU %) and print a summary
                           (mean, p95, max, frames at 100%) to stderr when the run ends
     --stats=FILE          the same as --frame-stats
     --stats-format=json   --frame-stats FILE as JSON Lines (stable dotted names, a summary line at the end)
     --frame-stats-top=N   list the N regions charged the most GPU pixels in that summary (default 8, 0 = none)
     --stats-top=N         the same as --frame-stats-top
     --frame-stats-skip=N  leave the first N frames (StandardBios's logo, ~250) out of that summary
     --stats-skip=N        the same as --frame-stats-skip
     --heap[=PROG.asm]     v32lua carts: at each frame end print HEAP F<frame> ptr=0x.. used=N peak=N [free=N blocks=N] (with --gc arena also
                           floor= pin= depth= stack=) and HEAP PEAK / HEAP END at exit; the %define symbols are read from the
                           cart's .asm (found beside it) or from PROG.asm
     --expect-reach LABELS exit 0 with EXPECT REACHED <label> frame=N ip=0x.. when the CPU reaches one of the labels
                           (comma separated, from the debug files); otherwise EXPECT MISSED <labels> and exit status 1
     --v32trace=PREFIX     V32TRACE (spec 2.3): read the translator's <cart>.v32trace.meta and labels, watch its trap
                           routines and events, write PREFIX.traps.txt, .blocks.txt and the .trace.txt report; after a trap the
                           cartridge restarts (--v32trace-norestart: stay in the trap; --v32trace-continue with a meta
                           `skiptrap LABEL`: go on past the trap at once instead); --v32trace-meta=FILE and
                           --v32trace-labels=FILE name the files when they are not beside the cartridge
     --fixed-cycles        reads of TIM_CycleCounter return 0 (programs seeding from it repeat)
     --symbol-file=FILE    also read data symbols from FILE (v32cc's NAME.asm.sym format); the ones
                           next to the V32 file are read automatically
 -q, --batch, --quiet     for scripts: commands from stdin or -C without prompt or echo; no banner,
                           instruction line, display list or register summary; stdout holds only what
                           print, console, ... print; acknowledgements and stop reasons go to stderr;
                           a failed expect or timed-out until ends the run with status 1
 -x, --exit-status         exit status tells how the program ended: 0 HLT (or the frame limit with every --screenshot-at shot taken), 2 frame limit,
                           3 system error (stops instead of entering the BIOS handler)
                           (always: 1 a check failed (expect, until, --expect-reach) or a bad option, 4 --batch could not parse a command, 5 --dump failed,
                           N 'quit N'; at startup 11 a file cannot be opened, 12 not read, 21 not a V32 file)
 -h, --help                display this information

FILE   is any path plus the filename desired
OFFSET is the full 32-bit/4-byte memory address (hex)
OPCODE is the full 32-bit/4-byte instruction hex
```

Output files (screenshots, dumps, saved state, statistics, profiles, traces and the `--v32dev-host` storage and serial files) get their folder created when it does not exist yet, so `--screenshot-file=out/shots/s%d.png` works in a fresh tree; a plain file where a folder should be still fails with the usual message.

This is the output of `--help`; [docs/USAGE.md](docs/USAGE.md) (and `man v32sim`) describe every option, the environment
variables, the files and the exit statuses. Options that take an argument accept it as `--opt=VALUE` or `--opt VALUE`; the
optional ones (`--v32kbd`, `--v32mouse`, `--turbo`, `--fixed-clock`, `--screengrid`, `--v32dev-doorbell`) only as `--opt=VALUE`.
`--quiet` is another name for `--batch`, and `--stats`, `--stats-skip` and `--stats-top` for the `--frame-stats` ones. `-w OPCODE` implies `-r`,
`--tty` implies `-r`, and `--kbd-input` implies `--v32kbd`. A CARTFILE of `-` means no cartridge: the BIOS runs alone.
`-b OFFSET|LABEL|FILE:LINE` takes what the `break` command takes and is carried out once the debug files are loaded: a name that is a
known label (or function) is that label even when it is also a hex number (`add`, `face`, `dead`; write `0xdead` for the address),
otherwise it is a hex OFFSET, with or without `0x`; a value that is none of these is reported on stderr. `-L MODE` must be `C`, `lua` or `src`;
another value is an error (message on stderr, exit status 1). `-S` starts at the BIOS code start, which is the default (`-E` starts elsewhere).
`--screenshot-at` counts cartridge frames: frame 0 is the first frame that ends with the program counter in the cartridge, that is
after the BIOS has handed over (StandardBios's logo takes about 250 frames; the bundled StubBios hands over at frame 2); `--max-frames` counts every frame from power-on, logo
included, but it never ends the run before the last requested screenshot is written (once the cartridge runs, the limit waits for it; so
`--max-frames=400 --screenshot-at=300` writes the shot, then stops). If the cartridge never starts, or the run ends otherwise (HLT, CPU error)
before a requested frame, the frames not reached are reported on stderr at the end (`[WARNING] --screenshot-at: ...`). With `-x`, a run that ends at the frame limit
having written every requested screenshot exits 0, not 2.

`v32sim --version` prints `v32sim ` and the version (`YYYYMMDD`, `-dev` on a development build). The version is the
`VERSION` define in `inc/version.h`; it is shown in the banner, the usage text,
the `version` prompt command, and `make version`. Override at build time with
`-DVERSION=\"...\"`.

Examples:

```
v32sim cart.v32                     # start in the debugger
v32sim -r cart.v32                  # just run the cart
v32sim -b main -C setup.cmds cart.v32
v32sim -L lua -r cart.v32           # Lua value display
v32sim -q --fast cart.v32 < t.cmd   # scripted run, see Scripting
```

Without `--biosfile` the simulator loads, in order, `$V32BIOS`, `/usr/local/Vircon32/Emulator/Bios/StandardBios.v32`
(the standard Vircon32 ComputerSoftware install location), then the bundled `StubBios.v32` (beside the binary as in the release zip,
`../bios/` of a checkout's `bin/`, `~/.local/lib/v32sim/bios/` after `make install`, `$(VROOT)/v32sim/bios/` after `make sysinstall`);
when none exists it names the StandardBios path in its error. `-v` prints `[v32sim] BIOS: PATH`.
StubBios has StandardBios's texture and sound but no logo and no boot sound: the cartridge starts at frame 2, in the machine
state StandardBios hands over (only the timers differ), and a hardware error is written in RAM and on the text console
(`V32ERR` line); see `bios/README.md`.
Execution starts at the first BIOS instruction (`0x10000004`) unless `--entry-point` says otherwise.

## Memory Map

| Page | First address | Notes |
|------|--------------|-------|
| RAM  | `0x00000000` | 16MB / 4M words, read-write |
| BIOS | `0x10000000` | entry point at `0x10000004`, error handler at `0x10000000` |
| CART | `0x20000000` | cartridge program ROM |
| MEMC | `0x30000000` | memory card |

## The Debugger

When  not  started  with  `--run`,  the  simulator  stops  at  the  first
instruction  and  presents  the  `v32sim>`  prompt.  From  here  you  can
single-step  (`step`),   step  over  subroutines  (`next`),   run  freely
(`continue`), and  arrange for  execution to  stop again  at breakpoints,
watchpoints, or a watched-for opcode.

- **Ctrl-C (SIGINT)** breaks out of run mode back to the prompt
- **EOF on stdin** (e.g. Ctrl-D, or a closed input pipe) exits cleanly —
  handy when driving v32sim from scripts
- On a **system error**, the machine state is stored in R0-R3, SP/BP are
  wiped, execution is redirected to the BIOS error handler at
  `0x10000000`, and the simulator stops at the prompt to let you inspect
  the fault

### Command Files

`--command-file=FILE` (or  `-C`) feeds  the simulator  a plain  text file
with **one  valid prompt  command per  line** (any  command: breakpoints,
display  list  setup, `continue`,  etc.). Blank lines and lines (or line
endings) beginning with `#` are comments.  This  is  the primary  way  to
automate sessions;  combine it  with `--run` and  redirected stdin/stdout
for scripted testing.

## Commands

Commands are case-insensitive and may be abbreviated to a prefix of at least a
minimum length that `src/command.c` sets for each (`s` = step, `n` = next, `c` = continue,
`b` = break, `p` = print, `x` = x, `se` = set, `bt` = backtrace, `pro` = profile, `in` = inventory,
`lo` = load, ...). An empty line repeats the last step/next/continue. The single letters are `b` break, `c` continue,
`d` display, `g` gamepad, `h` help, `i` ignore, `l` label, `n` next, `p` print, `q` quit, `r` replace, `s` step, `w` watch,
`x` x and `?` help. Where several commands start with the same letters the first one in the table of `src/command.c` wins, so `r` is
`replace`, not `run` (`ru` is `run`); type the whole name in scripts if in doubt.

| Command    | Description |
| ---------- | ----------- |
| `break [0xMEM\|LABEL\|FILE:LINE\|LINE]` | set an execution breakpoint (address, label, function or source line; no argument: list them) |
| `tbreak ...` | the same, removed when hit (no argument: list the breakpoints, as `break` does) |
| `unbreak #` | remove breakpoint by index |
| `continue` | resume execution until next trigger |
| `step` | execute current instruction, stop at next; in the source modes (`set mode = src\|C\|lua`) run to the next source line, going into calls |
| `next` | step over subroutines; in the source modes run to the next source line, calls run to their return |
| `finish` | run until the selected frame's function returns |
| `until [FILE:LINE\|LINE]` | run to a later line of the function (leave a loop), or to that line |
| `list [FILE:LINE\|LINE\|FUNCTION]` | show source around the current line (or that one) |
| `frame [N]` / `up [N]` / `down [N]` | select a stack frame |
| `print/fmt XYZ` | one-time display of XYZ (register, memory, IOPort, symbol) |
| `x/fmt SYMBOL\|0xADDR [COUNT]` | show COUNT words from a symbol (default: the whole C variable) |
| `display/fmt XYZ [LABEL]` | add a displaylist item shown at each stop |
| `undisplay #` | remove displaylist item by index |
| `label [0xMEM_ADDR LABEL]` | list or set a label for a memory offset |
| `unlabel #` | remove label by index |
| `watch [LOC OP VALUE [LABEL]]` | set a watchpoint on a register, IOPort, or memory word (no arguments: list) |
| `watchlist` | list active watchpoints |
| `run N` / `wait N` | continue for N frames, then stop |
| `until "TEXT" [timeout N] [rows N]` | continue until the text console shows TEXT |
| `expect [print] LOC OP VALUE` / `expect console "TEXT"` | check a value or the screen; failure sets exit status 1 |
| `console [FILE]` / `console --attrs[=fg\|bg\|all] [FILE]` | show or write the text screen (with color grids) |
| `unwatch #\|LABEL` | remove a watchpoint |
| `backtrace` (`bt`) | list subroutine calls, most recent first; with Lua/C line information, the BP frames as `#0 f (file:line)` |
| `locals [NAME]` / `info locals [NAME]` | local variables of the selected frame with types and values (see *Locals*) |
| `profile` | show the profiling report (requires `-p`) |
| `inventory` | system resource overview |
| `gamepad [# [COMMAND]]` | view/select/simulate gamepad state (`gamepad 1` selects pad 1) |
| `kbd [attach [PORT]\|detach\|type TEXT\|key KEY [MODE]\|input SOURCE\|off\|clear\|sync [on\|off]]` | the v32kbd keyboard (see *The v32io Keyboard*) |
| `mouse [attach [PORT]\|detach\|move DX DY\|click\|down\|up [BUTTON]\|wait N\|clear]` | the v32mouse mouse (see *The v32io Mouse*) |
| `mailbox [CHANNEL]` | the v32dev mailbox of the memory card: liveness, rings, descriptors, pending data |
| `dev [info\|format [force] [N=TYPE ...]\|attach N SPEC\|detach N\|swap N SPEC]` | the native v32dev host (see *Memory Card and v32dev*) |
| `mark [NOTE]` | with `--v32trace`: drop a marker in the session report |
| `load cart:path` / `load memc:path` | load a component at runtime |
| `unload bios\|cart\|memc` | unload a memory page |
| `replace [IP:0xADDR] [IR:0x...] [IV:0x...]` | patch the instruction (and immediate) at IP/ADDR in memory |
| `asm [@0xADDR\|-x] INSTRUCTION` | assemble an instruction: patch it in (at IP or ADDR), or run it once with `-x` |
| `screenshot [--plain] [FILE]` | write the GPU screen to a PNG file |
| `stats [show\|regions [N]\|reset\|on\|off\|save FILE [json]\|expect NAME[.AGG] OP VALUE]` | GPU / SPU / bus counters (draws, dropped, region switches, MOVS words...) per frame and per region; `expect stats NAME.AGG OP VALUE` |
| `highlight [TEX:REGION [COLOR]]` | outline a region in screenshots (`clear`, `on`, `off`; also called `boundbox`) |
| `screengrid [on\|off] [DX [DY]] [color C] [alpha N] [labels on\|off]` | lay a grid over screenshots |
| `noextra [on\|off]` | screenshots without grid and outlines (`screenshot --plain` for one) |
| `save [FILE]` / `restore FILE` | write / restore the whole machine state |
| `set [NAME=VALUE]` | set settings, registers, memory, or IOPorts (no arguments: list the settings) |
| `ignore` | skip the current instruction (it is not executed and the counters do not advance) |
| `version` | show the simulator version |
| `help [COMMAND]` / `?` | command help |
| `quit [N]` | exit the simulator (with exit status N) |

### Formatting Suffixes

`print` and `display` accept a format suffix. Numeric operands are hex: up
to 3 digits is an IOPort, more is a memory address (`ram:0x75` is RAM word 0x75; `print/x 0x205`,
`print GPU_ClearColor`, `print R3`, `print reg`, `print [SP]`):

- `/X` uppercase hexadecimal (default), `/x` lowercase hexadecimal
- `/u` unsigned decimal, `/d` signed decimal, `/o` octal, `/b` binary
- `/f` floating point
- `/B` boolean (TRUE/FALSE)
- `/D` decode the value as an instruction
- `/s` string (one 32-bit word per character; in Lua mode, unboxes tagged
  strings)

### Watchpoints

`watch  LOCATION  OP  VALUE  [LABEL]` breaks when the comparison *becomes*
true. `LOCATION` is a register (R0-R15, BP, SP, CR, SR, DR, IP, IR, IV), an
IOPort (a symbol, or hex with up to 3 digits), or a memory word (hex with more
digits); `OP` is one of `=`, `==`, `!=`, `<`, `>`, `<=`, `>=`; `VALUE` is a
number (hex, binary, octal, decimal), a register, an IOPort symbol, or the
contents of `[0xMEM]`, `[IOPORT]`, or `[REG]`; the LABEL is optional:

```
watch SP <= 0x20000000 stack_underflow
watch 0x00001000 != 0
watch TIM_FrameCounter = 60
watch R1 > [0x00000010]
```

Watchpoints are edge-triggered: a condition that is already true when it is set,
or that stays true, does not break again until it has been false in between.
They are checked after every instruction and whenever the machine state changes
(so a value that changes and changes back within one instruction is seen).
Remove with `unwatch #` or `unwatch LABEL`; `watchlist` (or `watch` alone)
lists them. Comparisons are unsigned 32-bit.

### Live Assembly

`asm` assembles one instruction using the Vircon32 assembler syntax:

```
asm mov R1, 0x10                       # patch the instruction at the current IP
asm @0x20000100 out GPU_Command, GPUCommand_ClearScreen
asm -x iadd R0, -1                     # execute once, memory untouched
```

Operands are registers (`R0`-`R15`, `CR`, `SR`, `DR`, `BP`, `SP`), numbers
(decimal, `0xHEX`, `0bBINARY`, `0OCTAL`, floats), labels from the loaded debug
files, IOPort names, and the `GPUCommand_*`, `GPUBlendingMode_*`,
`SPUCommand_*`, and `SPUChannelState_*` constants. A decimal integer given to a
float instruction is converted (`fadd R4, 1` adds 1.0); hex, binary and octal
are raw bit patterns. A patch may not be longer than the instruction it
replaces; a shorter one is padded with `MOV R0, R0` (a no-op). The assembled
output of every instruction of the BIOS has been checked to match its machine
code word for word.

### Screenshots

`screenshot [FILE]` writes the 640x360 GPU framebuffer to a PNG (default
`v32sim.DATESTAMP.png`). The renderer is a software model of the console's GPU
(nearest-neighbor sampling, the same pixel budget and blending), so a screenshot
shows what the cart has drawn so far this frame.

`highlight TEXTURE:REGION [COLOR]` (also spelled `boundbox`) marks a region (`bios:REGION` for the BIOS texture; COLOR is a name or RRGGBB, red by default): every
quad the program draws from it, scaled or rotated included, gets a one-pixel outline just outside it in the screenshots. The outlines
are painted onto the PNG only, never onto the screen the program sees; they cover the quads drawn this frame or the last (a clear_screen
forgets earlier ones), and a draw the GPU dropped for lack of pixels has none. `highlight` lists, `highlight clear [TEX:REGION]`
forgets, `highlight off|on` hides and shows them. Only draws made after the command are outlined: let a frame run before the screenshot.

`screengrid [on|off] [DX [DY]] [color C] [alpha PERCENT]` mixes a light grid into the screenshots, to judge where things were drawn: green at
55 % every 40 x 40 pixels by default (16 x 9 square cells; 8, 10, 20 and 40 divide both 640 and 360 evenly; `screengrid 32 30` gives 20 x 12
cells). Outlines from `highlight` are drawn over it. `noextra [on|off]` leaves the grid and the outlines out of every screenshot while
keeping their settings, and `screenshot --plain [FILE]` does that for one. The grid has the pixel coordinates on its lines (`screengrid labels off`
turns them off); lines closer together than a label share them. None of this touches the screen the program sees.

### Save and Restore

`save [FILE]` writes the machine state (registers, IOPorts, RAM, memory card,
GPU regions and framebuffer, SPU, timers, gamepads; default
`v32sim.DATESTAMP.sav`), and `restore FILE` loads it back. The file is
little-endian with zero runs compressed, and records checksums of the BIOS and
cartridge: it is only restored into a machine with the same ones. Breakpoints,
watchpoints, the display list, labels, and profiling data are part of the
debugging session and are not saved.

`tools/v32sim-statediff.py A.sav B.sav` compares two such files section by section (header, reg, port, ram, card, gpu-regions,
framebuffer, spu, gamepad, devhost) and answers "is the machine state the same at this point in two runs?". `--ignore SECTIONS`,
`--ignore-port NAMES`, `--ram-range LO-HI`, `--max-lines N` and `--quiet` narrow it; exit status 0 same, 1 differ, 2 bad file or usage.

### Display List

The display list  re-renders each time the simulator stops.  Items may be
registers (dereferenceable with `[...]`),  memory addresses or ranges, or
IOPorts (numeric like `0x205` or symbolic like `GPU_SelectedTexture`). If
no label is given for an IOPort item, its symbolic name is used.

### Labels

`label 0x10000040 main` associates a name with an offset; labels can then
be used  for breakpoints  (`-b main`  or `break  main`) and as `asm` operands.
Labels are also loaded automatically from assembler/C debug files (see below).

### Debug Files

Next to every V32 file, v32sim looks for its debug files: `NAME.vbin.debug` (the assembler's: `v32as -g`, or the stock
`assemble -g`) and `NAME.asm.debug` (the C compiler's side file), then `NAME.vbin.vars`, `NAME.vbin.sym` / `NAME.asm.sym` and `NAME.asm`
(see *Locals* and *Symbols*). Each is searched in this order: the directory given by `--debug-dir` (if any), the directory of the V32 file,
its `obj/`, its `../obj/`, `obj/` of the current directory, and the current directory. `--bios-asm-debug` and friends name a file
explicitly. `-n` disables all of this. Debug files hold one `OFFSET,FILE,LINE[,LABEL]`
entry per instruction.

With `--source` (or `set source=true`) the source line of the current
instruction is printed at each stop: assembly lines by default, the C or Lua
lines with `-L src` (any language; `-L C` and `-L lua` are aliases that also keep
their old extra effects) or `set mode = src`. The language label (`ASM`, `C`, `LUA`)
comes from the file's extension. File names in debug files are relative to the directory
the program was built in, so they are tried as given and relative to the
directories the debug and V32 files were found in (and their parents).

### Set

```
set color=true      set deref=true       set debug=true
set verbose=true    set errorchk=true    set profile=true
set source=true     set mode=C           # source overlay, and which source (asm, src, C or lua)
set R4=0x4004       set IP=0x10000040    # IP is a jump
set 0x00224466=0x71
set GPU_SelectedTexture=-1
```

Booleans accept true/false, on/off, yes/no, 1/0 (`color` also as `colors`, `deref` as `derefaddr`, `errorchk` as `errorcheck` or `error`).
`set` with no arguments lists the current settings. Memory and IOPort targets are validated.

### Load/Unload

`load  cart:path`  and  `load   memc:path`  swap  components  at  runtime
(primarily for MEMCARD swapping). `unload bios|cart|memc` deallocates the
page. `load` checks the file can be opened first, and `unload` refuses a page
that is not loaded. `load bios:path` replaces the BIOS (its labels are
reloaded and the fetched instruction is refreshed).

## Source-Level Debugging

The debug files carry the source file and line of every instruction (the convention is [docs/V32DBG-SPEC.md](docs/V32DBG-SPEC.md)):
`v32as -g` writes `ADDRESS,FILE,LINE[,FUNCTION]` from the `;@src FILE:LINE` markers of a
Lua (`v32lua -g`) or C program, and the C compiler's side file is matched to addresses as
before. v32sim keeps one sorted line table from whichever it finds and builds the line-level
commands on it. `set mode = asm` (the default) keeps `step` and `next` as instruction steps. In the
source modes (`set mode = src|C|lua`, or `-L src|C|lua`) the same `step`, `next`, `s`, `n` and the
blank-line repeat go by **source line** instead; with no line information loaded they stay instruction
steps.

| Command | Does |
| ------- | ---- |
| `step` (source modes) | run until the source line changes (a different file, line or function, or a jump back to the start of a line: a new pass of a loop), going **into** calls |
| `next` (source modes) | the same, but a `CALL` runs to its return (the stack pointer must be back where it was: recursion safe; no `RET` needs to be seen) |
| `finish` | run until the selected frame returns; works at the first instruction of a function too (see *Frames*) |
| `until` | like `next`, but only stops on a **later** line of this function (or when it returns): leaves a loop |
| `until FILE:LINE` | run to that line, or until the current function returns |
| `break FILE:LINE`, `break LINE` | the lowest address of the line; `break -a` all of them. A line with no code moves to the next line that has some, and says so |
| `tbreak ...` | one-shot |
| `list`, `list LINE`, `list FILE:LINE`, `list FUNCTION` | ten lines of source, `=>` marking the current one; `list` again continues |
| `bt`, `frame N`, `up`, `down` | the frames, selected frame (used by `list` and `finish`) |

### The debug stack: C, C++ and Lua, optimized or not

v32sim is the end of one debug pipeline shared by every Vircon32 language tool:

```
source ->  v32cc -g | v32c++ -g --compiler=v32cc | v32lua -g   ->  [v32opt -O2/-O3]  ->  v32as -g  ->  v32sim
```

`tools/v32mkcart.sh [-O LEVEL] SRC.c|.cpp|.lua|.asm` runs the right chain (set `V32TC` to the toolchain
directory) and leaves `NAME.vbin.debug`, `.vbin.vars` and `.asm.sym` beside the cartridge. Line numbers
follow the file you wrote (for C/C++ macros, the line of the *use*, not the header). After `v32opt`,
a variable that was kept in a register is followed through its `;@home` records; one whose register
is gone shows `<optimized out>`. `tests/run_stack_tests.sh` checks all of this on one program in three
languages at -O0/-O2/-O3 (part of `make check`). Per-tool status: [docs/V32DBG-STATUS.md](docs/V32DBG-STATUS.md).

`break LINE` is a **decimal** number below `0x10000000` when line information is loaded;
addresses are written in hex (`break 0x20000012`), as before. `break FUNCTION` sets the
breakpoint on the function's first instruction (not on every line, although the assembler's
entries all carry the function name). FILE may be a base name (`bench.lua`) or any tail of
the path.

Each stop prints one line, `[step] bench.lua:4 in add:   local s = a + b` (to stderr in
`--batch` mode, like the other stop reasons; `bt`, `list` and `frame` print to stdout).

### Frames

Both v32cc and v32lua use `PUSH BP; MOV BP,SP` frames, so after the prologue the return
address is at `[BP+1]` and the caller's BP at `[BP]`. The frame of the running function is
recognized from its instructions, so it is also right at its first instruction (nothing
pushed yet), after `PUSH BP`, and at `POP BP; RET`. Code with no source (see below) is
assumed frameless and entered by a `CALL`: the return address is on top of the stack, if
the word there is the address after a `CALL`. The walk ends at an address that is not code,
or at an unreadable or non-increasing BP.

`backtrace` uses these frames when the debug data is about Lua or C (a file that is not
`.asm`); for assembly programs it keeps listing the `CALL` targets, as it always did.
Code built with `-O2` and `omit-frame-pointers` has no chain: `next` and `until` do not
need one (they use the `CALL` instruction and SP), `finish` and `bt` do.

### Locals

`locals [NAME]` (also `info locals`) lists the variables visible in the selected frame (`frame`, `up`, `down`) with
their types and values; `print NAME`, `x NAME`, `display`, `watch` and `expect` find a local of that frame before a global of
the same name (its address is fixed when the command is given). The information is `NAME.vbin.vars`, which `v32as -g` writes
from the `;@var` / `;@scope` lines of `v32cc -g` and `v32lua -g`, found as the other debug files are:

```
v32sim> locals
a = 3    (int, BP+2)
arr = {3, 4, 7, 12}    (int[4], BP-4)
p = {0x00000003, 0x00000005}    (struct:pt:2, BP-8)
q = 0x003FFFE2    (ptr, BP-9)
i = 99    (int, BP-10)
```

Types: `int uint float bool ptr`, arrays `T[N]` (16 elements shown), `struct:`/`union:` (members by name, `p = {x = 3, y = 5}`, when the compiler writes them into `type=`, otherwise raw words), `lua` (NaN-boxed
values: numbers, strings, nil/true/false, tables, functions; a `boxed` local, one captured by a closure, is read through its
box). A local the optimizer moved to a register (`loc=R5`) is shown in frame 0 only; `-`/`optimized-out` say so. Of two
variables with one name the innermost block's wins. A variable is shown only in the function the debug file puts the
instruction in, because v32as ends a C function's ranges at the end of the program when v32cc writes no `;@fn` (without
`--emit-hints`).

### Code without source

An entry whose file is `-` (or whose line is 0), e.g. `0x20000060,-,0`, says that the
instructions from that address up to the next entry have no source: a runtime library. It
is what `;@src -` means. `step` runs through such code without stopping, `bt` shows
`?? [0x...]` and `finish` returns from it. `v32as -g` writes one such entry per `;@src -` range;
a debug file without them (an older `v32as`) makes the last line before the runtime extend to the next entry.

## Memory Card and v32dev

A memory card file is `V32-MEMC` followed by 262144 little-endian words. The
simulator keeps it in step with card memory the way the DesktopEmulator does:
every write marks its 256-word page, and the dirty pages are written at the
end of each frame.

**v32dev** (the v32io project's host-device transport) uses the last 16384
words of the card as a mailbox with four channels. The host side is a separate
process (`v32dev.py serve CARD --ch1 storage:disk.img`) that reads and writes
the card *file* while the program runs. For that to work the simulator plays
the emulator's part:

  * the **header** (liveness flag and heartbeat, words 8 and 9 of the region)
    is maintained in memory only and never written to the file
  * the **host-owned area** is read back from the file at the start of every
    frame, and never written; the program cannot clobber what the host wrote
  * of the **cart-owned** parts, the 16 control words of each channel (the ring
    indices) are written after everything else, so a host that sees a new index
    also sees the data it announces
  * a card without a valid header (or with `V32DEV_DISABLE` set to anything but `0`) is an ordinary
    card; none of this applies

`mailbox [CHANNEL]` shows the whole state: liveness, heartbeats, ring indices,
descriptors and pending data. `restore` leaves a live mailbox's header and
host area alone.

The v32dev real-cartridge test suite of the v32io project (`dev_rom_test.py`)
passes unchanged against v32sim: see *Tests*.

**`--v32dev-doorbell[=MS]`** (off by default; v32nix's P-E2, interface agreed with v32nix on 2026-11-06): with it on, header word 8
(emulator flags, memory only) gets bit 1 = "doorbell supported" (bit 0 as before), and header words 10..13 (`0x3003C000 + 10 + c`) count, per
channel, the host-to-cart messages made visible: +1 each time an import of the host part finds `h2c_head` moved. A store by the program that
changes a cart part's `c2h_head` (`0x3003E020 + c*0x7F8 + 1`) is the doorbell: the dirty pages are written (data, then commit words), a host
that is alive gets up to MS milliseconds of wall clock (default 2; 0 = no wait) to answer, the channel's host part is read again, and the CPU
goes on with no cycles charged. A host that answers later is imported at the frame boundary, where the counter then moves: code must work
with the reply either early or at the boundary. The wait is wall clock, so a run with an answering external host is not cycle-repeatable:
keep the option off in differential tests (off, the header, the flags word and the timing are bit-identical to before).
`mailbox` shows rings, waits and early answers. Test: `tests/examples/bell.c` with `tests/doorbell_host.py` (harness section
"--v32dev-doorbell", needs `V32IO=` the v32io project for `v32dev.py format`). v32nix's P-E1 (timer interrupt) is not built: v32nix
declined it (D30/D37 preemption works without; recorded in `docs/PROPOSALS-STATUS.md`).

**`--v32dev-host=N=SPEC`** (repeatable; opt-in; VS-19): a **native v32dev host inside the simulator**, for storage and serial devices, with the
behaviour of `tools/v32dev.py` of the v32io project (the reference; the Python host and the DesktopEmulator patch stay in v32io, this is the
third implementation). It works on the card's memory directly: no card-file round trip, no second process, no wall clock. Channel N (0..3) is served
from the first frame; the card (`-M FILE`) must be a writable v32dev card, or one whose last 64 KiB are all zero (it is then formatted, as
`v32dev.py format` does, header written last); other data there makes it refuse unless `--v32dev-host-force` is given. With `V32DEV_DISABLE` set
(anything but `0`) the card stays an ordinary one and the native host is not started, with a warning. SPEC, same syntax as `v32dev.py serve` (the options of
`storage:` are read from the right, as in the DesktopEmulator's server, so a file name may hold commas):

  * `storage:FILE[,bytes][,ro][,sector=N][,create=SECTORS]` a file as a block device (word mode: 4 bytes per word, 128-word sectors; `bytes`: one byte
    per word, 512-word sectors; ops READ/WRITE/FLUSH, status OK/EINVAL/ERANGE/EROFS/EIO, descriptor `[sector_words, sectors, flags, max_sectors]`)
  * `serial:stdio` program output to standard output (low 8 bits); input from standard input when running unprompted (`-r`; end of input = hangup)
  * `serial:tcp=PORT` a TCP port of this computer only (127.0.0.1): one client at a time (a new one replaces the old), output while nobody is connected is dropped, and the program sees a hang up when the client goes away, until the next one connects (it takes no other option but `out=FILE`)
  * `serial:echo[,hup=N]` what the program writes comes back; hang up after N words
  * v32sim extensions for serial: `in=FILE` (fed at start and at every reopen of the channel), `out=FILE` (program output, low 8 bits), `hangup` (hang up when
    the `in=` data has been delivered); they combine with the others

The host runs at every frame boundary (heartbeat once per frame, then every channel until no work is left). With `--v32dev-doorbell` a ring is
answered **at once** (T = 0, no flush, no wait, no wall clock), so a run with a native host is repeatable (the tests compare two cards byte for
byte). The session number is a counter, not the time. `mailbox [N]` shows the native host's counters per channel. **`save` / `restore` keep the native host**: the state file ends with the
host's queues, counters and session number, and a restore puts back the whole mailbox region, host side included, so a run split in two (save, new
process, restore, continue) is identical to the whole run, for storage and for serial, with and without the doorbell (checked at every frame of the
conversation). A state file without that block, or one saved with other kinds of native device, restores as before (the present host side is kept, a
half-received message is dropped, with a warning for the second case). The disk image is a file outside the state: restore with the image as it was
(a different sector count is warned about). **`dev` command** (`help dev`): `dev [info]` (the `v32dev.py info` lines), `dev format [force]` (the built-in
`v32dev.py format`: the card becomes a mailbox now, with the configured devices typed in), `dev attach N SPEC`, `dev detach N`, `dev swap N SPEC` at run
time (the program sees the host go away, and a new session when it comes back, as a changed medium); in `--batch` a failing `dev` command ends the run with
status 4. Test: `tests/native_host_test.py` (run by `tests/run_tests.sh`) runs the v32io real cartridges (`storage_test`, `serial_test`) against it and against `v32dev.py serve`: same report,
same image.

**`V32DEV_SERVER` and `V32DEV_CH0`..`V32DEV_CH3`** (the DesktopEmulator's built-in v32dev server of the v32io project, `emulator/v32dev-server`: the same
variables with the same meaning, so one command line and environment serve both emulators): with `V32DEV_SERVER` set to anything but `0`, v32sim serves the
card that is loaded with the devices of `V32DEV_CH0` to `V32DEV_CH3` (a SPEC each, as above; an empty or unset variable leaves its channel unserved, a wrong one
is reported and left out). Unset or `0`, the variables are not looked at. The card needs **no formatting** and **no mailbox ever reaches the card file**: if the
last 64 KiB hold nothing the header is put there in memory only (the program sees a live mailbox), the whole region is left out of every save, and a program
that crashes leaves nothing behind. A card that holds data in those 64 KiB is left alone and not served (a warning says so); `V32DEV_DISABLE` keeps the card
ordinary; a card formatted by `v32dev.py format` works too (the server takes the host's place, and the file's host area is not read). A missing card is not an
error: there is nothing to serve. `--v32dev-host=N=SPEC` keeps working and wins over `V32DEV_CHN` for its channel; with `V32DEV_SERVER` on, it too keeps the
mailbox out of the file, without it (or with `V32DEV_SERVER=0`) it formats the card file as before. In server mode nothing is fatal (a device that cannot be
opened, a port that is taken: the channel is left unserved, with a message), `dev format` has nothing to do, and `dev attach|detach|swap` change channels while running.
Not taken over from the emulator, because v32sim has no menu or settings file: the menu entries (byte mode, read only, new image), the settings file, the default
TCP port `3200 + N` (give `serial:tcp=PORT`), and `serial:echo` by name only. **`dev format [force] [N=TYPE ...]`** also takes the channel types of `v32dev.py format --chN`
(`none storage block serial char pipe tcp udp netplay socket`, or a number), and `dev info` names every type as `v32dev.py info` does. Test: `tests/run_v32dev_server_tests.sh`
(no toolchain; 84 checks) and, with the v32io project, its `dev_rom_test.py` embedded scenarios through `tests/v32sim_runner.sh`.

## The v32io Mouse

The mouse, `v32mouse`, is two counters of 12 positions (X on Left/Right/X/Y, Y on Up/Down/L/R: a trit and a Gray-coded pair, so one
control changes per step) and three buttons (Start = middle, A = left, B = right). A program reads the counters once per frame, so the
device sends at most 5 steps per axis per frame; a longer move takes several frames. v32sim emulates one on any port but the keyboard's:

    v32sim --v32mouse=3 -B bios.v32 cart.v32            (then drive it from the prompt or a --batch script)

`mouse attach [PORT]` (default 3), `mouse detach`, `mouse move DX DY`, `mouse click|down|up [left|right|middle]` (a click is down, two
frames, up), `mouse wait N` (frames), `mouse clear`, `mouse` (status: counters, buttons, queue). Actions wait in a 4096-entry queue and
are delivered one per frame, in order, before the frame runs. Restoring a saved state forgets queued actions and takes the counters from
the restored gamepad. `tests/vectors/mouse_*.vec` (from the v32io project) are checked frame by frame by
`tests/run_mouse_vectors.py`, which `run_harness_tests.sh` runs.

## The v32io Keyboard

v32io devices look like a gamepad to the program. The keyboard, `v32kbd`, uses
Left/Right as a strobe, Up/Down for press/release, and Start A B X Y L R as a
7-bit key code, one key event per frame. v32sim emulates one on any port:

    v32sim --v32kbd=2 --kbd-input=stdin -B bios.v32 cart.v32
    v32sim --kbd-input=/tmp/keys cart.v32            (a FIFO, pipe or file)

or from the prompt: `kbd attach 2`, `kbd type "ls -l\n"`, `kbd key ctrl+c`,
`kbd key f1 down`, `kbd input FILE`, `kbd sync on|off`, `kbd` (status), `kbd clear`.

Text becomes key events the way a US keyboard produces them (shift is held
across consecutive characters that need it); UTF-8 characters the BIOS font
has (accents, box drawing...) are sent as v32io *typed characters*. A terminal
used as input is put in raw mode while the program runs: arrow keys, Delete,
F1-F12, Ctrl and Alt combinations are translated, and **Ctrl-]** returns to the
debugger prompt (which gets the terminal back). Text that arrives faster than
one event per frame waits, nothing is lost.

**What the program sees (and when it loses a key).** As on the real adapter and in the DesktopEmulator, one key event is
delivered per frame, *at the start of the frame, whether or not the program looks at the gamepad*. The controls keep only the
last event: the strobe (Left/Right) flips at every event, so a program that has not read the gamepad between two events never
sees the first one, and with an even number of events in between it sees no change at all. Typing `cat` into a program that
is busy for a few frames (a v32dev round trip, a long computation, a program that polls less often than once per frame) gives
`at`, `t` or nothing: each key is a press event and a release event, two frames. v32sim does not queue for the program on its
own, because the real console does not either. A guest must read its v32kbd **every frame** (the `v32kbd_probe()` of the
library does), also while it waits for something else, or the script must not type until the program is ready (`until` its
prompt). Two aids:

  * `kbd` shows `replaced before the program read them: N` (events delivered while the previous one had not been read: those
    are lost), so a test can tell a lost key from a typing mistake. It only observes.
  * `--kbd-sync` / `kbd sync on|off` (off by default): the simulator holds each event until the program has executed an `IN` on
    a control of the keyboard's gamepad since the previous one, so nothing is replaced; a program that reads every frame gets the
    same one event per frame as before. A program that never reads gets no more events (they wait in the queue; `kbd` shows the
    frames held). The run is no longer what the real keyboard would do while the program is busy, so use it to find out whether
    a lost key is the cause, or in scripts, not in timing-sensitive differential runs.

`tests/kbd_probe.py` writes the probe cartridge (busy for N frames, then logs the events it sees) and
`tests/run_kbd_sync_tests.sh` checks all of this without a toolchain.

## The Text Console

Characters drawn with the BIOS texture (texture -1, region = character code) are
also kept as text. Two layouts are recognized:

  * the **BIOS font** as `print_at()` lays it out: 10x20 pixel cells, 64x18
  * the **v32c++ terminal** (`libc/v32term.h`): 80x24 cells of 8x15 pixels, drawn
    slightly scaled from regions the library defines on the BIOS texture; a cell's
    "paper" draw blanks it and the glyph draw that follows sets its character

The layout drawn to last is the one shown. `console` prints it (UTF-8; BIOS box
drawing characters become Unicode), `--console` prints it when the run ends, and
ClearScreen empties it.

**Colors.** The GPU multiply color of each draw is kept: the glyph's color is the
cell's foreground and, for the 80x24 terminal, its "paper" draw is the background
(so reverse video works). They are shown with plain ANSI color sequences, no
curses library needed, reduced to the level you choose: `none`, `16`, `256` or
`true` (24 bit), nearest color by RGB distance. `--console-color=MODE` or
`console color MODE` sets it; `auto` follows `NO_COLOR`, `COLORTERM` and `TERM`.
Unset, `--tty` uses auto and the `console` dump is plain text (so it can go to a
file). White text and a black background are the terminal's own defaults.

**Cursor.** A program draws its cursor itself, usually the solid block (BIOS
character 20). `--cursor-color=COLOR` / `console cursor COLOR [CODE...]` recolors
those cells (a name, `#RRGGBB`, or `off`); more character codes, such as a hollow
box outline, can be listed after the color.

### Interactive mode

    v32sim --tty -B bios.v32 v32nix.v32            keyboard on port 2, the third gamepad
    v32sim --tty --v32kbd=1 -B bios.v32 cart.v32   keyboard on port 1

`--tty` runs the program with the text console on your terminal (alternate
screen, repainted when the text changes) and your keys going to an emulated
v32kbd, so a text program such as v32nix or V32DOS can be used right there. It
needs a terminal on stdin and stdout. **Ctrl-]** leaves for the debugger prompt
(the terminal is given back; the last screen stays in the scrollback as text);
`continue` returns to the program. **Ctrl-\\** switches between the console's own speed
(60 frames a second) and `--fast`, back and forth (the footer says which one a press gives): a program such as
v32nix's compiler takes 20 seconds at the real speed and about one second fast, while animations and timers need
the real one. Ctrl-C and the other control keys go to the
program, not to v32sim. The program must read a v32kbd on that gamepad port
(`v32kbd_init` / `v32io` library); one that reads the on-screen keyboard of
v32term's default key source will not see your keys.

## Running Unattended

  * `--fast` / `--frame-us=N`: do not sleep to hold 60 frames per second (or
    wait N microseconds per frame). `--max-frames=N` stops after N frames, counted from power-on (StandardBios's logo, about 250 frames, included; StubBios has none), or later, when `--screenshot-at` still has a frame to write.
  * `-x` / `--exit-status`: the exit status tells how the run ended: 0 the
    program halted (or the frame limit was reached with every `--screenshot-at` shot taken), 2 the frame limit was reached, 3 a system error (the run
    stops there instead of entering the BIOS error handler).
  * `-C FILE` commands are read by the prompt (after the first instruction is
    fetched), so `step`, `next` and `continue` act; with `-r` they run once at start.
  * `--dump=N[@ADDR|@LABEL]` (or `ADDR:N`): when the run ends, print `N` words of memory as
    signed integers, one per line, before the final register banner. `ADDR` is
    hex (default: the start of RAM); a label is looked up as given and then as
    `global_LABEL`, so a v32cc global `counter` can be dumped as
    `--dump=1@counter` when its debug file is loaded. Together with `-r -x --fast
    --max-frames=N` this is a headless "run to HLT and dump RAM" mode, as
    `vrun -d N` (v32orun --compat=vrun, used by v32cc).
  * `--fixed-clock[=YEAR,DAY,SECONDS]` and `--seed=N` make runs reproducible: the
    date/time ports start from a fixed value instead of the host clock, and the
    RNG is seeded at startup. Two runs of the same cartridge then give identical
    RAM dumps (a program that seeds itself from `TIM_CycleCounter` still differs
    between builds of different speed, as the cycle count differs).

### Frame statistics

`--frame-stats=FILE` writes one CSV row per frame, `frame,cycles,cpu_pct,gpu_pixels,gpu_pct,end` (cycles against the 250,000
budget, GPU pixels against the 9-screen capacity; `end` is `w` for a frame ended by `WAIT`, `b` when the budget ran out), and
prints a summary (mean, 95th percentile, maximum, frames at 100%) to stderr when the run ends. `--frame-stats-skip=N`
leaves the first N frames (StandardBios's logo takes about 250) out of the summary. After those columns come the GPU / SPU counters
(`draws,dropped,clears,tex_switches,region_switches,regions,spu_cmds,spu_plays`, then `scaled_draws,rotated_draws,region_defs,color_changes,
blend_changes,spu_assigns,spu_params,movs_words,sets_words,gamepad_reads,instructions,memcard_accesses,spu_playing`), and the summary lists them (mean, p50, p95, p99,
max, total) and the regions charged the most pixels. `--stats-format=json` writes JSON Lines instead (one object per frame with the stable
names `gpu.draws`, `cpu.cycles`, ..., and a `{"type":"summary"...}` line last); `--stats`, `--stats-skip`, `--stats-top` are the same
options as the `--frame-stats` ones. In a session `stats` shows the counters, `expect stats gpu.draws.p95 <= 600` (or
`stats expect ...`) checks one (`.last .mean .min .max .p50 .p95 .p99 .total`), `stats save FILE [json]` writes every frame. It only reads state; the numbers equal
`v32prof`'s, frame for frame. See [docs/PROFILING.md](docs/PROFILING.md).

### Heap watch and expect-reach

`--heap[=PROG.asm]` is for cartridges built by `v32lua`: it watches the heap from outside. At the end of every frame (from the
first one in which the cartridge ran) it prints on stdout

    HEAP F263 ptr=0x00000389 used=780 peak=790 free=56 blocks=3
    HEAP F263 ptr=0x0000010E used=122 peak=122 free=0 blocks=0 floor=0x00000101 pin=0x00000000 depth=2 stack=0x000000F4,0x00000101

`F` is the frame that ended (`TIM_FrameCounter`, the BIOS frames count), `ptr` the heap pointer (RAM word 0, `HEAP_POINTER`), `used` is
`ptr - HEAP_START` in words and `peak` the largest `used` so far. The peak is exact: the pointer is read after every instruction, not only at frame
ends. For a cartridge built with `v32lua --gc arena` the line goes on with `ARENA_FLOOR`, `ARENA_PIN_TOP`, `ARENA_DEPTH` and the first
`depth` entries of `ARENA_STACK` (`arena.mark()` / `arena.release()` show up as `depth` going up and down). When the run ends it prints
`HEAP PEAK used=N ptr=0x.. frame=F` (where the peak was reached) and
`HEAP END ptr=0x.. used=N peak=N[ free=N blocks=N] frame=F[ floor= pin= depth= stack=]`; `stack=-` when no arena is open. `used` is the heap top and
counts the blocks on the free lists; `free=` (words) and `blocks=` appear when the cartridge was built by a `v32lua` that gives outgrown table
blocks back with `__mfree` (`FREE_MASK` and `FREE_BINS`, 22 size-class lists, in the `.asm`): `free` is how much of `used` is reusable, so
`used - free` is the live memory. The lists are walked read-only with a cap on the steps (`free=? blocks=?` if one is corrupt); an older `v32lua` prints no such fields.
`v32orun --heap` prints the same format; the frame numbers differ (v32sim's are the console's, BIOS frames included; v32orun's bare mode counts from 0).
The names come from the `%define NAME 0xADDR` lines of the generated `NAME.asm`, which is found beside the cartridge like the debug files
(`obj/`, `--debug-dir`), or is the file `--heap=PROG.asm` names; what that file lacks is looked up in the data symbols (`--symbol-file`,
`.asm.sym`), and `HEAP_POINTER` defaults to RAM word 0. Without `HEAP_START` (no `.asm`, or not a `v32lua` one) a warning on stderr says so once and
the lines show only `ptr`. It only reads RAM: a run with and without it gives the same results.

`--expect-reach LABEL[,LABEL...]` says which code the run must get to. The labels are those of the debug files (the ones `break` and `-b`
use; `NAME.vbin.debug` from the stock `assemble -g program`; with `v32as -g`, whose `.debug` names only the functions, the global labels of `NAME.vbin.sym`, and `__function_NAME` also finds `NAME`); an unknown one is a start-up error (exit status 1, like a bad option). When the
CPU is about to run the address of any of them v32sim prints `EXPECT REACHED <label> frame=N ip=0x........` on stdout, stops and exits 0.
If the run ends any other way (the frame limit of `--max-frames`, `HLT`, a CPU error, `quit`, the end of the input) it prints
`EXPECT MISSED <label>,<label>` and exits 1 (also with `-x`: a failed expectation outranks the status 2 of the frame limit and 3 of a system error;
only `quit N` overrides it). It works single-stepping, in `--batch` scripts and with `-r --fast --max-frames=N`; it is how a test says
"this program must reach `__oom_handler`" (or `main_loop`, or `game_over`).

### Address profile

`--profile-out=FILE` writes, when the run ends, how many times the instruction at each
address was executed. It needs no prompt, no `-p` and no debug files, and works with
`-r -x --max-frames=N` (a run stopped by the frame limit still writes it) as well as a
run that reaches `HLT`:

```
# v32sim address profile v1
# cycles 403 frames 0
0x00000004 100
0x00000006 100
```

  * One line per executed address (BIOS included), sorted by address; the address is that
    of the instruction's first word. `# cycles` is the number of instructions executed
    (a `WAIT` counts once), so the counts add up to it. With a cartridge asm debug file
    loaded, a third column names the label covering the address.
  * `--profile-format=bin` writes the line `V32PROF1`, then little-endian 32-bit
    `address, count` pairs.
  * `--profile-top=N` prints the N hottest addresses (with labels, when known) to stderr.
  * `--profile-by=function` sums the counts over the addresses of each function (the
    label that covers them in the loaded debug files; BIOS addresses without a label
    are one group): `--profile-top=N` then lists the N hottest functions with their
    share and the number of addresses, and the text `--profile-out` has one line per
    function (`# v32sim function profile v1`, then `0xFIRST COUNT NADDR NAME`). Load
    the C map (`-L C`, or the `.vbin.debug` made by `v32as --map`) to get C names;
    without labels the output says so. The binary format is unchanged.
  * `--fixed-cycles` makes a program's reads of `TIM_CycleCounter` return 0, so code that
    seeds from it behaves the same across builds; with `--fixed-clock` and `--seed` the
    profile is reproducible, byte for byte.

### V32TRACE (traps and events of a translated cartridge)

`--v32trace=PREFIX` makes the run a V32TRACE recorder (spec version 2.1, [docs/V32TRACE-SPEC.md](docs/V32TRACE-SPEC.md)). A translator
(NEStoV32, GBtoV32, ...) writes `<cart>.v32trace.meta` and `<cart>.labels.txt` beside the cartridge; v32sim reads them (or
`--v32trace-meta=FILE`, `--v32trace-labels=FILE`), watches the trap routines and events they name, and writes `PREFIX.traps.txt` (one
TRAP/EVENT line per distinct trap or event, with the translator's captured state, the last guest blocks entered, and from 2.1
`segstart=` and `input=`: the gamepad 1 history since the last restart as a `V32_INPUT` script) and `PREFIX.blocks.txt` (guest
blocks that ran, with instruction counts) whenever a new one is met and when the run ends. A translator's gap-filling tool reads
those files, so a build-run-fix loop needs no emulator window (GBtoV32's `make test-trace` runs against this simulator: all pass).

After a trap the cartridge is restarted 60 frames later (registers and stack reset, jump to the cartridge start or the meta file's
`resume` label; RAM, GPU and SPU are kept) so one run can meet several gaps; the same trap three times in a row stops this.
`--v32trace-norestart` keeps the cartridge in the trap. With `--v32trace-continue` and a meta `skiptrap LABEL` the cartridge instead
goes on past the trap at once (resume at LABEL, e.g. a routine that skips the trapped guest instruction and re-enters dispatch),
so one session can record many successive traps. A meta file made for another build of the cartridge (`words` or `fnv1a`
differ) is ignored with a note on stderr.

v32sim also writes the recorder's human report, `PREFIX.trace.txt` (spec 4.3), in the DesktopEmulator recorder's layout: `[events]`
(new hits, restarts, give-up, CPU errors), `[input]` (the session's gamepad 1 as one `V32_INPUT=` line, with the restart frames),
`[perf]` (CPU load averages, dropped-frame runs, the most expensive frames, a timeline), `[host]` (GPU quads and draw flushes per
frame, the recorder's host-cost model, and every `series NAME ADDR` the meta file names), `[hot spots, whole session]` (the top
labels and guest blocks) and `[markers]`. The `mark [NOTE]` command sets a marker (the recorder's F-key marker) at the current frame,
with the meta file's plain captures in its note; the report then splits its numbers by the segments between markers. GBtoV32's
`trace2input.py --session` reads it, and `--input=@PREFIX.trace.txt` replays its `V32_INPUT=` line. Checked line for line against
the real recorder (`tools/oracle/v32trace-ref`, below) on GBtoV32's gap ROM in three scenarios (input with two markers, a repeated
trap up to give-up, `--v32trace-norestart`): `traps.txt`, `blocks.txt` and `trace.txt` are equal, apart from the replay comment and
the order of hot spots with equal counts (`run_harness_tests.sh`). `input2=` (gamepad 2) is written after `input=` on every line, and `V32_INPUT2=` in the report, only when the second gamepad held a button
(so a one-player trace stays equal to the recorder's); `--input2=SCRIPT` / `--input2=@PREFIX.trace.txt` replays it.

To get back to a hit, give its `input=` to `--input` (below): the gamepad is replayed by cartridge frame and the same trap comes
back at the same `cartframe`. Checked against the stock console logic on GBtoV32's gap ROM: with A held from cart frame 40, the
trap routine starts in cart frame 41 in both.

### Scripted gamepad (--input)

`--input=SCRIPT` holds gamepad buttons by **cartridge frame** (frame 0 is the first frame the cartridge runs, after the BIOS
logo): `BUTTON[+BUTTON...]@FIRST-LAST[,...]` (or `@FRAME`), buttons `LEFT RIGHT UP DOWN START A B X Y L R` (`SELECT` is X, the
recorders' name). This is the `V32_INPUT` syntax of the V32TRACE recorders and of the translators' profilers; `V32_INPUT` in the
environment is used when `--input` is not given. `--input=@FILE` takes the script from the `V32_INPUT=` line of FILE (a
`.trace.txt` report). `--input-port=N` picks the gamepad (default 0); it is connected. `--input2=SCRIPT` does the same for gamepad 2 (port 1),
with `V32_INPUT2` in the environment (and `@FILE` reading the `V32_INPUT2=` line). Changes happen
between frames, as the `gamepad` command makes them: a button held from frame F reads 1 in frame F.

## Speed and Turbo Mode

How fast v32sim runs matters for test runs (a v32nix boot and compile is hundreds of millions of instructions). What
makes it fast, in the order it was found (numbers in `docs/PERFORMANCE.md`):

  * **No work for messages nobody reads.** `--debug` / `--verbose` text was formatted for every instruction and
    thrown away into `/dev/null` (until 20261122); `DPRINTF` (inc/globals.h) now tests the stream first. Memory checks build their error
    texts only when there is an error.
  * **Short paths for the common case**: RAM/ROM reads and writes, instruction fetch, port reads and the cycle counter
    skip the generic checks; the main loop does not call the watchpoint, source-step or address-profile code unless one is armed.
  * **Backtrace nodes** (CALL/RET) come from a free list and their labels are looked up when `backtrace` is asked for.
  * **Deferred painting.** The framebuffer is only read by a screenshot or a save state, so a draw or a clear is queued
    and painted when the pixels are needed (or when 16384 are queued). An opaque clear drops everything queued before it,
    so a program that clears every frame paints nothing but what a screenshot asks for. The painting is exactly what
    painting at once would give (`--gpu-eager` does that, to compare); it also got faster (axis-aligned draws find their
    source columns and rows once, transparent texels are skipped, per-channel colour products come from a table).
  * **Build flags**: `-O2` and `-flto` by default; `-ffp-contract=off` keeps float results identical on hosts with fused multiply-add.

All of that is on in the default mode and changes no result (the differential suites against the stock console logic, the
screenshots and the statistics are byte-identical to the 20261109 build, before these changes; the only visible difference is that `backtrace`
resolves a label when it is shown, not when the call happened).

`--turbo[=report]` is for runs where nobody watches the pixels or the clock. It implies `--fast` (never sleeps) and adds two
things that can differ from a normal run:

  * **Spin-loop fast-forward.** A program that polls (typically `TIM_FrameCounter`, or a button) until the frame changes burns
    the frame's 250000 cycles one trip at a time. When a loop is seen to repeat exactly (at two taken branches to the same
    address all 16 registers are equal, every RAM word stored to in between holds its old value again - a CALL and RET leave
    the stack as they found it - and no port was written, no volatile port (`TIM_CycleCounter`, `RNG_CurrentValue`) read,
    no card memory written, no frame ended), whole trips are skipped in one step: `TIM_CycleCounter`, the instruction count and
    the per-frame instruction / gamepad-read / card-read counters advance as they would have, and the last trips always run for
    real, so the frame ends at the same instruction with the same registers and memory. **No result changes** (checked on
    RAM, registers, exit status and `--frame-stats`); what is not seen is the individual instructions, so the skipping is off
    while anything would watch them: breakpoints, watchpoints, `-w`, stepping and source stepping, `-p` and `--profile-out/-top`,
    V32TRACE, `-v` / `-D`. A loop that counts or stores something new every trip is never skipped.
  * **The older half of a full GPU queue is dropped, not painted.** If 16384 draws are queued with no screenshot or save in
    between (a program that never clears), the oldest 8192 are dropped. Nothing the program can observe changes (draw accounting, the text console,
    GPU counters and traces use the commands, not the pixels), but a later `screenshot` or `save` shows only what was
    queued since, and says so (`warning: --turbo skipped N draws`). Programs that clear their screen, programs
    that paint all of it anew within 8192 draws, and any run that is screenshotted at least every 16384 draws, are exact.

`--turbo=report` prints what was skipped to stderr at exit. Turbo never changes the machine's clock: the cycle counter, the
frame counter, the date and time advance as in a normal run.

## Scripting

Everything a script needs to drive a headless run and to say what went wrong. A script
is the standard input of the simulator (or `-C FILE`).

### Batch mode

`--batch` (`-q`, `--quiet`) makes stdout hold exactly what the script asked for:

  * no `v32sim>` prompt and no echo of the commands, no `[ADDR] HH HH HH HH OPC`
    instruction line after a stop, no register banner at the end, no end-of-run
    banner (`regs`, `print` and `console` still print, on stdout);
  * acknowledgements (`[watch] ...`, `[console] wrote ...`, why a run stopped) and all
    diagnostics go to stderr, so a script's stdout never has to be filtered;
  * a blank line is skipped and the end of the input ends the run (no endless loop);
  * the first failed `expect`, or an `until` that times out, ends the run.

Exit status (always, `-x` adds the frame-limit and system-error codes): 0 success;
1 an `expect` failed, an `until` timed out or an `--expect-reach` label was not reached; 2 the frame limit was reached (`-x`);
3 a system error (`-x`); 4 a command line could not be parsed (batch mode); 5 `--dump` could not print what
was asked (bad spec, unknown symbol, unreadable memory; only when nothing else set a status); `quit N`
overrides all of them. A run that ends because the program executed `HLT` is a plain 0 (a clean end) unless
`--halt-status=N` says otherwise; `--warn-halt` prints `[HLT] ...` on stderr when it happens. A run that cannot start exits earlier
with 1 (a bad option or option value, a `-C` file that cannot be opened, `--tty` without a terminal, a bad `--v32dev-host`), 11 (a BIOS, cartridge or card file cannot be opened), 12 (it cannot be read) or 21 (it is not a valid V32 file).
Internal failures (out of memory, an invalid IOPort access) print `[ERROR]` on stderr and exit 4, 5, 7, 13, 14 or 15 (4 and 5 are also
the statuses above; 2 is also the status when `/dev/null` cannot be opened); they should not happen. Without `--batch` nothing about the interactive output changes
(scripts that filter the prompt and instruction lines keep working).

### Symbols

A name is accepted wherever a number is: `print`, `display`, `watch` (target and right
side), `expect`, `x`, `break` and `--dump`. A symbol is looked up as a data symbol,
then as a label of the loaded debug files, each as given and then as `global_NAME`
(the assembler's name for a C global), and last ignoring case.

  * Data symbols come from `NAME.asm.sym` (written by `v32cc -g`, with the size of each
    variable) and `NAME.vbin.sym` (`v32as -g`; read second, so its addresses win), or, when
    neither exists, from the `%define global_NAME ADDRESS` lines of `NAME.asm`, found next
    to the V32 file or as the debug files are (see [Debug Files](#debug-files)).
    `--symbol-file=FILE` names a `.asm.sym` file explicitly. `-n` turns them off.
  * `print counter` shows the word at the address `counter` stands for, with the
    name in the header: `counter(0x00000002): 0x00000096`; `[counter]` is the same;
    `[[ptr]]` follows a pointer; `&counter` is the address itself; `buf+2` and `buf-1`
    add a constant (one `+`/`-` constant is accepted).
  * `x/d buf` lists the words of a variable (the whole array by default),
    `x/D work 10` ten instructions of a function.
  * `watch [counter] == 6`, `watch/d [neg] < 0` and the watchpoint list name the
    variable (`counter`, `buf+2`) instead of an address.

### Waiting and checking

  * `run N` (alias `wait N`): continue for N frames. A breakpoint or watchpoint that
    triggers first stops it earlier; a `continue` afterwards is not limited.
  * `until "TEXT" [timeout N] [rows N]`: continue until the text console shows TEXT
    (anywhere in a row; `^` and `$` anchor to the start and end of a row), looking at
    the last N rows only when `rows` is given. TEXT is literal: `.`, `*`, `[`, `(`, `\`
    mean themselves, and `^` / `$` count only as the first / last character. With the
    prefix `regex:` it is a POSIX extended regular expression, tried on each row (so
    `until "regex:^(ok|done)$"`); an invalid one is reported once and never matches.
    `expect console` takes the same patterns. The screen is checked at the end of every
    frame and has to have changed since the command (so what is already there does not
    end the wait). Default timeout: 3600 frames.
  * `expect LOC OP VALUE` (as `watch`, evaluated now; `expect print R0 == 5` also
    works) and `expect console "TEXT" [rows N]`. A passing check is silent in batch mode.
  * `watch/d` (or `watch/D`) compares as signed 32-bit numbers: `watch/d [neg] < 0`.
    The list marks it `[signed]`. Plain `watch` stays unsigned.

### Console to a file

`console FILE` writes the text screen to FILE. `console --attrs[=fg|bg|all] [FILE]`
adds, after the text, `-- fg --` and `-- bg --` grids with the same rows and columns
as the text; every cell is the hex digit of the nearest ANSI colour (0 black, 1 red,
2 green, 3 yellow, 4 blue, 5 magenta, 6 cyan, 7 light gray, 8-F bright versions, F
white), `.` for a blank in the foreground grid. A test can check that a word is red.
`screenshot FILE` writes the pixels as PNG.

### Example

```
$ cat session.cmd
kbd attach 2
until "^MEM:\>$" rows 1 timeout 1500
run 60
kbd type "ver\n"
run 120
expect console "Vircon32 Disk Operating System"
console --attrs=fg screen.txt
quit
$ v32sim --batch --fast -B StandardBios.v32 --v32kbd dos.v32 < session.cmd; echo $?
```

## Tests

`tests/run_tests.sh TOOLCHAIN V32IO_PROJECT` builds the test cartridges with
the Vircon32 DevTools and runs: the v32dev suite through
`tests/v32sim_runner.sh` (a `dev_rom_runner` look-alike: 109 checks of storage
and serial devices, host crash and recovery, plain and unformatted cards, and the v32dev server scenarios: `V32DEV_SERVER`, `serial:stdio`, `serial:tcp`), the
v32kbd checks (commands, host input with escape sequences, typed characters,
event order), the disassembly round trip of float immediates, `load bios:`, and
card persistence when the simulator is killed with `kill -9`.

`tests/run_batch_tests.sh [TOOLCHAIN]` builds `tests/batch/prog.c` with `v32cc`, `v32as`
and `packrom` (from TOOLCHAIN or the PATH, with `StandardBios.v32` or `$V32BIOS`) and
checks the scripting features: symbols, `x`, `run`, `until`, `expect`, `quit N`, the exit
statuses, signed watch, `console FILE`/`--attrs`, `--profile-by=function`, and that the
interactive prompt is unchanged.

`tests/run_src_tests.sh [V32AS_DIR]` checks the source-level commands (54 checks) on
`tests/src/bench.asm`, assembly written the way `v32lua -g` writes it, with `v32as` only: the
cartridge is made by `tests/mkcart.py`, and the BIOS is `tests/gaps/bios.asm`.

`tests/run_stubbios_tests.sh` (`make test`; no toolchain; 27 checks, 28 with `STOCK=StandardBios.v32`, which adds the comparison of the machine state at the hand-over with `tools/v32sim-statediff.py`) checks the bundled StubBios: boot, errors and the `V32ERR` record.

`tests/run_kbd_sync_tests.sh` (`make test`; 22 checks, no toolchain: v32kbd delivery with a busy program, `--kbd-sync`, `--warn-halt`,
`--halt-status`, `regex:`) and `tests/run_cli_tests.sh` (also `make test`; 215 checks, no toolchain: the command line, the help
texts and the exit statuses) and `tests/run_v32dev_server_tests.sh` (also `make test`; 84 checks, no toolchain, no v32io: `V32DEV_SERVER`/`V32DEV_CHn`,
`serial:tcp`, SPEC parsing, `dev format` types).

`tests/run_turbo_tests.sh TOOLCHAIN` (stock `compile`, `assemble`, `packrom` and `StandardBios.v32` only; 47 checks) covers `--turbo`, `--turbo=report`
and `--gpu-eager`: equal results with and without turbo on a polling cartridge, nothing skipped when the loop stores, identical
screenshots deferred / eager / turbo, and the dropped-queue warning.

`tests/run_harness_tests.sh` (`V32TC`, `V32BIOS`, optionally `ORACLE` and `V32SRCMARK`) checks the scripts in `tools/` and their
agreement with the stock console logic: self-check pass/fail on both engines, symbols from a stock-compiler `.asm`,
`--frame-stats` against `v32prof`, gamepad replay against `v32peek`, source-level `bt` on a stock-compiled cartridge,
golden-screen sessions, `v32sim-peek.sh`, `v32sim-addrprof.py`, `locals` on C and Lua cartridges, `--input`, and the corpus
runner (109 checks in all with `ORACLE` and `V32IO` set; 2 more need `V32SRCMARK` and a GBtoV32 tree). `make oracle COMPUTERSOFTWARE=DIR` builds
the oracle tools.

`tests/run_gaps.sh TOOLS`, `run_romcheck.sh TOOLS`, `run_fuzz.sh TOOLS`, `run_clock.sh TOOLS` (the start-up clock in several time zones around daylight-saving changes) and `run_memcard.sh TOOLS` (memory cards and v32dev mailboxes) are the differential suites against the stock console logic
(TOOLS: the output directory of `tools/oracle/build.sh`; see `docs/V32SIMGAPS.md`), and `tests/run_stack_tests.sh TOOLCHAIN` checks the debug
stack (C, C++ and Lua, each at -O0, -O2 and -O3). `make check TC=DIR` runs every suite from one toolchain directory and prints one summary
line; a suite whose inputs are missing is reported as SKIP, never as a pass. The recipes are in [docs/TESTING.md](docs/TESTING.md).

## IOPORTS

All IOPorts exist and follow the DesktopEmulator implementation:

- **TIM**: date/time (leap years are handled; the start-up clock is the host's local time, as on the console, also across daylight-saving changes), frame/cycle counters
- **RNG, INP, CAR, MEM**: behave as expected
- **GPU**: `GPU_ClearColor`, `GPU_SelectedTexture`, `GPU_SelectedRegion`,
  `GPU_Command` (ClearScreen, DrawRegion, DrawRegionZoomed, DrawRegionRotated,
  DrawRegionRotozoomed), `GPU_MultiplyColor`, `GPU_ActiveBlending`,
  `GPU_DrawingPointX/Y`, `GPU_DrawingScaleX/Y`, `GPU_DrawingAngle`,
  `GPU_RegionMinX/MinY/MaxX/MaxY`, `GPU_RegionHotspotX/Y`, and
  `GPU_RemainingPixels` render into the framebuffer
- **SPU**: `SPU_GlobalVolume`, `SPU_SelectedSound`, `SPU_SoundLength`
  (read-only), `SPU_SoundPlayWithLoop`, `SPU_SoundLoopStart/End`,
  `SPU_SelectedChannel`, `SPU_ChannelState` (read-only),
  `SPU_ChannelAssignedSound`, `SPU_ChannelVolume`, `SPU_ChannelSpeed`,
  `SPU_ChannelLoopEnabled`, `SPU_ChannelPosition`, `SPU_Command`; channels
  advance 735 samples per frame, but nothing is mixed or played

All textures and sounds present in a V32 file are loaded; `inventory` lists
them. From the prompt, ports can be manipulated via `set` and inspected via
`print`/`display`.

## Known Limitations and Planned Features

- **SPU**: no live audio; `--audio=FILE` captures it
- **Rendering**: the software renderer's rasterization of rotated and scaled quads has not been compared with the OpenGL output
  (`docs/V32SIMGAPS.md` G14); `INT_MIN / -1` is host-undefined and differs from the console (G12); shift counts of 32 or more are host-undefined too but agree with the console on x86-64
- **Text console**: only BIOS-texture draws are captured, as characters; alpha, blinking and the guest's clear color are ignored, and
  text drawn with a program's own font is not captured. `until` and `expect console` match text, not colors
- **Symbols**: only variables with a numeric address (v32cc and v32lua globals) are data symbols; function-local variables and struct
  members are not symbols (locals have their own table, `locals`; a member is named only inside its variable's `type=`), and a `.asm.sym`
  entry without a size counts as one word
- Lua and C display modes (`-L`) are experimental. Locals (`locals`, V32DBG section 4) show scalars, arrays, structs by member name,
  globals with their `type=`, Lua values, Lua globals and closure upvalues; a struct member is named as `p.x` or `p.pos.y` (not `p->x`: the pointee type is not in the debug files),
  a member that is itself an aggregate is shown as raw words, nested Lua tables show only their address, and
  `print NAME` shows one word in hex whatever the `type=` says (`display NAME` follows the selected frame)
- `--heap` knows the heap of `v32lua` cartridges only (it needs `HEAP_START` from the cartridge's `.asm` or a symbol file; the BIOS frames are not shown), and `--expect-reach` takes code labels, not addresses or `FILE:LINE`
- The debug-file reader is hand-written (it could move onto flex)
- The default start is the BIOS (`0x10000004`), not the cartridge

See TODO.md for the open items.
