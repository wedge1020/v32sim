// *****************************************************************************
//  tools/oracle/orun.cpp -- v32orun: the one headless runner on the stock Vircon32 console logic
//
//  It replaces the separate runners the projects had grown: v32sim's refrun and v32run (from v32c++),
//  v32cc's vrun, and v32lua's tools/headless/v32run. The CPU, memory, buses, timer and RNG are the
//  DesktopEmulator's own ConsoleLogic (V32Console), compiled unchanged except for one switch (CFI, below).
//
//  Two ways to run:
//
//    v32orun [options] PROG.vbin               BARE: PROG.vbin (`assemble -b`) is the cartridge program, on a
//                                              console with logging stand-ins for the GPU, SPU, gamepad,
//                                              cartridge and memory card (nothing is drawn or played) and a
//                                              BIOS of HLTs, so a hardware error ends the run with HWERROR.
//                                              This is what v32lua's audits use.
//    v32orun [options] --bios B --cart C       CONSOLE: the real BIOS and cartridge, the real GPU/SPU/gamepad/
//                                              cartridge/memory-card controllers. -g/-s/-B/-t/-P work too.
//    v32orun [options] --as-bios PROG.vbin     PROG.vbin as the BIOS program (v32cc's `vrun prog.vbin`), real devices
//
//  Options (the v32lua runner's, unchanged, plus the console ones):
//    -f N        frames to run (default 10; 600 with --bios/--cart)       -c N   cycle cap
//    -g / -s     log GPU commands (with the computed screen rectangle) / SPU port writes
//    -d a,b / -D dump globals at exit (needs -a prog.asm); -D = all, with RAW/ESTR/CANON lines (v32lua values)
//    -a FILE     the .asm to read `%define NAME 0xADDR` symbols from; also v32cc's `%define global_NAME N` (N decimal),
//                which -d finds as global_NAME or NAME (a static: NAME_sN). -d shows the first word only
//    -p "F:Btn=1;F:Btn=-1,..."   gamepad 0 script (Left Right Up Down Start A B X Y L R, Conn); --keys "10:A 14: 20:^>"
//    -t A,B      trap at hex addresses: print the trail and the call stack       -B   BP watch (RET with BP != at CALL)
//    -P FILE [F] per-address cycle profile (tools/v32sim-addrprof.py, v32lua's profile.py)
//    -m ADDR,N   dump N words of memory at exit (ADDR in hex: 0 RAM, 0x10000000 BIOS, 0x20000000 cartridge,
//                0x30000000 memory card; bare mode's BIOS is 16 HLT words)
//    -G   (bare) start as after the BIOS: dirty RAM and registers
//    -b          per-frame cycle counts: "FC <frame> <cycles> <overrun 0/1>" (what v32lua's v32bench printed)
//    -q          no per-frame overrun lines (the HEAP lines stay)  --memc FILE   memory card file (console mode; made if missing)
//    --date Y,D --time S   set the clock    --cfi=x86|arm --cfi-log --spu-state --no-memcard --fixed-time --trail=N
//    --audio=FILE  (CONSOLE mode) the console's sound output, raw 16-bit stereo, 735 samples a frame
//    (--no-memcard matters in BARE mode only, where the stand-in card is otherwise present: the card's memory then faults, as on
//     the console without one. In CONSOLE mode there is no card unless --memc FILE is given; with --as-bios there is never one.)
//                                           (the environment variables V32_CFI, V32_CFI_LOG, V32_SPU_STATE,
//                                           V32_NO_MEMCARD, V32_FIXED_TIME and V32_TRAIL do the same)
//    --heap      (needs -a PROG.asm) the heap of a v32lua cart, from the program's `%define`s HEAP_POINTER (RAM word; 0 if
//                undefined), HEAP_START and, for a cart built with `v32lua --gc arena`, ARENA_FLOOR, ARENA_PIN_TOP, ARENA_DEPTH,
//                ARENA_STACK (and ARENA_MAX_DEPTH, default 16); and, for a v32lua that frees outgrown blocks, FREE_MASK and
//                FREE_BINS (bin k = the word FREE_BINS+k holds blocks of 2^k..2^(k+1)-1 words; a block's word 0 is the next
//                block, word 1 its size; bit k of FREE_MASK is set while bin k is not empty). The same format as v32sim --heap
//                (the frame numbers differ: here the bare mode counts from 0, v32sim's are the console's, BIOS frames included).
//                One line at the end of every frame (also with -q):
//                  HEAP F<frame> ptr=0x%08X used=<ptr-HEAP_START> peak=<peak used so far>[ free=N blocks=N][ floor=0x%08X pin=0x%08X depth=N stack=0x%08X,0x%08X|-]
//                `used` is the heap top and counts the blocks on the free lists; free= is the words on them, blocks= their
//                number (so used - free is the live memory; `free=? blocks=?` if a list is corrupt; absent without the
//                symbols). The arena part appears with the arena symbols: the first depth marks, oldest first, `-` if none.
//                Without HEAP_START (a warning on stderr) the lines carry ptr only (no used / peak).
//                The peak is of HEAP_POINTER sampled on every cycle, so an allocation that peaks and is released inside a
//                frame still counts. At exit (after STATUS and REGS):
//                  HEAP PEAK used=N ptr=0x%08X frame=F        (F = the first frame that reached the peak)
//                  HEAP END ptr=0x%08X used=N peak=N[ free=N blocks=N] frame=F[ floor=.. pin=.. depth=.. stack=..]
//                It only reads RAM: the machine ends in the same state with and without it.
//    --expect-reach L[,L...]   end the run, successfully, when execution reaches the address of any of these labels (from
//                the program's .vbin.debug, lines `0xADDR,file,line,label`; v32as -g's debug file names only the functions, so the
//                `F` lines of PROG.vbin.sym, which has every global label, are read too, and __function_NAME also finds NAME): prints
//                  EXPECT REACHED <label> frame=N ip=0x%08X
//                then `STATUS EXPECTED ...`, exit 0. The test comes BEFORE -t traps (the same address may be in both).
//                Any other end of the run (frames exhausted, HALT, HWERROR, a trap) prints, after STATUS / REGS,
//                  EXPECT MISSED <labels>
//                and exits 1. An unknown label is a usage error (exit 2). The -d / -D dump and --heap lines still print.
//                Typical labels of a v32lua cart: __oom_handler __arena_err_escape __arena_err_mark __arena_err_depth.
//    --debug FILE   the .debug file for --expect-reach (default: PROG.vbin + ".debug"; required in console mode)
//    --compat=refrun|v32run|vrun|peek|prof|shot|gpureplay   the command line and output of the old tool of that name (the wrappers
//                                  tools/oracle/bin/{refrun,v32run,vrun,v32peek,v32prof,v32shot} are this)
//
//  v32prof and v32peek (v32c++'s tools) are --compat=prof / --compat=peek, with their command lines and output:
//    v32prof BIOS CART CART.vbin.debug SCRIPT [heavy%=85] [csv]    v32peek BIOS CART SCRIPT FRAME ADDRESS COUNT [...]
//    v32shot BIOS CART SCRIPT OUT_PREFIX FRAME [FRAME...]   (PPM screenshots with a software rasterizer of the console's quads)
//    v32shot frames count from power-on (BIOS frames included). Gamepad 0 is connected from the start, as with v32orun -p (a script line
//    "0 connect 0 0" unplugs it); V32_FIXED_TIME or --fixed-time (anywhere on the command line) starts the clock at the fixed
//    date/time of the other modes. If the CPU halts (HLT, BIOS error screen) the screen stays frozen: the later frames asked for are
//    still written, from that screen, and stderr says so ("the CPU halted at frame N; the K later frame(s) ... frozen screen"); exit 0.
//  SCRIPT, one command per line (# comments): "<frame> connect <port> <0|1>", "<frame> press|release|tap <port> <control>"
//  (left right up down start a b x y l r), "<frame> segment <name>" and "<frame> end" (v32prof). tools/vprof2cmd.py turns
//  the same script into v32sim commands.
//
//  Output: GPU/SPU lines "F<frame> GPU ..." / "F<frame> SPU ...", then
//    STATUS <FRAMES_EXHAUSTED|HALT|TRAPPED|CYCLE_LIMIT|HWERROR ...> frames= cycles= ip= overruns= gpu_dropped=
//    REGS R0=.. R15=..
//  gpu_dropped counts the draws the real GPU skipped for lack of its per-frame pixel budget (9 screens): in
//  bare mode from a model of that rule, in console mode from the real GPU's own counter.
//
//  CFI of a NaN or out-of-range float is undefined in the emulator's C++ and host-dependent (0x80000000 on
//  x86-64; 0 or saturated on ARM64). v32orun is built with a patched copy of V32CPUProcessors.cpp (build.sh)
//  that asks cfi_hook(): --cfi=arm picks the ARM behaviour, --cfi-log reports every such conversion.
//
//  -D / -d print a v32lua closure (a function value with bit 21 set) as `closure@0xREC(code=0x.. nupvals=N)` and, in the
//  CANON lines, `CANON NAME closure 0xREC code=0xXXXXXXXX nupvals=N` (`CANON NAME function` stays for ROM functions);
//  the record, at RAM word (payload & 0x1FFFFF) << 1, is [code, nupvals, cell pointers...]; outside RAM: `<bad record>`.
//
//  Exit status: 0 normally, 1 --expect-reach missed, 2 usage/file errors, 3 when the console logic reports an exception.
// *****************************************************************************
#include "V32Console.hpp"
#include "ExternalInterfaces.hpp"
#include "../../VirconDefinitions/Constants.hpp"
#include "../../VirconDefinitions/DataStructures.hpp"
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "portable.h"            // v32_fopen_out, v32_mkparents: output files get their missing folders
using namespace std;
using namespace V32;

static int  g_frame = 0;
static int  g_overruns = 0;

// ---- the GPU's per-frame pixel budget, as the real one counts it (V32GPU.cpp) -------------------------------------
// every draw costs its full (scaled) region size, capped at the screen, x1.15 when scaled and +0.25 when rotated,
// on screen or not; a clear costs half a screen. Once spent, that draw and every later one in the frame is dropped.
static const long g_gpu_capacity = 9L * 640 * 360;
static long g_gpu_rem = g_gpu_capacity;
static int  g_gpu_dropped = 0, g_gpu_drop_frames = 0, g_gpu_last_drop = -1, g_gpu_first_drop = -1;
static bool g_log_gpu = false, g_log_spu = false;

static void note_drop()
{
    g_gpu_dropped++;
    if (g_gpu_last_drop != g_frame) { g_gpu_drop_frames++; g_gpu_last_drop = g_frame; }
    if (g_gpu_first_drop < 0) g_gpu_first_drop = g_frame;
}

// ---- CFI (called from the patched V32CPUProcessors.cpp) ------------------------------------------------------------
static int g_cfi_arm = 0, g_cfi_log = 0;
int32_t v32orun_cfi(float f, int32_t ip)
{
    bool bad = std::isnan(f) || f >= 2147483648.0f || f < -2147483648.0f;
    if (!bad) return (int32_t) f;
    if (g_cfi_log) {
        V32Word w; w.AsFloat = f;
        printf("CFI-UB F%d ip=%08X in=%08X\n", g_frame, (uint32_t)(ip - 1), w.AsBinary);
    }
    if (!g_cfi_arm) return INT32_MIN;
    if (std::isnan(f)) return 0;
    return f > 0 ? INT32_MAX : INT32_MIN;
}

