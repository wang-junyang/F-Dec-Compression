/* Adapted from the SElf* Java implementation by Spatio-Temporal Lab.
 * Included by permission for noncommercial use only, not under Apache-2.0.
 * See LICENSES/Elf-SElfStar.txt for attribution, sources and scope.
 */
#ifndef SELFSTAR_H
#define SELFSTAR_H

#include <stddef.h>

#include "utils.h"

struct selfstar_code {
    uint32_t code;
    int      length;
};

struct selfstar_encoder
{
    uint64_t prev_value;
    uint8_t  prev_leading_zeros;
    uint8_t  prev_trailing_zeros;
    uint8_t  last_beta_star;
    bool     is_first_value;

    int      lead_distribution[64];
    int      trail_distribution[64];
    int     *lead_positions;
    int      lead_positions_len;
    int     *trail_positions;
    int      trail_positions_len;
    bool     update_positions;
    bool     write_positions;
    int      leading_bits_per_value;
    int      trailing_bits_per_value;

    bool        is_first_block;
    struct selfstar_code huffman_code[17];
    int         frequency[17];

    uint64_t curr_compressed_block_start_pos_bits;
    uint64_t curr_num_values_in_block;
    double   prev_compression_ratio;

    uint8_t leading_repr[64];
    uint8_t leading_round[64];
    uint8_t trailing_repr[64];
    uint8_t trailing_round[64];
};

/* Keep one encoder per stream. Finish once after the last append. */
void selfstar_init(struct selfstar_encoder *comp);
void selfstar_append(struct selfstar_encoder *comp, struct bits_buffer *buf, double value);
void selfstar_finish(struct selfstar_encoder *comp, struct bits_buffer *buf);

// Compress `length` floating-point numbers from `data` into `buf` using SElf* compression.
void selfstar_compress(struct bits_buffer *buf, double *data, size_t length);

// Decompress `length` floating-point numbers from `buf` into `data` using SElf* decompression.
void selfstar_decompress(struct bits_buffer *buf, double *data, size_t length);

#endif  // SELFSTAR_H
