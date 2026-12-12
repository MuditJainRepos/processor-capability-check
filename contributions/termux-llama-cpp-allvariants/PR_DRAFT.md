# Draft PR: termux-packages — llama-cpp: enable ggml Android CPU variants on aarch64

**Status: SUBMITTED as termux/termux-packages#34111 on 2026-12-11**
(https://github.com/termux/termux-packages/pull/34111), from fork
branch `MuditJainRepos:enhance-llama-cpp-all-variants`. Reviewer
SjnExe's comments were addressed (commits squashed to a single
commit, `-DGGML_NATIVE=OFF` moved to the top-level args, and an
`Assisted-by: Muse Ember (OpenCode)` footer added to the commit
description per his format). The fork-Actions Termux build test then **passed** (fork Packages
run 48844758780 attempt 2, 2026-12-11: `build (aarch64)` success
producing `llama-cpp_1.1.1-3_aarch64.deb`, `build (x86_64)` success,
arm/i686/buildorder pass; attempt 1's aarch64 failure was a ghcr.io
Docker-image pull `EOF` before compilation), and the PR was marked
**ready for review**. Upstream Termux CI then **passed** on that
tree (run 48843996518: aarch64 6m34s, x86_64 6m58s, all checks
green); a subsequent message-only amend (tree identical, commit now
`9bedc42`) reset upstream checks pending re-approval. Maintainer
lic183 noted the same option was previously enabled for `ollama`
(commit `b5a591e`). Prepared from
measurements on one device (details and limits below). The patch itself is
[`llama-cpp-allvariants.patch`](llama-cpp-allvariants.patch) (verified to
apply cleanly to today's master `packages/llama-cpp/build.sh`).

**PR title (as submitted, after renaming for unambiguity):**
`enhance(main/llama-cpp): enable ggml Android CPU variants on aarch64`

---

## Summary (plain version)

Today the Termux `llama-cpp` package ships **one** generic CPU backend
(baseline ARMv8‑A on aarch64). It runs everywhere, but it cannot use the
DotProd/FP16 instructions present in most arm64 phones sold since
~2019. Upstream ggml already supports shipping **several** backend
libraries (one per CPU class) and picking the best one at load time —
including an explicit Android variant ladder. This PR switches that on
for aarch64; the loader (`GGML_BACKEND_DL`, already enabled) scoring
already in the recipe does the rest. Old devices keep the baseline
variant; newer devices automatically get the faster one. **x86_64 is
intentionally not changed here** (see Unknowns §2 for why, and the
runner-verified evidence reserved for a follow-up).

The change is in `packages/llama-cpp/build.sh`:

1. `TERMUX_PKG_REVISION=2` → `3`
2. Top-level `TERMUX_PKG_EXTRA_CONFIGURE_ARGS`: add `-DGGML_NATIVE=OFF`
   next to `-DGGML_BACKEND_DL=ON` (native explicitly off for all arches:
   it is incompatible with BACKEND_DL and must not depend on host
   probing — moved here per reviewer SjnExe). In
   `termux_step_pre_configure()` on aarch64, append the combined
   `-DGGML_CPU_KLEIDIAI=ON -DGGML_CPU_ALL_VARIANTS=ON`.
3. `termux_step_post_make_install()`: copy `bin/libggml-cpu*.so`
   (all variants) instead of the single `bin/libggml-cpu.so` into
   `$TERMUX_PREFIX/lib` (already the compiled-in `GGML_BACKEND_DIR`)

---

## Facts (each item checked directly; command/source given)

### F1. Current recipe state (fetched from termux-packages master)

- `TERMUX_PKG_VERSION="1.1.1"`, `TERMUX_PKG_REVISION=2`
- Already set: `-DBUILD_SHARED_LIBS=ON`, `-DGGML_BACKEND_DL=ON`,
  `-DGGML_BACKEND_DIR=$TERMUX_PREFIX/lib`, `-DGGML_LTO=ON`,
  `-DGGML_OPENMP=OFF`, `-DGGML_VULKAN=ON`, `-DGGML_OPENCL=ON`
- KleidiAI is enabled for aarch64 only, inside
  `termux_step_pre_configure()` (recipe lines 45–47)
- `termux_step_post_make_install()` copies exactly one CPU backend:
  `cp -f .../bin/libggml-cpu.so ...` (recipe line 52)
- `TERMUX_PKG_EXCLUDED_ARCHES="arm, i686"` — aarch64 (and x86_64) remain
- `GGML_CPU_ALL_VARIANTS` / `GGML_NATIVE` do not appear in the recipe

### F2. Upstream llama.cpp already defines Android CPU variants

In `ggml/src/CMakeLists.txt` (upstream, Android branch):

| Variant library | Extra ISA required |
|---|---|
| `android_armv8.0_1` | baseline |
| `android_armv8.2_1` | DOTPROD |
| `android_armv8.2_2` | DOTPROD + FP16_VECTOR_ARITHMETIC |
| `android_armv8.6_1` | + MATMUL_INT8 (i8mm) |
| `android_armv9.0_1` | + i8mm + SVE2 |
| `android_armv9.2_1` / `_2` | + SVE/SME |

Requirements already satisfied by the recipe: `GGML_CPU_ALL_VARIANTS`
requires `GGML_BACKEND_DL` (upstream `ggml/CMakeLists.txt:183`), which
the recipe sets. Selection logic (`ggml-cpu/arch/arm/cpu-feats.cpp`):
score starts at 1, **returns 0 if a required feature is missing**
(dotprod bit-weight 2, fp16 4, sve 8, i8mm 16, sve2 32, sme 64), loader
keeps the highest-scoring eligible backend. The feats code is compiled
without arch flags and with `-fno-lto` specifically so the check itself
cannot contain instructions the host lacks (upstream CMake comment).

### F3. What the package installed on the test device contains

Device: Snapdragon SM8250 (Kryo 585), HWCAP `0x119fff` =
NEON/AES/PMULL/SHA1/SHA2/CRC32/DotProd/FPHP/ASIMDHP/ASIMDRDM/LRCPC;
no SVE, no i8mm. Audit method: `llvm-objdump -d`, counting only the
mnemonic field (`tools/audit_libraries.py` in the source repo).

- Installed `libggml-cpu.so` (the device's preinstalled copy):
  `ggml_cpu_has_dotprod()` and `ggml_cpu_has_fp16_va()` both disassemble
  to `mov w0, wzr; ret` (always 0); **0** SDOT/UDOT and **0**
  FP16-vector-arithmetic instructions in the whole library.
- **Newest Termux package** (`llama-cpp 1.1.1-2`, obtained with
  `apt download`, extracted, not installed): single `libggml-cpu.so`
  now contains KleidiAI kernels (**428** DotProd, **320** i8mm,
  **2,551** SVE instructions; symbols `ggml_kleidiai_select_kernels_*`),
  so *selected* ops can dispatch to KleidiAI at runtime — **but** the
  stock probes still return 0 and FP16-vector arithmetic is still **0**.
  KleidiAI alone is a partial fix; the stock `vec_dot` kernels remain
  compiled for baseline ARMv8‑A.

### F4. All-variants build verified on-device (this device only)

Build (Termux clang 21 as host compiler; `-DCMAKE_SYSTEM_NAME=Android
-DCMAKE_SYSTEM_PROCESSOR=aarch64` selects upstream's Android variant
list; same options as the recipe otherwise, Vulkan/OpenCL off,
LTO off — see Unknowns):

- Configure produced exactly the 7 Android variants above with the
  expected `-march=` flags (e.g. `armv8.2_2: -march=armv8.2-a+dotprod+fp16`).
- 7 libraries built, total **9,426,064 bytes** (~1.3 MB each), vs
  ~1.1 MB for the current single library → **estimated +7.9 MiB
  installed** (estimate from our build's file sizes; Termux's LTO
  build will differ — reviewer/CI should measure the .deb).
- Per-variant audit (DotProd / FP16vec / i8mm / SVE instruction counts):
  `armv8.0_1` 428/0/320/2551 (KleidiAI only when KleidiAI is on),
  `armv8.2_1` 1545/0/320/2551, `armv8.2_2` 1545/473/320/2551,
  `armv8.6_1` 1545/473/604/2551, `armv9.x` 1708/448/752/11939.
- Loader behaviour, KleidiAI on **and** off:
  `load_backend: loaded CPU backend from .../libggml-cpu-android_armv8.2_2.so`
  — the predicted winner (score 1+2+4 = 7; armv8.6+ score 0 here).
- `cmake --install` places variant libraries in `bin/` (upstream
  convention); the recipe's existing manual copy to
  `$TERMUX_PREFIX/lib` (the compiled `GGML_BACKEND_DIR`) is therefore
  the right hook and only needs the glob change in the patch.

### F5. Benchmarks (same source commit `e43fe3b` unless stated)

Method for all rows: Qwen2.5‑0.5B‑instruct Q4_K_M
(sha256 `74a4da8c…9db`, 485,452,288 bytes), `llama-bench -p 512 -n 128
-t 4 -r 3`, order rotated per round, 20 s cooldown between runs,
per-build `LD_LIBRARY_PATH` (required: Termux's RUNPATH otherwise loads
system libraries into fresh binaries). Full raw JSON:
`bench/results/20261211-182616/` and `bench/results/20261211-192858/`
in the source repo.

Session 1 (3 labels, cooled): generic 57.66 pp / 32.92 tg t/s,
native 90.39 / 40.23 (**1.57× / 1.22×**); stock `system` build
57.50 / 30.85 — i.e. generic matches today's installed behaviour.

Session 2 (4 labels, cooled, medians of 3, ranges in `bench/RESULTS.md`):

| Test | generic | native | all-variants (+KleidiAI) | all-variants (−KleidiAI) |
|---|--:|--:|--:|--:|
| prompt | 49.74 | 69.23 (1.39×) | 86.63 (1.74×) | 80.72 (1.62×) |
| generation | 25.79 | 32.30 (1.25×) | 33.22 (1.29×) | 36.78 (1.43×) |

Interpretation, stated carefully: every optimized build beats generic
on prompt processing with **non-overlapping** ranges (generic max
54.2 < native min 60.7 t/s); generation ranges overlap more
(memory-bound). Among optimized builds ranges overlap substantially,
and KleidiAI shows no consistent effect here (+7% median pp, −10% tg).
An earlier all-variants smoke test (~65/26 t/s) that looked slower
than native (90/40) was taken immediately after compiling; a
heat-throttled same-session comparison (67 °C, clocks capped
2.42→1.86 GHz) put all builds within noise — the gap tracks device
thermal state, not the build. **Do not quote single-session absolutes
without the ranges/method.**

Precedent (different device/model, for context only): Termux PR
[#33940](https://github.com/termux/termux-packages/pull/33940)
(merged 2026‑12‑08) enabled LTO+KleidiAI with SmolLM2‑135M benchmarks
on a Cortex‑A77+Kryo‑Silver device, e.g. Q4_0 pp512 199→349 t/s
(+75.0%). Issue [#33895](https://github.com/termux/termux-packages/issues/33895)
documents how thermal/scheduling noise produced a false regression
alarm on a no-dotprod MT6765 device; the disable PR #33945 was closed
unmerged. This PR builds on that merged state.

---

## Estimates (derived, not directly measured)

- Installed-size increase ≈ +7.9 MiB uncompressed (F4 arithmetic:
  9,426,064 − ~1.17 MB single KleidiAI library). Compressed .deb
  increase unknown until built by Termux CI.
- Build time increases (7 CPU-backend compilations instead of 1);
  CI build logs will quantify. Locally the all-variants target graph
  was 683 ninja edges (KleidiAI on) vs 153 for the single-variant
  llama-bench build — indicative only (different flag sets).

## Unknowns / not yet verified (needs CI or maintainer input)

1. **Termux cross-build (build-package.sh) not tested by us**: the
   recipe's full flag combination has now been replicated on-device
   with Termux clang/Bionic (`scripts/build_termuxsim.sh`:
   `GGML_LTO=ON + GGML_CPU_KLEIDIAI=ON + GGML_CPU_ALL_VARIANTS=ON +
   GGML_VULKAN=ON + GGML_OPENCL=ON + LLAMA_SUBPROCESS=ON`, 1,410 build
   steps, loader picks `android_armv8.2_2`, audit DotProd 1,953 /
   FP16-vec 473 — controlled deviations: `GGML_BACKEND_DIR` points at
   the build dir instead of `$PREFIX/lib`, and no host shader-gen
   toolchain flag). Plus (parallel session) a GitHub Actions NDK r27c
   cross-compile of all-variants (`docs/CLOUD_BUILD.md`: cold 4m42s,
   warm sccache 13s). Still untested: Termux's own x86-host
   cross-build via `build-package.sh` (standalone toolchain, host
   shader-gen toolchain, packaging steps) — e.g. upstream PR
   ggml-org/llama.cpp#26103 and issue #14464 show compiler-version
   edge cases for some ARM variant flags. **Termux CI build is the test.**
2. **x86_64 intentionally excluded from this PR:** (a) its Termux/Bionic
   cross-build is untested — the x86 ladder was only verified on a free
   GitHub Linux-gnu runner (`.github/workflows/build-allvariants-x86_64.yml`,
   run 48805158486: all 14 variants build, audit haswell FMA=993 /
   skylakex zmm=13,076 / icelake+zen4 VNNI=1,201 / sse42=176, loader
   picks `sapphirerapids` on Xeon 6975P-C; Termux clang also
   cross-compiles AMX for `x86_64-linux-android24`); bundling it could
   block the proven aarch64 change if x86 CI fails. (b) Upstream x86
   scoring still lacks OS XSAVE/XCR0 gating (issue #28328, PRs
   #20388/#20940 open), so on masked hypervisors it could select
   AVX-512 and SIGILL where today's baseline runs — a downgrade risk
   AArch64/HWCAP selection does not have. Follow-up once Bionic CI
   and/or upstream OS-gating land.
3. **Fallback on a real baseline-only device** (ARMv8.0, no dotprod):
   selection logic now tested on-device via an `LD_PRELOAD` shim
   (`tools/mask_hwcap.c`) clearing HWCAP bits — masking FP16 alone
   (0x200) makes the loader pick `android_armv8.2_1`, masking
   DotProd+FP16 (0x100200) makes it pick `android_armv8.0_1`, both
   exit 0. Still not tested on actual baseline hardware/runner
   timing; that remains in the test plan.
4. **KleidiAI + all-variants + LTO interplay**: now tested locally
   with Termux clang (`GGML_LTO=ON + GGML_CPU_KLEIDIAI=ON +
   GGML_CPU_ALL_VARIANTS=ON`, `bench/build-allvariants-lto`): builds
   clean, loader picks `android_armv8.2_2`, audit shows DotProd
   1,953 / FP16-vec 473 instructions. The full recipe combo incl.
   Vulkan+OpenCL+subprocess was also built on-device
   (`scripts/build_termuxsim.sh`, 1,410 steps, loader picks
   `armv8.2_2`); only Termux's cross-build configuration itself
   remains CI-only (see #1).

## Test plan for CI / reviewer

- [ ] `build-package.sh -a aarch64 llama-cpp` succeeds; record build
      time and .deb size vs current 1.1.1-2.
- [ ] Package contents: `lib/libggml-cpu-android_armv8.*.so` (7 files)
      present in $PREFIX/lib; no leftover single `libggml-cpu.so`
      requirement (loader scans the backend dir).
- [ ] On a dotprod+fp16 device (e.g. SM8250): `llama-bench` stderr
      shows `libggml-cpu-android_armv8.2_2.so` being loaded.
- [ ] On a baseline ARMv8.0 device/emulator: `libggml-cpu-android_armv8.0_1.so`
      is selected and inference runs (no SIGILL).
- [ ] Audit each shipped variant with `llvm-objdump` mnemonic counts
      (method in F3): armv8.2_2 must contain SDOT and FP16-vector ops.
- [ ] Smoke-test Vulkan/OpenCL backends unchanged (`llama-cli -ngl 99`
      on a capable device) — patch touches only the CPU backend.
- [ ] Benchmark before/after on the same device with interleaved,
      cooled runs (method in F5); expect prompt-processing gains on
      dotprod-capable devices, no change on baseline devices.

## Alternatives considered

- **`GGML_NATIVE=ON` for the package:** rejected — single-variant
  `-mcpu=native` build would SIGILL on devices without the build
  host's features (and is upstream-incompatible with
  `GGML_BACKEND_DL`). Verified locally only as a benchmark reference.
- **Rely on KleidiAI alone (status quo after #33940):** partial —
  F3 shows stock kernels remain baseline-compiled; variants fix those.
- **Do nothing:** leaves the measured 1.4–1.7× prompt-processing gap
  (F5) on dotprod-capable devices indefinitely.
