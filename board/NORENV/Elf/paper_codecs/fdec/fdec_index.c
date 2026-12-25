#include "fdec_index.h"

#ifdef FDEC_ENABLE_INDEX

#ifdef FDEC_EXTERNAL_FLASH
#include "fdec_index_device.h"
#endif

#define BLOCK FDEC_INDEX_BLOCK_BYTES
#define BITMAP_BYTES FDEC_INDEX_BITMAP_BYTES

/* Long exponent change, maximum alignment padding, length byte, and an
 * integer with a width update and full 64-bit payload. */
#define MAX_APPEND_BITS (11 + 7 + 8 + 2 + 6 + 64)

static void reset_writer(struct fdec_index_writer *writer)
{
    struct bits_buffer *buf = writer->buf;
    buf->flash_cursor = 8 * fdec_index_block_offset(writer->active);
    buf->buf_pos = 0;
    memset(buf->buf, 0xff, sizeof(buf->buf));
    fdec_init(&writer->encoder);
    writer->inherited = false;
    writer->nonempty = false;
}

/* A second sample can start a new run: up to two bytes of exponent
 * and padding, one run byte, then the first byte of the integer code. */
#define PREFIX_BYTES (FDEC_HEADER_BYTES + 4)

static bool has_first_sample(const uint8_t *head)
{
    if (head[0] == FDEC_SEALED)
        return true;

    /* In an open block, recover_values releases the first sample only if
     * decode_symbol accepts its successor. Only a first run of length one
     * changes the exponent here. Both integer starts are byte-aligned. */
    size_t pos = FDEC_HEADER_BYTES;
    if (head[pos - 1] == 1)
        pos += (head[pos] & 1) ? 3 : 2;
    /* A full block always has room for this symbol. Only the erased 11111
     * prefix fails integer_decompress; the successor itself stays tentative. */
    return (head[pos] & 31u) != 31u;
}

int fdec_index_open(struct fdec_index_writer *writer, struct bits_buffer *buf, size_t size)
{
    size_t n = fdec_index_block_count(size);
    if (!writer || !buf || !n)
        return FDEC_RECOVER_FORMAT;
#ifdef FDEC_EXTERNAL_FLASH
    if (size > buf->flash_dev.size)
        return FDEC_RECOVER_FORMAT;
    uint8_t scratch[FDEC_INDEX_BITMAP_READ_BYTES];
    size_t active = fdec_index_first_open_device(&buf->flash_dev, n, scratch);
#else
    if (size > sizeof(buf->flash_dev.data))
        return FDEC_RECOVER_FORMAT;
    size_t active = fdec_index_first_open(buf->flash_dev.data, n);
#endif
    if (active == n)
        return FDEC_RECOVER_FORMAT;
#ifdef FDEC_EXTERNAL_FLASH
    #if PREFIX_BYTES > FDEC_INDEX_BITMAP_READ_BYTES
        #error Index scratch cannot hold the stream prefix
    #endif
    nor_flash_read(&buf->flash_dev, scratch, fdec_index_block_offset(active), PREFIX_BYTES);
    const uint8_t *head = scratch;
#else
    const uint8_t *head = buf->flash_dev.data + fdec_index_block_offset(active);
#endif
    if (head[0] != FDEC_OPEN && head[0] != FDEC_SEALED)
        return FDEC_RECOVER_FORMAT;
    writer->buf = buf;
    writer->blocks = n;
    writer->active = active;
    reset_writer(writer);
    /* Ordered programming cannot leave this whole prefix erased and
     * program a later sample: every integer code has a zero in its prefix. */
    for (size_t i = 0; i < PREFIX_BYTES; i++) {
        if (head[i] != 0xff) {
            writer->inherited = true;
            writer->nonempty = has_first_sample(head);
            break;
        }
    }
    return FDEC_RECOVER_OK;
}

static void close_block(struct fdec_index_writer *writer, bool nonempty)
{
    size_t active = writer->active;
    uint8_t mask = (uint8_t) ~(1u << (active % 8));
    if (nonempty)
        nor_flash_write(&writer->buf->flash_dev, &mask, BITMAP_BYTES + active / 8, 1);
    nor_flash_write(&writer->buf->flash_dev, &mask, active / 8, 1);
    writer->active++;
    reset_writer(writer);
}

int fdec_index_append(struct fdec_index_writer *writer, double value)
{
    size_t end = 8 * fdec_index_block_offset(writer->active + 1);
    if (writer->inherited || end - buffer_flash_cursor(writer->buf) < MAX_APPEND_BITS) {
        if (writer->active + 1 == writer->blocks)
            return FDEC_RECOVER_FULL;
        if (writer->inherited) {
            // Do not seal an inherited block: that would trust its tentative final sample.
            close_block(writer, writer->nonempty);
        } else {
            fdec_finish(&writer->encoder, writer->buf);
            close_block(writer, true);
        }
    }
    fdec_append(&writer->encoder, writer->buf, value);
    return FDEC_RECOVER_OK;
}

void fdec_index_finish(struct fdec_index_writer *writer)
{
    if (!writer->inherited && !writer->encoder.first) {
        fdec_finish(&writer->encoder, writer->buf);
        writer->inherited = true;
        writer->nonempty = true;
    }
}

#ifdef FDEC_EXTERNAL_FLASH
int fdec_index_tail_device(const struct nor_flash_dev *dev, size_t *block,
                           double *output, size_t capacity, size_t *count)
{
    size_t n = dev ? fdec_index_block_count(dev->size) : 0;
    if (!n || !block || !count)
        return FDEC_RECOVER_FORMAT;
    uint8_t scratch[FDEC_INDEX_BITMAP_READ_BYTES];
    size_t active = fdec_index_first_open_device(dev, n, scratch);
    if (active == n)
        return FDEC_RECOVER_FORMAT;
    int status = fdec_recover_device(dev, fdec_index_block_offset(active), BLOCK,
                                     output, capacity, count);
    if (!status && !*count && active) {
        size_t previous = fdec_index_previous_nonempty_device(dev, active, scratch);
        if (previous != SIZE_MAX) {
            active = previous;
            status = fdec_recover_device(dev, fdec_index_block_offset(active), BLOCK,
                                         output, capacity, count);
        } else {
            active = 0;
        }
    }
    if (!status)
        *block = active;
    return status;
}
#else
int fdec_index_tail(const uint8_t *image, size_t size, size_t *block,
                    double *output, size_t capacity, size_t *count)
{
    size_t n = fdec_index_block_count(size);
    if (!image || !n || !block || !count)
        return FDEC_RECOVER_FORMAT;
    size_t active = fdec_index_first_open(image, n);
    if (active == n)
        return FDEC_RECOVER_FORMAT;
    int status = fdec_recover(image + fdec_index_block_offset(active), BLOCK, output, capacity, count);
    if (!status && !*count && active) {
        size_t previous = fdec_index_previous_nonempty(image + BITMAP_BYTES, active);
        if (previous != SIZE_MAX) {
            active = previous;
            status = fdec_recover(image + fdec_index_block_offset(active), BLOCK, output, capacity, count);
        } else {
            active = 0;
        }
    }
    if (!status)
        *block = active;
    return status;
}
#endif

#endif
