#!/bin/bash
# Diagnostic: reproduce the LLVM 23 runtimes-configure ABI failure from
# termux-packages#32727 inside the Termux package-builder docker.
# Runs standalone runtimes cmake configures with the exact compiler/tool
# arguments forwarded by LLVMExternalProjectUtils (taken from the CI log,
# run 39115823696), toggling one suspect variable per variant:
#   A exact replica (multi-word CMAKE_LINKER, unknown-vendor target,
#     -resource-dir FLAGS_INIT pointing at an empty lib/clang/23)
#   B A minus the -resource-dir FLAGS_INIT flags
#   C A with CMAKE_LINKER = first token only
#   D A with CMAKE_C_COMPILER_TARGET=aarch64-linux-android24 (no "unknown")
#   E A plus -DCMAKE_SYSTEM_NAME=Android -DCMAKE_SYSTEM_PROCESSOR=aarch64
# Prints the ABI-detection line + first CMakeError.log block per variant.
set -u
cd /home/builder/termux-packages || exit 1

echo "=== setup: tiny zlib build to populate standalone toolchain cache ==="
./build-package.sh -I -C -a aarch64 zlib > /tmp/zlib-build.log 2>&1 || true
tail -5 /tmp/zlib-build.log
TC=$(ls -d /home/builder/.termux-build/_cache/android-r*-api-24-v0 2>/dev/null | head -1)
# zlib is a Make package, so the cmake/ninja download caches are not
# populated and the builder image has no system cmake. Replicate
# termux_setup_cmake/termux_setup_ninja exactly (versions+SHAs from
# scripts/build/setup/termux_setup_{cmake,ninja}.sh on master).
CACHE=/home/builder/.termux-build/_cache
CMAKE_VER=4.5.1; CMAKE_SHA=83b71181fb62b4fe8f26067a9321448572e7a43bd04ff6c7f54a24c33698f16d
if [ ! -x "$CACHE/cmake-$CMAKE_VER/bin/cmake" ]; then
  curl -sL -o /tmp/cmake.tar.gz "https://github.com/Kitware/CMake/releases/download/v$CMAKE_VER/cmake-$CMAKE_VER-linux-x86_64.tar.gz"
  echo "$CMAKE_SHA  /tmp/cmake.tar.gz" | sha256sum -c - || exit 1
  tar -xzf /tmp/cmake.tar.gz -C /tmp
  mkdir -p "$CACHE"; rm -rf "$CACHE/cmake-$CMAKE_VER"; mv "/tmp/cmake-$CMAKE_VER-linux-x86_64" "$CACHE/cmake-$CMAKE_VER"
fi
NINJA_VER=1.13.2; NINJA_SHA=5749cbc4e668273514150a80e387a957f933c6ed3f5f11e03fb30955e2bbead6
if [ ! -x "$CACHE/ninja-$NINJA_VER/ninja" ]; then
  curl -sL -o /tmp/ninja.zip "https://github.com/ninja-build/ninja/releases/download/v$NINJA_VER/ninja-linux.zip"
  echo "$NINJA_SHA  /tmp/ninja.zip" | sha256sum -c - || exit 1
  mkdir -p "$CACHE/ninja-$NINJA_VER"; unzip -q -o /tmp/ninja.zip -d "$CACHE/ninja-$NINJA_VER"; chmod 755 "$CACHE/ninja-$NINJA_VER/ninja"
fi
export PATH="$CACHE/cmake-$CMAKE_VER/bin:$CACHE/ninja-$NINJA_VER:$PATH"
CMAKE_BIN=$(command -v cmake || true)
GEN="Ninja"
echo "TC=$TC"
echo "CMAKE_BIN=$CMAKE_BIN GEN=$GEN"
"$CMAKE_BIN" --version 2>/dev/null | head -1
[ -n "$TC" ] && [ -n "$CMAKE_BIN" ] || { echo "FATAL: toolchain/cmake missing"; ls /home/builder/.termux-build/_cache/ 2>/dev/null; exit 1; }

echo "=== download + extract LLVM 23.1.7 source ==="
mkdir -p /tmp/llvm23/mainbuild/lib/clang/23 /tmp/llvm23/mainbuild/NATIVE/bin
touch /tmp/llvm23/mainbuild/NATIVE/bin/llvm-config
cd /tmp/llvm23
if [ ! -f llvm-project-23.1.7.src.tar.xz ]; then
  curl -sL -o llvm-project-23.1.7.src.tar.xz \
    https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.7/llvm-project-23.1.7.src.tar.xz
