Title: turnip/a6xx: shaders requiring StorageBuffer8BitAccess miscompile silently (wrong results) instead of failing pipeline creation

---
### Summary

On Adreno 650 (a6xx), Turnip accepts ggml's quantized matmul pipelines whose
SPIR-V declares the `StorageBuffer8BitAccess` capability, even though the
device reports `storageBuffer8BitAccess = false` and does not expose
`VK_KHR_8bit_storage`. The pipelines are created successfully but produce
wrong results. Float pipelines (no 8-bit storage accesses) are correct.

### Environment

- GPU: Adreno 650 (SM8250), stock Android kernel (KGSL), Termux userspace
- Drivers tested: Mesa 26.3.2 (Termux `mesa-vulkan-icd-freedreno`) and
  MFAC Mesa 27.0.0-devel-20261129 (KGSL backend fork) — both reproduce
- Device reports: `apiVersion 1.3.x`, `storageBuffer8BitAccess = false`,
  `VK_KHR_8bit_storage` not exposed, `storageBuffer16BitAccess = true`

### Reproduction

Build ggml's `test-backend-ops` with the Vulkan backend and run the
MUL_MAT suite on Turnip/Adreno 650:

```
./test-backend-ops -b Vulkan0 -o MUL_MAT
```

Representative results (MFAC Mesa):

- `type_a=f32/f16/bf16`: all pass (185/185)
- `type_a=q6_K`: 29/29 FAIL, errors ~1-4 (uncorrelated with reference)
- `type_a=q1_0/q2_0/q3_K/iq*/mxfp4/nvfp4`: ~100% FAIL
- `type_a=q4_K`: 4/55 FAIL (the n=9 matmul shapes; the rest pass)

End-to-end symptom in llama.cpp: with quantized weights on Turnip,
perplexity is uniform-random (151936.0, the vocab size, on Qwen2.5-0.5B
Q4_K_M) while the same model on CPU gives 1.03 on the same text. The
SPIR-V modules pass `spirv-val`. Disassembly shows they declare:

```
OpCapability StorageBuffer8BitAccess
```

Float-type pipelines from the same suite pass, which run through the
same driver and dispatch paths minus the 8-bit accesses.

### Expected vs actual

Expected: either lower 8-bit storage accesses correctly on a6xx, or fail
pipeline creation (e.g. `VK_ERROR_FEATURE_NOT_PRESENT`) when a shader
requires a capability the device does not expose. Actual: pipelines are
created and dispatched, silently producing wrong results. (On the mesa-dev
thread about a similar Adreno 702 report, the SPIR-V frontend logs
`Unsupported SPIR-V capability: SpvCapabilityStorageBuffer8BitAccess` as a
non-fatal warning and continues.)

### Related

- ggml-org/llama.cpp#33922 (Turnip a6xx integer-dot wrong results, Mesa ir3)
- ggml-org/llama.cpp#28635 (Adreno 830 pipeline creation failures)
- ggml-org/llama.cpp#25734 (subgroupSize=128 warptile bug, fixed)
- mesa-dev archive, July 2026: Karmjit Mahil on ggml shaders vs
  `storageBuffer8BitAccess` on A702/A750
