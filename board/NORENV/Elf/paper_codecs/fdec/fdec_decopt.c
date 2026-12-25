#include "fdec_decopt.h"
#if defined(FDEC_EXTERNAL_FLASH) && defined(FDEC_BOARD_FASTPOW)
#define FDEC_FASTPOW
#endif
#include "fdec_decimal.h"
#include "fdec_avx2.h"

#include <stdbool.h>
#include <string.h>

#define HEADER_BYTES 12
#define GROUP_VALUES 8
#define BLOCK_SLOTS 128
#define MAX_WIDTH 52
#define RAW_WIDTH 64
#define MIN_WIDTH 4
#ifndef FDEC_DECOPT_WIDTH_STEP
#define FDEC_DECOPT_WIDTH_STEP 4
#endif
#if FDEC_DECOPT_WIDTH_STEP != 1 && FDEC_DECOPT_WIDTH_STEP != 2 && \
    FDEC_DECOPT_WIDTH_STEP != 4 && FDEC_DECOPT_WIDTH_STEP != 8
#error Invalid FDEC_DECOPT_WIDTH_STEP
#endif
#define RAW_SWITCH 3

/* A committed header also contains the block's first value. */
#define HEADER_ERASED 0xff
#define HEADER_VALUE  0xfe
#define HEADER_RETIRED 0xfd
#define HEADER_COMPACT 0xfb

/* Compact blocks infer the termination position from the committed prefix. */
#define GROUP_TORN  0xfe
#define GROUP_CLOSE 0xfd

enum slot_mark { SLOT_VALUE = 0, SLOT_RETIRED = 1 };

static size_t ceil_byte(size_t bits)
{
    return bits / 8 + (bits % 8 != 0);
}

static uint64_t low_mask(unsigned width)
{
    return width == 64 ? UINT64_MAX : (UINT64_C(1) << width) - 1;
}

static uint64_t zigzag(int64_t value)
{
    return ((uint64_t) value << 1) ^ (uint64_t) -(value < 0);
}

static int64_t unzigzag(uint64_t code)
{
    return (int64_t) ((code >> 1) ^ (uint64_t) -(code & 1));
}

#ifdef FDEC_EXTERNAL_FLASH
typedef struct nor_flash_window *scan_image;
static inline const uint8_t *scan_view(scan_image image, size_t byte, size_t length)
{
    return nor_flash_view(image, byte, length);
}
#else
typedef const uint8_t *scan_image;
static inline const uint8_t *scan_view(scan_image image, size_t byte, size_t length)
{
    (void) length;
    return image + byte;
}
#endif

static uint64_t get_bits(scan_image image, size_t bit, unsigned width)
{
    if (!width)
        return 0;
    unsigned shift = bit % 8;
    unsigned bytes = (shift + width + 7) / 8;
    const uint8_t *src = scan_view(image, bit / 8, bytes);
    uint64_t value = (uint64_t) src[0] >> shift;
    for (unsigned i = 1; i < bytes; i++)
        value |= (uint64_t) src[i] << (8 * i - shift);
    return value & low_mask(width);
}

static uint64_t double_bits(double value)
{
    uint64_t bits;
    memcpy(&bits, &value, 8);
    return bits;
}

static bool valid_mantissa(int64_t integer)
{
    return integer >= -FDEC_MANTISSA_MAX && integer <= FDEC_MANTISSA_MAX;
}

static double restore(const struct fdec_decopt_cursor *cursor, int64_t integer)
{
    return cursor->exponent < 0 ? (double) integer / cursor->scale
                                : (double) integer * cursor->scale;
}

static void prepare_group(struct fdec_decopt_cursor *cursor, size_t offset)
{
    cursor->tag = offset;
    cursor->bit = (offset + 2) * 8;
}

static void finish_block(struct fdec_decopt_cursor *cursor)
{
    cursor->active = 0;
    cursor->offset = ceil_byte(cursor->bit);
    cursor->used = cursor->offset;
}

