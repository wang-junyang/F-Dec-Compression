/* Adapted from the Elf Java implementation by Spatio-Temporal Lab.
 * Included by permission for noncommercial use only, not under Apache-2.0.
 * See LICENSES/Elf-SElfStar.txt for attribution, sources and scope.
 */
#include "elf.h"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef DEBUG
    #include <stdlib.h>
    #include <time.h>
#endif

#include "codec_math.h"
#include "java_bitstream.h"
#include "elf_decimal.h"

// Erase insignificant bits from the floating-point number `v`
// and write erasure metadata into `buf`.
//
// `last_beta_star` is updated if `beta_star` changes.
static uint64_t erase(struct elf_encoder *comp, struct bits_buffer *buf, double v);

// Restore the erased bits from `v_erased_bits` and return the original value.
static double restore(uint64_t v_erased_bits, int beta_star);

/// Initialize the compressor.
static void compressor_init(struct elf_encoder *comp);

// Compress `value` with XOR compression and write to `buf`.
static void xor_compress(
    struct elf_encoder  *comp,
    struct bits_buffer *buf,
    uint64_t            value
);

// Restore the value before applying XOR compression.
static uint64_t xor_restore(struct elf_encoder *comp, struct bits_buffer *buf);

#ifndef FDEC_EXTERNAL_FLASH
void (*compress)(struct bits_buffer *buf, double *data, size_t length) = elf_compress;

void (*decompress)(struct bits_buffer *buf, double *data, size_t length) = elf_decompress;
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
    "time_us_decompress"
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
        &stats.time_us_decompress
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

void elf_init(struct elf_encoder *comp)
{
    compressor_init(comp);
}

static inline void append_value(struct elf_encoder *comp, struct bits_buffer *buf, double value)
{

    double v = value;
    uint64_t v_erased = erase(comp, buf, v);

    DEBUG_PRINT("v: %f (%#" PRIx64 ")\n", v, bit_cast_double_to_u64(v));
    DEBUG_PRINT("v_erased: %#" PRIx64 "\n", v_erased);

    xor_compress(comp, buf, v_erased);
    buffer_commit(buf);

    DEBUG_PRINT("\n", 0);
}

void elf_append(struct elf_encoder *comp, struct bits_buffer *buf, double value)
{
    STAT(num_elems, 1);
    append_value(comp, buf, value);
}

void elf_finish(struct elf_encoder *comp, struct bits_buffer *buf)
{
    append_value(comp, buf, bit_cast_u64_to_double(UINT64_C(0x7ff8000000000000)));
    java_bits_append(buf, 0, 1);
    java_bits_finish(buf);
    STAT(compressed_size_bits, buf->flash_cursor);
}

void elf_compress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif

    struct elf_encoder comp;
    elf_init(&comp);
    for (size_t i = 0; i < length; i++)
        elf_append(&comp, buf, data[i]);
    elf_finish(&comp, buf);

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

