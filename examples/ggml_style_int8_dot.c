/*
 * ggml-style int8 dot product (the inner loop of quantized matmul,
 * ggml_vec_dot_q8_0 / q4_0 etc.), compiled two ways:
 *
 *   baseline:  -march=armv8-a                  (NEON only)
 *   dotprod:   -march=armv8.2-a+dotprod        (adds SDOT/UDOT)
 *
 * Same source file; the __ARM_FEATURE_DOTPROD macro (defined by the
 * compiler only for the second build) selects the kernel -- exactly
 * how ggml-cpu/arch/arm/quants.c chooses its vec_dot implementations
 * per ggml-cpu variant. On this machine (SM8250) the installed
 * libggml-cpu.so has ggml_cpu_has_dotprod() == 0 baked in, so the
 * baseline path above is what llama.cpp currently runs.
 */
#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int32_t dot_scalar(const int8_t *a, const int8_t *b, size_t n)
{
    int32_t s = 0;
    for (size_t i = 0; i < n; i++)
        s += (int32_t)a[i] * (int32_t)b[i];
    return s;
}

static int32_t dot_kernel(const int8_t *a, const int8_t *b, size_t n)
{
    int32x4_t acc = vdupq_n_s32(0);
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        int8x16_t av = vld1q_s8(a + i);
        int8x16_t bv = vld1q_s8(b + i);
#if defined(__ARM_FEATURE_DOTPROD)
        acc = vdotq_s32(acc, av, bv); /* one SDOT per 16 MACs */
#else
        int16x8_t plo = vmull_s8(vget_low_s8(av), vget_low_s8(bv));
        int16x8_t phi = vmull_high_s8(av, bv);
        acc = vaddq_s32(acc, vmovl_s16(vget_low_s16(plo)));
        acc = vaddq_s32(acc, vmovl_s16(vget_high_s16(plo)));
        acc = vaddq_s32(acc, vmovl_s16(vget_low_s16(phi)));
        acc = vaddq_s32(acc, vmovl_s16(vget_high_s16(phi)));
#endif
    }
    int32_t s = vaddvq_s32(acc);
    for (; i < n; i++)
        s += (int32_t)a[i] * (int32_t)b[i];
    return s;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void)
{
#if defined(__ARM_FEATURE_DOTPROD)
    const char *variant = "dotprod (armv8.2-a+dotprod, SDOT)";
#else
    const char *variant = "baseline NEON (armv8-a, widening mul)";
#endif
    const size_t n = 1u << 20;
    int8_t *a = malloc(n), *b = malloc(n);
    if (!a || !b)
        return 1;
    for (size_t i = 0; i < n; i++) {
        a[i] = (int8_t)((int)((i * 37u) % 17u) - 8);
        b[i] = (int8_t)((int)((i * 53u) % 15u) - 7);
    }
    int32_t ref = dot_scalar(a, b, n);
    int32_t got = dot_kernel(a, b, n);
    if (got != ref) {
        fprintf(stderr, "%s: FAIL got %d ref %d\n", variant, got, ref);
        return 1;
    }
    const int reps = 200;
    volatile int32_t sink = 0;
    double t0 = now_ms();
    for (int r = 0; r < reps; r++)
        sink += dot_kernel(a, b, n);
    double dt = now_ms() - t0;
    printf("%-38s %7.1f ms  (%d reps x %zu int8)  result=%d sink=%d\n",
           variant, dt, reps, n, got, (int)sink);
    free(a);
    free(b);
    return 0;
}
