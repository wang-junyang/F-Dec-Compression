/* Chimp by Panagiotis Liakos (Apache-2.0).
 * Adapted to C with F-Dec streaming I/O; see THIRD_PARTY.md. */
#ifndef CHIMP_H
#define CHIMP_H

#include <stddef.h>

#include "utils.h"

struct chimp_encoder
{
    uint64_t prev_value;
    uint8_t  prev_leading_zeros;
    bool first;
};

/* Keep one encoder per stream. Finish once after the last append. */
void chimp_init(struct chimp_encoder *comp);
void chimp_append(struct chimp_encoder *comp, struct bits_buffer *buf, double value);
void chimp_finish(struct chimp_encoder *comp, struct bits_buffer *buf);

// Compress `length` floating-point numbers from `data` into `buf` using Chimp compression.
void chimp_compress(struct bits_buffer *buf, double *data, size_t length);

// Decompress `length` floating-point numbers from `buf` into `data` using Chimp decompression.
void chimp_decompress(struct bits_buffer *buf, double *data, size_t length);

#endif  // CHIMP_H
