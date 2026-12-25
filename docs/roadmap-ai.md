# AI Training & Inference Roadmap

How YwmaaEngine runs and trains neural networks **without requiring CUDA** — powering on-device NPC/RL policies, **quantized LLMs** (small local models up to multi-GPU), neural rendering (**Neural Irradiance Volume**, denoising, upscaling), and headless robotics/RL training across **NVIDIA, AMD, Intel, mobile, and WebGPU** GPUs.

**After each finished step:** update this file (remove the finished step, record results in `docs/ai-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Measured Baseline (RTX 3070 & Mali-G610)

From [roadmap-engine.md](roadmap-engine.md#directions) (4096×4096 matmul, TFLOPS):

| Path | 16-bit floats | 32-bit floats |
|---|---:|---:|
| CUDA (cuBLAS) | 41–44 (32 with fp32 accum) | 7.8 |
| Vulkan, GLSL + NVIDIA flexible cooperative matrix | 35–36 | — |
| Vulkan, GLSL + `VK_KHR_cooperative_matrix` | 27–31 | — |
| Vulkan, WGSL + `VK_KHR_cooperative_matrix` | 25–28 | — |
| Vulkan, plain WGSL compute | 5.5–6 | 4.3 |

- **Takeaway:** Speed comes from hardware **matrix units**, not CUDA itself. Plain WGSL is ~7× slower than CUDA at fp16, whereas `VK_KHR_cooperative_matrix` hits ~65–85% of cuBLAS portably across vendors.
- **Mobile:** Mali-G610 achieved ~0.19 TFLOPS — phones target small on-device inference and quantized tiny models, not training.

## Architecture

```text
Standalone Library (`zig build ai-library`) + Optional Engine Module (`-Dai-ml=true|false`, off by default)
  ├── Models & I/O: safetensors · GGUF (quantized LLMs) · ONNX graph import · native .ymodel
  ├── High-Level Modules: MLP / Linear · Conv · LayerNorm / RMSNorm · RoPE · Multi-Head / Flash Attention
  │                       KV-Cache · Quantization (Q4/Q8/fp16) · Tokenizer (BPE/SentencePiece)
  ├── Training Engine (Phase 2): tape/DAG Autograd · AdamW / SGD · Mixed Precision · Gradient Checkpointing
  │                              Checkpoints & Resume · Headless YWORLD + YPHYSICS_WORLD RL Loop
  └── Multi-GPU & Large Models (Phase 3): explicit device IDs on every tensor · data/tensor/pipeline parallelism
                                          CPU RAM offload · sharded buffers (>128 MiB WebGPU cap)
        ▼
Unified Tensor Runtime & Compute Graph (device-tagged tensors, YHEAP/VRAM arena pool, zero-copy views)
        ▼
Pluggable YAI_COMPUTE_PLUGIN Backend ABI (portable Vulkan/WebGPU default)
  ├── Tier 1 — WGSL Compute Baseline (Vulkan, WebGPU native, Android, Web — runs everywhere)
  ├── Tier 2 — Vulkan SPIR-V (.spv) Fast Path (`VK_KHR_cooperative_matrix` + fp16 + `naga` fix-up)
  ├── CPU Fallback (SIMD / job_system for headless/offload/small layers/testing)
  └── Optional External Plugins (future CUDA / ROCm / Metal backends behind the exact same C ABI)
        ▼
Compute-Only Headless GPU Device (no window, no swapchain, zero UI)
```

## Constraints

- **Off by default, standalone library:** `-Dai-ml=false` by default so games that don't need ML pay zero binary/memory cost. `zig build ai-library` builds a standalone library usable in CLI tools, servers, and robotics rigs without the renderer UI/window stack.
- **Device-explicit from day one:** Every `YAI_TENSOR` and compute op names its `YAI_DEVICE_ID` (never a hidden global GPU), so multi-GPU and CPU-offload support don't require a rewrite later.
- **No silent VRAM spikes:** Weight/activation/KV-cache buffers use a dedicated VRAM sub-allocator (`TLSF`/arena on top of Vulkan/WebGPU buffers) respecting `renderer_vram_budget_get()` (`VK_EXT_memory_budget`) and handling WebGPU's 128 MiB default single-binding cap via **buffer sharding**.
- **Pure C ABI:** Engine code, games, and external backends communicate strictly through C headers (`YAI_COMPUTE_PLUGIN`).
- **Bit-checked kernels:** Every GPU kernel (WGSL, cooperative matrix `.spv`, quantized dequant-matmul) is verified against a simple reference CPU implementation in unit tests with documented fp32/fp16/Q4 error tolerances.

## Core Design

### Compute-Only Headless GPU Device & `.spv` Compute Shaders

Two small renderer prerequisites unlock training/LLM workloads cleanly:
1. **Compute-only device mode:** Initialize Vulkan/WebGPU without a window, surface, or swapchain (reusable for CI, cloud servers, robotics rigs, and offline asset/GI baking).
2. **`.spv` compute shader loading + `RHI_CAPABILITIES`:** Allow compute pipelines to load precompiled `.spv` alongside WGSL, expose `fp16` (`shader_f16`) and `VK_KHR_cooperative_matrix` support/tile sizes in `RHI_CAPABILITIES`, and apply the small `naga` SPIR-V fix-up where `naga` omits required cooperative-matrix extensions or memory model flags.

### Dual Kernel Tier + Pluggable `YAI_COMPUTE_PLUGIN`

- **WGSL baseline:** one portable shader works on Vulkan, WebGPU native, Android, and browsers.
- **Cooperative-matrix `.spv` fast path:** dispatches automatically on Vulkan GPUs reporting `VK_KHR_cooperative_matrix` (fallback to WGSL otherwise).
- **Optional external plugins:** CUDA, ROCm, or Metal backends can plug into `YAI_COMPUTE_PLUGIN` later without changing tensor, model, autograd, or LLM code.

### Quantized LLM Inference (Small On-Device → Large Sharded Models)

Generating text is mostly **memory-bandwidth and VRAM-size bound**, not raw TFLOPS bound:
- **Quantization:** `Q8_0`, `Q4_0` / `Q4_K` block-quantized weights with fused dequant-matmul kernels.
- **KV-Cache:** pre-allocated paged/ring KV-cache in fixed VRAM (zero per-token allocations) with optional sliding-window / quantization.
- **Streaming & CPU offload:** shard large weight matrices across multiple GPU buffers (respecting buffer-binding caps, esp. 128 MiB on WebGPU) and offload layers to host RAM when VRAM budget is exceeded.
- **Model formats:** zero-dependency C parsers for **`safetensors`** (PyTorch/HuggingFace weights) and **`GGUF`** (quantized LLMs + tokenizer metadata), plus optional **`ONNX`** graph import.

### Single-GPU Training & Headless RL Loop

- Reverse-mode **autograd** over a lightweight op tape (`matmul`, `conv`, `add`/`mul`, `softmax`, `layernorm`/`rmsnorm`, `gelu`/`silu`, `cross_entropy`, `attention`), fused backward kernels, **AdamW** / **SGD**, gradient clipping, **mixed precision (fp16/bf16 + fp32 master/loss scaling)**, and **gradient checkpointing** to trade compute for VRAM.
- Connects directly to headless multi-world **`YWORLD` + `YPHYSICS_WORLD`** ([roadmap-scenes.md](roadmap-scenes.md), [roadmap-physics.md](roadmap-physics.md)) for fast batched RL/robotics policy training (e.g., PPO) right inside the engine with zero Python/CUDA bridge.
- Resumable binary checkpoints saved via `safetensors` + optimizer state.

### Multi-GPU Communication (No NCCL Required)

Because Vulkan has no built-in equivalent to CUDA NCCL, `YAI_COMM` builds collective ops (`all_reduce`, `broadcast`, `all_gather`) in three progressive tiers:
1. **Staged host-memory ring/tree** (works across all GPU vendors — mixed NVIDIA + AMD + Intel).
2. **Vulkan external memory / DMA-BUF peer share** (direct GPU-to-GPU where drivers support it).
3. **Network collective over `ynet` / TCP** ([roadmap-networking.md](roadmap-networking.md)) for multi-machine training.
- Parallelism order: **data parallel** first (replicas train different batches), then **pipeline/layer** and **tensor parallel** for models exceeding one GPU's VRAM.

## Steps

Each step fits roughly one session.

### 1. Compute-Only GPU Device, `.spv` Compute Loading & `RHI_CAPABILITIES`
- **Scope:** Add compute-only device init (no window/surface/swapchain), `.spv` compute shader loading in Vulkan, `fp16` + `VK_KHR_cooperative_matrix` capability queries in `RHI_CAPABILITIES`, and the `naga` cooperative-matrix SPIR-V fix-up. Add `-Dai-ml=true|false` (default `false`) and `zig build ai-library`.
- **Files:** `engine/src/renderer/render_device.h`, `vulkan_renderer/`, `engine/src/ai_ml/`, `build.zig`.
- **Watch out:** Keep default game builds completely unchanged when `-Dai-ml=false`; verify compute-only init runs headless with zero X11/Wayland/display server.
- **Done when:** A headless `ai-library` binary enumerates GPUs, reports `fp16`/cooperative-matrix caps, dispatches both a WGSL and a `.spv` compute shader, and exits with zero leaks (`YMEMORY_DEBUG=1`).

### 2. Device-Explicit `YAI_TENSOR`, VRAM Arena & Core Compute Ops (`YAI_COMPUTE_PLUGIN`)
- **Scope:** Define `YAI_COMPUTE_PLUGIN`, `YAI_DEVICE_ID`, `YAI_TENSOR` (dtypes: `f32`, `f16`, `i32`, `u8`, `q8`, `q4`, zero-copy views/strides, sharded buffer support for >128 MiB bindings), a TLSF VRAM sub-allocator respecting `VK_EXT_memory_budget`, CPU reference backend, WGSL compute baseline ops (`matmul`, elementwise, `reduce`, `softmax`, `layernorm`, `rmsnorm`, `gelu`, `silu`, `rope`, `conv2d`, `attention`), and the Vulkan `.spv` `VK_KHR_cooperative_matrix` matmul fast path.
- **Files:** `engine/src/ai_ml/{yai_tensor,yai_ops,yai_plugin,yai_cpu}.{h,c}`, `assets/shaders/ai_*.wgsl`, cooperative-matrix `.spv` kernels.
- **Watch out:** Verify every GPU op against the CPU reference across odd/non-aligned shapes and batch sizes.
- **Done when:** RTX 3070 benchmarks reproduce ~25–31+ TFLOPS fp16 on cooperative-matrix matmul and ~5.5+ TFLOPS on WGSL baseline, with every op passing reference parity tests.

### 3. Model Import (`safetensors` & `GGUF`) + Small Inference (NPCs / RL / NIV)
- **Scope:** Write zero-dependency C parsers for **`safetensors`** and **`GGUF`** (weights + tokenizer/architecture metadata), plus a lightweight inference runner executing MLP/Conv/Transformer forward graphs with zero steady-state allocations. Hook into `NavAgent` / `YWORLD` as a neural policy controller and validate a small neural rendering model (e.g., Neural Irradiance Volume prototype).
- **Files:** `engine/src/ai_ml/{yai_safetensors,yai_gguf,yai_tokenizer,yai_infer}.{h,c}`, tests.
- **Watch out:** Support memory-mapped (`mmap`) weight loading so large files don't double-buffer in RAM.
- **Done when:** Loading a real `safetensors` MLP/policy runs cleanly on GPU (and CPU fallback) inside a headless `YWORLD` simulation and matches PyTorch reference outputs.

### 4. Quantized LLM Inference (Q4/Q8, Paged KV-Cache, Sharding & CPU Offload)
- **Scope:** Implement fused `Q8_0` / `Q4_0` / `Q4_K` dequant-matmul compute kernels, fixed-VRAM paged/ring **KV-cache**, Flash/tiled attention, sampling (`temp`, `top-k`, `top-p`, greedy), multi-buffer sharding for models >128 MiB (WebGPU-safe), and layer-level **CPU RAM offload** when VRAM fills up.
- **Files:** `engine/src/ai_ml/{yai_quant,yai_kvcache,yai_llm}.{h,c}`, quantized WGSL + `.spv` shaders.
- **Watch out:** Benchmark tokens/sec and memory bandwidth efficiency (not TFLOPS); ensure zero per-token heap allocations during decoding.
- **Done when:** A small quantized `GGUF` LLM (e.g., 1B–3B/7B Q4) streams tokens accurately on Vulkan (and tiny model on WebGPU/CPU fallback), measuring tok/s and peak VRAM/RAM.

### 5. ONNX Graph Import & Optional External Backend Plugin Demo
- **Scope:** Add a lightweight **ONNX** protobuf graph importer covering common inference ops (mapping into `YAI_TENSOR` / `yai_infer`), and verify the `YAI_COMPUTE_PLUGIN` seam with a documented skeleton for optional CUDA/ROCm/Metal plugins (keeping Vulkan/WebGPU as default).
- **Files:** `engine/src/ai_ml/yai_onnx.{h,c}`, `docs/` plugin stub guide, tests.
- **Watch out:** Fail clearly with the exact unsupported op name when encountering exotic ONNX operators.
- **Done when:** Standard exported ONNX vision/policy models run via `yai_infer` matching reference outputs within tolerance.

### 6. Single-GPU Training: Autograd, Optimizers & Mixed Precision
- **Scope:** Build the reverse-mode autograd tape over core ops, backward kernels, **SGD** + **AdamW**, gradient clipping, **fp16 mixed precision** (fp32 master weights + dynamic loss scaling), **gradient checkpointing**, and resumable checkpoint save/load (`safetensors` + optimizer state).
- **Files:** `engine/src/ai_ml/{yai_autograd,yai_optim,yai_checkpoint}.{h,c}`, gradient-check tests.
- **Watch out:** Run numerical finite-difference gradient checks on every backward op before training any real model.
- **Done when:** Finite-difference checks pass for all ops, and a small transformer / MLP trains end-to-end on Vulkan without CUDA with converging loss and resumable checkpoints.

### 7. Headless RL / Robotics Training Loop (`YWORLD` + `YPHYSICS_WORLD`)
- **Scope:** Wire batched headless `YWORLD` + deterministic `YPHYSICS_WORLD` environments ([roadmap-physics.md](roadmap-physics.md)) straight into `yai_autograd` / `yai_optim` for a minimal **PPO** trainer with zero Python/CUDA bridge, plus live loss/reward curves in the Editor or standalone tool (`ui_custom_canvas`).
- **Files:** `samples/rl_trainer/`, `engine/src/ai_ml/yai_rl.{h,c}`.
- **Done when:** A physics control task trains a working policy end-to-end on a non-CUDA/Vulkan GPU and immediately deploys the trained weights into the game as an on-device inference model.

### 8. Multi-GPU Training (`YAI_COMM`, Data → Layer/Tensor Parallelism)
- **Scope:** Implement `YAI_COMM` collective ops (`all_reduce`, `broadcast`, `all_gather`): Tier 1 staged host-memory ring/tree (cross-vendor), Tier 2 Vulkan external-memory peer sharing where supported, Tier 3 network collective over `ynet`/TCP. Ship data-parallel training first, then pipeline/layer and tensor-parallel sharding for models larger than one GPU's VRAM.
- **Files:** `engine/src/ai_ml/{yai_comm,yai_parallel}.{h,c}`, multi-GPU tests (with single-GPU multi-rank simulation fallback in CI).
- **Watch out:** Test gradient sync determinism and fault-tolerant checkpoint recovery across ranks.
- **Done when:** Simulated multi-rank (and real multi-GPU where available) data-parallel training matches single-GPU loss curves closely, and a layer-sharded LLM runs split across two devices.

## Later / Backlog (Post-v1)

- **Neural Irradiance Volume (NIV) baker & runtime:** train scene GI networks using a compute path tracer (see [roadmap-renderer.md](roadmap-renderer.md#renderer-backlog)); unpack to probes on phones at load time. Check patent status before shipping.
- **Neural denoising / upscaling** for shadows, reflections, and post-processing.
- **LoRA / fine-tuning** on quantized base models (`QLoRA`-style) locally on consumer GPUs.
- **Optional CUDA / ROCm / Metal `YAI_COMPUTE_PLUGIN` backends** if peak vendor-specific kernel speed is desired alongside portable Vulkan.
- **FlashAttention-2/3 cooperative-matrix fused kernels** for long-context LLMs.

## Decisions

- **Inference first (incl. quantized LLMs) → training → multi-GPU** (owner, 2026-12-25): NPCs/RL/NIV and Q4/Q8 quantized LLM inference (KV-cache, sharding, CPU offload) first, then autograd/optimizers/RL, then multi-GPU collectives.
- **Model formats: `safetensors` + `GGUF` + `ONNX`** (owner, 2026-12-25): zero-dependency binary parsers for `safetensors` and `GGUF`, plus `ONNX` graph import.
- **Dual kernel tier + pluggable external backends** (owner, 2026-12-25): portable WGSL compute baseline + optional Vulkan SPIR-V `VK_KHR_cooperative_matrix` fast path, all behind `YAI_COMPUTE_PLUGIN` so optional CUDA/ROCm/Metal plugins can attach later.
- **Standalone library + off by default** (owner, 2026-12-25): `zig build ai-library`, `-Dai-ml=true|false` (default `false`), and a compute-only headless GPU device with zero window/swapchain.
