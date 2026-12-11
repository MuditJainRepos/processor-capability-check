#!/usr/bin/env python3
"""
Audit shared libraries against what THIS CPU can actually do.

Idea (from ggml / Highway / OpenBLAS / simdjson):
  1. Detect the processor's real capabilities (AArch64: HWCAP bits via
     getauxval(AT_HWCAP) + /proc/cpuinfo Features; x86-64: see src/cpu_level.c).
  2. For every library in use, disassemble it and count actual
     instructions of each optional ISA extension in the *mnemonic*
     field (so symbol names like aes_* in branch annotations don't
     inflate the counts).
  3. Flag libraries that are perf-relevant (crypto, compression,
     ML/matmul, image...) but contain ZERO instructions of an
     extension this CPU has -- i.e. optimization left on the table,
     the usual cause being a generic-baseline build
     (-march=armv8-a / x86-64-v1) chosen for portability.

Usage:
  python3 tools/audit_libraries.py                 # curated perf-relevant set under $PREFIX/lib
  python3 tools/audit_libraries.py --all           # every .so under $PREFIX/lib (slow)
  python3 tools/audit_libraries.py --lib-dir DIR --out REPORT.md
  python3 tools/audit_libraries.py LIB1.so LIB2.so # specific files

Requires llvm-objdump or objdump on PATH. Stdlib only.
"""
import argparse
import ctypes
import glob
import os
import re
import shutil
import subprocess
import sys
from collections import Counter

AT_HWCAP = 16

# Linux AArch64 HWCAP bits (asm/hwcap.h)
HWCAP = {
    "FP": 1 << 0, "ASIMD/NEON": 1 << 1, "AES": 1 << 3, "PMULL": 1 << 4,
    "SHA1": 1 << 5, "SHA2": 1 << 6, "CRC32": 1 << 7, "FPHP/FP16": 1 << 9,
    "ASIMDHP": 1 << 10, "ASIMDRDM": 1 << 12, "LRCPC": 1 << 15,
    "DotProd": 1 << 20, "SVE": 1 << 22, "ASIMDFHM/FP16-half": 1 << 23,
}

# Perf-relevant library families and what they could gain from.
# hint substring -> (extensions that help, explanation)
HINTS = [
    ("ggml", ("DotProd", "FPHP/FP16", "ASIMD/NEON"),
     "quantized matmul (vec_dot) uses SDOT/UDOT + FP16 vector arithmetic when compiled in; "
     "rebuild with GGML_NATIVE=ON or GGML_CPU_ALL_VARIANTS=ON+GGML_BACKEND_DL=ON so the "
     "best-scoring ggml-cpu variant is loaded at runtime"),
    ("llama", ("DotProd", "FPHP/FP16"),
     "same ggml-cpu backend as above"),
    ("crypto", ("AES", "PMULL", "SHA1", "SHA2"),
     "crypto should use hardware AES/PMULL/SHA via runtime armcap dispatch (OpenSSL does this)"),
    ("ssl", ("AES", "PMULL", "SHA1", "SHA2"), "TLS crypto -- see libcrypto"),
    ("gnutls", ("AES", "PMULL", "SHA1", "SHA2"), "crypto acceleration"),  # overridden in get_hint: delegates
    ("gcrypt", ("AES", "PMULL", "SHA1", "SHA2"), "crypto acceleration"),
    ("nettle", ("AES", "PMULL", "SHA1", "SHA2"), "crypto acceleration"),
    ("libz.", ("CRC32", "ASIMD/NEON"),
     "zlib CRC32/adler can use CRC32 instruction + NEON (zlib-ng style)"),
    ("zstd", ("ASIMD/NEON",), "compression loops / memcpy benefit from NEON (its checksum is xxHash64, not CRC32)"),
    ("lzma", ("CRC32", "ASIMD/NEON"), "xz CRC64 can use CRC32 instruction"),
    ("lz4", ("ASIMD/NEON",), "compression can use NEON"),
    ("brotli", ("ASIMD/NEON",), "compression can use NEON"),
    ("bz2", ("ASIMD/NEON",), "bzip2 is mostly scalar; low priority"),
    ("png", ("ASIMD/NEON",), "image filters can use NEON (libpng has NEON paths when enabled)"),
    ("jpeg", ("ASIMD/NEON",), "DCT/IDCT can use NEON"),
    ("webp", ("ASIMD/NEON",), "image codecs can use NEON"),
    ("openblas", ("ASIMD/NEON", "DotProd"),
     "BLAS GEMM should use NEON (+DYNAMIC_ARCH=1 for per-CPU kernels)"),
    ("blas", ("ASIMD/NEON",), "BLAS should use NEON kernels"),
    ("fftw", ("ASIMD/NEON",), "FFTW SIMD should use NEON"),
    ("python", (), "interpreter core is scalar by nature -- informational only"),
    ("sqlite", (), "mostly scalar/B-tree code -- informational only"),
]

