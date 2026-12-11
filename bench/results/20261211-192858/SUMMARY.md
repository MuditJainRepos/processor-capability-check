# ggml native-vs-generic benchmark (this machine)

- **generic**: build_commit=e43fe3b build_number=1 backends=CPU
- **allvariants**: build_commit=e43fe3b build_number=1 backends=CPU
- **native**: build_commit=e43fe3b build_number=1 backends=CPU
- **nokleidi**: build_commit=e43fe3b build_number=1 backends=CPU
- Baseline for speedup: `generic`

## Threads = 4

| Test | generic | allvariants | native | nokleidi |
|---|---:|---:|---:|---:|
| prompt (pp) | 49.74 t/s (n=3, 41.5–54.2) | 86.63 t/s (**1.74x**, n=3, 67.6–87.2) | 69.23 t/s (**1.39x**, n=3, 60.7–85.9) | 80.72 t/s (**1.62x**, n=3, 61.1–81.5) |
| generation (tg) | 25.79 t/s (n=3, 12.8–32.2) | 33.22 t/s (**1.29x**, n=3, 26.7–38.2) | 32.30 t/s (**1.25x**, n=3, 24.7–37.6) | 36.78 t/s (**1.43x**, n=3, 25.4–37.1) |

> Method: same llama.cpp source commit for `generic` and `native`; the only intended difference is `GGML_NATIVE` (generic = `-march=armv8-a`, native = `-mcpu=native` + ggml feature probes). `system` is the stock Termux llama-bench, shown as a sanity reference (it is not necessarily the same source commit). Runs are interleaved (order rotated per round) to cancel thermal drift; values are medians of the per-round `avg_ts` reported by llama-bench, which itself averages `-r` repetitions, with a cooldown between runs (see run_benchmark.sh). Ranges show the min–max across rounds: a wide range means thermal/scheduler noise, trust the median ordering only where ranges separate. Unpinned scheduler placement is used by default (real-world conditions), so expect run-to-run variance on big.LITTLE hardware.
