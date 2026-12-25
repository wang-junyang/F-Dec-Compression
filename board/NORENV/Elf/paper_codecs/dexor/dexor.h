/* Ported from DeXOR by Chuanyi Lv et al. See dexor.c for the MIT notice. */
#ifndef DEXOR_H
#define DEXOR_H

#include "utils.h"

struct dexor_options {
    int rho;
    int skip_available;
    /* Optional power-of-two window. Pass a zeroed 2^buffer_bits array
       before each encode or decode. Use 0 bits for a single reference. */
    double *window;
    unsigned buffer_bits;
    bool checked;
};

struct dexor_state {
    double previous_value;
    double previous_alpha;
    int64_t previous_prefix;
    int previous_q;
    int previous_delta;
    int previous_exp;
    int exp_width;
    int contract_step;
    int exception_times;
    size_t window_pos;
    bool skip;
};

/* Keep the options and any reference window for the lifetime of the stream. */
void dexor_init(struct dexor_state *state);
void dexor_append(struct dexor_state *state, struct bits_buffer *buf, double value,
                  const struct dexor_options *options);
void dexor_finish(struct dexor_state *state, struct bits_buffer *buf);

void dexor_compress_with_options(struct bits_buffer *buf, const double *data,
                                 size_t length, const struct dexor_options *options);
void dexor_decompress_with_options(struct bits_buffer *buf, double *data,
                                   size_t length, const struct dexor_options *options);
void dexor_compress(struct bits_buffer *buf, double *data, size_t length);
void dexor_decompress(struct bits_buffer *buf, double *data, size_t length);

#endif
