#define _GNU_SOURCE
#include "cpu_level.h"

#include <stdio.h>
#include <string.h>

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#define HAVE_X86_CPUID 1
#endif

#if defined(__aarch64__)
#include <sys/auxv.h>
#if defined(__has_include) && __has_include(<asm/hwcap.h>)
#include <asm/hwcap.h>
#endif
/* Fallbacks if the platform header/source doesn't define them. */
#ifndef HWCAP_ASIMD
#define HWCAP_ASIMD    (1 << 1)
#define HWCAP_AES      (1 << 3)
#define HWCAP_PMULL    (1 << 4)
#define HWCAP_SHA1     (1 << 5)
#define HWCAP_SHA2     (1 << 6)
#define HWCAP_CRC32    (1 << 7)
#define HWCAP_ASIMDDP  (1 << 20) /* FEAT_DotProd */
#define HWCAP_SVE      (1 << 22)
#endif
#define HAVE_AARCH64_HWCAP 1
#endif

#ifndef HAVE_X86_CPUID /* only called on non-x86 paths in cpu_detect() */
static void set_brand_from_proc_cpuinfo(char *dst, size_t dstlen)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    char line[256];
    dst[0] = '\0';
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        /* Android: "Hardware\t: Qualcomm Technologies, Inc SM8250_AC";
           Linux desktops: "model name\t: ...". First match wins. */
        if (strncmp(line, "Hardware", 8) == 0 ||
            strncmp(line, "model name", 10) == 0) {
            const char *colon = strchr(line, ':');
            if (colon) {
                const char *v = colon + 1;
                while (*v == ' ' || *v == '\t')
                    v++;
                size_t n = strcspn(v, "\n\r");
                if (n >= dstlen)
                    n = dstlen - 1;
                memcpy(dst, v, n);
                dst[n] = '\0';
                break;
            }
        }
    }
    fclose(f);
}
#endif /* !HAVE_X86_CPUID */

#if HAVE_X86_CPUID
static uint64_t os_xcr0(void)
{
    uint32_t lo, hi;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    return ((uint64_t)hi << 32) | lo;
}

