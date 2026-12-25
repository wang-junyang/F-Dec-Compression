/* Adapted from the Elf Java implementation by Spatio-Temporal Lab.
 * Included by permission for noncommercial use only, not under Apache-2.0.
 * See LICENSES/Elf-SElfStar.txt for attribution, sources and scope.
 */
#ifndef ELF_H
#define ELF_H

#include <stddef.h>

#include "utils.h"

struct elf_encoder
{
    uint64_t prev_value;
    uint8_t  prev_leading_zeros;
    uint8_t  prev_trailing_zeros;
    bool     is_first_value;
    uint8_t  last_beta_star;
};

/* Keep one encoder per stream. Finish once after the last append. */
void elf_init(struct elf_encoder *comp);
void elf_append(struct elf_encoder *comp, struct bits_buffer *buf, double value);
void elf_finish(struct elf_encoder *comp, struct bits_buffer *buf);

// Compress `length` floating-point numbers from `data` into `buf` using Elf compression.
void elf_compress(struct bits_buffer *buf, double *data, size_t length);

// Decompress `length` floating-point numbers from `buf` into `data` using Elf decompression.
void elf_decompress(struct bits_buffer *buf, double *data, size_t length);

#endif  // ELF_H
