/* F-Dec board integration for NORENV; see THIRD_PARTY.md. */
#include "paper_benchmark.h"
#include "w25qxx.h"
int W25QXX_Read_Burst(u8 *dst, u32 address, u16 length);
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "utils.h"
#include "chimp/chimp.h"
#include "dexor/dexor.h"
#include "elf/elf.h"
#include "fdec/fdec.h"
#include "fdec/fdec_decopt.h"
#include "fdec/fdec_decopt_index.h"
#include "fdec/fdec_index.h"
#include "selfstar/selfstar.h"

#ifndef PAPER_DATA_HEADER
#define PAPER_DATA_HEADER "../Elf/c_export/Wind_Speed_data.h"
#define PAPER_DATA Wind_Speed_data
#define PAPER_DATA_NAME "Wind-Speed"
#endif
#include PAPER_DATA_HEADER

typedef char dataset_size_matches[(sizeof(PAPER_DATA) / sizeof(*PAPER_DATA) == DATASET_LEN) ? 1 : -1];

#ifndef PAPER_ROUNDS
#define PAPER_ROUNDS 3
#endif
#ifndef PAPER_EXPORT_STREAMS
#define PAPER_EXPORT_STREAMS 0
#endif
#ifndef PAPER_DWT_DIAGNOSTICS
#define PAPER_DWT_DIAGNOSTICS 1
#endif
#ifndef PAPER_DO_RECOVERY_BURST
#define PAPER_DO_RECOVERY_BURST 1
#endif
#ifndef PAPER_FDEC_RECOVERY_BURST
#define PAPER_FDEC_RECOVERY_BURST 1
#endif
/* Enable the NOR runs only after reserving this region on the actual board. */
#ifndef PAPER_RUN_NOR
#define PAPER_RUN_NOR 0
#endif
#ifndef PAPER_NOR_BASE
#define PAPER_NOR_BASE (31u * 1024u * 1024u)
#endif
#define SECTOR 4096u
#define REGION (8u * SECTOR)
#define NOR_SIZE (32u * 1024u * 1024u)
#define BLOCK FDEC_INDEX_BLOCK_BYTES
#define TAIL_VALUES (4u * BLOCK)
#if PAPER_NOR_BASE % SECTOR || PAPER_NOR_BASE > NOR_SIZE - REGION
#error The raw test region must fit in the W25Q256 and start on a sector boundary
#endif

static uint8_t ram[REGION];
static double decoded[DATASET_LEN > TAIL_VALUES ? DATASET_LEN : TAIL_VALUES];
static struct bits_buffer buffer;

struct medium {
    int nor, out_of_range;
    size_t limit, write_limit;
    int inject, interrupted;
#if defined(FDEC_ENABLE_INDEX) && (PAPER_DO_RECOVERY_BURST || PAPER_FDEC_RECOVERY_BURST)
    int read_failed;
#endif
};

static void read_medium(void *context, uint8_t *dst, size_t offset, size_t n)
{
    struct medium *m = context;
    if (m->nor)
        W25QXX_Read(dst, (uint32_t) (PAPER_NOR_BASE + offset), (uint16_t) n);
    else
        memcpy(dst, ram + offset, n);
}

#if defined(FDEC_ENABLE_INDEX) && (PAPER_DO_RECOVERY_BURST || PAPER_FDEC_RECOVERY_BURST)
static void read_medium_burst(void *context, uint8_t *dst, size_t offset, size_t n)
{
    struct medium *m = context;
    if (m->read_failed || W25QXX_Read_Burst(dst, (uint32_t) (PAPER_NOR_BASE + offset), (uint16_t) n)) {
        m->read_failed = 1;
        memset(dst, 0xff, n);
    }
}
#endif

static void write_medium(void *context, const uint8_t *src, size_t offset, size_t n)
{
    struct medium *m = context;
    if (offset > m->limit || n > m->limit - offset) {
        m->out_of_range = 1;
        return;
    }
    if (m->inject && (offset >= m->write_limit || n > m->write_limit - offset)) {
        m->interrupted = 1;
        return;
    }
    if (m->nor)
        W25QXX_Write_NoCheck((uint8_t *) src, (uint32_t) (PAPER_NOR_BASE + offset), (uint16_t) n);
    else
        for (size_t i = 0; i < n; i++)
            ram[offset + i] &= src[i];
}

