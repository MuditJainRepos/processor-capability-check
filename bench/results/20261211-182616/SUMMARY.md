# ggml native-vs-generic benchmark (this machine)

- **generic**: build_commit=e43fe3b build_number=1 backends=CPU
- **native**: build_commit=e43fe3b build_number=1 backends=CPU
- **system**: build_commit=unknown build_number=0 backends=CPU
- Baseline for speedup: `generic`

## Threads = 4

| Test | generic | native | system |
|---|---:|---:|---:|
| prompt (pp) | 57.66 t/s (n=3, 56.8–61.5) | 90.39 t/s (**1.57x**, n=3, 89.8–91.9) | 57.50 t/s (**1.00x**, n=3, 53.4–58.4) |
| generation (tg) | 32.92 t/s (n=3, 30.4–32.9) | 40.23 t/s (**1.22x**, n=3, 40.2–40.6) | 30.85 t/s (**0.94x**, n=3, 30.4–32.9) |

> Method: same llama.cpp source commit for `generic` and `native`; the only intended difference is `GGML_NATIVE` (generic = `-march=armv8-a`, native = `-mcpu=native` + ggml feature probes). `system` is the stock Termux llama-bench, shown as a sanity reference (it is not necessarily the same source commit). Runs are interleaved (order rotated per round) to cancel thermal drift; values are medians of the per-round `avg_ts` reported by llama-bench, which itself averages `-r` repetitions, with a cooldown between runs (see run_benchmark.sh). Ranges show the min–max across rounds: a wide range means thermal/scheduler noise, trust the median ordering only where ranges separate. Unpinned scheduler placement is used by default (real-world conditions), so expect run-to-run variance on big.LITTLE hardware.
