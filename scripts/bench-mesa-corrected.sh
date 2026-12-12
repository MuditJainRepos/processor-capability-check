#!/bin/bash
# Publication-grade bench: CPU SDOT all-variants vs corrected GPU hybrid
# (patched MFAC Mesa Turnip + integer-dot OFF, -ngl 0: GPU prompt matmul,
# CPU decode). Same protocol as bench/RESULTS.md in the parent repo:
# Qwen2.5-0.5B Q4_K_M, -p 512 -n 128 -t 4 -r 3, outer rounds interleaved
# with rotated order, cooled between runs (temp <=55C AND cpu4 freq cap
# restored, per docs/LOCAL_BUILD.md thermal protocol).
# Correctness gate: GPU perplexity must be ~1.03 (CPU 1.0274) before any
# bench numbers are accepted; otherwise abort (invalid-math lesson).
set -u
M=~/models/qwen2.5-0.5b-instruct-q4_k_m.gguf
TB=~/processor-capability-check/bench/build-termuxsim/bin
AB=~/processor-capability-check/bench/build-allvariants/bin
D=/data/data/com.termux/files/usr/tmp/opencode/turnip-inspect
U=$D/depsroot/data/data/com.termux/files/usr
MF=$D/patched-root/data/data/com.termux/files/usr/opt/mfac-mesa/lib
OUT=$D/mesa-bench-$(date -u +%Y%m%dT%H%M%SZ)
mkdir -p "$OUT"
echo "results dir: $OUT"

maxtemp() { cat /sys/class/thermal/thermal_zone*/temp 2>/dev/null | sort -rn | head -1; }
wait_cool() {
  local deadline=$((SECONDS + 600))
  while [ $SECONDS -lt $deadline ]; do
    local t c4
    t=$(maxtemp); c4=$(cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq 2>/dev/null || echo 0)
    if [ "${t:-999999}" -le 55000 ] && [ "${c4:-0}" -ge 2419200 ]; then
      echo "cooled: temp=${t} cpu4cap=${c4}"; return 0
    fi
    sleep 10
  done
  echo "WARNING wait_cool timeout: temp=$(maxtemp) cpu4cap=$(cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq 2>/dev/null)"
}

run_cpu() { # $1=round
  echo "=== CPU round $1 temp=$(maxtemp) ==="
  env -u VK_ICD_FILENAMES -u GGML_VK_DISABLE_INTEGER_DOT_PRODUCT \
    LD_LIBRARY_PATH="$AB:$PREFIX/lib" \
    timeout 600 "$AB/llama-bench" -m "$M" -p 512 -n 128 -t 4 -r 3 \
    > "$OUT/cpu-r$1.log" 2>&1
  echo "cpu r$1 rc=$? temp=$(maxtemp)"; grep -E "pp512|tg128" "$OUT/cpu-r$1.log" | tail -2
}
run_gpu() { # $1=round
  echo "=== GPU(patched MFAC, intdot OFF, -ngl 0) round $1 temp=$(maxtemp) ==="
  LD_LIBRARY_PATH="$U/lib:$MF:$TB" VK_ICD_FILENAMES=$D/icd-patched/freedreno.json \
    GGML_VK_DISABLE_INTEGER_DOT_PRODUCT=1 \
    timeout 600 "$TB/llama-bench" -m "$M" -p 512 -n 128 -ngl 0 -t 4 -r 3 \
    > "$OUT/gpu-r$1.log" 2>&1
  echo "gpu r$1 rc=$? temp=$(maxtemp)"; grep -E "pp512|tg128" "$OUT/gpu-r$1.log" | tail -2
}

echo "=== correctness gate: GPU perplexity (intdot OFF) ==="
LD_LIBRARY_PATH="$U/lib:$MF:$TB" VK_ICD_FILENAMES=$D/icd-patched/freedreno.json \
  GGML_VK_DISABLE_INTEGER_DOT_PRODUCT=1 \
  timeout 300 "$TB/llama-perplexity" -m "$M" -f "$D/correctness/sample6.txt" -c 256 -t 4 -ngl 0 \
  > "$OUT/ppl-gpu.log" 2>&1
echo "ppl rc=$?"; grep -E "Final estimate" "$OUT/ppl-gpu.log" || true
grep -q "PPL = 1.0" "$OUT/ppl-gpu.log" || { echo "ABORT: GPU perplexity not ~1.03, results would be invalid"; exit 1; }
echo "gate passed"

for r in 1 2 3; do
  if [ $((r % 2)) -eq 1 ]; then order="cpu gpu"; else order="gpu cpu"; fi
  for cfg in $order; do
    wait_cool
    if [ "$cfg" = cpu ]; then run_cpu $r; else run_gpu $r; fi
    sleep 5
  done
done

echo "=== SUMMARY (medians of per-round llama-bench avg_ts, -r 3 each) ==="
python3 - "$OUT" <<'PY'
import re, statistics, sys, pathlib
out = pathlib.Path(sys.argv[1])
for cfg in ("cpu", "gpu"):
    for test in ("pp512", "tg128"):
        vals = []
        for f in sorted(out.glob(f"{cfg}-r*.log")):
            txt = re.sub(r"\x1b\[[0-9;]*m", "", f.read_text(errors="ignore"))
            m = re.findall(rf"\|\s*{test}\s*\|\s*([0-9.]+)\s*±", txt)
            if m: vals.append(float(m[-1]))
        if vals:
            print(f"{cfg} {test}: median={statistics.median(vals):.2f} t/s vals={[round(v,2) for v in vals]}")
        else:
            print(f"{cfg} {test}: NO DATA")
PY
echo "=== BENCH DONE ==="