def get_hint(name):
    """(extensions, explanation) for a library basename.

    Some libraries must not be flagged for missing instructions they
    never contain themselves: llama/ggml glue code calls libggml-cpu,
    and libssl/libgnutls delegate crypto to libcrypto/libnettle.
    """
    low = name.lower()
    if "libggml-cpu" in low:
        return (("DotProd", "FPHP/FP16", "ASIMD/NEON"),
                "quantized matmul (vec_dot) uses SDOT/UDOT + FP16 vector arithmetic when "
                "compiled in; rebuild with GGML_NATIVE=ON or "
                "GGML_CPU_ALL_VARIANTS=ON+GGML_BACKEND_DL=ON so the best-scoring "
                "ggml-cpu variant is loaded at runtime (see docs/GGML_AND_EXEMPLARS.md)")
    if "ggml" in low or "llama" in low:
        return ((), "calls libggml-cpu for its kernels -- audit that library, not this glue code")
    if "gnutls" in low or low.startswith("libssl"):
        return ((), "delegates crypto to libcrypto/libnettle -- audit those libraries")
    if "brotlicommon" in low:
        return ((), "mostly constant tables shared by the brotli encoder/decoder")
    for pat, exts, why in HINTS:
        if pat in low:
            return (exts, why)
    return ((), "")


CURATED_GLOBS = [
    "libggml*", "libllama*", "libcrypto*", "libssl*", "libz.so*", "libzstd*",
    "liblzma*", "liblz4*", "libbz2*", "libbrotli*", "libpng*", "libjpeg*",
    "libturbojpeg*", "libwebp*", "libopenblas*", "libblas*", "liblapack*",
    "libfftw*", "libgnutls*", "libgcrypt*", "libnettle*", "libgmp*",
    "libsqlite3*", "libpython*", "libcurl*", "libharfbuzz*",
]

DISPATCH_MARKERS = [b"hwcap", b"getauxval", b"armcap", b"cpu_has",
                    b"kleidi", b"kai_", b"__cpu_indicator", b"gb_hwcaps"]


def host_capabilities():
    caps = {}
    try:
        libc = ctypes.CDLL("libc.so")
        libc.getauxval.restype = ctypes.c_ulong
        hw = libc.getauxval(AT_HWCAP)
    except Exception:
        hw = 0
    caps["hwcap"] = hw
    caps["hwcap_features"] = [k for k, v in HWCAP.items() if hw & v]
    feats = ""
    try:
        with open("/proc/cpuinfo") as fh:
            for line in fh:
                low = line.lower()
                if not feats and low.startswith("features"):
                    feats = line.split(":", 1)[1].strip()
                elif low.startswith("hardware"):
                    caps["hardware"] = line.split(":", 1)[1].strip()
    except OSError:
        pass
    caps["cpuinfo_features"] = feats.split() if feats else []
    return caps


INSTR_LINE = re.compile(r"^\s*[0-9a-f]+:\s+(\S+)\s*(.*?)\s*$")
VEC_OPERAND = re.compile(r"\bv\d+\.(?:2d|4s|8h|16b|8b|4h|2s|1d|2q)\b")
SVE_OPERAND = re.compile(r"\b[zp]\d+\.")