static void detect_x86(cpu_info_t *info)
{
    uint32_t eax = 0, ebx = 0, ecx = 0, edx = 0;
    uint32_t max_leaf = __get_cpuid_max(0, NULL);
    uint32_t leaf1_ecx = 0, leaf1_edx = 0;
    uint32_t leaf7_ebx = 0, leaf7_ecx = 0;
    uint32_t max_ext = __get_cpuid_max(0x80000000, NULL);
    uint32_t ext_ecx = 0;

    if (max_leaf >= 1) {
        __cpuid(1, eax, ebx, ecx, edx);
        leaf1_ecx = ecx;
        leaf1_edx = edx;
    }
    if (max_leaf >= 7) {
        __cpuid_count(7, 0, eax, ebx, ecx, edx);
        leaf7_ebx = ebx;
        leaf7_ecx = ecx;
    }
    if (max_ext >= 0x80000001) {
        __cpuid(0x80000001, eax, ebx, ecx, edx);
        ext_ecx = ecx;
    }

    /* Brand string (leaves 0x80000002..4). */
    if (max_ext >= 0x80000004) {
        char brand[49];
        uint32_t *p = (uint32_t *)brand;
        __cpuid(0x80000002, p[0], p[1], p[2], p[3]);
        __cpuid(0x80000003, p[4], p[5], p[6], p[7]);
        __cpuid(0x80000004, p[8], p[9], p[10], p[11]);
        brand[48] = '\0';
        snprintf(info->brand, sizeof(info->brand), "%s", brand);
    }

    /* Does the OS save/restore YMM (and ZMM/opmask) state? A CPUID bit
       alone is not enough: under an OS without XSAVE support, executing
       VEX/EVEX instructions faults. This mirrors glibc's own check. */
    bool osxsave = (leaf1_ecx & (1u << 27)) != 0;
    uint64_t xcr0 = 0;
    bool os_avx = false, os_avx512 = false;
    if (osxsave) {
        xcr0 = os_xcr0();
        os_avx = (xcr0 & 0x6) == 0x6;                    /* XMM+YMM */
        os_avx512 = os_avx && (xcr0 & 0xE0) == 0xE0;     /* +opmask/ZMM */
    }

    uint64_t f = 0;
    #define SET(bit, cond) do { if (cond) f |= (bit); } while (0)
    SET(X86F_FPU,     leaf1_edx & (1u << 0));
    SET(X86F_CX8,     leaf1_edx & (1u << 8));
    SET(X86F_CMOV,    leaf1_edx & (1u << 15));
    SET(X86F_MMX,     leaf1_edx & (1u << 23));
    SET(X86F_FXSR,    leaf1_edx & (1u << 24));
    SET(X86F_SSE,     leaf1_edx & (1u << 25));
    SET(X86F_SSE2,    leaf1_edx & (1u << 26));
    SET(X86F_OSFXSR,  leaf1_edx & (1u << 27));
    SET(X86F_SCE,     leaf1_edx & (1u << 11));
    SET(X86F_SSE3,    leaf1_ecx & (1u << 0));
    SET(X86F_PCLMUL,  leaf1_ecx & (1u << 1));
    SET(X86F_SSSE3,   leaf1_ecx & (1u << 9));
    SET(X86F_FMA,     leaf1_ecx & (1u << 12));
    SET(X86F_CX16,    leaf1_ecx & (1u << 13));
    SET(X86F_SSE41,   leaf1_ecx & (1u << 19));
    SET(X86F_SSE42,   leaf1_ecx & (1u << 20));
    SET(X86F_MOVBE,   leaf1_ecx & (1u << 22));
    SET(X86F_POPCNT,  leaf1_ecx & (1u << 23));
    SET(X86F_AES,     leaf1_ecx & (1u << 25));
    SET(X86F_OSXSAVE, osxsave);
    SET(X86F_AVX,     (leaf1_ecx & (1u << 28)) && os_avx);
    SET(X86F_F16C,    leaf1_ecx & (1u << 29));
    SET(X86F_BMI1,    leaf1_ecx & (1u << 3));
    SET(X86F_LAHF,    ext_ecx & (1u << 0));
    SET(X86F_LZCNT,   ext_ecx & (1u << 5));
    SET(X86F_AVX2,    (leaf7_ebx & (1u << 5)) && os_avx);
    SET(X86F_BMI2,    leaf7_ebx & (1u << 8));
    SET(X86F_AVX512F,  (leaf7_ebx & (1u << 16)) && os_avx512);
    SET(X86F_AVX512DQ, (leaf7_ebx & (1u << 17)) && os_avx512);
    SET(X86F_AVX512CD, (leaf7_ebx & (1u << 28)) && os_avx512);
    SET(X86F_AVX512BW, (leaf7_ebx & (1u << 30)) && os_avx512);
    SET(X86F_AVX512VL, (leaf7_ebx & (1u << 31)) && os_avx512);
    SET(X86F_GFNI,     (leaf7_ecx & (1u << 8)) && os_avx512);
    SET(X86F_VAES,     (leaf7_ecx & (1u << 9)) && os_avx512);
    SET(X86F_VPCLMUL,  (leaf7_ecx & (1u << 10)) && os_avx512);
    SET(X86F_AVX512VNNI,    (leaf7_ecx & (1u << 11)) && os_avx512);
    SET(X86F_AVX512BITALG,  (leaf7_ecx & (1u << 12)) && os_avx512);
    SET(X86F_AVX512VPOPCNT, (leaf7_ecx & (1u << 14)) && os_avx512);
    SET(X86F_AVX512IFMA,    (leaf7_ecx & (1u << 21)) && os_avx512);
    SET(X86F_AVX512VBMI,    (leaf7_ecx & (1u << 1)) && os_avx512);
    SET(X86F_AVX512VBMI2,   (leaf7_ecx & (1u << 6)) && os_avx512);
    #undef SET
    info->x86_flags = f;

    const uint64_t v1 = X86F_CMOV | X86F_CX8 | X86F_FPU | X86F_FXSR |
                        X86F_MMX | X86F_OSFXSR | X86F_SCE | X86F_SSE | X86F_SSE2;
    const uint64_t v2 = v1 | X86F_CX16 | X86F_LAHF | X86F_POPCNT | X86F_SSE3 |
                        X86F_SSSE3 | X86F_SSE41 | X86F_SSE42;
    const uint64_t v3 = v2 | X86F_AVX | X86F_AVX2 | X86F_BMI1 | X86F_BMI2 |
                        X86F_FMA | X86F_F16C | X86F_LZCNT | X86F_MOVBE | X86F_OSXSAVE;
    const uint64_t v4 = v3 | X86F_AVX512F | X86F_AVX512BW | X86F_AVX512CD |
                        X86F_AVX512DQ | X86F_AVX512VL;

    int level = 0;
    if ((f & v1) == v1) level = 1;
    if ((f & v2) == v2) level = 2;
    if ((f & v3) == v3) level = 3;
    if ((f & v4) == v4) level = 4;
    info->x86_level = level;

    /* Lemire's proposed "+" levels (2026-12-09). */
    int plus = 0;
    const uint64_t crypto = X86F_PCLMUL | X86F_AES;
    if (level >= 2 && (f & crypto) == crypto) plus = 2;
    if (level >= 3 && (f & crypto) == crypto) plus = 3;
    const uint64_t v4plus_extra = X86F_AVX512VBMI | X86F_AVX512VBMI2 |
        X86F_AVX512BITALG | X86F_AVX512VPOPCNT | X86F_AVX512VNNI |
        X86F_AVX512IFMA | X86F_GFNI | X86F_VAES | X86F_VPCLMUL;
    if (level >= 4 && (f & crypto) == crypto &&
        (f & v4plus_extra) == v4plus_extra)
        plus = 4;
    info->x86_plus_level = plus;
}
#endif /* HAVE_X86_CPUID */

