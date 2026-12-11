#!/usr/bin/env bash
# Test a patched MFAC libvulkan_freedreno.so on this device.
# Usage: scripts/test_mfac_patched.sh <path-to-libvulkan_freedreno.so>
#
# Expects the extracted Turnip test environment from the investigation:
#   depsroot (generic loader + vulkaninfo + deps) and termuxsim build tree.
# See docs/LOCAL_BUILD.md (Vulkan section) for background.
set -uo pipefail

LIB="$(realpath "$1")"
D=/data/data/com.termux/files/usr/tmp/opencode/turnip-inspect
U=$D/depsroot/data/data/com.termux/files/usr
MF=$D/mfac/data/data/com.termux/files/usr/opt/mfac-mesa/lib
B=$PWD/bench/build-termuxsim/bin
M=~/models/qwen2.5-0.5b-instruct-q4_k_m.gguf

mkdir -p "$D/icd-patched"
cat > "$D/icd-patched/freedreno.json" <<EOF
{
    "ICD": {
        "api_version": "1.4.368",
        "library_arch": "64",
        "library_path": "$LIB"
    },
    "file_format_version": "1.0.1"
}
EOF

export LD_LIBRARY_PATH="$U/lib:$MF:$B"
export VK_ICD_FILENAMES="$D/icd-patched/freedreno.json"

echo "== feature check (expect storageBuffer8BitAccess = true) =="
timeout 120 "$U/bin/vulkaninfo" 2>/dev/null | grep -E 'storageBuffer8BitAccess|timelineSemaphore|bufferDeviceAddress' | head -8

echo "== test-backend-ops MUL_MAT (quant types should pass now) =="
timeout 1100 "$B/test-backend-ops" -b Vulkan0 -o MUL_MAT > "$D/tbo-patched.log" 2>&1
echo "tbo rc=$? (see $D/tbo-patched.log)"
grep -c "FAIL" "$D/tbo-patched.log" || true
grep -E "FAIL" "$D/tbo-patched.log" | head -10 || true

echo "== perplexity (expect ~1.03 like CPU, not 151936) =="
timeout 300 "$B/llama-perplexity" -m "$M" -f "$D/correctness/sample6.txt" \
    -c 256 -t 4 -ngl 0 2>&1 | grep -E 'Final estimate'

echo "== bench ngl0 (hybrid: GPU prompt, CPU decode) =="
timeout 300 "$B/llama-bench" -m "$M" -p 512 -n 128 -ngl 0 -t 4 -r 1 2>&1 \
    | grep -E 'pp512|tg128'
