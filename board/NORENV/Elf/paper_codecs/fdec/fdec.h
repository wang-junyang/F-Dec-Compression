#ifndef FDEC_H
#define FDEC_H

#include <stddef.h>

#include "utils.h"
#include "fdec_conversion_state.h"

#define FDEC_OPEN 0xff
#define FDEC_SEALED 0xfe
#define FDEC_HEADER_BYTES 10  // Seal marker, raw binary64, and first run length

struct fdec_encoder
{
    int16_t prev_gamma;     // Previous gamma value
    uint8_t gamma_run_len;  // Run length of the current gamma value

    union {
        /* field(s) for compression */
        // Length of deviation from previous gamma
        uint8_t gamma_deviate_len;

        /* field(s) for decompression */
        struct {
            uint8_t reserved_0 : 7;
            // Whether current gamma run length exceeds 255
            uint8_t gamma_rl_exceeds : 1;
        } d;
    } u1;

    union {
        /* field(s) for compression */
        // Slot for writing gamma run length
        int32_t gamma_rl_slot;
        /* field(s) for decompression */
        struct {
            int32_t reserved_1;
        } d;
    } u2;

    int64_t prev_integer;   // Previous integer value
    int64_t prev_delta;     // Previous delta value
    double  factor;         // Prediction factor

    uint8_t integer_width;  // Current integer width in bits

    union {
        /* field(s) for compression */
        // Run length of the integer width
        uint8_t integer_width_run_len;
        /* field(s) for decompression */
        struct {
            int8_t reserved_2;
        } d;
    } u3;

    struct fdec_conversion conversion;

    // Whether and how long the current value has high precision
    bool   high_precision;
    int8_t not_high_precision_run_len;
    bool first;
    size_t stream_start;  // Bit offset of the seal byte.
};

/* Start each stream on a byte boundary in erased storage. Finish once after the last append. */
void fdec_init(struct fdec_encoder *comp);
void fdec_append(struct fdec_encoder *comp, struct bits_buffer *buf, double value);
void fdec_finish(struct fdec_encoder *comp, struct bits_buffer *buf);

// Compress `length` floating-point numbers from `data` into `buf` using F-Dec compression.
void fdec_compress(struct bits_buffer *buf, double *data, size_t length);

// Decompress `length` floating-point numbers from `buf` into `data` using F-Dec decompression.
void fdec_decompress(struct bits_buffer *buf, double *data, size_t length);

enum fdec_recover_status {
    FDEC_RECOVER_OK = 0,
    FDEC_RECOVER_FULL = -1,
    FDEC_RECOVER_FORMAT = -2
};

/* Recover an erased or programmed stream without a stored sample count.
 * The image is a byte-bounded region of this stream only (unused bytes erased).
 * An unsealed stream discards its last tentative value. NULL output counts only. */
int fdec_recover(const uint8_t *image, size_t size, double *output,
                 size_t output_capacity, size_t *count);

#if defined(FDEC_EXTERNAL_FLASH) && defined(FDEC_ENABLE_INDEX)
/* Recover one byte-bounded stream directly from its medium. */
int fdec_recover_device(const struct nor_flash_dev *dev, size_t offset, size_t size,
                        double *output, size_t capacity, size_t *count);
#endif

#endif  // FDEC_H
