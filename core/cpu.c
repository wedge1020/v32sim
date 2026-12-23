// The CPU of hosts that use v32core.h: an interpreter that runs up to the end of a frame. (v32sim has its
// own, in src/decode.c, which can stop at every instruction and show what it does.) The instructions
// are those of V32toC's interpreter, which follows ConsoleLogic and is tested against it.
#include "defines.h"
#include "cpu.h"

v32_cpu  v32hw_cpu;

enum {
    OP_HLT, OP_WAIT, OP_JMP, OP_CALL, OP_RET, OP_JT, OP_JF, OP_IEQ, OP_INE,
    OP_IGT, OP_IGE, OP_ILT, OP_ILE, OP_FEQ, OP_FNE, OP_FGT, OP_FGE, OP_FLT,
    OP_FLE, OP_MOV, OP_LEA, OP_PUSH, OP_POP, OP_IN, OP_OUT, OP_MOVS, OP_SETS,
    OP_CMPS, OP_CIF, OP_CFI, OP_CIB, OP_CFB, OP_NOT, OP_AND, OP_OR, OP_XOR,
    OP_BNOT, OP_SHL, OP_IADD, OP_ISUB, OP_IMUL, OP_IDIV, OP_IMOD, OP_ISGN, OP_IMIN,
    OP_IMAX, OP_IABS, OP_FADD, OP_FSUB, OP_FMUL, OP_FDIV, OP_FMOD, OP_FSGN, OP_FMIN,
    OP_FMAX, OP_FABS, OP_FLR, OP_CEIL, OP_ROUND, OP_SIN, OP_ACOS, OP_ATAN2, OP_LOG,
    OP_POW
};

static inline float   F(int32_t i) { float f; memcpy(&f, &i, 4); return f; }
static inline int32_t B(float f)   { int32_t i; memcpy(&i, &f, 4); return i; }

static inline int32_t shift(int32_t a, int32_t n)
{
    if (n > 0) return (int32_t)((uint32_t)a << (n & 31));
    if (n < 0) return (int32_t)((uint32_t)a >> ((-(int64_t)n) & 31));
    return a;
}

static int needs_cart;                                  // the program wants to know about a cartridge that is still on its way

// Everything but a plain RAM access. The bus ignores the top two address bits.
static __attribute__((noinline)) int read_other(uint32_t a, int32_t *v)
{
    uint32_t page = (a >> 28) & 3, off = a & 0x0FFFFFFF;
    if (page == V32_PAGE_CART && v32core_expected) { needs_cart = 1; return 0; }
    if (page != 3) {
        if (off >= memory[page].size) return 0;         // nothing in it: size 0
        *v = memory[page].data[off].i32;
        return 1;
    }
    word_t *w = memory_get(a, FALSE);
    if (!w || sys_error != ERROR_NONE) return 0;
    *v = w->i32;
    return 1;
}

static __attribute__((noinline)) int write_other(uint32_t a, int32_t v)
{
    uint32_t page = (a >> 28) & 3, off = a & 0x0FFFFFFF;
    if (page == 0 && off < V32_RAMWORDS) { memory[0].data[off].i32 = v; return 1; }
    if (page != 3) return 0;
    memory_set(a, (uint32_t)v, FALSE);
    return sys_error == ERROR_NONE;
}

// Does this port tell the program, or let it use, what is in the cartridge?
static inline int port_of_cart(int port, int32_t v, int out)
{
    return port >> 8 == CAR_Connected >> 8 || (out && v >= 0 && (port == GPU_SelectedTexture || port == SPU_SelectedSound || port == SPU_ChannelAssignedSound));
}

static inline int port_is_float(int port)
{
    return port == GPU_DrawingScaleX || port == GPU_DrawingScaleY || port == GPU_DrawingAngle
        || port == SPU_GlobalVolume  || port == SPU_ChannelVolume || port == SPU_ChannelSpeed;
}

#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define STOP(c, ip) do { err = (c); err_ip = (ip); goto error; } while (0)
#define RD(v, a)    do { uint32_t a_ = (uint32_t)(a); if (LIKELY(a_ < V32_RAMWORDS)) (v) = ram[a_].i32; \
                         else if (!read_other(a_, &(v))) STOP(ERROR_MEMORY_READ, next); } while (0)
#define WR(a, v)    do { uint32_t a_ = (uint32_t)(a); if (LIKELY(a_ < V32_RAMWORDS)) ram[a_].i32 = (v); \
                         else if (!write_other(a_, (v))) STOP(ERROR_MEMORY_WRITE, next); } while (0)
#define D           r[d]
#define S           r[s]

