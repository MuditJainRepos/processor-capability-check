#include "vec_lib.h"
#include "cpu_level.h"

#include <pthread.h>
#include <stddef.h>

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#elif defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

float vec_dot_f32_scalar(const float *a, const float *b, size_t n)
{
    float s = 0.0f;
#if defined(__clang__)
#pragma clang loop vectorize(disable) interleave(disable)
#endif
    for (size_t i = 0; i < n; i++)
        s += a[i] * b[i];
    return s;
}

#if defined(__aarch64__) && defined(__ARM_NEON)
static float dot_neon(const float *a, const float *b, size_t n)
{
    float32x4_t acc = vdupq_n_f32(0.0f);
    size_t i = 0;
    for (; i + 4 <= n; i += 4)
        acc = vmlaq_f32(acc, vld1q_f32(a + i), vld1q_f32(b + i));
    float s = vaddvq_f32(acc);
    for (; i < n; i++)
        s += a[i] * b[i];
    return s;
}
#endif

#if defined(__x86_64__) || defined(__i386__)
/* Compiled for the baseline, but each clone below is only *called*
   after cpu_detect() proved the instructions exist (and, for AVX,
   that the OS preserves YMM/ZMM state). On an x86 host build with
   plain `make` this plays the role of __attribute__((target_clones))
   / a glibc IFUNC resolver. */
__attribute__((target("sse4.1")))
static float dot_sse(const float *a, const float *b, size_t n)
{
    __m128 acc = _mm_setzero_ps();
    size_t i = 0;
    for (; i + 4 <= n; i += 4)
        acc = _mm_add_ps(acc, _mm_mul_ps(_mm_loadu_ps(a + i),
                                         _mm_loadu_ps(b + i)));
    __m128 shuf = _mm_movehl_ps(acc, acc);
    __m128 sums = _mm_add_ps(acc, shuf);
    shuf = _mm_shuffle_ps(sums, sums, 1);
    sums = _mm_add_ss(sums, shuf);
    float s = _mm_cvtss_f32(sums);
    for (; i < n; i++)
        s += a[i] * b[i];
    return s;
}

__attribute__((target("avx2,fma")))
static float dot_avx2(const float *a, const float *b, size_t n)
{
    __m256 acc = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
        acc = _mm256_fmadd_ps(_mm256_loadu_ps(a + i),
                              _mm256_loadu_ps(b + i), acc);
    __m128 lo = _mm256_castps256_ps128(acc);
    __m128 hi = _mm256_extractf128_ps(acc, 1);
    __m128 sum128 = _mm_add_ps(lo, hi);
    __m128 shuf = _mm_movehl_ps(sum128, sum128);
    __m128 sums = _mm_add_ps(sum128, shuf);
    shuf = _mm_shuffle_ps(sums, sums, 1);
    sums = _mm_add_ss(sums, shuf);
    float s = _mm_cvtss_f32(sums);
    for (; i < n; i += 4) {
        /* scalar tail, kept simple and correct for any n */
        if (i < n) s += a[i]    * b[i];
        if (i + 1 < n) s += a[i+1] * b[i+1];
        if (i + 2 < n) s += a[i+2] * b[i+2];
        if (i + 3 < n) s += a[i+3] * b[i+3];
    }
    return s;
}
#endif /* x86 */

typedef float (*dot_fn)(const float *, const float *, size_t);

static dot_fn active_fn = vec_dot_f32_scalar;
static const char *active_variant = "scalar";
static pthread_once_t once = PTHREAD_ONCE_INIT;

static void vec_lib_init(void)
{
    cpu_info_t cpu;
    cpu_detect(&cpu);

#if defined(__aarch64__) && defined(__ARM_NEON)
    if (cpu.aarch64_neon) {
        active_fn = dot_neon;
        active_variant = "neon (ASIMD)";
        return;
    }
#elif defined(__x86_64__)
    if (cpu.x86_level >= 3) {
        active_fn = dot_avx2;
        active_variant = "avx2+fma";
    } else if ((cpu.x86_flags & X86F_SSE) && (cpu.x86_flags & X86F_SSE2)) {
        active_fn = dot_sse;
        active_variant = "sse";
    }
#endif
}

float vec_dot_f32(const float *a, const float *b, size_t n)
{
    pthread_once(&once, vec_lib_init);
    return active_fn(a, b, n);
}

const char *vec_lib_active_variant(void)
{
    pthread_once(&once, vec_lib_init);
    return active_variant;
}
