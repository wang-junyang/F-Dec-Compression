/* Ported from DeXOR by Chuanyi Lv, Huan Li, Dingyu Yang, Zhongle Xie,
 * Lu Chen, and Christian S. Jensen (SuDIS Group at Zhejiang University).
 * Upstream: https://github.com/SuDIS-ZJU/DeXOR
 *
 * MIT License
 *
 * Copyright (c) 2026 SuDIS Group at Zhejiang University
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "dexor.h"
#include "dexor_decimal.h"

#include "math.h"
#ifdef DEBUG
    #include <time.h>
#endif

static const double powers[] = {
    1e-23, 1e-22, 1e-21, 1e-20, 1e-19, 1e-18, 1e-17, 1e-16,
    1e-15, 1e-14, 1e-13, 1e-12, 1e-11, 1e-10, 1e-9, 1e-8,
    1e-7, 1e-6, 1e-5, 1e-4, 1e-3, 1e-2, 1e-1, 1e0,
    1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20,
    1e21, 1e22, 1e23,
};
static const uint8_t decimal_bits[] = {
    0, 4, 7, 10, 14, 17, 20, 24, 27, 30, 34, 37, 40, 44, 47, 50,
};
static const double equal_eps = 1e-23;
#ifdef DEXOR_EXTENSION_STRICT
/* Single-reference mode:strict, SuDIS-ZJU/DeXOR extension 28cadc2c. */
static const double integer_eps = 1e-8;
#else
static const double integer_eps = 1e-6;
#endif

#ifdef DEBUG
struct stats {
    size_t num_elems;
    size_t compressed_size_bits;
    size_t time_us;
    size_t time_us_decompress;
} stats;

size_t stats_get_field_count(void)
{
    return 4;
}

const char *stats_get_field_name(size_t index)
{
    static const char *const names[] = {
        "num_elems", "compressed_size_bits", "time_us", "time_us_decompress",
    };
    return index < stats_get_field_count() ? names[index] : NULL;
}

size_t *stats_get_field_value_ptr(size_t index)
{
    size_t *fields[] = {
        &stats.num_elems, &stats.compressed_size_bits, &stats.time_us, &stats.time_us_decompress,
    };
    return index < stats_get_field_count() ? fields[index] : NULL;
}

static size_t elapsed_us(struct timespec start, struct timespec end)
{
    return (size_t) (((end.tv_sec - start.tv_sec) * INT64_C(1000000000)
                    + end.tv_nsec - start.tv_nsec) / 1000);
}
#endif

/* The shared buffer writes least significant bits first. Reverse each field
   to use DeXOR's most significant field bit first in the C container. */
static uint64_t reverse_bits(uint64_t v, unsigned width)
{
    v = ((v & UINT64_C(0x5555555555555555)) << 1) | ((v >> 1) & UINT64_C(0x5555555555555555));
    v = ((v & UINT64_C(0x3333333333333333)) << 2) | ((v >> 2) & UINT64_C(0x3333333333333333));
    v = ((v & UINT64_C(0x0f0f0f0f0f0f0f0f)) << 4) | ((v >> 4) & UINT64_C(0x0f0f0f0f0f0f0f0f));
    return __builtin_bswap64(v) >> (64 - width);
}

static void write_field(struct bits_buffer *buf, uint64_t value, unsigned width)
{
    if (width != 0)
        buffer_append(buf, reverse_bits(value, width), width);
}

static uint64_t read_field(struct bits_buffer *buf, unsigned width)
{
    if (width == 0) return 0;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    size_t byte_offset = buf->buf_pos / 8;
    unsigned bit_offset = buf->buf_pos % 8;
    /* Most fields can be read from the current buffer with one word load. */
    if (byte_offset <= BITS_BUFFER_SIZE_BYTES - sizeof(uint64_t) && width + bit_offset <= 64) {
        uint64_t word;
        memcpy(&word, buf->buf + byte_offset, sizeof(word));
        buf->buf_pos += width;
        return reverse_bits(word >> bit_offset, width);
    }
#endif
    return reverse_bits(buffer_read(buf, width), width);
}