// ---- v32lua value formatting for the -d / -D dumps ------------------------------------------------------------------
static bool g_ram_read(uint32_t addr, V32Word& w);       // defined after `con`
// v32lua closure: function tag with bit 21 set; record [code, nupvals, cells...] at RAM word (payload & 0x1FFFFF) << 1
static bool is_closure(uint32_t u) { return (u & 0xFFE00000u) == 0x7FA00000u; }
static bool closure_rec(uint32_t u, uint32_t& rec, uint32_t& code, uint32_t& nup)
{
    rec = (u & 0x1FFFFFu) << 1;
    V32Word c, n;
    if (!g_ram_read(rec, c) || !g_ram_read(rec + 1, n)) return false;
    code = c.AsBinary; nup = n.AsBinary;
    return true;
}
static string fmtword(V32Word w)
{
    char b[128];
    uint32_t u = w.AsBinary;
    if (u == 0xFFC00000u) return "nil";
    if (u == 0xFFC00001u) return "false";
    if (u == 0xFFC00002u) return "true";
    if ((u & 0xFFC00000u) == 0x7FC00000u) { snprintf(b, sizeof b, "romstr@%X", u & 0x3FFFFF); return b; }
    if ((u & 0xFFC00000u) == 0xFF800000u) { snprintf(b, sizeof b, "table@%X", u & 0x3FFFFF); return b; }
    if ((u & 0xFFC00000u) == 0xFFC00000u) { snprintf(b, sizeof b, "ramstr@%X", u & 0x3FFFFF); return b; }
    if (is_closure(u)) {
        uint32_t rec, code, nup;
        if (closure_rec(u, rec, code, nup)) snprintf(b, sizeof b, "closure@0x%X(code=0x%08X nupvals=%u)", rec, code, nup);
        else snprintf(b, sizeof b, "closure@0x%X<bad record>", (u & 0x1FFFFFu) << 1);
        return b;
    }
    if ((u & 0xFFC00000u) == 0x7F800000u && u != 0x7F800000u) { snprintf(b, sizeof b, "func@%X", u & 0x3FFFFF); return b; }
    snprintf(b, sizeof b, "%.9g", w.AsFloat);
    return b;
}

// ---- logging GPU: stand-in (bare) or proxy of the real GPU (console) ---------------------------------------------
struct LogGPU : VirconControlInterface {
    V32GPU* inner = nullptr;                 // console mode: forward to the real GPU and read its registers back
    int32_t P[18] = {0};
    struct R { int32_t v[6]; };
    map<long, R> regions;
    LogGPU() { P[3] = (int32_t)0xFFFFFFFF; P[4] = 0x20; float one = 1.0f; memcpy(&P[9], &one, 4); memcpy(&P[10], &one, 4); }
    long key() { return (long)P[5] * 100000 + P[6]; }
    // register value as the log shows it
    int32_t reg(int p) {
        if (inner) { V32Word w; w.AsInteger = 0; inner->ReadPort(p, w); return w.AsInteger; }
        return p >= 12 ? regions[key()].v[p - 12] : P[p];
    }
    bool ReadPort(int32_t p, V32Word& r) override {
        if (inner) return inner->ReadPort(p, r);
        if (p > 17) return false;
        if (p == 1) { r.AsInteger = (int32_t) g_gpu_rem; return true; }
        if (p >= 12) { r.AsInteger = regions[key()].v[p - 12]; return true; }
        r.AsInteger = P[p]; return true;
    }
    bool WritePort(int32_t p, V32Word v) override {
        bool isdraw = (p == 0 && v.AsInteger >= 0x10 && v.AsInteger <= 0x14);
        bool dropped = false;
        if (inner) {
            long before = inner->RemainingPixels;
            if (!inner->WritePort(p, v)) return false;
            if (isdraw) dropped = before < 0 || inner->RemainingPixels < 0;
        } else {
            if (p > 17 || p == 1) return false;
            if (p >= 12) {
                R& rg = regions[key()]; rg.v[p - 12] = v.AsInteger;
                // real HW clamps: Min/Max to 0..TextureSize-1, hotspot to -1024..2047
                if (p < 16) { if (rg.v[p-12] < 0) rg.v[p-12] = 0; if (rg.v[p-12] > 1023) rg.v[p-12] = 1023; }
                return true;
            }
            if (p == 0) {
                long need = -1;
                if (v.AsInteger == 0x10) need = 640L * 360 / 2;
                else if (isdraw) {
                    R& rg = regions[key()];
                    V32Word zx, zy; zx.AsInteger = P[9]; zy.AsInteger = P[10];
                    bool zoom = (v.AsInteger == 0x12 || v.AsInteger == 0x14), rot = (v.AsInteger == 0x13 || v.AsInteger == 0x14);
                    float rw = abs(rg.v[2] - rg.v[0]) + 1, rh = abs(rg.v[3] - rg.v[1]) + 1;
                    if (zoom) { rw *= fabsf(zx.AsFloat); rh *= fabsf(zy.AsFloat); }
                    float cf = 1 + (zoom ? 0.15f : 0) + (rot ? 0.25f : 0);
                    need = (long)(int32_t)(cf * min((int)rw, 640) * min((int)rh, 360));
                }
                if (need >= 0) {
                    if (g_gpu_rem < 0) dropped = true;
                    else { g_gpu_rem -= need; if (g_gpu_rem < 0) { g_gpu_rem = -1; dropped = true; } }
                }
            } else P[p] = v.AsInteger;
        }
        if (dropped) note_drop();
        if (p != 0 || !g_log_gpu) return true;
        V32Word sx, sy, an; sx.AsInteger = reg(9); sy.AsInteger = reg(10); an.AsInteger = reg(11);
        const char* n = "?";
        switch (v.AsInteger) {
            case 0x10: n = "ClearScreen"; break; case 0x11: n = "DrawRegion"; break;
            case 0x12: n = "DrawZoomed"; break;  case 0x13: n = "DrawRotated"; break;
            case 0x14: n = "DrawRotozoomed"; break;
        }
        if (v.AsInteger == 0x10)
            printf("F%d GPU%s %s color=%08X\n", g_frame, dropped ? "-DROPPED" : "", n, (uint32_t)reg(2));
        else {
            int32_t rv[6]; for (int k = 0; k < 6; k++) rv[k] = reg(12 + k);
            bool zoom = (v.AsInteger == 0x12 || v.AsInteger == 0x14);
            float fx = zoom ? sx.AsFloat : 1.0f, fy = zoom ? sy.AsFloat : 1.0f;
            float x0 = reg(7) + fx * (rv[0] - rv[4]);
            float y0 = reg(8) + fy * (rv[1] - rv[5]);
            float w = fx * (rv[2] - rv[0] + 1), h = fy * (rv[3] - rv[1] + 1);
            if (w < 0) { x0 += w; w = -w; }
            if (h < 0) { y0 += h; h = -h; }
            printf("F%d GPU%s %s tex=%d reg=%d pt=(%d,%d) sx=%g sy=%g ang=%g mul=%08X blend=%X src=(%d,%d)-(%d,%d) hot=(%d,%d) SCREEN=(%.2f,%.2f %.2fx%.2f)\n",
                   g_frame, dropped ? "-DROPPED" : "", n, reg(5), reg(6), reg(7), reg(8), sx.AsFloat, sy.AsFloat, an.AsFloat,
                   (uint32_t)reg(3), reg(4), rv[0], rv[1], rv[2], rv[3], rv[4], rv[5], x0, y0, w, h);
        }
        return true;
    }
};

// ---- logging SPU: stand-in (bare) or proxy of the real SPU (console) ----------------------------------------------
struct LogSPU : VirconControlInterface {
    V32SPU* inner = nullptr;
    int32_t P[14] = {0};
    // --spu-state (bare mode): model each of the 16 channels' state and assigned sound, so ChannelState /
    // ChannelAssignedSound read back what the SELECTED channel was given. Sounds never run out. Off by default:
    // the port is then a plain latch and the logs of existing runs don't change.
    bool model = false;
    int32_t chState[16], chSound[16];
    LogSPU() { for (int i = 0; i < 16; i++) { chState[i] = 0x40; chSound[i] = 0; } }
    bool ReadPort(int32_t p, V32Word& r) override {
        if (inner) return inner->ReadPort(p, r);
        if (p > 13) return false;
        if (model && (p == 8 || p == 9)) { int c = P[3] & 15; r.AsInteger = (p == 8) ? chState[c] : chSound[c]; return true; }
        r.AsInteger = P[p]; return true;
    }
    void command(int32_t cmd) {
        int c = P[3] & 15;
        switch (cmd) {
            case 0x30: chState[c] = 0x42; break;
            case 0x31: if (chState[c] == 0x42) chState[c] = 0x41; break;
            case 0x32: chState[c] = 0x40; break;
            case 0x33: for (int i = 0; i < 16; i++) if (chState[i] == 0x42) chState[i] = 0x41; break;
            case 0x34: for (int i = 0; i < 16; i++) if (chState[i] == 0x41) chState[i] = 0x42; break;
            case 0x35: for (int i = 0; i < 16; i++) chState[i] = 0x40; break;
        }
    }
    bool WritePort(int32_t p, V32Word v) override {
        static const char* names[] = {"Command","GlobalVolume","SelectedSound","SelectedChannel","SoundLength",
            "SoundPlayWithLoop","SoundLoopStart","SoundLoopEnd","ChannelState","ChannelAssignedSound",
            "ChannelVolume","ChannelSpeed","ChannelLoopEnabled","ChannelPosition"};
        if (p > 13) return false;
        if (inner) { if (!inner->WritePort(p, v)) return false; }
        else {
            P[p] = v.AsInteger;
            if (model) {
                if (p == 0) command(v.AsInteger);
                else if (p == 9) chSound[P[3] & 15] = v.AsInteger;
            }
        }
        if (g_log_spu) {
            if (p == 1 || p == 10 || p == 11) printf("F%d SPU %s = %g\n", g_frame, names[p], v.AsFloat);
            else printf("F%d SPU %s = %d (0x%X)\n", g_frame, names[p], v.AsInteger, v.AsInteger);
        }
        return true;
    }
};

// ---- bare-mode stand-ins --------------------------------------------------------------------------------------------
struct StubPad : VirconControlInterface {
    int32_t sel = 0;
    int32_t state[4][12];
    StubPad() { for (auto& g : state) { g[0] = 1; for (int i = 1; i < 12; i++) g[i] = -1; } }
    bool ReadPort(int32_t p, V32Word& r) override {
        if (p > 12) return false;
        if (p == 0) { r.AsInteger = sel; return true; }
        r.AsInteger = state[sel & 3][p - 1]; return true;
    }
    bool WritePort(int32_t p, V32Word v) override { if (p != 0) return false; if (v.AsInteger >= 0 && v.AsInteger < 4) sel = v.AsInteger; return true; }
    void frame() { for (auto& g : state) for (int i = 1; i < 12; i++) { if (g[i] > 0) g[i]++; else g[i]--; } }
};

struct StubCar : VirconControlInterface, V32ROM {
    int32_t words = 0;
    bool ReadPort(int32_t p, V32Word& r) override {
        switch (p) { case 0: r.AsInteger = 1; return true; case 1: r.AsInteger = words; return true;
                     case 2: case 3: r.AsInteger = 0; return true; }
        return false;
    }
    bool WritePort(int32_t, V32Word) override { return false; }
};

struct StubMem : VirconControlInterface, V32RAM {
    bool present = true;    // --no-memcard: no card (its memory then faults, as on the console)
    bool ReadPort(int32_t p, V32Word& r) override { if (p) return false; r.AsInteger = present ? 1 : 0; return true; }
    bool WritePort(int32_t, V32Word) override { return false; }
};

// ---------------------------------------------------------------------------------------------------------------------
static vector<uint32_t> load_vbin(const char* path)
{
    ifstream f(path, ios::binary);
    if (!f) { fprintf(stderr, "v32orun: cannot open %s\n", path); exit(2); }
    char sig[8]; uint32_t n;
    f.read(sig, 8); f.read((char*)&n, 4);
    if (!f || memcmp(sig, "V32-VBIN", 8)) { fprintf(stderr, "v32orun: %s: not a VBIN\n", path); exit(2); }
    vector<uint32_t> w(n);
    f.read((char*)w.data(), n * 4);
    return w;
}

