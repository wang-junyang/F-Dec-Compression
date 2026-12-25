#ifndef UTILS_H
#define UTILS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Debug utilities */

#ifdef DEBUG
    #include <assert.h>
    #include <inttypes.h>
    #include <stdio.h>
    #include <stdio.h>
    #include <string.h>

    #define DEBUG_PRINT(fmt, ...)  \
        do {                       \
            fprintf(               \
                stderr,            \
                "[%s:%d %s] " fmt, \
                __FILE__,          \
                __LINE__,          \
                __func__,          \
                ##__VA_ARGS__      \
            );                     \
        }                          \
        while (0)
    #define DEBUG_ASSERT(cond) assert(cond)

// Optional codec statistics.
//
// A codec built in debug mode defines this structure to
// be able to export statistics.
struct stats;

// Global statistics variable
extern struct stats stats;

    // Macro to update statistics
    #define STAT(field, num)    \
        do {                    \
            stats.field += num; \
        }                       \
        while (0)

// Metadata export functions for dynamic introspection

// Get the number of fields in struct stats.
size_t stats_get_field_count(void);

// Get the name of the field at index.
// Returns NULL if index is out of bounds.
const char *stats_get_field_name(size_t index);

// Get the value of the field at index.
// Returns pointer to the field value, or NULL if index is out of bounds.
size_t *stats_get_field_value_ptr(size_t index);

#else
    #define DEBUG_PRINT(fmt, ...)  do {} while (0)
    #define DEBUG_ASSERT(cond)     do {} while (0)
    #define STAT(field, num)       do {} while (0)
#endif  // DEBUG


/* Constants */

#define LOG2_10 3.3219280948873621817  // log2(10)
#define LOG10_2 0.30102999566398119802 // log10(2)


/* Interface to NOR flash device */

#ifdef FDEC_EXTERNAL_FLASH
/* The application owns the storage; reads cannot overlap a program operation. */
struct nor_flash_dev {
    void *context;
    size_t size;
    void (*read)(void *, uint8_t *, size_t, size_t);
    void (*program)(void *, const uint8_t *, size_t, size_t);
};

static inline void nor_flash_init(struct nor_flash_dev *dev)
{
    (void) dev;  // The application erases and binds the region before use.
}

static inline void nor_flash_read(const struct nor_flash_dev *dev, uint8_t *dst,
                                  size_t address, size_t length)
{
    size_t n = address < dev->size ? dev->size - address : 0;
    if (n > length)
        n = length;
    if (n)
        dev->read(dev->context, dst, address, n);
    if (n < length)
        memset(dst + n, 0xff, length - n);
}

static inline void nor_flash_write(struct nor_flash_dev *dev, const uint8_t *src,
                                   size_t address, size_t length)
{
    dev->program(dev->context, src, address, length);
}

struct nor_flash_window {
    const struct nor_flash_dev *dev;
    size_t base, size, first, available;
    uint8_t bytes[64];
};

/* Callers request at most one window. */
static inline const uint8_t *nor_flash_view(struct nor_flash_window *window,
                                            size_t offset, size_t length)
{
    if (offset < window->first || offset - window->first > window->available ||
        length > window->available - (offset - window->first)) {
        window->first = offset;
        size_t left = window->size - offset;  // The codec checked the requested bounds.
        window->available = left < sizeof(window->bytes) ? left : sizeof(window->bytes);
        nor_flash_read(window->dev, window->bytes, window->base + offset, window->available);
    }
    return window->bytes + (offset - window->first);
}
#else
// Simulated NOR flash device
struct nor_flash_dev
{
    // Data buffer, initialized to all 1s. This is where the compressed data is
    // stored.
    uint8_t data[128 * 1024 * 1024];
};

// Initialize the NOR flash device.
static inline void nor_flash_init(struct nor_flash_dev *dev)
{
    memset(dev->data, 0xFF, sizeof(dev->data));
}

// Read `length` bytes into `buffer` from `address` of the NOR flash device.
static inline void nor_flash_read(
    struct nor_flash_dev *dev,
    uint8_t              *buffer,
    size_t                address,
    size_t                length
) {
    memcpy(buffer, &dev->data[address], length);
}

#ifdef FDEC_TEST_POWER_CUT
void fdec_test_after_program_byte(const struct nor_flash_dev *dev, size_t address);
#endif

