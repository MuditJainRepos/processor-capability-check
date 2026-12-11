# Cloud cross-compile (GitHub Actions, Phase 1 POC)

Offloads the *compile* of llama.cpp's Android all-variants build to a
free GitHub-hosted runner; the *benchmark* still runs on the phone
(SM8250), so results stay comparable with `bench/build-generic` and
`bench/build-native`.

Workflow: `.github/workflows/build-allvariants-android.yml`
(runner: `ubuntu-24.04`, Android NDK r27c, `arm64-v8a`,
`android-26` by default, `ANDROID_STL=c++_static` so no
`libc++_shared.so` dependency is introduced).

## Trigger

```sh
# from Termux, inside this repo
gh workflow run build-allvariants-android.yml
gh run watch
```

Or just push a change to the workflow file / submodule pin on `main`.

## Download artifacts to the phone

```sh
mkdir -p bench/build-allvariants-cloud
gh run download -n llama-bench-android-allvariants -D bench/build-allvariants-cloud/bin
```

The artifact contains `llama-bench` plus `libggml*.so` /
`libllama*.so` / `libggml-cpu-android_*.so`, ready to run with
`LD_LIBRARY_PATH=bench/build-allvariants-cloud/bin` (same pattern as
`scripts/run_benchmark.sh`).

## Notes

- Only `GGML_CPU_ALL_VARIANTS` builds can move off-device: every
  variant is compiled with explicit `-march` flags and the host CPU
  is never probed. `GGML_NATIVE=ON` builds must stay on the phone.
- llama.cpp is pinned as a submodule (`bench/llama.cpp-src`,
  `.gitmodules`); bump it by committing a new gitlink.
- Standard runners are free and unlimited in public repositories.

## POC results (2026-12-11, SM8250 / Termux)

Two workflow runs (`48793474039`, `48794548793`, `ubuntu-24.04`):

- Compile step (`cmake --build --target llama-bench -j4`): **2m49s–4m15s**;
  whole job including NDK install and submodule checkout: ~3.5–5 min.
  For comparison, the equivalent local Termux build
  (`bench/build-allvariants/`, ccache warm, other sessions running)
  produced artifacts over ~9 min of wall time while thermally
  loading the phone. Treat this as indicative, not a controlled A/B.
- Artifact after `llvm-strip --strip-unneeded`: **19 MB** total
  (unstripped was 196 MB); 7 `libggml-cpu-android_*.so` variants,
  matching the local build.
- On-device verification: AArch64 ELF, `.note.android.ident`
  API 26 (NDK r27c), **no `libc++_shared.so` dependency**
  (`ANDROID_STL=c++_static`; the Termux build needs it), and a smoke
  `llama-bench -p 64 -n 16 -t 4 -r 1` run exits 0 and loads
  `libggml-cpu-android_armv8.2_2.so` as expected on SM8250.
  (Smoke numbers are not comparable to `bench/RESULTS.md`, which
  uses `-p 512 -n 128 -r 3`, 3 interleaved rounds.)

## Workflow v3 results (2026-12-11, measured A/B)

Research basis: upstream llama.cpp CI caches compilations with
ccache in the GitHub Actions cache (one entry per job, save on
`master` only); it moved to Hugging Face Buckets only after 100+
jobs outgrew the 10 GB/repo cache — unnecessary at this scale.
We use sccache's GitHub-Actions-cache backend instead
(`mozilla-actions/sccache-action`, `SCCACHE_GHA_ENABLED=true`,
CMake compiler launchers), which needs no extra service.

| Scenario | Compile step | Whole job | sccache |
|---|---|---|---|
| Cold (no cache) | 4m42s | 5m42s | 0/248 hits (populate) |
| Warm, same NDK path | **13s** | **55s** | **248/248 hits** |
| Warm + NDK toolcache cache | 14s | 73s | 248/248 hits |

- **Cache-key trap (measured):** a "warm" run scored 0 hits when
  the NDK install path changed (`~/.setup-ndk/...` vs
  `/opt/hostedtoolcache/ndk/...`) — header paths in preprocessed
  output differ, so every hash misses. Keep the NDK path stable.
- **Rejected: setup-ndk `local-cache`** — restore lost clang
  symlinks, configure failed (`clang: not a full path...`).
- **Rejected: `actions/cache` of the NDK toolcache dir** — restore
  took 6s but `setup-ndk` didn't recognize the restored dir
  (hidden toolcache `.complete` marker isn't cached) and
  re-downloaded (38s): net slower. Plain download (~32s) kept.
- **Rejected: ARM runner for cross-compile** — `setup-ndk` errors
  `Unsupported host "linux-arm64"`. ARM is used in `ci.yml`
  (native tests, passes) where that's not an issue.
- **Not adopted: per-variant matrix split** — each of 7 jobs would
  recompile the common libraries; ~7x total CPU to save ~2 min
  wall-clock on a free runner, and warm builds take 13s anyway.
- **Adopted:** checkout@v7 / upload-artifact@v7 (Node 24),
  Dependabot weekly for `github-actions`, `-j $(nproc)`, 60-min
  job timeout, arch-generic (`uname -m`) readelf/strip paths.
- **New `ci.yml`** (project code, x64+ARM `make test`/`make lib`,
  x86 hwcaps demo) immediately found two portability bugs that
  Termux/clang masked — fixed in `7eeb79d` (`_POSIX_C_SOURCE` for
  `clock_gettime` under `-std=c11`; ARM-only helper compiled out
  on x86). CI is green on both architectures (~16s/job).
