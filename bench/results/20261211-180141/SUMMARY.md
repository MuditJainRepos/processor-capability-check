# ggml native-vs-generic benchmark (this machine)

- **generic**: build_commit=e43fe3b build_number=1 backends=CPU
- **native**: build_commit=e43fe3b build_number=1 backends=CPU
- **system**: build_commit=unknown build_number=0 backends=CPU
- Baseline for speedup: `generic`

## Threads = 4

| Test | generic | native | system |
|---|---:|---:|---:|
| prompt (pp) | 52.18 t/s (n=2) | 80.65 t/s (**1.55x**, n=2) | 49.93 t/s (**0.96x**, n=2) |
| generation (tg) | 33.17 t/s (n=2) | 34.71 t/s (**1.05x**, n=2) | 23.53 t/s (**0.71x**, n=2) |

## Threads = 8

| Test | generic | native | system |
|---|---:|---:|---:|
| prompt (pp) | 43.86 t/s (n=2) | 56.06 t/s (**1.28x**, n=2) | 50.47 t/s (**1.15x**, n=2) |
| generation (tg) | 7.24 t/s (n=2) | 16.30 t/s (**2.25x**, n=2) | 10.14 t/s (**1.40x**, n=2) |

> Method: same llama.cpp source commit for `generic` and `native`; the only intended difference is `GGML_NATIVE` (generic = `-march=armv8-a`, native = `-mcpu=native` + ggml feature probes). `system` is the stock Termux llama-bench, shown as a sanity reference (it is not necessarily the same source commit). Runs are interleaved (order rotated per round) to cancel thermal drift; values are medians of the per-round `avg_ts` reported by llama-bench, which itself averages `-r` repetitions. Unpinned scheduler placement is used (real-world conditions), so expect run-to-run variance on big.LITTLE hardware.