// TRACING as a constant: the usual run does not pay for it
static inline __attribute__((always_inline)) int run(int limit, int tracing)
{
    v32_cpu *cpu = &v32hw_cpu;
    int32_t *r = cpu->r, err = 0;
    uint32_t pc = cpu->pc, next = pc, insn = cpu->insn, imm = cpu->imm, err_ip = 0;
    int cyc = cpu->cyc, how = CPU_MORE;
    word_t *ram = memory[V32_PAGE_RAM].data;
    const word_t *code = NULL;                          // the page being run from
    uint32_t codewords = 0, codepage = ~0u;

    while (cyc < limit) {
        cyc++;
        next = pc + 1;
        uint32_t off = pc & 0x0FFFFFFF;
        if (UNLIKELY(pc >> 28 != codepage)) {
            codepage = pc >> 28;
            code = memory[codepage & 3].data;
            codewords = (codepage & 3) == V32_PAGE_MEMC ? 0 : memory[codepage & 3].size;    // the card: word by word
        }
        int32_t B_;                                     // the second operand
        if (LIKELY(off + 1 < codewords)) {
            insn = code[off].raw;
            if (insn & 0x02000000) { next++; imm = code[off + 1].raw; }
        } else {
            int32_t w;
            RD(w, pc);
            insn = (uint32_t)w;
            if (insn & 0x02000000) { next++; RD(w, pc + 1); imm = (uint32_t)w; }
        }
        if (tracing) {
            for (int i = 0; i < 16; i++) REG(i) = r[i];
            REG(IP) = (int32_t)pc; REG(IR) = (int32_t)insn;
            v32trace_instr(pc);
        }
        int hasimm = (insn >> 25) & 1;
        int d = (insn >> 21) & 15, s = (insn >> 17) & 15, port = insn & 0x7FF;
        int32_t v;
        uint32_t to = next;
        B_ = hasimm ? (int32_t)imm : S;
#define FB F(B_)

        switch (insn >> 26) {
        case OP_HLT:  pc = next; how = CPU_HLT;  goto leave;
        case OP_WAIT: pc = next; how = CPU_WAIT; goto leave;
        case OP_JMP:  to = hasimm ? imm : (uint32_t)D; break;
        case OP_CALL:
            r[15]--; if (r[15] < 0) STOP(ERROR_STACK_OVERFLOW, next);
            WR(r[15], (int32_t)next);
            to = hasimm ? imm : (uint32_t)D; break;
        case OP_RET:
            RD(v, r[15]);
            r[15]++; if (r[15] > RAM_FINAL_ADDR) STOP(ERROR_STACK_UNDERFLOW, (uint32_t)v);
            to = (uint32_t)v; break;
        case OP_JT:   if (D)  to = (uint32_t)B_; break;
        case OP_JF:   if (!D) to = (uint32_t)B_; break;
        case OP_IEQ:  D = D == B_; break;
        case OP_INE:  D = D != B_; break;
        case OP_IGT:  D = D >  B_; break;
        case OP_IGE:  D = D >= B_; break;
        case OP_ILT:  D = D <  B_; break;
        case OP_ILE:  D = D <= B_; break;
        case OP_FEQ:  D = F(D) == FB; break;
        case OP_FNE:  D = F(D) != FB; break;
        case OP_FGT:  D = F(D) >  FB; break;
        case OP_FGE:  D = F(D) >= FB; break;
        case OP_FLT:  D = F(D) <  FB; break;
        case OP_FLE:  D = F(D) <= FB; break;
        case OP_LEA:  D = hasimm ? S + (int32_t)imm : S; break;
        case OP_MOV: {
            int32_t I = hasimm ? (int32_t)imm : 0;
            switch ((insn >> 14) & 7) {
            case 0: D = I; break;
            case 1: D = S; break;
            case 2: RD(v, I);     D = v; break;
            case 3: RD(v, S);     D = v; break;
            case 4: RD(v, S + I); D = v; break;
            case 5: WR(I, S);     break;
            case 6: WR(D, S);     break;
            case 7: WR(D + I, S); break;
            }
            break; }
        case OP_PUSH:
            v = D;
            r[15]--; if (r[15] < 0) STOP(ERROR_STACK_OVERFLOW, next);
            WR(r[15], v); break;
        case OP_POP:
            RD(v, r[15]); D = v;
            r[15]++; if (r[15] > RAM_FINAL_ADDR) STOP(ERROR_STACK_UNDERFLOW, next); break;
        case OP_IN:
            if (port == TIM_CycleCounter) { D = cyc; break; }
            if (UNLIKELY(v32core_expected) && port_of_cart(port, 0, 0)) { needs_cart = 1; goto error; }
            v = IPORTGET(port);
            if (sys_error != ERROR_NONE) STOP(sys_error, next);
            D = v; break;
        case OP_OUT:
            if (UNLIKELY(v32core_expected) && port_of_cart(port, B_, 1)) { needs_cart = 1; goto error; }
            if (port_is_float(port)) FPORTSET(port, FB); else PORTSET(port, B_);
            if (sys_error != ERROR_NONE) STOP(sys_error, next);
            break;
        case OP_MOVS:                                   // MOVS, SETS and CMPS stay put to repeat
            RD(v, r[12]); WR(r[13], v);
            r[13]++; r[12]++; if (r[11] > 0) r[11]--; if (r[11] > 0) to = pc; break;
        case OP_SETS:
            WR(r[13], r[12]);
            r[13]++; if (r[11] > 0) r[11]--; if (r[11] > 0) to = pc; break;
        case OP_CMPS:
            RD(v, r[13]); D = v; RD(v, r[12]); D -= v;
            if (D == 0) { r[13]++; r[12]++; if (r[11] > 0) r[11]--; if (r[11] > 0) to = pc; }
            break;
        case OP_CIF:  D = B((float)D); break;
        case OP_CFI:  D = v32_cfi(F(D)); break;
        case OP_CIB:  D = D != 0; break;
        case OP_CFB:  D = F(D) != 0.0f; break;
        case OP_NOT:  D = ~D; break;
        case OP_AND:  D &= B_; break;
        case OP_OR:   D |= B_; break;
        case OP_XOR:  D ^= B_; break;
        case OP_BNOT: D = !D; break;
        case OP_SHL:  D = shift(D, B_); break;
        case OP_IADD: D += B_; break;
        case OP_ISUB: D -= B_; break;
        case OP_IMUL: D *= B_; break;
        case OP_IDIV: if (!B_) STOP(ERROR_DIVISION, next); D = B_ == -1 ? -D : D / B_; break;
        case OP_IMOD: if (!B_) STOP(ERROR_DIVISION, next); D = B_ == -1 ? 0 : D % B_; break;
        case OP_ISGN: D = -D; break;
        case OP_IMIN: if (B_ < D) D = B_; break;
        case OP_IMAX: if (D < B_) D = B_; break;
        case OP_IABS: D = D < 0 ? -D : D; break;
        case OP_FADD: D = B(v32_fadd(F(D), FB)); break;
        case OP_FSUB: D = B(v32_fsub(F(D), FB)); break;
        case OP_FMUL: D = B(v32_fmul(F(D), FB)); break;
        case OP_FDIV: if (FB == 0.0f) STOP(ERROR_DIVISION, next); D = B(v32_fdiv(F(D), FB)); break;
        case OP_FMOD: if (FB == 0.0f) STOP(ERROR_DIVISION, next); D = B(v32_fmod(F(D), FB)); break;
        case OP_FSGN: D = B(-F(D)); break;
        case OP_FMIN: if (FB < F(D)) D = B_; break;
        case OP_FMAX: if (F(D) < FB) D = B_; break;
        case OP_FABS: D = B(fabsf(F(D))); break;
        case OP_FLR:  D = B(v32_floor(F(D))); break;
        case OP_CEIL: D = B(v32_ceil(F(D))); break;
        case OP_ROUND:D = B(v32_round(F(D))); break;
        case OP_SIN:  D = B(v32_sin(F(D))); break;
        case OP_ACOS: if (F(D) < -1.0f || F(D) > 1.0f) STOP(ERROR_ARC_COSINE, next); D = B(v32_acos(F(D))); break;
        case OP_ATAN2:if (F(D) == 0.0f && F(S) == 0.0f) STOP(ERROR_ARC_TANGENT_2, next); D = B(v32_atan2(F(D), F(S))); break;
        case OP_LOG:  if (F(D) <= 0.0f) STOP(ERROR_LOGARITHM, next); D = B(v32_log(F(D))); break;
        case OP_POW:  if (F(D) < 0.0f && truncf(F(S)) != F(S)) STOP(ERROR_POWER, next); D = B(v32_pow(F(D), F(S))); break;
        }
        pc = to;
    }
    goto leave;

error:
    if (needs_cart) {                                   // the same instruction again once it is in
        needs_cart = 0;
        sys_error = ERROR_NONE;
        cyc--;
        how = CPU_NEEDS_CART;
        goto leave;
    }
    if (tracing) {
        for (int i = 0; i < 16; i++) REG(i) = r[i];
        REG(IP) = (int32_t)pc;
        v32trace_cpu_error(err, pc);
    }
                                                        // the BIOS handles it, from the next frame on
    r[0] = err; r[1] = (int32_t)err_ip; r[2] = (int32_t)insn; r[3] = (int32_t)imm; r[14] = r[15] = RAM_FINAL_ADDR;
    sys_error = ERROR_NONE; pc = BIOS_ERROR_OFFSET;
    how = CPU_ERROR;
leave:
    cpu->pc = pc; cpu->cyc = cyc; cpu->insn = insn; cpu->imm = imm;
    return how;
}

