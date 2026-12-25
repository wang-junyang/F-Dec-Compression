#ifndef FDEC_DECOPT_INDEX_H
#define FDEC_DECOPT_INDEX_H

#include "fdec_decopt.h"

#define FDEC_DECOPT_INDEX_BLOCK_BYTES 512

#ifdef FDEC_ENABLE_INDEX

struct fdec_decopt_index_writer {
    struct fdec_decopt_writer block;
#ifdef FDEC_EXTERNAL_FLASH
    const struct nor_flash_dev *dev;
#else
    const uint8_t *image;
#endif
    size_t blocks, active;
    fdec_decopt_program program;
    void *context;
    int failed;
};

/* The first 512 bytes store the completion and nonempty bitmaps. Data blocks follow it. The mapped
 * image and absolute-offset programming callback have the same durability
 * contract as fdec_decopt_open. No persistent operation may be in flight. */
#ifdef FDEC_EXTERNAL_FLASH
int fdec_decopt_index_open_device(struct fdec_decopt_index_writer *writer,
                                    const struct nor_flash_dev *dev,
                                    fdec_decopt_program program, void *context);
int fdec_decopt_index_tail_device(const struct nor_flash_dev *dev, size_t *block,
                                    double *output, size_t capacity, size_t *count);
#else
int fdec_decopt_index_open(struct fdec_decopt_index_writer *writer,
                            const uint8_t *image, size_t size,
                            fdec_decopt_program program, void *context);

/* Recover the last nonempty block, not the full series. An empty image returns
 * block 0 and count 0. The last block number is zero-based within the data. */
int fdec_decopt_index_tail(const uint8_t *image, size_t size, size_t *block,
                            double *output, size_t capacity, size_t *count, int simd);
#endif
int fdec_decopt_index_append(struct fdec_decopt_index_writer *writer, double value);

#endif  // FDEC_ENABLE_INDEX

#endif