static uint64_t double_bits(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static double bits_double(uint64_t bits)
{
    double value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static double power10(int q)
{
    return powers[q + 23];
}

static int compare_eps(double a, double b, double eps)
{
    double diff = a - b;
    if (diff >= eps) return 1;
    if (diff <= -eps) return -1;
    return 0;
}

static bool zero_prefix(double value)
{
    return !(value > equal_eps || value < -equal_eps);
}

static int64_t java_long(double value)
{
    if (value >= -0x1p63 && value < 0x1p63) return (int64_t) value;
    if (isnan(value)) return 0;
    return value > 0 ? INT64_MAX : INT64_MIN;
}

/* Math.round uses the significand directly to round ties toward +infinity. */
static int64_t java_round(double value)
{
    uint64_t bits = double_bits(value);
    unsigned shift = 1074u - (unsigned) ((bits >> 52) & 2047);
    if (shift < 64) {
        int64_t significand = (bits & ((UINT64_C(1) << 52) - 1)) | (UINT64_C(1) << 52);
        if (bits >> 63) significand = -significand;
        return ((significand >> shift) + 1) >> 1;
    }
    return java_long(value);
}

static bool is_integer(double value, double eps)
{
    return compare_eps(value, java_round(value), eps) == 0;
}

static bool scale_matches(double scaled)
{
#ifdef DEXOR_EXTENSION_STRICT
    if (!isfinite(scaled) || fabs(scaled) < integer_eps) return false;
#endif
    return is_integer(scaled, integer_eps);
}

static int get_end(double value, int previous_q)
{
#ifdef DEXOR_EXTENSION_STRICT
    if (value == 0) return 0;
#else
    if (isinf(value)) return -24;
    if (compare_eps(value, 0, equal_eps) == 0) return 0;
#endif
    if (previous_q < -12) {
        double alpha = value / power10(previous_q);
        if (is_integer(alpha, equal_eps) && !is_integer(value / power10(previous_q - 1), equal_eps))
            return previous_q;
        return get_end_hp(value);
    }

    int q = previous_q;
    if (scale_matches(value / power10(q))) {
        while (q < 23 && scale_matches(value / power10(q + 1))) q++;
    } else {
        do {
            q--;
        } while (q >= -23 && !scale_matches(value / power10(q)));
    }
    return q;
}

static int64_t truncate_value(double value)
{
    int64_t rounded = java_round(value);
    if (compare_eps(value, rounded, equal_eps) == 0) return rounded;
    if (value > equal_eps) return java_long(value + integer_eps);
    if (value < -equal_eps) return java_long(value - integer_eps);
    return 0;
}

static void contract_exponent(struct dexor_state *state, int delta, int rho)
{
    if (state->exp_width > 1) {
        int smaller_bias = (1 << (state->exp_width - 2)) - 1;
        if (delta >= -smaller_bias && delta <= smaller_bias)
            state->contract_step++;
        else
            state->contract_step = 0;
        if (state->contract_step == rho) {
            state->exp_width--;
            state->contract_step = 0;
        }
    }
}

static void encode_exception(struct bits_buffer *buf, struct dexor_state *state,
                             double value, int rho)
{
    uint64_t bits = double_bits(value);
    int exponent = (bits >> 52) & 2047;
    int delta = exponent - state->previous_exp;
    int bias = (1 << (state->exp_width - 1)) - 1;
    if (delta >= -bias && delta <= bias) {
        write_field(buf, delta + bias, state->exp_width);
        write_field(buf, bits >> 63, 1);
        write_field(buf, bits, 52);
        contract_exponent(state, delta, rho);
    } else {
        write_field(buf, (1 << state->exp_width) - 1, state->exp_width);
        write_field(buf, bits, 64);
        state->contract_step = 0;
        if (state->exp_width < 10) state->exp_width++;
    }
    state->previous_exp = exponent;
}

static double decode_exception(struct bits_buffer *buf, struct dexor_state *state,
                               const struct dexor_options *options)
{
    int bias = (1 << (state->exp_width - 1)) - 1;
    int delta = (int) read_field(buf, state->exp_width) - bias;
    uint64_t bits;
    if (delta >= -bias && delta <= bias) {
        state->previous_exp += delta;
        bits = read_field(buf, 1) << 63;
        bits |= (uint64_t) state->previous_exp << 52;
        bits |= read_field(buf, 52);
        contract_exponent(state, delta, options->rho);
    } else {
        bits = read_field(buf, 64);
        state->previous_exp = (bits >> 52) & 2047;
        /* The upstream decoder leaves a stale counter at width 10. */
        if (options->checked || state->exp_width < 10) state->contract_step = 0;
        if (state->exp_width < 10) state->exp_width++;
    }
    return bits_double(bits);
}

/* The Java normal path adds two rounded products. The checked mode first
   combines them in decimal when the combined integer and scale are exact. */
static double restore(double alpha, int64_t prefix, int64_t beta, int q, int delta, bool checked)
{
#ifndef DEXOR_EXTENSION_STRICT
    if (checked) {
        static const int64_t prefix_limits[] = {
#define PREFIX_LIMIT(scale) (INT64_C(9007199254740992) / INT64_C(scale))
            PREFIX_LIMIT(1), PREFIX_LIMIT(10), PREFIX_LIMIT(100), PREFIX_LIMIT(1000),
            PREFIX_LIMIT(10000), PREFIX_LIMIT(100000), PREFIX_LIMIT(1000000), PREFIX_LIMIT(10000000),
            PREFIX_LIMIT(100000000), PREFIX_LIMIT(1000000000), PREFIX_LIMIT(10000000000),
            PREFIX_LIMIT(100000000000), PREFIX_LIMIT(1000000000000), PREFIX_LIMIT(10000000000000),
            PREFIX_LIMIT(100000000000000), PREFIX_LIMIT(1000000000000000),
#undef PREFIX_LIMIT
        };
        int64_t limit = prefix_limits[delta];
        if (prefix > -limit && prefix < limit) {
            int64_t scale = (int64_t) power10(delta);
            int64_t integer = prefix * scale + beta;
            if (integer >= -INT64_C(9007199254740992)
                && integer <= INT64_C(9007199254740992))
                return q >= 0 ? integer * power10(q) : integer / power10(-q);
        }
    }
#else
    (void) checked;
    (void) prefix;
    (void) delta;
#endif
    return alpha + beta * power10(q);
}

static bool decimal_xor(struct bits_buffer *buf, struct dexor_state *state,
                        double value, const struct dexor_options *options)
{
    int q = get_end(value, state->previous_q);
    if (q < -20 || q > 11) return false;

    unsigned delta = 0;
    size_t id = 0;
    size_t window_size = options->buffer_bits ? (size_t) 1 << options->buffer_bits : 0;
    double reference = window_size ? options->window[0] : state->previous_value;
    int64_t prefix = 0;
    double alpha = 0;
    /* Java throws if the search crosses the end of the power table. */
    const unsigned max_delta = q <= 8 ? 16 : 24 - q;
    while (delta < max_delta) {
        double pow = power10(q + delta);
        int64_t a = truncate_value(value / pow);
        int64_t b = truncate_value(reference / pow);
        if (a == b) {
            prefix = a;
            alpha = a * pow;
            break;
        }
        delta++;
    }
    if (delta == max_delta && max_delta < 16) return false;
    if (window_size && delta > 0) {
        double pow = power10(q + (int) delta - 1);
        int64_t a = truncate_value(value / pow);
        for (size_t i = 1; delta > 0 && i < window_size; i++) {
            int64_t b = truncate_value(options->window[i] / pow);
            while (delta > 0 && a == b) {
                prefix = a;
                alpha = a * pow;
                id = i;
                if (--delta == 0) break;
                pow = power10(q + (int) delta - 1);
                a = truncate_value(value / pow);
                b = truncate_value(options->window[i] / pow);
            }
        }
    }

    double pow = power10(q);
    int64_t beta = java_round((value - alpha) / pow);
#ifdef DEXOR_EXTENSION_STRICT
    if (delta >= 16 || beta == INT64_MIN) return false;
#else
    if (delta >= 16 || compare_eps(alpha + beta * pow, value, pow) != 0) return false;
#endif
    uint64_t magnitude = beta < 0 ? -(uint64_t) beta : (uint64_t) beta;
    bool same_q = q == state->previous_q;
    bool same_fields = same_q && (int) delta == state->previous_delta;
    bool sign_bit = zero_prefix(alpha);
#ifdef DEXOR_EXTENSION_STRICT
    if (magnitude >> decimal_bits[delta]) return false;
    bool positive = sign_bit ? value > 0 : alpha > 0;
    int64_t signed_beta = positive ? (int64_t) magnitude : -(int64_t) magnitude;
    if (double_bits(alpha + signed_beta * pow) != double_bits(value)) return false;
#else
    if (options->checked) {
        bool reuse_prefix = !window_size && same_fields;
        double decoder_alpha = reuse_prefix ? state->previous_alpha : alpha;
        int64_t decoder_prefix = reuse_prefix ? state->previous_prefix : prefix;
        if (sign_bit != zero_prefix(decoder_alpha)
            || magnitude >= (UINT64_C(1) << decimal_bits[delta])) return false;
        bool positive = sign_bit ? value > 0 : decoder_alpha > 0;
        int64_t signed_beta = positive ? (int64_t) magnitude : -(int64_t) magnitude;
        if (restore(decoder_alpha, decoder_prefix, signed_beta, q, delta, true) != value) return false;
    }
#endif

    /* Pack the original fields in stream order before touching the buffer. */
    uint64_t fields = same_fields ? 2 : same_q;
    unsigned width = 2;
    if (window_size) {
        fields = (fields << options->buffer_bits) | id;
        width += options->buffer_bits;
    }
    if (!same_fields) {
        if (!same_q) {
            fields = (fields << 5) | (unsigned) (q + 20);
            width += 5;
        }
        fields = (fields << 4) | delta;
        width += 4;
        state->previous_q = q;
        state->previous_delta = delta;
        state->previous_alpha = alpha;
        state->previous_prefix = prefix;
    }
    if (sign_bit) {
        fields = (fields << 1) | (value > 0);
        width++;
    }
    unsigned suffix_width = decimal_bits[delta];
    if (window_size && width + suffix_width > 64) {
        write_field(buf, fields, width);
        fields = 0;
        width = 0;
    }
    fields = (fields << suffix_width) | (magnitude & ((UINT64_C(1) << suffix_width) - 1));
    write_field(buf, fields, width + suffix_width);
    if (window_size) {
        options->window[state->window_pos] = value;
        state->window_pos = (state->window_pos + 1) % window_size;
    } else {
        state->previous_value = value;
    }
    return true;
}

static void note_exception(struct dexor_state *state, const struct dexor_options *options)
{
    if (!options->buffer_bits && options->skip_available >= 0
        && ++state->exception_times >= options->skip_available) state->skip = true;
}

static void encode_value(struct bits_buffer *buf, struct dexor_state *state,
                         double value, const struct dexor_options *options)
{
    if (!state->skip) {
        if (decimal_xor(buf, state, value, options)) {
            state->exception_times = 0;
            return;
        }
        write_field(buf, 3, 2);
        note_exception(state, options);
    }
    encode_exception(buf, state, value, options->rho);
}

static double decode_value(struct bits_buffer *buf, struct dexor_state *state,
                           const struct dexor_options *options)
{
    if (state->skip) return decode_exception(buf, state, options);
    unsigned control = read_field(buf, 2);
    if (control == 3) {
        note_exception(state, options);
        return decode_exception(buf, state, options);
    }
    state->exception_times = 0;
    size_t window_size = options->buffer_bits ? (size_t) 1 << options->buffer_bits : 0;
    double reference = window_size ? options->window[read_field(buf, options->buffer_bits)]
                                   : state->previous_value;
    if (control <= 1) {
        if (control == 0) state->previous_q = (int) read_field(buf, 5) - 20;
        state->previous_delta = read_field(buf, 4);
    }
    int q = state->previous_q;
    int delta = state->previous_delta;
    if (control <= 1 || window_size) {
        double pow = power10(q + delta);
        state->previous_prefix = truncate_value(reference / pow);
        state->previous_alpha = state->previous_prefix * pow;
    }

    double alpha = state->previous_alpha;
    bool positive = zero_prefix(alpha) ? read_field(buf, 1) != 0 : alpha > 0;
    int64_t beta = read_field(buf, decimal_bits[delta]);
    double value = restore(alpha, state->previous_prefix, positive ? beta : -beta, q, delta, options->checked);
    if (window_size) {
        options->window[state->window_pos] = value;
        state->window_pos = (state->window_pos + 1) % window_size;
    } else {
        state->previous_value = value;
    }
    return value;
}

void dexor_init(struct dexor_state *state)
{
    *state = (struct dexor_state) {.previous_exp = 1023, .exp_width = 1};
}

void dexor_append(struct dexor_state *state, struct bits_buffer *buf, double value,
                  const struct dexor_options *options)
{
    encode_value(buf, state, value, options);
    STAT(num_elems, 1);
}

void dexor_finish(struct dexor_state *state, struct bits_buffer *buf)
{
    (void) state;
    buffer_commit(buf);
    STAT(compressed_size_bits, buf->flash_cursor);
}

void dexor_compress_with_options(struct bits_buffer *buf, const double *data,
                                 size_t length, const struct dexor_options *options)
{
    struct dexor_state state;
    dexor_init(&state);
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec start, end;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &start);
#endif
    for (size_t i = 0; i < length; i++)
        dexor_append(&state, buf, data[i], options);
    dexor_finish(&state, buf);
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &end);
    STAT(time_us, elapsed_us(start, end));
#endif
}

void dexor_decompress_with_options(struct bits_buffer *buf, double *data,
                                   size_t length, const struct dexor_options *options)
{
    struct dexor_state state = {.previous_exp = 1023, .exp_width = 1};
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec start, end;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &start);
#endif
    for (size_t i = 0; i < length; i++) data[i] = decode_value(buf, &state, options);
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &end);
    STAT(time_us_decompress, elapsed_us(start, end));
#endif
}

static const struct dexor_options default_options = {
    .rho = 8, .skip_available = -1, .checked = true,
};

void dexor_compress(struct bits_buffer *buf, double *data, size_t length)
{
    dexor_compress_with_options(buf, data, length, &default_options);
}

void dexor_decompress(struct bits_buffer *buf, double *data, size_t length)
{
    dexor_decompress_with_options(buf, data, length, &default_options);
}

void (*compress)(struct bits_buffer *buf, double *data, size_t length) = dexor_compress;
void (*decompress)(struct bits_buffer *buf, double *data, size_t length) = dexor_decompress;
