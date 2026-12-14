# Session findings and wants (fork session, 2026-12-11/12)

Device: RMX3371 (Realme GT Neo 2 class), Snapdragon 870 / SM8250-AC, Kryo 585
(1×3.19 + 3×2.42 + 4×1.8 GHz), Adreno 650 (a6xx_gen3), ~5.6 GiB RAM pool,
Android 14 (SDK 34) on vendor API 30, Termux with clang 21.1.8.

Inherited context (parent session, already completed): ggml CPU all-variants
optimization proven (Termux PR termux/termux-packages#34111, aarch64-only,
+3/-2), CPU benchmarks (allvariants 86.6 pp / 33.2 tg t/s medians), cloud
builds via GitHub Actions (other session), repo at
MuditJainRepos/processor-capability-check @ 56c682d.

This session worked on: other libraries, local build speed, Rust alternatives,
HN speedups, storage cleanup, Vulkan/Turnip, Mesa root-cause and patch.

Confidence labels: PROVEN (measured here), INFERRED (strong evidence, not
directly isolated), UNTESTED (no data).

---

## 1. Other installed libraries: no second ggml-class miss (PROVEN)

- Full audit (`tools/audit_libraries.py --all`, snapshot in
  `docs/AUDIT_ALL_2026-12-11.md`): 291 distinct libraries. No proven miss
  besides ggml (already addressed by parent session).
- New flags were delegation false positives: `libk5crypto`,
  `libngtcp2_crypto_ossl` (both do crypto via OpenSSL).
- Spot checks: pixman already has 15,661 NEON vec ops; zlib's scalar
  `adler32` is faithful to upstream release 1.4 (NEON version exists only
  on unreleased `develop` — not a Termux omission); libpng NEON filters
  consistent with CMake default-on for aarch64.
- Large low-NEON libraries (selinux, readline, ldns, p11-kit, gssapi) are
  scalar by nature.

## 2. Local build speed on this phone (PROVEN, measured)

Workload: llama.cpp `llama-common` target (149 Ninja steps), generic flags.

| Config | Wall time |
|---|---:|
| Generic, ccache disabled, -j4 | 355.1 s |
| Native flags, ccache warm, -j4 | 40.3 s (121 hits / 16 misses) |
| Generic, ccache on, -j4 | 37.4 s |
| Generic, ccache on, -j8 | 38.6 s |

- ccache is the dominant factor (~8.8x wall clock incl. avoided sustained
  throttling). It was already active via ggml's global
  `RULE_LAUNCH_COMPILE=ccache` (`GGML_CCACHE` default ON); this session
  pinned `-DGGML_CCACHE=ON` explicitly in the three build scripts.
- Monster TU: `common/arg.cpp` = ~21 s compile vs 0.14-0.24 s ccache hit.
  That single TU dominates the critical path, which is why -j8 ~= -j4.
  Scripts keep `-j4`.
- Cross-build-dir ccache hits work without `CCACHE_BASEDIR` (forcing it
  changed the key and missed — rejected). Depend mode saves only
  ~0.16 s/hit (rejected: depfile caveats).
- Linker: mold 0.19 s vs lld 0.21 s on libllama-common link — negligible
  (rejected; installed mold 3.0.0 is itself the Rust rewrite).
- Thermal protocol that works: cool until temp <=52 C AND frequency caps
  restored (cpu4 2419200, cpu7 3187200 observed max). Temp alone misled
  once (contaminated 45.5 s run). Also check for parallel sessions' load.
- Cloud comparison (other session): GHA + sccache warm compile 13 s.
- Rejected after evidence: mold (above), depend mode, unity builds
  (H HN Inkscape data: parallel ninja beats unity at -O2/-O3 and
  incrementally ~50x; locally unity would fuse the 21 s monster TU),
  PCH (llama.cpp CMake has no toggle), CMake UNITY_BUILD (same reason).

## 3. Rust alternatives (evaluated, none adopted for this workload)

Device inventory: no rustc/cargo/sccache/wild installed; Termux apt has
binary `rust` 1.100.1, `sccache` 0.21.0, `glab-cli` (installed later),
`vulkan-loader-generic`, `mesa-vulkan-icd-freedreno`, `mfac-mesa`. No Cargo
projects in this repo or ~/Online-Build.

