#ifndef JAVA_BITSTREAM_H
#define JAVA_BITSTREAM_H

#include "utils.h"

/* The Java codecs write most-significant bits first, including within bytes.
 * Use the same NOR staging and commit operations as the other codecs. */
static inline uint64_t java_bits_be64(uint64_t word)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    return __builtin_bswap64(word);
#elif defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return word;
#else
    uint8_t bytes[8];
    uint64_t result = 0;
    memcpy(bytes, &word, sizeof(word));
    for (int i = 0; i < 8; ++i)
        result = (result << 8) | bytes[i];
    return result;
#endif
}

static inline void java_bits_append(struct bits_buffer *buf, uint64_t value, int bits)
{
    DEBUG_ASSERT(bits >= 0 && bits <= 64);
    if (bits == 0) return;
    if (buf->buf_pos + bits > BITS_BUFFER_SIZE_BITS)
        buffer_commit(buf);

    unsigned byte = buf->buf_pos / 8;
    unsigned skip = buf->buf_pos % 8;
    unsigned end = skip + bits;
    uint64_t high = value << (64 - bits);
    uint64_t word = high >> skip;
    if (skip) word |= UINT64_MAX << (64 - skip);
    if (end < 64) word |= UINT64_MAX >> end;
    word = java_bits_be64(word);

    uint8_t bytes[8];
    memcpy(bytes, &word, sizeof(word));
    unsigned count = (end + 7) / 8;
    for (unsigned i = 0; i < count && i < 8; i++)
        buf->buf[byte + i] &= bytes[i];
    if (count == 9)
        buf->buf[byte + 8] &= (uint8_t) (high << (8 - skip)) | (UINT8_MAX >> (end - 64));
    buf->buf_pos += bits;
}

static inline uint64_t java_bits_read(struct bits_buffer *buf, int bits)
{
    DEBUG_ASSERT(bits >= 0 && bits <= 64);
    if (bits == 0) return 0;

    unsigned byte = buf->buf_pos / 8;
    unsigned skip = buf->buf_pos % 8;
    unsigned count = (skip + bits + 7) / 8;
    unsigned available = BITS_BUFFER_SIZE_BYTES - byte;
    unsigned copied = count < available ? count : available;
    uint8_t bytes[9] = {0};
    memcpy(bytes, buf->buf + byte, copied);
    buf->buf_pos += bits;
    if (copied < count) {
        nor_flash_read(&buf->flash_dev, buf->buf, buf->flash_cursor / 8, sizeof(buf->buf));
        buf->flash_cursor += BITS_BUFFER_SIZE_BITS;
        buf->buf_pos -= BITS_BUFFER_SIZE_BITS;
        memcpy(bytes + copied, buf->buf, count - copied);
    }

    uint64_t word;
    memcpy(&word, bytes, sizeof(word));
    word = java_bits_be64(word) << skip;
    if (count == 9) word |= bytes[8] >> (8 - skip);
    return word >> (64 - bits);
}

static inline void java_bits_finish(struct bits_buffer *buf)
{
    java_bits_append(buf, 0, (8 - buf->buf_pos % 8) % 8);
    buffer_commit(buf);
}

#endif
