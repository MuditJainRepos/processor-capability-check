# How ggml (and friends) do CPU-capability optimization — and the audit of *our* libraries

Reference pattern for this repo's idea:

> 1. Check what the processor can really do.
> 2. Check the library packages being used.
> 3. If a library was built only for a generic baseline, rebuild / dispatch
>    it per-capability so the best kernel for *this* CPU runs.

## 1. ggml's pattern (llama.cpp's CPU backend)

Upstream: <https://github.com/ggml-org/llama.cpp> (`ggml/src/ggml-cpu/`).

### Many variants, one loader decision

With `GGML_CPU_ALL_VARIANTS=ON` + `GGML_BACKEND_DL=ON` + shared libs, ggml
builds **one `libggml-cpu-<variant>.so` per CPU class**, e.g. on Android:

| Variant | Requires (beyond baseline NEON) |
|---|---|
| `android_armv8.0_1` | — |
| `android_armv8.2_1` | DotProd (SDOT/UDOT) |
| `android_armv8.2_2` | DotProd + FP16 vector arithmetic |
| `android_armv8.6_1` | + i8mm (int8 matrix multiply) |
| `android_armv9.0_1` | + i8mm + SVE2 |
| `android_armv9.2_1/_2` | + SVE/SME … |

x86 gets the analogous ladder (`x64`, `sse42`, `sandybridge`, `haswell`,
`skylakex`, `cannonlake`, `cascadelake`, `icelake`, `zen4`, `alderlake`,
`sapphirerapids`) — note how `icelake` (VBMI+VNNI) is separate from
`skylakex`, exactly Lemire's v4 vs v4+ point from the HN article.

### Score-and-pick at load time

Each variant carries a tiny `cpu-feats.cpp` score function
(`ggml_backend_cpu_aarch64_score()` / `..._x86_score()`):

```cpp
// ARM (upstream ggml-cpu/arch/arm/cpu-feats.cpp, abbreviated)
int score = 1;
const auto af = ggml_feats_get_arch64_runtime();   // HWCAP on Linux/Android
#ifdef GGML_USE_DOTPROD
    if (!af.has_dotprod) { return 0; }        // ineligible: never loaded for compute
    score += 1<<1;
#endif
#ifdef GGML_USE_FP16_VECTOR_ARITHMETIC
    if (!af.has_fp16)    { return 0; }
    score += 1<<2;
#endif
// ... SVE 1<<3, i8mm 1<<4, SVE2 1<<5, SME 1<<6 ...
return score;
```

The backend registry dlopens the candidates, discards score‑0 variants,
and uses the highest score. Two upstream details worth copying:

- The feats object is compiled **without** the variant's arch flags and
  with `-fno-lto` — otherwise LTO can inline arch-specific instructions
  into the score function and SIGILL before the check even runs
  (their CMake comment; the "power10 on power9" example).
- Absent the multi-variant build there are two single-variant modes:
  `GGML_NATIVE=ON` (`-mcpu=native` + manual probes for dotprod/i8mm/SVE/SME,
  device-specific only) or a fixed `GGML_CPU_ARM_ARCH` / `-march=…`.

Inside a variant, kernels are selected by compiler macros, e.g.
`ggml_vec_dot_*` in `arch/arm/quants.c` uses `vdotq_s32` (SDOT) only under
`__ARM_FEATURE_DOTPROD`, plus repacked-layout kernels (`repack.cpp`) and
optional **KleidiAI** microkernels, which ggml runtime-selects by detected
features **+ tensor type + operation shape + backend priority**
(llama.cpp `docs/build.md`).

## 2. Other projects that do this very well

| Project | Detection | Variants / dispatch | Granularity |
|---|---|---|---|
| **ggml** (above) | HWCAP / CPUID score function per variant `.so` | score → best backend loaded; macro-selected kernels inside | per-CPU-class library + per-op kernel |
| **Google Highway** <https://github.com/google/highway> | kernel/userland feature probe (`SupportedTargets()`) | same TU compiled per target via `foreach_target.h`; `HWY_EXPORT` builds a function-pointer table, `HWY_DYNAMIC_DISPATCH(fn)` calls the best (27 targets: NEON…SVE2, SSE2…AVX10_2 incl. `AVX3_DL` ≈ Icelake VBMI2/VNNI) | per-function, in one binary |
| **simdjson** <https://github.com/simdjson/simdjson> | runtime CPUID/auxv probe at first parse | named kernels: fallback / westmere / haswell / icelake / arm64…; `icelake` requires VBMI2 and is deliberately not run on Skylake‑X (Lemire's blog) | per-library kernel set |
| **OpenBLAS** <https://github.com/OpenMathLib/OpenBLAS> | build/host CPU detection (`getarch`) | `DYNAMIC_ARCH=1`: many per-CPU GEMM kernels in one library (Haswell, SkylakeX, Zen, Neoverse…, ARMV8SVE, ARMV9SME); default `TARGET` = oldest supported to avoid SIGILL | per-BLAS-routine kernel |
| **oneDNN / KleidiAI** | ISA detection (AVX2/AVX-512/AMX; NEON/i8mm/SVE/SME) | JIT/generated microkernels picked by ISA + shape + dtype | per-op JIT |
| **OpenSSL** `libcrypto` (already on this machine) | `OPENSSL_armcap` from `getauxval(AT_HWCAP)` | NEON/SVE/AES/PMULL/SHA assembly paths in a single `.so`, chosen at runtime | per-algorithm |