def count_instructions(path, objdump):
    counts = Counter()
    total = 0
    proc = subprocess.run([objdump, "-d", "--no-show-raw-insn", path],
                          capture_output=True, text=True)
    if proc.returncode != 0:
        return None, proc.stderr.strip().splitlines()[-1:] or ["objdump failed"]
    for line in proc.stdout.splitlines():
        m = INSTR_LINE.match(line)
        if not m:
            continue
        total += 1
        mnem, operands = m.group(1), m.group(2)
        counts["total"] += 1
        if mnem in ("sdot", "udot", "sudot", "usdot"):
            counts["dotprod"] += 1
        elif mnem in ("smmla", "ummla", "smmls", "ummls"):
            counts["i8mm"] += 1
        elif mnem in ("aese", "aesd", "aesmc", "aesimc"):
            counts["aes"] += 1
        elif mnem in ("pmull", "pmull2"):
            counts["pmull"] += 1
        elif mnem.startswith("sha1") or mnem.startswith("sha256") or mnem.startswith("sha512"):
            counts["sha"] += 1
        elif mnem.startswith("crc32"):
            counts["crc32"] += 1
        elif mnem in ("fmla", "fmls", "fmadd", "fmsub", "fnmadd", "fnmsub"):
            counts["fma"] += 1
        elif mnem.startswith("fcvt"):
            counts["fcvt"] += 1
        if mnem in ("fadd", "fmul", "fmla", "fmls", "fsub", "fdiv", "fmadd", "fmsub") \
                and re.search(r"\.(8h|4h|16h)\b", operands):
            # FP16 vector *arithmetic* (FEAT_FP16), unlike fcvt conversions
            # which exist in baseline NEON code.
            counts["fp16_vec"] += 1
        if VEC_OPERAND.search(operands):
            counts["neon_vec_ops"] += 1
        if SVE_OPERAND.search(operands):
            counts["sve_ops"] += 1
        if mnem.startswith(("cas", "swp", "ldadd", "stadd", "ldclr", "stclr")):
            counts["lse_atom"] += 1
    return counts, []


def dispatch_markers(path):
    found = []
    try:
        with open(path, "rb") as fh:
            data = fh.read()
    except OSError:
        return found
    low = data.lower()
    for marker in DISPATCH_MARKERS:
        if marker in low:
            found.append(marker.decode())
    return found


