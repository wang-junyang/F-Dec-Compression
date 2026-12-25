#include "encoder.h"
#include <math.h>

#ifndef STUDY_FDEC_FASTPOW
#error "Select STUDY_FDEC_FASTPOW=0 or 1 at compile time"
#endif
#if STUDY_FDEC_FASTPOW != 0 && STUDY_FDEC_FASTPOW != 1
#error "Invalid FDec power backend"
#endif

/* Default table policy from conversion_core.c; both backends use this table. */
static const double positive_powers[] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10,
    1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20
};

#if STUDY_FDEC_FASTPOW
/* Original integer exponent decomposition and multiplication order. */
static double fast_exp10i(int exponent)
{
    static const double table[] = {1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256};
    double result = 1.0;
    for (int bit = 0; exponent; exponent >>= 1, ++bit) {
        if (exponent & 1) result *= table[bit];
    }
    return result;
}
#endif

static double power10(int exponent)
{
    if (exponent < 0 || exponent > 511) return INFINITY;
    if (exponent <= 20) return positive_powers[exponent];
#if STUDY_FDEC_FASTPOW
    return fast_exp10i(exponent);
#else
    return pow(10.0, (double)exponent);
#endif
}

static int encode_one(double value, struct study_representation *out)
{
    if (!isfinite(value)) return 0;
    if (value == 0.0) return !signbit(value);
    double position = floor(log10(fabs(value)));
    if (!isfinite(position) || position < -1024.0 || position > 1024.0) return 0;
    int sp = (int)position;
    /* Original 15-candidate budget, including across gamma=0. */
    for (int sc = 1; sc <= 15; ++sc) {
        int gamma = sp - sc + 1;
        double factor = power10(gamma >= 0 ? gamma : -gamma);
        if (!isfinite(factor) || factor <= 0.0) continue;
        double scaled = gamma >= 0 ? value / factor : value * factor;
        if (!isfinite(scaled)) continue;
        double rounded = round(scaled);
        if (!isfinite(rounded)) continue;
        double restored = gamma >= 0 ? rounded * factor : rounded / factor;
        if (restored != value) continue;
        if (fabs(rounded) > 999999999999999.0) return 0;
        if (rounded < -0x1p63 || rounded >= 0x1p63) return 0;
        int64_t integer = (int64_t)rounded;
        restored = gamma >= 0 ? (double)integer * factor : (double)integer / factor;
        if (!study_equal_bits(restored, value)) return 0;
        out->integer = integer;
        out->exponent = gamma;
        return 1;
    }
    return 0;
}

int study_encode(const double *values, const uint8_t *valid, size_t n,
                 struct study_representation *out)
{
    int status = study_prepare_output(values, valid, n, out);
    if (status) return status;
    for (size_t i = 0; i < n; ++i)
        if (valid[i]) out[i].success = (uint8_t)encode_one(values[i], &out[i]);
    return STUDY_ENCODE_OK;
}