static void start_block(struct fdec_decopt_cursor *cursor, unsigned width,
                         int16_t exponent, int64_t integer,
                         unsigned header_size, bool compact)
{
    cursor->width = width;
    cursor->exponent = exponent;
    cursor->previous = integer;
    cursor->header_size = header_size;
    cursor->compact = compact;
    cursor->scale = width == RAW_WIDTH ? 1.0 : pow_10i(exponent < 0 ? -exponent : exponent);
    cursor->slot = 0;
    cursor->active = 1;
    cursor->used = cursor->offset + header_size;
    cursor->count++;
    prepare_group(cursor, cursor->used);
}

static void advance(struct fdec_decopt_cursor *cursor, unsigned slots,
                    unsigned bits)
{
    cursor->slot += slots;
    cursor->bit += bits;
    cursor->count += slots;
    cursor->used = ceil_byte(cursor->bit);
    if (cursor->slot == BLOCK_SLOTS)
        finish_block(cursor);
    else if (cursor->slot % GROUP_VALUES == 0)
        prepare_group(cursor, cursor->used);
}

static uint8_t image_byte(scan_image image, size_t size, size_t offset)
{
    return offset < size ? *scan_view(image, offset, 1) : UINT8_MAX;
}

static bool in_bounds(size_t bit, unsigned width, size_t size)
{
    size_t limit = size * 8;
    return bit <= limit && width <= limit - bit;
}

int fdec_decopt_has_avx2(void)
{
#ifdef HAVE_AVX2_KERNEL
    return __builtin_cpu_supports("avx2") != 0;
#else
    return 0;
#endif
}

#ifdef HAVE_AVX2_KERNEL
static AVX2 __m256i unpack_four(const uint8_t *group, unsigned width, unsigned index)
{
    if (!width)
        return _mm256_setzero_si256();
    if (width == 4) {
        uint16_t word;
        memcpy(&word, group + index / 2, 2);
        __m256i shifts = _mm256_setr_epi64x(0, 4, 8, 12);
        return _mm256_and_si256(_mm256_srlv_epi64(_mm256_set1_epi64x(word), shifts),
                                _mm256_set1_epi64x(15));
    }
    if (width == 8) {
        uint32_t word;
        memcpy(&word, group + index, 4);
        return _mm256_cvtepu8_epi64(_mm_cvtsi32_si128((int) word));
    }
    if (width == 12) {
        /* decode_group pads the packed bytes for widths with an overread. */
        uint64_t word;
        memcpy(&word, group + index * 3 / 2, 8);
        __m256i shifts = _mm256_setr_epi64x(0, 12, 24, 36);
        return _mm256_and_si256(_mm256_srlv_epi64(_mm256_set1_epi64x((long long) word), shifts),
                                _mm256_set1_epi64x(4095));
    }
    if (width == 16) {
        uint64_t word;
        memcpy(&word, group + 2 * index, 8);
        return _mm256_cvtepu16_epi64(_mm_cvtsi64_si128((long long) word));
    }
    if (width == 32)
        return _mm256_cvtepu32_epi64(_mm_loadu_si128((const __m128i *) (group + 4 * index)));
    __m256i offsets = _mm256_setr_epi64x(index * width, (index + 1) * width,
                                        (index + 2) * width, (index + 3) * width);
    __m256i bytes = _mm256_srli_epi64(offsets, 3);
    __m256i shifts = _mm256_and_si256(offsets, _mm256_set1_epi64x(7));
    __m256i words = _mm256_i64gather_epi64((const long long *) group, bytes, 1);
    return _mm256_and_si256(_mm256_srlv_epi64(words, shifts), _mm256_set1_epi64x(low_mask(width)));
}

