/* Adapted from the SElf* Java implementation by Spatio-Temporal Lab.
 * Included by permission for noncommercial use only, not under Apache-2.0.
 * See LICENSES/Elf-SElfStar.txt for attribution, sources and scope.
 */
#include "selfstar.h"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef DEBUG
    #include <stdlib.h>
    #include <time.h>
#endif

#include "codec_math.h"
#include "java_bitstream.h"
#include "elf_decimal.h"

/* Priority queue for Huffman encoding */



struct node {
    int          data;
    int          frequency;
    struct node *children[2];
    int          height;
};

static struct node *node_create(int data, int frequency, int height)
{
    struct node *node = malloc(sizeof(struct node));
    node->data        = data;
    node->frequency   = frequency;
    node->children[0] = NULL;
    node->children[1] = NULL;
    node->height      = height;
    return node;
}

static int _node_compare(struct node *a, struct node *b)
{
    if (a->frequency != b->frequency)
        return a->frequency - b->frequency;
    else
        return a->height - b->height;
}

struct priority_queue
{
    struct node *data[17];
    int          size;
};

static struct priority_queue *pq_create()
{
    struct priority_queue *pq = malloc(sizeof(struct priority_queue));
    pq->size = 0;
    return pq;
}

static inline void _pq_node_swap(struct node **a, struct node **b)
{
    struct node *temp = *a;
    *a                = *b;
    *b                = temp;
}

static struct node *pq_peek(struct priority_queue *pq)
{
    if (pq->size == 0)
        return NULL;
    return pq->data[0];
}

static void pq_insert(struct priority_queue *pq, struct node *value)
{
    DEBUG_ASSERT(pq->size >= 0 && pq->size < 17);

    int i       = pq->size;
    pq->data[i] = value;
    pq->size++;

    while (i != 0 && _node_compare(pq->data[i], pq->data[(i - 1) / 2]) < 0) {
        _pq_node_swap(&pq->data[i], &pq->data[(i - 1) / 2]);
        i = (i - 1) / 2;
    }
}

static struct node *pq_pop(struct priority_queue *pq)
{
    if (pq->size == 0)
        return NULL;
    if (pq->size == 1) {
        pq->size--;
        return pq->data[0];
    }

    struct node *root = pq->data[0];

    pq->data[0] = pq->data[pq->size - 1];
    pq->size--;

    int i = 0;
    while (true) {
        int left     = 2 * i + 1;
        int right    = 2 * i + 2;
        int smallest = i;

        if (left < pq->size
                && _node_compare(pq->data[left], pq->data[smallest]) < 0)
            smallest = left;
        if (right < pq->size
                && _node_compare(pq->data[right], pq->data[smallest]) < 0)
            smallest = right;

        if (smallest != i) {
            _pq_node_swap(&pq->data[i], &pq->data[smallest]);
            i = smallest;
        } else {
            break;
        }
    }
    return root;
}

static void pq_destroy(struct priority_queue *pq)
{
    free(pq);
}

/* End of priority queue */

/* Huffman coding related functions */

static const int8_t log_map[] =
    {0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4};

static void _generate_huffman_codes(
    struct selfstar_code  huffman_code[17],
    struct node *root,
    uint32_t     code,
    int          length
) {
    if (root != NULL) {
        if (root->data >= 0) {
            huffman_code[root->data].code   = code;
            huffman_code[root->data].length = length;
        }
        _generate_huffman_codes(huffman_code, root->children[0], code << 1, length + 1);
        _generate_huffman_codes(huffman_code, root->children[1], (code << 1) | 1, length + 1);
    }
}

static struct node *build_huffman_tree(struct selfstar_code *huffman_code)
{
    struct node *root = node_create(-1, 0, 0);

    for (int value = 0; value < 17; value++) {
        int code   = huffman_code[value].code;
        int length = huffman_code[value].length;

        struct node *curr_node = root;
        for (int i = 0; i < length; i++) {
            int signal = (code >> (length - 1 - i)) & 1;
            if (curr_node->children[signal] == NULL) {
                curr_node->children[signal] = node_create(-1, 0, 0);
            }
            curr_node = curr_node->children[signal];
        }
        curr_node->data = value;
    }

    return root;
}

static void destroy_huffman_tree(struct node *root)
{
    if (root != NULL) {
        destroy_huffman_tree(root->children[0]);
        destroy_huffman_tree(root->children[1]);
        free(root);
    }
}

static void get_huffman_codes(
    struct selfstar_code huffman_code[17],
    int         frequency[17]
) {
    struct priority_queue *node_pq = pq_create();
    for (int i = 0; i < 17; i++)
        pq_insert(node_pq, node_create(i, frequency[i], 0));

    while (node_pq->size > 1) {
        struct node *left  = pq_pop(node_pq);
        struct node *right = pq_pop(node_pq);
        int          height =
            left->height > right->height ? left->height + 1 : right->height + 1;

        struct node *new_node =
            node_create(-1, left->frequency + right->frequency, height);
        new_node->children[0] = left;
        new_node->children[1] = right;

        pq_insert(node_pq, new_node);
    }

    struct node *root = pq_pop(node_pq);
    _generate_huffman_codes(huffman_code, root, 0, 0);
    destroy_huffman_tree(root);
    pq_destroy(node_pq);
}

