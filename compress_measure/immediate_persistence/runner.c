#define _POSIX_C_SOURCE 200809L
#include "fdec/fdec_decopt.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FAULT_VALUES 352
#define FAULT_CAPACITY (FAULT_VALUES * 32)

struct media {
    uint8_t *image;
    size_t capacity, calls, bytes, cut;
    uint8_t omit, last_mask;
};

static int program(void *opaque, size_t offset, const uint8_t *mask, size_t length)
{
    struct media *media = opaque;
    if (offset > media->capacity || length > media->capacity - offset)
        abort();
    bool interrupted = ++media->calls == media->cut;
    media->bytes += length;
    media->last_mask = mask[0];
    uint8_t omit = interrupted ? media->omit : 0;
    for (size_t i = 0; i < length; i++)
        media->image[offset + i] &= mask[i] | omit;
    return interrupted ? -1 : 0;
}

static int reopen(struct fdec_decopt_writer *writer, struct media *media)
{
    return fdec_decopt_open(writer, media->image, media->capacity, program, media);
}

static void put_double_bits(double *value, uint64_t bits)
{
    memcpy(value, &bits, 8);
}

static int check_recovery(struct media *media, const double *expected, size_t n)
{
    double output[FAULT_VALUES];
    size_t count = SIZE_MAX;
    if (fdec_decopt_recover(media->image, media->capacity, NULL, 0, &count, 0)
        || count != n)
        return -1;
    for (int simd = 0; simd <= fdec_decopt_has_avx2(); simd++) {
        if (fdec_decopt_recover(media->image, media->capacity, output, FAULT_VALUES, &count, simd)
            || count != n || memcmp(output, expected, n * 8))
            return -1;
    }
    return 0;
}

static int test_faults(void)
{
    uint8_t stable[FAULT_CAPACITY], interrupted[FAULT_CAPACITY], scratch[FAULT_CAPACITY];
    double input[FAULT_VALUES];
    for (unsigned i = 0; i < FAULT_VALUES; i++) {
        if (i < 145)
            input[i] = (double) (10001 + i) / 100.0;
        else if (i < 208)
            input[i] = -((double) (i * i + 101)) / 1000.0;
        else if (i < 248)
            put_double_bits(input + i, UINT64_C(0x3ff123456789abcd) + i);
        else if (i < 300)
            input[i] = (double) (i % 4) / 10.0;
        else
            input[i] = (double) (i % 10 == 0 ? 50131 : 2301 + i % 3) / 100.0;
    }
    put_double_bits(input + 4, UINT64_MAX);
    put_double_bits(input + 13, UINT64_C(0x8000000000000000));
    put_double_bits(input + 14, UINT64_C(0x0000000000000001));
    put_double_bits(input + 258, UINT64_C(0x7ff0000000000000));
    put_double_bits(input + 279, UINT64_C(0x7ff0000000000001));
    input[24] = input[23] - 0.08;

    static const uint8_t omit_bits[] = {0x00, 0xff, 0xaa, 0x55, 0xf0, 0x0f};
    size_t tests = 0, retries = 0;
    struct media media = {stable, sizeof(stable), 0, 0, 0, 0, 0};
    struct fdec_decopt_writer writer;
    memset(stable, 0xff, sizeof(stable));
    if (reopen(&writer, &media))
        return 1;
    for (size_t i = 0; i + 1 < FAULT_VALUES; i++) {
        memcpy(interrupted, stable, sizeof(stable));
        media.calls = 0;
        struct fdec_decopt_writer before = writer;
        if (fdec_decopt_append(&writer, input[i]))
            return 1;
        if (check_recovery(&media, input, i + 1))
            return 1;
        size_t calls = media.calls;
        uint8_t commit_bit = (uint8_t) ~media.last_mask;
        for (size_t cut = 1; cut <= calls; cut++) {
            for (size_t j = 0; j < sizeof(omit_bits); j++) {
                memcpy(scratch, interrupted, sizeof(scratch));
                struct media torn = {scratch, sizeof(scratch), 0, 0, cut, omit_bits[j], 0};
                struct fdec_decopt_writer attempt = before;
                attempt.context = &torn;
                if (fdec_decopt_append(&attempt, input[i]) != FDEC_DECOPT_IO)
                    return 1;
                size_t n = i + (cut == calls && !(commit_bit & omit_bits[j]));
                if (check_recovery(&torn, input, n)) {
                    fprintf(stderr, "recovery mismatch at %zu, program %zu of %zu, mask %02x\n",
                            i, cut, calls, omit_bits[j]);
                    return 1;
                }
                tests++;
                if (reopen(&attempt, &torn))
                    return 1;
                if (attempt.cursor.dirty) {
                    /* Tear the recovery's retirement marker, including a fully
                     * programmed marker whose acknowledgement was lost. */
                    torn.cut = torn.calls + 1;
                    if (fdec_decopt_append(&attempt, input[n]) != FDEC_DECOPT_IO
                        || check_recovery(&torn, input, n)
                        || reopen(&attempt, &torn))
                        return 1;
                    retries++;
                }
                torn.cut = 0;
                if (fdec_decopt_append(&attempt, input[n])
                    || check_recovery(&torn, input, n + 1))
                    return 1;
            }
        }
    }
    printf("%zu interrupted programs, %zu interrupted retirements.\n", tests, retries);
    return 0;
}

int main(void)
{
    return test_faults();
}
