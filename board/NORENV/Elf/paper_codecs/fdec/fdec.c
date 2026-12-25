#include "fdec.h"
#include "fdec_profile.h"

#if defined(FDEC_EXTERNAL_FLASH) && defined(FDEC_BOARD_PDE)
#define PDE
#elif defined(FDEC_EXTERNAL_FLASH) && defined(FDEC_BOARD_FASTPOW)
#define FDEC_FASTPOW
#endif
#include "fdec_decimal.h"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef DEBUG
    #include <stdlib.h>
    #include <time.h>
#endif

// Special values encoding
#define NAN_ENCODING          (1LL << 51)  // 10 * log2(10) = 49.8, so diff-zigzag has at most 51 bits
#define POS_INF_ENCODING      (NAN_ENCODING + 1)
#define NEG_INF_ENCODING      (NAN_ENCODING + 2)
#define SPECIAL_ENCODING_MIN  NAN_ENCODING
#define SPECIAL_ENCODING_MAX  NEG_INF_ENCODING

#ifndef GAMMA_DEVIATION_LEN
#define GAMMA_DEVIATION_LEN 4
#endif
#ifndef FDEC_PRECISION_EXIT_LENGTH
#define FDEC_PRECISION_EXIT_LENGTH 16
#endif
#ifndef FDEC_WIDTH_SHRINK_LENGTH
#define FDEC_WIDTH_SHRINK_LENGTH 8
#endif
#ifndef FDEC_WIDTH_SHRINK_JUMP
#define FDEC_WIDTH_SHRINK_JUMP 8
#endif
#if FDEC_WIDTH_SHRINK_LENGTH < 1 || FDEC_WIDTH_SHRINK_LENGTH > 255
#error Invalid FDEC_WIDTH_SHRINK_LENGTH
#endif
#if FDEC_WIDTH_SHRINK_JUMP < 1 || FDEC_WIDTH_SHRINK_JUMP > 64
#error Invalid FDEC_WIDTH_SHRINK_JUMP
#endif

struct fdec_reader {
    const uint8_t *image;
    size_t bit, limit;
    bool exhausted;
#ifdef FDEC_EXTERNAL_FLASH
    struct nor_flash_window window;
#endif
};

/* Supply erased bits at the limit, but never report a record that touched them. */
static inline uint64_t fdec_read(struct fdec_reader *reader, unsigned bits)
{
    if (reader->exhausted || reader->bit > reader->limit || bits > reader->limit - reader->bit) {
        reader->exhausted = true;
        return UINT64_MAX;
    }
    if (!bits)
        return 0;
    size_t byte = reader->bit / 8;
    unsigned shift = reader->bit % 8;
    unsigned bytes = (bits + shift + 7) / 8;
    uint64_t value = 0;
    size_t load = reader->limit / 8 - byte >= 8 ? 8 : bytes;
    const uint8_t *src;
#ifdef FDEC_EXTERNAL_FLASH
    if (reader->window.dev)
        src = nor_flash_view(&reader->window, byte, bytes > load ? bytes : load);
    else
#endif
        src = reader->image + byte;
    memcpy(&value, src, load);
    value >>= shift;
    if (bytes == 9)
        value |= (uint64_t) src[8] << (64 - shift);
    reader->bit += bits;
    return bits == 64 ? value : value & (UINT64_MAX >> (64 - bits));
}

static inline size_t byte_align(size_t bits)
{
    return (bits + 7) & ~(size_t) 7;
}


// Initialize the compressor state for compression.
static void compressor_init(struct fdec_encoder *comp, double first_value);

// Initialize the compressor state for decompression.
//
// `first_value` is the first value to be compressed, and `gamma_run_len` is the
// first encoded gamma run length.
static void decompressor_init(
    struct fdec_encoder *comp,
    double first_value,
    uint8_t gamma_run_len
);

