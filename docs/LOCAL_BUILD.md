# Local build speed on this phone: measured results, rejected alternatives, and the Vulkan question

Device: Snapdragon SM8250 (Kryo 585: 4× silver ≤1.8 GHz, 3× gold ≤2.42 GHz,
1× prime ≤3.19 GHz — `scaling_max_freq` observed 2419200 / 3187200), Termux on
Android, ~5.6 GiB RAM. Sustained compiles thermally throttle (observed caps
dropping to 1.86 / 2.36 GHz and junction sensors ≥85 °C during back-to-back
builds). All numbers below are **measured on this device** unless labelled
literature/estimate. Workload: llama.cpp `e43fe3b`, target `llama-common`
(149 Ninja steps), generic flags identical to `scripts/build_ggml_variants.sh`.

## Headline: ccache is the whole ballgame locally

| Configuration | Wall time | Notes |
|---|---:|---|
| Generic, `CCACHE_DISABLE=1`, -j4 | **355.1 s** | cold compile, clean start (45.0 °C, caps nominal) |
| Native flags, ccache warm, -j4 | **40.3 s** | 121 hits / 16 misses (native ggml-cpu TUs); clean start (47.1 °C) |
| Generic, ccache (internal ggml rule), -j4 | 37.4 s | earlier run, cache populated from prior trees |
| Generic, ccache, -j8 | 38.6 s | eight jobs buy nothing here (see below) |

Ratio ≈ **8.8× wall-clock**. Two effects compound: cache hits avoid compiling,
and a 40 s build finishes inside the burst thermal envelope while a 355 s
build spends minutes throttled. Do not attribute the full 8.8× to hits alone
(121 hits + 16 misses, uncontaminated starts both sides).

Single-TU anchor: `common/arg.cpp.o` compiles in **~21 s** direct vs
**0.14 s** (same build dir) / **0.24 s** (different build dir) on a ccache hit.
That one TU is over half the critical path of the whole target — which is also
why `-j8` ≈ `-j4`: after the first seconds, most cores idle waiting for the
monster TUs. **Keep `-j4`** (scripts already default to it).

Why cross-tree hits work in our workflow with zero configuration: upstream
ggml CMake sets a global `RULE_LAUNCH_COMPILE=ccache` when `GGML_CCACHE=ON`
(the default) and no explicit launcher is set
(`ggml/src/CMakeLists.txt`). Generic/native/all-variants trees share identical
global flags; arch flags are per-target on ggml-cpu only, so all shared TUs
hit across trees. Verified: hits accumulate across different build dirs
without `CCACHE_BASEDIR` (forcing `CCACHE_BASEDIR` actually *changed* the key
and missed — rejected).

Script hardening in this branch: `-DGGML_CCACHE=ON` is now passed explicitly
in all three build scripts so a future upstream default flip can't silently
uncache our builds.

### Rejected after measurement

- **mold linker**: `libllama-common.so` relink 0.19 s (mold) vs 0.21 s (lld,
  warm; 0.47 s first/cold-cache run). Links are ~0.5% of build time; mold's
  output was also larger (7.7 vs 7.0 MB). Note the installed mold 3.0.0 is
  itself the new Rust rewrite — we already have a Rust linker when link time
  matters (e.g. LLVM-scale links, not here).
- **ccache depend mode**: monster-TU hit 0.08 s vs 0.24 s plain. Saves ~0.16 s
  per hit, adds depfile-correctness caveats. Not worth it at our hit costs.
- **Unity builds**: HN-measured on Inkscape (see below) — parallel ninja beats
  unity at -O2/-O3 and crushes it incrementally. Locally it would fuse our
  21 s monster TU into a larger serial unit. Rejected without building.
- **PCH**: llama.cpp CMake exposes no PCH toggle (checked). Nothing to enable.

### Thermal protocol for trustworthy local numbers

Cool down until **both** max thermal-zone temp ≤52 °C **and** frequency caps
are restored (`cpu4 scaling_max_freq == 2419200`, prime back to observed max).
Temperature alone was insufficient: sensors read 47 °C while caps were still
lowered, silently contaminating one run (45.5 s “warm ccache” that was really
thermal + a parallel session's load, loadavg 22). Check `ps` for other
sessions before timing builds on a shared device.

Cloud comparison (other session, `docs/CLOUD_BUILD.md`): GitHub Actions +
sccache warm compile **13 s** vs local warm 40 s for this target class — cloud
remains the right place for cold/full builds; local ccache makes variant
rebuilds cheap.

## Other installed libraries: full audit found no second ggml

Ran `tools/audit_libraries.py --all` over all of `$PREFIX/lib`
(291 distinct libraries after symlink dedupe, >25 MiB skipped): **no other
proven miss**. New flags were delegation false positives
(`libk5crypto`, `libngtcp2_crypto_ossl` — both do crypto via OpenSSL;
the tool already exempts gnutls/libssl for exactly this reason). Large
low-NEON libraries (selinux, readline, ldns, p11-kit, gssapi) are
scalar-by-nature. Spot-checks: pixman already carries 15,661 NEON vec ops;
zlib's scalar `adler32` is upstream-faithful for release 1.4 (the NEON
version exists only on unreleased `develop` — not a Termux omission);
libpng's NEON filters are consistent with its CMake default-on aarch64.

