// Adapted for F-Dec from Ryū, Copyright 2018 Ulf Adams (Apache-2.0).
#include "ryu_adapter.h"

#include <stdlib.h>

/* Reuse the vendored Ryū decimal tuple. */
#include "vendor/ryu/ryu/d2s.c"

void ryu_extract(double v, int64_t *integer, int16_t *digits, int16_t *gamma)
{
    const uint64_t bits = double_to_bits(v);
    const uint64_t mantissa = bits & ((1ULL << 52) - 1);
    const uint32_t exponent = (uint32_t) ((bits >> 52) & 0x7ff);
    if (exponent == 0 && mantissa == 0) {
        *integer = 0;
        *digits = 1;
        *gamma = 0;
        return;
    }

    floating_decimal_64 dec;
    if (d2d_small_int(mantissa, exponent, &dec)) {
        while (dec.mantissa % 10 == 0) {
            dec.mantissa /= 10;
            dec.exponent++;
        }
    } else {
        dec = d2d(mantissa, exponent);
    }
    *integer = bits >> 63 ? -(int64_t) dec.mantissa : (int64_t) dec.mantissa;
    *digits = (int16_t) decimalLength17(dec.mantissa);
    *gamma = (int16_t) dec.exponent;
}

double ryu_restore(int64_t integer, int16_t gamma)
{
    /* F-Dec calls this only for normal integers of at most 15 digits.
       These integers and the powers 10^0 through 10^22 are exact in binary64,
       so a single multiply/divide is correctly rounded from the decimal. */
    static const double powers[] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7,
        1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
        1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22,
    };
    if (gamma >= 0 && gamma <= 22)
        return integer * powers[gamma];
    if (gamma < 0 && gamma >= -22)
        return integer / powers[-gamma];

    /* Correct decimal parsing is part of shortest-decimal round trips.
       A binary multiply/divide alone can introduce double rounding. */
    char text[32], reverse[20];
    char *p = text;
    uint64_t magnitude;
    if (integer < 0) {
        *p++ = '-';
        magnitude = (uint64_t) -integer;
    } else {
        magnitude = (uint64_t) integer;
    }
    int n = 0;
    do {
        reverse[n++] = (char) ('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    while (n)
        *p++ = reverse[--n];
    *p++ = 'e';
    unsigned e = gamma < 0 ? (unsigned) -gamma : (unsigned) gamma;
    if (gamma < 0)
        *p++ = '-';
    n = 0;
    do {
        reverse[n++] = (char) ('0' + e % 10);
        e /= 10;
    } while (e);
    while (n)
        *p++ = reverse[--n];
    *p = '\0';
    return strtod(text, NULL);
}
