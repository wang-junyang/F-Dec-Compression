// Adapted for F-Dec from Ryū, Copyright 2018 Ulf Adams (Apache-2.0).
#include "encoder.h"
#include <fenv.h>
#include <locale.h>
#include <math.h>
#include "../vendor/ryu/ryu/d2s.c"

#ifdef RYU_OPTIMIZE_SIZE
#error "Ryu requires the official default full tables"
#endif

static int supported_environment(void)
{
    const char *numeric = setlocale(LC_NUMERIC, NULL);
    return numeric &&
           (strcmp(numeric, "C") == 0 || strcmp(numeric, "POSIX") == 0) &&
           fegetround() == FE_TONEAREST;
}

int study_encode(const double *values, const uint8_t *valid, size_t n,
                 struct study_representation *out)
{
    int status = study_prepare_output(values, valid, n, out);
    if (status || !n) return status;
    if (!supported_environment()) return STUDY_ENCODE_ENVIRONMENT;
    for (size_t i = 0; i < n; ++i) {
        if (!valid[i] || !isfinite(values[i])) continue;
        const uint64_t bits = double_to_bits(values[i]);
        const uint64_t mantissa = bits & ((UINT64_C(1) << 52) - 1);
        const uint32_t exponent = (uint32_t) (bits >> 52) & 0x7ff;
        floating_decimal_64 decimal = {0, 0};
        if (mantissa || exponent) {
            if (d2d_small_int(mantissa, exponent, &decimal)) {
                while (decimal.mantissa % 10 == 0) {
                    decimal.mantissa /= 10;
                    decimal.exponent++;
                }
            } else {
                decimal = d2d(mantissa, exponent);
            }
        }
        out[i].integer = bits >> 63 ? -(int64_t) decimal.mantissa : (int64_t) decimal.mantissa;
        out[i].exponent = decimal.exponent;
        /* The sign is only needed separately for zero. It also identifies
         * the tuple layout to the test tools, without changing the study ABI. */
        out[i].factor = bits >> 63 ? -1 : 1;
        out[i].success = 1;
    }
    return STUDY_ENCODE_OK;
}
