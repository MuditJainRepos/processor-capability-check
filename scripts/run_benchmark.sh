#!/usr/bin/env bash
# Fair A/B benchmark: stock system llama-bench vs. same-commit generic
# build vs. same-commit native (GGML_NATIVE=ON) build.
#
# Controls:
#   - identical model, prompt/gen lengths, threads, repetitions
#   - interleaved order (rotated each round) to cancel thermal drift
#   - each build runs against its OWN libraries: Termux clang puts
#     $PREFIX/lib first in RUNPATH, so without LD_LIBRARY_PATH the
#     fresh binaries silently load the *system* llama libraries
#     (version mismatch -> crash/garbage). We set it per label.
#
# Env knobs: MODEL, THREADS_LIST ("4"), ROUNDS (3), REPS (3),
#            PROMPT (512), GEN (128), COOLDOWN_SECS (20), PIN_CPUS (e.g. "4-7"),
#            BENCH_LABELS ("system generic native" by default; may also
#            include allvariants / nokleidi built by
#            scripts/build_ggml_allvariants.sh and cloudallvariants
#            downloaded from GitHub Actions, see docs/CLOUD_BUILD.md --
#            longer sessions should start from a cooled device, see
#            docs/GGML_AND_EXEMPLARS.md)
#
# Default is threads=4 (the big-core cluster) on purpose: on this
# big.LITTLE SoC, threads=8 lets little cores into the ggml thread
# pool and generation collapses (observed 2-19 t/s, thermal-bound).
# Keep threads=8 only as an explicit experiment. Default is also
# unpinned (matches real use); set PIN_CPUS=4-7 for a scheduler-
# controlled comparison -- but then every label must use it.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODEL="${MODEL:-$HOME/models/qwen2.5-0.5b-instruct-q4_k_m.gguf}"
THREADS_LIST="${THREADS_LIST:-4}"
ROUNDS="${ROUNDS:-3}"
REPS="${REPS:-3}"
PROMPT="${PROMPT:-512}"
GEN="${GEN:-128}"
COOLDOWN_SECS="${COOLDOWN_SECS:-20}"
PIN_CPUS="${PIN_CPUS:-}"

STAMP="$(date +%Y%m%d-%H%M%S)"
OUT="$ROOT/bench/results/$STAMP"
mkdir -p "$OUT"
echo "results dir: $OUT"

{
    echo "date: $(date -Is)"
    echo "uname: $(uname -a)"
    echo "model: $MODEL"
    sha256sum "$MODEL" 2>/dev/null || true
    grep -m1 -E "^(Hardware|Features)" /proc/cpuinfo 2>/dev/null || true
    grep "^Features" /proc/cpuinfo 2>/dev/null | head -1 || true
    echo "cpufreq (cpu0,cpu4): $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null) $(cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq 2>/dev/null)"
    echo "params: threads=$THREADS_LIST rounds=$ROUNDS reps=$REPS prompt=$PROMPT gen=$GEN"
    echo "labels: ${BENCH_LABELS:-system generic native}"
    for v in generic native allvariants allvariants-nokleidi; do
        b="$ROOT/bench/build-$v/bin/llama-bench"
        [ -x "$b" ] || echo "note: missing $b (only needed if its label is used)"
    done
} | tee "$OUT/environment.txt"

thermal_line() {
    local t="" z
    for z in /sys/class/thermal/thermal_zone*; do
        if grep -q "cpu-1-4" "$z/type" 2>/dev/null; then t=$(cat "$z/temp" 2>/dev/null); break; fi
    done
    echo "big-cluster temp=${t:-unknown}mC freq4=$(cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq 2>/dev/null)Hz"
}

run_one() {
    local label="$1" threads="$2" round="$3" bin="$4" ldpath="$5"
    local dst="$OUT/${label}-t${threads}-r${round}.json"
    echo "--- round $round threads=$threads label=$label ($(date +%T)) $(thermal_line)"
    local cmd=(timeout 600)
    [ -n "$PIN_CPUS" ] && cmd+=(taskset -c "$PIN_CPUS")
    cmd+=("$bin" -m "$MODEL" -p "$PROMPT" -n "$GEN" -t "$threads" -r "$REPS" -o json)
    if [ -n "$ldpath" ]; then
        LD_LIBRARY_PATH="$ldpath" "${cmd[@]}" > "$dst" 2> "$dst.stderr"
    else
        "${cmd[@]}" > "$dst" 2> "$dst.stderr"
    fi
    python3 -c "import json,sys; d=json.load(open(sys.argv[1])); print('   ', [(x['n_prompt'], x['n_gen'], round(x['avg_ts'],2)) for x in d])" "$dst"
}

LABELS=(${BENCH_LABELS:-system generic native})
NLABELS=${#LABELS[@]}
for threads in $THREADS_LIST; do
    for ((round = 1; round <= ROUNDS; round++)); do
        # rotate order each round: thermal drift hits each label equally
        order=()
        for ((i = 0; i < NLABELS; i++)); do order+=("${LABELS[$(( (i + round - 1) % NLABELS ))]}"); done
        for label in "${order[@]}"; do
            case "$label" in
                system)     run_one system     "$threads" "$round" "$PREFIX/bin/llama-bench" "" ;;
                generic)    run_one generic    "$threads" "$round" "$ROOT/bench/build-generic/bin/llama-bench" "$ROOT/bench/build-generic/bin" ;;
                native)     run_one native     "$threads" "$round" "$ROOT/bench/build-native/bin/llama-bench"  "$ROOT/bench/build-native/bin" ;;
                allvariants) run_one allvariants "$threads" "$round" "$ROOT/bench/build-allvariants/bin/llama-bench" "$ROOT/bench/build-allvariants/bin" ;;
                nokleidi)   run_one nokleidi   "$threads" "$round" "$ROOT/bench/build-allvariants-nokleidi/bin/llama-bench" "$ROOT/bench/build-allvariants-nokleidi/bin" ;;
                cloudallvariants) run_one cloudallvariants "$threads" "$round" "$ROOT/bench/build-allvariants-cloud/bin/llama-bench" "$ROOT/bench/build-allvariants-cloud/bin" ;;
                *) echo "unknown label: $label" >&2; exit 1 ;;
            esac
            [ "$COOLDOWN_SECS" -gt 0 ] && sleep "$COOLDOWN_SECS"
        done
    done
done

python3 "$ROOT/scripts/summarize_benchmark.py" "$OUT" --baseline generic --out "$OUT/SUMMARY.md"
cp "$OUT/SUMMARY.md" "$ROOT/bench/RESULTS.md"
cat "$OUT/SUMMARY.md"
echo "raw results: $OUT"