static void write_huffman_codes(
    struct bits_buffer *buf,
    struct selfstar_code         huffman_code[17]
) {
    int max_len = 0;
    for (int i = 0; i < 17; i++) {
        if (huffman_code[i].length > max_len) {
            max_len = huffman_code[i].length;
        }
    }

    int bits_for_len = log_map[max_len - 1];
    java_bits_append(buf, bits_for_len, 3);
    for (int i = 0; i < 17; i++) {
        java_bits_append(buf, huffman_code[i].length - 1, bits_for_len);
        java_bits_append(buf, huffman_code[i].code, huffman_code[i].length);
    }
}

static void read_huffman_codes(
    struct bits_buffer *buf,
    struct selfstar_code         huffman_code[17]
) {
    int bits_for_len = java_bits_read(buf, 3) & 0x7;
    for (int i = 0; i < 17; i++) {
        int length = (java_bits_read(buf, bits_for_len) & ((1 << bits_for_len) - 1)) + 1;
        int code   = java_bits_read(buf, length) & ((1 << length) - 1);
        huffman_code[i].code   = code;
        huffman_code[i].length = length;
    }
}

/* End of Huffman coding related functions */

/* Post office solver */

static const int pow2z[6] = {1, 2, 4, 8, 16, 32};

static const int position_length_2_bits[65] = {
    0, 0, 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6
};

struct post_office_result
{
    int *office_positions;
    int  office_positions_len;
    int  total_app_cost;
};

static int min_int(int a, int b)
{
    return (a < b) ? a : b;
}

static int max_int(int a, int b)
{
    return (a > b) ? a : b;
}

static void cal_total_count_and_non_zeros_counts(
    const int *arr,
    int        arr_len,
    int       *pre_non_zeros_count,
    int       *post_non_zeros_count,
    int       *_total_count,
    int       *_non_zeros_count
) {
    int non_zeros_count    = arr_len;
    int total_count        = arr[0];
    pre_non_zeros_count[0] = 1;

    for (int i = 1; i < arr_len; i++) {
        total_count += arr[i];
        if (arr[i] == 0) {
            non_zeros_count--;
            pre_non_zeros_count[i] = pre_non_zeros_count[i - 1];
        } else {
            pre_non_zeros_count[i] = pre_non_zeros_count[i - 1] + 1;
        }
    }

    for (int i = 0; i < arr_len; i++) {
        post_non_zeros_count[i] = non_zeros_count - pre_non_zeros_count[i];
    }

    *_total_count     = total_count;
    *_non_zeros_count = non_zeros_count;
}

static struct post_office_result build_post_office(
    const int *arr,
    int        arr_len,
    int        num,
    int        non_zeros_count,
    const int *pre_non_zeros_count,
    const int *post_non_zeros_count
) {
    int original_num = num;
    num              = min_int(num, non_zeros_count);

    int *dp  = (int *) calloc((size_t) arr_len * (size_t) num, sizeof(int));
    int *pre = (int *) calloc((size_t) arr_len * (size_t) num, sizeof(int));

#define DP(i, j)  dp[(i) * num + (j)]
#define PRE(i, j) pre[(i) * num + (j)]

    DP(0, 0)  = 0;
    PRE(0, 0) = -1;

    for (int i = 1; i < arr_len; i++) {
        if (arr[i] == 0) {
            continue;
        }
        for (int j = max_int(1, num + i - arr_len); j <= i && j < num; j++) {
            if (i > 1 && j == 1) {
                DP(i, j) = 0;
                for (int k = 1; k < i; k++) {
                    DP(i, j) += arr[k] * k;
                }
                PRE(i, j) = 0;
            } else {
                if (pre_non_zeros_count[i] < j + 1
                    || post_non_zeros_count[i] < num - 1 - j) {
                    continue;
                }

                int app_cost = INT_MAX;
                int pre_k    = 0;

                for (int k = j - 1; k <= i - 1; k++) {
                    if (arr[k] == 0 && k > 0) {
                        continue;
                    }
                    if (pre_non_zeros_count[k] < j
                        || post_non_zeros_count[k] < num - j) {
                        continue;
                    }

                    int sum = DP(k, j - 1);
                    for (int p = k + 1; p <= i - 1; ++p) {
                        sum += arr[p] * (p - k);
                    }

                    if (app_cost > sum) {
                        app_cost = sum;
                        pre_k    = k;
                        if (sum == 0) {
                            break;
                        }
                    }
                }

                if (app_cost != INT_MAX) {
                    DP(i, j)  = app_cost;
                    PRE(i, j) = pre_k;
                }
            }
        }
    }

    int temp_total_app_cost = INT_MAX;
    int temp_best_last      = INT_MAX;

    for (int i = num - 1; i < arr_len; i++) {
        if (num - 1 == 0 && i > 0) {
            break;
        }
        if (arr[i] == 0 && i > 0) {
            continue;
        }
        if (pre_non_zeros_count[i] < num) {
            continue;
        }

        int sum = DP(i, num - 1);
        for (int j = i + 1; j < arr_len; j++) {
            sum += arr[j] * (j - i);
        }

        if (temp_total_app_cost > sum) {
            temp_total_app_cost = sum;
            temp_best_last      = i;
        }
    }

    int *office_positions = (int *) malloc((size_t) num * sizeof(int));
    int i = 1;
    while (temp_best_last != -1) {
        office_positions[num - i] = temp_best_last;
        temp_best_last            = PRE(temp_best_last, num - i);
        i++;
    }

    if (original_num > non_zeros_count) {
        int *modifying_office_positions =
            (int *) calloc((size_t) original_num, sizeof(int));
        if (modifying_office_positions != NULL) {
            int j = 0;
            int k = 0;
            while (j < original_num && k < num) {
                if (j - k < original_num - num && j < office_positions[k]) {
                    modifying_office_positions[j] = j;
                    j++;
                } else {
                    modifying_office_positions[j] = office_positions[k];
                    j++;
                    k++;
                }
            }
            free(office_positions);
            office_positions = modifying_office_positions;
            num              = original_num;
        }
    }

    struct post_office_result result;
    result.office_positions     = office_positions;
    result.office_positions_len = num;
    result.total_app_cost       = temp_total_app_cost;

    free(dp);
    free(pre);

#undef DP
#undef PRE
    return result;
}

