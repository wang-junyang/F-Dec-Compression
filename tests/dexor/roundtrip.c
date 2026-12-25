#include "dexor/dexor.h"
#include <math.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static struct bits_buffer buf;

static uint64_t cpu_time_ns(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now)) exit(1);
    return (uint64_t) now.tv_sec * 1000000000 + now.tv_nsec;
}

static int compare_times(const void *left, const void *right)
{
    uint64_t a = *(const uint64_t *) left, b = *(const uint64_t *) right;
    return (a > b) - (a < b);
}

#ifdef PROFILE_LIBC
static uint64_t format_calls, parse_calls, decimal_ns;

double __real_strtod(const char *text, char **end);

int __wrap_snprintf(char *text, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    uint64_t start = cpu_time_ns();
    int result = vsnprintf(text, size, format, args);
    decimal_ns += cpu_time_ns() - start;
    va_end(args);
    format_calls++;
    return result;
}

double __wrap_strtod(const char *text, char **end)
{
    uint64_t start = cpu_time_ns();
    double result = __real_strtod(text, end);
    decimal_ns += cpu_time_ns() - start;
    parse_calls++;
    return result;
}
#endif

int main(int argc, char **argv)
    /* Inputs are checked mode, output directory, repetitions, then files. */
{
    if (argc < 5) return 1;
    struct dexor_options options = {.checked = atoi(argv[1]), .rho = 8, .skip_available = -1};
    const char *skip = getenv("DEXOR_TEST_SKIP");
    const char *window_bits = getenv("DEXOR_TEST_WINDOW_BITS");
    double window[128];
    if (skip) options.skip_available = atoi(skip);
    if (window_bits) options.buffer_bits = atoi(window_bits);
    if (options.buffer_bits > 7) return 1;
    options.window = window;
    int repetitions = atoi(argv[3]);
    if (repetitions < 1 || repetitions > 100) return 1;
    for (int i = 4; i < argc; ++i) {
        FILE *f = fopen(argv[i], "rb");
        if (!f || fseek(f, 0, SEEK_END)) return 1;
        long bytes = ftell(f);
        if (bytes <= 0 || bytes % sizeof(double)) return 1;
        size_t n = (size_t) bytes / sizeof(double);
        rewind(f);
        double *source = malloc(n * sizeof(*source)), *decoded = malloc(n * sizeof(*decoded));
        if (!source || !decoded || fread(source, sizeof(*source), n, f) != n) return 2;
        fclose(f);
        size_t bits = 0;
        uint64_t encode_times[100], decode_times[100];
        int warmups = repetitions > 1 ? 4 : 0;
        for (int rep = -warmups; rep < repetitions; ++rep) {
            buffer_init(&buf);
            if (options.buffer_bits) memset(window, 0, sizeof(window));
#ifdef PROFILE_LIBC
            format_calls = parse_calls = decimal_ns = 0;
#endif
            uint64_t start = cpu_time_ns();
            dexor_compress_with_options(&buf, source, n, &options);
            uint64_t encode_ns = cpu_time_ns() - start;
            bits = buf.flash_cursor;
            start = cpu_time_ns();
            buffer_seek(&buf, 0, false);
            if (options.buffer_bits) memset(window, 0, sizeof(window));
            dexor_decompress_with_options(&buf, decoded, n, &options);
            uint64_t decode_ns = cpu_time_ns() - start;
            if (rep >= 0) {
                encode_times[rep] = encode_ns;
                decode_times[rep] = decode_ns;
            }
        }
        size_t errors = 0;
        for (size_t j = 0; j < n; ++j)
            if (source[j] != decoded[j] && !(isnan(source[j]) && isnan(decoded[j]))) errors++;
        qsort(encode_times, repetitions, sizeof(*encode_times), compare_times);
        qsort(decode_times, repetitions, sizeof(*decode_times), compare_times);
        char *output;
        if (asprintf(&output, "%s/c%d-%d.decoded", argv[2], options.checked, i - 4) < 0) return 2;
        f = fopen(output, "wb");
        free(output);
        if (!f || fwrite(decoded, sizeof(*decoded), n, f) != n || fclose(f)) return 2;
        if (asprintf(&output, "%s/c%d-%d.stream", argv[2], options.checked, i - 4) < 0) return 2;
        f = fopen(output, "wb");
        free(output);
        size_t stream_bytes = (bits + 7) / 8;
        if (!f || fwrite(buf.flash_dev.data, 1, stream_bytes, f) != stream_bytes || fclose(f)) return 2;
        printf("%zu\t%zu\t%zu\t%" PRIu64 "\t%" PRIu64 "\t", n, bits, errors,
               encode_times[repetitions / 2], decode_times[repetitions / 2]);
#ifdef PROFILE_LIBC
        printf("%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t", format_calls, parse_calls, decimal_ns);
#endif
        puts(argv[i]);
        free(source);
        free(decoded);
    }
    return 0;
}
