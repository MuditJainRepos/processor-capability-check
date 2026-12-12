# Fallback plan: standalone runtimes build for libllvm 23 (DRAFT, not applied)

Status: design only. Activate only if bootstrapping build run
48933436981 (fix v2) fails at/after the libomp stage. Diag Variant G
in `docs/llvm23/diag-runtimes-configure.sh` validates the standalone
configure + libomp build in ~10 min before any recipe change.

## Why standalone

Bootstrapping (`LLVM_ENABLE_RUNTIMES` from the main build) spawns the
runtimes sub-configure via `llvm_ExternalProject_Add`, which forwards
only compiler/tool paths and injects the just-built resource dir.
Termux's cross compiler is the NDK Clang, not just-built Clang, so two
upstream assumptions break (resource-dir injection poisons ABI
detection; generated `omp.h` lands in the just-built resource dir
where the foreign compiler either can't see it or shadows its own
builtin headers). Fix v2 patches those two spots.

Standalone runtimes builds (the flang-rt precedent in Termux's own
`packages/flang/build.sh`, and conda-forge's openmp feedstock) configure
`runtimes/` directly with full Termux toolchain args via
`termux_step_configure_cmake` — system name, find-root, `--target`
CFLAGS, sysroot all present, no ExternalProject forwarding, no
resource-dir injection. In standalone mode `LLVM_TREE_AVAILABLE` is
false, so `LIBOMP_HEADERS_INTDIR` naturally falls back to
`CMAKE_CURRENT_BINARY_DIR` (upstream PR #156018's endorsed path);
our openmp patch becomes unnecessary.

## Recipe sketch (libllvm/build.sh, only if activated)

1. Main configure: remove `compiler-rt;openmp` from
   `LLVM_ENABLE_RUNTIMES` (keep projects list as-is). Builtins still
   come from the main build's separate builtins external projects
   (`COMPILER_RT_USE_BUILTINS_LIBRARY=ON` unchanged).
2. New `termux_step_post_configure` (or a `__build_runtimes` helper
   called from `termux_step_make` before main build):
   - `termux_step_configure_cmake` with
     `TERMUX_PKG_SRCDIR=$TERMUX_PKG_SRCDIR/runtimes`,
     `TERMUX_PKG_BUILDDIR=$TERMUX_PKG_BUILDDIR/runtimes-standalone`,
     extra args `-DLLVM_ENABLE_RUNTIMES=compiler-rt;openmp
     -DOPENMP_ENABLE_LIBOMPTARGET=OFF -DLIBOMP_ENABLE_SHARED=FALSE
     -DCOMPILER_RT_USE_BUILTINS_LIBRARY=ON
     -DLLVM_BINARY_DIR=$TERMUX_PKG_BUILDDIR/main` (find_package LLVM/
     Clang against the main build tree).
   - Build with ninja (same `termux_step_make` machinery or explicit
     `ninja -j $TERMUX_PKG_MAKE_PROCESSES`).
3. Install: runtimes install rules write compiler-rt libs to
   `lib/clang/23/lib/<triple>` under the *main* install prefix
   (`CMAKE_INSTALL_PREFIX=$TERMUX_PREFIX` from Termux configure) and
   libomp to `lib/` + headers to `lib/clang/23/include/` — verify
   against subpackage globs (`libomp.a` in clang subpackage,
   `lib/clang/*/lib/linux/` in libcompiler-rt, `lib/clang/*/include/*.h`
   in clang). `compiler-rt` in standalone mode also builds builtins —
   may duplicate main-build builtins; set `-DCOMPILER_RT_BUILD_BUILTINS=ON`
   (default standalone) and drop reliance on main-build builtins, or
   keep `...=Off` + `COMPILER_RT_BUILD_BUILTINS` from main tree —
   decide from diag G results.
4. Keep fix #1 (ExternalProjectUtils) — still needed for the builtins
   external projects in the main build (same injection path), even
   though runtimes no longer use it.

## Validation gates before applying

- Diag Variant G: standalone configure rc=0 (ABI done, Threads found)
  and `--target omp` build rc=0 with SYSANDROID-equivalent args.
- Full GHA build: runtimes standalone steps complete, install tree
  contains `lib/clang/23/include/omp.h` with `omp_access_t`,
  `lib/libomp.a`, `lib/clang/23/lib/linux/libclang_rt.builtins-*`.
- Extracted-deb test (`docs/llvm23/test-clang23.sh`) incl. compiling
  with `-fopenmp` and linking/running an OpenMP hello.

## Quick-unblock alternative (if v2 fails and time matters)

Drop `openmp` from `llvm_runtimes` locally (compiler-rt only): proven
to build/link in all runs so far; loses `-fopenmp` support in the
local clang23 until the standalone restructure lands. Our workloads
(llama.cpp CPU, `GGML_OPENMP=OFF`) don't need libomp.