// Apply run-length encoding to gamma value of the current compressing value.
//
// Before the encoding, the function tries reverting to the previous gamma value
// to keep the run length longer, if possible. This will rescale the integer
// value accordingly. The reverting/rescaling of the (integer, gamma) pair is
// reflected in parameters `gamma` and `v_int`.
//
// `significand_count` is the significand count of the current value, which
// helps to decide whether and how to modify `*gamma`.
//
// `v` is the current value to be compressed, which is used to check whether the
// modification preserves the losslessness.
//
// `gamma_delta` returns the difference between the current gamma and the
// previous one.
//
// Due to the fact that rescaling special values (NaN and Inf) is nonsense but
// the design still encodes a gamma for them, pass in a NULL `v_int` to indicate
// this case. Similarly, values of high precision (with significand count > 15)
// are not rescaled. For those two cases, pass NULL in `v_int`, and pass
// anything in `v` and `significand_count`.
static void gamma_rle(
    struct fdec_encoder  *comp,
    struct bits_buffer *buf,
    double              v,
    int64_t            *v_int,
    int16_t            *gamma,
    int16_t             significand_count,
    int16_t            *gamma_delta
);

// Restore gamma value of the current decompressing value.
static int16_t gamma_rle_restore(struct fdec_encoder *comp, struct fdec_reader *reader);

// Apply integer compression to `value`.
static void integer_compress(
    struct fdec_encoder *comp,
    struct bits_buffer  *buf,
    int64_t              value
);

// Apply integer decompression to read an integer from `buf`.
static bool integer_decompress(struct fdec_encoder *comp, struct fdec_reader *reader, int64_t *integer);

#ifndef FDEC_EXTERNAL_FLASH
void (*compress)(struct bits_buffer *buf, double *data, size_t length) =
    fdec_compress;

void (*decompress)(struct bits_buffer *buf, double *data, size_t length) =
    fdec_decompress;
#endif

#ifdef DEBUG

struct stats
{
    size_t num_elems;
    size_t compressed_size_bits;
    size_t time_us;
    size_t time_us_decompress;

    size_t num_width;
    size_t num_width_sprintz;
    size_t num_width_change_sprintz;
    size_t num_width_stream_bitpack;
    size_t num_width_change_stream_bitpack;
#define FDEC_FIELD(name) size_t name;
    FDEC_STATS_FIELDS(FDEC_FIELD)
#undef FDEC_FIELD
} stats = {0};

// Metadata table for struct stats fields
// This table must be kept in sync with struct stats definition above
static const char *stats_field_names[] = {
    "num_elems",
    "compressed_size_bits",
    "time_us",
    "time_us_decompress",
    "num_width",
    "num_width_sprintz",
    "num_width_change_sprintz",
    "num_width_stream_bitpack",
    "num_width_change_stream_bitpack",
#define FDEC_FIELD(name) #name,
    FDEC_STATS_FIELDS(FDEC_FIELD)
#undef FDEC_FIELD
};

    // Number of fields in struct stats
    #define STATS_FIELD_COUNT \
        (sizeof(stats_field_names) / sizeof(stats_field_names[0]))

size_t stats_get_field_count(void)
{
    return STATS_FIELD_COUNT;
}

const char *stats_get_field_name(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }
    return stats_field_names[index];
}

size_t *stats_get_field_value_ptr(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }

    // Return pointer to the corresponding field
    // This must match the order in stats_field_names
    size_t *fields[] = {
        &stats.num_elems,
        &stats.compressed_size_bits,
        &stats.time_us,
        &stats.time_us_decompress,
        &stats.num_width,
        &stats.num_width_sprintz,
        &stats.num_width_change_sprintz,
        &stats.num_width_stream_bitpack,
        &stats.num_width_change_stream_bitpack,
#define FDEC_FIELD(name) &stats.name,
        FDEC_STATS_FIELDS(FDEC_FIELD)
#undef FDEC_FIELD
    };

    return fields[index];
}

    // Comment to print debug information
    #undef DEBUG_PRINT
    #define DEBUG_PRINT(fmt, ...) do {} while (0)

#endif  // DEBUG

static void reserve_run_length(struct fdec_encoder *comp, struct bits_buffer *buf)
{
    size_t end = buffer_flash_cursor(buf);
    size_t aligned = byte_align(end);
    STAT(bits_gamma_padding, aligned - end);
    STAT(bits_gamma_run_slots, 8);
    comp->u2.gamma_rl_slot = aligned;
    buffer_write_skip(buf, aligned - end + 8);
}

void fdec_init(struct fdec_encoder *comp)
{
    comp->first = true;
}

