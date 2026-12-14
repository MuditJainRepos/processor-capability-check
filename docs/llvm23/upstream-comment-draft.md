Draft comment for termux-packages#32727 (not posted; needs user confirmation)

---

I tested a direct 21.1.8 → 23.1.7 bump locally (aarch64 only,
device + GitHub Actions builds in Docker), since the draft builds
currently fail on all arches at the runtimes configure step. Four
separate issues in the bootstrapping-runtimes path, each isolated
with standalone configure experiments in the Termux Docker image:

1. `LLVMExternalProjectUtils` injects
   `-DCMAKE_*_FLAGS_INIT=-resource-dir=<main-build>/lib/clang/23`
   into the runtimes sub-build. Termux cross-compiles runtimes with
   the NDK Clang, not the just-built Clang, so compiler ABI detection
   fails (every feature test fails, "Could NOT find Threads").
   Fix: drop the injection (recipe patch to
   `llvm/cmake/modules/LLVMExternalProjectUtils.cmake`).

2. Generated `omp.h` lands in the just-built resource dir, which the
   foreign compiler either can't see (stale previous-version `omp.h`
   wins → `omp_access_t` unknown) or must not be given via `-I`
   (resource `stdint.h` wrapper then breaks Bionic `sys/types.h`).
   Fix: generate OpenMP headers into libomp's own binary dir
   (`LIBOMP_HEADERS_INTDIR = CMAKE_CURRENT_BINARY_DIR`), which is
   upstream PR #156018's endorsed approach for exactly this
   foreign-compiler case.

3. The sub-build never receives `CMAKE_SYSTEM_NAME` /
   `CMAKE_SYSTEM_VERSION` / `CMAKE_SYSTEM_PROCESSOR` (ExternalProject
   forwards compilers/target triple only): `ANDROID` var stays false
   (nl_types stub include missed → `catopen` errors at API 24),
   Android-Determine fails on empty `CMAKE_SYSTEM_VERSION`, and arch
   detection falls back to arm/armeabi (`LIBOMP_ARCH` unknown).
   Fix: forward all three via `RUNTIMES_CMAKE_ARGS` from the recipe.

4. LLVM 23's driver resolves compiler-rt under
   `lib/clang/23/lib/<triple>/libclang_rt.builtins.a`, but the build
   defaults `LLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF` for Android,
   installing to `lib/linux/*-aarch64.a` — an installed toolchain
   that cannot link. Fix: force
   `LLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON` (+ libcompiler-rt
   subpackage glob/RT_PATH update).

Flang additionally needs: wrapper must add `--target` also for
`-cpp` preprocess invocations (currently passed through → host
x86_64 semantics, `REAL(KIND=10)` errors), forced
`LLVM_DEFAULT_TARGET_TRIPLE`/`LLVM_HOST_TRIPLE` in the flang-rt
standalone build, `posix_memalign` on Android API < 28
(`std::aligned_alloc` unavailable; new in 23's allocator-registry),
`libflang_rt.runtime.a` located by name (per-target layout), and
module sources copied from their new `flang-rt/lib/runtime/`
location.

Also tested 21.1.8 → 22.1.8 (based on #29045 plus fix 4):
aarch64 libllvm+flang 22.1.8 build cleanly and pass extracted
link/postinst tests. Note fix 4 applies to 22 as well — 22.1.8's
driver already uses the per-target runtime-path logic (verified
in its ToolChain.cpp, identical to 23), so #29045 as-is would
produce a clang that cannot link (CI does not exercise linking
with the built compiler). Fixes 1–3 are 23-only (22 still builds
openmp/compiler-rt in projects mode), and flang 22 needs none of
the flang fixes above (module layout and allocator unchanged in
22).

With those, aarch64 libllvm+flang 23.1.7 build and install cleanly
on device (C/C++/OpenMP/ASAN/Fortran verified). Happy to rebase
onto 22 once #29045 lands (with fix 4 applied there too) and
update this PR to 23.1.7 with these fixes if useful — or open a
separate PR if you prefer.

(Investigated with AI assistance; all results above are from
on-device and CI builds of the patched recipes.)