fi
echo "dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c  llvm-project-23.1.7.src.tar.xz" | sha256sum -c - || exit 1
tar -xJf llvm-project-23.1.7.src.tar.xz
SRC=/tmp/llvm23/llvm-project-23.1.7.src
MB=/tmp/llvm23/mainbuild

run_variant() {
  local name="$1"; shift
  local linker="$TC/bin/ld.lld -L/data/data/com.termux/files/usr/lib -Wl,-rpath=/data/data/com.termux/files/usr/lib -Wl,--enable-new-dtags -Wl,--as-needed -Wl,-z,relro,-z,now --target=aarch64-linux-android24"
  local target="aarch64-unknown-linux-android24"
  local resflags=(
    -DCMAKE_ASM_FLAGS_INIT=-resource-dir=$MB/lib/clang/23
    -DCMAKE_C_FLAGS_INIT=-resource-dir=$MB/lib/clang/23
    -DCMAKE_CXX_FLAGS_INIT=-resource-dir=$MB/lib/clang/23
    -DCMAKE_MODULE_LINKER_FLAGS_INIT=-resource-dir=$MB/lib/clang/23
    -DCMAKE_SHARED_LINKER_FLAGS_INIT=-resource-dir=$MB/lib/clang/23
    -DCMAKE_EXE_LINKER_FLAGS_INIT=-resource-dir=$MB/lib/clang/23)
  local extra=()
  while [ $# -gt 0 ]; do
    case "$1" in
      NORES) resflags=() ;;
      LINKER1) linker="$TC/bin/ld.lld" ;;
      TARGET24) target="aarch64-linux-android24" ;;
      SYSANDROID) extra+=(-DCMAKE_SYSTEM_NAME=Android -DCMAKE_SYSTEM_PROCESSOR=aarch64) ;;
      PL24) extra+=(-DANDROID_PLATFORM_LEVEL=24 -DCMAKE_SYSTEM_VERSION=24) ;;
    esac
    shift
  done
  local B=/tmp/llvm23/bins-$name
  rm -rf "$B"
  echo "===== VARIANT $name (linker='$linker' target=$target res=${#resflags[@]}) ====="
  timeout 240 "$CMAKE_BIN" -G "$GEN" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_ASM_COMPILER=$TC/bin/clang \
    -DCMAKE_C_COMPILER=$TC/bin/clang \
    -DCMAKE_CXX_COMPILER=$TC/bin/clang++ \
    "-DCMAKE_LINKER=$linker" \
    -DCMAKE_AR=$TC/bin/llvm-ar -DCMAKE_RANLIB=$TC/bin/llvm-ranlib \
    -DCMAKE_NM=$TC/bin/llvm-nm -DCMAKE_OBJCOPY=$TC/bin/llvm-objcopy \
    -DCMAKE_OBJDUMP=$TC/bin/llvm-objdump -DCMAKE_STRIP=$TC/bin/llvm-strip \
    -DCMAKE_READELF=$TC/bin/llvm-readelf \
    -DCMAKE_C_COMPILER_TARGET=$target -DCMAKE_CXX_COMPILER_TARGET=$target \
    -DCMAKE_ASM_COMPILER_TARGET=$target \
    -DCMAKE_INSTALL_PREFIX=/data/data/com.termux/files/usr \
    -DCMAKE_SYSROOT=$TC/sysroot \
    -DLLVM_BINARY_DIR=$MB -DLLVM_CONFIG_PATH=$MB/NATIVE/bin/llvm-config \
    -DLLVM_ENABLE_WERROR=OFF -DLLVM_HOST_TRIPLE=$target \
    -DLLVM_HAVE_LINK_VERSION_SCRIPT=1 -DLLVM_USE_RELATIVE_PATHS_IN_DEBUG_INFO=OFF \
    -DLLVM_USE_RELATIVE_PATHS_IN_FILES=OFF -DLLVM_LIT_ARGS=-sv \
    -DPACKAGE_VERSION=23.1.7 -DCMAKE_EXPORT_COMPILE_COMMANDS=1 \
    -DCOMPILER_RT_BUILD_BUILTINS=Off -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_DEFAULT_TARGET_TRIPLE=$target -DLLVM_ENABLE_PROJECTS_USED=ON \
    -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF -DLLVM_BUILD_TOOLS=ON \
    -DLLVM_ENABLE_DOXYGEN=OFF -DCMAKE_C_COMPILER_WORKS=ON \
    -DCMAKE_CXX_COMPILER_WORKS=ON -DCMAKE_ASM_COMPILER_WORKS=ON \
    -DHAVE_LLVM_LIT=ON -DCLANG_RESOURCE_DIR= -DLLVM_LIBDIR_SUFFIX= \
    "${resflags[@]}" "${extra[@]}" \
    "-DLLVM_ENABLE_RUNTIMES=compiler-rt;openmp" \
    -DCOMPILER_RT_USE_BUILTINS_LIBRARY=ON -DOPENMP_ENABLE_LIBOMPTARGET=OFF \
    -DLIBOMP_ENABLE_ARM64X=OFF -DLIBOMP_ENABLE_SHARED=FALSE \
    -S "$SRC/runtimes" -B "$B" > "/tmp/llvm23/variant-$name.log" 2>&1
  echo "-- variant $name rc=$? --"
  grep -E "compiler ABI info|Could NOT find Threads|HAVE_FFI_CALL" "/tmp/llvm23/variant-$name.log" | head -6
  tail -25 "/tmp/llvm23/variant-$name.log"
  echo "-- CMakeError.log (first failing check) --"
  sed -n '/^Determining if the.*works/p;/^Determining if the.*is found/,+0p' "$B/CMakeFiles/CMakeError.log" 2>/dev/null | head -5
  grep -A6 "try_compile\|ABI" "$B/CMakeFiles/CMakeError.log" 2>/dev/null | head -25
  echo "-- end variant $name --"
}

