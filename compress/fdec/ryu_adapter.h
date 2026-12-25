#ifndef FDEC_RYU_ADAPTER_H
#define FDEC_RYU_ADAPTER_H

#include <stdint.h>

/* Finite input; return Ryu's shortest decimal without formatting it. */
void ryu_extract(double v, int64_t *integer, int16_t *digits, int16_t *gamma);
/* F-Dec normal path: at most 15 decimal digits in integer. */
double ryu_restore(int64_t integer, int16_t gamma);

#endif