static AVX2 int decode_group(double *output, const uint8_t *group,
                              struct fdec_decopt_cursor *cursor)
{
    uint8_t padded[56] = {0};
    unsigned width = cursor->width;
    if (width != 0 && width != 4 && width != 8 && width != 16 && width != 32) {
        /* Eight packed values occupy width bytes. A gather may read past it. */
        memcpy(padded, group, width);
        group = padded;
    }
    __m256i carry = _mm256_set1_epi64x(cursor->previous);
    __m256i one = _mm256_set1_epi64x(1);
    __m256i maximum = _mm256_set1_epi64x(FDEC_MANTISSA_MAX);
    __m256i minimum = _mm256_set1_epi64x(-FDEC_MANTISSA_MAX);
    __m256d scale = _mm256_set1_pd(cursor->scale);
    for (unsigned i = 0; i < GROUP_VALUES; i += 4) {
        __m256i code = unpack_four(group, width, i);
        __m256i negative = _mm256_sub_epi64(_mm256_setzero_si256(), _mm256_and_si256(code, one));
        __m256i delta = _mm256_xor_si256(_mm256_srli_epi64(code, 1), negative);
        __m256i values = _mm256_add_epi64(fdec_prefix_sum(delta), carry);
        __m256i bad = _mm256_or_si256(_mm256_cmpgt_epi64(values, maximum),
                                     _mm256_cmpgt_epi64(minimum, values));
        if (_mm256_movemask_pd(_mm256_castsi256_pd(bad)))
            return FDEC_DECOPT_FORMAT;
        carry = _mm256_permute4x64_epi64(values, 0xff);
        __m256d real = fdec_mantissa_to_double(values);
        real = cursor->exponent < 0 ? _mm256_div_pd(real, scale) : _mm256_mul_pd(real, scale);
        _mm256_storeu_pd(output + i, real);
    }
    cursor->previous = _mm256_extract_epi64(carry, 0);
    return FDEC_DECOPT_OK;
}
#endif