## Rust alternatives: checked, none adopted for this workload

Device inventory: no `rustc`/`cargo`/`sccache`/`wild` installed; Termux apt
offers binary `rust` 1.100.1 and `sccache` 0.21.0; no Cargo projects exist in
this repo or `~/Online-Build`.

| Tool | Verdict | Evidence |
|---|---|---|
| sccache (Rust) | Use in CI/cloud only (already done by the other session); keep ccache locally | Local-disk hits historically slower than ccache direct mode (manifest check + hardlinks); cold builds measured *slower than no cache* in a 2026 runners.io study (88–98 s vs 62 s). Its shared-cache advantage needs S3/GHA backends; the GHA backend only works inside Actions. |
| wild linker (Rust) | Reject here | Not in Termux apt; needs a rustc we don't have (hours of on-device building to save ~0.02 s/link). Desktop benchmarks (mold's own, 2026) show mixed, filesystem-dependent results vs mold. |
| Cranelift backend | Park | ~5–30% faster Rust *dev* codegen (Rust project goals, Feb 2026), nightly-only, slower runtime code, some missing features. Zero Rust projects here to apply it to. |
| cachepot | Dead | Archived 2023, superseded by sccache. |
| kache | Watch, don't adopt | New (v0.10, 2026): content-addressed store, reflink dedup across worktrees. Our cache is 93 MB — dedup solves a disk problem we don't have; ccache already shares objects across trees. |

## Hacker News, last 2 years (from 2024-12-11)

Filtered Algolia search (older viral threads excluded by request): mold 3.0
Rust rewrite (HN 49963385), wild 0.6/0.9 updates (45343571, 48255221), kache
(47457794), distributed sccache (46230859), Distributed ThinLTO (46886109),
PCH-for-LLVM debate claiming 1.5–2× (46539967), unity-build-vs-regular
Inkscape measurement (47604768), PGO: Redpanda −47% p99.9 latency / −15% CPU
(48051707) and CachyOS distro PGO (50796052).

Transfers to this device: none of the build-time ones beat Ninja + ccache +
`-j4` + cloud offload (details in the session log; unity loses to parallel
ninja at -O2/-O3 in that very article and incrementally by ~50×). The one
untested recent-evidence item is **PGO for runtime**: Redpanda's gains come
from frontend-bound server code (stalls 51%→38%); llama-bench here is NEON
loops + memory-bound decode, so expected gain is small — but it is testable
(instrumented build → on-device training run → rebuild → cooled interleaved
bench per `bench/RESULTS.md` protocol). BOLT needs perf sampling that
Android typically restricts; treat as blocked until proven otherwise.

## Vulkan: probed capabilities and the open benchmark

Probe: `tools/vkprobe.c` (this branch), built against
`/system/lib64/libvulkan.so`, run with `LD_LIBRARY_PATH=/system/lib64`
(Termux's RUNPATH otherwise loads Termux's loader stub, whose
`vkCreateInstance` fails — a real trap for Termux Vulkan binaries too;
Android's loader only exports Vulkan 1.0 symbols, 1.1+ via
`vkGetInstanceProcAddr`).

**Adreno 650, Vulkan 1.1.128, Qualcomm proprietary driver** (only device;
no Turnip available, and ggml prefers proprietary anyway):

- ✅ `shaderFloat16=1` → ggml FP16 shader paths **on**
- ✅ subgroup width 64, all operations incl. clustered/ballot; subgroup-size-control ext present
- ✅ unified memory (5.5 GiB heap = system RAM, host-visible types) → zero-copy buffers
- ❌ `VK_KHR_shader_integer_dot_product` **absent** → DP4a quantized shaders off;
  matvec uses unpack-based fallbacks (CPU has SDOT; GPU has no exposed equivalent)
- ❌ cooperative matrix absent (ggml also gates it to Adreno Gen6+; 650 is Gen5)

ggml-vulkan already carries Adreno-specific tuning/workarounds
(`QUALCOMM_ADRENO` arch configs, RMS-unroll disabled on the proprietary
driver due to a miscompile, subgroup-add correction, FA register tuning).

**Smoke tests (2026-12-11, termuxsim build, Qwen2.5-0.5B): GPU paths are
currently blocked twice over — benchmark vs CPU was impossible because the
Vulkan backend crashes before any compute:**

1. *Stock Termux loader*: `$PREFIX/lib/libvulkan.so` is a 22 KB stub; the
   stock `llama-bench` never loads the Vulkan backend at all (registry
   silently skips it, CPU fallback runs fine: pp16 56.7 t/s stock vs
   86.8 t/s termuxsim-CPU on the tiny test). Users passing `-ngl` on stock
   Termux/Android currently get CPU anyway.
