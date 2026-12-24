// v32core: the Vircon32 console as a library. The host calls v32_run_frame() once per frame;
// nothing in here blocks, sleeps or opens a window.
//
// Link with libv32core.a (make core). v32sim itself does not use this interface: it has its own CPU
// and main loop around the same hardware.
#ifndef V32CORE_H
#define V32CORE_H
#include <stddef.h>
#include <stdint.h>

#define V32_WIDTH    640
#define V32_HEIGHT   360
#define V32_SAMPLES  735              // stereo pairs per frame, 44100 Hz
#define V32_MAXCYC   250000           // instructions per frame
#define V32_MAXPIX   (9 * V32_WIDTH * V32_HEIGHT)
#define V32_RAMWORDS 0x400000u

enum { V32_LEFT, V32_RIGHT, V32_UP, V32_DOWN, V32_START, V32_A, V32_B, V32_X, V32_Y, V32_L, V32_R, V32_BUTTONS };

// Images are kept by the core as copies, so v32_power_on() can be called again at any time.
// All of these return 0, or nonzero with v32_error() set. A name is for messages and V32TRACE.
int  v32_load_bios(const char *name, const void *data, size_t size);
int  v32_load_cart(const char *name, const void *data, size_t size);     // data NULL: no cartridge
int  v32_set_card(const char *path);                    // a memory card file, from power-on; NULL: no card
int  v32_change_card(const char *path);                 // the same while the console runs: out with one, in with the other
int  v32_power_on(void);                                // from nothing, with the images set above
void v32_power_off(void);
const char *v32_error(void);

// A cartridge that is still loading: after v32_expect_cart(1), v32_power_on() starts the BIOS without it. The BIOS runs until
// it looks for the cartridge; v32_run_frame() then returns V32_NEEDS_CART, and nothing moves (nor does the clock). Give the
// cartridge to v32_load_cart() at any time, then call v32_cart_arrived(): the program cannot tell that it was not there from
// the start. v32_expect_cart(0) gives up on it. Set the memory card before v32_power_on(), as always.
void v32_expect_cart(int yes);
int  v32_cart_arrived(void);

// Run to the end of a frame.
enum { V32_RAN, V32_HALTED, V32_OFF, V32_NEEDS_CART };
int  v32_run_frame(void);
int  v32_step(int instructions);                        // debugger: run a few, ending the frame if due

void v32_connect(int pad, int on);
void v32_button(int pad, int button, int down);         // seen by the program from the next frame on

const uint32_t *v32_framebuffer(void);                  // 640 x 360 words, 0xFFBBGGRR (bytes R, G, B, 255)
const int16_t *v32_sound(void);                         // the last frame's V32_SAMPLES pairs

// Looking inside. Reading never changes the machine.
typedef struct { int32_t r[16]; uint32_t pc, instruction, immediate; int cycle; } v32_regs;
typedef struct {                                        // of the last whole frame
    uint32_t frame;                                     // frames since power-on
    int cycles, pixels, draws, dropped, clears, textures, sounds;
    int waited;                                         // 1: WAIT ended it, 0: the cycles ran out
} v32_stats;
void v32_get_regs(v32_regs *out);
void v32_get_stats(v32_stats *out);
int  v32_peek(uint32_t address, uint32_t *word);        // 0 = nothing there
int  v32_port(int category, int index, const char **name, uint32_t *word, int *is_float);   // 0 = no such port
const char *v32_disassemble(uint32_t address, int *words);
void v32_set_clock(int year, int day, int seconds);     // before v32_power_on(): a fixed date and time
void v32_set_seed(uint32_t seed);                       //   and a fixed random seed
// The same random numbers whatever seed the program chooses, from now on. A program that seeds itself also
// looks at the clock: fix that too for runs that repeat from power-on.
void v32_fix_random(int yes, uint32_t seed);

// Float instructions and rotated drawing give the same bits on every machine. 1: leave them to this
// machine's C library and CPU instead, as the stock ConsoleLogic does.
void v32_set_host_math(int yes);

// Instructions per frame: V32_MAXCYC on the console, and here until told otherwise. More of them make a faster console than there is;
// frames, sound and the GPU's limit stay as they are. At any time; 0: V32_MAXCYC again.
void v32_set_frame_cycles(int n);
int  v32_frame_cycles(void);
#endif
