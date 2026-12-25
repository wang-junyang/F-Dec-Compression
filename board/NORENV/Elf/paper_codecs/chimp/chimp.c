/* Chimp by Panagiotis Liakos (Apache-2.0).
 * Adapted to C with F-Dec streaming I/O; see THIRD_PARTY.md. */
#include "chimp.h"

#ifdef DEBUG
    #include <stdlib.h>
    #include <time.h>
#endif

#include "java_bitstream.h"

#define TRAILING_THRESHOLD 6

/// Initialize the compressor.
static void compressor_init(struct chimp_encoder *comp);

#ifndef FDEC_EXTERNAL_FLASH
void (*compress)(struct bits_buffer *buf, double *data, size_t length) = chimp_compress;

void (*decompress)(struct bits_buffer *buf, double *data, size_t length) = chimp_decompress;
#endif

#ifdef DEBUG

struct stats {
    size_t num_elems;
    size_t compressed_size_bits;
    size_t time_us;
    size_t time_us_decompress;
} stats = {0};

// Metadata table for struct stats fields
// This table must be kept in sync with struct stats definition in elf.h
static const char* stats_field_names[] = {
    "num_elems",
    "compressed_size_bits",
    "time_us",
    "time_us_decompress",
};

    // Number of fields in struct stats
    #define STATS_FIELD_COUNT \
        (sizeof(stats_field_names) / sizeof(stats_field_names[0]))

size_t stats_get_field_count(void)
{
    return STATS_FIELD_COUNT;
}

const char* stats_get_field_name(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }
    return stats_field_names[index];
}

size_t* stats_get_field_value_ptr(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }

    // Return pointer to the corresponding field
    // This must match the order in stats_field_names
    size_t* fields[] = {
        &stats.num_elems,
        &stats.compressed_size_bits,
        &stats.time_us,
        &stats.time_us_decompress,
    };

    return fields[index];
}

    // Comment to print debug information
    #undef DEBUG_PRINT
    #define DEBUG_PRINT(fmt, ...)  do {} while (0)

#endif  // DEBUG

static const uint8_t leading_repr[] = {
    0,  0,  0,  0,  0,  0,  0,  0,  1,  1,  1,  1,  2,  2,  2,  2,
    3,  3,  4,  4,  5,  5,  6,  6,  7,  7,  7,  7,  7,  7,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
};

static const uint8_t leading_round[] = {
    0,  0,  0,  0,  0,  0,  0,  0,  8,  8,  8,  8,  12, 12, 12, 12,
    16, 16, 18, 18, 20, 20, 22, 22, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
};

static const uint8_t leading_repr_inv[] = {0, 8, 12, 16, 18, 20, 22, 24};

void chimp_init(struct chimp_encoder *comp)
{
    compressor_init(comp);
    comp->first = true;
}

static inline void append_value(struct chimp_encoder *comp, struct bits_buffer *buf, double value)
{
    if (comp->first) {
        comp->first = false;

        double   v      = value;
        uint64_t v_bits = bit_cast_double_to_u64(v);
        java_bits_append(buf, v_bits, 64);
        buffer_commit(buf);

        comp->prev_value = v_bits;
        return;
    }

    double v = value;
    uint64_t v_bits = bit_cast_double_to_u64(v);
    uint64_t xor    = v_bits ^ comp->prev_value;

    if (xor == 0) {
        // Case 00: Value unchanged
        java_bits_append(buf, 0x0, 2);
        comp->prev_leading_zeros = 65;
    } else {
        // Case: Value changed
        uint8_t num_leading  = leading_round[leading_zeros_u64(xor)];
        uint8_t num_trailing = trailing_zeros_u64(xor);
        if (num_trailing > TRAILING_THRESHOLD) {
            // Case 01: Use new leading zeros and center bits
            uint8_t num_center = 64 - num_leading - num_trailing;
            java_bits_append(buf, 0x1, 2);
            java_bits_append(buf, leading_repr[num_leading], 3);
            java_bits_append(buf, num_center, 6);
            java_bits_append(buf, xor >> num_trailing, num_center);
            comp->prev_leading_zeros = 65;
        }
        else if (num_leading == comp->prev_leading_zeros) {
            // Case 10: Use previous leading zeros
            uint8_t num_center = 64 - num_leading;
            java_bits_append(buf, 0x2, 2);
            java_bits_append(buf, xor, num_center);
        }
        else {
            // Case 11: Use new leading zeros
            uint8_t num_center = 64 - num_leading;
            java_bits_append(buf, 0x3, 2);
            java_bits_append(buf, leading_repr[num_leading], 3);
            java_bits_append(buf, xor, num_center);
            comp->prev_leading_zeros = num_leading;
        }
    }

    buffer_commit(buf);

    comp->prev_value = v_bits;
}