2. *System loader forced* (shim dir with only `libvulkan.so` →
   `/system/lib64/libvulkan.so`, `LD_LIBRARY_PATH=shim:build/bin`): backend
   loads, reports `Adreno 650 | uma:1 fp16:1 warp:64 int dot:0 matrix:none`
   (matching the probe exactly), then **segfaults during tensor loading —
   even with `-ngl 0`**. Isolation: hiding `libggml-opencl.so` still
   crashes; hiding `libggml-vulkan.so` runs perfectly. Root cause not yet
   pinpointed (no debugger installed on device; candidates are a ggml-vulkan
   Adreno-path bug vs proprietary-driver bug). This is a concrete upstream
   bug report waiting to be filed with a minimal repro.
3. *OpenCL*: ocl-icd finds no platform (Qualcomm ICD config via
   `$PREFIX/etc/OpenCL/vendors` + `OCL_ICD_VENDORS` both ineffective —
   likely Android linker-namespace restrictions on vendor libs), and
   loading Qualcomm's `libOpenCL.so` directly fails at `dlopen` because
   ggml-opencl binds `clCreateBufferWithProperties` (OpenCL 3.0), absent
   in this older driver.

Conclusion: on stock Termux + Adreno 650 proprietary driver, the CPU SDOT
all-variants path is the only working accelerator path, and remains the
practical optimum. GPU offload needs *both* a Termux vulkan-loader that
finds the system driver *and* a fix for the ggml-vulkan crash — after
which the `-ngl` sweep benchmark (full offload vs hybrid split) becomes
worth running. Until then, do not promise GPU speedups on this combo.

**Root causes pinpointed and fix submitted (2026-12-11, gdb + standalone
probes):**

1. BDA segfault: ggml enables buffer device addressing from the Vulkan 1.2
   feature bit but never enables `VK_KHR_buffer_device_address` (required
   on this Vulkan 1.1 device), and the core-name `vkGetBufferDeviceAddress`
   trampoline from the Android loader jumps to a null driver dispatch
   entry (pc=0 in `ggml_vk_create_buffer` during tensor load), while the
   `...KHR` alias works (standalone probe returns a valid address).
2. Timeline segfault: ggml-vulkan creates timeline semaphores
   unconditionally (`ggml_vk_create_timeline_semaphore`, device events),
   but this device exposes neither the Vulkan 1.2 feature nor
   `VK_KHR_timeline_semaphore` — the Android loader reports instance
   version 1.3 while the device is 1.1, so the existing instance-version
   check passes. Crash was pc=0 in `waitSemaphores` during tensor load at
   `-ngl >= 1`. Also, the first-device fallback re-added unsupported
   devices regardless of `ggml_vk_device_is_supported`.

Fix submitted as ggml-org/llama.cpp#34420 (fork branch
`vulkan-android-bda-timeline-fix`, one file). Maintainer response so far:
devices must support Vulkan 1.2 (the existing instance-version check does
not catch Android loaders whose instance version exceeds the device
version). An amendment replacing the per-feature timeline check with an
explicit device `apiVersion >= VK_API_VERSION_1_2` requirement is prepared
locally (commit `74a53a7` in `~/llama-cpp-upstream`, not pushed, tested on
device with the same graceful decline) and is pending the maintainer's
preference before pushing. The submitted PR currently: enable
`VK_KHR_buffer_device_address` when supported, prefer the KHR entry point
in the dispatcher, require timeline semaphore support (feature or KHR
extension) in `ggml_vk_device_is_supported`, and make the fallback respect
that check. Before: segfaults at tensor load (both `-ngl 0` and `-ngl 1`
paths). After: backend declines the device, CPU fallback completes,
exit 0 at `-ngl 0` and `-ngl 99`.

Remaining separate issue: with only the BDA part applied locally,
execution reached compute and then failed with
`createComputePipeline: ErrorUnknown` for `matmul_quant_f32_f16acc_aligned_1`
(Q4_K_M prompt path). That matches the specialization-constant failure
class already tracked upstream in #28635 (Adreno 830, `mul_mat_vec_q4_k`
family; works without `VkSpecializationInfo`, fails with it at
`BLOCK_SIZE >= 32`; Turnip unaffected); an Adreno 650 data point was added
there. The shaderc-version theory in that issue was retracted by its
author (byte-identical SPIR-V across NDKs), so cloud/codespace rebuilds
do not change this — and a codespace (x86, no Adreno GPU) cannot repro
any of these driver bugs anyway. Local incremental rebuilds (~50 s for
ggml-vulkan) remain the right loop for this device-specific work.