Common shape: **detect once → score/rank candidate kernels → call the best
one through a function pointer; everything compiled for higher ISAs must sit
behind that gate.** Our `src/vec_lib.c` is the minimal version; ggml adds
per-variant `.so` files and score functions, Highway adds
same-source-multi-target compilation.

## 3. Audit: libraries actually used here, vs. this CPU

Full generated report: [`../AUDIT.md`](../AUDIT.md) — regenerate any time with

```sh
python3 tools/audit_libraries.py --out AUDIT.md     # curated perf-relevant set under $PREFIX/lib
python3 tools/audit_libraries.py --all              # every .so (slow)
make audit
```

Method: `llvm-objdump -d`, count the **mnemonic field only** (so symbol
names in annotations don't inflate counts), compare against this CPU's
capabilities (SM8250: NEON, AES, PMULL, SHA1/2, CRC32, DotProd, FP16,
ASIMDHP/RDM, LRCPC; **no** SVE, no i8mm in the kernel feature list).

Headline result (42 curated libraries scanned): almost everything already
uses NEON, and the crypto libraries use hardware AES/PMULL/SHA
(`libcrypto`, `libgcrypt`, `libnettle`) — OpenSSL/libgcrypt already do
armcap-style dispatch. `libz` uses CRC32, `liblzma` uses CRC32+NEON.

### The one clear miss: the installed ggml has DotProd and FP16 switched off

`libggml-cpu.so` (919 KiB): 17,414 NEON vector ops and 2,068 FMA — but
**0 SDOT/UDOT and 0 FP16-vector-arithmetic instructions**, although this
CPU has both (HWCAP `0x119fff`: DotProd bit 20, FPHP bit 9). The feature
probes baked into the installed library confirm it is a generic-baseline
build:

```console
$ llvm-objdump -d --disassemble-symbols=ggml_cpu_has_dotprod $PREFIX/lib/libggml-cpu.so
<ggml_cpu_has_dotprod>:  mov w0, wzr;  ret      # always "no"
$ llvm-objdump -d --disassemble-symbols=ggml_cpu_has_fp16_va $PREFIX/lib/libggml-cpu.so
<ggml_cpu_has_fp16_va>:  mov w0, wzr;  ret      # always "no"
$ llvm-objdump -d --disassemble-symbols=ggml_cpu_has_neon $PREFIX/lib/libggml-cpu.so
<ggml_cpu_has_neon>:     mov w0, #1;   ret      # baseline NEON: yes
```

(SVE probes also correctly return 0 — this CPU has no SVE.)

So llama.cpp here runs the `armv8-a` NEON kernels everywhere, leaving the
quantized-matmul SDOT path (and FP16 vector path) unused. A toy int8 dot
in ggml's style (`examples/ggml_style_int8_dot.c`, same source compiled
`-march=armv8-a` vs `-march=armv8.2-a+dotprod`) measures the difference on
this phone — paired unpinned runs ranged ≈1.3–2.1× (more when pinned to
the big cores; big.LITTLE/thermal noise makes single numbers unreliable,
which is itself a lesson: benchmark after rebuilding with a real model via
`llama-bench`):

```console
$ make ggml-style-bench
baseline NEON (armv8-a, widening mul)     37.2 ms  (200 reps x 1048576 int8)
dotprod (armv8.2-a+dotprod, SDOT)         27.1 ms  (200 reps x 1048576 int8)
```

### Recommended fix for a ggml build on this class of device

Portable (works on old and new Android devices — the ggml way):

```sh
cmake -B build -DGGML_NATIVE=OFF -DGGML_CPU_ALL_VARIANTS=ON \
      -DGGML_BACKEND_DL=ON -DBUILD_SHARED_LIBS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
# produces libggml-cpu-android_armv8.0_1.so, ..._armv8.2_1.so (DotProd),
# ..._armv8.2_2.so (DotProd+FP16) <- highest-scoring eligible on SM8250, etc.
# at load, score(): _2 = 1 + (1<<1) + (1<<2) = 7 beats _1 = 3; armv8.6+ score 0 (no i8mm/SVE)
```

Device-specific only (faster to build, SIGILLs on weaker devices, and
`GGML_NATIVE` is incompatible with `GGML_BACKEND_DL` upstream):

```sh
cmake -B build -DGGML_NATIVE=ON -DCMAKE_BUILD_TYPE=Release
```

Trade-off to state out loud: a `-march=native` single-variant Termux
package would break on the many arm64 devices without DotProd/FP16 — which
is why the generic build exists, and why the multi-variant score-and-pick
design (ggml, Debian's v1–v4 llama.cpp packages, glibc-hwcaps) is the
right pattern when a package ships to fleets.

## 4. Limits of this audit

- Instruction *presence* ≠ hot-path use (OpenSSL's SVE paths are compiled
  in but dormant on this CPU); *absence* is conclusive.
- NEON-vector-op counts include compiler auto-vectorization and memcpy
  idioms, so ">0 NEON" is a weak signal — the strong signals are the
  optional-extension columns (DotProd, AES/PMULL/SHA, CRC32, FP16vec, SVE).
- Only the curated perf-relevant set was audited by default; `--all` scans
  everything under `$PREFIX/lib` (large libraries >25 MiB are skipped).
- This host is AArch64/Android; for x86-64 use `src/cpu_level.c`'s levels
  and count e.g. `vpdotb`/`vfmadd*ps`/`aesenc`/`pclmulqdq`/`popcnt`
  mnemonics the same way.
