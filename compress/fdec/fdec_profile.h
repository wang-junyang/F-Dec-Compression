#ifndef FDEC_PROFILE_H
#define FDEC_PROFILE_H

#define FDEC_STATS_FIELDS(X) \
    X(bits_first_value) \
    X(bits_stream_header) \
    X(bits_gamma_padding) \
    X(bits_gamma_run_slots) \
    X(bits_gamma_small_change) \
    X(bits_gamma_large_change) \
    X(bits_integer_prefix) \
    X(bits_integer_width_fields) \
    X(bits_integer_payload) \
    X(bits_nan) \
    X(bits_pos_inf) \
    X(bits_neg_inf) \
    X(bits_normal_integer) \
    X(bits_highprecision_integer) \
    X(num_normal_values) \
    X(num_highprecision_values) \
    X(num_special_values) \
    X(num_gamma_reversion_attempts) \
    X(num_gamma_reversions)

#ifdef FDEC_PROFILE
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROFILE(call) fdec_profile_##call
void fdec_profile_begin(double first, int64_t integer, int gamma);
void fdec_profile_value(double value, int64_t integer, int digits, int gamma, bool high);
void fdec_profile_gamma_start(int gamma, int previous, bool can_rescale, int digits, int deviation);
void fdec_profile_gamma_end(int gamma);
void fdec_profile_integer_value(int64_t value);
void fdec_profile_integer(unsigned required, unsigned packed, bool width_changed, bool special);
void fdec_profile_end(void);

/* Optional caller-owned trace. The first value is stored raw; start at index 1. */
struct fdec_profile_point {
    int64_t raw_integer, encoded_integer;
    int16_t raw_gamma, encoded_gamma, digits;
    uint8_t kind, required, packed, width_changed;  /* 0 normal, 1 high, 2 special */
};
void fdec_profile_set_trace(struct fdec_profile_point *points, size_t length);

/* All fields are size_t; read the schema from profile.c in the experiment. */
struct fdec_profile_data {
    size_t converted_values, compact_candidates_held, highprecision_entries;
    size_t reversion_eligible, reversion_blocked_limit, reversion_attempts, reversions, reversion_rejected;
    size_t raw_gamma_runs, effective_gamma_runs, run_length_total, run_length_max;
    size_t required_width_sum, packed_width_sum;
    size_t digits[24], raw_gamma[1024], effective_gamma[1024];
    size_t required_width[65], packed_width[65];
    size_t normal_required_width[65], normal_packed_width[65];
    size_t high_required_width[65], high_packed_width[65];
    size_t normal_integer_width[65], high_integer_width[65];
    size_t slot_lengths[256], logical_run_log2[32];
    size_t raw_run_log2[32];
    size_t compact_gamma[1024], normal_gamma[1024], high_gamma[1024];
};
const struct fdec_profile_data *fdec_profile_get(void);
#else
#define PROFILE(call) do {} while (0)
#endif

#endif