**Update path that works today: Mesa Turnip (MFAC) Vulkan 1.3, unrooted.**
The stock proprietary stack is frozen (vendor API 30, device
`apiVersion` 1.1.128, no APEX graphics update, no root), but the Adreno
650 hardware itself runs Vulkan 1.3 under Mesa Turnip: both upstream
`mesa-vulkan-icd-freedreno` 26.3.2 and MFAC Mesa 27-devel (Termux
overlay, with a KGSL backend) enumerate `Turnip Adreno (TM) 650` at
`apiVersion 1.3.363/1.3.368` via the generic Khronos loader
(`VK_ICD_FILENAMES`), no install required for testing (extracted `.deb`s
under tmp + `LD_LIBRARY_PATH`). Differences matter: upstream Turnip
enumerates but loses the device on first submit against the stock KGSL
kernel (it expects the MSM DRM winsys); MFAC's KGSL backend submits
successfully. Turnip exposes timeline semaphores, buffer device
addressing, FP16 and integer-dot-product, but not
`storageBuffer8BitAccess` (which Mesa's compiler handles regardless).

Measured on-device (Qwen2.5-0.5B Q4_K_M, termuxsim build, single runs,
not yet the full cooled interleaved protocol):

| Config | pp512 | tg128 | Note |
|---|---:|---:|---|
| CPU all-variants (reference medians) | 86.6 t/s | 33.2 t/s | `bench/RESULTS.md` |
| Turnip MFAC, `-ngl 99` | 290 t/s | 2.7 t/s | decode latency-bound |
| Turnip MFAC, `-ngl 0` | 266 t/s | 41.5 t/s | scheduler hybrid: prompt matmuls on GPU, decode stays on CPU |

Full-offload decode cost is latency, not compute: ~100 ms fixed per token
plus per-layer cost, unaffected by integer-dot on/off, CPU thread count,
or async mode (all tested). At `-ngl 0` the scheduler's batch-size
placement keeps batch-1 decode on CPU SDOT while large-batch prompt
matmuls run on the GPU, which is the practical optimum found so far.
Caveats: MFAC is a third-party Termux overlay fork (Mesa 27-devel
snapshot), shader-compile warmup affects first runs, and a single
9-second burst already reached 73.5 °C — publication-grade numbers still
need the cooled interleaved protocol. Proper install path for repeatable
use: `pkg install vulkan-loader-generic mfac-mesa` (verify apt picks the
generic loader, not the `vulkan-loader-android` stub) plus
`VK_ICD_FILENAMES` pointing at the MFAC ICD JSON.

**Correction (correctness check, same day): the Turnip numbers above are
invalid as quality measurements.** Perplexity on MFAC Turnip is 151936.0
(uniform-random; CPU reference 1.0274 on the same text), with and without
integer-dot, and identical with the unpatched ggml-vulkan binary (so the
#34420 patch is not the cause). `test-backend-ops -o MUL_MAT` on MFAC
Turnip: all float types pass (bf16/f16/f32 185/185), while quantized
types fail en masse (q6_K 29/29, iq/q1/q2/q3/mxfp4/nvfp4 ~100%, q4_K 4/55
at the n=9 matmul shapes). Root cause narrowed: Turnip on Adreno 650
reports `storageBuffer8BitAccess=false` and no `VK_KHR_8bit_storage`,
while ggml's quantized shaders declare that capability; Mesa accepts
pipeline creation but the packed loads compute garbage (float paths,
which do not need 8-bit storage, are correct). Forcing wave64 via
`FD_DEV_FEATURES=supports_double_threadsize=0` device-loses on both
Turnip stacks. Upstream context: #33922 (Turnip a6xx integer-dot wrong
results, Mesa ir3 bug), #33929 (Adreno 6xx Turnip decode 1.8 t/s on
master vs 25 t/s with a local patch stack), #25734 (subgroupSize=128
warptile bug, fixed for f16 mul_mm in #27726). Until quant correctness
is fixed (in Mesa ir3, or by gating quant pipelines on the feature in
ggml), CPU SDOT remains the only correct fast path on this device, and
the 266/290 t/s prompt figures must not be cited as valid throughput.

