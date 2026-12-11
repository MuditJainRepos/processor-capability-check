# Processor capability check: x86-64 v1–v4 (and v2+/v3+/v4+), done in code

Classifies a **processor** (not a process — a process just inherits the
level of the CPU + OS it runs on, and a binary built for a higher level
crashes with SIGILL on a lower one) into the x86-64 microarchitecture
levels, then uses that classification to pick an optimized library
kernel at runtime.

## The article you read

Two Hacker News threads match "classifying processors into V1 V2 V3 V4
and implementing the library optimization based on that check":

1. **Daniel Lemire, "The x86-64 levels do not match the hardware"**,
   2026-12-09 — https://lemire.me/blog/2026/12/09/the-x86-64-levels-do-not-match-the-hardware/
   HN discussion: https://news.ycombinator.com/item?id=50831660
2. **"Introducing architecture variants"** (Ubuntu 25.10 `amd64v3`),
   2025-10-31 — https://discourse.ubuntu.com/t/introducing-architecture-variants-amd64v3-now-available-in-ubuntu-25-10/71312
   HN discussion: https://news.ycombinator.com/item?id=45758392

### The official levels (x86-64 psABI, 2020: AMD, Intel, Red Hat, SUSE)

Cumulative — each level includes the previous one. Usable as
`-march=x86-64-v2` etc. in GCC/Clang, and understood by glibc's loader.

| Level | Adds | Roughly |
|---|---|---|
| v1 | SSE, SSE2, CMOV, CX8, FPU, FXSR, MMX, OSFXSR, SCE | first x86-64 CPUs (2003) |
| v2 | SSE3, SSSE3, SSE4.1, SSE4.2, POPCNT, CMPXCHG16B, LAHF-SAHF | Nehalem (2008) |
| v3 | AVX, AVX2, BMI1, BMI2, FMA, F16C, LZCNT, MOVBE, OSXSAVE | Haswell (2013) |
| v4 | AVX-512F, BW, CD, DQ, VL | Skylake-X (2017) |

### Lemire's critique (Dec 2026) and his proposed `v2+ / v3+ / v4+`

- **v3 is a CPU that never existed.** Every real Haswell-class CPU also
  has PCLMULQDQ (carry-less multiply) and almost all have AES — both
  date from Westmere (2010). But the psABI left crypto-related
  instructions out of the levels entirely, so `-march=x86-64-v3`
  code can't use them. That costs real libraries: simdjson uses
  PCLMULQDQ for prefix-XOR/string scanning, fast CRC32 uses it too.
  (HN commenter Florian Weimer notes the omission was deliberate:
  export-control/regulatory caution around cryptographic instructions.)
- **v4 targets the wrong AVX-512 CPUs.** It is defined by the first
  AVX-512 subsets (F/BW/CD/DQ/VL) found on Skylake-X/Cascade Lake,
  where heavy 512-bit code triggers frequency downclocking that can
  slow the *rest* of the program. And it omits the instructions that
  make AVX-512 worth using (VBMI/VBMI2, BITALG, VPOPCNTDQ, VNNI, IFMA,
  GFNI, VAES, VPCLMULQDQ). simdjson's AVX-512 ("icelake") kernel
  requires VBMI2 and deliberately does not run on Skylake-X.
- **Proposal:** `v2+ = v2 + PCLMUL + AES` (Westmere),
  `v3+ = v3 + PCLMUL + AES` (Haswell),
  `v4+ = v4 + VBMI, VBMI2, BITALG, VPOPCNTDQ, VNNI, IFMA, GFNI, VAES,
  VPCLMULQDQ, PCLMUL, AES` (Ice Lake / Zen 4+).
  `-march=x86-64-v3 -mpclmul -maes` etc. — the `+` levels are *not*
  understood by GCC/Clang/glibc today, so they must be expressed as
  extra `-m` flags and checked at runtime.