static void init_round_and_representation(
    const int *distribution,
    int        distribution_len,
    uint8_t   *representation,
    uint8_t   *round,
    int      **_positions,
    int       *_positions_len
) {
    int *pre_non_zeros_count =
        (int *) malloc((size_t) distribution_len * sizeof(int));
    int *post_non_zeros_count =
        (int *) malloc((size_t) distribution_len * sizeof(int));

    int total_count, non_zeros_count;
    cal_total_count_and_non_zeros_counts(
        distribution,
        distribution_len,
        pre_non_zeros_count,
        post_non_zeros_count,
        &total_count,
        &non_zeros_count
    );

    int max_z = min_int(position_length_2_bits[non_zeros_count], 5);

    int  total_cost    = INT_MAX;
    int *positions     = NULL;
    int  positions_len = 0;

    for (int z = 0; z <= max_z; z++) {
        int present_cost = total_count * z;
        if (present_cost >= total_cost) {
            break;
        }

        int                       num = pow2z[z];
        struct post_office_result por = build_post_office(
            distribution,
            distribution_len,
            num,
            non_zeros_count,
            pre_non_zeros_count,
            post_non_zeros_count
        );

        int temp_total_cost = por.total_app_cost + present_cost;
        if (temp_total_cost < total_cost) {
            total_cost    = temp_total_cost;
            free(positions);
            positions     = por.office_positions;
            positions_len = por.office_positions_len;
        } else {
            free(por.office_positions);
        }
    }

    representation[0] = 0;
    round[0]          = 0;

    int i = 1;
    for (int j = 1; j < distribution_len; j++) {
        if (i < positions_len && j == positions[i]) {
            representation[j] = representation[j - 1] + 1;
            round[j]          = j;
            i++;
        } else {
            representation[j] = representation[j - 1];
            round[j]          = round[j - 1];
        }
    }

    free(pre_non_zeros_count);
    free(post_non_zeros_count);

    *_positions     = positions;
    *_positions_len = positions_len;
}

static void write_positions(
    struct bits_buffer *buf,
    const int          *positions,
    int                 positions_len
) {
    java_bits_append(buf, positions_len, 5);
    for (int i = 0; i < positions_len; i++) {
        java_bits_append(buf, positions[i], 6);
    }
}

/* End of post office solver */

struct decompressor
{
    uint64_t prev_value;
    uint8_t  prev_leading_zeros;
    uint8_t  prev_trailing_zeros;
    uint8_t  last_beta_star;
    bool     is_first_value;

    int     *lead_positions;
    int      lead_positions_len;
    int     *trail_positions;
    int      trail_positions_len;
    int      leading_bits_per_value;
    int      trailing_bits_per_value;

    bool         is_first_block;
    struct node *huffman_root;
    int          frequency[17];
};

static uint64_t erase(
    struct selfstar_encoder *comp,
    struct bits_buffer *buf,
    double v
);

static uint64_t erase_first_block(
    struct selfstar_encoder *comp,
    struct bits_buffer *buf,
    double v
);

static uint64_t erase_huffman(
    struct selfstar_encoder *comp,
    struct bits_buffer *buf,
    double v
);