static int scan(scan_image image, size_t size, double *output, size_t output_capacity,
                 struct fdec_decopt_cursor *cursor, int simd)
{
    *cursor = (struct fdec_decopt_cursor) {0};
#ifdef FDEC_EXTERNAL_FLASH
    uint8_t values = UINT8_MAX, retired = UINT8_MAX;
#endif
    for (;;) {
        if (!cursor->active) {
            size_t offset = cursor->offset;
            uint8_t marker = image_byte(image, size, offset);
            if (marker == HEADER_ERASED) {
                for (unsigned i = 1; i < HEADER_BYTES && offset + i < size; i++)
                    cursor->dirty |= image_byte(image, size, offset + i) != UINT8_MAX;
                return FDEC_DECOPT_OK;
            }
            if (marker == HEADER_RETIRED) {
                if (size - offset < HEADER_BYTES)
                    return FDEC_DECOPT_FORMAT;
                cursor->offset += HEADER_BYTES;
                cursor->used = cursor->offset;
                continue;
            }
            unsigned width, header_size;
            int16_t exponent;
            uint64_t base;
            if (marker == HEADER_COMPACT) {
                if (size - offset < 3)
                    return FDEC_DECOPT_FORMAT;
                unsigned layout = image_byte(image, size, offset + 1) |
                                  (unsigned) image_byte(image, size, offset + 2) << 8;
                width = layout & 63;
                unsigned bytes = (layout >> 6) & 7;
                int encoded_exponent = layout >> 9;
                exponent = encoded_exponent >= 64 ? encoded_exponent - 128 : encoded_exponent;
                if (width == 63) {
                    if (bytes || exponent)
                        return FDEC_DECOPT_FORMAT;
                    width = RAW_WIDTH;
                    bytes = 8;
                }
                header_size = 3 + bytes;
                if (size - offset < header_size)
                    return FDEC_DECOPT_FORMAT;
                base = get_bits(image, (offset + 3) * 8, bytes * 8);
                if (width != RAW_WIDTH)
                    base = (uint64_t) unzigzag(base);
            } else if (marker == HEADER_VALUE) {
                if (size - offset < HEADER_BYTES)
                    return FDEC_DECOPT_FORMAT;
                unsigned layout = image_byte(image, size, offset + 1);
                width = layout & 0x7f;
                if (layout >> 7)
                    return FDEC_DECOPT_FORMAT;
                exponent = (int16_t) get_bits(image, (offset + 2) * 8, 16);
                base = get_bits(image, (offset + 4) * 8, 64);
                header_size = HEADER_BYTES;
            } else {
                return FDEC_DECOPT_FORMAT;
            }
            if ((width > MAX_WIDTH && width != RAW_WIDTH) || exponent < -308 || exponent > 308
                || (width == RAW_WIDTH && exponent)
                || (width != RAW_WIDTH && !valid_mantissa((int64_t) base)))
                return FDEC_DECOPT_FORMAT;
            if (output && cursor->count == output_capacity)
                return FDEC_DECOPT_FULL;
            start_block(cursor, width, exponent, (int64_t) base,
                        header_size, marker == HEADER_COMPACT);
            if (output) {
                double *dst = output + cursor->count - 1;
                if (width == RAW_WIDTH)
                    memcpy(dst, &base, 8);
                else
                    *dst = restore(cursor, (int64_t) base);
            }
        }

        unsigned position = cursor->slot % GROUP_VALUES;
#ifdef FDEC_EXTERNAL_FLASH
        /* Keep the two markers while walking the payload. In a wide group
         * the payload can move the read window past the markers. */
        if (position == 0) {
            values = image_byte(image, size, cursor->tag + SLOT_VALUE);
            retired = image_byte(image, size, cursor->tag + SLOT_RETIRED);
        }
#else
        uint8_t values = image_byte(image, size, cursor->tag + SLOT_VALUE);
        uint8_t retired = image_byte(image, size, cursor->tag + SLOT_RETIRED);
#endif
#if defined(FDEC_EXTERNAL_FLASH) || (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
        if (output && position == 0 && cursor->width == RAW_WIDTH && values == 0
            && retired == UINT8_MAX) {
            if (!in_bounds(cursor->bit, GROUP_VALUES * RAW_WIDTH, size))
                return FDEC_DECOPT_FORMAT;
            if (output_capacity - cursor->count < GROUP_VALUES)
                return FDEC_DECOPT_FULL;
            memcpy(output + cursor->count,
                   scan_view(image, cursor->bit / 8, GROUP_VALUES * sizeof(double)),
                   GROUP_VALUES * sizeof(double));
            advance(cursor, GROUP_VALUES, GROUP_VALUES * RAW_WIDTH);
            continue;
        }
#endif
#ifdef HAVE_AVX2_KERNEL
        if (simd && output && position == 0 && cursor->width <= MAX_WIDTH
            && values == 0 && retired == UINT8_MAX) {
            if (!in_bounds(cursor->bit, GROUP_VALUES * cursor->width, size))
                return FDEC_DECOPT_FORMAT;
            if (output_capacity - cursor->count < GROUP_VALUES)
                return FDEC_DECOPT_FULL;
            int status = decode_group(output + cursor->count, image + cursor->bit / 8, cursor);
            if (status)
                return status;
            advance(cursor, GROUP_VALUES, GROUP_VALUES * cursor->width);
            continue;
        }
#else
        (void) simd;
#endif
        unsigned value_bit = !(values & (1u << position));
        bool retired_bit = !cursor->compact && !(retired & (1u << position));
        if (value_bit && retired_bit)
            return FDEC_DECOPT_FORMAT;
        if (retired_bit) {
            unsigned width = cursor->width;
            if (!in_bounds(cursor->bit, width, size))
                return FDEC_DECOPT_FORMAT;
            cursor->bit += width;
            finish_block(cursor);
            continue;
        }
        if (!value_bit) {
            if (cursor->compact && retired != UINT8_MAX) {
                if (retired != GROUP_TORN && retired != GROUP_CLOSE)
                    return FDEC_DECOPT_FORMAT;
                unsigned width = retired == GROUP_TORN ? cursor->width : 0;
                if (!in_bounds(cursor->bit, width, size))
                    return FDEC_DECOPT_FORMAT;
                cursor->bit += width;
                finish_block(cursor);
                continue;
            }
            size_t end = size * 8;
            if (cursor->bit < end) {
                unsigned width = cursor->width;
                if (width > end - cursor->bit)
                    width = (unsigned) (end - cursor->bit);
                cursor->dirty = get_bits(image, cursor->bit, width) != low_mask(width);
            }
            return FDEC_DECOPT_OK;
        }
        unsigned width = cursor->width;
        if (!in_bounds(cursor->bit, width, size))
            return FDEC_DECOPT_FORMAT;
        if (output && cursor->count == output_capacity)
            return FDEC_DECOPT_FULL;
        uint64_t code = get_bits(image, cursor->bit, width);
        if (width == RAW_WIDTH) {
            if (output)
                memcpy(output + cursor->count, &code, 8);
        } else {
            uint64_t delta = (code >> 1) ^ (uint64_t) -(code & 1);
            cursor->previous = (int64_t) ((uint64_t) cursor->previous + delta);
            if (!valid_mantissa(cursor->previous))
                return FDEC_DECOPT_FORMAT;
            if (output)
                output[cursor->count] = restore(cursor, cursor->previous);
        }
        advance(cursor, 1, width);
    }
}