void chimp_append(struct chimp_encoder *comp, struct bits_buffer *buf, double value)
{
    STAT(num_elems, 1);
    append_value(comp, buf, value);
}

void chimp_finish(struct chimp_encoder *comp, struct bits_buffer *buf)
{
    append_value(comp, buf, bit_cast_u64_to_double(UINT64_C(0x7ff8000000000000)));
    java_bits_append(buf, 0, 1);
    java_bits_finish(buf);
    STAT(compressed_size_bits, buf->flash_cursor);
}

void chimp_compress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif

    struct chimp_encoder comp;
    chimp_init(&comp);
    for (size_t i = 0; i < length; i++)
        chimp_append(&comp, buf, data[i]);
    chimp_finish(&comp, buf);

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

void chimp_decompress(struct bits_buffer *buf, double *data, size_t length)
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
    struct chimp_encoder comp;
    compressor_init(&comp);

    // Handle the first value
    {
        uint64_t v_bits = java_bits_read(buf, 64);
        data[0]         = bit_cast_u64_to_double(v_bits);

        comp.prev_value = v_bits;
    }

    for (size_t i = 1; i < length; i++) {
        uint8_t control_bits = java_bits_read(buf, 2) & 0x3;
        switch (control_bits) {
            case 0x0: {
                // Case 00: Value unchanged
                data[i] = bit_cast_u64_to_double(comp.prev_value);
                break;
            }
            case 0x1: {
                // Case 01: Use new leading zeros and center bits
                uint8_t num_leading   = java_bits_read(buf, 3) & 0x7;
                num_leading           = leading_repr_inv[num_leading];
                uint8_t  num_center   = java_bits_read(buf, 6) & 0x3F;
                uint8_t  num_trailing = 64 - num_leading - num_center;
                uint64_t center_bits  =
                    java_bits_read(buf, num_center) & ((1ULL << num_center) - 1);
                uint64_t xor    = center_bits << num_trailing;
                uint64_t v_bits = comp.prev_value ^ xor;
                data[i]         = bit_cast_u64_to_double(v_bits);

                comp.prev_leading_zeros = num_leading;
                comp.prev_value         = v_bits;
                break;
            }
            case 0x2: {
                // Case 10: Use previous leading zeros
                uint8_t num_center = 64 - comp.prev_leading_zeros;
                uint64_t xor = java_bits_read(buf, num_center)
                             & (num_center == 64 ? UINT64_MAX
                                                 : ((1ULL << num_center) - 1));
                uint64_t v_bits = comp.prev_value ^ xor;
                data[i]         = bit_cast_u64_to_double(v_bits);

                comp.prev_value = v_bits;
                break;
            }
            case 0x3: {
                // Case 11: Use new leading zeros
                uint8_t num_leading = java_bits_read(buf, 3) & 0x7;
                num_leading         = leading_repr_inv[num_leading];
                uint8_t num_center  = 64 - num_leading;
                uint64_t xor = java_bits_read(buf, num_center)
                             & (num_center == 64 ? UINT64_MAX
                                                 : ((1ULL << num_center) - 1));
                uint64_t v_bits = comp.prev_value ^ xor;
                data[i]         = bit_cast_u64_to_double(v_bits);

                comp.prev_leading_zeros = num_leading;
                comp.prev_value         = v_bits;
                break;
            }
        }
    }

#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tock) != 0) {
        perror("clock_gettime end");
        exit(1);
    }

    STAT(
        time_us_decompress,
        (size_t) ((tock.tv_sec - tick.tv_sec) * 1e6
                  + (tock.tv_nsec - tick.tv_nsec) / 1e3)
    );
#endif
}

static void compressor_init(struct chimp_encoder *comp)
{
    comp->prev_value         = 0;
    comp->prev_leading_zeros = UINT8_MAX;
}
