#!/usr/bin/env bash
# Build ggml CPU *all-variants* (Option A, the portable design):
# one libggml-cpu-<variant>.so per CPU class, loader scores each
# variant (cpu-feats.cpp) and keeps the best eligible one.
#
# On-device Termux clang reports CMAKE_SYSTEM_PROCESSOR empty when
# CMAKE_SYSTEM_NAME=Android is forced, hence both -D flags below;
# that combination selects upstream's Android variant list
# (android_armv8.0_1 .. android_armv9.2_2) instead of the Linux one.
#
# Builds two trees so the KleidiAI effect can be isolated:
#   bench/build-allvariants          GGML_CPU_KLEIDIAI=ON  (Termux recipe-like)
#   bench/build-allvariants-nokleidi GGML_CPU_KLEIDIAI=OFF
# On SM8250 the loader must select android_armv8.2_2
# (score = 1 + dotprod(2) + fp16(4) = 7; armv8.6+ score 0, no i8mm/SVE).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/bench/llama.cpp-src"
JOBS="${JOBS:-4}"

build_one() {
    local name="$1" kleidi="$2"
    local bdir="$ROOT/bench/build-$name"
    echo "=== configuring $name (KLEIDIAI=$kleidi) ==="
    cmake -S "$SRC" -B "$bdir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_SYSTEM_NAME=Android \
        -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
        -DBUILD_SHARED_LIBS=ON \
        -DGGML_BACKEND_DL=ON \
        -DGGML_CPU_ALL_VARIANTS=ON \
        -DGGML_NATIVE=OFF \
        -DGGML_CPU_KLEIDIAI=$kleidi \
        -DGGML_OPENMP=OFF \
        -DGGML_CCACHE=ON \
        -DGGML_VULKAN=OFF \
        -DLLAMA_BUILD_TESTS=OFF \
        -DLLAMA_BUILD_EXAMPLES=OFF \
        -DLLAMA_BUILD_SERVER=OFF \
        -DLLAMA_BUILD_APP=OFF \
        -DLLAMA_BUILD_TOOLS=ON
    echo "=== building $name (llama-bench, -j$JOBS) ==="
    cmake --build "$bdir" --target llama-bench -j "$JOBS"
    echo "--- variants in $name:"
    ls -lh "$bdir"/bin/libggml-cpu-*.so |
        awk '{print "   ", $9, $5}'
}

build_one allvariants ON
build_one allvariants-nokleidi OFF

echo "=== per-variant instruction audit (ardv8.2_2 should show DotProd>0, FP16vec>0) ==="
python3 "$ROOT/tools/audit_libraries.py" "$ROOT"/bench/build-allvariants/bin/libggml-cpu-*.so |
    grep "^| libggml" || true

echo "Smoke-test the loader pick with:"
echo "  LD_LIBRARY_PATH=$ROOT/bench/build-allvariants/bin \\"
echo "    $ROOT/bench/build-allvariants/bin/llama-bench -m <model.gguf> -p 128 -n 32 -t 4 -r 1"
echo "stderr should say: loaded CPU backend from .../libggml-cpu-android_armv8.2_2.so"
