#include "fdec/fdec.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define REGION 16384
#define VALUES 1200

static struct bits_buffer flash;
static struct fdec_encoder state;
static double input[VALUES], output[VALUES];
static size_t bounds, cuts, committed, max_possible;
static bool enabled;

static bool equal_value(double a, double b)
{
    return a == b || (isnan(a) && isnan(b));
}

static size_t check(const uint8_t *image, size_t min, size_t max)
{
    size_t n = SIZE_MAX;
    int status = fdec_recover(image, bounds, output, VALUES, &n);
    if (status || n < min || n > max) {
        fprintf(stderr, "recovery cut %zu: status %d, recovered %zu, expected %zu..%zu\n",
                cuts, status, n, min, max);
        abort();
    }
    for (size_t i = 0; i < n; i++) {
        if (!equal_value(input[i], output[i])) {
            fprintf(stderr, "recovery cut %zu: value %zu: expected %a, got %a\n",
                    cuts, i, input[i], output[i]);
            abort();
        }
    }
    return n;
}

void fdec_test_after_program_byte(const struct nor_flash_dev *dev, size_t address)
{
    if (!enabled)
        return;
    assert(address < bounds);
    cuts++;
    check(dev->data, committed ? committed - 1 : 0, max_possible);
}

static void trial(size_t n)
{
    bounds = REGION;
    memset(flash.flash_dev.data, 0xff, bounds);
    memset(flash.buf, 0xff, sizeof(flash.buf));
    flash.flash_cursor = flash.buf_pos = 0;
    fdec_init(&state);
    check(flash.flash_dev.data, 0, 0);
    for (committed = 0; committed < n; committed++) {
        max_possible = committed;
        enabled = true;
        fdec_append(&state, &flash, input[committed]);
        enabled = false;
        assert(state.u2.gamma_rl_slot % 8 == 0);
        check(flash.flash_dev.data, committed, committed);
    }
    max_possible = n;
    enabled = true;
    fdec_finish(&state, &flash);
    enabled = false;
    check(flash.flash_dev.data, n, n);
    size_t count = SIZE_MAX;
    size_t bytes = (flash.flash_cursor + 7) / 8;
    assert(fdec_recover(flash.flash_dev.data, bytes, NULL, 0, &count) == FDEC_RECOVER_OK);
    assert(count == n);
    if (n)
        assert(fdec_recover(flash.flash_dev.data, bytes, output, n - 1, &count) == FDEC_RECOVER_FULL);
}

static void verify_former_counterexample(void)
{
    bounds = REGION;
    memset(flash.flash_dev.data, 0xff, bounds);
    memset(flash.buf, 0xff, sizeof(flash.buf));
    flash.flash_cursor = flash.buf_pos = 0;
    fdec_init(&state);
    for (size_t i = 0; i < 256; i++)
        fdec_append(&state, &flash, input[i]);
    size_t slot = (size_t) state.u2.gamma_rl_slot;
    assert(slot % 8 == 0);
    assert(flash.flash_dev.data[slot / 8] == 0xff);
    committed = 256;
    max_possible = 256;
    enabled = true;
    fdec_append(&state, &flash, input[256]);
    enabled = false;
    assert(flash.flash_dev.data[slot / 8] == 0);
    assert(check(flash.flash_dev.data, 256, 256) == 256);
    printf("Former counterexample: run slot at bit %zu, atomic ff -> 00\n", slot);
}

static void corpus(const char *filename)
{
    FILE *f = fopen(filename, "rb");
    if (!f) {
        perror(filename);
        abort();
    }
    size_t n;
    /* Exercise evenly separated windows instead of repeatedly decoding the full file. */
    assert(!fseek(f, 0, SEEK_END));
    long size = ftell(f);
    assert(size >= 0 && size % 8 == 0);
    for (unsigned part = 0; part < 3; part++) {
        size_t start = (size_t) (size / 8) * part / 3;
        assert(!fseek(f, (long) (8 * start), SEEK_SET));
        n = fread(input, 8, 128, f);
        trial(n);
    }
    n = (size_t) size / 8;
    double *all = malloc(n * sizeof(*all)), *restored = malloc(n * sizeof(*restored));
    assert(all && restored && !fseek(f, 0, SEEK_SET));
    assert(fread(all, 8, n, f) == n);
    assert(!fclose(f));
    assert(n <= (sizeof(flash.flash_dev.data) - 16) / 16);
    memset(flash.flash_dev.data, 0xff, 16 * n + 16);
    memset(flash.buf, 0xff, sizeof(flash.buf));
    flash.flash_cursor = flash.buf_pos = 0;
    fdec_compress(&flash, all, n);
    size_t count;
    assert(fdec_recover(flash.flash_dev.data, (flash.flash_cursor + 7) / 8,
                        restored, n, &count) == FDEC_RECOVER_OK && count == n);
    for (size_t i = 0; i < n; i++)
        assert(equal_value(all[i], restored[i]));
    printf("%s: %zu values, %zu bits\n", filename, n, flash.flash_cursor);
    free(restored);
    free(all);
}

int main(int argc, char **argv)
{
    trial(0);
    input[0] = bit_cast_u64_to_double(UINT64_MAX);
    trial(1);
    input[0] = 1.2;
    for (size_t i = 1; i < VALUES; i++)
        input[i] = 1.23;
    trial(1);
    trial(2);
    trial(255);
    trial(256);
    trial(257);
    trial(511);
    verify_former_counterexample();
    const double mixed[] = {1.25, 1.275, 1.27525, 1.275255, 0, -INFINITY, INFINITY, NAN,
                            -0.125, -0.125125, 0x1.23456789abcdefp120, 0x1.3210987654321p-210};
    for (size_t i = 0; i < VALUES; i++)
        input[i] = mixed[i % (sizeof(mixed) / sizeof(mixed[0]))];
    trial(VALUES);
    for (int i = 1; i < argc; i++)
        corpus(argv[i]);
    printf("%zu programmed-byte cut points checked\n", cuts);
}
