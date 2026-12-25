/* PDE adaptation: see LICENSES/BtrBlocks-MIT.txt. */
#include "encoder.h"
#include <math.h>

static const double frac10[] = {
    1e0, 1e-1, 1e-2, 1e-3, 1e-4, 1e-5, 1e-6, 1e-7,
    1e-8, 1e-9, 1e-10, 1e-11, 1e-12, 1e-13, 1e-14, 1e-15,
    1e-16, 1e-17, 1e-18, 1e-19, 1e-20, 1e-21, 1e-22
};

static int encode_one(double value, struct study_representation *out)
{
    if (!isfinite(value)) return 0;
    if (value == 0.0) return !signbit(value);
    double magnitude = fabs(value);
    for (int index = 0; index <= 22; ++index) {
        double factor = frac10[index];
        double scaled = magnitude / factor;
        if (!isfinite(scaled)) continue;
        double rounded = round(scaled);
        if (!isfinite(rounded) || rounded < 0.0 || rounded >= 0x1p63) continue;
        int64_t integer = (int64_t)rounded;
        if ((double)integer * factor != magnitude) continue;
        if (value < 0.0) integer = -integer;
        double restored = (double)integer * factor;
        if (!study_equal_bits(restored, value)) continue;
        out->integer = integer;
        out->exponent = -index;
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
