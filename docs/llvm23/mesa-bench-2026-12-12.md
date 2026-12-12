# Corrected Mesa stack vs CPU: protocol bench (2026-12-12)

Script: `scripts/bench-mesa-corrected.sh`. Qwen2.5-0.5B Q4_K_M,
`-p 512 -n 128 -t 4 -r 3`, 3 outer rounds interleaved (rotated order),
cooled before every run (max thermal ≤55 °C AND cpu4 cap restored to
2419200). GPU config: patched MFAC Mesa (gen3 storage_8bit) +
`GGML_VK_DISABLE_INTEGER_DOT_PRODUCT=1`, `-ngl 0` hybrid (GPU prompt
matmul, CPU batch-1 decode). CPU config: all-variants build
(`android_armv8.2_2` SDOT).

Correctness gate passed first: GPU perplexity 1.0277 (CPU ref 1.0274).

| Config | pp512 median (vals) | tg128 median (vals) |
|---|---|---|
| CPU all-variants | 92.80 (60.01, 92.80, 93.36) | 30.50 (30.50, 37.41, 26.61) |
| GPU hybrid (patched Mesa) | **128.72** (128.72, 127.39, 134.62) | 31.19 (23.86, 31.19, 43.12) |

Parent-session CPU medians (same protocol/model): 86.63 / 33.22 t/s.

Interpretation:

- **Prompt: GPU hybrid is reliably faster** (~1.4× this session's CPU
  median, ~1.5× parent median), and much more consistent
  (127–135 t/s) than CPU prompt.
- **Generation: no reliable advantage.** Medians are equal within
  noise (31.2 vs 30.5) with wide overlapping ranges. Hybrid decode is
  CPU SDOT either way; the earlier single-run 41.5 t/s was a good draw,
  not a median. Do not cite it as GPU decode throughput.
- Caveats: run-start temps varied 40–54 °C after cooldown waits; one
  GPU run peaked at 90.3 °C junction temp; CPU round-1 prompt
  (60.0 ± 11.8) looks like a scheduler/thermal outlier. Ranges, not
  just medians, should accompany any citation.

Raw logs (ephemeral tmp): `mesa-bench-20261212T041720Z/` with
cpu-r{1,2,3}.log, gpu-r{1,2,3}.log, ppl-gpu.log.
