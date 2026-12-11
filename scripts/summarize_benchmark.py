#!/usr/bin/env python3
"""
Summarize llama-bench JSON results produced by scripts/run_benchmark.sh.

Input dir contains files named:  <label>-t<threads>-r<round>.json
(llama-bench -o json output; each file has a prompt-processing row
n_prompt>0 and a text-generation row n_gen>0.)

Output: markdown summary (stdout, or --out file) with median avg_ts
(tokens/sec) per label/threads/test and speedup vs. the first label
in --baseline (default: generic).
"""
import argparse
import glob
import json
import os
import statistics
import sys


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("results_dir")
    ap.add_argument("--baseline", default="generic")
    ap.add_argument("--out", default=None)
    args = ap.parse_args()

    data = {}   # (label, threads, kind) -> [avg_ts, ...]
    meta = {}
    for path in sorted(glob.glob(os.path.join(args.results_dir, "*.json"))):
        name = os.path.basename(path)
        try:
            label, rest = name.split("-t", 1)
            threads = int(rest.split("-r")[0])
        except ValueError:
            continue
        try:
            with open(path) as fh:
                rows = json.load(fh)
        except (json.JSONDecodeError, OSError) as exc:
            print(f"warning: skipping {name}: {exc}", file=sys.stderr)
            continue
        for row in rows:
            kind = "prompt (pp)" if row.get("n_prompt", 0) > 0 else \
                   "generation (tg)" if row.get("n_gen", 0) > 0 else None
            if kind:
                data.setdefault((label, threads, kind), []).append(row["avg_ts"])
                meta.setdefault(label, row)

    labels = sorted({k[0] for k in data}, key=lambda x: (x != args.baseline, x))
    threadss = sorted({k[1] for k in data})
    kinds = ["prompt (pp)", "generation (tg)"]

    out = ["# ggml native-vs-generic benchmark (this machine)\n"]
    for label in labels:
        row = meta.get(label, {})
        out.append(f"- **{label}**: build_commit={row.get('build_commit')} "
                   f"build_number={row.get('build_number')} backends={row.get('backends')}")
    out.append(f"- Baseline for speedup: `{args.baseline}`")

    for threads in threadss:
        out.append(f"\n## Threads = {threads}\n")
        out.append("| Test | " + " | ".join(labels) + " |")
        out.append("|---|" + "---:|" * len(labels))
        for kind in kinds:
            cells = []
            base = None
            vals = {}
            for label in labels:
                v = data.get((label, threads, kind), [])
                vals[label] = statistics.median(v) if v else None
            base = vals.get(args.baseline)
            for label in labels:
                v = vals[label]
                if v is None:
                    cells.append("-")
                else:
                    samples = data[(label, threads, kind)]
                    rng = f"{min(samples):.1f}–{max(samples):.1f}"
                    if label == args.baseline or not base:
                        cells.append(f"{v:.2f} t/s (n={len(samples)}, {rng})")
                    else:
                        cells.append(f"{v:.2f} t/s (**{v/base:.2f}x**, n={len(samples)}, {rng})")
            out.append(f"| {kind} | " + " | ".join(cells) + " |")

    out.append(
        "\n> Method: same llama.cpp source commit for `generic` and `native`; "
        "the only intended difference is `GGML_NATIVE` (generic = "
        "`-march=armv8-a`, native = `-mcpu=native` + ggml feature probes). "
        "`system` is the stock Termux llama-bench, shown as a sanity "
        "reference (it is not necessarily the same source commit). "
        "Runs are interleaved (order rotated per round) to cancel thermal "
        "drift; values are medians of the per-round `avg_ts` reported by "
        "llama-bench, which itself averages `-r` repetitions, with a "
        "cooldown between runs (see run_benchmark.sh). Ranges show the "
        "min–max across rounds: a wide range means thermal/scheduler "
        "noise, trust the median ordering only where ranges separate. "
        "Unpinned scheduler placement is used by default (real-world "
        "conditions), so expect run-to-run variance on big.LITTLE hardware."
    )
    text = "\n".join(out) + "\n"
    if args.out:
        with open(args.out, "w") as fh:
            fh.write(text)
        print(f"wrote {args.out}")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