static int program_medium(void *context, size_t offset, const uint8_t *src, size_t n)
{
    struct medium *m = context;
    write_medium(m, src, offset, n);
    return m->out_of_range || m->interrupted;
}

static void prepare(struct medium *m, int nor)
{
    *m = (struct medium) {.nor = nor, .limit = REGION};
    if (nor) {
        for (size_t i = 0; i < REGION; i += SECTOR)
            W25QXX_Erase_Sector((PAPER_NOR_BASE + i) / SECTOR);
    } else {
        memset(ram, 0xff, sizeof(ram));
    }
    buffer.flash_dev = (struct nor_flash_dev) {.context = m, .size = REGION,
                                              .read = read_medium, .program = write_medium};
}

struct timer { uint32_t cycles; TickType_t tick; };

static struct timer start_timer(void)
{
    struct timer t;
    t.tick = xTaskGetTickCount();
    t.cycles = DWT->CYCCNT;
    return t;
}

static struct timer end_timer(void)
{
    struct timer t;
    t.cycles = DWT->CYCCNT;
    t.tick = xTaskGetTickCount();
    return t;
}

static uint32_t timer_elapsed(struct timer start, struct timer end, int *ok)
{
    uint32_t elapsed = end.cycles - start.cycles;
    TickType_t ticks = end.tick - start.tick;
    if (!elapsed || ((uint64_t) ticks + 2) * SystemCoreClock >=
                        (UINT64_C(1) << 32) * configTICK_RATE_HZ)
        *ok = 0;
    return elapsed;
}