// Write `length` bytes from `buffer` into `address` of the NOR flash device.
static inline void nor_flash_write(
    struct nor_flash_dev *dev,
    const uint8_t        *buffer,
    size_t                address,
    size_t                length
) {
    for (size_t i = 0; i < length; i++) {
        dev->data[address + i] &= buffer[i];
#ifdef FDEC_TEST_POWER_CUT
        fdec_test_after_program_byte(dev, address + i);
#endif
    }
}
#endif  // FDEC_EXTERNAL_FLASH

/* Buffer operations */

// Size of the bits buffer in bytes (3 * 64 bits, supporting read/write 128 bits
// starting from any bit offset)
#define BITS_BUFFER_SIZE_BYTES 24
// Size of the bits buffer in bits
#define BITS_BUFFER_SIZE_BITS (BITS_BUFFER_SIZE_BYTES * 8)

// Buffer for bit-level operation
struct bits_buffer
{
    // Underlying NOR flash device
    struct nor_flash_dev flash_dev;
    // Current read/write position in bits of the NOR flash
    size_t flash_cursor;
    // Current read/write position in bits of the buffer
    size_t buf_pos;
    // Data buffer
    uint8_t buf[BITS_BUFFER_SIZE_BYTES];
};

// Initialize the bits buffer for writing. To read, `buffer_seek( , , false)`
// must be called then.
//
// Note: This function is not static because the Python test program needs to
// call it.
void buffer_init(struct bits_buffer *buf);

// Append `bits` least significant bits of `value` to `buf`.
//
// The data will be buffered. It will only be committed to the NOR flash when
// `buffer_commit` is called.
//
// `bits` must be in the range [0, 64].
//
// This write must not exceed the buffer size.
static inline void buffer_append(
    struct bits_buffer *buf,
    uint64_t            value,
    int                 bits
);

// Write `bits` least significant bits of `value` to `buf` starting at bit
// position `pos`. The written location must not exceed the current cursor
// position.
//
// The data will NOT be buffered and will be written immediately to the NOR
// flash.
//
// `bits` must be in the range [0, 64].
static inline void buffer_write_to(
    struct bits_buffer *buf,
    uint64_t            value,
    int                 bits,
    size_t              pos
);

// Read `bits` bits from `buf` starting from the current position and return
// them as `bits` least significant bits of the returned `uint64_t`.
//
// The data will be read from the NOR flash in a lazy manner.
//
// `bits` must be in the range [0, 64].
static inline uint64_t buffer_read(struct bits_buffer *buf, int bits);

// Read `bits` bits from `buf` starting from bit position `pos` and return them
// as `bits` least significant bits of the returned `uint64_t`.
//
// The data will be read from the NOR flash immediately.
//
// `bits` must be in the range [0, 64].
static inline uint64_t buffer_read_from(
    struct bits_buffer *buf,
    int                 bits,
    size_t              pos
);

// Skip `bits` bits in `buf` (i.e., advance the cursor into the data stream on
// the NOR flash). The existing buffer will be committed first.
static inline void buffer_write_skip(
    struct bits_buffer *buf,
    size_t              bits
);

// Seek to bit position `pos` in `buf`. If writing, the buffer will be prepared
// for writing then; same for reading.
//
// This will commit the current buffer immediately.
static inline void buffer_seek(
    struct bits_buffer *buf,
    size_t              pos,
    bool                write
);

// Get the real flash cursor position in bits (the cursor assuming the current
// buffer have been committed).
static inline size_t buffer_flash_cursor(struct bits_buffer *buf);

// Commit the current buffer contents to the NOR flash device.
static inline void buffer_commit(struct bits_buffer *buf);

static inline void buffer_append(
    struct bits_buffer *buf,
    uint64_t            value,
    int                 bits
) {
    DEBUG_ASSERT(bits >= 0 && bits <= 64);
    if (buf->buf_pos + bits > BITS_BUFFER_SIZE_BITS) {
        buffer_commit(buf);
    }

    if (bits == 0) return;

    value |= bits != 64 ? UINT64_MAX << bits : 0;

    int byte_offset = buf->buf_pos / 8;
    int bit_offset  = buf->buf_pos % 8;
    int bytes_span  = (bit_offset + bits + 7) / 8;

    uint8_t  bytes_write[9];
    uint64_t temp = (value << bit_offset) | ~(UINT64_MAX << bit_offset);
    memcpy(&bytes_write[0], &temp, sizeof(uint64_t));
    bytes_write[8] = (uint8_t) (value >> ((64 - bit_offset) & 63))
                   | (UINT8_MAX << bit_offset);

    for (int i = 0; i < bytes_span; i++) {
        buf->buf[byte_offset + i] &= bytes_write[i];
    }

    buf->buf_pos += bits;
}

