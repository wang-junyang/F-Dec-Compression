/* PDE adaptation: see LICENSES/BtrBlocks-MIT.txt. */
#ifndef FDEC_DECIMAL_H
#define FDEC_DECIMAL_H

#include "fdec_conversion_state.h"
#include "codec_math.h"
#include "utils.h"

#ifdef RYU
    #include "ryu_adapter.h"
#endif
#if defined(RYU) && defined(PDE)
    #error "Select only one conversion method"
#endif
#if defined(FDEC_FASTPOW) && (defined(RYU) || defined(PDE))
    #error "FDEC_FASTPOW requires the F-Dec conversion"
#endif
#if defined(PDE_PROFILE) && !defined(PDE)
    #error "PDE_PROFILE requires PDE"
#endif

#define EXACT_SIGNIFICAND_COUNT 15
#define FDEC_MANTISSA_MAX INT64_C(1000000000000000)

static inline struct fdec_conversion fdec_conversion_initial(void)
{
    return (struct fdec_conversion) {
        .exp10_prev_sp = 1.0, .exp10_prev_sp_plus_1 = 10.0,
        .last_exp_10_ok = 1.0, .last_exp_10_bad = 10.0,
    };
}

static inline double pow_10i(int i);

static inline int16_t get_start_significand_position(double v)
{
    DEBUG_ASSERT(v >= 0);
    if (v == 0.0)
        return 0;
    else
        return ilog10(v);
}

#ifdef RYU
static inline void extract_components_inexact(
    struct fdec_conversion *comp,
    double v,
    int64_t *integer,
    int16_t *significand_count,
    int16_t *gamma
) {
    (void) comp;
    ryu_extract(v, integer, significand_count, gamma);
}

static inline double restore_double_inexact(int64_t v_int, int16_t gamma)
{
    return ryu_restore(v_int, gamma);
}

#elif defined(PDE)
/* Floating-point to integer conversion using PDE method (in BtrBlocks). */
#ifdef PDE_PROFILE
struct pde_profile {
    uint64_t calls;
    uint64_t hits;
    uint64_t search_trials;
    uint64_t range_stops;
    uint64_t search_matches;
    uint64_t cached_scale_valid;
    uint64_t coarser_checks;
} pde_counts;
#define PDE_COUNT(field) (pde_counts.field++)
#else
#define PDE_COUNT(field) ((void) 0)
#endif

static const double frac10_arr[23] = {
    1e0,   1e-1,  1e-2,  1e-3,  1e-4,  1e-5,  1e-6,  1e-7,
    1e-8,  1e-9,  1e-10, 1e-11, 1e-12, 1e-13, 1e-14, 1e-15,
    1e-16, 1e-17, 1e-18, 1e-19, 1e-20, 1e-21, 1e-22,
};

static inline double frac10(int i)
{
    if (i >= 0 && i <= 22)
        return frac10_arr[i];
    return exp10i(-i);
}

static inline void extract_components_inexact(
    struct fdec_conversion *comp,
    double   v,
    int64_t *_integer,
    int16_t *_significand_count,
    int16_t *_gamma
) {
    DEBUG_ASSERT(!isnan(v) && !isinf(v));

    PDE_COUNT(calls);
    // Reuse the last successful scale if the adjacent coarser one still fails.
    double scaled_v_ok_rounded = round(v / comp->last_exp_10_ok);
    if (scaled_v_ok_rounded * comp->last_exp_10_ok == v
        && fabs(scaled_v_ok_rounded) < 0x1p63) {
        PDE_COUNT(cached_scale_valid);
        if (comp->prev_real_gamma == 0
            || (PDE_COUNT(coarser_checks),
                round(v / comp->last_exp_10_bad) * comp->last_exp_10_bad != v)) {
            PDE_COUNT(hits);
            *_integer = (int64_t) scaled_v_ok_rounded;
            *_significand_count = get_start_significand_position(fabs(v)) - comp->prev_real_gamma + 1;
            *_gamma = comp->prev_real_gamma;
            return;
        }
    }

    double dbl = fabs(v);
    for (int16_t gamma = 0; gamma >= -22; gamma--) {
        PDE_COUNT(search_trials);
        double exp_10i = frac10(-gamma);
        double rounded = round(dbl / exp_10i);
        // Finer scales only increase the magnitude; keep the cast in range.
        if (rounded >= 0x1p63) {
            PDE_COUNT(range_stops);
            break;
        }
        double orig = rounded * exp_10i;
        if (orig == dbl) {
            PDE_COUNT(search_matches);
            comp->prev_real_gamma = gamma;
            comp->last_exp_10_ok = exp_10i;
            comp->last_exp_10_bad = gamma == 0 ? 1.0 : frac10(-gamma - 1);
            *_integer = (int64_t) (v < 0 ? -rounded : rounded);
            *_significand_count = get_start_significand_position(dbl) - gamma + 1;
            *_gamma = gamma;
            return;
        }
    }

    // Use significand_count == 23 to indicate failure.
    *_integer = 0;
    *_significand_count = 23;
    *_gamma = 0;
}

