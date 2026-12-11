# Library optimization audit vs. this processor

- Hardware (`/proc/cpuinfo`): Qualcomm Technologies, Inc SM8250_AC
- HWCAP: `0x119fff`  features: AES, ASIMD/NEON, ASIMDHP, ASIMDRDM, CRC32, DotProd, FP, FPHP/FP16, LRCPC, PMULL, SHA1, SHA2
- CPUINFO Features: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm lrcpc dcpop asimddp
- Libraries scanned: 42  skipped (> 25 MiB): 1 (libggml-vulkan.so)
- Tool: `/data/data/com.termux/files/usr/bin/llvm-objdump -d --no-show-raw-insn`, counting the mnemonic field only (symbol annotations in operands are not counted)

| Library | Size | instrs | NEON vec ops | FMA | FP16 vec arith | DotProd | i8mm | AES | PMULL | SHA | CRC32 | SVE | dispatch markers |
|---|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|--:|---|
| libbrotlicommon.so | 130 KiB | 526 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libbrotlidec.so | 44 KiB | 7448 | 97 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libbrotlienc.so | 668 KiB | 87804 | 1572 | 174 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libbz2.so.1.0.8 | 49 KiB | 8563 | 10 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libcrypto.so.3 | 5091 KiB | 510430 | 33402 | 0 | 0 | 0 | 0 | 10025 | 828 | 4107 | 0 | 1240 | getauxval, armcap |
| libcurl.so | 995 KiB | 175928 | 309 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libgcrypt.so | 1041 KiB | 154954 | 19769 | 0 | 0 | 0 | 0 | 6519 | 254 | 305 | 0 | 897 | getauxval |
| libggml-base.so | 765 KiB | 137622 | 10401 | 1942 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libggml-cpu.so | 919 KiB | 177503 | 17414 | 2068 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval, cpu_has |
| libggml.so | 59 KiB | 9016 | 43 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libgmp.so | 393 KiB | 64134 | 161 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libgmpxx.so | 47 KiB | 5608 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libgnutls-dane.so | 136 KiB | 9570 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libgnutls.so | 1982 KiB | 226904 | 131 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libgnutlsxx.so | 78 KiB | 6509 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libharfbuzz-cairo.so | 46 KiB | 5311 | 68 | 21 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libharfbuzz-gobject.so | 117 KiB | 1525 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libharfbuzz-gpu.so | 174 KiB | 8971 | 78 | 80 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libharfbuzz-raster.so | 90 KiB | 14327 | 395 | 153 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libharfbuzz-subset.so | 1706 KiB | 335435 | 1049 | 78 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libharfbuzz-vector.so | 102 KiB | 15325 | 131 | 61 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libharfbuzz.so | 1297 KiB | 219253 | 691 | 89 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-batched-bench-impl.so | 54 KiB | 8505 | 17 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libllama-bench-impl.so | 328 KiB | 53135 | 78 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-cli-impl.so | 222 KiB | 38063 | 208 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-common.so | 4652 KiB | 746127 | 2020 | 4 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-completion-impl.so | 105 KiB | 16269 | 40 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-fit-params-impl.so | 47 KiB | 7379 | 17 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libllama-perplexity-impl.so | 138 KiB | 24725 | 219 | 47 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama-quantize-impl.so | 81 KiB | 12557 | 61 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libllama-server-impl.so | 6681 KiB | 571104 | 1364 | 5 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libllama.so | 3862 KiB | 623316 | 2220 | 41 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| liblz4.so | 168 KiB | 35992 | 111 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| liblzma.so.5.8.5 | 159 KiB | 24637 | 74 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 8 | 0 | getauxval |
| libnettle.so.8.11 | 304 KiB | 35785 | 1526 | 0 | 0 | 0 | 0 | 690 | 41 | 130 | 0 | 0 | getauxval |
| libpng16.so | 174 KiB | 27899 | 168 | 7 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libpython3.14.so | 5802 KiB | 714945 | 5575 | 48 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libpython3.so | 4 KiB | 50 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libsqlite3.so.3.55.0 | 1219 KiB | 218401 | 285 | 22 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |
| libssl.so.3 | 860 KiB | 121849 | 151 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | getauxval |
| libz.so.1.4 | 72 KiB | 11525 | 14 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 9 | 0 | - |
| libzstd.so.1.6.0 | 616 KiB | 135516 | 1939 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | - |

## Findings / optimization opportunities

- `libbrotlidec.so`: already uses ASIMD/NEON
- `libbrotlienc.so`: already uses ASIMD/NEON
- `libbz2.so.1.0.8`: already uses ASIMD/NEON
- `libcrypto.so.3`: already uses AES, PMULL, SHA1, SHA2; dispatch markers: getauxval, armcap
- `libgcrypt.so`: already uses AES, PMULL, SHA1, SHA2; dispatch markers: getauxval
- `libggml-cpu.so`: CPU has DotProd, FPHP/FP16 but library contains 0 such instructions. quantized matmul (vec_dot) uses SDOT/UDOT + FP16 vector arithmetic when compiled in; rebuild with GGML_NATIVE=ON or GGML_CPU_ALL_VARIANTS=ON+GGML_BACKEND_DL=ON so the best-scoring ggml-cpu variant is loaded at runtime (see docs/GGML_AND_EXEMPLARS.md)
- `liblz4.so`: already uses ASIMD/NEON
- `liblzma.so.5.8.5`: already uses CRC32, ASIMD/NEON; dispatch markers: getauxval
- `libnettle.so.8.11`: already uses AES, PMULL, SHA1, SHA2; dispatch markers: getauxval
- `libpng16.so`: already uses ASIMD/NEON
- `libz.so.1.4`: already uses CRC32, ASIMD/NEON
- `libzstd.so.1.6.0`: already uses ASIMD/NEON

> Presence of an instruction in the binary does not guarantee the hot path uses it (it may sit behind a runtime check, as in OpenSSL's SVE/AES paths), but **absence** is conclusive: a generic-baseline build cannot emit instructions for extensions it was not compiled for. The portable fix is the ggml/Highway pattern -- build several variants (or one binary with internally dispatched kernels), detect once at load/first use, fall back gracefully -- rather than a single `-march=<this CPU>` build that SIGILLs elsewhere.