void fdec_append(struct fdec_encoder *comp, struct bits_buffer *buf, double value)
{
    if (comp->first) {
        comp->first = false;
        size_t start = buffer_flash_cursor(buf);
        DEBUG_ASSERT(start % 8 == 0 && buf->buf_pos == 0);
        comp->stream_start = start;
        STAT(bits_stream_header, 8);
        STAT(bits_first_value, 64);
        STAT(num_elems, 1);
        // Leave the seal byte erased, then program the raw first sample.
        nor_flash_write(&buf->flash_dev, (const uint8_t *) &value, start / 8 + 1, 8);
        buf->flash_cursor = start + 72;

        compressor_init(comp, value);
        PROFILE(begin(value, comp->prev_integer, comp->prev_gamma));

        reserve_run_length(comp, buf);
        return;
    }

    STAT(num_elems, 1);
    DEBUG_PRINT("value: %.17g\n", value);

    double v = value;
    int64_t v_int = 0;
    int16_t significand_count = 0;
    int16_t gamma;

    // Get gamma and significand count, and check special values
    if (isnan(v)) {
        // Case: NaN
        v_int               = NAN_ENCODING;
        gamma               = comp->prev_gamma;
        comp->high_precision = false;
    }
    else if (isinf(v)) {
        if (v > 0) {
            // Case: +Inf
            v_int = POS_INF_ENCODING;
        } else {
            // Case: -Inf
            v_int = NEG_INF_ENCODING;
        }
        gamma               = comp->prev_gamma;
        comp->high_precision = false;
    }
    else {
        // Case: Normal value
        if (!comp->high_precision || comp->not_high_precision_run_len == FDEC_PRECISION_EXIT_LENGTH) {
            comp->high_precision = false;
            extract_components_inexact(&comp->conversion, v, &v_int, &significand_count, &gamma);
            if (significand_count > EXACT_SIGNIFICAND_COUNT) {
                comp->high_precision = true;
                comp->not_high_precision_run_len = 0;
            }
        } else {
            extract_components_inexact(&comp->conversion, v, &v_int, &significand_count, &gamma);
            if (significand_count <= EXACT_SIGNIFICAND_COUNT) {
                comp->not_high_precision_run_len++;
            } else {
                comp->not_high_precision_run_len = 0;
            }
        }
    }

    PROFILE(value(v, v_int, significand_count, gamma, comp->high_precision));
    if (!comp->high_precision) {
        // Apply normal compression for values of not very high precision or
        // special values
        int16_t _gamma_delta;
        int64_t *v_int_ptr = v_int < SPECIAL_ENCODING_MIN ? &v_int : NULL;
        gamma_rle(comp, buf, v, v_int_ptr, &gamma, significand_count, &_gamma_delta);
        DEBUG_PRINT("gamma: %d, integer: %" PRIu64 "\n", gamma, v_int);
#ifdef DEBUG
        size_t integer_start = buffer_flash_cursor(buf);
#endif
        integer_compress(comp, buf, v_int);
#ifdef DEBUG
        if (isfinite(v)) {
            STAT(num_normal_values, 1);
            STAT(bits_normal_integer, buffer_flash_cursor(buf) - integer_start);
        } else {
            STAT(num_special_values, 1);
        }
#endif
    } else {
        // Apply integer compression directly for values of high precision
        uint64_t v_bits = bit_cast_double_to_u64(v);
        v_bits          = (v_bits & ((1ULL << 52) - 1))
                        | ((v_bits << 1) & (((1ULL << 11) - 1) << 53))
                        | ((v_bits >> 11) & (1ULL << 52));
        // if ((v_bits & (((1ULL << 12) - 1) << 52)) == 0) {
        //     v_bits |= (((1ULL << 11) - 1) << 53);
        // }
        v_bits |= (((1ULL << 11) - 1) << 53)
                & (!!(v_bits & (((1ULL << 12) - 1) << 52)) - 1);
        gamma = comp->prev_gamma;
        int16_t _gamma_delta;
        gamma_rle(comp, buf, v, NULL, &gamma, 0, &_gamma_delta);
        (void) _gamma_delta;
#ifdef DEBUG
        size_t integer_start = buffer_flash_cursor(buf);
#endif
        integer_compress(comp, buf, (int64_t) v_bits);
#ifdef DEBUG
        STAT(num_highprecision_values, 1);
        STAT(bits_highprecision_integer, buffer_flash_cursor(buf) - integer_start);
#endif
    }

    buffer_commit(buf);
}