static inline double restore_double_inexact(int64_t v_int, int16_t gamma)
{
    return v_int * frac10(-gamma);
}

#else

static inline void extract_decimal(
    struct fdec_conversion *comp,
    double   v,
    int64_t *integer,
    int16_t *significand_count,
    int16_t *_gamma,
    bool first
) {
    DEBUG_ASSERT(!isnan(v) && !isinf(v));

    int16_t sp;

    // Quick check for the last successfully extracted starting significand position.
    double v_fabs = fabs(v);
    if (v_fabs < 1e-308 && v != 0.0)
        goto failed;
    if (v_fabs >= comp->exp10_prev_sp && v_fabs < comp->exp10_prev_sp_plus_1) {
        sp = comp->prev_sp;
    }
    else {
#if defined(FDEC_FASTPOW) || defined(NO_LIBM)
        /* The implicit first reference must not depend on the host log10. */
        sp = first ? m_ilog10(v_fabs) : get_start_significand_position(v_fabs);
#else
        (void) first;
        sp = get_start_significand_position(v_fabs);
#endif
        comp->prev_sp = sp;
        if (sp >= 0) {
            comp->exp10_prev_sp = pow_10i(sp);
        } else {
            comp->exp10_prev_sp = 1.0 / pow_10i(-sp);
        }
        comp->exp10_prev_sp_plus_1 = comp->exp10_prev_sp * 10.0;
    }

    // Quick check for the last successfully extracted gamma.
    double scaled_v_ok_rounded, scaled_v_ok_restored;
    if (comp->prev_real_gamma >= 0) {
        scaled_v_ok_rounded = round(v / comp->last_exp_10_ok);
        scaled_v_ok_restored = scaled_v_ok_rounded * comp->last_exp_10_ok;
    } else {
        scaled_v_ok_rounded = round(v * comp->last_exp_10_ok);
        scaled_v_ok_restored = scaled_v_ok_rounded / comp->last_exp_10_ok;
    }
    if (scaled_v_ok_restored == v && fabs(scaled_v_ok_rounded) <= FDEC_MANTISSA_MAX
        && sp >= comp->prev_real_gamma) {
        double scaled_v_bad_rounded, scaled_v_bad_restored;
        if (comp->prev_real_gamma >= -1) {
            scaled_v_bad_rounded = round(v / comp->last_exp_10_bad);
            scaled_v_bad_restored = scaled_v_bad_rounded * comp->last_exp_10_bad;
        } else {
            scaled_v_bad_rounded = round(v * comp->last_exp_10_bad);
            scaled_v_bad_restored = scaled_v_bad_rounded / comp->last_exp_10_bad;
        }
        if (scaled_v_bad_restored != v) {
            *_gamma  = comp->prev_real_gamma;
            *integer = (int64_t) scaled_v_ok_rounded;
            *significand_count = sp - comp->prev_real_gamma + 1;
            return;
        }
    }

    int16_t gamma = sp, min_gamma = sp - EXACT_SIGNIFICAND_COUNT + 1;
    double exp_10, scaled_v, scaled_v_rounded;

    if (gamma >= 0) {
        exp_10           = pow_10i(gamma);
        scaled_v         = v / exp_10;
        scaled_v_rounded = round(scaled_v);

        while (scaled_v_rounded * exp_10 != v) {
            gamma--;
            if (gamma < min_gamma)
                goto failed;
            if (gamma < 0)
                goto neg_gamma;
            exp_10           = pow_10i(gamma);
            scaled_v         = v / exp_10;
            scaled_v_rounded = round(scaled_v);
        }
        goto finish;
    }
    else {
    neg_gamma:
        exp_10           = pow_10i(-gamma);
        scaled_v         = v * exp_10;
        scaled_v_rounded = round(scaled_v);

        while (scaled_v_rounded / exp_10 != v) {
            gamma--;
            if (gamma < min_gamma || gamma < -308)
                goto failed;
            exp_10           = pow_10i(-gamma);
            scaled_v         = v * exp_10;
            scaled_v_rounded = round(scaled_v);
        }
        goto finish;
    }

finish:
    if (!(fabs(scaled_v_rounded) <= FDEC_MANTISSA_MAX))
        goto failed;
    comp->prev_real_gamma = gamma;
    comp->last_exp_10_ok = exp_10;
    comp->last_exp_10_bad = gamma == 308 ? INFINITY : pow_10i(gamma < -1 ? -gamma - 1 : gamma + 1);

    *integer = (int64_t) scaled_v_rounded;
    *significand_count = sp - gamma + 1;
    *_gamma  = gamma;
    return;

failed:
    /* The last trial is not a valid pair. Keep the last successful cache. */
    *integer = 0;
    *significand_count = EXACT_SIGNIFICAND_COUNT + 1;
    *_gamma = 0;
}

