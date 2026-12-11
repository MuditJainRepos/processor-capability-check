#ifndef VEC_LIB_H
#define VEC_LIB_H

#include <stddef.h>

/*
 * Example "optimized library" whose hot kernel is selected ONCE,
 * at first use, from the detected processor capability -- the same
 * idea as glibc's IFUNC resolvers (memcpy etc.) and as ld.so
 * picking libfoo.so out of a glibc-hwcaps subdirectory
 * (x86-64-v2/ x86-64-v3/ x86-64-v4/), but done in-process so it
 * also works on Android/Bionic, which has no glibc-hwcaps.
 *
 * vec_dot_f32() has several implementations compiled into one
 * binary; the variant that matches this CPU is cached and called
 * directly afterwards (no per-call branch, no feature check in
 * the hot loop).
 */

float vec_dot_f32_scalar(const float *a, const float *b, size_t n);
float vec_dot_f32(const float *a, const float *b, size_t n);

/* Variant actually selected, e.g. "scalar", "neon", "sse", "avx2+fma". */
const char *vec_lib_active_variant(void);

#endif /* VEC_LIB_H */