void fdec_finish(struct fdec_encoder *comp, struct bits_buffer *buf)
{
    if (comp->first)
        return;
    // Store the final run length without marking a same-exponent continuation.
    buffer_write_to(buf, comp->gamma_run_len, 8, comp->u2.gamma_rl_slot);
    buffer_write_to(buf, FDEC_SEALED, 8, comp->stream_start);
    PROFILE(end());
    STAT(compressed_size_bits, buf->flash_cursor);
}

void fdec_compress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif

    struct fdec_encoder comp;
    fdec_init(&comp);
    for (size_t i = 0; i < length; i++)
        fdec_append(&comp, buf, data[i]);
    fdec_finish(&comp, buf);

#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tock) != 0) {
        perror("clock_gettime end");
        exit(1);
    }

    STAT(
        time_us,
        (size_t) ((tock.tv_sec - tick.tv_sec) * 1e6
                  + (tock.tv_nsec - tick.tv_nsec) / 1e3)
    );
#endif
}

static inline double restore_value(int64_t integer, int16_t gamma)
{
    if (integer < SPECIAL_ENCODING_MIN && integer > -SPECIAL_ENCODING_MIN)
        return restore_double_inexact(integer, gamma);
    if (integer == NAN_ENCODING)
        return NAN;
    if (integer == POS_INF_ENCODING)
        return INFINITY;
    if (integer == NEG_INF_ENCODING)
        return -INFINITY;

    uint64_t bits = (uint64_t) integer;
    const uint64_t exp_sign_mask = ((1ULL << 12) - 1) << 52;
    if ((bits & exp_sign_mask) == (((1ULL << 12) - 2) << 52))
        bits &= ~exp_sign_mask;
    return bit_cast_u64_to_double((bits & ((1ULL << 52) - 1))
        | ((bits >> 1) & (((1ULL << 11) - 1) << 52))
        | ((bits << 11) & (1ULL << 63)));
}

struct fdec_symbol {
    int64_t integer;
    int16_t gamma;
};

static inline bool decode_symbol(struct fdec_encoder *comp, struct fdec_reader *reader,
                                 struct fdec_symbol *symbol)
{
    symbol->gamma = gamma_rle_restore(comp, reader);
    return !reader->exhausted && integer_decompress(comp, reader, &symbol->integer)
           && !reader->exhausted;
}

static inline double decode_first(struct fdec_encoder *comp, struct fdec_reader *reader)
{
    (void) fdec_read(reader, 8);  // Seal byte; not needed when the sample count is known.
    double first = bit_cast_u64_to_double(fdec_read(reader, 64));
    uint8_t run_length = fdec_read(reader, 8);
    decompressor_init(comp, first, run_length);
    return first;
}

void fdec_decompress(struct bits_buffer *buf, double *data, size_t length)
{
    if (!length)
        return;
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif
    size_t start = (buf->flash_cursor & ~(size_t) 7) + buf->buf_pos - BITS_BUFFER_SIZE_BITS;
#ifdef FDEC_EXTERNAL_FLASH
    struct fdec_reader reader = {.bit = start, .limit = buf->flash_dev.size * 8,
                                 .window = {.dev = &buf->flash_dev, .size = buf->flash_dev.size}};
#else
    struct fdec_reader reader = {buf->flash_dev.data, start, sizeof(buf->flash_dev.data) * 8, false};
#endif
    struct fdec_encoder comp;
    data[0] = decode_first(&comp, &reader);
    for (size_t i = 1; i < length; i++) {
        struct fdec_symbol symbol;
        if (!decode_symbol(&comp, &reader, &symbol))
            break;
        data[i] = restore_value(symbol.integer, symbol.gamma);
    }
    buffer_seek(buf, reader.bit, false);
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tock) != 0) {
        perror("clock_gettime end");
        exit(1);
    }
    STAT(time_us_decompress,
         (size_t) ((tock.tv_sec - tick.tv_sec) * 1e6 + (tock.tv_nsec - tick.tv_nsec) / 1e3));
#endif
}

