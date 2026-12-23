// Sun's acosf and atan2f, as v32m_acosf and v32m_atan2f.
#include <sys/types.h>
#include <math.h>
#include "math/math_private.h"
#undef  __RCSID
#define __RCSID(x)
#define __weak_alias(a, b)
#define u_int32_t uint32_t
#define atanf v32m_atanf
#define __ieee754_acosf  v32m_acosf
#define __ieee754_atan2f v32m_atan2f
float v32m_atanf(float);
#define one one_atan
#include "math/s_atanf.c"
#undef one
#define one one_acos
#define pi pi_acos
#include "math/e_acosf.c"
#undef one
#undef pi
#include "math/e_atan2f.c"