Counterpoints raised on HN: levels are a *distro baseline* ("we may
assume at least this"), not a per-CPU optimum; individual feature
detection / function multiversioning (IFUNC, `target_clones`,
JITs like .NET) remains the right tool for hot kernels; and Ubuntu's
own rebuild-the-archive numbers for `amd64v3` were ~1% for most
packages, more for numerical ones.

### How distributions use the check for library optimization

Two mechanisms, both implemented/demoed here:

1. **Loader selection (glibc-hwcaps).** Ship the same library rebuilt
   per level:
   ```
   /usr/lib64/libfoo.so              (v1 baseline)
   /usr/lib64/x86-64-v2/libfoo.so
   /usr/lib64/x86-64-v3/libfoo.so
   /usr/lib64/x86-64-v4/libfoo.so
   ```
   `ld.so` searches v4 → v3 → v2 → baseline and loads the best the
   CPU supports. The HN thread cites Ubuntu/Debian `llama.cpp`
   shipping `libggml.so` built for v1–v4 exactly this way. `make
   hwcaps-layout` in this repo builds that layout on x86-64 Linux.
2. **In-process dispatch (IFUNC-style).** Compile several kernels
   into one binary, run the capability check once at first use, and
   cache a function pointer. This is what glibc does for `memcpy`,
   what `__attribute__((target_clones(...)))` automates, and what
   `src/vec_lib.c` does manually — it also works on Android/Bionic,
   which has no glibc-hwcaps.

## What is implemented here

| File | What |
|---|---|
| `include/cpu_level.h`, `src/cpu_level.c` | Detection + classification API: `cpu_detect()`, `cpu_x86_level_name()`, `cpu_hwcaps_subdir()`, `cpu_recommended_march()`, `cpu_print()` |
| `include/vec_lib.h`, `src/vec_lib.c` | Example optimized library: `vec_dot_f32()` dispatching once to scalar / NEON / SSE / AVX2+FMA |
| `src/main.c` | Reports the classification, verifies the dispatched kernel against scalar, benchmarks it |
| `Makefile` | `make`, `make test`, `make lib`, `make hwcaps-layout`, `make audit`, `make ggml-style-bench`, `make clean` |
| `tools/audit_libraries.py` | Scans libraries in use, counts optional-ISA instructions per library, flags missed optimizations vs. this CPU |
| `docs/GGML_AND_EXEMPLARS.md` | ggml's variant/score design + Highway, simdjson, OpenBLAS, oneDNN/KleidiAI, OpenSSL patterns; audit findings |
| `examples/ggml_style_int8_dot.c` | ggml-style int8 dot bench: baseline NEON vs +DotProd (SDOT) |
| `AUDIT.md` | Generated audit report for this machine (regenerate with `make audit`) |

Detection details that matter:

- **x86-64:** real `CPUID` reads (leaves 1, 7.0, 0x80000001, brand
  string), *not* `/proc/cpuinfo` flags. AVX/AVX-512 bits are only
  trusted if `OSXSAVE` is set **and** `XCR0` shows the OS preserves
  YMM (bits 1–2) resp. ZMM/opmask state (bits 5–7) — otherwise the
  instructions fault despite the CPUID bit. All four psABI levels
  *and* Lemire's `+` levels are computed from one feature bitmask.
- **AArch64:** no psABI ladder exists, so the equivalent check is
  reported: `getauxval(AT_HWCAP)` bits (NEON/ASIMD, AES, PMULL,
  SHA1/SHA2, CRC32, DotProd, SVE) plus the `/proc/cpuinfo`
  hardware string. This host (used to develop this) is AArch64, so
  that path is the one exercised at runtime here; the x86 path is
  compile-guarded and its SSE/AVX2 kernels were syntax-checked for
  an x86-64 target, but cannot execute on this machine.

## Build and run

```sh
make test        # builds build/check_cpu and runs it
make lib         # also builds build/libveclib.so
```

Observed on the development host (Termux on Android, Snapdragon
SM8250, clang 21, `-O2`):

```
arch:            aarch64
processor:       Qualcomm Technologies, Inc SM8250_AC
HWCAP:           0x119fff
features:        NEON=1 AES=1 PMULL=1 SHA1=1 SHA2=1 CRC32=1 DotProd=1 SVE=0
recommended:     -march=armv8.2-a+dotprod+crypto+crc

vec_dot_f32 variant selected: neon (ASIMD)
dot(scalar)=2420840.000  dot(selected)=2420943.250  rel. diff=4.27e-05
benchmark (100 reps x 1048576 floats): scalar=114.2 ms  neon (ASIMD)=39.9 ms  speedup=2.86x
```

The speedup is against the explicitly non-vectorized scalar kernel,
so treat it as an illustration of the dispatch mechanism rather
than a claim about auto-vectorized code. On x86-64 the same demo
selects `avx2+fma` on a v3+ machine, `sse` on v1/v2, and reports the
highest level (plus `+` level, hwcaps dir, and `-march` flags) it
finds:

```
$ ./build/check_cpu     # on an x86-64 Linux machine
arch:            x86_64
processor:       ...
x86-64 level:    x86-64-v3 (v3)
Lemire '+' level: x86-64-v3+ ...
glibc-hwcaps dir: x86-64-v3
recommended:     -march=x86-64-v3 -mpclmul -maes
vec_dot_f32 variant selected: avx2+fma
```

## Audit of the libraries actually in use here (ggml as the exemplar)

Following the ggml study — per-CPU-class `libggml-cpu-<variant>.so` files,
a score function per variant (`return 0` if a required feature is
missing, else a bit-weighted score), the loader picks the best-scoring
eligible backend, and kernels inside are chosen by
`__ARM_FEATURE_DOTPROD` etc. — this repo now also audits the installed
libraries against this CPU:

```sh
make audit            # python3 tools/audit_libraries.py -> AUDIT.md
make ggml-style-bench # baseline NEON vs -march=armv8.2-a+dotprod int8 dot
```

See [`docs/GGML_AND_EXEMPLARS.md`](docs/GGML_AND_EXEMPLARS.md) for the full
ggml/Highway/simdjson/OpenBLAS/oneDNN comparison and [`AUDIT.md`](AUDIT.md)
for the generated per-library instruction counts. Headline finding on this
machine: the installed `libggml-cpu.so` is a generic baseline build —
`ggml_cpu_has_dotprod()` and `ggml_cpu_has_fp16_va()` both compile to
`mov w0, wzr; ret`, and the binary contains 0 `sdot`/`udot` and 0 FP16
vector-arithmetic instructions, although this CPU advertises both
(HWCAP `0x119fff`). Rebuilding llama.cpp with
`GGML_CPU_ALL_VARIANTS=ON + GGML_BACKEND_DL=ON` (portable, loader picks
`android_armv8.2_2`) or `GGML_NATIVE=ON` (this device only) is the
concrete optimization. Most other audited libraries (OpenSSL/libcrypto,
libgcrypt, libnettle, zlib, liblzma, zstd, brotli…) already use NEON /
hardware crypto / CRC32.

### Option B taken: native-only rebuild + benchmark setup

`scripts/build_ggml_variants.sh` builds llama-bench twice from the
same llama.cpp commit (`e43fe3b`): **generic** (`-march=armv8-a`) and
**native** (`GGML_NATIVE=ON`, this SM8250 only). Verification:
generic `ggml_cpu_has_dotprod()` returns 0 with 0 SDOT / 0 FP16-vector
instructions (matching the stock library); native returns 1 with
1,117 DotProd and 553 FP16-vector instructions.

`scripts/run_benchmark.sh` (`make bench`) then compares stock
`system`, `generic`, and `native` fairly: same Qwen2.5‑0.5B Q4_K_M
model, -p 512 / -n 128, 4 threads (big-core cluster; 8 threads
collapses on this big.LITTLE SoC), 3 interleaved rounds with order
rotated per round, 20 s cooldown + thermal logging between runs, and
per-build `LD_LIBRARY_PATH` (Termux's RUNPATH otherwise loads the
system libraries into the fresh binaries). See
[`bench/RESULTS.md`](bench/RESULTS.md); raw JSON under
`bench/results/<timestamp>/`.

Result on this machine (medians of 3 rounds, ranges in the file):

| Test (4 threads) | generic | native | speedup |
|---|--:|--:|--:|
| prompt processing | 57.66 t/s | 90.39 t/s | **1.57×** |
| token generation | 32.92 t/s | 40.23 t/s | **1.22×** |

The stock `system` build matches `generic` (57.50 / 30.85 t/s),
confirming the generic build is a faithful stand-in for what is
installed today. Option B binaries will SIGILL on phones without
DotProd/FP16 — that is the accepted trade-off of the native-only
choice; Option A (multi-variant) remains the portable alternative in
`docs/GGML_AND_EXEMPLARS.md`.

A later cooled-device 4-label rerun (`bench/results/20261211-192858/`,
now mirrored in `bench/RESULTS.md`; the session above is preserved
under `bench/results/20261211-182616/`) added the all-variants builds
(`scripts/build_ggml_allvariants.sh`): the loader picks
`android_armv8.2_2` and, medians vs generic, prompt processing is
native 1.39× / all-variants 1.74× / all-variants-nokleidi 1.62×,
generation 1.25× / 1.29× / 1.43× — optimized ranges overlap each
other, KleidiAI shows no consistent effect on this model/SoC, and
every optimized build beats generic on prompt processing with
non-overlapping ranges. See `docs/GGML_AND_EXEMPLARS.md` §3.

### Draft contribution (not submitted): Termux all-variants patch

[`contributions/termux-llama-cpp-allvariants/PR_DRAFT.md`](contributions/termux-llama-cpp-allvariants/PR_DRAFT.md)
is a fact-separated draft Termux PR (evidence table with sources,
benchmarks with ranges/method, explicit unknowns, CI test plan) plus
[`llama-cpp-allvariants.patch`](contributions/termux-llama-cpp-allvariants/llama-cpp-allvariants.patch)
(verified to apply to current Termux master `packages/llama-cpp/build.sh`):
enable `GGML_CPU_ALL_VARIANTS=ON` on aarch64 and copy all
`libggml-cpu*.so` variants. It has **not** been built with Termux's
cross toolchain or submitted — CI must verify that (see Unknowns in
the draft).

### Faster builds via free GitHub Actions runners (parallel session)

A parallel session ("Faster builds via free VMs",
`ses_d9ab9c551ffecn7gX23Y7sh65N`, directory `~/Online-Build`) set up
`.github/workflows/build-allvariants-android.yml`: free public-repo
runners cross-compile the Android all-variants build with NDK r27c
(benchmarks stay on-device; `GGML_NATIVE` builds cannot move because
they probe the host CPU). Measured: cold compile 4m42s, warm
(sccache GitHub cache, unchanged pin) **13s** compile / 55s whole job,
vs ~9 min wall-clock locally while heat-loading the phone; artifact
19 MB stripped in `bench/build-allvariants-cloud/` (independently
re-audited here: loads `android_armv8.2_2`, no `libc++_shared`
dependency). It also added `ci.yml` (x64+ARM), which caught two real
portability bugs in this repo under strict `-std=c11` (both fixed in
`7eeb79d`). Full measured results, rejected experiments (NDK caching,
ARM runner, per-variant matrix), and the sccache cache-key trap:
**[`docs/CLOUD_BUILD.md`](docs/CLOUD_BUILD.md)**. The cloud build is
available in the benchmark harness as the `cloudallvariants` label.
The repo is now on GitHub (`MuditJainRepos/processor-capability-check`,
`main` at `0cf6aa3`); later local changes in this session are
uncommitted (see `git status`).

## Caveats (all raised in the HN threads)

- A level is a *floor*, not an optimum: `-march=x86-64-v4` code is
  the same on Skylake-X (where AVX-512 can hurt via downclocking)
  and Zen 5 (where it doesn't). Hot, self-contained kernels should
  still do per-feature runtime dispatch.
- Heterogeneous CPUs (Intel P/E-cores without AVX-512, big.LITTLE)
  and hypervisor CPUID masking mean the *process-visible* level can
  be lower than the best core's. Always detect at runtime on the
  machine that will execute the code; never bake in a level learned
  on another machine (that's exactly the "moved my SSD to an older
  laptop, now it won't boot" failure mode discussed for Ubuntu's
  amd64v3 variant).
- The `+` levels are a 2026 blog proposal, not a standard: no
  compiler accepts `-march=x86-64-v3+` and `ld.so` has no
  `x86-64-v3+` directory. Code using them must runtime-check
  PCLMUL/AES/VBMI2/etc. itself, as this repo does.

## Sources

- Lemire, "The x86-64 levels do not match the hardware" (2026-12-09):
  https://lemire.me/blog/2026/12/09/the-x86-64-levels-do-not-match-the-hardware/
- HN 50831660: https://news.ycombinator.com/item?id=50831660
- Ubuntu, "Introducing architecture variants" (2025-10-31):
  https://discourse.ubuntu.com/t/introducing-architecture-variants-amd64v3-now-available-in-ubuntu-25-10/71312
- HN 45758392: https://news.ycombinator.com/item?id=45758392
- x86-64 psABI microarchitecture levels:
  https://en.wikipedia.org/wiki/X86-64#Microarchitecture_levels
- glibc-hwcaps in openSUSE / RHEL x86-64-v2 rationale:
  https://en.opensuse.org/X86-64_microarchitecture_levels