static int recover_values(struct fdec_reader *reader, bool sealed, double *output,
                          size_t capacity, size_t *count)
{
    struct fdec_encoder comp;
    double first = decode_first(&comp, reader);
    struct fdec_symbol pending = {0};
    size_t n = 0;
    for (;;) {
        struct fdec_symbol next;
        bool waiting = comp.gamma_run_len > 0 || comp.u1.d.gamma_rl_exceeds;
        bool available = decode_symbol(&comp, reader, &next);
        if (!available && (!sealed || waiting)) {
            *count = n;
            return sealed ? FDEC_RECOVER_FORMAT : FDEC_RECOVER_OK;
        }
        if (output) {
            if (n == capacity)
                return FDEC_RECOVER_FULL;
            output[n] = n ? restore_value(pending.integer, pending.gamma) : first;
        }
        n++;
        if (!available) {
            *count = n;
            return FDEC_RECOVER_OK;
        }
        pending = next;
    }
}

int fdec_recover(const uint8_t *image, size_t size, double *output,
                 size_t output_capacity, size_t *count)
{
    if (!count || (!image && size) || size > (SIZE_MAX - 7) / 8)
        return FDEC_RECOVER_FORMAT;
    *count = 0;
    if (!size)
        return FDEC_RECOVER_OK;
    bool sealed = image[0] == FDEC_SEALED;
    if (!sealed && image[0] != FDEC_OPEN)
        return FDEC_RECOVER_FORMAT;
    if (size < FDEC_HEADER_BYTES)
        return sealed ? FDEC_RECOVER_FORMAT : FDEC_RECOVER_OK;
    if (!sealed) {
        /* The raw first sample may contain all ones or be interrupted. Its
         * completion is certain only when later programming is visible. */
        size_t last = size;
        while (last >= FDEC_HEADER_BYTES && image[last - 1] == 0xff)
            last--;
        if (last < FDEC_HEADER_BYTES)
            return FDEC_RECOVER_OK;
    }

    struct fdec_reader reader = {.image = image, .limit = size * 8};
    return recover_values(&reader, sealed, output, output_capacity, count);
}

#if defined(FDEC_EXTERNAL_FLASH) && defined(FDEC_ENABLE_INDEX)
int fdec_recover_device(const struct nor_flash_dev *dev, size_t offset, size_t size,
                        double *output, size_t capacity, size_t *count)
{
    if (!dev || !dev->read || !count || offset > dev->size ||
        size > dev->size - offset || size > (SIZE_MAX - 7) / 8)
        return FDEC_RECOVER_FORMAT;
    *count = 0;
    if (!size)
        return FDEC_RECOVER_OK;

    struct fdec_reader reader = {.limit = size * 8,
                                 .window = {.dev = dev, .base = offset, .size = size}};
    size_t probe = size < FDEC_HEADER_BYTES + 1 ? size : FDEC_HEADER_BYTES + 1;
    const uint8_t *head = nor_flash_view(&reader.window, 0, probe);
    bool sealed = head[0] == FDEC_SEALED;
    if (!sealed && head[0] != FDEC_OPEN)
        return FDEC_RECOVER_FORMAT;
    if (size < FDEC_HEADER_BYTES)
        return sealed ? FDEC_RECOVER_FORMAT : FDEC_RECOVER_OK;
    /* A lone unsealed first sample is tentative. With an erased run byte
     * the next symbol stays in that run; 11111 cannot decode as a value.
     * No reverse scan for programmed bytes is needed: without a successor
     * recover_values would also leave the first sample pending. */
    if (!sealed && (size == FDEC_HEADER_BYTES ||
        (head[FDEC_HEADER_BYTES - 1] == FDEC_OPEN && (head[FDEC_HEADER_BYTES] & 31u) == 31u)))
        return FDEC_RECOVER_OK;
    return recover_values(&reader, sealed, output, capacity, count);
}
#endif

static void initialize_reference(struct fdec_encoder *comp, double value)
{
    comp->conversion = fdec_conversion_initial();
    if (isfinite(value) && value != 0.0) {
        int16_t digits;
#if defined(PDE) || defined(RYU)
        extract_components_inexact(&comp->conversion, value, &comp->prev_integer,
                                   &digits, &comp->prev_gamma);
#else
        extract_decimal(&comp->conversion, value, &comp->prev_integer,
                        &digits, &comp->prev_gamma, true);
#endif
        if (digits <= EXACT_SIGNIFICAND_COUNT)
            return;
    }
    comp->prev_integer = 0;
    comp->prev_gamma = 0;
}