int v32hw_run(int limit) { return v32trace_on ? run(limit, 1) : run(limit, 0); }

// ---- disassembly, for the debug panel ----

static const char opname[64][6] = {
    "HLT", "WAIT", "JMP", "CALL", "RET", "JT", "JF", "IEQ", "INE", "IGT", "IGE", "ILT", "ILE", "FEQ", "FNE", "FGT",
    "FGE", "FLT", "FLE", "MOV", "LEA", "PUSH", "POP", "IN", "OUT", "MOVS", "SETS", "CMPS", "CIF", "CFI", "CIB", "CFB",
    "NOT", "AND", "OR", "XOR", "BNOT", "SHL", "IADD", "ISUB", "IMUL", "IDIV", "IMOD", "ISGN", "IMIN", "IMAX", "IABS", "FADD",
    "FSUB", "FMUL", "FDIV", "FMOD", "FSGN", "FMIN", "FMAX", "FABS", "FLR", "CEIL", "ROUND", "SIN", "ACOS", "ATAN2", "LOG", "POW" };
static const char regname[16][4] = { "R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "R8", "R9", "R10", "CR", "SR", "DR", "BP", "SP" };

static const char *offset(char *buf, const char *base, int32_t i)
{
    sprintf(buf, "[%s%c%u]", base, i < 0 ? '-' : '+', i < 0 ? 0u - (uint32_t)i : (uint32_t)i);
    return buf;
}

const char *v32_disassemble(uint32_t address, int *words)
{
    static char out[64];
    char a[24], n[12] = "";
    uint32_t w, imm = 0;
    *words = 1;
    if (!v32_peek(address, &w)) return "(nothing here)";
    int has = (w >> 25) & 1, op = w >> 26, port = w & 0x7FF;
    if (has) { v32_peek(address + 1, &imm); *words = 2; sprintf(n, "0x%X", (unsigned)imm); }
    const char *d = regname[(w >> 21) & 15], *s = regname[(w >> 17) & 15], *b = has ? n : s;
    if (op == OP_OUT || op == OP_IN) {
        const char *name = "?";
        v32_port(port >> 8, port & 255, &name, NULL, NULL);
        if (op == OP_IN) snprintf(out, sizeof out, "IN %s, %s", d, name);
        else             snprintf(out, sizeof out, "OUT %s, %s", name, b);
    } else if (op == OP_MOV) {
        switch ((w >> 14) & 7) {
        case 0: snprintf(out, sizeof out, "MOV %s, %s", d, n); break;
        case 1: snprintf(out, sizeof out, "MOV %s, %s", d, s); break;
        case 2: snprintf(out, sizeof out, "MOV %s, [%s]", d, n); break;
        case 3: snprintf(out, sizeof out, "MOV %s, [%s]", d, s); break;
        case 4: snprintf(out, sizeof out, "MOV %s, %s", d, offset(a, s, (int32_t)imm)); break;
        case 5: snprintf(out, sizeof out, "MOV [%s], %s", n, s); break;
        case 6: snprintf(out, sizeof out, "MOV [%s], %s", d, s); break;
        case 7: snprintf(out, sizeof out, "MOV %s, %s", offset(a, d, (int32_t)imm), s); break;
        }
    } else if (op == OP_LEA)
        snprintf(out, sizeof out, "LEA %s, %s", d, has ? offset(a, s, (int32_t)imm) : s);
    else if (op == OP_HLT || op == OP_WAIT || op == OP_RET || op == OP_MOVS || op == OP_SETS)
        snprintf(out, sizeof out, "%s", opname[op]);
    else if (op == OP_JMP || op == OP_CALL)
        snprintf(out, sizeof out, "%s %s", opname[op], has ? n : d);
    else if (op == OP_PUSH || op == OP_POP || op == OP_CMPS || (op >= OP_CIF && op <= OP_CFB) || op == OP_NOT || op == OP_BNOT
             || op == OP_ISGN || op == OP_IABS || op == OP_FSGN || (op >= OP_FABS && op <= OP_ACOS) || op == OP_LOG)
        snprintf(out, sizeof out, "%s %s", opname[op], d);
    else
        snprintf(out, sizeof out, "%s %s, %s", opname[op], d, b);
    return out;
}
