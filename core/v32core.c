// The console as a library: images, power, frames, looking inside. See v32core.h.
#include <setjmp.h>                                      // first: the names in defines.h get in the way of the one for Windows
#include "defines.h"
#include <stdarg.h>
#include "cpu.h"

static struct { unsigned char *data; size_t size; char name[1024]; } image[2];     // BIOS, cartridge
static char    card[1024], message[512];
static int     on, trapped;
int            v32core_halted, v32core_expected;
static jmp_buf trap;

const char *v32_error(void) { return message; }

static int fail(const char *text) { snprintf(message, sizeof message, "%s", text); return 1; }

// The hardware's messages: the last one is what v32_error() tells, without its "[ERROR...] " tag.
void v32_message(const char *format, ...)
{
    char text[sizeof message];
    va_list v;
    va_start(v, format);
    vsnprintf(text, sizeof text, format, v);
    va_end(v);
    text[strcspn(text, "\n")] = 0;
    fprintf(stderr, "%s\n", text);
    char *p = text, *end = text[0] == '[' ? strchr(text, ']') : NULL;
    if (end) for (p = end + 1; *p == ' '; p++) ;
    snprintf(message, sizeof message, "%s", p);
}

_Noreturn void v32_fatal(int status)
{
    if (trapped) longjmp(trap, 1);
    exit(status);
}

// ---- images ----

static int load(int i, const char *name, const void *data, size_t size)
{
    unsigned char *p = NULL;
    if (data && !(p = malloc(size ? size : 1))) return fail("out of memory");
    if (p) memcpy(p, data, size);
    free(image[i].data);
    image[i].data = p;
    image[i].size = size;
    snprintf(image[i].name, sizeof image[i].name, "%s", name ? name : "");
    return 0;
}

int v32_load_bios(const char *name, const void *data, size_t size) { return load(0, name, data, size); }
int v32_load_cart(const char *name, const void *data, size_t size) { return load(1, name, data, size); }
void v32_expect_cart(int yes) { v32core_expected = yes != 0; }
int v32_cart_arrived(void)
{
    if (!on || !v32core_expected) return fail("no cartridge is expected");
    v32core_expected = 0;
    if (!image[1].data) return fail("no cartridge");
    trapped = 1;
    if (setjmp(trap)) { trapped = 0; v32_power_off(); return 1; }
    int ok = load_image(V32_PAGE_CART, image[1].name, image[1].data, image[1].size);
    trapped = 0;
    if (!ok) { v32_power_off(); return 1; }
    cartfile = (int8_t *)image[1].name;
    return 0;
}
int v32_set_card(const char *path)
{
    if (path && strlen(path) >= sizeof card) return fail("the memory card's path is too long");
    strcpy(card, path ? path : "");
    return 0;
}
// A program sees it in MEM_Connected. What it wrote is in the old card's file. If the new one is no card, there is none
int v32_change_card(const char *path)
{
    if (v32_set_card(path)) return 1;
    if (!on) return 0;
    message[0] = 0;
    trapped = 1;
    if (setjmp(trap)) { trapped = 0; card[0] = 0; return 1; }
    if (memory[V32_PAGE_MEMC].data) unload_memory(V32_PAGE_MEMC);
    memcfile = card[0] ? (int8_t *)card : NULL;
    int ok = !memcfile || load_memory(V32_PAGE_MEMC, memcfile);
    trapped = 0;
    if (!ok) { card[0] = 0; memcfile = NULL; return 1; }
    memc_power_on();
    return 0;
}

void v32_set_clock(int year, int day, int seconds)
{
    fixed_clock = year >= 0;
    fixed_year = (uint32_t)year; fixed_day = (uint32_t)day; fixed_secs = (uint32_t)seconds;
}
void v32_set_seed(uint32_t seed) { rng_seed_set = TRUE; rng_seed = seed; }
void v32_fix_random(int yes, uint32_t seed)
{
    rng_fixed = rng_seed_set = yes != 0;
    rng_seed = seed & 0x7FFFFFFF ? seed : 1;
    if (yes && on) SYSPORTSET(RNG_CurrentValue, (int32_t)rng_seed);
}
void v32_set_host_math(int yes) { v32_host_math = yes; }
void v32_set_frame_cycles(int n) { cycles_per_frame = n < 1 ? V32_MAXCYC : (uint32_t)n; }
int  v32_frame_cycles(void)      { return (int)cycles_per_frame; }

// ---- power ----

static const int nports[NUM_PORT_CATEGORIES] = { NUM_TIM_PORTS, NUM_RNG_PORTS, NUM_GPU_PORTS, NUM_SPU_PORTS, NUM_INP_PORTS, NUM_CAR_PORTS, NUM_MEM_PORTS };

void v32_power_off(void)
{
    if (on) v32trace_write();                           // a V32TRACE session ends here
    on = v32core_halted = 0;
    if (memory && ioports)
        for (int page = V32_PAGE_BIOS; page <= V32_PAGE_MEMC; page++)
            if (memory[page].data) unload_memory(page);
    if (memory) for (int page = 0; page < NUM_MEMORY_PAGES; page++) rfree(memory[page].data);
    if (bios_vtex) { rfree(bios_vtex->region); rfree(bios_vtex); bios_vtex = NULL; }
    for (int i = 0; ioports && i < NUM_PORT_CATEGORIES; i++) {
        for (int p = 0; ioports[i] && p < nports[i]; p++) rfree(ioports[i][p].name);
        rfree(ioports[i]);
    }
    for (int i = 0; reg && i < NUM_REGISTERS; i++) { rfree(reg[i].name); if (i < 16) rfree(reg[i].alias); }
    rfree(ioports); rfree(memory); rfree(gamepad); rfree(reg);
    ioports = NULL; memory = NULL; gamepad = NULL; reg = NULL;
}