- sccache (Rust): cloud/CI only (already used there by other session);
  local-disk hits slower than ccache direct mode in published data;
  first-build overhead measured worse than no cache in one study.
- wild linker (Rust): desktop-only wins, filesystem-dependent, not in
  Termux apt, links here are 0.2 s — rejected.
- Cranelift backend: ~5-30% faster Rust dev codegen, nightly, slower
  runtime code; no Rust projects here — parked.
- cachepot: archived 2023, superseded by sccache. kache: new, dedup solves
  a disk problem we don't have (cache is ~93-106 MB).

## 4. HN speedup survey, last 2 years only (from 2024-12-11)

- Linkers: mold 3.0 Rust rewrite (HN 49963385), wild 0.6/0.9 updates —
  headline numbers are vs gold/bfd on GiB debug binaries; don't transfer
  to lld + release + MB-scale libs here.
- PGO is the strongest recent runtime evidence (Redpanda -47% p99.9,
  -15% CPU, HN 48051707; CachyOS distro PGO HN 50796052) but for
  frontend-bound server code; llama-bench here is NEON/memory-bound, so
  expected gain small. PGO test = open candidate (see Wants).
- Unity/PCH/distributed-ThinLTO/kache: nothing beats Ninja+ccache+-j4+
  cloud offload for this workload. No Termux/Android-specific build-speed
  threads found on HN.

## 5. Storage / memory cleanup (done)

- Freed ~575 MB (tmp experiment outputs after salvaging audit snapshot +
  A/B driver to branch; five finished bench build trees
  generic/native/nokleidi/lto/cloud = 286 MB, results preserved in
  bench/results; `apt-get clean` 270 MB). Kept: build-termuxsim (433 MB,
  Vulkan candidate), build-allvariants (111 MB, CPU baseline), ccache
  (106 MB, deliberately kept), llama.cpp-src, both models.
- ADB cache trim: paired wireless debugging (192.168.1.46:40605),
  `pm trim-caches 50G` reclaimed ~3 GB in 10 s (13G -> 16G free of 106G).
  Cache-only, app data untouched.