**Update: Mesa patch built and tested on device (same day).** A minimal
Mesa patch against the MFAC (lfdevs) tree — `storage_8bit = True` for
`a6xx_gen3` in `freedreno_devices.py`, descriptor-index offset +2 in
`tu_shader.cc` for the `[R16, R32, R8]` slot layout without isam.v, and
the matching assert relaxation in `tu_descriptor_set.cc`
(`docs/patches/mesa-a6xx-gen3-8bit-storage.patch`, built via TUR’s build
system in GitHub Actions) — makes the driver report
`storageBuffer8BitAccess = true` and fixes the matvec quant paths:
`test-backend-ops` MUL_MAT failures drop from 485 to 64, with all
remaining failures at the n>8 matmul shapes (the int-dot class from
#33922, errors ~1.0). The suite later aborts with device-lost on a
large-shape case (register-limit/hangcheck territory, cf. #33929), so
it does not run to completion yet. With integer-dot also disabled
(`GGML_VK_DISABLE_INTEGER_DOT_PRODUCT=1`, the #33922 gate), the full
stack is correct end-to-end: perplexity 1.0277 (CPU 1.0274) and
llama-bench `-ngl 0` pp512 130.9 / tg128 41.5 t/s (single runs; CPU
all-variants medians are 86.6 / 33.2). Publication-grade protocol
medians (2026-12-12, `docs/llvm23/mesa-bench-2026-12-12.md`): GPU
hybrid pp512 128.72 / tg128 31.19 vs CPU 92.80 / 30.50 — prompt gain
is real and consistent, generation is equal within noise (the 41.5
single-run was a good draw, not a median). Conclusion: a6xx hardware does
support typed 8-bit SSBO loads — Mesa’s per-generation prop gate, not
the silicon, was the blocker for quant compute. Proper upstreaming
needs the Mesa change reviewed for the descriptor-layout assumptions
and the ggml int-dot gate (#33922) for the remaining matmul shapes.

## LLVM 23.1.7 on Termux: local test build (in progress)

Installed toolchain is Clang 21.1.8; latest upstream LLVM is 23.1.7
(2026-12-02; 23.1.8 due 2026-12-15). In Termux, clang/lld/llvm are built
by `packages/libllvm` (+ `packages/flang`, version-locked to libllvm).
Upstream state at time of writing: PR #29045 (→22.1.8, all-arch CI green,
stalled on maintainer final checks since Nov 2026) and draft PR #32727
(→23.1.3, builds failing on all arches; maintainer wants 22 landed
first). Per local-phone-only decision: direct jump 21.1.8 → 23.1.7 in
our own fork recipe (`docs/patches/termux-libllvm-23.1.7.patch`,
applied to upstream master in GitHub Actions, mirroring upstream
`packages.yml`). No upstream PR.

Recipe changes vs master: version/SHA bumps (src tarball
`dad1251b…923c`, Linux-X64 `18d3b71c…48d78` for flang), drop
`TERMUX_PKG_REVISION=3`, `compiler-rt;openmp` move from
`LLVM_ENABLE_PROJECTS` to `LLVM_ENABLE_RUNTIMES` (mandatory in 23:
openmp projects mode is a hard error upstream), refresh
`clang-Options-Options.td` (renamed upstream), `lld-ELF-Relocations`,
`lldb-ArchSpec` patches (from #32727). Two further bugs found and fixed
at recipe-patch level:

1. **Runtimes `-resource-dir` injection breaks configure** (the #32727
   all-arch failure). LLVM's `LLVMExternalProjectUtils` cross branch
   forwards `-DCMAKE_*_FLAGS_INIT=-resource-dir=<main build>/lib/clang/23`
   to the runtimes sub-build. Termux cross-compiles runtimes with the
   **NDK Clang 21**, not the just-built Clang 23, whose builtin headers
   then fail (`Detecting C compiler ABI info - failed` → every feature
   test fails → `Could NOT find Threads`). Proven by standalone
   configure variants in the Termux docker (diag runs
   48868578270/48869816126/48871054790): only the no-resource-dir
   variant configures (rc=0); linker form, target triple and system
   name toggles are innocent (multi-word `CMAKE_LINKER` also innocent —
   disproven by mini-CMake experiment). Fix: Termux patch file
   `llvm-cmake-modules-LLVMExternalProjectUtils.cmake.patch` clearing
   the injection (`-DCMAKE_${type}_FLAGS_INIT=`).
2. **Generated `omp.h` not found by libomp compile** (build run
   48872436893 reached 9730/10710 targets, then
   `kmp_csupport.cpp: error: unknown type name 'omp_access_t'`).
   In bootstrapping builds the generated LLVM-23 `omp.h` (defines
   `omp_access_t`) goes to the main-build resource dir, previously
   found implicitly via the injected `-resource-dir`; with that
   cleared, NDK Clang 21's stale resource `omp.h` (no `omp_access_t`)
   wins. First fix attempt (add `${LIBOMP_HEADERS_INTDIR}` to libomp
   `include_directories`, diag Variant F: `kmp_csupport.cpp`
   compiles) failed in full build run 48925959127 — putting the whole
   clang-23 resource include dir on `-I` shadows the resource
   `stdint.h` wrapper and breaks Bionic `sys/types.h` in every libomp
   TU (`uint32_t` unknown; diag missed this because its fake resource
   dir contained only the generated headers). Final fix: Termux patch
   `openmp-runtime-src-CMakeLists.txt.patch` generating the headers
   into libomp's own binary dir (`LIBOMP_HEADERS_INTDIR` =
   `CMAKE_CURRENT_BINARY_DIR`, already first on the include path;
   install rules still copy them to the resource destination).
   Upstream PR #156018 (2025) documents this exact conflict —
   foreign compiler + just-built resource headers "will conflict
   with CMAKE_CXX_COMPILER's internal headers" — and endorses
   `CMAKE_CURRENT_BINARY_DIR` ("what the OpenMP standalone build
   does") for that case; v2 applies the same choice to the
   bootstrapping+foreign-clang combination. Next-stage audit:
   docs-{llvm,clang}-man targets, LLDB python relative-path args and
   `MLIR_INSTALL_AGGREGATE_OBJECTS` all still exist in 23.1.7;
   `FLANG_ENABLE_FLANG_RT` already existed in 21.1.8 and Termux's
   standalone flang configure path is unaffected.
   Diag Variant F also needs `CMAKE_SYSTEM_NAME=Android` (forwarded
   by the real build) for the nl_types stub include (`ANDROID` var);
   without it `kmp_i18n.cpp` `catopen` errors are a diag artifact.

Research (2026-12-12, three directions): (1) Upstream: the
`-resource-dir` injection came from PR #87330 (2024) for just-built-
Clang bootstrapping; 2026 history shows ongoing churn forwarding
variables to runtimes sub-builds (`CMAKE_SYSTEM_NAME` passthrough
#203504 reverted twice, ZLIB/Python passthrough fixes) — sub-configure
variable loss is a known upstream pain point. LLVM issue #87026
(RISC-V) reports the same class: runtimes-mode OpenMP "cannot find
Threads" while the main build finds them; workaround was explicit
`RUNTIMES_CMAKE_ARGS` sysroot flags. (2) Other packagers: conda-forge
ships llvm-openmp 23.1.7 via a *standalone* runtimes build with full
cross-toolchain args against a prebuilt target LLVM; AOSP builds
libomp with stage-2 (just-built) Clang, so the upstream assumption
holds there. Nobody builds bootstrapped runtimes with a foreign
NDK Clang in-tree except Termux. (3) Termux precedent: the flang
recipe already builds flang-rt as a standalone runtimes build through
`termux_step_configure_cmake` with the Termux Clang — the working
pattern if bootstrapping patches keep failing (fallback: restructure
compiler-rt/openmp as standalone runtimes steps like flang-rt/conda).

3. **Runtimes sub-build never receives `CMAKE_SYSTEM_NAME=Android`**
   (build run 48933436981 with fix v2: passed libomp header stage,
   failed at `kmp_i18n.cpp: error: use of undeclared identifier
   'catopen'` at API 24). Termux's nl_types stub patch adds its
   include dir under `if(ANDROID)`; the bootstrapping sub-configure
   defaults to host Linux system name (ExternalProject forwards
   compilers/toolchain triple but not system name — the class of
   forwarding loss upstream #203504 tried to fix), so the stub
   header is missed and Bionic's API-24 `nl_types.h` (catopen is
   API 26+) leaves the calls undeclared. It worked in projects mode
   because the main build has `CMAKE_SYSTEM_NAME=Android`.
   Fix: forward `-DCMAKE_SYSTEM_NAME=Android
   -DANDROID_PLATFORM_LEVEL=$TERMUX_PKG_API_LEVEL
   -DCMAKE_SYSTEM_VERSION=$TERMUX_PKG_API_LEVEL
   -DCMAKE_SYSTEM_PROCESSOR=<arch>` via `RUNTIMES_CMAKE_ARGS` in
   `libllvm/build.sh` pre_configure. All three are required:
   SYSTEM_VERSION for Android-Determine's API integer check (build
   run 48947465856 died there at runtimes configure), PROCESSOR so
   arch/ABI detection yields arm64-v8a/aarch64 instead of falling
   back to arm/armeabi/armv5te (build run 48957648583 died with
   `LIBOMP_ARCH = '' unknown` after every OpenMP flag test failed
   under the wrong arch target).
   Diag Variant H validated first (bootstrapping configure rc=0,
   omp build rc=0, `kmp_i18n.cpp` compiles); fallback remains the
   standalone-runtimes restructure (diag Variant G passed:
   standalone configure + omp build rc=0 with full Termux-style
   args).

Predictive audit for the post-compile stages (no failures
expected): LLVM 23 removes the `bugpoint` tool (explicit in the
llvm subpackage) and adds `llubi`, `llvm-cas`, `llvm-ir2vec`,
`llvm-offload-{binary,wrapper}`, `clang-ssaf-*` — missing/unmatched
subpackage files are warning-only in Termux massage
(`termux_create_debian_subpackages.sh`: "WARNING: tried to add …
but could not find it"), and the `bin/llvm!(…)` extglob captures
the new llvm-* tools; strays (`llubi`, `yaml2macho-core`) land in
the main libllvm deb harmlessly. Docs-man targets, LLDB python
args, MLIR aggregate option all verified still present in 23.1.7.
Undefined-symbol massage checks are warn-by-default in this recipe.
PR CI (14 Dec) exposed one more, on arm only: compiler-rt builtins
VFP assembly fails under `-mfloat-abi=soft` (the `__ARM_FP` check
runs with `CMAKE_C_FLAGS`, where the Android default is softfp, so
VFP sources are kept, but TARGET flags use soft and the assembler
rejects FP registers). Fix: per-source
`-mfpu=vfpv3-d16 -mfloat-abi=softfp` for the VFP assembly files
(`compiler-rt-lib-builtins-arm-vfp-softfp.patch`, validated locally
with the exact CI flag order); same fix applies to 22.1.8 arm
builds on the current NDK toolchain.
PR CI also failed i686/x86_64 in i386 builtins (`divxc3.c`: unknown
`xf_float`). Root cause: per-target runtimes builds construct the
default triple as linux (e.g. `i686-unknown-linux-gnu`), so
compiler-rt's top level never sets `ANDROID` from the triple and
the `if(NOT ANDROID)` gates wrongly include the 80-bit long double
sources that cannot compile on Android. Fix: detect Android from
any variable the sub-build sets (`ANDROID_PLATFORM_LEVEL`, system
name, triples) and gate all three x86 appends on it
(`compiler-rt-lib-builtins-android-x86-gate.patch`; validated by
direct `divxc3.c` compile failure at API 24 and CMake condition
evaluation). The branch was also squashed to a single
`bump(libllvm/flang): 21.1.8 to 23.1.7` commit per maintainer
request. Next 32-bit layer: interception's OFF_T check ran
unconditionally on Android, failing with `_FILE_OFFSET_BITS=64`
(LFS64 `off_t` is 8 bytes vs internal `OFF_T` 4 bytes on ILP32).
Fix: drop the `SANITIZER_ANDROID` clause so the check depends
only on `_FILE_OFFSET_BITS`
(`compiler-rt-lib-interception-android-lfs64.patch`,
snippet-proven).

4. **Per-target runtime dir layout mismatch** (caught by extracted-deb
   test of the first successful build, run 48967197706): the LLVM 23
   driver resolves compiler-rt under `lib/clang/23/lib/<triple>/`
   (`libclang_rt.builtins.a`, no suffix — `ToolChain.cpp`
   `getRuntimePath`/`getFallbackAndroidTargetPath`), but the build
   defaults `LLVM_ENABLE_PER_TARGET_RUNTIME_DIR` OFF for Android
   (default ON only for `BSD|Linux|OS390|AIX`), installing to
   `lib/linux/libclang_rt.builtins-aarch64.a` — linking fails on
   an installed toolchain. Fix: force
   `-DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON` in the recipe (diag J:
   standalone PER_TARGET=ON configure installs
   `lib/<triple>/libclang_rt.builtins.a`), update the
   libcompiler-rt subpackage glob to `lib/clang/*/lib/*/` and its
   ndk-multilib RT_PATH to the per-target dir. Symlink experiment
   on extracted debs confirmed contents are otherwise compatible.

Outcome: build v7 (run 48984910203) succeeded (21:53 IST, all
fixes); 10 debs, 221MB total. Extracted-deb tests
(`docs/llvm23/test-clang23.sh 48984910203`, clean staging
root): Clang 23.1.7 runs, C hello compiles/links/runs via direct
driver and triple wrapper (per-target builtins path verified),
C++23 hello with libc++ works, ASAN hello works. Installed via
dpkg the same evening (21:58 IST): system clang/clang++/lld/
llvm-config all 23.1.7; installed-toolchain checks pass with no
extra flags (OpenMP hello runs on 8 threads, C++23 and ASAN
hellos run); patched MFAC Mesa still enumerates Vulkan 1.3.368
with storageBuffer8BitAccess=true against libLLVM 23. Rollback:
apt reinstall 21.1.8-3 core packages. Flang follow-on: first
attempt failed in flang-rt standalone build —
`allocator-registry.h` (new in 23) calls `std::aligned_alloc`,
unavailable in Bionic before API 28 (Termux API is 24;
`posix_memalign` is available). Fix: Termux flang patch 0006
using the posix_memalign branch for `__ANDROID_API__ < 28`,
validated locally with installed Clang 23 (unpatched header
reproduces the error, patched compiles/links/runs aligned);
shipped in the full `docs/patches/termux-libllvm-23.1.7.patch`
overlay (single overlay for both workflows; the libllvm
workflow is manual-dispatch-only so flang-only changes don't
retrigger its 2h build). Also found
at post_make_install: standalone flang-rt in 23 installs
`libflang_rt.runtime.a` under the per-target resource layout
(`lib/clang/23/lib/<triple>/`), not the recipe's hard-coded
`flang-rt/lib/` path — recipe now locates it by name. Also:
module sources moved to `flang-rt/lib/runtime/*.f90` (copy
path updated) and include `magic-numbers.h` via a repo-relative
path that only resolves in-tree — post_make_install rewrites it
to the installed path and postinst generation passes
`-I$PREFIX/include` (validated in extracted deb: all 13 modules
generate, Fortran hello with `ieee_arithmetic` runs). Next layer
(diag K/L/M/N): flang-rt Fortran modules compiled as host
x86_64 — the recipe's flang-new wrapper passed through `-cpp`
preprocess invocations without `--target` (ELF-machine probes:
passthrough→x86_64, with-target→AArch64), and the standalone
runtimes configure defaulted its target triple to the host.
Fixes validated by diag N (flang-rt-mod builds rc=0, correct
aarch64 module dir): wrapper adds `--target` also for `-cpp`
(only `-fc1` passes through), and recipe forces
`LLVM_DEFAULT_TARGET_TRIPLE`/`LLVM_HOST_TRIPLE` to the Android
target in `__flang_build_runtime` (in the full overlay).
Two further post_make_install layout updates (local
refinements, not yet pushed to PR #34225):
`libflang_rt.runtime.a` is located by name (per-target resource
layout in 23), and module sources are copied from
`flang-rt/lib/runtime/*.f90` (`flang/module/` was removed in the
flang-rt split). Outcome: flang build run 49128535662 succeeded
(00:09 IST 14 Dec); extracted-deb test passes end-to-end —
deb postinst carries the `-I` flags, module sources carry the
rewritten include, all 13 postinst modules generate, and a
Fortran hello using `ieee_arithmetic` compiles/links/runs.
Installed via dpkg 07:11 IST 14 Dec: postinst generated all
13 modules on-device (26 .mod/.f18.mod files), installed
`flang-new` 23.1.7 compiles/runs the same hello with no extra
flags. Rollback: dpkg -r flang. Flang microbench (Fortran
scalar transcendentals + array loops, -O2): compile medians
0.66s (flang23 native) vs 0.68s (gfortran15 in proot) — parity;
runtime medians 0.78s vs 1.23s — flang23 binary faster, though
confounded by Bionic-vs-glibc libm and proot exec overhead
(checksums agree).

Compile-speed check (installed 23 vs extracted 21.1.8, interleaved,
same flags/workloads, phone): synthetic 300-template TU medians
2.43s (23) vs 2.30s (21); llama.cpp `common/arg.cpp` medians
27.13s (23) vs 26.79s (21). Compile-time parity within noise.
Generated-code A/B (llama.cpp all-variants, same flags, interleaved
cooled rounds, Qwen2.5-0.5B Q4_K_M `-p 512 -n 128 -t 4 -r 3`):
prompt medians 83.08 (23) vs 82.36 (21) t/s — parity, 23 ahead in
all 3 paired rounds by 1–21%; generation medians 33.16 vs 24.34 —
direction favors 23 (ahead 2/3 rounds) but ranges overlap widely
(23: 26.5–36.6, 21: 21.2–37.4), so tg is suggestive, not conclusive.
No regression from Clang 23; possible small gain. Microbench
runtime (FP/int8/FMA mix): 1.82s (23) vs 1.87s (21) medians. Post-build: `docs/llvm23/test-clang23.sh <run-id>` extracts
debs to a staging root and tests clang-23 (version, resource dir,
C/C++/ASAN compiles) before any `dpkg` install; rollback is
`apt install libllvm=21.1.8-3 clang=21.1.8-3 llvm=21.1.8-3
lld=21.1.8-3 libcompiler-rt=21.1.8-3`. Only the core 21.1.8 packages
are installed on this phone (no flang/llvmlite), so local install risk
is mainly mesa-family libLLVM soname. Flang (version-locked) is a
follow-on build once libllvm 23 debs install cleanly. Subpackage
includes are glob-heavy; preliminary audit expects LLVM 23's new
binaries to categorize correctly.

22.1.8 side build (2026-12-14): based on termux#29045's diff
(version/SHA + Options.td rename + ArchSpec refresh; applies
cleanly to current master) plus the one transferable 23 fix —
`LLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON` + libcompiler-rt
glob/RT_PATH — because the 22 driver already uses the
per-target runtime-path logic (verified in 22.1.8
ToolChain.cpp, identical to 23). The runtimes-mode fixes
(Bugs #1–#3) do not transfer: 22 still builds openmp/compiler-rt
in projects mode. Flang 22 needs none of the 23 flang fixes
(module dir still `flang/module`, no `aligned_alloc` branch).
Recipe: `docs/patches/termux-libllvm-22.1.8.patch`, workflow
`build-libllvm22.yml`; extracted link test is the arbiter for
the per-target layout. Outcome: build succeeded (10:20 IST
14 Dec, 10 debs/212MB) and extracted tests pass (C/C++/ASAN
link+run, per-target builtins found) — PER_TARGET fix validated
for 22 as well. Flang 22 side-build (`build-flang22.yml`,
preinstalls the 22 libllvm debs) launched without any 23-specific
flang patches (module layout/allocator unchanged in 22);
extracted postinst-generation + hello test is its arbiter.
Outcome: flang 22 build succeeded (16:30 IST 14 Dec) and
extracted test passes — all 13 postinst modules generate with
the stock 22 recipe (symlinked opt/flang/include resolves the
relative magic-numbers include), Fortran hello with
`ieee_arithmetic` compiles/links/runs. No 23-specific flang
patches were needed, as predicted. Not installed over the
working 23.1.7 (would be a downgrade) pending explicit decision.

Upstream threads checked 2026-12-12 (read-only): Mesa #17241 got a
reply from pixelcluster — using unadvertised functionality is app-side
UB and Mesa intentionally does not guard it (closes the hard-fail
question), while Turnip `storageBuffer8BitAccess` support itself is
"a different story" (gen3 patch direction not dismissed; ggml-side
gate remains the app-side complement). ggml #34420 unchanged (awaiting
maintainer on apiVersion-gate form). Termux #29045/#32727 unchanged.
