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
