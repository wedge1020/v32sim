#ifndef V32CORE_CPU_H
#define V32CORE_CPU_H
#include "v32core.h"
#include "cpumath.h"
typedef struct {
    int32_t  r[16];
    uint32_t pc, insn, imm;             // insn, imm: the console's instruction and immediate registers
    int      cyc;                       // instructions run in this frame
} v32_cpu;
extern v32_cpu   v32hw_cpu;
extern v32_stats v32hw_stats;                             // hooks_none.c, or the host's own

enum { CPU_MORE, CPU_WAIT, CPU_HLT, CPU_ERROR, CPU_NEEDS_CART };
extern int v32core_expected;             // v32core.c: a cartridge is on its way (v32_expect_cart)
extern int v32core_halted;               // v32core.c: the program ran HLT
int  v32hw_run(int limit);              // until cyc reaches limit, or something ends the frame
#endif
