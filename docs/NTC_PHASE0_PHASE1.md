# Mobile NTC on SM8250/Adreno 650 — Phase 0 probe + Phase 1 harness

Device: RMX3371, Snapdragon 870 / SM8250-AC, Kryo 585, Adreno 650
(`a6xx_gen3`), Android 14 / SDK 34, vendor API 30, no root, KGSL kernel.
Branch: `ntc/mobile-probe-harness` (worktree off main `b9ebaa7`).

Context: landscape reports in `DeepSeek conversation.md` (attached) point
to an open Android/Vulkan NTC benchmark gap. The two reports contradict
each other on greybrick: the second claims no public repo exists; the
first (audit) claims MIT + iPhone 17 Pro Max benchmarks. Verified live
2026-12-12: `HenryBao912/greybrick` exists, MIT, updated 2026-12-12.
Treat remaining report numbers (Unity 7 dates, cooperative-vector
driver claims, etc.) as unverified until checked against primary
sources. What matters for *this* device is measured below.

## Phase 0 — capability probe (`tools/ntc_vkprobe.c`)

Same dlopen-dispatched binary on both stacks (switch only
`LD_LIBRARY_PATH`/`VK_ICD_FILENAMES`). Re-running with
`apiVersion=1.0` instance creation makes the generic loader filter
Features2 `pNext` chains (1.2 features read back zero) — the probe
requests the loader version capped at 1.3.

