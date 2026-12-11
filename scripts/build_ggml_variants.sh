#!/usr/bin/env bash
# Build ggml/llama.cpp's llama-bench twice from the SAME source commit:
#   generic : GGML_NATIVE=OFF, -march=armv8-a   (like the stock Termux build:
#             runs everywhere, no DotProd/FP16)
#   native  : GGML_NATIVE=ON                    (Option B: -mcpu=native +
#             ggml's own feature probes for dotprod/i8mm/sve/sme; only
#             runs on CPUs like this SM8250)
# The only intended difference between the two builds is the CPU
# feature set compiled into libggml-cpu, so the benchmark isolates
# exactly that effect. Both builds are verified with the audit tool
# and a disassembly check of ggml_cpu_has_dotprod().
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/bench/llama.cpp-src"
JOBS="${JOBS:-4}"

if [ ! -d "$SRC" ]; then
    mkdir -p "$ROOT/bench"
    git clone --depth 1 https://github.com/ggml-org/llama.cpp "$SRC"
fi
echo "llama.cpp source: $(git -C "$SRC" log -1 --format='%h %s')"

build_one() {
    local name="$1"; shift
    local bdir="$ROOT/bench/build-$name"
    echo "=== configuring $name ==="
    cmake -S "$SRC" -B "$bdir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=ON \
        -DLLAMA_BUILD_TESTS=OFF \
        -DLLAMA_BUILD_EXAMPLES=OFF \
        -DLLAMA_BUILD_SERVER=OFF \
        -DLLAMA_BUILD_APP=OFF \
        -DLLAMA_BUILD_TOOLS=ON \
        -DGGML_VULKAN=OFF \
        -DGGML_OPENMP=OFF \
        -DGGML_CCACHE=ON \
        "$@"
    echo "=== building $name (llama-bench, -j$JOBS) ==="
    cmake --build "$bdir" --target llama-bench -j "$JOBS"
}

build_one generic -DGGML_NATIVE=OFF -DGGML_CPU_ARM_ARCH=armv8-a
build_one native  -DGGML_NATIVE=ON

echo "=== verification: dotprod probe + instruction audit ==="
for name in generic native; do
    lib=$(find "$ROOT/bench/build-$name" -name 'libggml-cpu.so' | head -1)
    echo "--- $name: $lib"
    llvm-objdump -d --no-show-raw-insn --disassemble-symbols=ggml_cpu_has_dotprod "$lib" \
        | sed -n '5,12p' || true
    python3 "$ROOT/tools/audit_libraries.py" "$lib" \
        | grep -E "libggml-cpu|DotProd" | head -4 || true
done
echo "Done. Binaries:"
ls -lh "$ROOT"/bench/build-generic/bin/llama-bench "$ROOT"/bench/build-native/bin/llama-bench