#ifdef FDEC_EXTERNAL_FLASH
static bool device_range(const struct nor_flash_dev *dev, size_t base, size_t size)
{
    return dev && base <= dev->size && size <= dev->size - base && size <= SIZE_MAX / 8 - 16;
}

int fdec_decopt_recover_device(const struct nor_flash_dev *dev, size_t base, size_t size,
                               double *output, size_t output_capacity, size_t *count)
{
    if (!count || !device_range(dev, base, size))
        return FDEC_DECOPT_FORMAT;
    struct nor_flash_window window = {.dev = dev, .base = base, .size = size};
    struct fdec_decopt_cursor cursor;
    int status = scan(&window, size, output, output_capacity, &cursor, 0);
    if (!status)
        *count = cursor.count;
    return status;
}

int fdec_decopt_open_device(struct fdec_decopt_writer *writer, const struct nor_flash_dev *dev,
                            size_t base, size_t capacity, fdec_decopt_program program, void *context)
{
    if (!writer || !program || !device_range(dev, base, capacity))
        return FDEC_DECOPT_FORMAT;
    struct nor_flash_window window = {.dev = dev, .base = base, .size = capacity};
    *writer = (struct fdec_decopt_writer) {.capacity = capacity,
        .program = program, .context = context};
    return scan(&window, capacity, NULL, 0, &writer->cursor, 0);
}
#else
int fdec_decopt_recover(const uint8_t *image, size_t size, double *output,
                         size_t output_capacity, size_t *count, int simd)
{
    if ((!image && size) || !count || size > SIZE_MAX / 8 - 16 || (simd && !fdec_decopt_has_avx2()))
        return FDEC_DECOPT_FORMAT;
    struct fdec_decopt_cursor cursor;
    int status = scan(image, size, output, output_capacity, &cursor, simd);
    if (!status)
        *count = cursor.count;
    return status;
}

int fdec_decopt_open(struct fdec_decopt_writer *writer, const uint8_t *image,
                      size_t capacity, fdec_decopt_program program, void *context)
{
    if (!writer || !image || !program || capacity > SIZE_MAX / 8 - 16)
        return FDEC_DECOPT_FORMAT;
    *writer = (struct fdec_decopt_writer) {.capacity = capacity,
        .program = program, .context = context};
    return scan(image, capacity, NULL, 0, &writer->cursor, 0);
}
#endif

static int program_mask(struct fdec_decopt_writer *writer, size_t offset,
                        const uint8_t *mask, unsigned length)
{
    if (writer->program(writer->context, offset, mask, length)) {
        writer->failed = 1;
        return FDEC_DECOPT_IO;
    }
    return FDEC_DECOPT_OK;
}

