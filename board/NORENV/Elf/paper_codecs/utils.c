#include "utils.h"

void buffer_init(struct bits_buffer *buf)
{
    nor_flash_init(&buf->flash_dev);
    buf->flash_cursor = 0;
    buf->buf_pos      = 0;
    memset(buf->buf, 0xff, sizeof(buf->buf));
}
