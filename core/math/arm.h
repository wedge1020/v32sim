// Included first in Arm's files: their functions under the core's own names, so that they are used
// whatever the C library brings.
#include <math.h>
#define sinf v32m_sinf
#define cosf v32m_cosf
#define logf v32m_logf
#define powf v32m_powf
#define WANT_ERRNO 0
#define WANT_ERRNO_UFLOW 0
#define TOINT_INTRINSICS 0
#define USE_GLIBC_ABI 0