void cpu_detect(cpu_info_t *info)
{
    memset(info, 0, sizeof(*info));
    info->arch = CPU_ARCH_UNKNOWN;
    snprintf(info->arch_name, sizeof(info->arch_name), "unknown");
    snprintf(info->brand, sizeof(info->brand), "unknown");

#if HAVE_X86_CPUID
    info->arch = CPU_ARCH_X86_64;
    snprintf(info->arch_name, sizeof(info->arch_name), "x86_64");
    detect_x86(info);
#elif defined(__aarch64__)
    info->arch = CPU_ARCH_AARCH64;
    snprintf(info->arch_name, sizeof(info->arch_name), "aarch64");
    set_brand_from_proc_cpuinfo(info->brand, sizeof(info->brand));
#if HAVE_AARCH64_HWCAP
    uint64_t hw = getauxval(AT_HWCAP);
    info->aarch64_hwcap = hw;
    info->aarch64_neon    = (hw & HWCAP_ASIMD) != 0;
    info->aarch64_aes     = (hw & HWCAP_AES) != 0;
    info->aarch64_pmull   = (hw & HWCAP_PMULL) != 0;
    info->aarch64_sha1    = (hw & HWCAP_SHA1) != 0;
    info->aarch64_sha2    = (hw & HWCAP_SHA2) != 0;
    info->aarch64_crc32   = (hw & HWCAP_CRC32) != 0;
    info->aarch64_dotprod = (hw & HWCAP_ASIMDDP) != 0;
    info->aarch64_sve     = (hw & HWCAP_SVE) != 0;
    if (!hw) {
        /* Fall back to what the compiler was told about this target. */
#if defined(__ARM_NEON)
        info->aarch64_neon = true;
#endif
    }
#endif
#else
    set_brand_from_proc_cpuinfo(info->brand, sizeof(info->brand));
#endif
}

const char *cpu_x86_level_name(int level)
{
    switch (level) {
    case 1: return "x86-64-v1";
    case 2: return "x86-64-v2";
    case 3: return "x86-64-v3";
    case 4: return "x86-64-v4";
    default: return "unknown (below x86-64-v1)";
    }
}

const char *cpu_hwcaps_subdir(const cpu_info_t *info)
{
    if (info->arch != CPU_ARCH_X86_64)
        return "";
    switch (info->x86_level) {
    case 4: return "x86-64-v4";
    case 3: return "x86-64-v3";
    case 2: return "x86-64-v2";
    default: return "";
    }
}

