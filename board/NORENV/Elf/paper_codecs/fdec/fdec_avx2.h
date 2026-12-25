#ifndef FDEC_AVX2_H
#define FDEC_AVX2_H

#if !defined(FDEC_SCALAR_ONLY) && defined(__x86_64__) && defined(__GNUC__)
#include <immintrin.h>
#include <stdint.h>
#define HAVE_AVX2_KERNEL 1
#define AVX2 __attribute__((target("avx2")))

static AVX2 inline __m256i fdec_prefix_sum(__m256i values)
{
    __m256i previous = _mm256_permute4x64_epi64(values, _MM_SHUFFLE(2, 1, 0, 0));
    values = _mm256_add_epi64(values, _mm256_blend_epi32(previous, _mm256_setzero_si256(), 0x03));
    previous = _mm256_permute4x64_epi64(values, _MM_SHUFFLE(1, 0, 0, 0));
    return _mm256_add_epi64(values, _mm256_blend_epi32(previous, _mm256_setzero_si256(), 0x0f));
}

static AVX2 inline __m256d fdec_mantissa_to_double(__m256i values)
{
    /* The offset and subtraction are exact for abs(mantissa) <= 10^15. */
    __m256i bias_bits = _mm256_set1_epi64x(INT64_C(0x4338000000000000));
    return _mm256_sub_pd(_mm256_castsi256_pd(_mm256_add_epi64(values, bias_bits)),
                         _mm256_castsi256_pd(bias_bits));
}
#endif

#endif
