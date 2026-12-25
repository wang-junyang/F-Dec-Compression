/* Compare device outputs with the uncompressed NOR stream on a little-endian PC. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fdec/fdec.h"
#include "fdec/fdec_decopt.h"

static struct bits_buffer buf;
static double input[4096], output[4096];

static void check(const char *path, int status, size_t count, size_t n)
{
    if (status || count != n) {
        fprintf(stderr, "%s: status %d, decoded %zu of %zu\n", path, status, count, n);
        exit(1);
    }
    for (size_t i = 0; i < n; i++) {
        if (input[i] != output[i]) {
            fprintf(stderr, "%s: sample %zu: expected %a, got %a\n", path, i, input[i], output[i]);
            exit(1);
        }
    }
    memset(output, 0xff, sizeof(output));
}

int main(int argc, char **argv)
{
    if (argc != 4) return 1;
    size_t n = atoi(argv[1]), size = atoi(argv[2]), do_size = atoi(argv[3]), count = 0;
    uint8_t *image = buf.flash_dev.data;
    if (!n || n > 4096 || !size || size > 32768 || !do_size || do_size > 32768) return 1;
    if (fread(input, sizeof(double), n, stdin) != n || fread(image, 1, size, stdin) != size
        || image[0] != 0xfe) return 1;
    int status = fdec_recover(image, size, output, n, &count);
    check("F-Dec recovery", status, count, n);
    buffer_seek(&buf, 0, false);
    fdec_decompress(&buf, output, n);
    check("F-Dec", 0, n, n);
    if (fread(image, 1, do_size, stdin) != do_size || getchar() != EOF) return 1;
    int avx2 = fdec_decopt_has_avx2();
    for (int simd = 0; simd <= !!avx2; simd++) {
        count = 0;
        status = fdec_decopt_recover(image, do_size, output, n, &count, simd);
        check(simd ? "DO AVX2" : "DO scalar", status, count, n);
    }
    printf("%zu values: F-Dec, DO scalar%s passed\n", n, avx2 ? ", DO AVX2" : " (AVX2 unavailable)");
    return 0;
}
