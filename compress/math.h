#include <math.h>
#ifdef FDEC_FASTPOW
    #include "m_math.h"
    #define exp10i(x) m_fastpow10i(x)
#else
    #define exp10i(x) pow(10.0, (double) (x))
#endif
    #define ilog10(x) ((int) floor(log10(x)))