// Restore the erased bits from `v_erased_bits` and return the original value.
static double restore(uint64_t v_erased_bits, int beta_star);


/// Initialize the compressor.
static void compressor_init(struct selfstar_encoder *comp);

// Clean up the compressor, free any allocated memory.
static void compressor_cleanup(struct selfstar_encoder *comp);

/// Initialize the decompressor.
static void decompressor_init(struct decompressor *decomp);

/// Clean up the decompressor, free any allocated memory.
static void decompressor_cleanup(struct decompressor *decomp);

// Compress `value` with XOR compression and write to `buf`.
static void xor_compress(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf,
    uint64_t            value
);

// Restore the value before applying XOR compression.
static uint64_t xor_restore(
    struct decompressor *decomp,
    struct bits_buffer  *buf
);

static void compressor_close(struct selfstar_encoder *comp, struct bits_buffer *buf);

static void compressor_refresh(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf
);

static void decompressor_refresh(
    struct decompressor *decomp,
    struct bits_buffer  *buf
);

static size_t compressed_size_in_block(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf
);

#ifndef FDEC_EXTERNAL_FLASH
void (*compress)(struct bits_buffer *buf, double *data, size_t length) = selfstar_compress;

void (*decompress)(struct bits_buffer *buf, double *data, size_t length) = selfstar_decompress;
#endif

#ifdef DEBUG

struct stats {
    size_t num_elems;
    size_t compressed_size_bits;
    size_t time_us;
    size_t time_us_decompress;
} stats = {0};

// Metadata table for struct stats fields
// This table must be kept in sync with struct stats definition in elf.h
static const char* stats_field_names[] = {
    "num_elems",
    "compressed_size_bits",
    "time_us",
    "time_us_decompress"
};

    // Number of fields in struct stats
    #define STATS_FIELD_COUNT \
        (sizeof(stats_field_names) / sizeof(stats_field_names[0]))

size_t stats_get_field_count(void)
{
    return STATS_FIELD_COUNT;
}

const char* stats_get_field_name(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }
    return stats_field_names[index];
}

size_t* stats_get_field_value_ptr(size_t index)
{
    if (index >= STATS_FIELD_COUNT) {
        return NULL;
    }

    // Return pointer to the corresponding field
    // This must match the order in stats_field_names
    size_t* fields[] = {
        &stats.num_elems,
        &stats.compressed_size_bits,
        &stats.time_us,
        &stats.time_us_decompress
    };

    return fields[index];
}

    // Comment to print debug information
    #undef DEBUG_PRINT
    #define DEBUG_PRINT(fmt, ...)  do {} while (0)

#endif  // DEBUG

static const uint8_t leading_repr_init[64] = {
    0,  0,  0,  0,  0,  0,  0,  0,  1,  1,  1,  1,  2,  2,  2,  2,
    3,  3,  4,  4,  5,  5,  6,  6,  7,  7,  7,  7,  7,  7,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
};

static const uint8_t leading_round_init[64] = {
    0,  0,  0,  0,  0,  0,  0,  0,  8,  8,  8,  8,  12, 12, 12, 12,
    16, 16, 18, 18, 20, 20, 22, 22, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
    24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24, 24,
};

static const uint8_t trailing_repr_init[64] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  1,  1,  1,  1,  1,  1,  2,  2,  2,  2,
    3,  3,  3,  3,  4,  4,  4,  4,  5,  5,  6,  6,  6,  6,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
};

static const uint8_t trailing_round_init[64] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
    0,  0,  0,  0,  0,  0,  22, 22, 22, 22, 22, 22, 28, 28, 28, 28,
    32, 32, 32, 32, 36, 36, 36, 36, 40, 40, 42, 42, 42, 42, 46, 46,
    46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46,
};

static const int lead_positions_init[]  = {0, 8, 12, 16, 18, 20, 22, 24};
static const int trail_positions_init[] = {0, 22, 28, 32, 36, 40, 42, 46};


extern double data_source[32 * 1024 * 1024];

void selfstar_init(struct selfstar_encoder *comp)
{
    compressor_init(comp);
}

static inline void append_value(struct selfstar_encoder *comp, struct bits_buffer *buf, double value)
{
    STAT(num_elems, 1);

    double v = value;
    uint64_t v_erased = erase(comp, buf, v);

    xor_compress(comp, buf, v_erased);
    buffer_commit(buf);
    comp->curr_num_values_in_block++;
    if (comp->curr_num_values_in_block == 1000) {
        compressor_close(comp, buf);
        compressor_refresh(comp, buf);
    }
}

void selfstar_append(struct selfstar_encoder *comp, struct bits_buffer *buf, double value)
{
    append_value(comp, buf, value);
}

void selfstar_finish(struct selfstar_encoder *comp, struct bits_buffer *buf)
{
    if (comp->curr_num_values_in_block)
        compressor_close(comp, buf);
    compressor_cleanup(comp);
    STAT(compressed_size_bits, buf->flash_cursor);
}

