#ifndef CPU_LEVEL_H
#define CPU_LEVEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Processor capability classification.
 *
 * x86-64: the four cumulative microarchitecture levels from the x86-64
 * psABI (2020, AMD/Intel/Red Hat/SUSE), plus the "v2+/v3+/v4+" proposal
 * from Daniel Lemire's blog post of 2026-12-09 ("The x86-64 levels do
 * not match the hardware", Hacker News item 50831660):
 *
 *   v1  baseline x86-64 (CMOV, CX8, FPU, FXSR, MMX, OSFXSR, SCE, SSE, SSE2)
 *   v2  + CMPXCHG16B, LAHF-SAHF, POPCNT, SSE3, SSSE3, SSE4.1, SSE4.2
 *   v3  + AVX, AVX2, BMI1, BMI2, F16C, FMA, LZCNT, MOVBE, OSXSAVE
 *   v4  + AVX512F, AVX512BW, AVX512CD, AVX512DQ, AVX512VL
 *   v2+ = v2 + PCLMULQDQ + AES   (roughly Intel Westmere, 2010)
 *   v3+ = v3 + PCLMULQDQ + AES   (roughly Intel Haswell, 2013)
 *   v4+ = v4 + VBMI, VBMI2, BITALG, VPOPCNTDQ, VNNI, IFMA, GFNI, VAES,
 *              VPCLMULQDQ, PCLMULQDQ, AES   (roughly Intel Ice Lake /
 *              AMD Zen 4+, i.e. AVX-512 where it is actually beneficial)
 *
 * The "+" levels are a proposal, not part of the psABI: glibc's
 * loader only knows the plain v2/v3/v4 directory names.  They are
 * reported separately so a library can require e.g. VBMI2 itself
 * (as simdjson's "icelake" kernel does) instead of trusting "-v4".
 *
 * AArch64 has no official v1..v4 ladder, so we report the raw Linux
 * HWCAP bits (getauxval(AT_HWCAP)) instead: ASIMD/NEON, AES, PMULL,
 * SHA1/2, CRC32, ASIMDDP (dot product), SVE, ...
 */

typedef enum {
    CPU_ARCH_UNKNOWN = 0,
    CPU_ARCH_X86_64,
    CPU_ARCH_AARCH64,
} cpu_arch_t;

/* Individual x86 features, stored in cpu_info_t.x86_flags. */
enum {
    X86F_CMOV     = 1ULL << 0,
    X86F_CX8      = 1ULL << 1,
    X86F_FPU      = 1ULL << 2,
    X86F_FXSR     = 1ULL << 3,
    X86F_MMX      = 1ULL << 4,
    X86F_OSFXSR   = 1ULL << 5,
    X86F_SCE      = 1ULL << 6,
    X86F_SSE      = 1ULL << 7,
    X86F_SSE2     = 1ULL << 8,
    X86F_CX16     = 1ULL << 9,
    X86F_LAHF     = 1ULL << 10,
    X86F_POPCNT   = 1ULL << 11,
    X86F_SSE3     = 1ULL << 12,
    X86F_SSSE3    = 1ULL << 13,
    X86F_SSE41    = 1ULL << 14,
    X86F_SSE42    = 1ULL << 15,
    X86F_AVX      = 1ULL << 16, /* CPUID bit AND OS preserves YMM (XCR0) */
    X86F_AVX2     = 1ULL << 17,
    X86F_BMI1     = 1ULL << 18,
    X86F_BMI2     = 1ULL << 19,
    X86F_FMA      = 1ULL << 20,
    X86F_F16C     = 1ULL << 21,
    X86F_LZCNT    = 1ULL << 22,
    X86F_MOVBE    = 1ULL << 23,
    X86F_OSXSAVE  = 1ULL << 24,
    X86F_AVX512F  = 1ULL << 25,
    X86F_AVX512BW = 1ULL << 26,
    X86F_AVX512CD = 1ULL << 27,
    X86F_AVX512DQ = 1ULL << 28,
    X86F_AVX512VL = 1ULL << 29, /* AVX512* bits below also require OS ZMM state */
    X86F_PCLMUL   = 1ULL << 30,
    X86F_AES      = 1ULL << 31,
    X86F_AVX512VBMI    = 1ULL << 32,
    X86F_AVX512VBMI2   = 1ULL << 33,
    X86F_AVX512BITALG  = 1ULL << 34,
    X86F_AVX512VPOPCNT = 1ULL << 35,
    X86F_AVX512VNNI    = 1ULL << 36,
    X86F_AVX512IFMA    = 1ULL << 37,
    X86F_GFNI          = 1ULL << 38,
    X86F_VAES          = 1ULL << 39,
    X86F_VPCLMUL       = 1ULL << 40,
};

typedef struct {
    cpu_arch_t arch;
    char arch_name[16];   /* "x86_64", "aarch64", or "unknown" */
    char brand[128];      /* CPUID brand string, or /proc/cpuinfo Hardware */

    /* x86-64 only (0 on other architectures / pre-v1 x86). */
    int x86_level;         /* highest satisfied psABI level: 0..4 */
    int x86_plus_level;    /* Lemire proposal: 0, 2, 3 or 4 (= that level +) */
    uint64_t x86_flags;    /* X86F_* bits actually usable by this process */

    /* AArch64 only. */
    uint64_t aarch64_hwcap; /* getauxval(AT_HWCAP), 0 if unavailable */
    bool aarch64_neon;      /* ASIMD */
    bool aarch64_aes;
    bool aarch64_pmull;
    bool aarch64_sha1;
    bool aarch64_sha2;
    bool aarch64_crc32;
    bool aarch64_dotprod;   /* FEAT_DotProd (HWCAP_ASIMDDP) */
    bool aarch64_sve;
} cpu_info_t;

void cpu_detect(cpu_info_t *info);

/* "x86-64-v3" etc.  Returns "unknown" for level <= 0. */
const char *cpu_x86_level_name(int level);

/*
 * glibc-hwcaps subdirectory ld.so would search for this CPU:
 *   "" , "x86-64-v2", "x86-64-v3" or "x86-64-v4"
 * (Standard levels only -- the loader does not know the "+" levels,
 * and Bionic/glibc on AArch64 has no such scheme, hence "" there.)
 */
const char *cpu_hwcaps_subdir(const cpu_info_t *info);

/* Suggested compiler flags, e.g. "-march=x86-64-v3 -mpclmul -maes". */
const char *cpu_recommended_march(const cpu_info_t *info, char *buf, size_t buflen);

void cpu_print(const cpu_info_t *info);

#endif /* CPU_LEVEL_H */
