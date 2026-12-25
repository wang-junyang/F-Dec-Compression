#ifndef FDEC_INDEX_DEVICE_H
#define FDEC_INDEX_DEVICE_H

#include "fdec_index_bitmap.h"
#include "../utils.h"

/* The whole bitmap need not be in RAM. Most small regions fit in one read. */
#define FDEC_INDEX_BITMAP_READ_BYTES 16

static inline size_t fdec_index_first_open_device(const struct nor_flash_dev *dev, size_t n,
                                                  uint8_t *scratch)
{
    size_t bytes = (n + 7) / 8;
    if (bytes <= FDEC_INDEX_BITMAP_READ_BYTES) {
        nor_flash_read(dev, scratch, 0, bytes);
        return fdec_index_first_open(scratch, n);
    }
    size_t lo = 0, hi = n, first = SIZE_MAX;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        size_t byte = mid / 8;
        size_t chunk = byte / FDEC_INDEX_BITMAP_READ_BYTES * FDEC_INDEX_BITMAP_READ_BYTES;
        if (chunk != first) {
            size_t length = bytes - chunk;
            if (length > FDEC_INDEX_BITMAP_READ_BYTES)
                length = FDEC_INDEX_BITMAP_READ_BYTES;
            nor_flash_read(dev, scratch, chunk, length);
            first = chunk;
        }
        if (scratch[byte - chunk] & (1u << (mid % 8)))
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

static inline size_t fdec_index_previous_nonempty_device(const struct nor_flash_dev *dev,
                                                        size_t active, uint8_t *scratch)
{
    while (active) {
        size_t last = (active - 1) / 8;
        size_t first = last / FDEC_INDEX_BITMAP_READ_BYTES * FDEC_INDEX_BITMAP_READ_BYTES;
        nor_flash_read(dev, scratch, FDEC_INDEX_BITMAP_BYTES + first, last - first + 1);
        size_t previous = fdec_index_previous_nonempty(scratch, active - 8 * first);
        if (previous != SIZE_MAX)
            return 8 * first + previous;
        active = 8 * first;
    }
    return SIZE_MAX;
}

#endif
