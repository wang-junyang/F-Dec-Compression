#ifndef FDEC_INDEX_H
#define FDEC_INDEX_H

#include "fdec.h"
#include "fdec_index_bitmap.h"

#ifdef FDEC_ENABLE_INDEX

struct fdec_index_writer {
    struct fdec_encoder encoder;
    struct bits_buffer *buf;
    size_t blocks, active;
    bool inherited;
    bool nonempty;  // An inherited block has at least one recoverable sample.
};

/* The first block is the index. Data begins in the next block. The image
 * starts erased; use open again after interruption. A used block inherited
 * after reopen is never extended, even if its current prefix is recoverable. */
int fdec_index_open(struct fdec_index_writer *writer, struct bits_buffer *buf, size_t size);
int fdec_index_append(struct fdec_index_writer *writer, double value);
void fdec_index_finish(struct fdec_index_writer *writer);

/* Find and decode only the last block with recoverable samples. The block
 * number is zero-based and count is local to that block, not to the stream. */
#ifdef FDEC_EXTERNAL_FLASH
int fdec_index_tail_device(const struct nor_flash_dev *dev, size_t *block,
                           double *output, size_t capacity, size_t *count);
#else
int fdec_index_tail(const uint8_t *image, size_t size, size_t *block,
                    double *output, size_t capacity, size_t *count);
#endif

#endif  // FDEC_ENABLE_INDEX

#endif
