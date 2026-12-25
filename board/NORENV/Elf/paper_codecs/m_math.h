#ifndef M_MATH_H
#define M_MATH_H

#include <stdint.h>
#define LOG10_2 0.30102999566398119802

// Fast exponentiation of 10^i for signed integer exponents.
static inline double m_fastpow10i(int exponent)
{
    static const double powers[] = {1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256};
    if (exponent > 511)
        return INFINITY;
    if (exponent < -511)
        return 0.0;
    unsigned n = exponent < 0 ? (unsigned) -exponent : (unsigned) exponent;
    double value = 1.0;
    for (unsigned i = 0; n; n >>= 1, i++) {
        if (n & 1)
            value = exponent < 0 ? value / powers[i] : value * powers[i];
    }
    return value;
}

// Returns floor(log10(x)) as an integer.
static inline int m_ilog10(double x)
{
    union {double f; uint64_t i;} u = {x};
    int e = ((u.i >> 52) & 0x7ff) - 1023;

    int k = (int) (e * LOG10_2);
    double p = m_fastpow10i(k);
    if (x < p) {
        k--;
    } else if (x >= p * 10.0) {
        k++;
    }

    return k;
}

#endif  // M_MATH_H