static int program_payload(struct fdec_decopt_writer *writer, size_t bit,
                           unsigned width, uint64_t value)
{
    /* An all-ones payload already has its final value in an erased slot. */
    if (value == low_mask(width))
        return FDEC_DECOPT_OK;
    uint8_t data[9];
    unsigned bytes = 0, shift = bit % 8;
    while (width) {
        unsigned take = width < 8 - shift ? width : 8 - shift;
        unsigned mask = (unsigned) low_mask(take);
        data[bytes++] = (uint8_t) (~(mask << shift) | ((value & mask) << shift));
        value >>= take;
        width -= take;
        shift = 0;
    }
    return program_mask(writer, bit / 8, data, bytes);
}

static int write_slot(struct fdec_decopt_writer *writer, enum slot_mark mark,
                       unsigned width, uint64_t payload)
{
    struct fdec_decopt_cursor *cursor = &writer->cursor;
    if (!in_bounds(cursor->bit, width, writer->capacity))
        return FDEC_DECOPT_FULL;
    if (mark != SLOT_RETIRED) {
        int status = program_payload(writer, cursor->bit, width, payload);
        if (status)
            return status;
    }
    uint8_t mask = (uint8_t) ~(1u << (cursor->slot % GROUP_VALUES));
    int status = program_mask(writer, cursor->tag + mark, &mask, 1);
    if (status)
        return status;
    if (mark == SLOT_RETIRED) {
        cursor->bit += width;
        finish_block(cursor);
        cursor->dirty = 0;
    } else {
        advance(cursor, 1, width);
    }
    return FDEC_DECOPT_OK;
}

static int retire_slot(struct fdec_decopt_writer *writer)
{
    struct fdec_decopt_cursor *cursor = &writer->cursor;
    if (cursor->compact) {
        unsigned width = cursor->dirty ? cursor->width : 0;
        if (!in_bounds(cursor->bit, width, writer->capacity))
            return FDEC_DECOPT_FULL;
        uint8_t mask = cursor->dirty ? GROUP_TORN : GROUP_CLOSE;
        int status = program_mask(writer, cursor->tag + SLOT_RETIRED, &mask, 1);
        if (!status) {
            cursor->bit += width;
            finish_block(cursor);
            cursor->dirty = 0;
        }
        return status;
    }
    return write_slot(writer, SLOT_RETIRED, cursor->width, 0);
}

static void remember_width(struct fdec_decopt_writer *writer, unsigned width)
{
    writer->widths[writer->width_index] = width;
    writer->width_index = (writer->width_index + 1) % sizeof(writer->widths);
    if (writer->width_count < sizeof(writer->widths))
        writer->width_count++;
}

static unsigned plan_width(const struct fdec_decopt_writer *writer)
{
    unsigned largest = 0, second = 0;
    for (unsigned i = 0; i < writer->width_count; i++) {
        unsigned observed = writer->widths[i];
        if (observed >= largest) {
            second = largest;
            largest = observed;
        } else if (observed > second) {
            second = observed;
        }
    }
    if (writer->width_count == 1)
        second = largest;
    if (second <= MIN_WIDTH)
        return MIN_WIDTH;
    unsigned rounded = (second + FDEC_DECOPT_WIDTH_STEP - 1) & ~(FDEC_DECOPT_WIDTH_STEP - 1);
    return rounded < MAX_WIDTH ? rounded : MAX_WIDTH;
}

static bool exact_at_scale(const struct fdec_decopt_cursor *cursor, double value,
                            int64_t *integer)
{
    double rounded = round(cursor->exponent < 0 ? value * cursor->scale : value / cursor->scale);
    if (!(rounded >= -FDEC_MANTISSA_MAX && rounded <= FDEC_MANTISSA_MAX))
        return false;
    *integer = (int64_t) rounded;
    return double_bits(restore(cursor, *integer)) == double_bits(value);
}

