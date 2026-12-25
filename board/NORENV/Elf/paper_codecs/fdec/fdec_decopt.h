#ifndef FDEC_DECOPT_H
#define FDEC_DECOPT_H

#include <stddef.h>
#include <stdint.h>

#ifdef FDEC_EXTERNAL_FLASH
struct nor_flash_dev;
#endif

enum fdec_decopt_status {
    FDEC_DECOPT_OK = 0,
    FDEC_DECOPT_IO = -1,
    FDEC_DECOPT_FULL = -2,
    FDEC_DECOPT_FORMAT = -3
};

/* Program clears the requested bits and returns only after they are durable.
 * The reader view must reflect completed programming before the next call.
 * Interrupted programming may clear any subset of the requested bits. */
typedef int (*fdec_decopt_program)(void *context, size_t offset,
                                    const uint8_t *mask, size_t length);

struct fdec_decopt_cursor {
    size_t offset, tag, bit, used, count;
    int64_t previous;
    double scale;
    int16_t exponent;
    uint8_t active, width, slot, dirty, header_size, compact;
};

struct fdec_decopt_writer {
    size_t capacity;
    fdec_decopt_program program;
    void *context;
    struct fdec_decopt_cursor cursor;
    uint8_t widths[8], width_count, width_index, failed, decimal_streak;
};

/* The image may be erased or contain a previously written prefix. */
#ifdef FDEC_EXTERNAL_FLASH
int fdec_decopt_open_device(struct fdec_decopt_writer *writer, const struct nor_flash_dev *dev,
                            size_t base, size_t capacity, fdec_decopt_program program, void *context);
int fdec_decopt_recover_device(const struct nor_flash_dev *dev, size_t base, size_t size,
                               double *output, size_t output_capacity, size_t *count);
#else
int fdec_decopt_open(struct fdec_decopt_writer *writer, const uint8_t *image,
                      size_t capacity, fdec_decopt_program program, void *context);
int fdec_decopt_recover(const uint8_t *image, size_t size, double *output,
                         size_t output_capacity, size_t *count, int simd);
#endif

/* A successful return makes this value recoverable. After an I/O error,
 * reopen and recover the committed count before deciding whether to retry. */
int fdec_decopt_append(struct fdec_decopt_writer *writer, double value);

int fdec_decopt_has_avx2(void);

#endif
