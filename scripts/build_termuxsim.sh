#!/usr/bin/env bash
# Replicate the Termux llama-cpp recipe's flag combination on-device:
# LTO + KleidiAI + ALL_VARIANTS (the proposed patch) + Vulkan + OpenCL
# + subprocess, with Termux clang/Bionic. This tests the last unknown
# in contributions/termux-llama-cpp-allvariants/PR_DRAFT.md short of
# actually running Termux's build-package.sh cross-build (which needs
# an x86_64 host with the NDK standalone toolchain).
#
# Deliberate deviations from the recipe, for safety:
#   - GGML_BACKEND_DIR points at the build bin/ dir, not $PREFIX/lib,
#     so smoke runs cannot load system libraries / leave variants in
#     the system prefix.
#   - Vulkan shader-gen host toolchain flag omitted (native build:
#     glslc/glslangValidator from PATH are the native tools).
# Deps (Termux): vulkan-headers spirv-headers spirv-tools glslang
# shaderc ocl-icd opencl-headers (pkg install ...), libandroid-spawn.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BDIR="$ROOT/bench/build-termuxsim"
JOBS="${JOBS:-4}"

cmake -S "$ROOT/bench/llama.cpp-src" -B "$BDIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_SYSTEM_NAME=Android \
    -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_FLAGS="-D_GNU_SOURCE -DSUBPROCESS_SPAWN_VIA_FORK=1" \
    -DCMAKE_CXX_FLAGS="-D_GNU_SOURCE -DSUBPROCESS_SPAWN_VIA_FORK=1" \
    -DCMAKE_EXE_LINKER_FLAGS=-landroid-spawn \
    -DCMAKE_SHARED_LINKER_FLAGS=-landroid-spawn \
    -DBUILD_SHARED_LIBS=ON \
    -DLLAMA_BUILD_TESTS=OFF \
    -DLLAMA_SUBPROCESS=ON \
    -DLLAMA_BUILD_IS_DEV=OFF \
    -DGGML_BACKEND_DL=ON \
    -DGGML_BACKEND_DIR="$BDIR/bin" \
    -DGGML_LTO=ON \
    -DGGML_OPENMP=OFF \
    -DGGML_CCACHE=ON \
    -DGGML_VULKAN=ON \
    -DGGML_OPENCL=ON \
    -DGGML_CPU_KLEIDIAI=ON \
    -DGGML_CPU_ALL_VARIANTS=ON \
    -DGGML_NATIVE=OFF \
    -DLLAMA_BUILD_EXAMPLES=OFF \
    -DLLAMA_BUILD_SERVER=OFF \
    -DLLAMA_BUILD_APP=OFF \
    -DLLAMA_BUILD_TOOLS=ON

cmake --build "$BDIR" -j "$JOBS" --target llama-bench ggml-vulkan ggml-opencl

echo "=== artifacts ==="
ls -lh "$BDIR"/bin/libggml-cpu-*.so "$BDIR"/bin/libggml-vulkan.so "$BDIR"/bin/libggml-opencl.so
echo "Smoke (loader must pick android_armv8.2_2 on SM8250):"
echo "  LD_LIBRARY_PATH=$BDIR/bin $BDIR/bin/llama-bench -m <model.gguf> -p 64 -n 16 -t 4 -r 1"
