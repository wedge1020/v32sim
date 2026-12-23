// The float instructions, the same on every host: the last bit of a sine, what a NaN looks like, and
// what a float too large for an integer becomes all depend on the C library, the compiler and the CPU
// otherwise. The results are those of the stock ConsoleLogic built with gcc for x86-64 (glibc 2.39).
//
// v32_host_math = 1 leaves all of it to the host instead, as ConsoleLogic does: for comparing with a
// ConsoleLogic built on the same machine.
//
// In a file of their own on purpose: inlined, a C compiler works out constant cases at build time, not
// always with the run-time result.
#ifndef V32CORE_CPUMATH_H
#define V32CORE_CPUMATH_H
#include <stdint.h>
extern int v32_host_math;
int32_t v32_cfi(float);
float v32_sin(float), v32_acos(float), v32_atan2(float, float), v32_log(float), v32_pow(float, float);
float v32_fmod(float, float), v32_floor(float), v32_ceil(float), v32_round(float);
float v32_angle_sin(float), v32_angle_cos(float);       // the GPU's
float v32_nan(float x, float a, float b);               // x = a op b is a NaN: which one

static inline float v32_fadd(float a, float b) { float x = a + b; return x != x ? v32_nan(x, a, b) : x; }
static inline float v32_fsub(float a, float b) { float x = a - b; return x != x ? v32_nan(x, a, b) : x; }
static inline float v32_fmul(float a, float b) { float x = a * b; return x != x ? v32_nan(x, a, b) : x; }
static inline float v32_fdiv(float a, float b) { float x = a / b; return x != x ? v32_nan(x, a, b) : x; }

// math/
float v32m_sinf(float), v32m_cosf(float), v32m_logf(float), v32m_powf(float, float), v32m_acosf(float), v32m_atan2f(float, float);
#endif