static void NoColor(GPUColor) {}
static void NoQuad(GPUQuad&) {}
static void NoInt(int) {}
static void NoLoad(int, void*) {}
static void NoVoid() {}
static void NoLog(const std::string&) {}
static void ThrowIt(const std::string& s) { throw std::runtime_error(s); }
static void install_callbacks(void (*log)(const std::string&))
{
    Callbacks::ClearScreen = NoColor; Callbacks::DrawQuad = NoQuad; Callbacks::SetMultiplyColor = NoColor;
    Callbacks::SetBlendingMode = NoInt; Callbacks::SelectTexture = NoInt; Callbacks::LoadTexture = NoLoad;
    Callbacks::UnloadCartridgeTextures = NoVoid; Callbacks::UnloadBiosTexture = NoVoid;
    Callbacks::LogLine = log; Callbacks::ThrowException = ThrowIt;
}

static V32Console con;       // static: it is large
static bool g_ram_read(uint32_t addr, V32Word& w) { return addr < (uint32_t) con.RAM.Memory.size() && con.RAM.ReadAddress(addr, w); }

// gamepad script: frame -> list of (slot, value); slot 0 = Conn, 1..11 = Left Right Up Down Start A B X Y L R
typedef map<int, vector<pair<int,int>>> PadScript;
static void parse_pad(const string& padscript, PadScript& pad)
{
    static const char* bn[] = {"Left","Right","Up","Down","Start","A","B","X","Y","L","R"};
    stringstream ss(padscript); string ev;
    while (getline(ss, ev, ';')) {
        if (ev.empty()) continue;
        int fr = atoi(ev.c_str()); size_t c = ev.find(':'); if (c == string::npos) continue;
        stringstream s2(ev.substr(c + 1)); string kv;
        while (getline(s2, kv, ',')) {
            size_t e = kv.find('='); if (e == string::npos) continue;
            string k = kv.substr(0, e); int v = atoi(kv.substr(e + 1).c_str());
            for (int b = 0; b < 11; b++) if (k == bn[b]) pad[fr].push_back({b + 1, v});
            if (k == "Conn") pad[fr].push_back({0, v});      // gamepad 0 plugged in (1) / out (0)
        }
    }
}
// --keys "10:A 14: 20:^>" : from frame 10 hold A, from 14 nothing, from 20 up and right (< > ^ v S A B X Y L R)
static void parse_keys(const char* keys, PadScript& pad)
{
    const char* names = "<>^vSABXYLR";            // 11 chars: Left Right Up Down Start A B X Y L R
    for (const char* p = keys; p && *p;) {
        while (*p == ' ') p++;
        if (!*p) break;
        int at = (int)strtol(p, (char**)&p, 10);
        if (*p == ':') p++;
        string held;
        while (*p && *p != ' ') held += *p++;
        for (int b = 0; b < 11; b++) pad[at].push_back({b + 1, held.find(names[b]) != string::npos ? 1 : -1});
    }
}

// ===================================================================================================================
//  v32peek and v32prof (v32c++'s tools) as --compat=peek / --compat=prof: the scripted-input runs
//  script: "<frame> connect|press|release|tap <port> <arg>", "<frame> segment <name>", "<frame> end"
// ===================================================================================================================
struct ScriptCmd { int frame; string op; int port; string arg; };

static bool control_from_name(const string& n, GamepadControls& c)
{
    static const map<string, GamepadControls> names = {
        {"left", GamepadControls::Left}, {"right", GamepadControls::Right}, {"up", GamepadControls::Up}, {"down", GamepadControls::Down},
        {"start", GamepadControls::ButtonStart}, {"a", GamepadControls::ButtonA}, {"b", GamepadControls::ButtonB},
        {"x", GamepadControls::ButtonX}, {"y", GamepadControls::ButtonY}, {"l", GamepadControls::ButtonL}, {"r", GamepadControls::ButtonR}};
    auto it = names.find(n);
    if (it == names.end()) return false;
    c = it->second;
    return true;
}

static vector<ScriptCmd> read_script(const char* path, bool sort_by_frame)
{
    vector<ScriptCmd> script;
    ifstream in(path);
    string line;
    while (getline(in, line)) {
        size_t h = line.find('#');
        if (h != string::npos) line.erase(h);
        istringstream ss(line);
        ScriptCmd c{-1, "", 0, ""};
        if (!(ss >> c.frame >> c.op)) continue;
        if (c.op == "segment") ss >> c.arg;
        else if (c.op != "end") ss >> c.port >> c.arg;
        script.push_back(c);
    }
    if (sort_by_frame)
        stable_sort(script.begin(), script.end(), [](const ScriptCmd& a, const ScriptCmd& b) { return a.frame < b.frame; });
    return script;
}

// one scripted command on the console (segment and end are the caller's)
static void apply_script_cmd(const ScriptCmd& c, vector<pair<int, GamepadControls>>& pending_release)
{
    GamepadControls ctl;
    if (c.op == "connect") con.SetGamepadConnection(c.port, c.arg == "1");
    else if (control_from_name(c.arg, ctl)) {
        if (c.op == "press" || c.op == "tap") con.SetGamepadControl(c.port, ctl, true);
        if (c.op == "release") con.SetGamepadControl(c.port, ctl, false);
        if (c.op == "tap") pending_release.push_back({c.port, ctl});
    }
}

// v32peek bios cart script frame address count [address count...]   (V32PEEK_CARD=file)
static int compat_peek(int argc, char** argv)
{
    if (argc < 7 || (argc - 5) % 2 != 0) {
        fprintf(stderr, "usage: v32peek bios.v32 cart.v32 script frame address count [address count...]\n");
        return 2;
    }
    vector<ScriptCmd> script = read_script(argv[3], false);
    int last_frame = atoi(argv[4]);
    vector<pair<int, GamepadControls>> pending_release;
    try {
        con.LoadBios(argv[1]);
        con.LoadCartridge(argv[2]);
        if (getenv("V32PEEK_CARD")) {
            const char* card = getenv("V32PEEK_CARD");
            FILE* existing = fopen(card, "rb");
            if (existing) fclose(existing); else { v32_mkparents(card); con.CreateMemoryCard(card); }
            con.LoadMemoryCard(card);
        }
        con.SetPower(true);
        size_t next = 0;
        int frame = 0;
        for (; frame <= last_frame && !con.IsCPUHalted(); frame++) {
            for (auto& r : pending_release) con.SetGamepadControl(r.first, r.second, false);
            pending_release.clear();
            for (; next < script.size() && script[next].frame == frame; next++) {
                if (script[next].op == "segment") continue;
                apply_script_cmd(script[next], pending_release);
            }
            con.RunNextFrame();
        }
        if (con.HasMemoryCard()) con.SaveMemoryCard();
        printf("frames=%d %s ip=0x%08X sp=%d bp=%d\n", frame, con.IsCPUHalted() ? "halted" : "running",
               (unsigned)con.CPU.InstructionPointer.AsBinary, con.CPU.StackPointer.AsInteger, con.CPU.BasePointer.AsInteger);
        for (int i = 5; i + 1 < argc; i += 2) {
            int address = (int)strtol(argv[i], nullptr, 0), count = atoi(argv[i + 1]);
            if (address < 0 || count < 1 || (size_t)address + (size_t)count > con.RAM.Memory.size()) {
                fprintf(stderr, "v32peek: %d..%d is outside RAM\n", address, address + count - 1);
                return 2;
            }
            printf("ram[%d..%d]:", address, address + count - 1);
            for (int k = 0; k < count; k++) {
                if (k % 8 == 0) printf("\n  %8d:", address + k);
                printf(" %d", con.RAM.Memory[address + k].AsInteger);
            }
            printf("\n");
        }
    } catch (const exception& e) { fprintf(stderr, "v32peek: %s\n", e.what()); return 1; }
    return 0;
}

struct ProfFunction { uint32_t start; string name; };
struct ProfSegment { string name; vector<float> cpu, gpu; vector<uint64_t> hist; };

static double percentile(vector<float> v, double p)
{
    if (v.empty()) return 0;
    sort(v.begin(), v.end());
    return v[(size_t)(p * (v.size() - 1))];
}

static void report_functions(const char* title, const vector<uint64_t>& hist, const vector<ProfFunction>& funcs, uint64_t total)
{
    printf("\n%s (%llu cycles)\n", title, (unsigned long long)total);
    if (total == 0) return;
    vector<pair<uint64_t, string>> rows;
    for (size_t i = 0; i < funcs.size(); i++) if (hist[i]) rows.push_back({hist[i], funcs[i].name});
    sort(rows.rbegin(), rows.rend());
    for (size_t i = 0; i < rows.size() && i < 25; i++) printf("  %6.2f%%  %s\n", 100.0 * rows[i].first / total, rows[i].second.c_str());
}