const char *cpu_recommended_march(const cpu_info_t *info, char *buf, size_t buflen)
{
    if (!buf || buflen == 0)
        return "";
    buf[0] = '\0';
    if (info->arch == CPU_ARCH_X86_64) {
        if (info->x86_plus_level == 4)
            snprintf(buf, buflen,
                "-march=x86-64-v4 -mavx512vbmi -mavx512vbmi2 -mavx512bitalg "
                "-mavx512vpopcntdq -mavx512vnni -mavx512ifma -mgfni -mvaes "
                "-mvpclmulqdq -mpclmul -maes");
        else if (info->x86_plus_level == 3)
            snprintf(buf, buflen, "-march=x86-64-v3 -mpclmul -maes");
        else if (info->x86_plus_level == 2)
            snprintf(buf, buflen, "-march=x86-64-v2 -mpclmul -maes");
        else if (info->x86_level >= 1)
            snprintf(buf, buflen, "-march=x86-64-v%d", info->x86_level);
        else
            snprintf(buf, buflen, "-march=x86-64 (baseline only)");
    } else if (info->arch == CPU_ARCH_AARCH64) {
        /* AArch64 has no psABI ladder; suggest the extensions the
           kernel actually advertised to this process. */
        snprintf(buf, buflen, "-march=armv8.2-a%s%s%s%s",
                 info->aarch64_dotprod ? "+dotprod" : "",
                 (info->aarch64_aes && info->aarch64_pmull &&
                  info->aarch64_sha1 && info->aarch64_sha2) ? "+crypto" : "",
                 info->aarch64_sve ? "+sve" : "",
                 info->aarch64_crc32 ? "+crc" : "");
    } else {
        snprintf(buf, buflen, "(unsupported architecture)");
    }
    return buf;
}

void cpu_print(const cpu_info_t *info)
{
    char march[512];
    printf("arch:            %s\n", info->arch_name);
    printf("processor:       %s\n", info->brand[0] ? info->brand : "unknown");

    if (info->arch == CPU_ARCH_X86_64) {
        printf("x86-64 level:    %s (v%d)\n",
               cpu_x86_level_name(info->x86_level), info->x86_level);
        if (info->x86_plus_level)
            printf("Lemire '+' level: x86-64-v%d+ (2026 proposal: v%d + PCLMUL/AES%s)\n",
                   info->x86_plus_level, info->x86_plus_level,
                   info->x86_plus_level == 4 ? " + VBMI2/VNNI/GFNI/VAES/..." : "");
        else
            printf("Lemire '+' level: none satisfied\n");
        printf("glibc-hwcaps dir: %s%s\n",
               cpu_hwcaps_subdir(info)[0] ? "" : "(baseline) ",
               cpu_hwcaps_subdir(info));
        printf("has PCLMUL/AES:  %s/%s   AVX2/FMA: %s/%s   AVX512F/VBMI2: %s/%s\n",
               (info->x86_flags & X86F_PCLMUL) ? "yes" : "no",
               (info->x86_flags & X86F_AES) ? "yes" : "no",
               (info->x86_flags & X86F_AVX2) ? "yes" : "no",
               (info->x86_flags & X86F_FMA) ? "yes" : "no",
               (info->x86_flags & X86F_AVX512F) ? "yes" : "no",
               (info->x86_flags & X86F_AVX512VBMI2) ? "yes" : "no");
    } else if (info->arch == CPU_ARCH_AARCH64) {
        printf("HWCAP:           0x%llx\n",
               (unsigned long long)info->aarch64_hwcap);
        printf("features:        NEON=%d AES=%d PMULL=%d SHA1=%d SHA2=%d "
               "CRC32=%d DotProd=%d SVE=%d\n",
               info->aarch64_neon, info->aarch64_aes, info->aarch64_pmull,
               info->aarch64_sha1, info->aarch64_sha2, info->aarch64_crc32,
               info->aarch64_dotprod, info->aarch64_sve);
        printf("note:            x86-64-v1..v4 do not apply to AArch64; "
               "the HWCAP bits above are the equivalent capability check\n");
    }

    printf("recommended:     %s\n",
           cpu_recommended_march(info, march, sizeof(march)));
}