static void compressor_init(struct fdec_encoder *comp, double first_value)
{
    initialize_reference(comp, first_value);
    comp->gamma_run_len        = 1;
    comp->u1.gamma_deviate_len = 0;

    comp->prev_delta   = 0;
    comp->factor       = 0.0;

    comp->integer_width            = 0;
    comp->u3.integer_width_run_len = 0;

    comp->high_precision             = false;
    comp->not_high_precision_run_len = 0;
}

static void decompressor_init(
    struct fdec_encoder *comp,
    double  first_value,
    uint8_t gamma_run_len
) {
    initialize_reference(comp, first_value);

    uint8_t gamma_rl_exceeds;
    if (gamma_run_len == 0) {
        // The first gamma run length exceeds 255
        gamma_run_len    = 255 - 1;  // minus the first one
        gamma_rl_exceeds = 1;
    } else {
        gamma_run_len   -= 1;  // minus the first one
        gamma_rl_exceeds = 0;
    }

    comp->gamma_run_len         = gamma_run_len;
    comp->u1.d.reserved_0       = 0;
    comp->u1.d.gamma_rl_exceeds = gamma_rl_exceeds;
    comp->u2.d.reserved_1       = 0;

    comp->prev_delta   = 0;
    comp->factor       = 0.0;

    comp->integer_width   = 0;
    comp->u3.d.reserved_2 = 0;
}

// Quick path for the losslessness check in `gamma_rle`: return true when the
// rescaling is provably exact, so that the check can be skipped.
static bool rescale_guaranteed_exact(int16_t gamma, int16_t new_gamma)
{
#ifdef PDE
    (void) gamma;
    (void) new_gamma;
    // PDE uses rounded negative powers of ten, so keep the rescaling check.
    return false;
#else
    // `pow_10i` is exact for exponents 0..22; above that, 10^i is no longer
    // representable as a double. Since the rescaling is only applied when
    // `significand_count < EXACT_SIGNIFICAND_COUNT`, the rescaled integer has
    // at most 16 digits and is at most 10^15 < 2^53, so converting it to
    // double is exact as well.
    return gamma <= 22 && new_gamma >= -22;
#endif
}

