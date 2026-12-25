// Adapted for F-Dec from Ryū, Copyright 2018 Ulf Adams (Apache-2.0).
#ifndef DEXOR_DECIMAL_H
#define DEXOR_DECIMAL_H

/* Only the integer conversion is needed, not the formatting API. */
#define RYU_DECIMAL_ONLY
#include "vendor/ryu/ryu/d2s.c"
#undef RYU_DECIMAL_ONLY

/* The caller has excluded zero, infinities, and NaNs. Java getEnd_HP counts
   every character after '.', even in the exponent. */
static int get_end_hp(double value)
{
    uint64_t bits = double_to_bits(value);
    uint64_t mantissa = bits & ((UINT64_C(1) << 52) - 1);
    uint32_t exponent = (bits >> 52) & 0x7ff;
    floating_decimal_64 decimal;
    if (d2d_small_int(mantissa, exponent, &decimal)) {
        while (decimal.mantissa % 10 == 0) {
            decimal.mantissa /= 10;
            decimal.exponent++;
        }
    } else {
        decimal = d2d(mantissa, exponent);
    }
    int precision = decimalLength17(decimal.mantissa);
    int scientific_exponent = decimal.exponent + precision - 1;
    if (scientific_exponent >= -3 && scientific_exponent < 7)
        return decimal.exponent < 0 ? decimal.exponent : -1;
    int fractional_digits = precision > 1 ? precision - 1 : 1;
    int magnitude = scientific_exponent < 0 ? -scientific_exponent : scientific_exponent;
    int exponent_digits = magnitude >= 100 ? 3 : magnitude >= 10 ? 2 : 1;
    return -(fractional_digits + 1 + (scientific_exponent < 0) + exponent_digits);
}

#endif