void selfstar_compress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif
    struct selfstar_encoder comp;
    selfstar_init(&comp);
    for (size_t i = 0; i < length; i++)
        append_value(&comp, buf, data[i]);
    selfstar_finish(&comp, buf);

#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tock) != 0) {
        perror("clock_gettime end");
        exit(1);
    }

    STAT(
        time_us,
        (size_t) ((tock.tv_sec - tick.tv_sec) * 1e6
                  + (tock.tv_nsec - tick.tv_nsec) / 1e3)
    );
#endif
}

void selfstar_decompress(struct bits_buffer *buf, double *data, size_t length)
{
#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    struct timespec tick, tock;

    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tick) != 0) {
        perror("clock_gettime start");
        exit(1);
    }
#endif
    struct decompressor decomp;
    decompressor_init(&decomp);

    for (size_t i = 0; i < length; i++) {
        double v;
        if (decomp.is_first_block) {
            if ((java_bits_read(buf, 1) & 0x1) == 0) {
                // Case 0
                v = restore(xor_restore(&decomp, buf), decomp.last_beta_star);
                decomp.frequency[decomp.last_beta_star]++;
            }
            else if ((java_bits_read(buf, 1) & 0x1) == 0) {
                // Case 10
                v = bit_cast_u64_to_double(xor_restore(&decomp, buf));
                decomp.frequency[16]++;
            }
            else {
                // Case 11
                decomp.last_beta_star = java_bits_read(buf, 4) & 0xf;
                v = restore(xor_restore(&decomp, buf), decomp.last_beta_star);
                decomp.frequency[decomp.last_beta_star]++;
            }
        } else {
            struct node *current = decomp.huffman_root;
            while (true) {
                current = current->children[java_bits_read(buf, 1) & 0x1];
                if (current->data >= 0) {
                    if (current->data != 16) {
                        decomp.last_beta_star = current->data;
                        v = restore(xor_restore(&decomp, buf), decomp.last_beta_star);
                        decomp.frequency[decomp.last_beta_star]++;
                    } else {
                        v = bit_cast_u64_to_double(xor_restore(&decomp, buf));
                        decomp.frequency[16]++;
                    }
                    break;
                }
            }
        }
        data[i] = v;

        if (i % 1000 == 999) {
            if (decomp.is_first_block) {
                (void) java_bits_read(buf, 2);  // Case 10.
            } else {
                struct node *symbol = decomp.huffman_root;
                while (symbol->data < 0)
                    symbol = symbol->children[java_bits_read(buf, 1)];
            }
            (void) xor_restore(&decomp, buf);  // End marker.
            (void) java_bits_read(buf, (8 - buf->buf_pos % 8) % 8);

            struct selfstar_code huffman_code[17];
            get_huffman_codes(huffman_code, decomp.frequency);
            destroy_huffman_tree(decomp.huffman_root);
            decomp.huffman_root = build_huffman_tree(huffman_code);

            memset(decomp.frequency, 0, sizeof(decomp.frequency));

            decompressor_refresh(&decomp, buf);
        }
    }
    decompressor_cleanup(&decomp);

#if defined(DEBUG) && defined(_POSIX_C_SOURCE)
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tock) != 0) {
        perror("clock_gettime end");
        exit(1);
    }

    STAT(
        time_us_decompress,
        (size_t) ((tock.tv_sec - tick.tv_sec) * 1e6
                  + (tock.tv_nsec - tick.tv_nsec) / 1e3)
    );
#endif
}

static inline uint64_t erase(
    struct selfstar_encoder *comp,
    struct bits_buffer *buf,
    double v
) {
    if (comp->is_first_block) {
        return erase_first_block(comp, buf, v);
    } else {
        return erase_huffman(comp, buf, v);
    }
}

static uint64_t erase_first_block(
    struct selfstar_encoder *comp,
    struct bits_buffer *buf,
    double v
) {
    uint64_t v_erased;
    uint64_t v_bits = bit_cast_double_to_u64(v);

    if (v == 0.0 || isinf(v)) {
        // Case 10: zero or infinity
        java_bits_append(buf, 0x2, 2);
        v_erased = v_bits;
        comp->frequency[16]++;
    }
    else if (isnan(v)) {
        // Case 10: NaN
        java_bits_append(buf, 0x2, 2);
        v_erased = v_bits & UINT64_C(0xfff8000000000000);
        comp->frequency[16]++;
    }
    else {
        int alpha, beta_star;
        elf_alpha_beta(v, comp->last_beta_star, 18, &alpha, &beta_star);

        int e                 = v_bits >> 52 & 0x7FF;
        int num_erased_bits = 52 - (elf_falpha(alpha) + e - 1023);
        uint64_t mask = UINT64_MAX << (num_erased_bits & 63);
        uint64_t delta = (~mask) & v_bits;
        if (beta_star <= 16 && delta != 0 && num_erased_bits > 4) {
            // Case: erasure
            if (beta_star == comp->last_beta_star) {
                // Case 0: beta star unchanged
                java_bits_append(buf, 0x0, 1);
            } else {
                // Case 11: beta star changed
                java_bits_append(buf, 0x3, 2);
                java_bits_append(buf, beta_star, 4);
                comp->last_beta_star = beta_star;
            }
            v_erased = v_bits & mask;
            comp->frequency[beta_star]++;
        }
        else {
            // Case 10: no erasure
            java_bits_append(buf, 0x2, 2);
            v_erased = v_bits;
            comp->frequency[16]++;
        }
    }

    return v_erased;
}

