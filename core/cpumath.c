// The functions behind the float instructions: see cpumath.h.
#include "cpumath.h"
#include <math.h>
#include <string.h>

int v32_host_math;
#define HOST(x) do { if (v32_host_math) return (x); } while (0)

static uint32_t bits(float f)     { uint32_t u; memcpy(&u, &f, 4); return u; }
static float    from(uint32_t u)  { float f; memcpy(&f, &u, 4); return f; }
static int      nan_(float f)     { return (bits(f) & 0x7FFFFFFF) > 0x7F800000; }
static float    quiet(float f)    { return from(bits(f) | 0x00400000); }
// what x86 makes of inf - inf and the like (others make a positive NaN)
static float    invalid(void)     { return from(0xFFC00000); }

// Out of range gives 0x80000000, as on x86 (ARM and WebAssembly would saturate).
int32_t v32_cfi(float a)          { HOST((int32_t)a); return a >= -2147483648.0f && a < 2147483648.0f ? (int32_t)a : INT32_MIN; }

float v32_floor(float a)          { HOST(floorf(a)); return nan_(a) ? a : floorf(a); }
float v32_ceil(float a)           { HOST(ceilf(a)); return nan_(a) ? a : ceilf(a); }
float v32_round(float a)          { HOST(roundf(a)); return nan_(a) ? quiet(a) : roundf(a); }
float v32_sin(float a)            { HOST(sinf(a)); return nan_(a) ? quiet(a) : isinf(a) ? invalid() : v32m_sinf(a); }
float v32_acos(float a)           { HOST(acosf(a)); return nan_(a) ? quiet(a) : v32m_acosf(a); }
float v32_log(float a)            { HOST(logf(a)); return nan_(a) ? quiet(a) : v32m_logf(a); }
float v32_atan2(float a, float b) { HOST(atan2f(a, b)); return nan_(b) ? quiet(b) : nan_(a) ? quiet(a) : v32m_atan2f(a, b); }

float v32_pow(float a, float b)
{
    HOST(powf(a, b));
    if (nan_(b)) return a == 1.0f && (bits(b) & 0x00400000) ? 1.0f : quiet(nan_(a) ? a : b);
    return v32m_powf(a, b);
}

float v32_fmod(float a, float b)
{
    HOST(fmodf(a, b));
    if (nan_(a) && nan_(b)) {                           // gcc uses the x87 here: the larger significand wins
        uint32_t x = bits(quiet(a)) & 0x7FFFFFFF, y = bits(quiet(b)) & 0x7FFFFFFF;
        return quiet(x > y || (x == y && bits(a) < bits(b)) ? a : b);
    }
    if (nan_(a) || nan_(b)) return quiet(nan_(a) ? a : b);
    float r = fmodf(a, b);
    return nan_(r) ? invalid() : r;
}

// the result of + - * / when it is a NaN: the first operand that is one
float v32_nan(float x, float a, float b) { return v32_host_math ? x : nan_(a) ? quiet(a) : nan_(b) ? quiet(b) : invalid(); }

float v32_angle_sin(float a)      { return v32_host_math ? sinf(a) : v32m_sinf(a); }
float v32_angle_cos(float a)      { return v32_host_math ? cosf(a) : v32m_cosf(a); }
