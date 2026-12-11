#define _POSIX_C_SOURCE 200809L /* clock_gettime/CLOCK_MONOTONIC under -std=c11 */
#include "cpu_level.h"
#include "vec_lib.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(void)
{
    cpu_info_t cpu;
    cpu_detect(&cpu);
    printf("=== processor capability check ===\n");
    cpu_print(&cpu);
    printf("\n=== library optimization based on that check ===\n");
    printf("vec_dot_f32 variant selected: %s\n", vec_lib_active_variant());

    const size_t n = 1u << 20; /* 1M floats */
    float *a = malloc(n * sizeof(float));
    float *b = malloc(n * sizeof(float));
    if (!a || !b) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    for (size_t i = 0; i < n; i++) {
        a[i] = 1.0f + (float)(i % 97) * 0.01f;
        b[i] = 2.0f - (float)(i % 89) * 0.01f;
    }

    float ref = vec_dot_f32_scalar(a, b, n);
    float got = vec_dot_f32(a, b, n);
    double rel = fabs((double)got - (double)ref) / (fabs((double)ref) + 1.0);
    printf("dot(scalar)=%.3f  dot(selected)=%.3f  rel. diff=%.2e\n",
           (double)ref, (double)got, rel);
    if (rel > 1e-3) {
        fprintf(stderr, "FAIL: optimized variant disagrees with scalar\n");
        free(a);
        free(b);
        return 1;
    }

    const int reps = 100;
    volatile float sink = 0.0f;

    double t0 = now_ms();
    for (int r = 0; r < reps; r++)
        sink += vec_dot_f32_scalar(a, b, n);
    double t_scalar = now_ms() - t0;

    t0 = now_ms();
    for (int r = 0; r < reps; r++)
        sink += vec_dot_f32(a, b, n);
    double t_opt = now_ms() - t0;

    printf("benchmark (%d reps x %zu floats): scalar=%.1f ms  %s=%.1f ms  "
           "speedup=%.2fx  (sink=%g)\n",
           reps, n, t_scalar, vec_lib_active_variant(), t_opt,
           t_scalar / t_opt, (double)sink);

    free(a);
    free(b);
    printf("\nOK: classification and dispatched variant agree with scalar.\n");
    return 0;
}