static int start_value(struct fdec_decopt_writer *writer, uint64_t base,
                        int16_t exponent, unsigned width)
{
    struct fdec_decopt_cursor *cursor = &writer->cursor;
    /* An uncommitted header always reserves the legacy span, even if its
     * length field was torn. A committed compact header uses only its bytes. */
    if (cursor->offset > writer->capacity || writer->capacity - cursor->offset < HEADER_BYTES)
        return FDEC_DECOPT_FULL;
    bool compact = exponent >= -64 && exponent <= 63;
    unsigned bytes = 8, prefix = 3;
    uint64_t payload = base;
    uint8_t header[HEADER_BYTES - 1];
    if (compact) {
        prefix = 2;
        unsigned layout = 63;
        if (width != RAW_WIDTH) {
            payload = zigzag((int64_t) base);
            bytes = ceil_byte(64 - leading_zeros_u64(payload));
            layout = width | (bytes << 6) | (((unsigned) exponent & 127) << 9);
        }
        header[0] = (uint8_t) layout;
        header[1] = (uint8_t) (layout >> 8);
    } else {
        header[0] = (uint8_t) width;
        header[1] = (uint8_t) exponent;
        header[2] = (uint8_t) ((uint16_t) exponent >> 8);
    }
    for (unsigned i = 0; i < bytes; i++)
        header[prefix + i] = (uint8_t) (payload >> (8 * i));
    int status = program_mask(writer, cursor->offset + 1, header, prefix + bytes);
    if (status)
        return status;
    uint8_t marker = compact ? HEADER_COMPACT : HEADER_VALUE;
    status = program_mask(writer, cursor->offset, &marker, 1);
    if (status)
        return status;
    start_block(cursor, width, exponent, (int64_t) base, 1 + prefix + bytes, compact);
    return FDEC_DECOPT_OK;
}

int fdec_decopt_append(struct fdec_decopt_writer *writer, double value)
{
    if (writer->failed)
        return FDEC_DECOPT_IO;
    struct fdec_decopt_cursor *cursor = &writer->cursor;
    if (cursor->dirty) {
        if (cursor->active) {
            int status = retire_slot(writer);
            if (status)
                return status;
        } else {
            if (cursor->offset > writer->capacity || writer->capacity - cursor->offset < HEADER_BYTES)
                return FDEC_DECOPT_FULL;
            uint8_t marker = HEADER_RETIRED;
            int status = program_mask(writer, cursor->offset, &marker, 1);
            if (status)
                return status;
            cursor->offset += HEADER_BYTES;
            cursor->used = cursor->offset;
            cursor->dirty = 0;
        }
    }

    int64_t integer;
    int16_t exponent;
    if (cursor->active && cursor->width != RAW_WIDTH) {
        if (exact_at_scale(cursor, value, &integer)) {
            int64_t delta = integer - cursor->previous;
            uint64_t code = zigzag(delta);
            unsigned width = 64 - leading_zeros_u64(code);
            remember_width(writer, width);
            if (width <= cursor->width) {
                int status = write_slot(writer, SLOT_VALUE, cursor->width, code);
                if (!status)
                    cursor->previous = integer;
                return status;
            }
        }
        int status = retire_slot(writer);
        if (status)
            return status;
    }

    integer = 0;
    exponent = 0;
    int16_t old_exponent = cursor->exponent;
    struct fdec_conversion conversion = fdec_conversion_initial();
    double cached_bound = 1e16;
    int16_t digits = 1;
    uint64_t exception = double_bits(value);
    bool decimal = fdec_decimal_extract(&conversion, &cached_bound, value, &integer, &digits, &exponent);
    if (cursor->active) {
        /* In a raw block, an isolated decimal match may cost two extra headers. */
        if (!decimal || writer->decimal_streak + 1 < RAW_SWITCH) {
            int status = write_slot(writer, SLOT_VALUE, RAW_WIDTH,
                                    decimal ? double_bits(value) : exception);
            if (!status)
                writer->decimal_streak = decimal ? writer->decimal_streak + 1 : 0;
            return status;
        }
        int status = retire_slot(writer);
        if (status)
            return status;
    }
    writer->decimal_streak = 0;
    if (!decimal)
        return start_value(writer, exception, 0, RAW_WIDTH);
    if (exponent != old_exponent)
        writer->width_count = writer->width_index = 0;
    return start_value(writer, (uint64_t) integer, exponent, plan_width(writer));
}