static uint64_t erase_huffman(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf,
    double              v
) {
    uint64_t v_erased;
    uint64_t v_bits = bit_cast_double_to_u64(v);

    if (v == 0.0 || isinf(v)) {
        // Case 10: zero or infinity
        java_bits_append(buf, comp->huffman_code[16].code, comp->huffman_code[16].length);
        v_erased = v_bits;
        comp->frequency[16]++;
    }
    else if (isnan(v)) {
        // Case 10: NaN
        java_bits_append(buf, comp->huffman_code[16].code, comp->huffman_code[16].length);
        v_erased = 0x7FF8000000000000;
        comp->frequency[16]++;
    }
    else {
        int alpha, beta_star;
        elf_alpha_beta(v, comp->last_beta_star, 18, &alpha, &beta_star);

        int e                 = v_bits >> 52 & 0x7FF;
        int num_erased_bits = 52 - (elf_falpha(alpha) + e - 1023);
        uint64_t mask = UINT64_MAX << (num_erased_bits & 63);
        uint64_t delta = (~mask) & v_bits;
        if (beta_star <= 16 && delta != 0 && num_erased_bits > 4) {
            // Case: erasure
            java_bits_append(buf, comp->huffman_code[beta_star].code, comp->huffman_code[beta_star].length);
            comp->last_beta_star = beta_star;
            v_erased = v_bits & mask;
            comp->frequency[beta_star]++;
        } else {
            // Case: no erasure
            java_bits_append(buf, comp->huffman_code[16].code, comp->huffman_code[16].length);
            v_erased = v_bits;
            comp->frequency[16]++;
        }
    }

    return v_erased;
}

static double restore(uint64_t v_erased_bits, int beta_star)
{
    return elf_restore_decimal(v_erased_bits, beta_star);
}

static void compressor_init(struct selfstar_encoder *comp)
{
    comp->prev_value          = 0;
    comp->prev_leading_zeros  = UINT8_MAX;
    comp->prev_trailing_zeros = UINT8_MAX;
    comp->last_beta_star      = UINT8_MAX;
    comp->is_first_value      = true;

    comp->lead_positions = (int *) malloc(sizeof(lead_positions_init));
    comp->trail_positions = (int *) malloc(sizeof(trail_positions_init));
    memcpy(comp->lead_positions, lead_positions_init, sizeof(lead_positions_init));
    memcpy(comp->trail_positions, trail_positions_init, sizeof(trail_positions_init));
    comp->lead_positions_len = sizeof(lead_positions_init) / sizeof(lead_positions_init[0]);
    comp->trail_positions_len = sizeof(trail_positions_init) / sizeof(trail_positions_init[0]);

    memset(comp->lead_distribution, 0, sizeof(comp->lead_distribution));
    memset(comp->trail_distribution, 0, sizeof(comp->trail_distribution));

    comp->update_positions        = false;
    comp->write_positions         = false;
    comp->leading_bits_per_value  = 3;
    comp->trailing_bits_per_value = 3;

    comp->is_first_block = true;
    memset(comp->huffman_code, 0, sizeof(comp->huffman_code));
    memset(comp->frequency, 0, sizeof(comp->frequency));

    comp->curr_compressed_block_start_pos_bits = 0;
    comp->curr_num_values_in_block             = 0;
    comp->prev_compression_ratio               = 0.0;

    memcpy(comp->leading_repr, leading_repr_init, sizeof(leading_repr_init));
    memcpy(comp->leading_round, leading_round_init, sizeof(leading_round_init));
    memcpy(comp->trailing_repr, trailing_repr_init, sizeof(trailing_repr_init));
    memcpy(comp->trailing_round, trailing_round_init, sizeof(trailing_round_init));
}

static void compressor_cleanup(struct selfstar_encoder *comp)
{
    free(comp->lead_positions);
    free(comp->trail_positions);
}

