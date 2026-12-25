#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "utils.h"
#include "fdec/fdec_decopt.h"

static struct bits_buffer buf;

static uint64_t now(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) exit(2);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

#ifdef DO_LAYOUT
static int program(void *image, size_t offset, const uint8_t *mask, size_t length)
{
    for (size_t i = 0; i < length; i++) ((uint8_t *)image)[offset+i] &= mask[i];
    return 0;
}
#else
#include CODEC_HEADER
#endif

int main(int argc, char **argv)
{
    if (argc != 4) return 1;
    size_t n = strtoul(argv[2], NULL, 10);
    size_t capacity = n * 32 + 64;
    if (!n || n > (sizeof(buf.flash_dev.data)-64)/32) return 1;
    double *input = malloc(n * 8), *decoded = malloc(n * 8);
    FILE *file = fopen(argv[1], "rb");
    if (!file || !input || !decoded || fread(input, 8, n, file) != n) return 2;
    fclose(file);
    uint8_t *image = buf.flash_dev.data;
    for (int rep = -2; rep < 10; rep++) {
        memset(image, 255, capacity);
        buf.flash_cursor = buf.buf_pos = 0;
        memset(buf.buf, 255, sizeof(buf.buf));
        uint64_t start = now();
#ifdef DO_LAYOUT
        struct fdec_decopt_writer writer;
        if (fdec_decopt_open(&writer, image, capacity, program, image)) return 3;
        for (size_t i = 0; i < n; i++)
            if (fdec_decopt_append(&writer, input[i])) return 4;
        size_t bytes = writer.cursor.used;
#else
        ENCODE(&buf, input, n);
        size_t bytes = (buf.flash_cursor + 7) / 8;
#endif
        uint64_t enc = now() - start;
        if (bytes > capacity) return 5;
        memset(decoded, 0xff, 8*n);
        start = now();
#ifdef DO_LAYOUT
        size_t count;
        int status = fdec_decopt_recover(image, bytes, decoded, n, &count, DO_LAYOUT);
        uint64_t dec = now() - start;
        if (status || count != n || (DO_LAYOUT && !fdec_decopt_has_avx2())) return 6;
#else
        buffer_seek(&buf, 0, false);
        DECODE(&buf, decoded, n);
        uint64_t dec = now() - start;
#endif
        size_t zeros = 0;
        for (size_t i = 0; i < n; i++) {
            if (decoded[i] != input[i]) {
                fprintf(stderr, "%s[%zu]: %a != %a\n", argv[1], i, decoded[i], input[i]);
                return 7;
            }
            zeros += memcmp(decoded+i, input+i, 8) != 0;
        }
        if (rep >= 0) printf("%d,%zu,%" PRIu64 ",%" PRIu64 ",%zu\n", rep, bytes, enc, dec, zeros);
        if (!rep) {
            file = fopen(argv[3], "wb");
            if (!file || fwrite(image, 1, bytes, file) != bytes || fclose(file)) return 8;
        }
    }
    free(input);
    free(decoded);
}
