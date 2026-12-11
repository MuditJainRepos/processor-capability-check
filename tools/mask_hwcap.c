/*
 * Test shim: mask bits out of getauxval(AT_HWCAP) so a binary's
 * runtime CPU-feature detection sees a weaker CPU than the real one.
 *
 *   MASK_HWCAP=0x100200 LD_PRELOAD=./mask_hwcap.so ./llama-bench ...
 *
 * Clears e.g. DotProd (HWCAP_ASIMDDP = 1<<20 = 0x100000) and
 * FPHP (1<<9 = 0x200) to simulate a baseline ARMv8.0 phone. Used to
 * verify ggml's backend-variant loader falls back (score 0) instead
 * of picking a variant whose instructions the masked CPU lacks.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <sys/auxv.h>

typedef unsigned long (*getauxval_fn)(unsigned long);

unsigned long getauxval(unsigned long type)
{
    static getauxval_fn real_fn = NULL;
    if (!real_fn)
        real_fn = (getauxval_fn)dlsym(RTLD_NEXT, "getauxval");
    unsigned long v = real_fn(type);
    if (type == AT_HWCAP) {
        const char *mask_env = getenv("MASK_HWCAP");
        if (mask_env) {
            unsigned long mask = strtoul(mask_env, NULL, 0);
            v &= ~mask;
        }
    }
    return v;
}