static void gamma_rle(
    struct fdec_encoder  *comp,
    struct bits_buffer *buf,
    double              v,
    int64_t            *v_int,
    int16_t            *_gamma,
    int16_t             significand_count,
    int16_t            *gamma_delta
) {
    bool revert = !!v_int;  // Special values (NaN and Inf) have no integer, so we cannot revert/rescale them.
    int16_t gamma = *_gamma;

    PROFILE(gamma_start(gamma, comp->prev_gamma, !!v_int,
                        significand_count, comp->u1.gamma_deviate_len));
    // If gamma deviates from previous gamma only for a short run, revert to
    // previous gamma.
    revert = revert
               && gamma > comp->prev_gamma  // only gamma-- and integer*10; integer/10 generally loses precision
               && gamma - comp->prev_gamma <= EXACT_SIGNIFICAND_COUNT - significand_count  // ensure integer is in the safe range after rescaling
               && comp->u1.gamma_deviate_len < GAMMA_DEVIATION_LEN;  // short deviation

    if (revert) {
        STAT(num_gamma_reversion_attempts, 1);
        // Calculate new integer and check the losslessness of the reversion
        int16_t reverted_gamma = comp->prev_gamma;
        int64_t rescaled_v_int = *v_int;
        // The `gamma change <= significand count change` condition guarantees
        // that the rescaled integer has at most 15 digits, so this
        // multiplication cannot overflow.
        for (int16_t diff = gamma - reverted_gamma; diff > 0; diff--) {
            rescaled_v_int *= 10;
        }
        if (rescale_guaranteed_exact(gamma, reverted_gamma)
            || restore_double_inexact(rescaled_v_int, reverted_gamma) == v) {
            STAT(num_gamma_reversions, 1);
            *_gamma = gamma = reverted_gamma;
            *v_int = rescaled_v_int;
        } else {
            revert = false;
        }
    }
    *gamma_delta = gamma - comp->prev_gamma;

    // Update gamma and gamma deviate run length
    if (revert) {
        comp->u1.gamma_deviate_len++;
    } else {
        comp->u1.gamma_deviate_len = 0;
    }

    PROFILE(gamma_end(gamma));
    // Encode the gamma value into the buffer
    if (gamma == comp->prev_gamma) {
        // Case: Gamma (after possible reversion) does not change
        if (comp->gamma_run_len < 255) {
            comp->gamma_run_len++;
        } else {
            // Case: Gamma run length exceeds 255
            // Write 0 to indicate run length == 255 and continues
            buffer_write_to(buf, 0, 8, comp->u2.gamma_rl_slot);
            comp->gamma_run_len = 1;
            reserve_run_length(comp, buf);
        }
    } else {
        // Case: Gamma changes
        buffer_write_to(buf, comp->gamma_run_len, 8, comp->u2.gamma_rl_slot);

        int16_t gamma_diff = gamma - comp->prev_gamma;
        if (gamma_diff >= -4 && gamma_diff <= 4) {
            STAT(bits_gamma_small_change, 4);
            // Case 0: Small change in gamma, store difference
            int8_t gamma_diff_encoded =
                gamma_diff > 0 ? gamma_diff - 1 : gamma_diff;
            buffer_append_u8(buf, 0x0, 1);
            buffer_append_u8(buf, gamma_diff_encoded, 3);
        } else {
            STAT(bits_gamma_large_change, 11);
            // Case 1: Large change in gamma, store gamma directly
            buffer_append_u8(buf, 0x1, 1);
            buffer_append(buf, gamma, 10);
        }

        comp->prev_gamma       = gamma;
        comp->gamma_run_len = 1;
        reserve_run_length(comp, buf);
    }
}

static int16_t gamma_rle_restore(struct fdec_encoder *comp, struct fdec_reader *reader)
{
    if (comp->gamma_run_len > 0) {
        // Case: The current run is not finished
        comp->gamma_run_len--;
        return comp->prev_gamma;
    }

    if (!comp->u1.d.gamma_rl_exceeds) {
        // Case: Gamma changes
        int16_t gamma;
        uint8_t gamma_diff_flag = fdec_read(reader, 1) & 0x1;
        if (gamma_diff_flag == 0) {
            // Case 0: Small change in gamma, read difference
            int8_t  gamma_diff_encoded = fdec_read(reader, 3) & 0x7;
            int16_t gamma_diff = gamma_diff_encoded
                               | ((gamma_diff_encoded & 0x4) ? ~0x7 : 0);
            if (gamma_diff >= 0)
                gamma_diff += 1;
            gamma = comp->prev_gamma + gamma_diff;
        } else {
            // Case 1: Large change in gamma, read gamma directly
            int16_t gamma_encoded = fdec_read(reader, 10) & 0x3ff;
            gamma = gamma_encoded | ((gamma_encoded & 0x200) ? ~0x3ff : 0);
        }
        comp->prev_gamma = gamma;
    }

    reader->bit = byte_align(reader->bit);
    uint8_t gamma_run_len = fdec_read(reader, 8);
    if (gamma_run_len == 0) {
        // The next run length exceeds 255
        comp->gamma_run_len = 255 - 1;            // minus the current one
        comp->u1.d.gamma_rl_exceeds = 1;
    } else {
        comp->gamma_run_len = gamma_run_len - 1;  // minus the current one
        comp->u1.d.gamma_rl_exceeds = 0;
    }

    return comp->prev_gamma;
}

