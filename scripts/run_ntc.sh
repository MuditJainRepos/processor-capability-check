#!/usr/bin/env bash
# Run Phase-0 probe + Phase-1 sweep on both Vulkan stacks we can reach
# unrooted in Termux. Results are appended to the log given as $1
# (default build/ntc/results.log). Env overrides:
#   TURNIP_ICD   ICD json for the generic-loader stack
#                (default: patched MFAC from turnip-inspect, if present)
#   GENERIC_LIB  dir with generic-loader libvulkan.so+deps
#   RES_W/RES_H resolution (default 1280x720)
#   ITERS/WARMUP timed/warmup frames per config (default 20/5)
# Thermal note: let the device cool (max zone <=52C and cpu7 cap restored)
# between stacks; the harness logs thermal/freq per run regardless.
set -uo pipefail
cd "$(dirname "$0")/.."
OUT=build/ntc
LOG="${1:-$OUT/results.log}"
W="${RES_W:-1280}"; H="${RES_H:-720}"; ITERS="${ITERS:-20}"; WARMUP="${WARMUP:-5}"
D=/data/data/com.termux/files/usr/tmp/opencode/turnip-inspect
GENERIC_LIB="${GENERIC_LIB:-$D/depsroot/data/data/com.termux/files/usr/lib}"
TURNIP_ICD="${TURNIP_ICD:-$D/icd-patched/freedreno.json}"
SHIM="$OUT/shim"
mkdir -p "$SHIM" "$(dirname "$LOG")"
ln -sf /system/lib64/libvulkan.so "$SHIM/libvulkan.so"
: >> "$LOG"

run_stack() { # $1 label, rest: env assignments are exported by caller via env -i style below
    :
}

echo "=== stack: proprietary (system loader) ===" | tee -a "$LOG"
LD_LIBRARY_PATH="$SHIM" timeout 120 "$OUT/ntc_vkprobe" >> "$LOG" 2>&1; echo "probe rc=$?" | tee -a "$LOG"
for macs in 64 176 800 4416; do
    LD_LIBRARY_PATH="$SHIM" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
        --frag "$OUT/shaders/macsweep_${macs}.frag.spv" --mode mac --macs "$macs" \
        --width "$W" --height "$H" --iters "$ITERS" --warmup "$WARMUP" \
        --label "proprietary-mac${macs}" >> "$LOG" 2>&1
    echo "mac${macs} rc=$?" | tee -a "$LOG"
done
LD_LIBRARY_PATH="$SHIM" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
    --frag "$OUT/shaders/sample.frag.spv" --mode sample --macs 0 \
    --width "$W" --height "$H" --iters "$ITERS" --warmup "$WARMUP" \
    --label "proprietary-sampleRGBA8" >> "$LOG" 2>&1
echo "sample rc=$?" | tee -a "$LOG"

if [ -f "$TURNIP_ICD" ] && [ -d "$GENERIC_LIB" ]; then
    echo "=== stack: generic loader + Turnip ICD ($TURNIP_ICD) ===" | tee -a "$LOG"
    MFAC_LIB="$(dirname "$(dirname "$TURNIP_ICD")")/opt/mfac-mesa/lib"
    # patched-root layout has lib under .../usr/opt/mfac-mesa/lib; derive generously:
    CAND="$(echo "$TURNIP_ICD" | sed 's|/icd-patched/freedreno.json|/patched-root/data/data/com.termux/files/usr/opt/mfac-mesa/lib|')"
    [ -d "$CAND" ] && MFAC_LIB="$CAND"
    LD_LIBRARY_PATH="$GENERIC_LIB:$MFAC_LIB" VK_ICD_FILENAMES="$TURNIP_ICD" timeout 120 "$OUT/ntc_vkprobe" >> "$LOG" 2>&1; echo "probe rc=$?" | tee -a "$LOG"
    DEPSROOT="$(dirname "$(dirname "$GENERIC_LIB")")"
    for macs in 64 176 800 4416; do
        LD_LIBRARY_PATH="$GENERIC_LIB:$MFAC_LIB" VK_ICD_FILENAMES="$TURNIP_ICD" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
            --frag "$OUT/shaders/macsweep_${macs}.frag.spv" --mode mac --macs "$macs" \
            --width "$W" --height "$H" --iters "$ITERS" --warmup "$WARMUP" \
            --label "turnip-mac${macs}" >> "$LOG" 2>&1
        echo "mac${macs} rc=$?" | tee -a "$LOG"
    done
    LD_LIBRARY_PATH="$GENERIC_LIB:$MFAC_LIB" VK_ICD_FILENAMES="$TURNIP_ICD" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
        --frag "$OUT/shaders/sample.frag.spv" --mode sample --macs 0 \
        --width "$W" --height "$H" --iters "$ITERS" --warmup "$WARMUP" \
        --label "turnip-sampleRGBA8" >> "$LOG" 2>&1
    echo "sample rc=$?" | tee -a "$LOG"
else
    echo "Turnip stack skipped: ICD=$TURNIP_ICD GENERIC_LIB=$GENERIC_LIB" | tee -a "$LOG"
fi
# Optional ASTC sampling arm (1152x648): set ASTC_4X4=/path/gradient_4x4.astc
# and/or ASTC_6X6=/path/gradient_6x6.astc (built with astcenc, see
# docs/NTC_PHASE0_PHASE1.md). Skipped silently when unset.
if [ -n "${ASTC_4X4:-}" ] && [ -f "${ASTC_4X4:-}" ]; then
    LD_LIBRARY_PATH="$SHIM" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
        --frag "$OUT/shaders/sample.frag.spv" --mode astc --astc-file "$ASTC_4X4" \
        --width 1152 --height 648 --iters "$ITERS" --warmup "$WARMUP" \
        --label "proprietary-astc4x4" >> "$LOG" 2>&1; echo "astc4x4 rc=$?" | tee -a "$LOG"
fi
if [ -n "${ASTC_6X6:-}" ] && [ -f "${ASTC_6X6:-}" ]; then
    LD_LIBRARY_PATH="$SHIM" timeout 300 "$OUT/ntc_bench" --vert "$OUT/shaders/full.vert.spv" \
        --frag "$OUT/shaders/sample.frag.spv" --mode astc --astc-file "$ASTC_6X6" \
        --width 1152 --height 648 --iters "$ITERS" --warmup "$WARMUP" \
        --label "proprietary-astc6x6" >> "$LOG" 2>&1; echo "astc6x6 rc=$?" | tee -a "$LOG"
fi
echo "log: $LOG"