void elf_decompress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif
    struct elf_encoder comp;
    compressor_init(&comp);

    for (size_t i = 0; i < length; i++) {
        bool erased = true;
        if (java_bits_read(buf, 1)) {
            erased = java_bits_read(buf, 1);
            if (erased)
                comp.last_beta_star = java_bits_read(buf, 4);
        }
        uint64_t v_erased = xor_restore(&comp, buf);
        data[i] = erased ? restore(v_erased, comp.last_beta_star) : bit_cast_u64_to_double(v_erased);
        DEBUG_PRINT("v_erased: %#" PRIx64 "\n", v_erased);
        DEBUG_PRINT("v: %f (%#" PRIx64 ")\n", data[i], bit_cast_double_to_u64(data[i]));
        DEBUG_PRINT("\n", 0);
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

static uint64_t erase(struct elf_encoder *comp, struct bits_buffer *buf, double v)
{
    uint64_t v_erased;
    uint64_t v_bits = bit_cast_double_to_u64(v);

    if (v == 0.0 || isinf(v) || isnan(v)) {
        java_bits_append(buf, 2, 2);  // Case 10: no erasure.
        v_erased = isnan(v) ? UINT64_C(0x7ff8000000000000) : v_bits;
    } else {
        int alpha, beta_star;
        elf_alpha_beta(v, comp->last_beta_star, 17, &alpha, &beta_star);
        int e = (v_bits >> 52) & 0x7ff;
        int erase_bits = 52 - (elf_falpha(alpha) + e - 1023);
        uint64_t mask = UINT64_MAX << (erase_bits & 63);
        if ((v_bits & ~mask) && erase_bits > 4) {
            if (beta_star == comp->last_beta_star) {
                java_bits_append(buf, 0, 1);
            } else {
                java_bits_append(buf, beta_star | 0x30, 6);
                comp->last_beta_star = beta_star;
            }
            v_erased = mask & v_bits;
        } else {
            java_bits_append(buf, 2, 2);
            v_erased = v_bits;
        }
    }

    return v_erased;
}

static double restore(uint64_t v_erased_bits, int beta_star)
{
    return elf_restore_decimal(v_erased_bits, beta_star);
}

static void compressor_init(struct elf_encoder *comp)
{
    comp->prev_value          = 0;
    comp->prev_leading_zeros  = UINT8_MAX;
    comp->prev_trailing_zeros = UINT8_MAX;
    comp->is_first_value      = true;
    comp->last_beta_star      = UINT8_MAX;
}

static void xor_compress(
    struct elf_encoder *comp,
    struct bits_buffer *buf,
    uint64_t value
) {
    if (comp->is_first_value) {
        uint8_t num_trailing = value ? trailing_zeros_u64(value) : 64;
        java_bits_append(buf, num_trailing, 7);
        if (num_trailing < 63)
            java_bits_append(buf, value >> (num_trailing + 1), 63 - num_trailing);
        comp->prev_value     = value;
        comp->is_first_value = false;
        return;
    }

    uint64_t xor = value ^ comp->prev_value;

    if (xor == 0) {
        // Case 01: no change
        java_bits_append(buf, 0x1, 2);
    }
    else {
        comp->prev_value = value;

        uint8_t num_leading  = leading_round[leading_zeros_u64(xor)];
        uint8_t num_trailing = trailing_zeros_u64(xor);

        if (num_leading == comp->prev_leading_zeros
                && num_trailing >= comp->prev_trailing_zeros) {
            // Case 00: use previous leading/trailing zeros
            int num_center = 64 - comp->prev_leading_zeros - comp->prev_trailing_zeros;
            uint64_t center_bits =
                comp->prev_trailing_zeros == 64 ? 0 : xor >> comp->prev_trailing_zeros;
            java_bits_append(buf, 0x0, 2);
            java_bits_append(buf, center_bits, num_center);

            DEBUG_PRINT("num_center: %d\n", num_center);
        }
        else {
            comp->prev_leading_zeros  = num_leading;
            comp->prev_trailing_zeros = num_trailing;

            int     num_center         = 64 - num_leading - num_trailing;
            uint8_t stored_num_leading = leading_repr[num_leading];

            if (num_center <= 16) {
                // Case 10: 4 bits for num_center
                java_bits_append(buf, 0x2, 2);
                java_bits_append(buf, stored_num_leading, 3);
                // Note: 16 will be encoded as 0.
                // Since num_center cannot be 0, this is invertible. This is because, if
                // num_center was 0, then xor would be 0, which should have been handled
                // in Case 01.
                java_bits_append(buf, num_center & 0xf, 4);
            }
            else {
                // Case 11: 6 bits for num_center
                java_bits_append(buf, 0x3, 2);
                java_bits_append(buf, stored_num_leading, 3);
                // Note: 64 will be encoded as 0
                java_bits_append(buf, num_center & 0x3f, 6);
            }
            DEBUG_PRINT("stored_num_leading: %d\n", stored_num_leading);
            DEBUG_PRINT("num_center: %d\n", num_center);

            uint64_t stored_center_bits = num_trailing == 64 ? 0 : xor >> num_trailing;
            java_bits_append(buf, stored_center_bits >> 1, num_center - 1);

            DEBUG_PRINT("stored_center_bits: %#" PRIx64 "\n", stored_center_bits);
        }
    }
}

static uint64_t xor_restore(struct elf_encoder *comp, struct bits_buffer *buf)
{
    if (comp->is_first_value) {
        uint8_t num_trailing = java_bits_read(buf, 7) & 0x7f;
        uint64_t value = num_trailing == 64 ? 0 : ((java_bits_read(buf, 63 - num_trailing) << 1) | 1) << num_trailing;
        comp->prev_value = value;
        comp->is_first_value = false;
        return value;
    }

    uint64_t control_bits = java_bits_read(buf, 2);

    if (bits_eq(control_bits, 0x1, 2)) {
        // Case 01: no change
        return comp->prev_value;
    }
    else {
        uint64_t xor ;

        if (bits_eq(control_bits, 0x0, 2)) {
            // Case 00: use previous leading/trailing zeros
            int num_center = 64 - comp->prev_leading_zeros - comp->prev_trailing_zeros;
            uint64_t center_bits =
                java_bits_read(buf, num_center)
                & (num_center == 0 ? 0 : (uint64_t) UINT64_MAX >> (64 - num_center));
            xor = comp->prev_trailing_zeros == 64
                   ? 0
                   : center_bits << comp->prev_trailing_zeros;

            DEBUG_PRINT("num_center: %d\n", num_center);
            DEBUG_PRINT("center_bits: %#" PRIx64 "\n", center_bits);
        }
        else {
            uint8_t stored_num_leading = java_bits_read(buf, 3) & 0x7;
            uint8_t num_leading        = leading_repr_inv[stored_num_leading];

            int num_center;
            if (bits_eq(control_bits, 0x2, 2)) {
                // Case 10: 4 bits for num_center
                num_center = java_bits_read(buf, 4) & 0xf;
                num_center = num_center == 0 ? 16 : num_center;
            }
            else {
                // Case 11: 6 bits for num_center
                num_center = java_bits_read(buf, 6) & 0x3f;
                num_center = num_center == 0 ? 64 : num_center;
            }

            DEBUG_PRINT("stored_num_leading: %d\n", stored_num_leading);
            DEBUG_PRINT("num_center: %d\n", num_center);

            uint8_t num_trailing      = 64 - num_leading - num_center;
            comp->prev_leading_zeros  = num_leading;
            comp->prev_trailing_zeros = num_trailing;

            uint64_t center_bits =
                ((java_bits_read(buf, num_center - 1) << 1) | 1);
            xor = center_bits << num_trailing;

            DEBUG_PRINT("center_bits: %#" PRIx64 "\n", center_bits);
        }

        uint64_t value   = comp->prev_value ^ xor;
        comp->prev_value = value;
        return value;
    }
}
