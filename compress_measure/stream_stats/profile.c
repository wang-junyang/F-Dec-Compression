#include <math.h>
#include <string.h>
#include "fdec_profile.h"

#ifndef PROFILE_REVERT_LIMIT
#define PROFILE_REVERT_LIMIT 4
#endif

static struct fdec_profile_data data;
static size_t current_run, raw_run;
static int previous_gamma, previous_raw_gamma, input_gamma;
static bool previous_high, current_high, current_special, eligible, attempted;
static struct fdec_profile_point *trace;
static size_t trace_length, trace_index;

void fdec_profile_set_trace(struct fdec_profile_point *points, size_t length)
{
    trace = points;
    trace_length = length;
}

static unsigned log_bin(size_t value)
{
    unsigned bin = 0;
    while (value >>= 1) bin++;
    return bin < 32 ? bin : 31;
}

static void close_run(void)
{
    data.effective_gamma_runs++;
    data.run_length_total += current_run;
    if (current_run > data.run_length_max) data.run_length_max = current_run;
    data.logical_run_log2[log_bin(current_run)]++;
    size_t full = (current_run - 1) / 255;
    data.slot_lengths[255] += full;
    data.slot_lengths[(current_run - 1) % 255 + 1]++;
}

void fdec_profile_begin(double first, int64_t integer, int gamma)
{
    (void) first;
    trace_index = 0;
    if (trace_length) {
        trace[0].encoded_integer = integer;
        trace[0].encoded_gamma = gamma;
        trace[0].kind = 3;
    }
    memset(&data, 0, sizeof(data));
    current_run = raw_run = 1;
    previous_gamma = previous_raw_gamma = gamma;
    previous_high = current_high = false;
    data.effective_gamma[gamma + 512]++;
}

void fdec_profile_value(double value, int64_t integer, int digits, int gamma, bool high)
{
    current_high = high;
    current_special = !isfinite(value);
    ++trace_index;
    if (trace_index < trace_length) {
        trace[trace_index] = (struct fdec_profile_point) {
            .raw_integer = integer, .raw_gamma = gamma, .digits = digits,
            .kind = current_special ? 2 : high ? 1 : 0,
        };
    }
    if (high && !previous_high) data.highprecision_entries++;
    previous_high = high;
    if (!isfinite(value)) return;
    data.converted_values++;
    data.digits[digits < 0 ? 0 : (digits > 23 ? 23 : digits)]++;
    data.raw_gamma[gamma + 512]++;
    if (digits <= 15) data.compact_gamma[gamma + 512]++;
    if (high && digits <= 15) data.compact_candidates_held++;
}

void fdec_profile_gamma_start(int gamma, int previous, bool can_rescale, int digits, int deviation)
{
    input_gamma = gamma;
    if (input_gamma == previous_raw_gamma) raw_run++;
    else {
        data.raw_gamma_runs++;
        data.raw_run_log2[log_bin(raw_run)]++;
        raw_run = 1;
        previous_raw_gamma = input_gamma;
    }
    eligible = can_rescale && gamma > previous && gamma - previous <= 15 - digits;
    attempted = eligible && deviation < PROFILE_REVERT_LIMIT;
    data.reversion_eligible += eligible;
    data.reversion_blocked_limit += eligible && !attempted;
    data.reversion_attempts += attempted;
}

void fdec_profile_gamma_end(int gamma)
{
    bool reverted = gamma != input_gamma;
    if (trace_index < trace_length) trace[trace_index].encoded_gamma = gamma;
    data.reversions += reverted;
    data.reversion_rejected += attempted && !reverted;
    data.effective_gamma[gamma + 512]++;
    if (current_high) data.high_gamma[gamma + 512]++;
    else if (!current_special) data.normal_gamma[gamma + 512]++;
    if (gamma == previous_gamma) current_run++;
    else {
        close_run();
        current_run = 1;
        previous_gamma = gamma;
    }
}

void fdec_profile_integer_value(int64_t value)
{
    if (trace_index < trace_length) trace[trace_index].encoded_integer = value;
    uint64_t magnitude = value < 0 ? -(uint64_t) value : (uint64_t) value;
    unsigned width = magnitude ? 64 - __builtin_clzll(magnitude) : 0;
    if (current_high) data.high_integer_width[width]++;
    else data.normal_integer_width[width]++;
}

void fdec_profile_integer(unsigned required, unsigned packed, bool width_changed, bool special)
{
    if (special) return;
    if (trace_index < trace_length) {
        trace[trace_index].required = required;
        trace[trace_index].packed = packed;
        trace[trace_index].width_changed = width_changed;
    }
    data.required_width[required]++;
    data.packed_width[packed]++;
    data.required_width_sum += required;
    data.packed_width_sum += packed;
    if (current_high) {
        data.high_required_width[required]++;
        data.high_packed_width[packed]++;
    } else {
        data.normal_required_width[required]++;
        data.normal_packed_width[packed]++;
    }
}

void fdec_profile_end(void)
{
    close_run();
    data.raw_gamma_runs++;
    data.raw_run_log2[log_bin(raw_run)]++;
}

const struct fdec_profile_data *fdec_profile_get(void)
{
    return &data;
}
