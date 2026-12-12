#!/usr/bin/env bash
# Build Phase-1 NTC harness: ntc_vkprobe + ntc_bench + shaders.
# Output under build/ntc/ (gitignored). Requires: clang, glslangValidator,
# Vulkan headers (vulkan-headers package) - all loader access is via
# dlopen at runtime, so the binary works on any loader stack.
set -euo pipefail
cd "$(dirname "$0")/.."
OUT=build/ntc
mkdir -p "$OUT/shaders"

clang -O2 -Wall -o "$OUT/ntc_vkprobe" tools/ntc_vkprobe.c -ldl
clang -O2 -Wall -o "$OUT/ntc_bench" tools/ntc_bench.c -ldl -lm

glslangValidator -V tools/ntc_shaders/full.vert -o "$OUT/shaders/full.vert.spv"
glslangValidator -V tools/ntc_shaders/sample.frag -o "$OUT/shaders/sample.frag.spv"
# MAC-sweep tiers: effective MACs/texel = ITERS4*16 (4 accumulators x vec4)
for macs in 72 176 800 4416; do
    iters4=$((macs / 16))
    eff=$((iters4 * 16))
    glslangValidator -V -DMAC_ITERS4="$iters4" tools/ntc_shaders/macsweep.frag \
        -o "$OUT/shaders/macsweep_${eff}.frag.spv"
    echo "shader macsweep macs=$eff iters4=$iters4"
done
echo "built: $OUT/ntc_vkprobe $OUT/ntc_bench $OUT/shaders/*.spv"