// v32prof bios cart cart.vbin.debug script [heavy%=85] [csv]   (V32PROF_SEGTOP=N, V32PROF_RAMDUMP=file)
static int compat_prof(int argc, char** argv)
{
    if (argc < 5) { fprintf(stderr, "usage: v32prof bios.v32 cart.v32 cart.vbin.debug script [heavy%%=85] [csv]\n"); return 2; }
    float heavy = (argc > 5) ? (float)atof(argv[5]) : 85.0f;
    FILE* csv = (argc > 6) ? v32_fopen_out(argv[6], "w") : nullptr;
    vector<ProfFunction> funcs;                 // from `assemble -g program`: addr,file,line[,label]
    {
        ifstream in(argv[3]);
        string line;
        while (getline(in, line)) {
            stringstream ss(line);
            string addr, file, ln, label;
            getline(ss, addr, ','); getline(ss, file, ','); getline(ss, ln, ','); getline(ss, label, ',');
            if (label.rfind("__function_", 0) == 0 && label.find("_return") == string::npos)
                funcs.push_back({(uint32_t)strtoul(addr.c_str(), nullptr, 16), label.substr(11)});
            else if (label == "__global_scope_initialization")
                funcs.push_back({(uint32_t)strtoul(addr.c_str(), nullptr, 16), "(startup)"});
        }
        sort(funcs.begin(), funcs.end(), [](const ProfFunction& a, const ProfFunction& b) { return a.start < b.start; });
        if (funcs.empty()) { fprintf(stderr, "v32prof: no function labels in %s\n", argv[3]); return 2; }
    }
    funcs.push_back({0xFFFFFFFFu, "(BIOS / outside cartridge)"});
    const size_t OUTSIDE = funcs.size() - 1;
    vector<ScriptCmd> script = read_script(argv[4], true);
    vector<uint64_t> hist_all(funcs.size(), 0), hist_heavy(funcs.size(), 0), frame_hist(funcs.size(), 0);
    vector<ProfSegment> segments{{"(boot)", {}, {}, vector<uint64_t>(funcs.size(), 0)}};
    vector<pair<int, GamepadControls>> pending_release;
    try {
        con.LoadBios(argv[1]);
        con.LoadCartridge(argv[2]);
        con.SetPower(true);
        size_t next = 0;
        int frame = 0, last_frame = script.empty() ? 600 : script.back().frame;
        for (; frame <= last_frame && !con.IsCPUHalted(); frame++) {
            for (auto& r : pending_release) con.SetGamepadControl(r.first, r.second, false);
            pending_release.clear();
            bool stop = false;
            for (; next < script.size() && script[next].frame == frame; next++) {
                const ScriptCmd& c = script[next];
                if (c.op == "segment") segments.push_back({c.arg, {}, {}, vector<uint64_t>(funcs.size(), 0)});
                else if (c.op == "end") stop = true;
                else apply_script_cmd(c, pending_release);
            }
            if (stop) break;
            // V32Console::RunNextFrame, with the instruction pointer sampled every cycle
            con.Timer.ChangeFrame(); con.CPU.ChangeFrame(); con.GPU.ChangeFrame(); con.SPU.ChangeFrame(); con.GamepadController.ChangeFrame();
            fill(frame_hist.begin(), frame_hist.end(), 0);
            size_t cached = 0;
            try {
                for (int i = 0; i < Constants::CyclesPerFrame; i++) {
                    if (con.CPU.Waiting || con.CPU.Halted) break;
                    uint32_t ip = (uint32_t)con.CPU.InstructionPointer.AsInteger;
                    size_t f = OUTSIDE;
                    if (ip >= (uint32_t)Constants::CartridgeProgramROMFirstAddress) {
                        uint32_t rel = ip;      // `-g program` addresses are absolute
                        if (!(cached < OUTSIDE && funcs[cached].start <= rel && funcs[cached + 1].start > rel)) {
                            auto it = upper_bound(funcs.begin(), funcs.end() - 1, rel, [](uint32_t v, const ProfFunction& fn) { return v < fn.start; });
                            cached = (it == funcs.begin()) ? OUTSIDE : (size_t)(it - funcs.begin()) - 1;
                        }
                        f = cached;
                    }
                    frame_hist[f]++;
                    con.Timer.RunNextCycle();
                    con.CPU.RunNextCycle();
                }
            } catch (CPUException&) {}
            float cpu = 100.0f * con.Timer.CycleCounter / Constants::CyclesPerFrame;
            int used = Constants::GPUPixelCapacityPerFrame - max(0, (int)con.GPU.RemainingPixels);
            float gpu = 100.0f * used / Constants::GPUPixelCapacityPerFrame;
            segments.back().cpu.push_back(cpu);
            segments.back().gpu.push_back(gpu);
            for (size_t i = 0; i < funcs.size(); i++) {
                hist_all[i] += frame_hist[i];
                segments.back().hist[i] += frame_hist[i];
                if (cpu >= heavy) hist_heavy[i] += frame_hist[i];
            }
            if (csv) fprintf(csv, "%d,%s,%.2f,%.2f\n", frame, segments.back().name.c_str(), cpu, gpu);
        }
        if (getenv("V32PROF_RAMDUMP")) {        // whole RAM (4M words, little-endian) for post-mortem inspection
            FILE* dump = v32_fopen_out(getenv("V32PROF_RAMDUMP"), "wb");
            if (dump) { fwrite(&con.RAM.Memory[0], 4, con.RAM.Memory.size(), dump); fclose(dump); }
        }
        printf("frames run: %d\n\n", frame);
        printf("%-22s %7s %7s %7s %7s %8s %7s %7s\n", "segment", "frames", "cpu avg", "p95", "max", ">=100%", "gpu avg", "gpu max");
        for (auto& s : segments) {
            if (s.cpu.empty()) continue;
            double avg = 0, gavg = 0;
            int over = 0;
            for (float v : s.cpu) { avg += v; if (v >= 99.99f) over++; }
            for (float v : s.gpu) gavg += v;
            printf("%-22s %7zu %6.1f%% %6.1f%% %6.1f%% %8d %6.1f%% %6.1f%%\n", s.name.c_str(), s.cpu.size(), avg / s.cpu.size(),
                   percentile(s.cpu, 0.95), *max_element(s.cpu.begin(), s.cpu.end()), over, gavg / s.gpu.size(),
                   *max_element(s.gpu.begin(), s.gpu.end()));
        }
        for (auto& s : segments) {
            if (s.cpu.empty()) continue;
            uint64_t t = 0;
            for (uint64_t h : s.hist) t += h;
            printf("\nsegment %s: top functions", s.name.c_str());
            vector<pair<uint64_t, string>> rows;
            for (size_t i = 0; i < funcs.size(); i++) if (s.hist[i]) rows.push_back({s.hist[i], funcs[i].name});
            sort(rows.rbegin(), rows.rend());
            size_t top = getenv("V32PROF_SEGTOP") ? (size_t)atoi(getenv("V32PROF_SEGTOP")) : 8;
            for (size_t i = 0; i < rows.size() && i < top; i++)
                printf("%s %.1f%% %s", i ? "," : "", 100.0 * rows[i].first / (t ? t : 1), rows[i].second.c_str());
            printf("\n");
        }
        uint64_t total_all = 0, total_heavy = 0;
        for (size_t i = 0; i < funcs.size(); i++) { total_all += hist_all[i]; total_heavy += hist_heavy[i]; }
        report_functions("CPU time by function, all frames", hist_all, funcs, total_all);
        char title[96];
        snprintf(title, sizeof title, "CPU time by function, heavy frames (cpu >= %.0f%%)", heavy);
        report_functions(title, hist_heavy, funcs, total_heavy);
        if (csv) fclose(csv);
        return 0;
    } catch (exception& e) { fprintf(stderr, "v32prof: %s\n", e.what()); return 3; }
}

// ===================================================================================================================
//  v32shot (v32c++'s tool) as --compat=shot: the console's GPU hands every draw to the host as a textured quad; a
//  small software rasterizer draws them into a 640x360 buffer (nearest-neighbour sampling, multiply colour, the three
//  blending modes), written as PPM at the chosen frames. Not pixel-exact against the real renderer's filtering.
//    v32shot BIOS CART SCRIPT OUT_PREFIX FRAME [FRAME...]     (V32SHOT_CARD=file puts a memory card in the slot)
// ===================================================================================================================
static const int SHOT_W = 640, SHOT_H = 360, SHOT_TEX = Constants::GPUTextureSize;
static vector<uint8_t> shot_screen(SHOT_W * SHOT_H * 3, 0);
static map<int, vector<GPUColor>> shot_textures;
static int shot_texture = -1;
static GPUColor shot_multiply = {255, 255, 255, 255};
static int shot_blend = (int)IOPortValues::GPUBlendingMode_Alpha;

static void shot_clear(GPUColor c)
{
    for (int i = 0; i < SHOT_W * SHOT_H; i++) { shot_screen[i * 3] = c.R; shot_screen[i * 3 + 1] = c.G; shot_screen[i * 3 + 2] = c.B; }
}

static void shot_load(int id, void* pixels)
{
    const GPUColor* p = (const GPUColor*)pixels;
    shot_textures[id].assign(p, p + (size_t)SHOT_TEX * SHOT_TEX);
}

static void shot_draw(GPUQuad& q)
{
    auto tex = shot_textures.find(shot_texture);
    if (tex == shot_textures.end()) return;
    const GPUPoint& o = q.Vertices[0];
    // the quad is a parallelogram: P = V0 + u (V1 - V0) + v (V2 - V0)
    float ax = q.Vertices[1].x - o.x, ay = q.Vertices[1].y - o.y;
    float bx = q.Vertices[2].x - o.x, by = q.Vertices[2].y - o.y;
    float det = ax * by - ay * bx;
    if (fabs(det) < 1e-6f) return;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    for (int i = 0; i < 4; i++) {
        minx = min(minx, q.Vertices[i].x); maxx = max(maxx, q.Vertices[i].x);
        miny = min(miny, q.Vertices[i].y); maxy = max(maxy, q.Vertices[i].y);
    }
    int x0 = max(0, (int)floor(minx)), x1 = min(SHOT_W - 1, (int)ceil(maxx));
    int y0 = max(0, (int)floor(miny)), y1 = min(SHOT_H - 1, (int)ceil(maxy));
    float tu0 = o.texture_x, tv0 = o.texture_y;
    float tu1 = q.Vertices[1].texture_x, tv2 = q.Vertices[2].texture_y;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f - o.x, py = y + 0.5f - o.y;
            float u = (px * by - py * bx) / det, v = (ax * py - ay * px) / det;
            if (u < 0 || u >= 1 || v < 0 || v >= 1) continue;
            int tx = (int)((tu0 + u * (tu1 - tu0)) * SHOT_TEX), ty = (int)((tv0 + v * (tv2 - tv0)) * SHOT_TEX);
            if (tx < 0 || ty < 0 || tx >= SHOT_TEX || ty >= SHOT_TEX) continue;
            GPUColor c = tex->second[(size_t)ty * SHOT_TEX + tx];
            float a = (c.A / 255.0f) * (shot_multiply.A / 255.0f);
            float src[3] = {c.R * shot_multiply.R / 255.0f, c.G * shot_multiply.G / 255.0f, c.B * shot_multiply.B / 255.0f};
            uint8_t* dst = &shot_screen[((size_t)y * SHOT_W + x) * 3];
            for (int k = 0; k < 3; k++) {
                float out;
                if (shot_blend == (int)IOPortValues::GPUBlendingMode_Add) out = dst[k] + src[k] * a;
                else if (shot_blend == (int)IOPortValues::GPUBlendingMode_Subtract) out = dst[k] - src[k] * a;
                else out = dst[k] * (1 - a) + src[k] * a;
                dst[k] = (uint8_t)max(0.0f, min(255.0f, out));
            }
        }
}

static bool write_shot(const char* prefix, int frame)
{
    string path = string(prefix) + to_string(frame) + ".ppm";
    FILE* f = v32_fopen_out(path.c_str(), "wb");
    if (f == NULL) { perror(path.c_str()); return false; }
    fprintf(f, "P6\n%d %d\n255\n", SHOT_W, SHOT_H);
    fwrite(shot_screen.data(), 1, shot_screen.size(), f);
    fclose(f);
    printf("frame %d -> %s\n", frame, path.c_str());
    return true;
}

static int compat_shot(int argc, char** argv)
{
    bool fixed_time = getenv("V32_FIXED_TIME") != nullptr;      // as the other modes: V32_FIXED_TIME or --fixed-time
    for (int i = 1; i < argc; ) {
        if (!strcmp(argv[i], "--fixed-time")) { fixed_time = true; for (int j = i; j < argc; j++) argv[j] = argv[j + 1]; argc--; }
        else i++;
    }
    if (argc < 6) { fprintf(stderr, "usage: v32shot bios.v32 cart.v32 script out_prefix frame [frame...]\n"); return 2; }
    Callbacks::ClearScreen = shot_clear;
    Callbacks::DrawQuad = shot_draw;
    Callbacks::SetMultiplyColor = [](GPUColor c) { shot_multiply = c; };
    Callbacks::SetBlendingMode = [](int m) { shot_blend = m; };
    Callbacks::SelectTexture = [](int t) { shot_texture = t; };
    Callbacks::LoadTexture = shot_load;
    vector<ScriptCmd> script = read_script(argv[3], false);
    set<int> shots;
    for (int i = 5; i < argc; i++) shots.insert(atoi(argv[i]));
    int last_frame = *shots.rbegin();
    int frozen = 0;
    vector<pair<int, GamepadControls>> pending_release;
    try {
        con.LoadBios(argv[1]);
        con.LoadCartridge(argv[2]);
        if (getenv("V32SHOT_CARD")) {
            const char* card = getenv("V32SHOT_CARD");
            FILE* existing = fopen(card, "rb");
            if (existing) fclose(existing); else { v32_mkparents(card); con.CreateMemoryCard(card); }
            con.LoadMemoryCard(card);
        }
        con.SetPower(true);
        if (fixed_time) { con.Timer.CurrentDate = (2026 << 16) | 100; con.Timer.CurrentTime = 12 * 3600; }
        con.SetGamepadConnection(0, true);     // as v32orun -p: gamepad 0 is plugged in unless the script says "connect 0 0"
        size_t next = 0;
        int halted_at = -1;
        for (int frame = 0; frame <= last_frame; frame++) {
            if (halted_at >= 0) {
                // the CPU halted (HLT, or the BIOS error screen): the screen stays as it was, so the later frames asked for are written from it
                if (shots.count(frame)) { if (!write_shot(argv[4], frame)) return 1; frozen++; }
                continue;
            }
            for (auto& r : pending_release) con.SetGamepadControl(r.first, r.second, false);
            pending_release.clear();
            for (; next < script.size() && script[next].frame == frame; next++) {
                if (script[next].op == "segment") continue;
                apply_script_cmd(script[next], pending_release);
            }
            con.RunNextFrame();
            if (shots.count(frame) && !write_shot(argv[4], frame)) return 1;
            if (con.IsCPUHalted()) halted_at = frame;
        }
        if (halted_at >= 0) {
            printf("CPU halted\n");
            if (frozen > 0) fprintf(stderr, "v32shot: the CPU halted at frame %d; the %d later frame(s) asked for were written from the frozen screen\n", halted_at, frozen);
        }
        if (con.HasMemoryCard()) con.SaveMemoryCard();
    } catch (const exception& e) { fprintf(stderr, "v32shot: %s\n", e.what()); return 1; }
    return 0;
}


