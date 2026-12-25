#include "fdec_decopt_index.h"

#ifdef FDEC_ENABLE_INDEX

#include "fdec_index_bitmap.h"
#ifdef FDEC_EXTERNAL_FLASH
#include "fdec_index_device.h"
#endif

#define BLOCK FDEC_INDEX_BLOCK_BYTES
#define BITMAP_BYTES FDEC_INDEX_BITMAP_BYTES

static int program_block(void *context, size_t pos, const uint8_t *mask, size_t length)
{
    struct fdec_decopt_index_writer *writer = context;
    return writer->program(writer->context, fdec_index_block_offset(writer->active) + pos, mask, length);
}

static int open_block(struct fdec_decopt_index_writer *writer)
{
#ifdef FDEC_EXTERNAL_FLASH
    return fdec_decopt_open_device(&writer->block, writer->dev,
                                   fdec_index_block_offset(writer->active), BLOCK, program_block, writer);
#else
    return fdec_decopt_open(&writer->block, writer->image + fdec_index_block_offset(writer->active),
                          BLOCK, program_block, writer);
#endif
}

#ifdef FDEC_EXTERNAL_FLASH
int fdec_decopt_index_open_device(struct fdec_decopt_index_writer *writer,
                                    const struct nor_flash_dev *dev,
                                    fdec_decopt_program program, void *context)
{
    size_t n = dev ? fdec_index_block_count(dev->size) : 0;
    if (!writer || !n || !program)
        return FDEC_DECOPT_FORMAT;
    uint8_t bitmap[FDEC_INDEX_BITMAP_READ_BYTES];
    size_t active = fdec_index_first_open_device(dev, n, bitmap);
    if (active == n)
        return FDEC_DECOPT_FORMAT;
    *writer = (struct fdec_decopt_index_writer) {.dev = dev, .blocks = n,
        .active = active, .program = program, .context = context};
    return open_block(writer);
}
#else
int fdec_decopt_index_open(struct fdec_decopt_index_writer *writer,
                            const uint8_t *image, size_t size,
                            fdec_decopt_program program, void *context)
{
    size_t n = fdec_index_block_count(size);
    if (!writer || !image || !n || !program)
        return FDEC_DECOPT_FORMAT;
    size_t active = fdec_index_first_open(image, n);
    if (active == n)
        return FDEC_DECOPT_FORMAT;
    *writer = (struct fdec_decopt_index_writer) {.image = image, .blocks = n,
        .active = active, .program = program, .context = context};
    return open_block(writer);
}
#endif

int fdec_decopt_index_append(struct fdec_decopt_index_writer *writer, double value)
{
    if (writer->failed)
        return FDEC_DECOPT_IO;
    int status = fdec_decopt_append(&writer->block, value);
    if (status != FDEC_DECOPT_FULL || writer->active + 1 == writer->blocks)
        return status;

    /* The old block holds only committed values. The next block cannot be
     * touched until its predecessor's completion bit is durable. */
    size_t index = writer->active;
    uint8_t mask = (uint8_t) ~(1u << (index % 8));
    if ((writer->block.cursor.count &&
         writer->program(writer->context, BITMAP_BYTES + index / 8, &mask, 1)) ||
        writer->program(writer->context, index / 8, &mask, 1)) {
        writer->failed = 1;
        return FDEC_DECOPT_IO;
    }
    writer->active++;
    status = open_block(writer);
    return status ? status : fdec_decopt_append(&writer->block, value);
}

#ifdef FDEC_EXTERNAL_FLASH
int fdec_decopt_index_tail_device(const struct nor_flash_dev *dev, size_t *block,
                                   double *output, size_t capacity, size_t *count)
{
    size_t n = dev ? fdec_index_block_count(dev->size) : 0;
    if (!block || !count || !n)
        return FDEC_DECOPT_FORMAT;
    uint8_t bitmap[FDEC_INDEX_BITMAP_READ_BYTES];
    size_t active = fdec_index_first_open_device(dev, n, bitmap);
    if (active == n)
        return FDEC_DECOPT_FORMAT;
    int status = fdec_decopt_recover_device(dev, fdec_index_block_offset(active), BLOCK,
                                           output, capacity, count);
    if (!status && !*count && active) {
        size_t previous = fdec_index_previous_nonempty_device(dev, active, bitmap);
        if (previous != SIZE_MAX) {
            active = previous;
            status = fdec_decopt_recover_device(dev, fdec_index_block_offset(active), BLOCK,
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
int fdec_decopt_index_tail(const uint8_t *image, size_t size, size_t *block,
                            double *output, size_t capacity, size_t *count, int simd)
{
    size_t n = fdec_index_block_count(size);
    if (!image || !block || !count || !n)
        return FDEC_DECOPT_FORMAT;
    size_t active = fdec_index_first_open(image, n);
    if (active == n)
        return FDEC_DECOPT_FORMAT;
    int status = fdec_decopt_recover(image + fdec_index_block_offset(active), BLOCK, output, capacity, count, simd);
    if (!status && !*count && active) {
        size_t previous = fdec_index_previous_nonempty(image + BITMAP_BYTES, active);
        if (previous != SIZE_MAX) {
            active = previous;
            status = fdec_decopt_recover(image + fdec_index_block_offset(active), BLOCK, output, capacity, count, simd);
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