| Capability | Proprietary (system loader) | Patched MFAC Turnip (generic loader) |
|---|---|---|
| Device / driver | Adreno (TM) 650, driver `0x801f6000` | Turnip Adreno (TM) 650, driver `0x06863063` |
| Device apiVersion | **1.1.128** (frozen) | **1.3.368** |
| Instance apiVersion | 1.3.0 (loader, misleading) | 1.4.371 |
| `shaderFloat16` | 1 | 1 |
| `textureCompressionASTC_LDR` | 1 | 1 |
| `textureCompressionBC` | **0** (BC7/BC1 formats `sampled=0`) | 1 (BC formats sampled — Mesa-side; do not design for this, it is not shippable Android behaviour) |
| `textureCompressionETC2` | 1 | 1 |
| `samplerAnisotropy` | 1 (max 16×) | 1 (max 16×) |
| `VK_KHR_shader_integer_dot_product` | 0 | 1 (but n>8 int-dot results still wrong, #33922 class — not used here) |
| `VK_KHR_cooperative_matrix` | 0 | 0 |
| `VK_EXT_cooperative_vector` | 0 | 0 |
| `VK_ARM_tensors` / `VK_ARM_data_graph` | 0 / 0 | 0 / 0 |
| `timelineSemaphore` (1.2 feat) | 0 | 1 |
| `bufferDeviceAddress` (1.2 feat) | 1 reported, **but** core-name dispatch is null on this 1.1 device (ggml PR #34420 root cause) — KHR ext present | 1 |
| `storageBuffer8BitAccess` | 0 | 1 **patched** / 0 unpatched MFAC (our Mesa patch, `docs/patches/mesa-a6xx-gen3-8bit-storage.patch` on the buildopt branch) |
| Subgroup size (compute) | 64 | 128 |
| Queue family 0 | graphics+compute-ish flags `0x13`, count 3 | flags `0x7`, count 1 |
| `timestampPeriod` | 52.0833 ns | 52.0833 ns |
| Timestamps | 48-bit valid | 48-bit valid |

ASTC formats (both stacks, optimal tiling): every 2D block from 4×4 to
12×12 reports `SAMPLED` + `SAMPLED_IMAGE_FILTER_LINEAR`, UNORM and
SRGB. ASTC-latent sampling with free hardware trilinear/aniso is
therefore available on *both* stacks — a fragment decoder needs no
1.2 features at all.

Conclusions carried into design:

1. **BC1-latent codecs (Unity/Intel/Ubisoft/RTXNTC desktop paths) are
   dead on the proprietary stack** (`textureCompressionBC=0`). Turnip's
   BC support is a Mesa-side bonus, not a portable Android target.
   ASTC latents (FNTC-style) are the only defensible latent format here.
2. No cooperative-vector/matrix path exists on this silicon under
   either driver. Tier-1 INT8/DP4a designs from the reports do not
   port: int-dot absent on proprietary, wrong-result class on Turnip.
   FP16/FMA fragment math is the portable path (both support it).
3. Avoid SSBO 8-bit loads entirely: store latents in ASTC textures and
   read them with `texture()`. This sidesteps both the proprietary
   `storageBuffer8BitAccess=0` and unpatched-Turnip silent-garbage bug.

### Telemetry availability (unrooted Termux uid)

- Thermal zones: readable (`/sys/class/thermal/thermal_zone*/temp`,
  many junk zones — filter 5–105 °C as the harness does).
- CPU freq caps/cur: readable (`scaling_max_freq`/`scaling_cur_freq`).
- Battery/power: **not readable**. `/sys/class/power_supply/*` →
  `Permission denied`; `/system/bin/dumpsys battery` → service not
  visible; `dumpsys batterystats` → missing `android.permission.DUMP`.
  KGSL `devfreq/cur_freq` also denied. Wattage will require a future
  APK using `BatteryManager` properties — same hole the reports flag
  industry-wide.

## Phase 1 — harness (`tools/ntc_bench.c`, `scripts/build_ntc.sh`, `scripts/run_ntc.sh`)

Offscreen fullscreen-triangle Vulkan program, one GPU-timestamped
render pass per iteration (TOP→BOTTOM timestamps in-command), fence
per submit, centre-pixel readback after frame 0. Modes:

- `mac`: synthetic FP32 FMA sweep (`tools/ntc_shaders/macsweep.frag`),
  4 independent accumulators, tiers at compile time
  (effective MACs/texel = iters4×16): 64 / 176 / 800 / 4416.
  CPU mirror of the centre pixel printed with max abs error.
- `sample`: one hardware tap of an uploaded RGBA8 gradient texture.
- `astc`: one hardware tap of a `.astc` file (header parsed for block
  size/dims; buffer→image upload at offset 16).

Correctness (720p sweep): unsaturated tiers mirror error ≤0.0017;
4416 tier expected values exceed 1.0 and saturate UNORM8 (mirror now
clamps; centres byte-identical across stacks: 255,255,255,255).
Sample/ASTC centres byte-identical across stacks at both resolutions.

### Results — MAC sweep, 1280×720, 20 timed + 5 warmup (initial sweep, not cooled-interleaved protocol)

| Tier (MACs/texel) | Proprietary median | Turnip median | Notes |
|---:|---:|---:|---|
| sample RGBA8 (baseline) | 0.156 ms | 0.284 ms | renderpass+1 tap overhead floor |
| 64 | 0.312 ms | 0.383 ms | overhead-dominated |
| 176 | 1.282 ms | 0.664 ms | |
| 800 | 3.912 ms | 6.684 ms | **Turnip regression anomaly** (see below) |
| 4416 | 18.92 ms (min 14.23) | 27.58 ms (min 21.01) | high variance at this tier |

Marginal (minus sample baseline) at 176 MACs: proprietary ≈1.13 ms
(~144 GMAC/s), Turnip ≈0.38 ms (~427 GMAC/s) — small-tier subtraction
is overhead-sensitive; treat totals as primary.

Projections (linear pixel scaling, crude): single-decode 1080p at
176 MACs ≈ 2.9 ms proprietary / 1.5 ms Turnip; 8-tap trilinear-style
decode (MLP per tap) ≈ 55% of a 16.7 ms frame on proprietary at 720p,
20% on Turnip. At 4416 MACs (greybrick v2 class) even single-decode
1080p projects to 43–62 ms — per-pixel greybrick-class decode is
infeasible on this 2020 silicon, consistent with its A19 Pro failure.

### Results — texture sampling, 1152×648, same protocol

| Arm | Proprietary | Turnip |
|---|---:|---:|
| ASTC 4×4 (746,512 B file) | 0.131 ms | 0.227 ms |
| ASTC 6×6 (331,792 B file) | 0.125 ms | 0.225 ms |
| RGBA8 | 0.134 ms | 0.223 ms |

All formats cost the same within noise: the texture (≤0.75 MB) is hot
in cache and the pass is overhead-dominated. This does **not** prove
ASTC 6×6 bandwidth wins in real scenes — only that fixed-function
sampling of either block size is effectively free next to MLP math.

### Anomalies / caveats

- **Turnip mac800 regression** (6.68 ms vs proprietary 3.91 ms, while
  Turnip wins at 176): same SPIR-V both stacks, so this is backend
  codegen (loop unroll/register allocation at iters4=50 suspected).
  Follow-up: ir3 disassembly/register counts before trusting any
  Turnip tier curve.
- High-tier variance (4416: min ≪ median): short sequential runs,
  clock ramp/interference. Publication numbers need the cooled
  interleaved protocol from `bench/RESULTS.md`.
- CPU `scaling_cur_freq` for cpu7 sat at 844800 kHz through most runs
  (fence-waiting host); thermal zones stayed 40–51 °C in these brief
  sweeps. No sustained-thermal claim yet.
- astcenc: upstream linux-arm64 binary is glibc-linked and will not
  exec under Bionic (Termux glibc loader path also fails on its
  `libc.so` script). Built from source on-device instead:
  `git clone --depth 1 --branch 5.7.1 ARM-software/astc-encoder`,
  cmake/Ninja, `ASTCENC_ISA_NEON=ON`, others OFF (≈1 min, -j4).
  Gradient input from `tools/ntc_make_gradient.py`.

## Gate status

- Gate 1 (correctness): **pass** — readback vs CPU mirror and
  cross-stack byte-identical centres, all modes.
- Gate 2 (ASTC-latent sampling on both stacks): **pass**.
- Next (Phase 2): FNTC-tier decoder shader — sample ASTC feature
  texture(s), apply 8→9 affine + Hard-Swish (72 MACs) in FP16
  fragment, weights via UBO; synthetic weights first for timing,
  then a trained 512²/1K material for quality (FLIP/PSNR vs raw and
  vs ASTC 6×6 at equal bpp). Texel-cache fill mode only after per-pixel
  Tier-0 economics are known on this silicon.