static void integer_compress(
    struct fdec_encoder *comp,
    struct bits_buffer  *buf,
    int64_t              value
) {
    switch (value) {
        case NAN_ENCODING:
            STAT(bits_nan, 3);
            PROFILE(integer(0, 0, false, true));
            // Case 110: NaN
            buffer_append_u8(buf, 0x3, 3);
            return;
        case POS_INF_ENCODING:
            STAT(bits_pos_inf, 4);
            PROFILE(integer(0, 0, false, true));
            // Case 1110: +Inf
            buffer_append_u8(buf, 0x7, 4);
            return;
        case NEG_INF_ENCODING:
            STAT(bits_neg_inf, 5);
            PROFILE(integer(0, 0, false, true));
            // Case 11110: -Inf
            buffer_append_u8(buf, 0xf, 5);
            return;
        default:
            break;
    }

    PROFILE(integer_value(value));
    int64_t diff = (int64_t) ((uint64_t) value - (uint64_t) comp->prev_integer);

    STAT(bits_integer_prefix, 2);
    if (diff == 0) {
        PROFILE(integer(0, 0, false, false));
        // Case 10: No change
        buffer_append_u8(buf, 0x1, 2);
    } else {
        // Case 0X: Change
        uint64_t diff_zigzag = ((uint64_t) diff << 1) ^ (uint64_t) -(diff < 0);
        uint8_t  width       = 64 - leading_zeros_u64(diff_zigzag);

        bool    width_changed = false;
        int16_t width_delta   = width - comp->integer_width;
        if (width_delta < 0) {
            comp->u3.integer_width_run_len++;
            if (comp->u3.integer_width_run_len == FDEC_WIDTH_SHRINK_LENGTH) {
                comp->integer_width--;
                comp->u3.integer_width_run_len = 0;
                width_changed = true;
            }
            else if (width_delta <= -FDEC_WIDTH_SHRINK_JUMP) {
                comp->integer_width = width;
                comp->u3.integer_width_run_len = 0;
                width_changed = true;
            }
        }
        else if (width_delta == 0) {
            comp->u3.integer_width_run_len = 0;
        }
        else {
            comp->integer_width = width;
            comp->u3.integer_width_run_len = 0;
            width_changed = true;
        }

#ifdef DEBUG
        {
            static uint8_t value_num_in_block = 0, max_width_in_block = 0;
            static uint8_t last_max_width_in_block = 0;
            value_num_in_block++;
            max_width_in_block = max_width_in_block > width ? max_width_in_block : width;
            if (value_num_in_block == 8) {
                STAT(num_width_sprintz, max_width_in_block * 8);
                if (max_width_in_block != last_max_width_in_block) {
                    STAT(num_width_change_sprintz, 1);
                    last_max_width_in_block = max_width_in_block;
                }
                max_width_in_block = 0;
                value_num_in_block = 0;
            }
            STAT(num_width, width);
            STAT(num_width_stream_bitpack, comp->integer_width);
            if (width_changed) {
                STAT(num_width_change_stream_bitpack, 1);
            }
        }
#endif

        PROFILE(integer(width, comp->integer_width, width_changed, false));
        STAT(bits_integer_payload, comp->integer_width);
        if (width_changed) {
            STAT(bits_integer_width_fields, 6);
            // Case 01: Width changed
            buffer_append_u8(buf, 0x2, 2);
            // Note that 64 will be encoded as 0
            buffer_append_u8(buf, comp->integer_width, 6);
        } else {
            // Case 00: Width unchanged
            buffer_append(buf, 0x0, 2);
        }
        buffer_append(buf, diff_zigzag, comp->integer_width);
    }

    comp->prev_integer = value;
}

static bool integer_decompress(struct fdec_encoder *comp, struct fdec_reader *reader, int64_t *integer)
{
    uint8_t normal_flag = fdec_read(reader, 2);
    if (reader->exhausted)
        return false;
    if (normal_flag == 0x3) {
        if (fdec_read(reader, 1) == 0)
            *integer = NAN_ENCODING;
        else if (fdec_read(reader, 1) == 0)
            *integer = POS_INF_ENCODING;
        else if (fdec_read(reader, 1) == 0)
            *integer = NEG_INF_ENCODING;
        else
            return false;  // 11111 is erased space, not negative infinity.
        return !reader->exhausted;
    }

    if (normal_flag != 0x1) {
        if (normal_flag == 0x2) {
            unsigned width = fdec_read(reader, 6);
            if (reader->exhausted)
                return false;
            comp->integer_width = width ? width : 64;
        }
        uint64_t code = fdec_read(reader, comp->integer_width);
        uint64_t diff = (code >> 1) ^ (uint64_t) -(code & 1);
        comp->prev_integer = (int64_t) ((uint64_t) comp->prev_integer + diff);
    }
    *integer = comp->prev_integer;
    return !reader->exhausted;
}