run_variant A
run_variant B NORES
run_variant C LINKER1
run_variant D TARGET24
run_variant E SYSANDROID

echo "===== VARIANT F (all Termux libllvm patches applied, build omp target) ====="
# Apply the recipe patches (incl. LLVMExternalProjectUtils resource-dir fix
# and openmp include-directories fix) to the extracted source, configure
# like B (the patched utils file clears the injection itself; NORES is
# belt-and-braces), then compile libomp only. This reproduces the
# kmp_csupport.cpp omp_access_t failure from build run 48872436893 if the
# include fix is missing/wrong, in minutes instead of a full build.
cd "$SRC" || exit 1
for p in /home/builder/termux-packages/packages/libllvm/*.patch; do
  patch -p1 --forward --batch -i "$p" > /dev/null 2>&1 || echo "patch failed (continuing): $(basename "$p")"
done
grep -n "LIBOMP_HEADERS_INTDIR" openmp/runtime/src/CMakeLists.txt | head -3
# SYSANDROID mirrors the full build (main-build cache forwards
# CMAKE_SYSTEM_NAME=Android, which sets CMake's ANDROID var and enables
# the nl_types stub include path in libomp).
run_variant F NORES SYSANDROID
echo "-- building omp target for variant F --"
timeout 900 "$CMAKE_BIN" --build /tmp/llvm23/bins-F --target omp -j 4 > /tmp/llvm23/variant-F-build.log 2>&1
echo "-- variant F omp build rc=$? --"
grep -E "kmp_csupport|error:|FAILED" /tmp/llvm23/variant-F-build.log | head -15
tail -3 /tmp/llvm23/variant-F-build.log

echo "===== VARIANT G (standalone runtimes, Termux-style args, build omp) ====="
# Fallback design validation: standalone runtimes build (flang-rt/conda
# pattern) instead of bootstrapping ExternalProject. Sources in $SRC are
# already patched by the F section. Needs LLVM/Clang CMake packages:
# try the docker prefix, else apt-download Termux libllvm/clang debs.
FL=/data/data/com.termux/files/usr
if [ ! -f "$FL/lib/cmake/llvm/LLVMConfig.cmake" ]; then
  echo "-- G: downloading libllvm/clang debs for CMake packages --"
  mkdir -p /tmp/fakellvm/root && cd /tmp/fakellvm
  (apt-get download libllvm clang 2>/dev/null || apt download libllvm clang 2>/dev/null || true)
  for d in *.deb; do [ -f "$d" ] && dpkg-deb -x "$d" /tmp/fakellvm/root; done
  FL=$(dirname "$(find /tmp/fakellvm/root -name LLVMConfig.cmake -print -quit | sed 's|/lib/cmake/llvm/LLVMConfig.cmake||')")
  cd /tmp/llvm23
fi
echo "-- G: LLVM package prefix FL=$FL --"
find "$FL" -name "LLVMConfig.cmake" -o -name "ClangConfig.cmake" 2>/dev/null | head -4
rm -rf /tmp/llvm23/bins-G
timeout 600 "$CMAKE_BIN" -G "$GEN" \
  -DCMAKE_SYSTEM_NAME=Android -DCMAKE_SYSTEM_VERSION=24 \
  -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_CROSSCOMPILING=True \
  -DCMAKE_C_COMPILER=$TC/bin/clang -DCMAKE_CXX_COMPILER=$TC/bin/clang++ \
  "-DCMAKE_C_FLAGS=--target=aarch64-linux-android24" \
  "-DCMAKE_CXX_FLAGS=--target=aarch64-linux-android24" \
  -DCMAKE_SYSROOT=$TC/sysroot \
  -DCMAKE_FIND_ROOT_PATH=/data/data/com.termux/files/usr \
  -DLLVM_BINARY_DIR=$FL \
  "-DLLVM_ENABLE_RUNTIMES=compiler-rt;openmp" \
  -DOPENMP_ENABLE_LIBOMPTARGET=OFF -DLIBOMP_ENABLE_SHARED=FALSE \
  -DCOMPILER_RT_USE_BUILTINS_LIBRARY=ON \
  -S "$SRC/runtimes" -B /tmp/llvm23/bins-G \
  > /tmp/llvm23/variant-G.log 2>&1
echo "-- variant G configure rc=$? --"
grep -E "compiler ABI info|Could NOT find Threads|CMake Error|OpenMP|Standalone|stand" /tmp/llvm23/variant-G.log | head -12
timeout 900 "$CMAKE_BIN" --build /tmp/llvm23/bins-G --target omp -j 4 > /tmp/llvm23/variant-G-build.log 2>&1
echo "-- variant G omp build rc=$? --"
grep -E "FAILED:|error:" /tmp/llvm23/variant-G-build.log | head -15
tail -3 /tmp/llvm23/variant-G-build.log

echo "===== VARIANT H (bootstrapping B + SYSTEM_NAME=Android + PLATFORM_LEVEL=24) ====="
# Build-v2 failure analysis: runtimes sub-build never receives
# CMAKE_SYSTEM_NAME=Android, so CMake's ANDROID var is false and the
# Termux nl_types stub include dir is not added -> kmp_i18n.cpp
# catopen/catgets/catclose undeclared at API 24. H tests whether
# forwarding system name + platform level (via RUNTIMES_CMAKE_ARGS in
# the recipe) fixes the bootstrapping configure + omp build.
run_variant H NORES SYSANDROID PL24
echo "-- building omp target for variant H --"
timeout 900 "$CMAKE_BIN" --build /tmp/llvm23/bins-H --target omp -j 4 > /tmp/llvm23/variant-H-build.log 2>&1
echo "-- variant H omp build rc=$? --"
grep -E "FAILED:|error:|kmp_i18n" /tmp/llvm23/variant-H-build.log | head -15
tail -3 /tmp/llvm23/variant-H-build.log

echo "===== VARIANT J (standalone PER_TARGET=ON install layout check) ====="
# Extracted-deb test of build v6 caught a layout mismatch: LLVM 23 driver
# expects lib/clang/23/lib/<triple>/libclang_rt.builtins.a (per-target
# runtime dir) but the build (PER_TARGET default OFF for Android)
# installed to lib/linux/libclang_rt.builtins-aarch64.a. J configures
# standalone runtimes with PER_TARGET=ON and greps the generated
# install destinations (no build needed to validate layout naming).
rm -rf /tmp/llvm23/bins-J
timeout 600 "$CMAKE_BIN" -G "$GEN" \
  -DCMAKE_SYSTEM_NAME=Android -DCMAKE_SYSTEM_VERSION=24 \
  -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_CROSSCOMPILING=True \
  -DCMAKE_C_COMPILER=$TC/bin/clang -DCMAKE_CXX_COMPILER=$TC/bin/clang++ \
  "-DCMAKE_C_FLAGS=--target=aarch64-linux-android24" \
  "-DCMAKE_CXX_FLAGS=--target=aarch64-linux-android24" \
  -DCMAKE_SYSROOT=$TC/sysroot \
  -DCMAKE_FIND_ROOT_PATH=/data/data/com.termux/files/usr \
  -DLLVM_BINARY_DIR=$FL \
  -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON \
  "-DLLVM_ENABLE_RUNTIMES=compiler-rt" \
  -DCOMPILER_RT_USE_BUILTINS_LIBRARY=ON \
  -S "$SRC/runtimes" -B /tmp/llvm23/bins-J \
  > /tmp/llvm23/variant-J.log 2>&1
echo "-- variant J configure rc=$? --"
grep -E "compiler ABI info|CMake Error" /tmp/llvm23/variant-J.log | head -6
echo "-- J install destinations (builtins) --"
find /tmp/llvm23/bins-J -name cmake_install.cmake | head -8
grep -rhoE "[^ \"]*libclang_rt\.builtins[^ \"]*" $(find /tmp/llvm23/bins-J -name cmake_install.cmake) 2>/dev/null | sort -u | head -8
grep -rhoE "DESTINATION [^ ]*" $(find /tmp/llvm23/bins-J -name cmake_install.cmake | head -20) 2>/dev/null | sort -u | head -15
grep -E "COMPILER_RT_INSTALL_PATH|LLVM_ENABLE_PER_TARGET" /tmp/llvm23/bins-J/CMakeCache.txt 2>/dev/null | head -8

echo "===== VARIANT K/L (flang-rt standalone mod build, triple forcing) ====="
# Reproduce flang run 49030366831 failure: flang-rt-mod Fortran modules
# compile as x86_64 (REAL(KIND=10) errors, x86_64-pc-linux-gnu mod dir)
# despite Termux wrapper adding --target=aarch64-linux-android24.
# K = recipe as-is; L = K + LLVM_DEFAULT/HOST triple forced aarch64.
mkdir -p /tmp/llvm-x64
if [ ! -x /tmp/llvm-x64/bin/flang-new ]; then
  curl -sL -o /tmp/llvm-x64.tar.xz https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.7/LLVM-23.1.7-Linux-X64.tar.xz
  echo "18d3b71c62d87d2593e10fb8043b2c7484f3467fd2628c0055ff4629bfe48d78  /tmp/llvm-x64.tar.xz" | sha256sum -c - || exit 1
  tar -xJf /tmp/llvm-x64.tar.xz -C /tmp/llvm-x64 --strip-components=1
fi
mkdir -p /tmp/flang-bin
cat > /tmp/flang-bin/aarch64-linux-android-flang-new <<'EOF'
#!/usr/bin/env bash
if [[ "$1" != "-cpp" && "$1" != "-fc1" ]]; then
  /tmp/llvm-x64/bin/flang-new --target=aarch64-linux-android24 -D__ANDROID_API__=24 "$@"
else
  /tmp/llvm-x64/bin/flang-new "$@"
fi
EOF
chmod +x /tmp/flang-bin/aarch64-linux-android-flang-new
# quick wrapper sanity: kind10 guard test
printf '#if __x86_64__\nprogram t\n real(kind=10) :: x\n print *, "x86_64"\nend program\n#else\nprogram t\n print *, "not-x86_64"\nend program\n#endif\n' > /tmp/flang-bin/kindtest.f90
/tmp/flang-bin/aarch64-linux-android-flang-new --target=aarch64-linux-android24 -cpp -c /tmp/flang-bin/kindtest.f90 -o /tmp/flang-bin/kindtest.o 2>&1 | head -4
echo "-- kindtest wrapper rc=$? (above shows whether __x86_64__ leaks) --"
run_flangrt() {
  local name="$1"; shift
  rm -rf "/tmp/llvm23/bins-$name"
  timeout 600 "$CMAKE_BIN" -G "$GEN" \
    -DCMAKE_SYSTEM_NAME=Android -DCMAKE_SYSTEM_VERSION=24 \
    -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_CROSSCOMPILING=True \
    -DCMAKE_C_COMPILER=$TC/bin/clang -DCMAKE_CXX_COMPILER=$TC/bin/clang++ \
    "-DCMAKE_C_FLAGS=--target=aarch64-linux-android24" \
    "-DCMAKE_CXX_FLAGS=--target=aarch64-linux-android24" \
    -DCMAKE_SYSROOT=$TC/sysroot \
    -DCMAKE_FIND_ROOT_PATH=/data/data/com.termux/files/usr \
    -DCLANG_VERSION_MAJOR=23 -DLLVM_ENABLE_RUNTIMES=flang-rt \
    -DCMAKE_Fortran_COMPILER=/tmp/flang-bin/aarch64-linux-android-flang-new \
    -DCMAKE_Fortran_COMPILER_WORKS=yes \
    "$@" \
    -S "$SRC/runtimes" -B "/tmp/llvm23/bins-$name" \
    > "/tmp/llvm23/variant-$name.log" 2>&1
  echo "-- variant $name configure rc=$? --"
  grep -E "host triple|default target triple|Fortran compiler.*failed|ABI info -" "/tmp/llvm23/variant-$name.log" | head -8
  timeout 900 "$CMAKE_BIN" --build "/tmp/llvm23/bins-$name" --target flang-rt-mod -j 4 > "/tmp/llvm23/variant-$name-build.log" 2>&1
  echo "-- variant $name flang-rt-mod build rc=$? --"
  grep -E "FAILED:|error:" "/tmp/llvm23/variant-$name-build.log" | head -8
  find "/tmp/llvm23/bins-$name" -name "ieee_arithmetic.mod" 2>/dev/null | head -3
}
run_flangrt K
run_flangrt L -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-unknown-linux-android24 -DLLVM_HOST_TRIPLE=aarch64-unknown-linux-android24

echo "===== VARIANT M (flang-new target handling probes) ====="
# L fixed module-dir naming but frontend still sees x86_64
# (REAL(KIND=10) errors). Probe how --target propagates:
#  M1 direct driver --target; M2 wrapper with $1=-cpp (passthrough, no
#  --target added); M3 wrapper driver-style ($1=-I, --target added);
#  M4 frontend -fc1 -triple direct. ELF Machine identifies the target
#  the frontend actually used (AArch64=183, X86-64=62).
cd /tmp/flang-bin
printf '#if __x86_64__\nprogram t\n real(kind=10) :: x\n print *, "x86"\nend program\n#else\nprogram t\n print *, "not-x86"\nend program\n#endif\n' > kindtest.f90
probe() {
  local desc="$1"; shift
  echo "-- M probe: $desc --"
  "$@" > "/tmp/flang-bin/probe-$desc.log" 2>&1
  echo "rc=$?"
  local obj=""
  for a in "$@"; do case "$a" in *.o) obj="$a";; esac; done
  if [ -n "$obj" ] && [ -f "$obj" ]; then
    /tmp/llvm-x64/bin/llvm-readelf -h "$obj" 2>/dev/null | grep -E "Machine|Class" | head -2 || readelf -h "$obj" 2>/dev/null | grep Machine
  fi
  head -3 "/tmp/flang-bin/probe-$desc.log"
}
probe M1direct /tmp/llvm-x64/bin/flang-new --target=aarch64-linux-android24 -cpp -c kindtest.f90 -o m1.o
probe M2wrappercpp /tmp/flang-bin/aarch64-linux-android-flang-new -cpp -c kindtest.f90 -o m2.o
probe M3wrapperI /tmp/flang-bin/aarch64-linux-android-flang-new -I/tmp/flang-bin -cpp -c kindtest.f90 -o m3.o
probe M4fc1 /tmp/llvm-x64/bin/flang-new -fc1 -triple aarch64-unknown-linux-android24 -cpp -c kindtest.f90 -o m4.o
echo "-- M macro dump (direct --target) --"
/tmp/llvm-x64/bin/flang-new --target=aarch64-linux-android24 -cpp -E -dM -x Fortran kindtest.f90 2>/dev/null | grep -E "__x86_64__|__aarch64__" | head -4

echo "===== VARIANT N (wrapper v2: --target also for -cpp; build flang-rt-mod) ====="
# M2 showed wrapper passthrough on $1=-cpp loses the target (X86-64
# output): CMake's preprocess step invokes the compiler with -cpp
# first, so x86 sections survive into the .pp file and fail later.
# Wrapper v2: add --target for every invocation except -fc1 (frontend
# execs bypass the wrapper via the real binary path anyway).
cat > /tmp/flang-bin/aarch64-linux-android-flang-new <<'EOF'
#!/usr/bin/env bash
if [[ "$1" == "-fc1" ]]; then
  exec /tmp/llvm-x64/bin/flang-new "$@"
else
  exec /tmp/llvm-x64/bin/flang-new --target=aarch64-linux-android24 -D__ANDROID_API__=24 "$@"
fi
EOF
chmod +x /tmp/flang-bin/aarch64-linux-android-flang-new
cd /tmp/flang-bin
/tmp/flang-bin/aarch64-linux-android-flang-new -cpp -c kindtest.f90 -o n1.o 2>&1 | head -3
echo "-- N1 wrapper-v2 -cpp probe rc=$? --"
/tmp/llvm-x64/bin/llvm-readelf -h n1.o 2>/dev/null | grep Machine
run_flangrt N -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-unknown-linux-android24 -DLLVM_HOST_TRIPLE=aarch64-unknown-linux-android24
echo "=== DIAG DONE ==="