// ===================================================================================================================
//  v32gpureplay (VS-13 4.3): replay a --gpu-trace / --spu-trace of v32sim on the DesktopEmulator's own GPU and SPU
//  logic, no CPU and no cartridge, and time it
//
//    v32gpureplay GPU.trace [--spu SPU.trace] [--csv FILE] [--repeat N] [--frame-us US=16667]
//
//  The writes of each frame are applied to a stock V32GPU (and V32SPU); at every frame boundary ChangeFrame() runs. The
//  host callbacks (DrawQuad, ...) are empty: what is timed is the console logic's cost of the stream plus the call out to
//  the host, not a renderer. A host that wants to measure its own drawing links its callbacks in place of the empty ones
//  (this function is the self-contained reproducer). Prints draws, dropped draws (the 9-screen pixel budget), clears, the
//  pixels charged, SPU writes, and the replay time per frame (mean / p95 / max, frames over --frame-us).
// ===================================================================================================================
struct TraceRec { char tag; uint32_t a, b; int32_t c[8]; };
struct TraceFile { vector<TraceRec> recs; bool ok = false; uint32_t kind = 0; };

static TraceFile read_trace(const char* path)
{
    TraceFile t; FILE* f = fopen(path, "rb");
    if (!f) { perror(path); return t; }
    auto g8 = [&]() { return fgetc(f); };
    auto g16 = [&]() { uint32_t a = (uint32_t)g8(); uint32_t b = (uint32_t)g8(); return a | (b << 8); };
    auto g32 = [&]() { uint32_t a = g16(); uint32_t b = g16(); return a | (b << 16); };
    char magic[9] = {0};
    if (fread(magic, 1, 8, f) != 8 || strcmp(magic, "V32TRACE")) { fprintf(stderr, "%s: not a v32sim trace\n", path); fclose(f); return t; }
    uint32_t ver = g16(); t.kind = g16(); g32();
    if (ver != 1) { fprintf(stderr, "%s: trace version %u is not known\n", path, ver); fclose(f); return t; }
    int tag;
    while ((tag = g8()) != EOF) {
        TraceRec r; memset(&r, 0, sizeof r); r.tag = (char)tag;
        switch (tag) {
            case 'N': r.a = g16(); t.recs.push_back(r); break;
            case 'T': {
                r.c[0] = (int16_t)g16(); r.c[1] = (int)g16(); r.c[2] = (int)g16(); uint32_t n = g16();
                t.recs.push_back(r);
                for (uint32_t i = 0; i < n; i++) {
                    TraceRec q; memset(&q, 0, sizeof q); q.tag = 'R'; q.a = g16();
                    for (int k = 0; k < 6; k++) q.c[k] = (int16_t)g16();
                    t.recs.push_back(q);
                }
                break;
            }
            case 'S': r.c[0] = (int32_t)g32(); r.a = g32(); r.c[1] = (int32_t)g32(); r.c[2] = (int32_t)g32(); r.c[3] = (int32_t)g32(); t.recs.push_back(r); break;
            case 'W': r.a = g16(); r.b = g32(); t.recs.push_back(r); break;
            case 'F': case 'E': r.a = g32(); t.recs.push_back(r); break;
            default: fprintf(stderr, "%s: unknown record 0x%02X\n", path, tag); fclose(f); return t;
        }
    }
    fclose(f); t.ok = true; return t;
}

static int compat_gpureplay(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: v32gpureplay GPU.trace [--spu SPU.trace] [--csv FILE] [--repeat N] [--frame-us US]\n"); return 2; }
    const char* spath = nullptr; const char* csv = nullptr; int repeat = 1; double frame_us = 16667.0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--spu") && i + 1 < argc) spath = argv[++i];
        else if (!strcmp(argv[i], "--csv") && i + 1 < argc) csv = argv[++i];
        else if (!strcmp(argv[i], "--repeat") && i + 1 < argc) repeat = max(1, atoi(argv[++i]));
        else if (!strcmp(argv[i], "--frame-us") && i + 1 < argc) frame_us = atof(argv[++i]);
    }
    TraceFile gt = read_trace(argv[1]);
    if (!gt.ok || gt.kind != 1) { fprintf(stderr, "%s: not a GPU trace\n", argv[1]); return 1; }
    TraceFile st; if (spath) { st = read_trace(spath); if (!st.ok || st.kind != 2) { fprintf(stderr, "%s: not an SPU trace\n", spath); return 1; } }
    vector<double> frame_us_v; unsigned long long draws = 0, dropped = 0, clears = 0, pixels = 0, spuw = 0, gpuw = 0;
    FILE* cf = csv ? v32_fopen_out(csv, "w") : nullptr;
    if (cf) fprintf(cf, "frame,replay_us,draws,dropped,clears,pixels,spu_writes\n");
    for (int rep = 0; rep < repeat; rep++) {
        V32GPU gpu; V32SPU spu; gpu.Reset(); spu.Reset();
        size_t gi = 0, si = 0; uint32_t frame = 0;
        auto setup = [&](TraceFile& t, size_t& i) {      // the snapshot: records up to the first W / F
            int cur = -2;
            for (; i < t.recs.size(); i++) {
                const TraceRec& r = t.recs[i];
                if (r.tag == 'W' || r.tag == 'F' || r.tag == 'E') break;
                if (r.tag == 'N') { if (t.kind == 1) gpu.InsertCartridgeTextures(r.a); else spu.LoadedCartridgeSounds = r.a; }
                else if (r.tag == 'T') cur = r.c[0];
                else if (r.tag == 'R') {
                    GPURegion* g = (cur == -1) ? &gpu.BiosTexture.Regions[r.a] : &gpu.CartridgeTextures[cur].Regions[r.a];
                    g->MinX = r.c[0]; g->MinY = r.c[1]; g->MaxX = r.c[2]; g->MaxY = r.c[3]; g->HotspotX = r.c[4]; g->HotspotY = r.c[5];
                } else if (r.tag == 'S') {
                    SPUSound* s = (r.c[0] < 0) ? &spu.BiosSound : &spu.CartridgeSounds[r.c[0]];
                    s->Length = (int32_t)r.a; s->PlayWithLoop = r.c[1]; s->LoopStart = r.c[2]; s->LoopEnd = r.c[3];
                    s->Samples.assign(r.a, SPUSample());
                }
            }
        };
        setup(gt, gi); if (spath) setup(st, si);
        for (bool done = false; !done; ) {
            auto t0 = chrono::steady_clock::now();
            unsigned long long fd = 0, fx = 0, fc = 0, fp = 0, fs = 0;
            for (; gi < gt.recs.size(); gi++) {                      // the GPU writes of this frame
                const TraceRec& r = gt.recs[gi];
                if (r.tag == 'F') { frame = r.a; gi++; break; }
                if (r.tag == 'E') { done = true; break; }
                if (r.tag != 'W') continue;
                V32Word w; w.AsInteger = (int32_t)r.b; int32_t local = (int32_t)(r.a & 0xFF);
                bool isdraw = local == 0 && w.AsInteger >= 0x11 && w.AsInteger <= 0x14, isclear = local == 0 && w.AsInteger == 0x10;
                long before = gpu.RemainingPixels;
                gpu.WritePort(local, w); gpuw++;
                if (isclear) fc++;
                if (isdraw) { fd++; if (before < 0 || gpu.RemainingPixels < 0) fx++; else fp += (unsigned long long)(before - gpu.RemainingPixels); }
            }
            if (spath) for (; si < st.recs.size(); si++) {
                const TraceRec& r = st.recs[si];
                if (r.tag == 'F') { si++; break; }
                if (r.tag == 'E') break;
                if (r.tag != 'W') continue;
                V32Word w; w.AsInteger = (int32_t)r.b; spu.WritePort((int32_t)(r.a & 0xFF), w); fs++;
            }
            gpu.ChangeFrame(); if (spath) spu.ChangeFrame();
            double us = chrono::duration<double, micro>(chrono::steady_clock::now() - t0).count();
            if (done && gi >= gt.recs.size()) break;
            draws += fd; dropped += fx; clears += fc; pixels += fp; spuw += fs;
            frame_us_v.push_back(us);
            if (cf) fprintf(cf, "%u,%.1f,%llu,%llu,%llu,%llu,%llu\n", frame, us, fd, fx, fc, fp, fs);
        }
    }
    if (cf) fclose(cf);
    size_t n = frame_us_v.size(); vector<double> v = frame_us_v; sort(v.begin(), v.end());
    double sum = 0; size_t over = 0; for (double x : v) { sum += x; if (x > frame_us) over++; }
    printf("frames %zu  gpu writes %llu  spu writes %llu\n", n, gpuw, spuw);
    printf("gpu draws %llu dropped %llu clears %llu pixels %llu\n", draws, dropped, clears, pixels);
    if (n) printf("replay time per frame (us, the console logic with empty host callbacks): mean %.1f  p95 %.1f  max %.1f  over %.0f us: %zu\n",
                  sum / n, v[(n - 1) * 95 / 100], v[n - 1], frame_us, over);
    return 0;
}