static void enable_dwt(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    if (DWT->LSR & 1u)
        DWT->LAR = 0xc5acce55u;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

#if PAPER_DWT_DIAGNOSTICS
struct dwt_state { uint32_t ctrl, demcr, lsr, dhcsr; };
struct dwt_probe { struct timer start, end; struct dwt_state before, after; };

static struct dwt_state read_dwt_state(void)
{
    struct dwt_state state;
    state.ctrl = DWT->CTRL;
    state.demcr = CoreDebug->DEMCR;
    state.lsr = DWT->LSR;
    state.dhcsr = CoreDebug->DHCSR;
    return state;
}

static void print_dwt_probe(const char *stage, struct timer start, struct timer end,
                            struct dwt_state before, struct dwt_state after, uint32_t elapsed)
{
    printf("dwt,%s,%lu,%lu,%lu,%lu,%lu,0x%08lx,0x%08lx,0x%08lx,0x%08lx,"
           "0x%08lx,0x%08lx,0x%08lx,0x%08lx\r\n",
           stage, (unsigned long) start.cycles, (unsigned long) end.cycles,
           (unsigned long) elapsed, (unsigned long) start.tick, (unsigned long) end.tick,
           (unsigned long) before.ctrl, (unsigned long) after.ctrl,
           (unsigned long) before.demcr, (unsigned long) after.demcr,
           (unsigned long) before.lsr, (unsigned long) after.lsr,
           (unsigned long) before.dhcsr, (unsigned long) after.dhcsr);
}

static struct dwt_probe run_dwt_probe(TickType_t quiet_ticks)
{
    struct dwt_probe p;
    p.before = read_dwt_state();
    p.start = start_timer();
    if (quiet_ticks) {
        /* Stay in the benchmark task across tick interrupts, with no UART output. */
        for (uint32_t i = 0; i < 4000000u; i++) {
            if ((TickType_t) (xTaskGetTickCount() - p.start.tick) >= quiet_ticks)
                break;
        }
    } else {
        for (volatile unsigned i = 0; i < 64; i++) { }
    }
    p.end = end_timer();
    p.after = read_dwt_state();
    return p;
}

static void print_short_probe(const char *stage, const struct dwt_probe *p)
{
    print_dwt_probe(stage, p->start, p->end, p->before, p->after,
                    p->end.cycles - p->start.cycles);
}
#endif

static int same_value(double a, double b)
{
    return a == b;
}

static size_t sample_count(void)
{
    size_t n = 0;
    for (size_t i = 0; i < DATASET_LEN; i++)
        n += !isnan(PAPER_DATA[i]);
    return n;
}

/* These codecs already write each value before their append call returns. */
#define DEFINE_ENCODER(name)                                                     \
    static void encode_##name(struct bits_buffer *buf, size_t n)                 \
    {                                                                           \
        struct name##_encoder encoder;                                          \
        name##_init(&encoder);                                                   \
        for (size_t i = 0, used = 0; used < n; i++) {                             \
            double value = PAPER_DATA[i];                                       \
            if (!isnan(value)) {                                                 \
                name##_append(&encoder, buf, value);                              \
                used++;                                                          \
            }                                                                    \
        }                                                                        \
        name##_finish(&encoder, buf);                                            \
    }
DEFINE_ENCODER(chimp)
DEFINE_ENCODER(elf)
DEFINE_ENCODER(selfstar)
DEFINE_ENCODER(fdec)

static const struct dexor_options dexor_options = {
    .rho = 8, .skip_available = -1, .checked = true,
};

static void encode_dexor(struct bits_buffer *buf, size_t n)
{
    struct dexor_state encoder;
    dexor_init(&encoder);
    for (size_t i = 0, used = 0; used < n; i++) {
        double value = PAPER_DATA[i];
        if (!isnan(value)) {
            dexor_append(&encoder, buf, value, &dexor_options);
            /* DeXOR's append alone leaves pending bits in the buffer. */
            buffer_commit(buf);
            used++;
        }
    }
    dexor_finish(&encoder, buf);
}

static void decode_dexor(struct bits_buffer *buf, double *out, size_t n)
{
    dexor_decompress_with_options(buf, out, n, &dexor_options);
}

static void encode_raw(struct bits_buffer *buf, size_t n)
{
    for (size_t i = 0, used = 0; used < n; i++) {
        double value = PAPER_DATA[i];
        if (!isnan(value)) {
            nor_flash_write(&buf->flash_dev, (const uint8_t *) &value, used * 8, 8);
            used++;
        }
    }
    buf->flash_cursor = n * 64;
}

static void decode_raw(struct bits_buffer *buf, double *out, size_t n)
{
    nor_flash_read(&buf->flash_dev, (uint8_t *) out, 0, n * sizeof(*out));
}

#if PAPER_EXPORT_STREAMS
/* Read back the actual NOR bytes after timing, before the next erase. */
static void export_stream(struct medium *m, const char *name, size_t size)
{
    static const char hex[] = "0123456789abcdef";
    uint8_t data[32];
    char text[2 * sizeof(data) + 1];
    for (size_t pos = 0; pos < size; pos += sizeof(data)) {
        size_t n = size - pos < sizeof(data) ? size - pos : sizeof(data);
        read_medium(m, data, pos, n);
        for (size_t i = 0; i < n; i++) {
            text[2*i] = hex[data[i] >> 4];
            text[2*i + 1] = hex[data[i] & 15];
        }
        text[2*n] = 0;
        printf("stream,%s,%lu,%s\r\n", name, (unsigned long) pos, text);
    }
}
#endif

static void ordinary(const char *name, void (*encode)(struct bits_buffer *, size_t),
                     void (*decode)(struct bits_buffer *, double *, size_t), int nor, size_t n)
{
    for (unsigned r = 0; r < PAPER_ROUNDS; r++) {
        struct medium m;
        prepare(&m, nor);
        int ok = 1, status = 0;
        size_t count = 0, bytes;
        struct fdec_decopt_writer writer;
        /* Use a sentinel to catch a decoder returning before writing all n values. */
        memset(decoded, 0xff, n * sizeof(*decoded));
#if PAPER_DWT_DIAGNOSTICS
        int probe = !nor && r == 0 && encode == encode_raw;
        struct dwt_state enc_before, enc_after, dec_before, dec_after;
        if (probe)
            enc_before = read_dwt_state();
#endif
        struct timer t = start_timer();
        if (encode) {
            buffer_init(&buffer);
            encode(&buffer, n);
            bytes = (buffer_flash_cursor(&buffer) + 7) / 8;
        } else {
            status = fdec_decopt_open_device(&writer, &buffer.flash_dev, 0, REGION, program_medium, &m);
            for (size_t i = 0, used = 0; !status && used < n; i++) {
                double value = PAPER_DATA[i];
                if (!isnan(value)) {
                    status = fdec_decopt_append(&writer, value);
                    used++;
                }
            }
            bytes = writer.cursor.used;
        }
        struct timer enc_end = end_timer();
#if PAPER_DWT_DIAGNOSTICS
        struct timer enc_start = t;
        if (probe)
            enc_after = read_dwt_state();
#endif
        uint32_t enc = timer_elapsed(t, enc_end, &ok);
        if (m.out_of_range || status || !bytes || bytes > REGION) {
            printf("error,encode,%s,%s,%d\r\n", name, nor ? "nor" : "ram", status);
            continue;
        }
#if PAPER_DWT_DIAGNOSTICS
        if (probe)
            dec_before = read_dwt_state();
#endif
        t = start_timer();
        if (decode) {
            buffer_seek(&buffer, 0, false);
            decode(&buffer, decoded, n);
            count = n;
        } else {
            status = fdec_decopt_recover_device(&buffer.flash_dev, 0, bytes, decoded, n, &count);
        }
        struct timer dec_end = end_timer();
#if PAPER_DWT_DIAGNOSTICS
        if (probe)
            dec_after = read_dwt_state();
#endif
        uint32_t dec = timer_elapsed(t, dec_end, &ok);
        ok &= !status && count == n;
        for (size_t i = 0, used = 0; ok && used < n; i++) {
            if (!isnan(PAPER_DATA[i])) {
                ok = same_value(PAPER_DATA[i], decoded[used]);
                used++;
            }
        }
#if PAPER_DWT_DIAGNOSTICS
        if (probe) {
            print_dwt_probe("binary64-ram-encode", enc_start, enc_end, enc_before, enc_after, enc);
            print_dwt_probe("binary64-ram-decode", t, dec_end, dec_before, dec_after, dec);
        }
#endif
        printf("codec,%s,%s,%s,%u,%lu,%lu,%lu,%lu,%d\r\n", PAPER_DATA_NAME, name,
               nor ? "nor" : "ram", r, (unsigned long) n, (unsigned long) bytes,
               (unsigned long) enc, (unsigned long) dec, ok);
#if PAPER_EXPORT_STREAMS
        if (ok && nor && r + 1 == PAPER_ROUNDS &&
            (encode == encode_raw || encode == encode_fdec || !encode))
            export_stream(&m, name, bytes);
#endif
    }
}

#ifdef FDEC_ENABLE_INDEX
/* Varying, exactly representable values make the chronological tail check
 * independent of the decoder under test. */
static double recovery_value(size_t i)
{
    return (double) (i / 3) / 128.0 + (i % 3 ? 0.25 : 0.125);
}

static int trace_tail(int opt, const char *scenario, unsigned round, int nor, size_t expected_block,
                      size_t first, size_t expected, uint32_t *worst)
{
    const struct nor_flash_dev *dev = &buffer.flash_dev;
#if PAPER_DO_RECOVERY_BURST || PAPER_FDEC_RECOVERY_BURST
    struct nor_flash_dev burst = buffer.flash_dev;
    struct medium *m = burst.context;
    m->read_failed = 0;
    if (nor && (opt ? PAPER_DO_RECOVERY_BURST : PAPER_FDEC_RECOVERY_BURST)) {
        burst.read = read_medium_burst;
        dev = &burst;
    }
#endif
    size_t block = SIZE_MAX, count = 0;
    int ok = 1;
    struct timer t = start_timer();
    int status = opt ? fdec_decopt_index_tail_device(dev, &block, decoded, TAIL_VALUES, &count)
                     : fdec_index_tail_device(dev, &block, decoded, TAIL_VALUES, &count);
    uint32_t cycles = timer_elapsed(t, end_timer(), &ok);
#if PAPER_DO_RECOVERY_BURST || PAPER_FDEC_RECOVERY_BURST
    ok &= !m->read_failed;
#endif
    ok &= !status && block == expected_block && count == expected;
    for (size_t i = 0; ok && i < count; i++)
        ok = same_value(recovery_value(first + i), decoded[i]);
    if (ok && cycles > *worst)
        *worst = cycles;
    printf("recovery,%s,%s,%s,%u,%lu,%lu,%lu,%d\r\n", opt ? "F-Dec-DO" : "F-Dec",
           nor ? "nor" : "ram", scenario, round, (unsigned long) block, (unsigned long) count,
           (unsigned long) cycles, ok);
    return ok;
}

static int recovery_trial(int opt, int nor, unsigned round, uint32_t *worst)
{
    struct medium m;
    prepare(&m, nor);
    struct fdec_index_writer original;
    struct fdec_decopt_index_writer fast;
    int status = opt ? fdec_decopt_index_open_device(&fast, &buffer.flash_dev, program_medium, &m)
                     : fdec_index_open(&original, &buffer, REGION);
    if (status)
        return 0;
    size_t block = 0, first = 0;
    int ok = 1;
    for (size_t i = 0; i < 10u * TAIL_VALUES; i++) {
        /* Stop programming as soon as the first rollover across a bitmap
         * byte tries to write into block 8. Its predecessor is already closed. */
        if (block == 7) {
            m.inject = 1;
            m.write_limit = fdec_index_block_offset(8);
        }
        status = opt ? fdec_decopt_index_append(&fast, recovery_value(i))
                     : fdec_index_append(&original, recovery_value(i));
        size_t active = opt ? fast.active : original.active;
        if (m.interrupted) {
            if (m.out_of_range || active != 8 || block != 7 || !i ||
                (opt ? status != FDEC_DECOPT_IO : status != FDEC_RECOVER_OK))
                return 0;
            ok &= trace_tail(opt, "empty-tail-bitmap-boundary", round, nor, block, first, i - first, worst);
            /* Model an uncommitted first sample in an abandoned block. The
             * closed bit is cleared, but its nonempty bit stays erased. */
            uint8_t mask = 0xfe;
            m.inject = m.interrupted = 0;
            size_t body = fdec_index_block_offset(8) + 1;
            write_medium(&m, &mask, body, 1);
            write_medium(&m, &mask, 1, 1);
            ok &= trace_tail(opt, "skip-empty-block", round, nor, block, first, i - first, worst);
            return ok && !m.out_of_range;
        }
        if (status || m.out_of_range)
            return 0;
        int rolled_over = active != block;
        /* On rollover, the original format still recovers the previous block;
         * the decode-optimized format can recover the first value in the new one. */
        size_t expected_block = rolled_over && opt ? active : block;
        size_t expected_first = rolled_over && opt ? i : first;
        size_t expected_count = i - expected_first + (opt ? 1 : 0);
        if (rolled_over) {
            ok &= trace_tail(opt, "first-in-next-block", round, nor, expected_block,
                             expected_first, expected_count, worst);
            block = active;
            first = i;
        }
        if (block == 7 || (i - first) % 32 == 31)
            ok &= trace_tail(opt, "active-tail", round, nor, expected_block,
                             expected_first, expected_count, worst);
    }
    return 0;
}
#endif

void paper_benchmark(void)
{
    SystemCoreClockUpdate();
    enable_dwt();
#if PAPER_DWT_DIAGNOSTICS
    struct dwt_probe startup = run_dwt_probe(0);
    /* The first failed measurement in the previous run started at tick 56. */
    struct dwt_probe quiet = run_dwt_probe(64);
    struct timer start = startup.start, end = startup.end;
    printf("config,dwt_probe,v2,build,%s %s\r\n", __DATE__, __TIME__);
    printf("columns,dwt,stage,cyccnt_before,cyccnt_after,elapsed_cycles,tick_before,tick_after,"
           "ctrl_before,ctrl_after,demcr_before,demcr_after,lsr_before,lsr_after,dhcsr_before,dhcsr_after\r\n");
    print_short_probe("startup", &startup);
    print_short_probe("quiet-before-uart", &quiet);
#else
    struct timer start = start_timer();
    for (volatile unsigned i = 0; i < 64; i++) { }
    struct timer end = end_timer();
#endif
    if (!SystemCoreClock) {
        printf("error,invalid core clock\r\n");
        return;
    }
    if (end.cycles == start.cycles) {
#if PAPER_DWT_DIAGNOSTICS
        printf("warning,DWT startup probe did not advance; continuing diagnostics\r\n");
#else
        printf("error,DWT cycle counter unavailable\r\n");
        return;
#endif
    }
    size_t n = sample_count();
    printf("config,dataset,%s,core_hz,%lu,nor,%d,base,%lu,region,%lu\r\n", PAPER_DATA_NAME,
           (unsigned long) SystemCoreClock, PAPER_RUN_NOR, (unsigned long) PAPER_NOR_BASE, (unsigned long) REGION);
    printf("config,source_values,%lu,non_nan_values,%lu,workspace_bytes,%lu\r\n", (unsigned long) DATASET_LEN,
           (unsigned long) n, (unsigned long) (sizeof(ram) + sizeof(decoded) + sizeof(buffer)));
    printf("config,codec_commit,per_value,dexor_rho,%u,dexor_skip_available,%d,dexor_checked,%u\r\n",
           (unsigned) dexor_options.rho, dexor_options.skip_available, (unsigned) dexor_options.checked);
#ifdef FDEC_ENABLE_INDEX
    printf("config,do_recovery_burst,%d\r\n", PAPER_DO_RECOVERY_BURST);
    printf("config,fdec_recovery_burst,%d\r\n", PAPER_FDEC_RECOVERY_BURST);
#endif
    if (!n) {
        puts("error,no non-NaN data");
        return;
    }
    printf("columns,codec,dataset,algorithm,medium,round,values,bytes,encode_cycles,decode_cycles,ok\r\n");
    printf("columns,recovery,algorithm,medium,scenario,round,block,values,cycles,ok\r\n");
    printf("columns,recovery_max,algorithm,medium,cycles,ok\r\n");
    int run_nor = PAPER_RUN_NOR && W25QXX_TYPE == W25Q256;
    if (PAPER_RUN_NOR && !run_nor)
        puts("error,NOR device is not W25Q256; skipping destructive tests");
#if PAPER_DWT_DIAGNOSTICS
    struct dwt_probe headers = run_dwt_probe(0), rearmed;
    int retry_dwt = !(headers.after.demcr & CoreDebug_DEMCR_TRCENA_Msk) ||
                    !(headers.after.ctrl & DWT_CTRL_CYCCNTENA_Msk) ||
                    headers.start.cycles == headers.end.cycles;
    if (retry_dwt) {
        enable_dwt();
        rearmed = run_dwt_probe(0);
    }
#endif
    for (int nor = 0; nor <= run_nor; nor++) {
        ordinary("binary64", encode_raw, decode_raw, nor, n);
#if PAPER_DWT_DIAGNOSTICS
        /* Do not print between re-enabling DWT and the first RAM measurement. */
        if (!nor) {
            print_short_probe("after-headers", &headers);
            if (retry_dwt)
                print_short_probe("after-rearm", &rearmed);
        }
#endif
        ordinary("Chimp", encode_chimp, chimp_decompress, nor, n);
        ordinary("Elf", encode_elf, elf_decompress, nor, n);
        ordinary("SElf*", encode_selfstar, selfstar_decompress, nor, n);
        ordinary("DeXOR-checked", encode_dexor, decode_dexor, nor, n);
#ifdef FDEC_BOARD_PDE
        ordinary("F-Dec-PDE", encode_fdec, fdec_decompress, nor, n);
#else
        ordinary("F-Dec", encode_fdec, fdec_decompress, nor, n);
#endif
        ordinary("F-Dec-DO-scalar", NULL, NULL, nor, n);
#ifdef FDEC_ENABLE_INDEX
        for (int opt = 0; opt <= 1; opt++) {
            uint32_t worst = 0;
            int ok = 1;
            for (unsigned r = 0; r < PAPER_ROUNDS; r++)
                ok &= recovery_trial(opt, nor, r, &worst);
            printf("recovery_max,%s,%s,%lu,%d\r\n", opt ? "F-Dec-DO" : "F-Dec",
                   nor ? "nor" : "ram", (unsigned long) worst, ok);
        }
#endif
    }
    puts("done,paper_benchmark");
}
