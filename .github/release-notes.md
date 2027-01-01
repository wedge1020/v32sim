**v32sim** is a headless Vircon32 simulator with an interactive single-step debugger, written in C. It runs a cartridge and BIOS the way the stock console does (the CPU, timer, RNG, memory bus, error timing and GPU port behaviour are checked against the DesktopEmulator's own logic), and gives you far more to look at while it runs: registers, memory, watchpoints, source lines, frame statistics and traces. It is the debugging companion to the rest of the Vircon32 toolchain (v32cc, v32c++, v32lua, v32io).

## Highlights

- **Headless and interactive.** Run a cartridge unattended, or drop to a prompt to step, break, inspect and change the machine. Watchpoints on registers, IOPorts and memory words, a live assembler (`asm`), `ignore`, and save/restore of the whole machine state.
- **Source-level debugging for C, C++ and Lua.** `step`/`next`/`finish`/`until` by source line, `break FILE:LINE`, `list`, and `bt` with function names; V32DBG `locals` show the variables of the selected frame with their types and values (from the `.vars` files `v32as -g` writes).
- **Scripting and batch mode.** `--batch` with symbols wherever a number is accepted, `run N`, `until "TEXT"`, `expect`, `quit N` and defined exit statuses, console capture, and profiles by function: made for tests and CI.
- **Screenshots, statistics and traces.** `screenshot` writes a PNG (no library needed); `--frame-stats` gives per-frame CPU and GPU load as CSV with mean / p95 / max; profiling, GPU and SPU traces; the V32TRACE recorder; scripted gamepad input by cartridge frame (`--input`); the program's sound as a WAV file (`--audio`).
- **Repeatable runs.** The same float results on every system, and `--fixed-rng` for programs that seed the random numbers from the clock. `--dirty-ram` fills RAM with junk before the cartridge starts, to find variables that are never set.
- **v32io keyboard and mouse.** A `v32kbd` and a `v32mouse` on any gamepad port, driven from the prompt or from a terminal, pipe, FIFO or file.
- **Memory card and v32dev.** The memory card file is kept current every frame; a card formatted for v32dev talks to a real `v32dev.py serve` host process.
- **Compressed cartridges, a trial.** The companion tool `v32pack` makes a large cartridge much smaller, without loss or with QOA or Ogg Vorbis for long sounds. This is an unofficial extension that v32sim and v32emu read; the stock emulator needs the ordinary cartridge, so keep it (after lossless packing `v32pack unpack` gives it back, byte for byte). See [PACKED-ROM.md](https://github.com/wedge1020/v32sim/blob/main/docs/PACKED-ROM.md).
- **A library too.** `make core` builds the console, its devices and the debugger as libraries for other programs. The v32emu emulator is made of them.
- **Turbo mode.** `--turbo` for speed when you do not need a faithful frame-by-frame GPU.
- **Bundled BIOS.** `StubBios.v32` has StandardBios's texture and sound but no logo: cartridges start at frame 2 and run with no ComputerSoftware install and no `-B`. A hardware error is written in RAM and on the text console (`V32ERR`).
- **Oracle tools and a tools folder.** Helper scripts and the stock-console ("oracle") comparison tools that other Vircon32 projects use to test, debug and profile their programs.
- **Documented.** The README, the command-line reference (`docs/USAGE.md`) and the `v32sim(1)` manual page in English, Spanish and French.

## Downloads

Pick the zip for your system: `v32sim-@VERSION@-<os>-<arch>.zip`.

| System | Architectures |
| --- | --- |
| Linux | x86_64, arm64, armv7 and armv8 (Raspberry Pi) |
| macOS | x86_64 (Intel), arm64 (Apple silicon), once they are built: GitHub does not always have a Mac free |
| OpenBSD 7.9, Haiku R1/beta6 | included when their (optional) builds succeeded |

Windows (x86_64) is experimental: when its build succeeded, `v32sim-@VERSION@-windows-x86_64.zip` holds `v32sim.exe` built in MSYS2's POSIX environment, with the MSYS runtime DLLs beside it (keep them together). On Windows on ARM it runs under emulation.

Each zip unpacks straight into your `v32tools` folder (`/usr/local/Vircon32/v32tools`) and holds `v32sim`, `v32pack`, the bundled BIOS (`StubBios.v32`), the README, user manual and manual page in English, Spanish and French under `docs/v32sim/`, the helper scripts in `tools/v32sim/` (they find `v32sim` through `$V32SIM` or your `PATH`) and the LICENSE. Check a download against `SHA256SUMS.txt`.

**Runtime requirements.** GNU readline is linked dynamically: on Debian/Ubuntu install `libreadline8`, on Fedora `readline`, and on macOS `brew install readline` (the system libedit is not used). Some tools in `tools/` need `python3`; running source-level and cartridge tests needs the Vircon32 DevTools.

## What's new since 20261207-release

**New**

- **`--audio=FILE`**: the sound of a run as a WAV file, mixed as the console mixes it.
- **`--fixed-rng[=N]`**: the same random numbers in every run, also for programs that take their seed from the clock.
- **`--dirty-ram[=WORD|random]`**: RAM full of junk when the cartridge starts, as a BIOS with variables of its own may leave it.
- **`v32pack`** and compressed cartridges (see Highlights). Packing with Vorbis needs `oggenc`, or an `ffmpeg` with libvorbis; playing does not.
- **`Ctrl-\` in `--tty`** switches between real time and as fast as possible.
- **V32TRACE**: `--v32trace-continue` goes on past a trap; the report lists every run of dropped frames (2.4) and has `V32_INPUT_READS` (2.5).
- **The console, the devices and the debugger as libraries** (`make core`).
- `make NO_READLINE=1` builds without GNU readline.

**Changed**

- **Faster, with far less memory**: RAM takes 16 MB instead of 96. In two games measured, `--fast` runs took 2.5 and 6 times less time.
- **`--v32kbd` without a port now means gamepad 3 (port 2), and `--v32mouse` gamepad 4 (port 3)**, as in the other v32 tools. They were on gamepads 1 and 2. A script that relied on that needs `--v32kbd=0` or `--v32mouse=1`.
- **Float results are the same on every system.** `--host-math` leaves them to the computer, as before.

**Fixed**

- With `-r`, a `-C` command file ran all its lines at the start, so a `break` or `x` after `run N` acted at frame 0.
- `--dump` can be given more than once.
- A cartridge with a large `.debug` file took many seconds to start.
- `--turbo` screenshots of a program that never clears the screen could lack part of the picture.
- Runs in real time were too slow on macOS.
- A saved state could not be restored after `unload` and `load` of the same cartridge.

See [CHANGELOG.md](https://github.com/wedge1020/v32sim/blob/main/CHANGELOG.md) for the full history.

## Quick start

```sh
v32sim --help
v32sim -B StandardBios.v32 cart.v32  # interactive prompt
man -l docs/v32sim/v32sim.1          # the manual page
```

See the [README](https://github.com/wedge1020/v32sim#readme) for the full feature list, the command reference and the known limitations. Bug reports and feature requests are welcome in the issues.