// ===================================================================================================================
//  the old runners' command lines, on the same engine
// ===================================================================================================================
static int compat_run(const string& which, int argc, char** argv)
{
    if (which == "gpureplay") { install_callbacks(NoLog); return compat_gpureplay(argc, argv); }
    if (which == "peek" || which == "prof" || which == "shot") {
        install_callbacks(NoLog);
        return which == "peek" ? compat_peek(argc, argv) : which == "prof" ? compat_prof(argc, argv) : compat_shot(argc, argv);
    }
    install_callbacks(which == "v32run" ? [](const std::string& s) { fprintf(stderr, "[console] %s\n", s.c_str()); } : NoLog);
    if (which == "refrun") {
        Callbacks::ThrowException = [](const std::string& m) { fprintf(stderr, "refrun: %s\n", m.c_str()); exit(3); };
        if (argc < 4) { fprintf(stderr, "usage: refrun BIOS CART FRAMES [--date Y,D] [--time S] [--dump N@HEXADDR]\n"); return 2; }
        int Frames = atoi(argv[3]), Year = -1, Day = 0, Seconds = -1, DumpCount = 0; unsigned DumpAddress = 0;
        for (int i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--date") && i + 1 < argc) sscanf(argv[++i], "%d,%d", &Year, &Day);
            else if (!strcmp(argv[i], "--time") && i + 1 < argc) Seconds = atoi(argv[++i]);
            else if (!strcmp(argv[i], "--dump") && i + 1 < argc) sscanf(argv[++i], "%d@%x", &DumpCount, &DumpAddress);
        }
        con.LoadBios(argv[1]); con.LoadCartridge(argv[2]);
        if (Year >= 0) con.SetCurrentDate(Year, Day);
        if (Seconds >= 0) con.SetCurrentTime(Seconds / 3600, (Seconds / 60) % 60, Seconds % 60);
        con.SetPower(true);
        for (int f = 0; f < Frames; f++) { con.RunNextFrame(); if (con.IsCPUHalted()) break; }
        for (int i = 0; i < DumpCount; i++) {
            unsigned a = DumpAddress + i; if (a >= (unsigned)con.RAM.MemorySize) break;
            printf("%d\n", (int)con.RAM.Memory[a].AsInteger);
        }
        return 0;
    }
    if (which == "v32run") {               // v32c++'s: BIOS CART MEMCARD|- ADDRESS [FRAMES]
        if (argc < 5) { fprintf(stderr, "usage: v32run bios cart memcard|- address [frames]\n"); return 2; }
        int address = (int)strtol(argv[4], nullptr, 0), max_frames = argc > 5 ? atoi(argv[5]) : 600;
        try {
            con.LoadBios(argv[1]); con.LoadCartridge(argv[2]);
            if (string(argv[3]) != "-") {
                FILE* e = fopen(argv[3], "rb"); if (e) fclose(e); else { v32_mkparents(argv[3]); con.CreateMemoryCard(argv[3]); }
                con.LoadMemoryCard(argv[3]);
            }
            con.SetGamepadConnection(0, true); con.SetPower(true);
            int frame = 0;
            for (; frame < max_frames && !con.IsCPUHalted(); frame++) con.RunNextFrame();
            if (con.HasMemoryCard()) con.SaveMemoryCard();
            printf("frames=%d halted=%d ram[%d]=%d\n", frame, (int)con.IsCPUHalted(), address, con.RAM.Memory[address].AsInteger);
            return con.IsCPUHalted() ? 0 : 1;
        } catch (std::exception& e) { fprintf(stderr, "v32run: %s\n", e.what()); return 3; }
    }
    // vrun (v32cc's)
    Callbacks::ThrowException = [](const std::string& s) { fprintf(stderr, "vrun: %s\n", s.c_str()); exit(2); };
    const char *vbin = nullptr, *bios = nullptr, *cart = nullptr, *memc = nullptr, *keys = nullptr;
    int frames = 600, dump = 16, start = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-f") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) dump = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-a") && i + 1 < argc) start = (int)strtol(argv[++i], nullptr, 0);
        else if (!strcmp(argv[i], "--bios") && i + 1 < argc) bios = argv[++i];
        else if (!strcmp(argv[i], "--cart") && i + 1 < argc) cart = argv[++i];
        else if (!strcmp(argv[i], "--memc") && i + 1 < argc) memc = argv[++i];
        else if (!strcmp(argv[i], "--keys") && i + 1 < argc) keys = argv[++i];
        else if (argv[i][0] != '-' && !vbin) vbin = argv[i];
        else { fprintf(stderr, "vrun: bad argument %s\n", argv[i]); return 2; }
    }
    if (!vbin && !(bios && cart)) {
        fprintf(stderr, "usage: vrun prog.vbin [-f frames] [-d count] [-a addr]\n"
                        "       vrun --bios BIOS.v32 --cart CART.v32 [--memc CARD] [--keys \"10:A 14: 20:^>\"] [-f frames] [-d count] [-a addr]\n");
        return 2;
    }
    vector<uint32_t> w;
    if (vbin) {
        w = load_vbin(vbin);
        con.BiosProgramROM.Connect(w.data(), w.size());
    } else {
        con.LoadBios(bios); con.LoadCartridge(cart);
        if (memc) {
            if (ifstream(memc, ios::binary)) con.LoadMemoryCard(memc);
            else { v32_mkparents(memc); con.CreateMemoryCard(memc); con.LoadMemoryCard(memc); }
        }
    }
    con.SetPower(true);
    PadScript script; if (keys) parse_keys(keys, script);
    if (keys) con.SetGamepadConnection(0, true);
    int f = 0;
    for (; f < frames && !con.IsCPUHalted(); f++) {
        auto it = script.find(f);
        if (it != script.end()) for (auto& e : it->second) con.SetGamepadControl(0, (GamepadControls)(e.first - 1), e.second > 0);
        con.RunNextFrame();
    }
    if (memc && con.HasMemoryCard()) con.SaveMemoryCard();
    for (int i = 0; i < dump; i++) printf("%d\n", con.RAM.Memory[start + i].AsInteger);
    printf("STATUS %s\n", con.IsCPUHalted() ? "halted" : "timeout");
    return 0;
}

