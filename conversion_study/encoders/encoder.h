#ifndef STUDY_ENCODER_H
#define STUDY_ENCODER_H
#include <stddef.h>
#include <stdint.h>
#include <float.h>
#include <string.h>

#if defined(__FAST_MATH__)
#error "Encoders require strict binary64 floating-point compilation"
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct study_representation {
    int64_t integer;
    int32_t exponent;
    int32_t factor;
    uint8_t success;
    uint8_t reserved[32]; /* Keep the output stride used by the archived measurements. */
};

enum study_encode_status {
    STUDY_ENCODE_OK = 0,
    STUDY_ENCODE_ARGUMENT = 1,
    STUDY_ENCODE_ENVIRONMENT = 2,
    STUDY_ENCODE_FORMAT = 3,
    STUDY_ENCODE_ALLOCATION = 4,
    STUDY_ENCODE_ADAPTER = 5
};

/* One method per library; only this symbol is exported.
 * n==0 accepts NULL arrays. Otherwise all arrays are required, disjoint, and
 * caller owned. valid==0 rejects an entry; every other byte means valid.
 * Every logical output field is initialized inside encode, including failures.
 * Caller uses C locale and round-to-nearest binary64 without FTZ/DAZ; encoders
 * never modify locale or floating environment. API error may leave partial
 * output; per-entry conversion failure is success=0 with return status OK.
 * All methods return an integer and exponent. Ryū also preserves the sign
 * of zero in factor.
 */
__attribute__((visibility("default")))
int study_encode(const double *, const uint8_t *, size_t,
                 struct study_representation *);

static inline int study_prepare_output(const double *values, const uint8_t *valid,
                                       size_t n, struct study_representation *out)
{
    if (n > SIZE_MAX / sizeof *out || n > SIZE_MAX / sizeof *values ||
        (n && (!values || !valid || !out))) return STUDY_ENCODE_ARGUMENT;
    if (n) memset(out, 0, n * sizeof *out);
    return STUDY_ENCODE_OK;
}

static inline int study_equal_bits(double a, double b)
{
    uint64_t x, y;
    memcpy(&x, &a, sizeof x);
    memcpy(&y, &b, sizeof y);
    return x == y;
}

#ifdef __cplusplus
}
static_assert(sizeof(struct study_representation) == 56, "representation ABI");
static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024 && FLT_RADIX == 2, "binary64 required");
#else
_Static_assert(sizeof(struct study_representation) == 56, "representation ABI");
_Static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53 && DBL_MAX_EXP == 1024 && FLT_RADIX == 2, "binary64 required");
#endif
#endif