def ext_present(counts, ext):
    return {
        "DotProd": counts["dotprod"] > 0,
        "FPHP/FP16": counts["fp16_vec"] > 0,
        "ASIMD/NEON": counts["neon_vec_ops"] > 0,
        "AES": counts["aes"] > 0,
        "PMULL": counts["pmull"] > 0,
        "SHA1": counts["sha"] > 0,
        "SHA2": counts["sha"] > 0,
        "CRC32": counts["crc32"] > 0,
        "SVE": counts["sve_ops"] > 0,
    }.get(ext, False)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("files", nargs="*", help="specific .so files (default: curated set)")
    ap.add_argument("--lib-dir", default=os.path.join(os.environ.get("PREFIX", "/data/data/com.termux/files/usr"), "lib"))
    ap.add_argument("--all", action="store_true", help="scan every .so in --lib-dir")
    ap.add_argument("--max-size-mb", type=float, default=25.0, help="skip files larger than this")
    ap.add_argument("--out", default=None, help="write markdown report here (default: stdout)")
    args = ap.parse_args()

    objdump = None
    for cand in ("llvm-objdump", "objdump"):
        found = shutil.which(cand)
        if found:
            objdump = found
            break
    if not objdump:
        print("error: llvm-objdump/objdump not found on PATH", file=sys.stderr)
        return 2

    if args.files:
        paths = args.files
    elif args.all:
        paths = sorted(glob.glob(os.path.join(args.lib_dir, "*.so*")))
    else:
        paths = []
        for pat in CURATED_GLOBS:
            paths += glob.glob(os.path.join(args.lib_dir, pat))

    # dedupe symlinks, drop non-files
    seen, files = set(), []
    for p in paths:
        rp = os.path.realpath(p)
        if rp in seen or not os.path.isfile(rp):
            continue
        seen.add(rp)
        files.append(rp)
    files.sort()

    caps = host_capabilities()
    have = set(caps["hwcap_features"])
    # /proc/cpuinfo spellings -> capability names
    feat_map = {"asimd": "ASIMD/NEON", "aes": "AES", "pmull": "PMULL",
                "sha1": "SHA1", "sha2": "SHA2", "crc32": "CRC32",
                "fphp": "FPHP/FP16", "asimddp": "DotProd", "dotprod": "DotProd"}
    for f in caps["cpuinfo_features"]:
        if f in feat_map:
            have.add(feat_map[f])

    rows, findings, skipped = [], [], []
    for path in files:
        name = os.path.basename(path)
        size = os.path.getsize(path)
        if size > args.max_size_mb * 1024 * 1024:
            skipped.append(name)
            continue
        counts, err = count_instructions(path, objdump)
        if counts is None:
            findings.append(f"- `{name}`: objdump failed ({'; '.join(err)})")
            continue
        markers = dispatch_markers(path)
        rows.append((name, size, counts, markers))

        hint = get_hint(name)
        missing = [e for e in hint[0] if e in have and not ext_present(counts, e)]
        if missing:
            findings.append(f"- `{name}`: CPU has {', '.join(missing)} but library contains "
                            f"0 such instructions. {hint[1]}")
        elif hint[0]:
            used = [e for e in hint[0] if e in have and ext_present(counts, e)]
            if used:
                findings.append(f"- `{name}`: already uses {', '.join(used)}"
                                + (f"; dispatch markers: {', '.join(markers)}" if markers else ""))

    out = []
    out.append("# Library optimization audit vs. this processor\n")
    out.append(f"- Hardware (`/proc/cpuinfo`): {caps.get('hardware', 'unknown')}")
    out.append(f"- HWCAP: `0x{caps['hwcap']:x}`  features: {', '.join(sorted(have)) or 'unknown'}")
    out.append(f"- CPUINFO Features: {' '.join(caps['cpuinfo_features'])}")
    out.append(f"- Libraries scanned: {len(rows)}  skipped (> {args.max_size_mb:g} MiB): "
               f"{len(skipped)}{' (' + ', '.join(skipped) + ')' if skipped else ''}")
    out.append(f"- Tool: `{objdump} -d --no-show-raw-insn`, counting the mnemonic field only "
               f"(symbol annotations in operands are not counted)\n")
    out.append("| Library | Size | instrs | NEON vec ops | FMA | FP16 vec arith | DotProd | i8mm | AES | PMULL | SHA | CRC32 | SVE | dispatch markers |")
    out.append("|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|---|")
    for name, size, c, markers in rows:
        out.append(f"| {name} | {size/1024:.0f} KiB | {c['total']} | {c['neon_vec_ops']} | {c['fma']} "
                   f"| {c['fp16_vec']} | {c['dotprod']} | {c['i8mm']} | {c['aes']} | {c['pmull']} | {c['sha']} "
                   f"| {c['crc32']} | {c['sve_ops']} | {', '.join(markers) or '-'} |")
    out.append("\n## Findings / optimization opportunities\n")
    out.extend(findings or ["- none"])
    out.append(
        "\n> Presence of an instruction in the binary does not guarantee the hot path "
        "uses it (it may sit behind a runtime check, as in OpenSSL's SVE/AES paths), "
        "but **absence** is conclusive: a generic-baseline build cannot emit "
        "instructions for extensions it was not compiled for. The portable fix is the "
        "ggml/Highway pattern -- build several variants (or one binary with internally "
        "dispatched kernels), detect once at load/first use, fall back gracefully -- "
        "rather than a single `-march=<this CPU>` build that SIGILLs elsewhere."
    )
    text = "\n".join(out) + "\n"
    if args.out:
        with open(args.out, "w") as fh:
            fh.write(text)
        print(f"wrote {args.out} ({len(rows)} libraries, {len(skipped)} skipped)")
    else:
        print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