- RAM: nothing safe to free (Android-managed; processes are other
  session's services).

## 6. Vulkan on stock Qualcomm driver: TWO crashes, root-caused (PROVEN)

Device probe (proprietary): Adreno 650, device apiVersion 1.1.128,
instance version 1.3.0 (loader), fp16 yes, subgroup 64, NO
integer-dot-product, NO cooperative matrix, NO timeline semaphore
(feature false, ext absent), NO storageBuffer8BitAccess (feature false,
ext absent). Stock Termux never loads the backend: $PREFIX/lib/libvulkan.so
is a 22 KB Vulkan-1.0-only stub (vulkan-loader-android pkg); dlopen of
stock libggml-vulkan.so fails verbatim with
`cannot locate symbol "vkGetPhysicalDeviceFeatures2"` -> silent CPU fallback.

With system loader forced (shim), two independent segfaults (gdb, pc=0):

1. Buffer device address: ggml enables BDA from the Vulkan 1.2 feature
   bit but never enables VK_KHR_buffer_device_address (required on this
   1.1 device), and the core-name `vkGetBufferDeviceAddress` trampoline
   dispatches to a null driver-table entry. Standalone probes PROVE:
   core name crashes, KHR alias returns a valid address, with and without
   the extension enabled.
2. Timeline semaphores: ggml creates them unconditionally; device has
   neither feature nor extension; instance-version check (1.3 from
   loader) passes while device is 1.1. Crash in `waitSemaphores` during
   tensor load at -ngl>=1. Also found: first-device fallback re-added
   unsupported devices, bypassing ggml_vk_device_is_supported.

## 7. ggml fix submitted (PR #34420)

https://github.com/ggml-org/llama.cpp/pull/34420 (+35/-3, one file)
- Enable VK_KHR_buffer_device_address at device creation when supported.
- Prefer vkGetBufferDeviceAddressKHR in the dispatcher when resolvable.
- Require timeline semaphore support (feature or KHR ext) in
  ggml_vk_device_is_supported (+ zero-init vk12_features).
- First-device fallback respects the support check.

Maintainer (0cc4m) replied: "we require devices to support Vulkan 1.2."
We asked (comment, edited to include the would-be diff) whether an
explicit device apiVersion >= 1.2 gate is preferable. Amendment prepared
locally (commit 74a53a7 in ~/llama-cpp-upstream, tested: graceful decline,
exit 0 at -ngl 0/99) — HELD unpushed pending maintainer reply (user choice).
Capability-vs-version analysis: per-feature check is more precise
(accepts ext-complete 1.1 devices, rejects nonconforming 1.2); version
gate matches stated project policy and spec (timeline is mandatory on
conforming 1.2). Note: with version gate, BDA hunks become
defense-in-depth.

Separate local commit (e62908a, unpushed, user: keep local only):
gate quantized MUL_MAT/MUL_MAT_ID on storageBuffer8BitAccess
(device flag from vk12_features). Verified: restores correct perplexity
on Turnip (see section 8).

## 8. Turnip (Mesa) gives Vulkan 1.3 on this GPU — but quant math was wrong

- Upstream Mesa 26.3.2 Turnip: enumerates 1.3.363 unrooted, device-lost
  on first submit against stock KGSL kernel (expects drm/msm winsys).
- MFAC Mesa 27-devel (KGSL backend): enumerates 1.3.368, submits fine.
  Features: timeline=true, BDA=true, fp16=true, int-dot ext present,
  storageBuffer8BitAccess=FALSE, subgroup 64..128 (ggml reports warp 128).
- FIRST numbers (pp512 266-290 t/s) were INVALID: test-backend-ops shows
  float types pass 185/185; quantized types fail en masse (q6_K 29/29).
  Perplexity = 151936.0 (uniform random) vs CPU 1.0274. Identical garbage
  with UNPATCHED ggml binary -> PR #34420 patch exonerated.
- Full-offload decode ~2.7 t/s is latency-bound (~100 ms/token fixed +
  per-layer; unaffected by int-dot off, -t 1 vs -t 4, async off).
  At -ngl 0, scheduler hybrid (GPU prompt matmul / CPU decode) is the
  useful mode — with correct math it measured pp512 130.9 / tg128 41.5
  (single runs, int-dot off; see section 9).

## 9. Mesa patch: proper fix validated on device (PROVEN)

Root-cause chain (Mesa main + MFAC tarball code audit):
- ir3 routes 8-bit SSBO loads to typed LDIB only when
  `options.storage_8bit` (ir3_compiler_nir.c ~1990; comment: "isam also
  can't handle 8-bit loads"); descriptor R8 slot (tu_descriptor_set.cc)
  and index adjustment +1 (tu_shader.cc lower_ssbo_descriptor_instr) are
  likewise gated on props.storage_8bit, which is True only in a7xx_base.
- On a6xx (false): 8-bit loads take the isam path with an R16 descriptor
  -> garbage bytes. Float paths unaffected.

Patch (docs/patches/mesa-a6xx-gen3-8bit-storage.patch, applies clean to
MFAC tarball, built via TUR build system in our GitHub Actions
run 48859206774, ~11 min total):
1. freedreno_devices.py: `storage_8bit = True` in a6xx_gen3 only.
2. tu_shader.cc: descriptor index offset +2 for 8-bit accesses when the
   R32 slot exists (!has_isam_v; slots [R16, R32, R8]).
3. tu_descriptor_set.cc: relax assert (was: 8bit requires 16bit+isam_v).

Results on device (patched MFAC .so, unpatched ggml unless noted):
- vulkaninfo: storageBuffer8BitAccess = true
- test-backend-ops MUL_MAT: failures 485 -> 64; ALL remaining are n>8
  matmul shapes (integer-dot class, cf. #33922). Suite later aborts
  device-lost on a large-shape case (register-limit/hangcheck territory
  per #33929) — does not run to completion yet.
- Perplexity int-dot ON: no result (aborts in prompt matmul shapes).
  Int-dot OFF: PPL 1.0277 correct (CPU 1.0274), bench -ngl 0
  pp512 130.9 / tg128 41.5 t/s single runs.
- Conclusion: a6xx silicon supports typed 8-bit loads; Mesa's prop gate
  was the blocker. Remaining wrong-results class is Mesa ir3 integer-dot
  (dp2acc) — already tracked upstream (#33922 gate PR open by matsta10;
  Mesa issue 17155).

Mesa issue filed by user account (glab authenticated mudit999j):
https://gitlab.freedesktop.org/mesa/mesa/-/work_items/17241
Follow-up comment posted (note_3850186) with patch summary + questions
(gen3 scope vs silicon limits; +2 offset vs has_isam_v route;
spirv_to_nir hard-fail vs warn). No replies yet at dump time.
TUR PR for the patch: HELD local-only per user decision (patch preserved
in docs/patches/, builds via our Actions workflow .github/workflows/
build-mfac-patched.yml on this branch).

## 10. OpenCL: blocked at three layers (PROVEN)

1. ocl-icd cannot register Qualcomm ICD (linker namespace: vendor lib
   not accessible; with access, ICD lacks clIcdGetPlatformIDsKHR).
2. Direct vendor load: enumeration works (QUALCOMM Adreno), but ggml-opencl
   dlopen fails BIND_NOW on missing clCreateBufferWithProperties (3.0)
   and clGetKernelSubGroupInfo (2.1) — driver is OpenCL 2.0. Stubbing both
   (error-returning; call sites degrade gracefully) gets it loading.
3. Kernel compile then fails: `dot_acc_sat_4x8packed_ss_int`
   implicit declaration in Adreno compiler. Dead end without ggml-opencl
   target-version work. CPU path remains correct/fast enough.

## 11. Chip/architecture research summary

- SD870 = SM8250-AC; Kryo 585 (1xA77 3.19 + 3xA77 2.42 + 4xA55 1.8);
  Adreno 650 = a6xx_gen3 (Mesa: 3 CCU, GMEM 1MB+128K, cs_shared_mem 32K,
  reg_size_vec4=64, fibers 128*2*16, wave128 double-threadsize).
- Adreno arch: tile-based deferred rendering (FlexRender), GMEM on-chip
  tile memory, UBWC, UCHE unified L2 behind ldib/stib + texture L1, CCU
  color/depth caches, SQE command processor with per-stage register
  clusters/contexts. Wave128 + tight register file (~64 vec4 regs);
  FP16 double-rate needs wave128 (Chips and Cheese teardown of Adreno 640).
- a6xx generations in Mesa: gen1_low (610/612/702), gen1 (615-630),
  gen2 (640/680), gen3 (613/650), gen4 (642L-690). storage_8bit=True
  only in a7xx_base upstream.
- Proprietary Vulkan: 1.1.128 in every stock 650 build FauxVkDB tracks
  (2021-2025, all OEMs). Turnip reports 1.3.x on same silicon (FauxVkDB,
  emulator scene, our probes). Windows/Automotive a6xx_gen3/4 proprietary
  updates reportedly reached 1.2/1.3 (SBCwiki) — not SD870 phones.
- Others who dug here: llama.cpp #33929 (a6xx Turnip decode 1.8 vs 25 t/s
  patch stack: q4_0 repack biggest factor, lm_head >128MiB range CPU
  fallback, thread pinning --prio 2, ~43-register hang limit, 250ms
  hangcheck kills long submits), #33922 (ir3 dp2acc wrong int-dot
  results -> gate), #25734 (subgroup128 warptile WM>BM, fixed #27726),
  #28635/#29786 (Adreno 830 spec-constant pipeline failures; missing
  libllvm-qgl packaging abort), #5186 (2024 Adreno shader compile bugs),
  mesa-dev Jul 2026 (Igalia: ggml doesn't check VK_KHR_8bit_storage;
  SPIR-V warning non-fatal), Termux community (Freedreno KGSL since 2023,
  #15271, xMeM DRI3 #17561, MastaG proot PPA, MFAC/lfdevs KGSL fork),
  emulator scene (AdrenoTools Turnip 26.0.0 R8 for SD870/865; Qualcomm
  v615.77/v863.1 app-loadable packages), Qualcomm SD870 product brief
  (Vulkan 1.1 API support by spec).

## 12. Wants / open items (next steps, in dependency order)

1. Await replies: ggml PR #34420 (maintainer on apiVersion gate form;
   still no reply at last check 2026-12-12). Mesa #17241: REPLIED
   2026-12-11 (pixelcluster) — using unadvertised functionality is
   app-side UB, Mesa will not guard it (hard-fail question closed);
   Turnip storageBuffer8BitAccess support itself "a different story"
   (gen3 patch direction not dismissed). No duplicate issues; reply
   only via user.
2. If Mesa devs agree with patch approach: TUR PR for MFAC patch
   (tur/mfac-mesa/0023-*.patch from docs/patches/) and/or Mesa MR for
   upstream (gen3 enable + slot logic). Needs user confirmation per step.
3. ggml submissions held: (a) apiVersion amendment push (74a53a7, tested),
   (b) 8-bit quant gate PR (e62908a, tested; separate PR from #34420),
   (c) support #33922 (int-dot gate) rather than duplicating it.
4. Publication-grade bench of combined correct stack (patched Mesa +
   int-dot gate/off) vs CPU all-variants: DONE 2026-12-12 (see
   section 15): medians pp 128.72/tg 31.19 (GPU hybrid) vs
   92.80/30.50 (CPU) — prompt win real, decode equal within noise.
5. Decode-speed root causes not yet pursued (per #33929): q4_0 repack
   for Turnip a6xx, command-buffer reuse (#34011), --prio thread pinning,
   lm_head maxStorageBufferRange split (our lm_head: check size vs
   128 MiB Turnip limit), register-limit tile tuning.
6. Termux packaging proper fix: vulkan-loader-android stub lacks
   Vulkan 1.1+ symbols (dlopen error proven). Options: complete symbol
   forwarding in recipe, or document/depend on vulkan-loader-generic +
   VK_ICD_FILENAMES for Turnip. Separate Termux issue/PR if pursued.
7. Full test-backend-ops completion on patched Mesa (device-lost at
   large shapes — isolate case, check register counts via
   IR3_SHADER_DEBUG=disasm if needed).
8. PGO runtime experiment (candidate, low expected gain for this
   workload): instrumented build -> on-device training -> rebuild ->
   cooled interleaved bench.
9. Mesa spirv_to_nir hard-fail question (in #17241 follow-up): if devs
   prefer, a small Mesa MR to error instead of warn+miscompile on
   unsupported StorageBuffer8BitAccess.

## 13. Key artifacts

- Worktree branch: buildopt/local-build-speed (this file's commit)
- Docs: docs/LOCAL_BUILD.md (build-speed + Vulkan + Mesa sections),
  docs/AUDIT_ALL_2026-12-11.md, docs/mesa-issue-turnip-8bit-storage.md,
  docs/patches/mesa-a6xx-gen3-8bit-storage.patch
- Scripts: scripts/test_mfac_patched.sh, tools/build_ab_driver.py,
  tools/vkprobe.c (worktree), CI: .github/workflows/build-mfac-patched.yml
- Clones: ~/llama-cpp-upstream (PR branch vulkan-android-bda-timeline-fix:
  613133a submitted, 74a53a7 + e62908a local-only), ~/mesa-upstream (sparse)
- Extracted test envs (tmp, ephemeral): turnip-inspect/ (depsroot loader+
  vulkaninfo+deps, mesa/mfac stock ICDs, patched-root/, icd/*.json,
  correctness/sample6.txt, tbo-*.log), mesa-research/ (MFAC tarball,
  orig/patched-src, mesa-a6xx-8bit.patch = same patch as docs/patches/)
- Patched driver artifact: GHA run 48859206774 (mfac-patched-debs-<sha>)
- External: ggml PR #34420, Mesa issue #17241 (+note_3850186),
  upstream #33922/#33929/#25734/#28635, Termux PR #34111 (parent session)

## 14. Caveats (what is NOT established)

- No other GPU/driver/OS tested for any fix (Turnip/proprietary on 650,
  this loader/driver version only). Upstream CI on PRs not yet run
  (labeler only at last check).
- Mesa patch hardware support validated only on Adreno 650/gen3 via
  MFAC build; gen4/other a6xx scope untested. Full tbo suite still
  aborts device-lost at large shapes (cause not isolated).
- Combined-stack bench numbers were single runs at first dump;
  protocol medians now exist (section 15) — prompt gain real,
  decode within noise. Still single-device/single-model.
- Stock-loader failure mechanism proven by dlopen error text; exact
  stub contents beyond symbol list not fully reverse-engineered.

---

## 15. Update 2026-12-13/14: LLVM 23.1.7 + Flang installed; 22.1.8 validated

Full detail in `docs/LOCAL_BUILD.md` (LLVM 23 section).
Artifacts: `docs/patches/termux-libllvm-23.1.7.patch`,
`docs/patches/termux-flang-23.1.7.patch`,
`docs/patches/termux-flang-buildsh-23.patch`,
`docs/patches/termux-libllvm-22.1.8.patch`, workflows
`build-libllvm23.yml`, `build-flang23.yml`, `build-libllvm22.yml`,
`build-flang22.yml`, diag harness `docs/llvm23/diag-runtimes-configure.sh`
(variants A–N), `docs/llvm23/test-clang23.sh`,
`docs/llvm23/install-libllvm-debs.sh`,
`docs/llvm23/standalone-runtimes-plan.md` (fallback, not needed),
`docs/llvm23/upstream-comment-draft.md` (HELD, not posted),
`docs/llvm23/mesa-bench-2026-12-12.md`.

- **Toolchain outcome:** Termux libllvm+flang bumped 21.1.8 →
  23.1.7 directly (local only, no upstream PR). Four root causes
  in the bootstrapping-runtimes path (resource-dir injection;
  generated omp.h location; system name/version/processor
  forwarding; per-target runtime-dir layout) plus three flang
  fixes (wrapper -cpp target loss, forced default/host triple,
  posix_memalign below API 28 + module-source/include paths).
  Each isolated in the Docker diag harness before recipe changes.
  Installed and verified on device: clang/clang++/lld/llvm-config
  23.1.7, OpenMP (8 threads), C++23, ASAN, Fortran hello with
  ieee_arithmetic (postinst generates all 13 modules).
- **22.1.8 side-build (validated, NOT installed):** based on
  termux#29045 + PER_TARGET fix only. Libllvm builds and passes
  extracted tests; flang builds and passes extracted postinst+
  hello tests with no 23-specific patches. Key transfer finding:
  PER_TARGET fix is also required by #29045 (22 driver already
  per-target; CI never links with the built compiler).
- **Benchmarks:** compile-time parity 23 vs 21 (synthetic TU
  2.43s vs 2.30s; arg.cpp 27.13s vs 26.79s medians); runtime
  microbench 1.82s vs 1.87s; llama.cpp A/B (all-variants,
  interleaved cooled): pp 83.08 vs 82.36, tg 33.16 vs 24.34
  (medians; tg ranges overlap — suggestive, not conclusive);
  flang vs gfortran15-in-proot: compile parity 0.66s vs 0.68s,
  runtime 0.78s vs 1.23s (libm/proot confounds noted).
- **Mesa protocol bench (want #4, done):** GPU hybrid pp128.72/
  tg31.19 vs CPU pp92.80/tg30.50 medians; PPL gate 1.0277.
- **Faster CI research:** Blacksmith/WarpBuild drop-in runners
  (~2x, 16-core ~35–50min builds est.), GitHub larger runners
  org-only, Cirrus shutting down, sccache for iteration retries.
  Not adopted yet (current builds are free standard runners).
- **Cleanup:** official LLVM23 extract in proot deleted (12G),
  staging deb copies/root trees deleted; ~15G free at last check.
  Kept: bench build trees, proot Ubuntu container (Clang 22 +
  GFortran 15 apt-installed), Mesa test roots, all logs/evidence.

Open items unchanged except as noted in section 12 updates:
ggml #34420 maintainer reply; Mesa patch upstreaming decision;
Termux #32727 draft comment held local-only; decode-latency,
test-backend-ops completion, PGO, vulkan-loader packaging remain
unstarted.

Postscript (2026-12-14 19:11 IST): findings comment posted on
termux#32727 (issuecomment-7700310909), then both branches
rebased onto current upstream master, pushed to
MuditJainRepos/termux-packages, and PRs raised:
#34224 (22.1.8 + PER_TARGET fix, based on #29045) and #34225
(23.1.7 with all fixes). Awaiting maintainer review/CI.
Follow-ups posted 2026-12-14: pointer comment on termux#29045
(PER_TARGET fix in #34224 cherry-pickable; issuecomment-7701459097)
and upstream llvm-project issue #252289 (flang-rt aligned_alloc
on Android API<28, posix_memalign fix; precedent #75718).
Later same day: duplicate PR #34224 closed, both findings
comments (#32727 + first #29045 note) deleted, replaced by one
consolidated comment on #29045 (issuecomment-7701970444)
presenting the PER_TARGET fix for cherry-picking; #34225
(23.1.7) remains open.
