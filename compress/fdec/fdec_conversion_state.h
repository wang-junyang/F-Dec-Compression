#ifndef FDEC_CONVERSION_STATE_H
#define FDEC_CONVERSION_STATE_H

#include <stdint.h>

struct fdec_conversion {
    int16_t prev_sp;
    double  exp10_prev_sp;
    double  exp10_prev_sp_plus_1;

    int16_t prev_real_gamma;
    double  last_exp_10_ok;
    double  last_exp_10_bad;
};

#endif