static void decompressor_init(struct decompressor *decomp)
{
    decomp->prev_value          = 0;
    decomp->prev_leading_zeros  = UINT8_MAX;
    decomp->prev_trailing_zeros = UINT8_MAX;
    decomp->last_beta_star      = UINT8_MAX;
    decomp->is_first_value      = true;

    decomp->lead_positions = (int *) malloc(sizeof(lead_positions_init));
    decomp->trail_positions = (int *) malloc(sizeof(trail_positions_init));
    memcpy(decomp->lead_positions, lead_positions_init, sizeof(lead_positions_init));
    memcpy(decomp->trail_positions, trail_positions_init, sizeof(trail_positions_init));
    decomp->lead_positions_len = sizeof(lead_positions_init) / sizeof(lead_positions_init[0]);
    decomp->trail_positions_len = sizeof(trail_positions_init) / sizeof(trail_positions_init[0]);

    decomp->leading_bits_per_value  = 3;
    decomp->trailing_bits_per_value = 3;

    decomp->is_first_block = true;
    decomp->huffman_root   = NULL;
    memset(decomp->frequency, 0, sizeof(decomp->frequency));
}

static void decompressor_cleanup(struct decompressor *decomp)
{
    free(decomp->lead_positions);
    free(decomp->trail_positions);
    destroy_huffman_tree(decomp->huffman_root);
}

static void xor_compress(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf,
    uint64_t value
) {
    if (comp->is_first_value) {
        if (comp->write_positions) {
            java_bits_append(buf, 0x1, 1);
            write_positions(buf, comp->lead_positions, comp->lead_positions_len);
            write_positions(buf, comp->trail_positions, comp->trail_positions_len);
        } else {
            java_bits_append(buf, 0x0, 1);
        }

        uint8_t num_trailing = value ? trailing_zeros_u64(value) : 64;
        java_bits_append(buf, num_trailing, 7);
        if (num_trailing < 63) {
            java_bits_append(buf, value >> (num_trailing + 1), 63 - num_trailing);
        }
        comp->prev_value     = value;
        comp->is_first_value = false;
        return;
    }

    uint64_t xor = value ^ comp->prev_value;

    if (xor == 0) {
        // Case 01: no change
        java_bits_append(buf, 0x1, 2);
    }
    else {
        comp->prev_value = value;

        uint8_t num_leading  = comp->leading_round[leading_zeros_u64(xor)];
        uint8_t num_trailing = comp->trailing_round[trailing_zeros_u64(xor)];
        comp->lead_distribution[leading_zeros_u64(xor)]++;
        comp->trail_distribution[trailing_zeros_u64(xor)]++;

        if (num_leading >= comp->prev_leading_zeros
                && num_trailing >= comp->prev_trailing_zeros
                && (num_leading - comp->prev_leading_zeros)
                       + (num_trailing - comp->prev_trailing_zeros)
                   < 1 + comp->leading_bits_per_value
                       + comp->trailing_bits_per_value
        ) {
            // Case 1
            int num_center = 64 - comp->prev_leading_zeros - comp->prev_trailing_zeros;
            uint64_t center_bits =
                comp->prev_trailing_zeros == 64 ? 0 : xor >> comp->prev_trailing_zeros;
            java_bits_append(buf, 0x1, 1);
            java_bits_append(buf, center_bits, num_center);
        } else {
            // Case 00
            comp->prev_leading_zeros  = num_leading;
            comp->prev_trailing_zeros = num_trailing;

            java_bits_append(buf, 0x0, 2);
            java_bits_append(buf, comp->leading_repr[num_leading], comp->leading_bits_per_value);
            java_bits_append(buf, comp->trailing_repr[num_trailing], comp->trailing_bits_per_value);

            int      num_center = 64 - num_leading - num_trailing;
            uint64_t stored_center_bits =
                num_trailing == 64 ? 0 : xor >> num_trailing;
            java_bits_append(buf, stored_center_bits, num_center);
        }
    }
}