// ===================================================================================================================
int main(int argc, char** argv)
{
    // the old names, as command-line compatibility: v32orun --compat=NAME ARGS...
    if (argc >= 2 && !strncmp(argv[1], "--compat=", 9)) {
        string which = argv[1] + 9;
        if (which != "refrun" && which != "v32run" && which != "vrun" && which != "peek" && which != "prof" && which != "shot" && which != "gpureplay") { fprintf(stderr, "v32orun: unknown --compat=%s\n", which.c_str()); return 2; }
        try { return compat_run(which, argc - 1, argv + 1); }
        catch (std::exception& e) { fprintf(stderr, "%s: %s\n", which.c_str(), e.what()); return which == "vrun" ? 2 : 3; }
    }

    install_callbacks(NoLog);              // ProcessHLT logs "CPU halted"; the STATUS line says it
    bool bench = false, dirty = false, quiet = false, canon = false, bpwatch = false, asbios = false;
    bool spu_state = false, no_memcard = false, fixed_time = false;
    FILE* audio = nullptr;
    const char *vbin = nullptr, *asmf = nullptr, *bios = nullptr, *cart = nullptr, *memc = nullptr, *profpath = nullptr, *keys = nullptr;
    int profstart = 0, frames = -1, year = -1, day = 0, seconds = -1;
    long long maxcycles = -1;
    string dump, padscript, memdump, expect_arg, debugf;
    bool heap = false;
    vector<long long> traps;
    int trailn = 48;
    if (const char* e = getenv("V32_CFI")) g_cfi_arm = !strcmp(e, "arm");
    g_cfi_log = getenv("V32_CFI_LOG") != nullptr;
    spu_state = getenv("V32_SPU_STATE") && atoi(getenv("V32_SPU_STATE"));
    no_memcard = getenv("V32_NO_MEMCARD") && atoi(getenv("V32_NO_MEMCARD"));
    fixed_time = getenv("V32_FIXED_TIME") != nullptr;
    if (getenv("V32_TRAIL")) trailn = atoi(getenv("V32_TRAIL"));
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        auto need = [&](const char* what) -> char* {
            if (i + 1 >= argc) { fprintf(stderr, "v32orun: %s needs %s\n", a.c_str(), what); exit(2); }
            return argv[++i]; };
        if (a == "-a") asmf = need("a file");
        else if (a == "-f") frames = atoi(need("a number"));
        else if (a == "-g") g_log_gpu = true;
        else if (a == "-s") g_log_spu = true;
        else if (a == "-d") dump = need("names");
        else if (a == "-D") { dump = "all"; canon = true; }
        else if (a == "-p") padscript = need("a script");
        else if (a == "--keys") keys = need("a script");
        else if (a == "-q") quiet = true;
        else if (a == "-b") bench = true;
        else if (a == "-P") { profpath = need("a file"); if (i + 1 < argc && argv[i+1][0] != '-') profstart = atoi(argv[++i]); }
        else if (a == "-m") memdump = need("addr,n");
        else if (a == "-G") dirty = true;
        else if (a == "-c") maxcycles = atoll(need("a number"));
        else if (a == "-B") bpwatch = true;
        else if (a == "-t") { stringstream ts(need("addresses")); string t; while (getline(ts, t, ',')) if (!t.empty()) traps.push_back(strtoll(t.c_str(), nullptr, 16)); }
        else if (a == "--heap") heap = true;
        else if (a == "--expect-reach") expect_arg = need("labels");
        else if (a == "--debug") debugf = need("a file");
        else if (a == "--bios") bios = need("a file");
        else if (a == "--cart") cart = need("a file");
        else if (a == "--memc") memc = need("a file");
        else if (a == "--as-bios") asbios = true;
        else if (a == "--date") sscanf(need("Y,D"), "%d,%d", &year, &day);
        else if (a == "--time") seconds = atoi(need("seconds"));
        else if (a == "--cfi=arm") g_cfi_arm = 1;
        else if (a == "--cfi=x86") g_cfi_arm = 0;
        else if (a == "--cfi-log") g_cfi_log = 1;
        else if (a == "--spu-state") spu_state = true;
        else if (a == "--no-memcard") no_memcard = true;
        else if (a == "--fixed-time") fixed_time = true;
        else if (a.rfind("--trail=", 0) == 0) trailn = atoi(a.c_str() + 8);
        else if (a.rfind("--audio=", 0) == 0) {                     // the console's sound, raw s16le stereo
            if (!(audio = v32_fopen_out(a.c_str() + 8, "wb"))) { fprintf(stderr, "v32orun: cannot write %s\n", a.c_str() + 8); return 2; }
        }
        else if (a[0] == '-' && a.size() > 1) { fprintf(stderr, "v32orun: unknown option %s\n", a.c_str()); return 2; }
        else vbin = argv[i];
    }
    if (trailn < 1 || trailn > 4096) trailn = 48;
    bool console_mode = bios && cart;
    if ((bios || cart) && !console_mode) { fprintf(stderr, "v32orun: --bios and --cart go together\n"); return 2; }
    if (!vbin && !console_mode) {
        fprintf(stderr, "usage: v32orun prog.vbin [options]            (bare: logging stand-ins; see the header of tools/oracle/orun.cpp)\n"
                        "       v32orun --bios B.v32 --cart C.v32 [options]\n"
                        "       v32orun --as-bios prog.vbin [options]\n");
        return 2;
    }
    if (asbios && !vbin) { fprintf(stderr, "v32orun: --as-bios needs a .vbin\n"); return 2; }
    if (frames < 0) frames = console_mode ? 600 : 10;
    bool bare = !console_mode && !asbios;           // stand-in devices

    // ---- --heap symbols, --expect-reach labels --------------------------------------------------------------------
    uint32_t h_ptr = 0, h_start = 0, h_floor = 0, h_pin = 0, h_depth = 0, h_stack = 0, h_maxdepth = 16;
    uint32_t h_fmask = 0, h_fbins = 0;
    bool h_arena = false, h_free = false, h_have_start = false;
    if (heap) {
        if (!asmf) { fprintf(stderr, "v32orun: --heap needs -a PROG.asm (for HEAP_POINTER / HEAP_START)\n"); return 2; }
        ifstream f(asmf);
        if (!f) { fprintf(stderr, "v32orun: cannot open %s\n", asmf); return 2; }
        map<string, uint32_t> hs; string line;
        while (getline(f, line)) {
            char n[256], v[64];
            if (sscanf(line.c_str(), "%%define %255s %63s", n, v) == 2 && (!strncmp(n, "HEAP_", 5) || !strncmp(n, "ARENA_", 6) || !strncmp(n, "FREE_", 5)))
                hs[n] = (uint32_t) strtoul(v, nullptr, 0);
        }
        h_have_start = hs.count("HEAP_START") > 0;
        if (!h_have_start) fprintf(stderr, "[WARNING] --heap: HEAP_START is unknown (no %%define for it in %s): only ptr is shown\n", asmf);
        else h_start = hs["HEAP_START"];
        h_free = hs.count("FREE_MASK") && hs.count("FREE_BINS");
        if (h_free) { h_fmask = hs["FREE_MASK"]; h_fbins = hs["FREE_BINS"]; }
        if (hs.count("HEAP_POINTER")) h_ptr = hs["HEAP_POINTER"];
        h_arena = hs.count("ARENA_FLOOR") && hs.count("ARENA_PIN_TOP") && hs.count("ARENA_DEPTH") && hs.count("ARENA_STACK");
        if (h_arena) { h_floor = hs["ARENA_FLOOR"]; h_pin = hs["ARENA_PIN_TOP"]; h_depth = hs["ARENA_DEPTH"]; h_stack = hs["ARENA_STACK"]; }
        if (hs.count("ARENA_MAX_DEPTH")) h_maxdepth = hs["ARENA_MAX_DEPTH"];
    }
    vector<pair<string, uint32_t>> expects;
    if (!expect_arg.empty()) {
        string dbg = debugf;
        if (dbg.empty()) {
            if (!vbin) { fprintf(stderr, "v32orun: --expect-reach needs --debug FILE in console mode\n"); return 2; }
            dbg = string(vbin) + ".debug";
        }
        ifstream f(dbg);
        if (!f) { fprintf(stderr, "v32orun: --expect-reach: cannot open %s\n", dbg.c_str()); return 2; }
        map<string, uint32_t> labels; string line;
        while (getline(f, line)) {
            size_t c1 = line.find(','), c2 = line.rfind(',');
            if (c1 == string::npos || line.compare(0, 2, "0x")) continue;
            string lab = line.substr(c2 + 1);
            while (!lab.empty() && (lab.back() == '\r' || lab.back() == ' ')) lab.pop_back();
            if (!labels.count(lab)) labels[lab] = (uint32_t) strtoul(line.c_str(), nullptr, 16);
        }
        {   // v32as -g: the .debug file names only the functions; PROG.vbin.sym lists every global label (kind F)
            ifstream sf(dbg.size() > 6 && dbg.compare(dbg.size() - 6, 6, ".debug") == 0 ? dbg.substr(0, dbg.size() - 6) + ".sym" : dbg + ".sym");
            while (getline(sf, line)) {
                if (line.compare(0, 2, "F,")) continue;
                size_t c2 = line.find(',', 2), c3 = c2 == string::npos ? c2 : line.find(',', c2 + 1);
                if (c3 == string::npos || line.compare(c2 + 1, 2, "0x")) continue;
                string lab = line.substr(2, c2 - 2);
                if (!labels.count(lab)) labels[lab] = (uint32_t) strtoul(line.c_str() + c2 + 1, nullptr, 16);
            }
        }
        stringstream es(expect_arg); string l;
        while (getline(es, l, ',')) {
            if (l.empty()) continue;
            if (!labels.count(l) && l.compare(0, 11, "__function_") == 0 && labels.count(l.substr(11))) labels[l] = labels[l.substr(11)];
            if (!labels.count(l)) { fprintf(stderr, "v32orun: --expect-reach: label %s not found in %s\n", l.c_str(), dbg.c_str()); return 2; }
            expects.push_back({l, labels[l]});
        }
        if (expects.empty()) { fprintf(stderr, "v32orun: --expect-reach needs at least one label\n"); return 2; }
    }
    bool expect_hit = false;
    string expect_label;
    // heap tracking: HEAP_POINTER is read, never written
    int32_t heap_peak_ptr = (int32_t) h_start; int heap_peak_frame = 0;
    auto heap_ptr = [&]() { V32Word w; w.AsInteger = 0; g_ram_read(h_ptr, w); return w.AsInteger; };
    // " free=N blocks=N" from the free lists (memory.s), walked read-only; "?" when a list is corrupt; "" without the symbols
    auto heap_free = [&]() {
        string r;
        if (!h_free) return r;
        const uint32_t ram_words = 0x00400000u, cap = ram_words / 2, nbins = 22;
        auto rd = [&](uint32_t a) { V32Word w; w.AsInteger = 0; g_ram_read(a, w); return w.AsBinary; };
        uint32_t mask = rd(h_fmask), steps = 0; unsigned long long words = 0, blocks = 0; bool bad = (mask >> nbins) != 0;
        for (uint32_t k = 0; k < nbins && !bad; k++) {
            if (!((mask >> k) & 1)) continue;
            for (uint32_t b = rd(h_fbins + k); b != 0; b = rd(b)) {
                uint32_t size = rd(b + 1);
                if (b >= ram_words - 1 || (h_have_start && b < h_start) || size < 2 || size < (1u << k) || size >= (2u << k) ||
                    b + size > ram_words || steps >= cap) { bad = true; break; }
                steps++; words += size; blocks++;
            }
        }
        char b[64];
        if (bad) snprintf(b, sizeof b, " free=? blocks=?"); else snprintf(b, sizeof b, " free=%llu blocks=%llu", words, blocks);
        return string(b);
    };
    auto heap_tail = [&]() {
        string r;
        if (!h_arena) return r;
        char b[96];
        V32Word fl, pn, dp; g_ram_read(h_floor, fl); g_ram_read(h_pin, pn); g_ram_read(h_depth, dp);
        snprintf(b, sizeof b, " floor=0x%08X pin=0x%08X depth=%d stack=", fl.AsBinary, pn.AsBinary, dp.AsInteger);
        r = b;
        int d = dp.AsInteger < 0 ? 0 : dp.AsInteger > (int) h_maxdepth ? (int) h_maxdepth : dp.AsInteger;
        if (!d) r += "-";
        for (int k = 0; k < d; k++) { V32Word m; g_ram_read(h_stack + k, m); snprintf(b, sizeof b, "%s0x%08X", k ? "," : "", m.AsBinary); r += b; }
        return r;
    };

    // ---- wire the console -------------------------------------------------------------------------------------------
    static LogGPU lgpu; static LogSPU lspu; static StubPad PAD; static StubCar CAR; static StubMem MEMC; static V32ROM BIOS;
    static uint32_t bios16[16] = {0};               // word 0 = HLT: the hardware error vector lands here
    vector<uint32_t> prog;
    V32Word dummy;
    VirconMemoryInterface* cartmem = &con.CartridgeController;
    try {
        if (console_mode) {
            con.LoadBios(bios); con.LoadCartridge(cart);
            if (memc) {
                if (ifstream(memc, ios::binary)) con.LoadMemoryCard(memc);
                else { v32_mkparents(memc); con.CreateMemoryCard(memc); con.LoadMemoryCard(memc); }
            }
            lgpu.inner = &con.GPU; con.ControlBus.Slaves[2] = &lgpu;
            if (g_log_spu) { lspu.inner = &con.SPU; con.ControlBus.Slaves[3] = &lspu; }
        } else if (asbios) {
            prog = load_vbin(vbin);
            con.BiosProgramROM.Connect(prog.data(), prog.size());
        } else {
            prog = load_vbin(vbin);
            BIOS.Connect(bios16, 16);
            CAR.Connect(prog.data(), prog.size()); CAR.words = prog.size();
            lspu.model = spu_state;
            if (no_memcard) MEMC.present = false; else MEMC.Connect(Constants::MemoryCardSize);
            con.MemoryBus.Slaves[1] = &BIOS; con.MemoryBus.Slaves[2] = &CAR; con.MemoryBus.Slaves[3] = &MEMC;
            con.ControlBus.Slaves[2] = &lgpu; con.ControlBus.Slaves[3] = &lspu; con.ControlBus.Slaves[4] = &PAD;
            con.ControlBus.Slaves[5] = &CAR; con.ControlBus.Slaves[6] = &MEMC;
            cartmem = &CAR;
        }
        // ThrowException from the console logic (bad ROM, GPU limits) ends the run with status 3
        if (year >= 0) con.SetCurrentDate(year, day);
        if (seconds >= 0) con.SetCurrentTime(seconds / 3600, (seconds / 60) % 60, seconds % 60);
        con.SetPower(true);
        // --fixed-time: start the clock at a fixed date/time, so carts that seed their RNG from it run identically
        // every time -- for comparing two builds' GPU/SPU logs.
        if (fixed_time) { con.Timer.CurrentDate = (2026 << 16) | 100; con.Timer.CurrentTime = 12 * 3600; }
    } catch (std::exception& e) { fprintf(stderr, "v32orun: %s\n", e.what()); return 3; }
    (void)dummy;

    if (bare) {
        if (dirty) {
            // -G: start the cart the way the real BIOS leaves the machine: RAM NOT zeroed (the BIOS's globals and
            // stack are left behind), BIOS texture (-1) still selected; registers hold whatever the BIOS left.
            uint32_t x = 0x12345678;
            for (int a = 0; a < Constants::RAMSize; a++) {
                x ^= x << 13; x ^= x >> 17; x ^= x << 5;
                V32Word w; w.AsBinary = x; con.RAM.WriteAddress(a, w);
            }
            lgpu.P[5] = -1;
            for (int r = 0; r < 14; r++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; con.CPU.Registers[r].AsBinary = x; }
            con.CPU.StackPointer.AsInteger = Constants::RAMSize - 7;
            con.CPU.BasePointer.AsInteger = Constants::RAMSize - 3;
        }
        con.CPU.InstructionPointer.AsInteger = Constants::CartridgeProgramROMFirstAddress;
    }

    PadScript pad;
    parse_pad(padscript, pad);
    if (keys) parse_keys(keys, pad);
    if (!bare && !pad.empty()) con.SetGamepadConnection(0, true);

    V32CPU& CPU = con.CPU;
    map<uint32_t, long long> prof;
    long long cyc = 0;
    static int32_t hist[4096]; long long hpos = 0;
    vector<int32_t> shadow;                  // -B: BP at each CALL
    string status = "FRAMES_EXHAUSTED";
    try {
    for (g_frame = 0; g_frame < frames; g_frame++) {
        con.Timer.ChangeFrame(); CPU.ChangeFrame();
        if (bare) { g_gpu_rem = g_gpu_capacity; PAD.frame(); }       // V32GPU::ChangeFrame
        else { con.GPU.ChangeFrame(); con.SPU.ChangeFrame(); con.GamepadController.ChangeFrame(); }
        if (audio && !bare) { SPUOutputBuffer b; con.GetFrameSoundOutput(b); fwrite(b.Samples, 4, Constants::SPUSamplesPerFrame, audio); }
        auto pe = pad.find(g_frame);
        if (pe != pad.end()) for (auto& e : pe->second) {
            if (bare) PAD.state[0][e.first] = e.first == 0 ? (e.second > 0 ? 1 : 0) : (e.second > 0 ? 1 : -1);
            else if (e.first == 0) con.SetGamepadConnection(0, e.second > 0);
            else con.SetGamepadControl(0, (GamepadControls)(e.first - 1), e.second > 0);
        }
        bool hwerr = false; long long frame_start = cyc;
        for (int i = 0; i < Constants::CyclesPerFrame; i++) {
            if (!expects.empty()) {
                uint32_t ip = (uint32_t) CPU.InstructionPointer.AsInteger;
                for (auto& e : expects) if (e.second == ip) { expect_hit = true; expect_label = e.first; }
                if (expect_hit) {
                    printf("EXPECT REACHED %s frame=%d ip=0x%08X\n", expect_label.c_str(), g_frame, ip);
                    status = "EXPECTED";
                    break;
                }
            }
            if (heap) { int32_t hp = heap_ptr(); if (hp > heap_peak_ptr) { heap_peak_ptr = hp; heap_peak_frame = g_frame; } }
            if (profpath && g_frame >= profstart) prof[(uint32_t) CPU.InstructionPointer.AsInteger]++;
            if (bpwatch) {
                // -B: a routine must return with the caller's BP. Report the first RET where BP differs from its
                // value at the CALL.
                V32Word w; con.MemoryBus.ReadAddress(CPU.InstructionPointer.AsInteger, w);
                int op = (int) ((w.AsBinary >> 26) & 63);
                if (op == 3) shadow.push_back(CPU.BasePointer.AsInteger);
                else if (op == 4 && !shadow.empty()) {
                    int32_t want = shadow.back(); shadow.pop_back();
                    if (want != CPU.BasePointer.AsInteger && traps.empty()) {
                        printf("BPWATCH ret at %08X: BP=%08X, was %08X at the CALL (frame %d)\n",
                               (uint32_t) CPU.InstructionPointer.AsInteger,
                               (uint32_t) CPU.BasePointer.AsInteger, (uint32_t) want, g_frame);
                        traps.push_back(CPU.InstructionPointer.AsInteger);
                    }
                }
            }
            if (!traps.empty()) {
                hist[hpos++ % 4096] = CPU.InstructionPointer.AsInteger;
                bool hit = false;
                for (long long t : traps) if (CPU.InstructionPointer.AsInteger == (int32_t) t) hit = true;
                if (hit) {
                    status = "TRAPPED";
                    printf("TRAP at %08X\nTRAIL", (uint32_t) CPU.InstructionPointer.AsInteger);
                    for (int k = trailn; k >= 1; k--) if (hpos - k >= 0) printf(" %08X", (uint32_t) hist[(hpos - k) % 4096]);
                    printf("\nSTACK");
                    int32_t bp = CPU.BasePointer.AsInteger;
                    for (int d = 0; d < 32 && bp > 0 && bp < Constants::RAMSize - 1; d++) {
                        V32Word ret, nbp; con.RAM.ReadAddress(bp + 1, ret); con.RAM.ReadAddress(bp, nbp);
                        printf(" %08X", ret.AsBinary);
                        if (nbp.AsInteger <= bp) break;
                        bp = nbp.AsInteger;
                    }
                    printf("\n");
                    CPU.Halted = true; break;
                }
            }
            try { con.Timer.RunNextCycle(); CPU.RunNextCycle(); }
            catch (CPUException&) { hwerr = true; cyc++; break; }    // hardware error: the frame ends, as in RunNextFrame
            cyc++;
            if (CPU.Halted || CPU.Waiting) break;
            if (maxcycles > 0 && cyc >= maxcycles) break;
        }
        if (!bare && con.MemoryCardController.PendingSave) con.SaveMemoryCard();
        if (bench) printf("FC %d %lld %d\n", g_frame, cyc - frame_start, (!CPU.Waiting && !CPU.Halted) ? 1 : 0);
        if (heap) {
            int32_t hp = heap_ptr(); if (hp > heap_peak_ptr) { heap_peak_ptr = hp; heap_peak_frame = g_frame; }
            {
                printf("HEAP F%d ptr=0x%08X", g_frame, (uint32_t) hp);
                if (h_have_start) printf(" used=%d peak=%d", hp - (int32_t) h_start, heap_peak_ptr - (int32_t) h_start);
                printf("%s%s\n", heap_free().c_str(), heap_tail().c_str());
            }
        }
        if (expect_hit) break;
        if (CPU.Halted) break;
        if (maxcycles > 0 && cyc >= maxcycles) { status = "CYCLE_LIMIT"; break; }
        if (!CPU.Waiting && !hwerr) { g_overruns++; if (!quiet) printf("F%d: frame budget exhausted without WAIT\n", g_frame); }
    }
    } catch (std::exception& e) { fprintf(stderr, "v32orun: %s\n", e.what()); return 3; }
    if (CPU.Halted && status != "TRAPPED" && !traps.empty()) {
        printf("HALT TRAIL");
        for (int k = trailn; k >= 1; k--) if (hpos - k >= 0) printf(" %08X", (uint32_t) hist[(hpos - k) % 4096]);
        printf("\n");
    }
    if (CPU.Halted && status != "TRAPPED") {
        if (bare && CPU.InstructionPointer.AsInteger == Constants::BiosProgramROMFirstAddress + 1) {
            char b[160];
            snprintf(b, sizeof b, "HWERROR code=%d ip=%08X instr=%08X imm=%08X",
                     CPU.Registers[0].AsInteger, CPU.Registers[1].AsBinary,
                     CPU.Registers[2].AsBinary, CPU.Registers[3].AsBinary);
            status = b;
        } else status = "HALT";
    }
    if (!memdump.empty()) { unsigned a0 = 0, n = 16; sscanf(memdump.c_str(), "%x,%u", &a0, &n);
        for (unsigned k = 0; k < n; k++) {
            // the top nibble picks the device, as on the memory bus (read directly: a bad address raises no CPU error)
            unsigned a = a0 + k; V32Word v; bool ok = a < 0x40000000 && con.MemoryBus.Slaves[a >> 28]->ReadAddress(a & 0x0FFFFFFF, v);
            printf("MEM %08X = %08X %s\n", a, ok ? v.AsBinary : 0, ok ? fmtword(v).c_str() : "?"); } }
    if (profpath) { FILE* pf = v32_fopen_out(profpath, "w"); if (pf) { for (auto& e : prof) fprintf(pf, "%08X %lld\n", e.first, e.second); fclose(pf); } }
    if (!bare && memc && con.HasMemoryCard()) con.SaveMemoryCard();
    printf("STATUS %s frames=%d cycles=%lld ip=%08X overruns=%d gpu_dropped=%d", status.c_str(), g_frame, cyc, (uint32_t) CPU.InstructionPointer.AsInteger, g_overruns, g_gpu_dropped);
    if (g_gpu_dropped) printf(" (in %d frames, first F%d: over the GPU's 9-screen pixel budget)", g_gpu_drop_frames, g_gpu_first_drop);
    printf("\n");
    printf("REGS");
    for (int r = 0; r < 16; r++) { V32Word w; memcpy(&w, (char*)&CPU.Registers[0] + r * 4, 4); printf(" R%d=%08X", r, w.AsBinary); }
    printf("\n");
    if (heap) {
        int32_t hp = heap_ptr();
        if (h_have_start) printf("HEAP PEAK used=%d ptr=0x%08X frame=%d\n", heap_peak_ptr - (int32_t) h_start, (uint32_t) heap_peak_ptr, heap_peak_frame);
        else printf("HEAP PEAK ptr=0x%08X frame=%d\n", (uint32_t) heap_peak_ptr, heap_peak_frame);
        printf("HEAP END ptr=0x%08X", (uint32_t) hp);
        if (h_have_start) printf(" used=%d peak=%d", hp - (int32_t) h_start, heap_peak_ptr - (int32_t) h_start);
        printf("%s frame=%d%s\n", heap_free().c_str(), g_frame, heap_tail().c_str());
    }
    if (!expects.empty() && !expect_hit) {
        printf("EXPECT MISSED");
        for (size_t k = 0; k < expects.size(); k++) printf("%s%s", k ? "," : " ", expects[k].first.c_str());
        printf("\n");
    }

    if (!dump.empty() && asmf) {
        map<string, uint32_t> sym;
        ifstream f(asmf); string line;
        while (getline(f, line)) {
            char n[256], v[64], *end;
            if (sscanf(line.c_str(), "%%define %255s %63s", n, v) != 2) continue;
            bool hex = !strncmp(v, "0x", 2);
            uint32_t addr = (uint32_t) strtoul(v, &end, hex ? 16 : 10);
            // decimal only for v32cc's globals (other decimal %defines are constants, not addresses)
            if (hex ? end > v + 2 : !strncmp(n, "global_", 7) && end > v && !*end) sym[n] = addr;
        }
        vector<string> names;
        if (dump == "all") { for (auto& s : sym) if ((s.second < 0x10000 || (!s.first.rfind("global_", 0) && s.second < (uint32_t) Constants::RAMSize)) && s.first.rfind("func_", 0) && s.first.find("BOXED") == string::npos) names.push_back(s.first); }
        else { stringstream ss(dump); string n; while (getline(ss, n, ',')) names.push_back(n); }
        for (auto& n : names) {
            string key = sym.count(n) ? n : "global_" + n;
            if (!sym.count(key)) { printf("SYM %s ?\n", n.c_str()); continue; }
            V32Word w; con.RAM.ReadAddress(sym[key], w);
            auto rdstr = [&](bool rom, uint32_t addr) { string r; for (int k = 0; k < 4000; k++) { V32Word c;
                    bool ok = rom ? cartmem->ReadAddress(addr + k, c) : con.RAM.ReadAddress(addr + k, c);
                    if (!ok || c.AsInteger == 0) break; r += (char) c.AsInteger; } return r; };
            if (canon) {
                // machine-readable: RAW / ESTR / CANON <name> <kind> <value>
                uint32_t u = w.AsBinary; string nm = n.rfind("var_", 0) == 0 ? n.substr(4) : n;
                printf("RAW %s %08X\n", nm.c_str(), u);
                if ((u & 0xFFC00000u) == 0x7FC00000u || ((u & 0xFFC00000u) == 0xFFC00000u && u > 0xFFC00002u)) {
                    // escaped copy (one line, non-printables as \xHH) for the unit-test harness
                    bool rom = (u & 0xFFC00000u) == 0x7FC00000u; string e;
                    for (int k = 0; k < 4000; k++) { V32Word c;
                        bool ok = rom ? cartmem->ReadAddress((u & 0x3FFFFF) + k, c) : con.RAM.ReadAddress((u & 0x3FFFFF) + k, c);
                        if (!ok || c.AsInteger == 0) break;
                        int ch = c.AsInteger; char b[8];
                        if (ch >= 32 && ch < 127) e += (char) ch; else { snprintf(b, sizeof b, "\\x%02X", ch & 0xFF); e += b; } }
                    printf("ESTR %s %s\n", nm.c_str(), e.c_str());
                }
                if (u == 0xFFC00000u) printf("CANON %s nil\n", nm.c_str());
                else if (u == 0xFFC00001u) printf("CANON %s bool false\n", nm.c_str());
                else if (u == 0xFFC00002u) printf("CANON %s bool true\n", nm.c_str());
                else if ((u & 0xFFC00000u) == 0x7FC00000u) printf("CANON %s str %s\n", nm.c_str(), rdstr(true, u & 0x3FFFFF).c_str());
                else if ((u & 0xFFC00000u) == 0xFFC00000u) printf("CANON %s str %s\n", nm.c_str(), rdstr(false, u & 0x3FFFFF).c_str());
                else if ((u & 0xFFC00000u) == 0xFF800000u) printf("CANON %s table\n", nm.c_str());
                else if (is_closure(u)) {
                    uint32_t rec, code, nup;
                    if (closure_rec(u, rec, code, nup)) printf("CANON %s closure 0x%X code=0x%08X nupvals=%u\n", nm.c_str(), rec, code, nup);
                    else printf("CANON %s closure 0x%X bad\n", nm.c_str(), (u & 0x1FFFFFu) << 1);
                }
                else if ((u & 0x7F800000u) == 0x7F800000u && (u & 0x007FFFFF) != 0) printf("CANON %s function\n", nm.c_str());
                else printf("CANON %s num %.9g\n", nm.c_str(), w.AsFloat);
                continue;
            }
            string extra;
            if ((w.AsBinary & 0xFFC00000u) == 0x7FC00000u) {
                // ROM string: one char per word, NUL-terminated, at cart page + payload
                extra = " \"";
                for (int k = 0; k < 200; k++) {
                    V32Word c;
                    if (!cartmem->ReadAddress((w.AsBinary & 0x3FFFFF) + k, c) || c.AsInteger == 0) break;
                    extra += (char) c.AsInteger;
                }
                extra += "\"";
            }
            printf("SYM %s @%X = %08X  %s%s\n", n.c_str(), sym[key], w.AsBinary, fmtword(w).c_str(), extra.c_str());
            if ((w.AsBinary & 0xFFC00000u) == 0xFF800000u) {
                // table: header [cap, length, array, hash] + contents
                uint32_t t = w.AsBinary & 0x3FFFFF; V32Word h[4];
                for (int k = 0; k < 4; k++) con.RAM.ReadAddress(t + k, h[k]);
                int cap = h[0].AsInteger & 0xFFFF;
                printf("    cap=%d len=%d array@%X hash@%X\n", cap, h[1].AsInteger, h[2].AsBinary, h[3].AsBinary);
                for (int k = 0; k < cap; k++) { V32Word v; con.RAM.ReadAddress(h[2].AsInteger + k, v);
                    if (v.AsBinary != 0xFFC00000u) printf("    [%d] = %s\n", k + 1, fmtword(v).c_str()); }
                if (h[3].AsInteger) { V32Word hc, hu; con.RAM.ReadAddress(h[3].AsInteger, hc); con.RAM.ReadAddress(h[3].AsInteger + 1, hu);
                    printf("    hash cap=%d used=%d\n", hc.AsInteger, hu.AsInteger);
                    for (int k = 0; k < hc.AsInteger && k < 4096; k++) { V32Word kk, vv;
                        con.RAM.ReadAddress(h[3].AsInteger + 2 + 2 * k, kk); con.RAM.ReadAddress(h[3].AsInteger + 3 + 2 * k, vv);
                        if (kk.AsBinary != 0xFFC00000u) printf("    slot %d: %s = %s\n", k, fmtword(kk).c_str(), fmtword(vv).c_str()); } }
            }
        }
    }
    return (!expects.empty() && !expect_hit) ? 1 : 0;
}
