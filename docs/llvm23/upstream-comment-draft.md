Posted 2026-12-14 on termux-packages#32727 (issuecomment-7700310909), then deleted same day and replaced by a consolidated comment on #29045 (issuecomment-7701970444) after closing duplicate PR #34224. Original draft below.

---

We're first-time contributors — please review this carefully.
We tested a direct 21.1.8 → 23.1.7 bump locally (aarch64 only,
device + CI builds) since the draft builds fail at the runtimes
configure step, and isolated four issues, each confirmed with
standalone configure experiments:

1. `LLVMExternalProjectUtils` injects
   `-resource-dir=<main-build>/lib/clang/23` into the runtimes
   sub-build, but Termux cross-compiles runtimes with the NDK
   Clang, not just-built Clang — ABI detection fails ("Could NOT
   find Threads"). Fix: drop the injection.
2. Generated `omp.h` lands in the just-built resource dir: the
   foreign compiler either finds a stale copy (`omp_access_t`
   unknown) or, if given that dir via `-I`, breaks on the resource
   `stdint.h` wrapper vs Bionic. Fix: generate into libomp's own
   binary dir (`LIBOMP_HEADERS_INTDIR`), per upstream #156018.
3. The sub-build never receives `CMAKE_SYSTEM_NAME/VERSION/
   PROCESSOR`: `ANDROID` stays false (nl_types stub missed →
   `catopen` errors), Android-Determine fails on empty
   `SYSTEM_VERSION`, and arch detection falls back to
   arm/armeabi (`LIBOMP_ARCH` unknown). Fix: forward all three
   via `RUNTIMES_CMAKE_ARGS`.
4. LLVM 23's driver expects compiler-rt at
   `lib/clang/23/lib/<triple>/libclang_rt.builtins.a`, but the
   build defaults per-target dirs OFF for Android — the installed
   toolchain cannot link. Fix: force
   `LLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON` (+ subpackage glob).
   **This also applies to #29045**: 22.1.8's driver has identical
   runtime-path logic, so it likely needs the same fix (CI doesn't
   exercise linking with the built compiler).

Flang additionally needs: wrapper `--target` also for `-cpp`
invocations, forced default/host target triple, `posix_memalign`
below API 28, and its runtime lib/module paths updated for the
per-target layout and `flang-rt/lib/runtime/` move.

With these, aarch64 libllvm+flang 23.1.7 build/install cleanly
(C/C++/OpenMP/ASAN/Fortran verified on device). We also validated
22.1.8 (based on #29045 + fix 4): builds and passes extracted
link/postinst tests; fixes 1–3 and the flang fixes are 23-only.

Happy to rebase onto 22 once #29045 lands and update this PR to
23.1.7, or open a separate PR if you prefer — please let us know
the preferred route, and please check our root-cause analysis
thoroughly before trusting any of it.

Disclosure: this investigation and the patches were produced with
AI assistance; all cited results are from our own device/CI builds
of the patched recipes.