static inline void buffer_append_u8(
    struct bits_buffer *buf,
    uint8_t             value,
    int                 bits
) {
    DEBUG_ASSERT(bits > 0 && bits <= 8);
    if (buf->buf_pos + bits > BITS_BUFFER_SIZE_BITS) {
        buffer_commit(buf);
    }

    value |= UINT32_MAX << bits;  // Note integer promotion

    int byte_offset = buf->buf_pos / 8;
    int bit_offset  = buf->buf_pos % 8;
    int bytes_span  = (bit_offset + bits + 7) / 8;

    buf->buf[byte_offset] &= (value << bit_offset) | ~(UINT8_MAX << bit_offset);
    if (bytes_span == 2) {
        buf->buf[byte_offset + 1] &= (value >> (8 - bit_offset)) | (UINT8_MAX << bit_offset);
    }

    buf->buf_pos += bits;
}

static inline void buffer_write_to(
    struct bits_buffer *buf,
    uint64_t            value,
    int                 bits,
    size_t              pos
) {
    DEBUG_ASSERT(bits >= 0 && bits <= 64);
    DEBUG_ASSERT(pos + bits <= buf->flash_cursor);

    if (bits == 0) return;

    value |= bits != 64 ? UINT64_MAX << bits : 0;

    int byte_offset = pos / 8;
    int bit_offset  = pos % 8;
    int bytes_span  = (bit_offset + bits + 7) / 8;

    uint8_t  bytes_write[9];
    uint64_t temp = (value << bit_offset) | ~(UINT64_MAX << bit_offset);
    memcpy(&bytes_write[0], &temp, sizeof(uint64_t));
    bytes_write[8] = (uint8_t) (value >> ((64 - bit_offset) & 63))
                   | (UINT8_MAX << bit_offset);

    nor_flash_write(&buf->flash_dev, bytes_write, byte_offset, bytes_span);
}

static inline uint64_t buffer_read(struct bits_buffer *buf, int bits)
{
    DEBUG_ASSERT(bits >= 0 && bits <= 64);

    if (bits == 0) return 0;

    int byte_offset  = buf->buf_pos / 8;
    int bit_offset   = buf->buf_pos % 8;
    int bytes_span   = (bit_offset + bits + 7) / 8;
    int bytes_remain = BITS_BUFFER_SIZE_BYTES - byte_offset;

    int bytes_remain_to_read =
        bytes_span < bytes_remain ? bytes_span : bytes_remain;
    uint8_t bytes_read[9];
    memcpy(&bytes_read[0], &buf->buf[byte_offset], bytes_remain_to_read);

    if (bytes_remain_to_read < bytes_span) {
        nor_flash_read(
            &buf->flash_dev,
            buf->buf,
            buf->flash_cursor / 8,
            BITS_BUFFER_SIZE_BYTES
        );
        buf->flash_cursor += BITS_BUFFER_SIZE_BITS;
        memcpy(
            &bytes_read[bytes_remain_to_read],
            &buf->buf[0],
            bytes_span - bytes_remain_to_read
        );
    }

    uint64_t value;
    memcpy(&value, &bytes_read[0], sizeof(uint64_t));
    value >>= bit_offset;

    if (bits + bit_offset > 64) {
        value |= (uint64_t) bytes_read[8] << (64 - bit_offset);
    }

    buf->buf_pos = buf->buf_pos + bits > BITS_BUFFER_SIZE_BITS
                     ? buf->buf_pos + bits - BITS_BUFFER_SIZE_BITS
                     : buf->buf_pos + bits;
    return value;
}