static inline void extract_components_inexact(struct fdec_conversion *comp, double v,
    int64_t *integer, int16_t *digits, int16_t *gamma)
{
    extract_decimal(comp, v, integer, digits, gamma, false);
}

static inline double restore_double_inexact(int64_t v_int, int16_t gamma)
{
    if (gamma >= 0) {
        return v_int * pow_10i(gamma);
    } else {
        return v_int / pow_10i(-gamma);
    }
}

#endif  // PDE

static inline double pow_10i(int i)
{
    static const double powers_of_10[] = {
        1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10,
        1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20,
    };
    static const int table_len = sizeof(powers_of_10) / sizeof(powers_of_10[0]);

    DEBUG_ASSERT(i >= 0);

    if (i < table_len) {
        return powers_of_10[i];
    }
    else {
        return exp10i(i);
    }
}

/* Select the decimal path only when this layout can restore the exact input. */
static inline bool fdec_decimal_extract(struct fdec_conversion *comp, double *cached_bound,
                                        double value, int64_t *integer, int16_t *digits,
                                        int16_t *gamma)
{
    double magnitude = fabs(value);
    bool decimal = false;
    if (value == 0.0) {
        decimal = !signbit(value);
    } else if (magnitude >= 1e-290 && magnitude <= 1e300) {
        /* A much larger next value can make the cached scale overflow a cast. */
        if (magnitude > *cached_bound) {
            comp->prev_real_gamma = 0;
            /* Bypass the stale cache, even if the new value is an integer. */
            comp->last_exp_10_ok = INFINITY;
        }
        extract_components_inexact(comp, value, integer, digits, gamma);
        decimal = *digits <= EXACT_SIGNIFICAND_COUNT
               && *integer >= -FDEC_MANTISSA_MAX && *integer <= FDEC_MANTISSA_MAX
               && restore_double_inexact(*integer, *gamma) == value;
        if (comp->prev_real_gamma < 0)
            *cached_bound = 1e16 / comp->last_exp_10_ok;
        else
            *cached_bound = 1e16 * comp->last_exp_10_ok;
    }
    return decimal;
}

#endif  // FDEC_DECIMAL_H
