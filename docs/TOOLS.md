# Tools: which one answers which question

v32sim is the front end; everything else in `tools/` either prepares something for it or asks the stock console
logic the same question as a second opinion. Every tool is also usable alone.

## Two kinds of engine

| | v32sim (`bin/v32sim`) | the oracle tools (`tools/oracle`) |
|---|---|---|
| what runs | its own CPU, memory, GPU and SPU models | the DesktopEmulator's `ConsoleLogic`, compiled unchanged, video/audio stubbed |
| strength | interactive, scriptable (`--batch`), breakpoints, watchpoints, source-level debugging, keyboard, memory card + v32dev host, text console, screenshots | it **is** the reference: what the console does, quirks included |
| use it to | debug, drive typed sessions, run test suites, profile | decide who is right when v32sim and a program disagree; differential tests |

v32sim is verified against the oracle (`tests/run_gaps.sh`, `run_fuzz.sh`, `run_romcheck.sh`, and `run_harness_tests.sh` for
the harness). When a cartridge behaves differently in v32sim than on the real emulator, run it on `v32run` or `refrun`
first: if they agree with the emulator, it is a v32sim bug (see `docs/V32SIMGAPS.md`, then report it).

## I want to...

| question | tool |
|---|---|
| look up an option, an environment variable, a file or an exit status | [USAGE.md](USAGE.md), `man v32sim` |
| build a cartridge with debug files from C, C++, Lua or assembly (optionally optimized: `-O 2`) | `tools/v32mkcart.sh` ([V32DBG-STATUS.md](V32DBG-STATUS.md) for the stack) |
| check the whole debug stack (v32sim -> v32opt -> v32cc / v32c++ / v32lua -> v32as) | `tests/run_stack_tests.sh TOOLCHAIN_DIR` |
| run every v32sim suite from one toolchain directory | `make check TC=DIR` (`tools/v32sim-check.sh`: one summary line, SKIP for a suite whose inputs are missing) |
| step through it, set breakpoints, watch a variable | `v32sim cart.v32` (README "The Debugger", "Source-Level Debugging") |
| see the local variables of a frame | `locals` / `info locals` (needs `NAME.vbin.vars`: v32cc -g or v32lua -g, then v32as -g) |
| run a whole set of carts: which crash, trap, overrun | `tools/v32sim-corpus.py` (CSV, screenshots, `--input fixed` for fair load numbers) |
| know if a self-checking cartridge passes | `tools/v32sim-selfcheck.sh CART...` (`--oracle` for the stock core) |
| run it unattended and get an exit status | `v32sim --batch --fast -x --max-frames=N` ([TESTING.md](TESTING.md)) |
| read a variable / buffer after N frames | `tools/v32sim-peek.sh` (or `--dump=N@SYMBOL`); `v32peek` on the oracle |
| type at a shell/DOS/monitor and check the screen | `tools/v32sim-session.py` + `tools/v32sim-golden.sh`, or a hand-written `.cmd` ([TESTING.md](TESTING.md)) |
| replay gamepad / keyboard / mouse input from a script | `--input=A@40-44,...` (cart frames, V32_INPUT syntax), `tools/vprof2cmd.py` (v32prof scripts), `tools/v32io-script.py` (actions -> script), `kbd` and `mouse` commands |
| see CPU and GPU load per frame, p95, frames over budget | `--frame-stats=FILE` ([PROFILING.md](PROFILING.md)); `v32prof` on the oracle |
| how many draws / region switches per frame, which regions cost the pixels; did a change make it slower | `--frame-stats=FILE` columns and summary, `stats`, `stats expect`; `tools/v32sim-statdiff.py BEFORE.csv AFTER.csv` |
| is the machine state the same at this point in two runs (two builds, two BIOSes, before / after a change) | `save` in each run, then `tools/v32sim-statediff.py A.sav B.sav` (section by section: registers, ports, RAM, GPU regions, framebuffer, SPU...; `--ignore`, `--ignore-port`, `--ram-range`; exit 0 same, 1 differ) |
| run a cartridge with no ComputerSoftware install, or read a hardware error without `-x` | the bundled `bios/StubBios.v32` (the default when no `-B`, `$V32BIOS` or StandardBios; `bios/README.md`) |
| find the hot functions | `--profile-by=function --profile-top=N`; `tools/v32sim-addrprof.py` across kernel / BIOS / loaded modules |
| profile an OS: kernel plus programs swapped into a window | `tools/oracle` `sysprof` |
| screenshot at chosen frames | `screenshot FILE` (PNG) in a session; `--screenshot-at=FRAMES` (PNG, with `screengrid` / `highlight` extras) from a run; `v32shot` (PPM, the stock core's quads) on the oracle |
| trace the traps of a translated cartridge | `--v32trace=PREFIX` (`docs/V32TRACE-SPEC.md`, 2.1); replay a hit with `--input` and its `input=`, a session with `--input=@PREFIX.trace.txt` |
| serve a v32dev disk / serial port from inside v32sim (no host process) | `--v32dev-host=1=storage:disk.img` (README), `tests/native_host_test.py` |
| test v32dev / a host disk against the real `v32dev.py serve` | `tests/run_tests.sh`, `tests/v32sim_runner.sh` (a `dev_rom_runner` look-alike) |
| build v32sim without flex/bison | `tools/build-nogen.sh` |
| build the oracle tools | `tools/oracle/build.sh COMPUTERSOFTWARE [OUT]` |

## The oracle tools

All take a BIOS and a cartridge and run the console logic headless. Built by `tools/oracle/build.sh` (g++ with C++17;
nothing else: no SDL, OpenGL or OpenAL).

| tool | from | does |
|---|---|---|
| `v32orun PROG.vbin [options]` / `v32orun --bios B --cart C [options]` | v32sim; v32lua's `v32run`, v32bench, v32cc's `vrun` | **the** headless runner: bare `.vbin` on logging stand-ins (`-g` GPU log, `-s` SPU log, `-d/-D` dump globals, `-p` pad script, `-t` traps, `-B` BP watch, `-P` profile, `-b` per-frame cycles, `--cfi=arm`, `--spu-state`), or a real BIOS + cartridge with the real GPU/SPU (same options), or `--as-bios PROG.vbin`; `gpu_dropped` in the STATUS line; `--heap` (needs `-a PROG.asm`: a `HEAP F<n> ptr= used= peak=[ free= blocks=]` line per frame (also with `-q`), with the `--gc arena` marks, and `HEAP PEAK` / `HEAP END` at exit; the same format as v32sim `--heap`, whose frame numbers are the console's, BIOS frames included, where bare mode counts from 0; `used` is the heap top and counts free-listed blocks, `free=` is how much is reusable); `--expect-reach LABEL[,LABEL]` (end with `STATUS EXPECTED`, exit 0, when a label of `PROG.vbin.debug` (or `--debug FILE`, and the `F` lines of `PROG.vbin.sym`) is reached; otherwise `EXPECT MISSED`, exit 1: for tests that must hit `__oom_handler`, `__arena_err_*`); `-D` shows v32lua closures (`CANON x closure 0xREC code=0x.. nupvals=N`). Options: header of `tools/oracle/orun.cpp` |
| `refrun BIOS CART FRAMES [--date Y,D] [--time S] [--dump N@HEXADDR]` | v32sim `tests/ref` | `v32orun --compat=refrun`: run, print RAM words; the oracle of the differential tests |
| `v32run BIOS CART CARD\|- ADDRESS [FRAMES]` | v32cxx | `--compat=v32run`: run to HLT, print one RAM word and `halted=`; the oracle's `test_errors` check |
| `vrun --bios B --cart C [--memc F] [--keys S] [-f N] [-d N] [-a ADDR]` / `vrun PROG.vbin` | v32cc | `--compat=vrun`: RAM words and `STATUS halted\|timeout`; `.vbin` run as the BIOS |
| `v32prof BIOS CART CART.vbin.debug SCRIPT [heavy%] [csv]` | v32cxx | per-frame CPU/GPU load by script segment; cycles per function (all frames and heavy frames); scripted input |
| `v32shot BIOS CART SCRIPT PREFIX FRAME...` | v32cxx | PPM screenshots at chosen frames (counted from power-on), scripted input; gamepad 0 connected by default, `V32_FIXED_TIME` / `--fixed-time` honoured, frames after a CPU halt written from the frozen screen (stderr says so) |
| `v32gpureplay GPU.trace [--spu SPU.trace]` | v32sim | replay a `--gpu-trace` / `--spu-trace` on the stock GPU / SPU logic, time it ([TRACE-FORMAT.md](TRACE-FORMAT.md)) |
| `v32peek BIOS CART SCRIPT FRAME ADDR COUNT...` | v32cxx | CPU state and RAM words at a frame, scripted input |
| `v32trace-ref BIOS CART SCRIPT FRAMES OUTDIR [--norestart]` | new | the DesktopEmulator V32TRACE recorder, headless (built only from a ConsoleLogic patched with GBtoV32's `emulator-v32trace.patch`); script lines may also be `FRAME mark NOTE` |
| `sysprof BIOS CART KERNEL.map CART.asm FRAMES PROG.x:PROG.sym...` | v32nix | whole-system profile: BIOS, kernel and every user program resident in the swapped window, self and inclusive time |

The input script of `v32prof`, `v32shot` and `v32peek` is frame-stamped (`320 press 1 left`, `end`); its format is in
the header of `tools/oracle/orun.cpp` (`v32prof` and `v32peek` are `v32orun --compat=prof|peek`). `tools/vprof2cmd.py` turns the same script into v32sim commands.

The other projects keep no runner of their own: v32cc's `make vrun` and v32lua's `runlua`, `trap`, `unittest.py` and the Windows
`scripts/testing_harness` call `v32orun` (v32lua's `v32bench` is its `-b`). They find it through `$V32SIM_HOME/tools/oracle/bin`.
`v32prof`, `v32shot`, `v32peek` and `v32gpureplay` are `v32orun --compat=prof|shot|peek|gpureplay` (wrappers of those names are built).
Short cards for every tool of the ecosystem, for agents: `docs/agents/`.

## Debug information (who writes what)

| file | written by | read by v32sim for |
|---|---|---|
| `NAME.asm.sym` | `v32cc -g` | data symbols with sizes: `print counter`, `x/d buf`, `watch [n]`, `--dump=1@n` |
| `NAME.vbin.debug` | `v32as -g` (or the stock `assemble -g program`) | labels, `break FILE:LINE`, `bt`, `--source` |
| `NAME.vbin.vars` | `v32as -g` from the `;@var` lines of `v32cc -g` / `v32lua -g` (also via `v32c++ -g`; `v32opt` rewrites `loc=` and marks dead variables `optimized-out`) | `locals`, and locals in `print`/`x`/`watch`/`expect` |
| `;@src FILE:LINE` lines in the `.asm` | `v32cc -g`, `v32lua -g`; for stock-compiler output `v32opt/scripts/v32srcmark.py` | the source-level modes |

The stock `compile` / `assemble` write no enhanced debug info on their own. With the stock chain v32sim still finds data
globals through the `%define global_NAME ADDRESS` lines the compiler writes into `NAME.asm`.

## Left in their own projects (and why)

Tools that were looked at when the testing and debugging tools were consolidated here (2026-11-03) and stay where they are.

| item | where | reason |
|---|---|---|
| `v32srcmark.py`, `v32prof.py` (line profile for `v32opt --profile`) | v32opt `scripts/` | belong to the optimizer; v32sim documents and calls them (`v32mkcart.sh --srcmark`). `v32prof.py` is a consumer of `--profile-out` |
| `v32sym.py` (nm-style listing with final addresses), `cartrun.py`, `nixcheck.py`, `vrun.cpp` | v32cc `tools/` | compiler-chain tools. `vrun` and `cartrun.py` duplicate `v32run` (see below) |
| `gapcheck.sh`, `asmcheck.sh`, `inventory.sh`, `stagemeasure/` | v32nix `tools/` | test the compilers / assembler, not the simulator |
| `tests/sim/*.cmd`, `tools/simtest.sh` | v32nix | v32nix-specific scripts; they are the best worked examples of command scripts and are cited from TESTING.md |
| `tests/dev.py`, `bios/tests/hostdisk.py` | V32DOS | DOS-specific; since V32DOS 20261123-dev they use v32sim's native host (`--v32dev-host`, `dev detach/attach/swap`) instead of `v32dev.py serve` |
| `tests/*sample.*`, `check.sh` compile half, `AGENTS.md` language rules | v32cxx | transpiler tests and guidance |
| `tests/measure_machine.c` | v32nix | measures `MOVS` at 1 cycle/word; v32sim already matches (V32SIMGAPS), but it would make a good differential case in `tests/gaps` |