static inline uint64_t buffer_read_from(
    struct bits_buffer *buf,
    int                 bits,
    size_t              pos
) {
    DEBUG_ASSERT(bits >= 0 && bits <= 64);

    if (bits == 0) return 0;

    int byte_offset = pos / 8;
    int bit_offset  = pos % 8;
    int bytes_span  = (bit_offset + bits + 7) / 8;

    uint8_t bytes_read[9];
    nor_flash_read(&buf->flash_dev, bytes_read, byte_offset, bytes_span);

    uint64_t value;
    memcpy(&value, &bytes_read[0], sizeof(uint64_t));
    value >>= bit_offset;

    if (bits + bit_offset > 64) {
        value |= (uint64_t) bytes_read[8] << (64 - bit_offset);
    }

    return value;
}

static inline void buffer_write_skip(struct bits_buffer *buf, size_t bits)
{
    buffer_commit(buf);
    buf->flash_cursor += bits;
    buf->buf_pos = (buf->buf_pos + bits) % 8;
}

static inline void buffer_seek(
    struct bits_buffer *buf,
    size_t              pos,
    bool                write
) {
    if (write) {
        buffer_commit(buf);
    }
    buf->flash_cursor = pos;
    buf->buf_pos      = pos % 8 + (write ? 0 : BITS_BUFFER_SIZE_BITS);
}

static inline size_t buffer_flash_cursor(struct bits_buffer *buf)
{
    return (buf->flash_cursor & ~0x7) + buf->buf_pos;
}

static inline void buffer_commit(struct bits_buffer *buf)
{
    if (buf->buf_pos == 0) return;

    nor_flash_write(
        &buf->flash_dev,
        buf->buf,
        buf->flash_cursor / 8,
        (buf->buf_pos + 7) / 8
    );
    memset(buf->buf, 0xff, sizeof(buf->buf));
    buf->flash_cursor = (buf->flash_cursor & ~0x7) + buf->buf_pos;
    buf->buf_pos     %= 8;
}

/* Bit operations */

// Compare `bits` least significant bits of `value` and `expected`.
static inline bool bits_eq(uint64_t value, uint64_t expected, int bits)
{
    uint64_t mask = bits == 0 ? 0 : UINT64_MAX >> (64 - bits);
    return !((value ^ expected) & mask);
}

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L
    #define C23_AVAILABLE
    #include <stdbit.h>
#endif

static inline int leading_zeros_u64(uint64_t value)
{
    if (!value)
        return 64;
#if defined(C23_AVAILABLE)  // C23
    return stdc_leading_zeros_ull(value);
#elif defined(__CC_ARM) && !defined(NO_ARMCC_BUILTIN)
    uint32_t high = (uint32_t) (value >> 32);
    return high ? __clz(high) : 32 + __clz((uint32_t) value);
#elif defined(__GNUC__) && !defined(NO_GNUC_BUILTIN)  // GCC
    return __builtin_clzll(value);
#else
    for (int i = 0; i < 64; i++) {
        if (value & (1ULL << (63 - i))) {
            return i;
        }
    }
    return 64;
#endif
}

static inline int trailing_zeros_u64(uint64_t value)
{
    if (!value)
        return 64;
#if defined(C23_AVAILABLE)  // C23
    return stdc_trailing_zeros_ull(value);
#elif defined(__CC_ARM) && !defined(NO_ARMCC_BUILTIN)
    return 63 - leading_zeros_u64(value & (UINT64_C(0) - value));
#elif defined(__GNUC__) && !defined(NO_GNUC_BUILTIN)  // GCC
    return __builtin_ctzll(value);
#else
    for (int i = 0; i < 64; i++) {
        if (value & (1ULL << i)) {
            return i;
        }
    }
    return 64;
#endif
}

#define bit_cast_func(S, T, sname, tname)              \
    static inline T bit_cast_##sname##_to_##tname(S x) \
    {                                                  \
        union {S s; T t;} u = {x};                     \
        return u.t;                                    \
    }

bit_cast_func(uint64_t, double, u64, double)
bit_cast_func(double, uint64_t, double, u64)
bit_cast_func(int64_t, double, i64, double)
bit_cast_func(double, int64_t, double, i64)


/* Compression interface (actually useless) */

// Pointer to the compression function to use.
extern void (*compress)(struct bits_buffer *buf, double *data, size_t length);

// Pointer to the decompression function to use.
extern void (*decompress)(struct bits_buffer *buf, double *data, size_t length);

#endif  // UTILS_H
