#ifndef FDEC_INDEX_BITMAP_H
#define FDEC_INDEX_BITMAP_H

#include <stddef.h>
#include <stdint.h>

#define FDEC_INDEX_BLOCK_BYTES 512
#define FDEC_INDEX_BITMAP_BYTES (FDEC_INDEX_BLOCK_BYTES / 2)

static inline size_t fdec_index_block_count(size_t size)
{
    const size_t block = FDEC_INDEX_BLOCK_BYTES;
    if (size % block || size < 2 * block || size / block - 1 > 8 * FDEC_INDEX_BITMAP_BYTES)
        return 0;
    return size / block - 1;
}

static inline size_t fdec_index_block_offset(size_t block)
{
    return (block + 1) * FDEC_INDEX_BLOCK_BYTES;
}

/* A valid bitmap has a prefix of zeros followed by ones. This search relies
 * on ordered writes; it does not validate the medium for corruption. */
static inline size_t fdec_index_first_open(const uint8_t *bitmap, size_t n)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (bitmap[mid / 8] & (1u << (mid % 8)))
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

/* Sealed blocks without recoverable values can be skipped using only metadata. */
static inline size_t fdec_index_previous_nonempty(const uint8_t *bitmap, size_t active)
{
    while (active) {
        size_t byte = (active - 1) / 8;
        unsigned take = (unsigned) ((active - 1) % 8 + 1);
        unsigned found = (unsigned) ~bitmap[byte] & ((1u << take) - 1);
        for (unsigned bit = take; found && bit; bit--)
            if (found & (1u << (bit - 1)))
                return 8 * byte + bit - 1;
        active = 8 * byte;
    }
    return SIZE_MAX;
}

#endif