int v32_power_on(void)
{
    v32_power_off();
    message[0] = 0;
    if (!image[0].data) return fail("no BIOS");
    devnull = debug = verbose = stderr;                 // the same stream: no tracing
    trapped = 1;
    if (setjmp(trap)) { trapped = 0; v32_power_off(); return 1; }

    sys_error = ERROR_NONE;
    waitflag = haltflag = branchflag = frame_limit = FALSE;
    frames_run = 0;
    biosfile = (int8_t *)image[0].name;
    cartfile = image[1].data && !v32core_expected ? (int8_t *)image[1].name : NULL;
    memcfile = card[0] ? (int8_t *)card : NULL;
    init_registers();
    init_ioports();
    init_memory();
    gpu_reset();
    spu_reset();
    int ok = load_image(V32_PAGE_BIOS, image[0].name, image[0].data, image[0].size);
    if (ok && image[1].data && !v32core_expected) ok = load_image(V32_PAGE_CART, image[1].name, image[1].data, image[1].size);
    if (ok && memcfile) ok = load_memory(V32_PAGE_MEMC, memcfile);
    trapped = 0;
    if (!ok) { v32_power_off(); return 1; }
    memc_power_on();

    memset(&v32hw_cpu, 0, sizeof v32hw_cpu);
    for (int i = 0; i < 16; i++) v32hw_cpu.r[i] = REG(i);
    v32hw_cpu.pc = BIOS_START_OFFSET;
    memset(&v32hw_stats, 0, sizeof v32hw_stats);
    v32trace_power_on();
    on = 1;
    return 0;
}

// ---- running ----

static void end_frame(void)
{
    v32_cpu *c = &v32hw_cpu;
    SYSPORTSET(TIM_CycleCounter, c->cyc);
    for (int i = 0; i < 16; i++) REG(i) = c->r[i];
    REG(IP) = (int32_t)c->pc;
    update_frame();
    c->cyc = 0;
    if (branchflag) {                                   // V32TRACE starts the cartridge again after a trap
        branchflag = FALSE;
        for (int i = 0; i < 16; i++) c->r[i] = REG(i);
        c->pc = rom_offset;
    }
}

static int run(int limit)
{
    if (!on) return V32_OFF;
    if (v32core_halted) { end_frame(); return V32_HALTED; }     // the console goes on: clock, sound
    int how = v32hw_run(limit);
    if (how == CPU_NEEDS_CART) return V32_NEEDS_CART;
    if (how == CPU_HLT) { v32core_halted = 1; return V32_HALTED; }
    if (how == CPU_WAIT) waitflag = TRUE;
    if (how != CPU_MORE || v32hw_cpu.cyc >= (int)cycles_per_frame) end_frame();
    return V32_RAN;
}

int v32_run_frame(void) { return run((int)cycles_per_frame); }

int v32_step(int n)
{
    int limit = v32hw_cpu.cyc + n;
    return run(limit < (int)cycles_per_frame ? limit : (int)cycles_per_frame);
}

void v32_connect(int pad, int yes) { if (on && pad >= 0 && pad < V32_NUM_GAMEPADS && gamepad[pad].connected != yes) gamepad_connect(pad, yes); }
void v32_button(int pad, int button, int down)
{
    if (!on || pad < 0 || pad >= V32_NUM_GAMEPADS) return;
    gamepad_control(pad, button, down);
    gamepad_publish(pad);
}

const uint32_t *v32_framebuffer(void) { return gpu_pixels(); }
const int16_t  *v32_sound(void)       { return spu_frame_samples(); }

// ---- looking inside ----

void v32_get_regs(v32_regs *o)
{
    memcpy(o->r, v32hw_cpu.r, sizeof o->r);
    o->pc = v32hw_cpu.pc; o->instruction = v32hw_cpu.insn; o->immediate = v32hw_cpu.imm; o->cycle = v32hw_cpu.cyc;
}
void v32_get_stats(v32_stats *o) { *o = v32hw_stats; }

int v32_peek(uint32_t a, uint32_t *w)
{
    uint32_t page = (a >> 28) & 3, off = a & 0x0FFFFFFF;
    if (!on || off >= memory[page].size || !memory[page].data) return 0;
    *w = memory[page].data[off].raw;
    return 1;
}

int v32_port(int type, int i, const char **name, uint32_t *w, int *is_float)
{
    if (!on || type < 0 || type >= NUM_PORT_CATEGORIES || i < 0 || i >= nports[type]) return 0;
    int port = type << 8 | i;
    const data_t *p = ioports[type] + i;
    if (name) *name = (const char *)p->name;
    if (w) *w = port == TIM_CycleCounter ? (uint32_t)v32hw_cpu.cyc : p->value.raw;
    if (is_float) *is_float = port == GPU_DrawingScaleX || port == GPU_DrawingScaleY || port == GPU_DrawingAngle
                           || port == SPU_GlobalVolume || port == SPU_ChannelVolume || port == SPU_ChannelSpeed;
    return 1;
}