static uint64_t xor_restore(
    struct decompressor *decomp,
    struct bits_buffer  *buf
) {
    if (decomp->is_first_value) {
        if ((java_bits_read(buf, 1) & 0x1) == 1) {
            int leading_positions_len = java_bits_read(buf, 5) & 0x1f;
            if (leading_positions_len == 0) {
                leading_positions_len = 32;
            }
            decomp->leading_bits_per_value =
                position_length_2_bits[leading_positions_len];
            free(decomp->lead_positions);
            decomp->lead_positions =
                (int *) malloc(leading_positions_len * sizeof(int));
            decomp->lead_positions_len = leading_positions_len;
            for (int i = 0; i < leading_positions_len; i++) {
                decomp->lead_positions[i] = java_bits_read(buf, 6) & 0x3f;
            }

            int trailing_positions_len = java_bits_read(buf, 5) & 0x1f;
            if (trailing_positions_len == 0) {
                trailing_positions_len = 32;
            }
            decomp->trailing_bits_per_value =
                position_length_2_bits[trailing_positions_len];
            free(decomp->trail_positions);
            decomp->trail_positions =
                (int *) malloc(trailing_positions_len * sizeof(int));
            decomp->trail_positions_len = trailing_positions_len;
            for (int i = 0; i < trailing_positions_len; i++) {
                decomp->trail_positions[i] = java_bits_read(buf, 6) & 0x3f;
            }
        }

        uint8_t  num_trailing = java_bits_read(buf, 7) & 0x7f;
        uint64_t value;
        if (num_trailing < 64) {
            value = (((java_bits_read(buf, 63 - num_trailing) & ((1ULL << (63 - num_trailing)) - 1)) << 1) + 1)
                 << num_trailing;
        } else {
            value = 0;
        }
        decomp->prev_value = value;
        decomp->is_first_value = false;
        return value;
    }

    uint64_t xor = 0;
    if ((java_bits_read(buf, 1) & 0x1) == 1) {
        // Case 1
        int num_center = 64 - decomp->prev_leading_zeros - decomp->prev_trailing_zeros;
        uint64_t center_bits =
            java_bits_read(buf, num_center)
            & (num_center == 0 ? 0 : (uint64_t) UINT64_MAX >> (64 - num_center));
        xor = decomp->prev_trailing_zeros == 64
                ? 0
                : center_bits << decomp->prev_trailing_zeros;
    } else if ((java_bits_read(buf, 1) & 0x1) == 0) {
        // Case 00
        uint8_t num_leading_encode  = java_bits_read(buf, decomp->leading_bits_per_value) & ((1 << decomp->leading_bits_per_value) - 1);
        uint8_t num_trailing_encode = java_bits_read(buf, decomp->trailing_bits_per_value) & ((1 << decomp->trailing_bits_per_value) - 1);
        uint8_t num_leading  = decomp->lead_positions[num_leading_encode];
        uint8_t num_trailing = decomp->trail_positions[num_trailing_encode];
        DEBUG_ASSERT(num_leading == decomp->lead_positions[num_leading_encode]);
        DEBUG_ASSERT(num_trailing == decomp->trail_positions[num_trailing_encode]);
        decomp->prev_leading_zeros  = num_leading;
        decomp->prev_trailing_zeros = num_trailing;

        int num_center = 64 - num_leading - num_trailing;
        uint64_t center_bits =
            java_bits_read(buf, num_center)
            & (num_center == 0 ? 0 : (uint64_t) UINT64_MAX >> (64 - num_center));
        xor = num_trailing == 64 ? 0 : center_bits << num_trailing;
    }

    uint64_t value     = decomp->prev_value ^ xor;
    decomp->prev_value = value;
    return value;
}

static void compressor_close(struct selfstar_encoder *comp, struct bits_buffer *buf) {
    double compression_ratio = compressed_size_in_block(comp, buf)
                             / (comp->curr_num_values_in_block * 64.0);
    if (comp->prev_compression_ratio < compression_ratio) {
        comp->update_positions = true;
    }
    comp->prev_compression_ratio = compression_ratio;

    if (comp->is_first_block) {
        java_bits_append(buf, 2, 2);
        comp->is_first_block = false;
    } else {
        java_bits_append(buf, comp->huffman_code[16].code, comp->huffman_code[16].length);
    }
    get_huffman_codes(comp->huffman_code, comp->frequency);
    memset(comp->frequency, 0, sizeof(comp->frequency));

    xor_compress(comp, buf, UINT64_C(0x7ff8000000000000));
    java_bits_finish(buf);
    if (comp->update_positions) {
        free(comp->lead_positions);
        init_round_and_representation(
            comp->lead_distribution,
            64,
            comp->leading_repr,
            comp->leading_round,
            &comp->lead_positions,
            &comp->lead_positions_len
        );
        comp->leading_bits_per_value = position_length_2_bits[comp->lead_positions_len];

        free(comp->trail_positions);
        init_round_and_representation(
            comp->trail_distribution,
            64,
            comp->trailing_repr,
            comp->trailing_round,
            &comp->trail_positions,
            &comp->trail_positions_len
        );
        comp->trailing_bits_per_value = position_length_2_bits[comp->trail_positions_len];
    }
    comp->write_positions = comp->update_positions;
}

static void compressor_refresh(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf
) {
    comp->curr_compressed_block_start_pos_bits = buf->flash_cursor;
    comp->curr_num_values_in_block = 0;
    comp->last_beta_star = UINT8_MAX;

    comp->is_first_value = true;
    comp->update_positions = false;
    memset(comp->lead_distribution, 0, sizeof(comp->lead_distribution));
    memset(comp->trail_distribution, 0, sizeof(comp->trail_distribution));
}

static void decompressor_refresh(
    struct decompressor *decomp,
    struct bits_buffer  *buf
) {
    decomp->last_beta_star = UINT8_MAX;
    decomp->is_first_block = false;

    decomp->is_first_value = true;
}

static size_t compressed_size_in_block(
    struct selfstar_encoder  *comp,
    struct bits_buffer *buf
) {
    return buf->flash_cursor - comp->curr_compressed_block_start_pos_bits;
}
