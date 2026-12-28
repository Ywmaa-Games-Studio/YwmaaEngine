# Renderer History

Finished phases, their commits and all benchmark results of YwmaaEngine's renderer, up to 2026-12-25. For the current state and what to do next, see [roadmap-renderer.md](roadmap-renderer.md).

The sections below are kept as they were written at the time. Keep in mind when reading them:
- Newer tables replace older ones. In particular, "WebGPU is about 10% faster than Vulkan in Sponza" on Mali-G610 is no longer true: since the swapchain fix both take about 35 ms.
- All Quest 3S numbers before the last section are too good: one eye was missing most of the scene. The last section explains why and has new ones.
- `gpu_ms` values marked with \* are too small. This was fixed later.
- The Quest 3S checks that some sections call pending or "not yet run" were done on 2026-12-24, see "Quest 3S check of the changes from 2026-12-24".
- "Next Recommended Milestones" and "Open mobile investigation items" refer to what is now in the roadmap.
- "Architectural Spinoffs" moved to the [engine roadmap](roadmap-engine.md).
- `RenderingRoadmap.md` is the old name of this file.

---

## Completed Milestones

### Track 1 — WebGPU Performance & Correctness (Phases 1 & 2)

| Commit | Summary |
| --- | --- |
| `5907b14` | WebGPU hardware adapter selection, surface capabilities, error callback, and async init safety |
| `07fc86e` | WebGPU dynamic UBO ring buffer with queue writes; removed hot-path device polls and staging copies |
| `624943c` | Material system sampler acquisition for default material; WebGPU null sampler map guards |
| `13d39af` | Removed optimize-off pragmas, implemented viewport, fixed renderpass/image/geometry bugs on WebGPU & Vulkan |
| `0d0532c` | Render View Pick: skip unused web pick passes and only render on pointer movement; persistent WebGPU readback buffer |
| `94f6b5b` | WebGPU per-pass state cache & sampler deduplication; Vulkan static global descriptor caching; stack point-light buffers; hoisted WGSL samples |
| `163f956` | Fixed block-scoped lifetime bugs for depth/stencil & push-constant structs (WebGPU) and `image_infos` (Vulkan) |
| `0f49cee` | Optimized Emscripten web link flags (`-O3`/`-O2`/`-Os`, `-s ASSERTIONS=0` for release; kept `ALLOW_MEMORY_GROWTH=1`, `1536MB`–`4GB`) |
| `d2df2d5` | Null-terminated string path helpers (`string_directory_from_path`, `string_mid`) & fixed duplicate glTF slash (root cause of missing Sponza/Falcon textures on Web) |
| `8fa0644` | Texture system: preserve texture ID on async load and guard failed image loads |

**Verified Result:** 60.1 FPS UI / 60.2–60.3 FPS Sponza on hardware WebGPU (AMD `gcn-5` via Vulkan), 64 Sponza textures and 3 Falcon textures loaded, 0 runtime/assertion/OOM/WebGPU errors.

---

### Performance Instrumentation

| Commit | Summary |
| --- | --- |
| `aa1040f` | Rolling 120-frame percentiles (`avg`/`p50`/`p95`/`p99`), `RENDERER_FRAME_STATS` (CPU phase timings, passes, draws, tris, shader/uniform/state/barrier counts), HUD stats line, and `perf` console command |

---

### Track 2 — Phase 3: `RENDER_DEVICE` Foundation & Vulkan Modernization

| Sub-phase | Commit(s) | Summary |
| --- | --- | --- |
| **3a** | `d656354`, `4e6f952`, `1f31392` | Added `render_device.h` typed opaque handles & `RHI_CAPABILITIES`; moved shared geometry pool & vertex/index buffers to frontend (`-203` net lines); added `RHI_SAMPLER` pools and shared frontend sampler cache; added `renderer_post_device_init()` hook |
| **3b** | `5bbcd8e` | Enabled Vulkan 1.3 `dynamicRendering` + `synchronization2` with automatic 1.1/1.2 KHR extension fallback + `volkLoadDevice`; added portable `renderer_texture_transition()` with Sync2 + Sync1 fallback (WebGPU no-op) |
| **3c** | `aae2138` | Unified frontend per-pass state cache (`bound_shader`, `viewport`, `scissor`); Vulkan per-pass state cache (`pipeline`, `pipeline_layout`, `descriptor_sets[2]`, `vertex/index buffer+offset`); Vulkan per-sampler `(tex_id, tex_gen, sampler_id)` dirty tracking per swapchain image; persistent 4-byte Vulkan pick readback buffer |
| **3d** | `4571d39` | Vulkan 1.3 `vkCmdBeginRendering` / `vkCmdEndRendering` + `VkPipelineRenderingCreateInfo` dynamic rendering with automatic legacy `VkRenderPass` / `VkFramebuffer` fallback; fixed depth-stencil aspect mask for stencil formats in `vulkan_image_transition_state()` |

**Verified Result:** 59/59 unit tests passing; Debug Vulkan validation smoke test reports **0 validation errors** on RTX 3070 Laptop GPU (`dynamic_rendering=1`, `sync2=1`, `push_constants=1 (256B)`, `anisotropy=1 (16x)`); ReleaseFast native Vulkan/WebGPU and ReleaseSmall Web builds all clean.

---

## Current Work — Phase 4: Declarative Render Graph

### Completed Sub-Phases

| Sub-phase | Commit | Summary |
| --- | --- | --- |
| **4a** | `21fc170` | Added [`render_graph.h`](../engine/src/renderer/render_graph.h) / [`render_graph.c`](../engine/src/renderer/render_graph.c) (zero heap allocations, RAW/WAW/WAR edges, Kahn's topological sort, cycle detection, dead-pass culling, automatic pre-pass/epilogue barrier planning) and 4 unit tests (63/63 passing) |
| **4b** | `fb357ed` | Migrated `renderer_draw_frame()` (desktop and OpenXR per-eye) to execute `skybox`, `world`, `ui`, and `pick` views through `RENDER_GRAPH` via `renderer_execute_views_via_graph()` and exposed `renderer_frame_graph_get()` |
| **4c** | `1581b16` | Added transient render-target pool (`RENDER_GRAPH_MAX_POOLED_TEXTURES`) keyed by `RHI_TEXTURE_DESC` with frame-lifetime aliasing, idle TTL eviction, resize/shutdown cleanup, and 3 new unit tests (66/66 passing) |

**Phase 4 is complete.**

---

## Current Work — Phase 5: Modern Rendering Features (Unblocked by Render Graph)

| Sub-phase | Commit | Summary |
| --- | --- | --- |
| **5a** | `28f5338` | Vulkan global shader samplers (with per-image dirty tracking), sampled depth writeable textures (`VK_IMAGE_USAGE_SAMPLED_BIT`), and depth-only graphics pipelines (`attachmentCount = 0` when no color attachments) |
| **5b** | `7994531`, `553fb10`, `d1a2436`, `0fbd2ab`, `a8b2404` | Directional shadow mapping (`shadow_map.h/.c`, `depth_samp` uniform type, depth-only `shader.builtin.shadow`, live `2048×2048` shadow pass with unculled two-sided casters, forward-biased texel-snapped `110`-unit frustum, smooth edge fade, and 3×3 PCF filtering in GLSL & WGSL; verified on Vulkan and WebGPU) |
| **5c-1** | `9902b08`, `be55138` | HDR offscreen `RGBA16F` color targets for skybox/world and Render Graph-scheduled ACES filmic tone-mapping pass (`shader.builtin.tonemap`) before SDR UI on both Vulkan (dynamic rendering + legacy fallback) and WebGPU, with HDR alpha/NaN/Inf safety |
| **5c-2** | `70c23ce`, `0c7f0dc` | Half-res ping-pong HDR Bloom pipeline (`shader.builtin.bloom`): soft-knee bright-pass + 4-tap downsample, separable 9-tap H/V Gaussian blur, additive composite into ACES tone mapping, and runtime **Settings → Graphics** panel toggles |
| **5c-3** | `d09069d` | Metallic-Roughness Cook-Torrance PBR & skybox-driven IBL in GLSL & WGSL (`env_cubemap` global sampler with per-binding Vulkan descriptors, default cubemap fallback, GGX/Smith/Schlick BRDF, 5-tap hemisphere diffuse irradiance + roughness-cone specular reflections + analytical BRDF approximation, and live PBR/IBL toggles in **Settings → Graphics**) |
| **5b+** | `0e8dfd0` | 4-Cascade Shadow Maps (CSM) using a `2048×2048` 2×2 depth atlas (four `1024×1024` tiles): per-cascade floor texel-snapping, `model * light_spaces[c]` push-constant projection, tile-clamped 3×3 PCF, smooth cascade blending, and live **Debug shadow cascades** tint toggle in **Settings → Graphics** |
| **5b++** | `0fc6192` | Per-cascade orthographic light-space AABB culling (`shadow_map_aabb_intersects_light_space()` using Arvo's projected half-extents) skipping off-frustum casters per cascade, plus unit tests for cascade ordering, texel snapping, and culling |
| **5c-3+** | `9a34d25` | Precomputed split-sum IBL (`ibl_baker.h/.c`): CPU-baked `16×16×6` diffuse irradiance cubemap, `32×32×6` GGX prefiltered specular cubemap (baked on skybox load), and `64×64` 2D GGX BRDF integration LUT (baked once at startup), replacing 10-tap shader loops across GLSL & WGSL (`40.4 → 60.2 FPS` WebGPU) |
| **Sun UI** | `8b76b55` | Live **Sun azimuth**, **Sun elevation**, and **Auto-rotate sun** controls inside a scrollable **Settings → Graphics** tab |

---

## Track 3 — Swappable Render Backends & GPU-Driven Rendering (Planned)

### Goal
- Fully decouple the renderer from game code so it can be **destroyed and rebuilt mid-game** while the engine loop keeps running.
- Swap between **Vulkan** and **WebGPU** at runtime where the platform allows it (same-backend rebuild on Web).
- Add a **GPU-driven rendering path** that scales from budget phones / Quest to high-end PCs while keeping a plain CPU-driven fallback.
- Keep DirectX out of scope without blocking it in the design.

### Architecture Principles & Platform Constraints
1. **CPU-persistent vs GPU-lifetime systems:** Split `systems_manager.c` into engine-lifetime systems (`MEMORY`, `EVENT`, `INPUT`, `PLATFORM`, `RESOURCE`, `JOB`, `CAMERA`, `LIGHT`, `UI_CORE`) and renderer-lifetime systems (`RENDERER`, `SHADER`, `TEXTURE_GPU`, `MATERIAL_GPU`, `GEOMETRY_GPU`, `RENDER_VIEWS`, `FONT_ATLAS_GPU`). Rebuilding cycles only the GPU group.
2. **One-way scene API & opaque handles:** Game code submits add/remove/update changes and per-frame camera/settings via opaque handles (`RENDER_MESH_HANDLE`, `RENDER_MATERIAL_HANDLE`, `RENDER_TEXTURE_HANDLE`, `RENDER_INSTANCE_HANDLE`, `RENDER_SKYBOX_HANDLE`) — never raw `GEOMETRY*`, `MATERIAL*`, `RENDERPASS_CONFIG`, or GPU pointers.
3. **Creation recipes for rebuilds:** Store a tiny recipe per handle: asset-backed resources reload from disk by name, while runtime-generated resources (`font_system` glyph atlases, `ibl_baker` BRDF LUT & irradiance/prefilter cubemaps, default textures, procedural meshes) regenerate automatically.
4. **Renderer memory arena:** Allocate renderer/backend memory from a dedicated free-all arena (`MEMORY_TAG_RENDERER`, `MEMORY_TAG_VULKAN`, `MEMORY_TAG_WEBGPU`) so teardown proves `used == 0` with zero leaks.
5. **Evolve existing `RENDERER_PLUGIN` + `RHI_CAPABILITIES`:** Keep the C vtable boundary at resources, pipelines, passes, and scene buckets; keep barriers, layouts, and descriptors inside each backend.
6. **Window / surface swap constraint:** On desktop (especially Linux/Wayland), reusing one `wl_surface` across `VkSurfaceKHR` and `WGPUSurface` is fragile across drivers/compositors — recreate the OS window surface on backend swap. On Web, keep the same `<canvas>` (same-backend rebuild only).
7. **OpenXR constraint:** OpenXR has no native WebGPU graphics binding (`vulkan_xr.c` uses `XrGraphicsBindingVulkanKHR`). Keep `--xr` locked to Vulkan (same-backend rebuild destroys/recreates `XrSession` and swapchains).
8. **Shader compilation strategy (WGSL everywhere, naga for Vulkan):**
   - **WGSL is the only handwritten shader language.** WebGPU reads it directly; the Vulkan renderer compiles it to SPIR-V at runtime with `naga`, a prebuilt static library (`vulkan_renderer/thirdparty/naga`), so building the engine needs no extra tools. Runtime compiling keeps hot reload and future custom shaders possible.
   - **Differences** use `#ifdef` / `#else` / `#endif` (`shader_preprocessor.c`) with the names `VULKAN`, `WEBGPU` and `MDI` (Vulkan's bindless multi-draw), e.g. `model` is a push constant on Vulkan. Texture and sampler bindings are mapped automatically.
   - **Escape hatch:** a `.shadercfg` can also point to precompiled `.spv` files, for features WGSL lacks (ray tracing pipelines, buffer device address, vendor extensions).
   - **Why not Slang:** a pilot worked, but it adds a large compiler for what WGSL + `naga` already covers. Matched WGSL and GLSL shaders ran at the same speed on RTX 3070, RADV Renoir and Mali-G610.
   - `glslang` and all `.glsl` files were removed once every shader was ported.
9. **Mobile culling caution:** Compute culling + indirect draw can be slower than CPU AABB culling on tile-based mobile/Quest GPUs for `< 1,000` draw calls. Always keep the CPU path and choose the faster default per device after benchmarking.

### Phased Roadmap (P1–P7)

| Phase | Scope & Key Files | Effort | Risks | Verification Test |
| --- | --- | --- | --- | --- |
| **P1 — Boundary Split & Arena** *(done)* | Split `systems_manager.c` into `systems_allocator` (CPU-persistent) vs `gpu_systems_allocator` (GPU/renderer-lifetime); moved default `skybox`/`world`/`ui`/`pick` `RENDERPASS_CONFIG` definitions out of `testbed_lib/src/testbed_main.c` (`-195` lines) into `render_view_system.c`; added `ymemory_get_renderer_usage()` leak accounting + 2 unit tests. | **Done** | Shutdown ordering verified. | 74/74 unit tests pass; 0 Vulkan/WebGPU validation errors. |
| **P2 — Opaque Handles & `RENDER_SCENE`** *(done)* | Added `engine/src/renderer/render_scene.h/.c` with typed generational handles (`RENDER_INSTANCE_HANDLE`, `RENDER_SKYBOX_HANDLE`, `RENDER_LIGHT_HANDLE`, `RENDER_UI_QUAD_HANDLE`), one-way add/remove/update and packet submission API, CPU mirror tables with reload/regenerate recipes, and `gpu_release`/`gpu_rebuild` hooks. Migrated `testbed_lib` (`game_state.h`, `testbed_main.c`, `game_ui.c`, `game_touch_controls.c`, `game_xr_controls.c`) off raw `GEOMETRY*`/`MATERIAL*`/`POINT_LIGHT*`/`SIMPLE_SCENE`/`Mesh`/`renderer_types.inl`; added 3 unit tests. | **Done** | Picking IDs preserved across rebuilds via CPU slot storage. | Zero GPU/scene type refs in `testbed_lib`; 77/77 unit tests pass; 0 Vulkan/WebGPU validation errors. |
| **P3 — Same-Backend Mid-Game Rebuild** *(done)* | Added `job_system_drain()`, `font_system_gpu_release()`/`rebuild()`, `ui_text_gpu_release_all()`/`rebuild_all()`, `render_scene_gpu_release_all()`/`rebuild_all()`, `systems_manager_shutdown_gpu_systems()`/`init_gpu_systems()`, `engine_renderer_rebuild_now()`/`request()`, `--stress-rebuild=<N>` CLI flag, and **Settings → Graphics → Rebuild renderer** button. Fixed backend teardown bugs and leaks (Vulkan UAF + swapchain `render_textures`/`depth_textures`/`internal_data`, WebGPU `internal_context`/`render_texture`/`depth_texture`/double `wgpuRenderPassEncoderRelease`, Linux platform surface handle temp block, `yvar_int_get` re-init guard, `debug_console` shutdown guard). | **Done** | WebGPU async device init keeps Web rebuild disabled. | **100 consecutive rebuilds** passed on both Vulkan and WebGPU (`failures=0 max_leaked=0`, `0` validation errors); 77/77 unit tests pass. |
| **P4 — Runtime Backend Swap (Vulkan ↔ WebGPU)** *(done)* | Added `engine_renderer_backend_swap_now()`/`request()`/`supported()`, `engine_renderer_rebuild_test_request()`, `engine_renderer_last_rebuild_status()`, and `--stress-swap=<N>` CLI flag (`engine.h/.c`, `testbed/src/main.zig`). Added **Settings → Graphics** backend dropdown (`Vulkan` / `WebGPU`, disabled on Web and `--xr`), **Rebuild (R)** / **Test rebuild 10x** buttons with last-rebuild status readout, and keyboard shortcuts (**`B`** to swap, **`R`** to rebuild). Fixed overlapping `memcpy`/OOB UB in `darray.c` (`_darray_pop_at`, `_darray_insert_at`). | **Done** | Same OS window reused cleanly across Wayland swaps (no surface recreation needed). | **20× Vulkan ↔ WebGPU** (`failures=0 max_leaked=0`) and **4× WebGPU ↔ Vulkan** (`failures=0 max_leaked=0`), `0` validation errors; 77/77 tests pass. |
| **P5 — Single-Source Shaders (WGSL + naga)** *(done, Quest 3S check pending)* | `naga` static library for Linux, Windows, macOS and Android with a C API (`ynaga.h`), `vulkan_wgsl_bindings_get()` binding map, `vulkan_wgsl_module_create()`, `shader_preprocessor.h/.c`, `.spv` loading. All 14 `.wgsl` files are shared by Vulkan and WebGPU: material (also the bindless MDI variant), shadow, skybox, bloom, tonemap, UI, picking, instanced cubes and compute (culling, Hi-Z). Removed 26 `.glsl` files and `glslang`. | **Done** | `naga` lacks subpass inputs (needs a SPIR-V fix-up) and full ray tracing pipelines. Reflections on Vulkan now read mip 0 like WebGPU, a change too small to see. | 83/83 unit tests; `0` Vulkan validation errors on RTX 3070 and RADV Renoir (MDI, `--no-mdi`, `--vulkan-legacy`, `--gpu-cull --hiz`, cubes); same speed as GLSL on both; 10–12% faster than GLSL on Mali-G610; all shaders also compile in a Chromium browser. |
| **P6 — Baseline GPU-Driven Path (Compute Culling + Buckets)** *(done)* | **P6-1:** `RENDERBUFFER_TYPE_STORAGE`/`INDIRECT`, `RHI_DRAW_INDEXED_INDIRECT_COMMAND` (20B), `draw_indexed_indirect` (Vulkan & WebGPU), `gpu_driven.h/.c` (`GPU_INSTANCE_DATA`, `GPU_FRUSTUM_UNIFORM`, `GPU_DRAW_BUCKET`, `gpu_driven_cull_cpu` + 3 unit tests). **P6-2:** `RHI_COMPUTE_PIPELINE` & compute dispatch RHI (`render_device.h`, `renderer_types.inl`, `renderer_frontend.h/.c`), Vulkan & WebGPU compute backends, `assets/shaders/builtin.cull.compute.wgsl`, and `GPU_DRIVEN_CULLER`. **P6-3:** Wired compute frustum culling & `renderer_geometry_draw_indirect` into `render_view_world.c` / `render_scene.c` with host-visible SSBO/indirect buffers on Vulkan, **Settings → Graphics → GPU-driven frustum culling (compute)** toggle, and `--gpu-cull` CLI flag. | **Done** | Keep CPU path toggleable; benchmark on PC and phone/Quest with heavy scenes (e.g. Sponza). | 80/80 unit tests pass; `--gpu-cull --stress-swap=2` passed on Vulkan & WebGPU (`failures=0 max_leaked=0`, `0` validation errors). |
| **P7 — Vulkan Fast Path (MDI + Bindless)** *(done)* | **P7-1:** Enabled Vulkan 1.2+ `multiDrawIndirect`, `drawIndirectCount`, and `VK_EXT_descriptor_indexing` bindless features with Vulkan 1.1 fallback (`vulkan_device.c`), exposed `supports_bindless`/`supports_multi_draw_indirect`/`supports_draw_indirect_count` in `RHI_CAPABILITIES`, aligned `object_vertex_buffer` allocations to `sizeof(Vertex3D)`, and added `renderer_geometry_mdi_info_get()` + `renderer_geometry_bind_shared_buffers()`. **P7-2:** Added `vulkan_mdi.h/.c`, the MDI variant of `shader.wgsl`, `RHI_MDI_WORLD_GLOBALS`/`DRAW_ITEM`, `material_system_world_globals_get()`, single-draw opaque MDI pass in `render_view_world.c` (with automatic CPU/legacy/WebGPU fallback), and **Settings → Graphics → Bindless Multi-Draw Indirect (Vulkan)** toggle. **P7-3:** Added 4-draw MDI 4-cascade shadow atlas pass (the MDI variant of `shadow.wgsl`, `vulkan_renderer_mdi_shadow_draw`) and `--vulkan-legacy` CLI flag to verify legacy 1.1/1.2 fallback. **Cube Stress Scene:** Added lazy 1,000,000-cube GPU-driven instanced lattice (`builtin.cube_cull.compute.*`, `builtin.cube_instanced.*`, Vulkan + WebGPU) with CPU vs. Compute toggle and `--cubes=<N>` CLI flag. | **Done** | Legacy Vulkan 1.1/1.2 and WebGPU fallbacks stay unbroken. | 80/80 tests pass; RTX 3070 MDI+Bindless, `--vulkan-legacy`, and 1M-cube Vulkan↔WebGPU swap all verified with `0` validation errors and `0` leaks. |

### Out of Scope / Deferred
- **OpenXR on WebGPU:** Not supported natively by OpenXR; XR remains Vulkan-only.

### Hi-Z Occlusion Culling (Post-P7) *(done)*
- **Present-Mode Fix (`3df27f9`):** Vulkan uncapped mode (`!VSYNC`) now falls back `IMMEDIATE → MAILBOX → FIFO` (matching WebGPU), dropping RTX 3070 100k-cube `p50` from `6.86 ms` to `4.55 ms` (`145.8 → 166.3 FPS`).
- **2-Dispatch Compute Hi-Z Pyramid (`256×128`, 9 mips, 2 ping-pong slots):** `builtin.hiz_build.compute` (Mips 0..4 in shared memory) + `builtin.hiz_reduce.compute` (Mips 5..8 in a single workgroup) across both **Vulkan** (1.3 dynamic rendering & 1.1/1.2 legacy) and **WebGPU** (native & Web).
- **Conservative Previous-Frame Reprojection:** Added to both `builtin.cull.compute` (world meshes/MDI) and `builtin.cube_cull.compute` (1M-cube stress scene) with automatic 1-frame skip after boot, resize, rebuild, or backend swap.
- **Controls:** **Settings → Graphics → Hi-Z occlusion culling (compute)** toggle and `--hiz` CLI flag.

#### Measured `ReleaseFast` Hi-Z Impact on 1,000,000 Cubes (`--no-vsync --benchmark=60`, 1280×720)

| Backend | GPU | Hi-Z | FPS | Frame avg / p50 (ms) | GPU total / `world` (ms) | Speedup |
| --- | --- | --- | ---: | ---: | ---: | --- |
| Vulkan | RTX 3070 (Discrete) | Off | 143.1 | 6.99 / 6.50 | 2.296 / 2.041 | — |
| Vulkan | RTX 3070 (Discrete) | **On** | **178.5** | **5.60 / 4.35** | **0.421 / 0.344** | **5.9× `world` GPU** |
| Vulkan | RADV Renoir (Integrated) | Off | 113.1 | 8.84 / 10.87 | 9.748 / 8.578 | — |
| Vulkan | RADV Renoir (Integrated) | **On** | **185.3** | **5.40 / 5.62** | **4.670 / 3.532** | **2.4× `world` GPU (+64% FPS)** |
| WebGPU | RTX 3070 (Discrete) | Off | 188.6 | 5.30 / 5.58 | 2.372 / 2.057 | — |
| WebGPU | RTX 3070 (Discrete) | **On** | **265.0** | **3.77 / 3.41** | **0.464 / 0.314** | **6.6× `world` GPU (+40% FPS)** |
| WebGPU | RADV Renoir (Integrated) | Off | 153.2 | 6.53 / 7.13 | 0.732 / 0.652 | — |
| WebGPU | RADV Renoir (Integrated) | **On** | **204.3** | **4.90 / 4.25** | **0.340 / 0.249** | **2.6× `world` GPU (+33% FPS)** |

### Done When
- **100 consecutive renderer rebuilds** cause zero leaks, zero validation errors, and zero lost game state.
- The same scene renders equivalently on both Vulkan and WebGPU.
- GPU-driven and CPU-driven paths are benchmarked on PC and phone/Quest, and the faster one is selected as default per device.

---

## GPU Timestamp Profiling & Per-Device Benchmarks

Zero-stall per-frame GPU timing (`RHI_GPU_FRAME_TIMINGS`: `frame`, `shadow`, `world`, `post`, `ui`) is implemented across both backends:
- **Vulkan:** `VkQueryPool` (`VK_QUERY_TYPE_TIMESTAMP`, 10 queries per frame-in-flight slot), non-blocking `vkGetQueryPoolResults` with `VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT` after `vkWaitForFences`.
- **WebGPU:** Standard `WGPUFeatureName_TimestampQuery` with `WGPURenderPassTimestampWrites` / `WGPUComputePassTimestampWrites` and non-blocking async `wgpuBufferMapAsync` readback.
- **UI & CLI:** Bottom debug HUD displays `GPU: X.XXms (sh: w: p: ui:)`, `perf` console command logs full GPU/CPU breakdown, and `--benchmark=<N>`, `--no-vsync`, `--no-mdi`, `--gpu=high|low`, `--cubes=<N>`, `--gpu-cull` automate repeatable runs.

### Measured `ReleaseFast` Results (`--no-vsync --benchmark=60`, 1280×720)

| Backend | GPU | Cubes | Cull | FPS | Frame avg / p50 (ms) | CPU `views` (ms) | GPU total / `world` / `post` / `ui` (ms) |
| --- | --- | ---: | --- | ---: | ---: | ---: | ---: |
| Vulkan | RTX 3070 (Discrete) | 100k | CPU | 135.3 | 7.39 / 6.90 | 2.596 | 0.333 / 0.259 / 0.049 / 0.015 |
| Vulkan | RTX 3070 (Discrete) | 100k | GPU | 145.8 | 6.86 / 6.86 | 0.108 | 0.394 / 0.318 / 0.051 / 0.016 |
| Vulkan | RTX 3070 (Discrete) | 1M | GPU | 134.6 | 7.43 / 6.90 | 0.098 | 2.297 / 2.050 / 0.055 / 0.014 |
| Vulkan | RADV Renoir (Integrated) | 100k | CPU | 142.7 | 7.01 / 7.11 | 2.623 | 4.366 / 3.123 / 0.812 / 0.353 |
| Vulkan | RADV Renoir (Integrated) | 100k | GPU | 169.6 | 5.90 / 6.84 | 0.183 | 2.926 / 1.754 / 0.775 / 0.349 |
| Vulkan | RADV Renoir (Integrated) | 1M | GPU | 120.3 | 8.31 / 6.93 | 0.274 | 8.528 / 7.508 / 0.780 / 0.350 |
| WebGPU | RTX 3070 (Discrete) | 100k | CPU | 190.8 | 5.24 / 5.82 | 2.979 | 0.425 / 0.284 / 0.052 / 0.014 |
| WebGPU | RTX 3070 (Discrete) | 100k | GPU | 279.9 | 3.57 / 3.36 | 0.149 | 0.416 / 0.301 / 0.050 / 0.014 |
| WebGPU | RTX 3070 (Discrete) | 1M | GPU | 190.6 | 5.25 / 5.45 | 0.229 | 2.375 / 2.060 / 0.051 / 0.013 |
| WebGPU | RADV Renoir (Integrated) | 100k | CPU | 195.2 | 5.12 / 5.62 | 2.694 | 0.253 / 0.121 / 0.114 / 0.007 |
| WebGPU | RADV Renoir (Integrated) | 100k | GPU | 259.4 | 3.86 / 3.40 | 0.137 | 0.267 / 0.110 / 0.138 / 0.014 |
| WebGPU | RADV Renoir (Integrated) | 1M | GPU | 154.3 | 6.48 / 7.07 | 0.441 | 0.708 / 0.629 / 0.066 / 0.008 |

**Key Takeaways (PC):**
- Compute frustum culling cuts CPU `views` recording time by **14×–26×** across every backend/GPU (`2.6–3.0 ms` → `0.10–0.18 ms`).
- On RTX 3070, Vulkan (`2.297 ms` total / `2.050 ms` world) and WebGPU (`2.375 ms` total / `2.060 ms` world) execute 1M cubes in nearly identical GPU time.
- Hi-Z occlusion culling (added post-profiler) slashed the 1M-cube `world` GPU pass by **2.4×–6.6×** across all 4 PC GPU/backend pairs (see Hi-Z table above).

### Android Mobile Benchmarks (`Mali-G610 MC4`, 2608×1220, Android 14, `ReleaseFast`)

Run via Android Intent extras (`--es no_vsync 1 --es benchmark 60`, `present_mode=MAILBOX`) on **Redmi `23090RA98G`** (`Mali-G610 MC4` Integrated, Vulkan `1.3.219`, driver `38.1.0`, `dynamic_rendering=1, sync2=1, bindless=1, mdi=1, indirect_count=1`, WebGPU Dawn Vulkan `v1.r38p1-01eac0`):

| Backend | Cubes | Cull | Hi-Z | FPS | Frame avg / p50 (ms) | CPU `views` (ms) | GPU total / `world` / `post` / `ui` (ms) |
| --- | ---: | --- | --- | ---: | ---: | ---: | ---: |
| Vulkan | 100k | CPU | Off | 51.0 | 19.40 / 18.65 | 3.113 | 14.563 / 9.735 / 4.082 / 0.504 |
| Vulkan | 100k | **GPU** | Off | **68.0** | **15.12 / 16.31** | **0.164** | 14.877 / 9.422 / 4.472 / 0.535 |
| Vulkan | 1M | GPU | Off | 20.0 | 40.99 / 48.32 | 0.261 | 45.618 / 42.508 / 2.404 / 0.354 |
| Vulkan | 1M | **GPU** | **On** | **53.0** | **18.57 / 16.53** | **0.254** | **14.623 / 10.973 / 2.914 / 0.390** |
| WebGPU | 100k | CPU | Off | 80.0 | 12.77 / 15.02 | 2.562 | 0.171\* / 0.113\* / 0.043\* / 0.004\* |
| WebGPU | 100k | GPU | Off | 80.0 | 12.69 / 15.00 | 0.387 | 0.174\* / 0.113\* / 0.044\* / 0.004\* |
| WebGPU | 1M | GPU | Off | 19.0 | 37.38 / 51.34 | 0.667 | 0.646\* / 0.599\* / 0.029\* / 0.003\* |
| WebGPU | 1M | **GPU** | **On** | **70.0** | **14.39 / 14.89** | **0.627** | 0.176\* / 0.118\* / 0.038\* / 0.004\* |

*\*WebGPU timestamp note: fixed since: GPU times are now calibrated against the CPU clock. When this table was made, on Mali (`wgpu-native` Vulkan backend), `gpu_ms` timestamps read ~70× smaller than wall-clock frame time (similar scaling discrepancy observed on Linux RADV Renoir). Wall-clock `FPS` and `frame_ms` are accurate; relative `gpu_ms` ratios still match (`0.599 → 0.118` = 5.1× faster `world` with Hi-Z).*

**Sponza, GLSL vs WGSL (`naga`) shadow and tonemap shaders (2026-12-23, `--es load_scene 1 --es benchmark 200`, average of 2 runs in alternating order; the world shader is GLSL in all Vulkan rows):**

| Path | Shaders | Frame avg (ms) | GPU total / `shadow` / `world` / `post` (ms) |
| --- | --- | ---: | ---: |
| Vulkan, no MDI | GLSL | 51.8 | 45.7 / 14.5 / 27.4 / 3.2 |
| Vulkan, no MDI | WGSL | 51.3 | 44.7 / 13.8 / 27.2 / 3.1 |
| Vulkan, MDI (shadow pass is GLSL in both) | GLSL | 52.1 | 49.0 / 15.8 / 29.5 / 3.1 |
| Vulkan, MDI (shadow pass is GLSL in both) | WGSL | 51.6 | 47.2 / 14.8 / 28.5 / 3.3 |
| WebGPU (1 run) | WGSL | 41.3 | timestamps not usable on this device |

- WGSL through `naga` costs nothing on this phone; the differences are within run-to-run noise.
- WebGPU was about 20% faster than Vulkan here; the full WGSL port below halved that gap.

**Sponza, all shaders in WGSL vs the older GLSL build (2026-12-24, `--es load_scene 1 --es benchmark 300`, average of 2 runs in new, old, old, new order):**

| Path | Shaders | Frame avg (ms) | GPU total / `shadow` / `world` / `post` (ms) |
| --- | --- | ---: | ---: |
| Vulkan, no MDI | GLSL | 50.9 | 44.9 / 14.0 / 27.2 / 3.0 |
| Vulkan, no MDI | WGSL | **45.7** | 39.3 / 14.4 / 21.0 / 3.3 |
| Vulkan, MDI | GLSL | 51.5 | 51.3 / 15.5 / 31.4 / 3.7 |
| Vulkan, MDI | WGSL | **45.4** | 40.7 / 14.4 / 22.2 / 3.5 |
| WebGPU (1 run) | WGSL | 40.9 | timestamps not usable on this device |

- Using the shared world shader made Vulkan 10–12% faster on this phone. The gain is all in the `world` pass. Which part of the shader causes it was not measured.
- WebGPU was still about 10% faster than Vulkan here. The cause was found later, see the mipmap table below.
- `--vulkan-legacy`, Hi-Z and 100k cubes also run without new errors, and the picture looks the same as before.

**Sponza culling, Vulkan MDI, all-WGSL (2 runs each, 300 frames):**

| Cull | Frame avg (ms) | GPU total / `world` (ms) | Triangles |
| --- | ---: | ---: | ---: |
| CPU | **45.6** | 41.2 / 22.4 | 9,768 |
| GPU + Hi-Z | 47.7 | 42.5 / 23.7 | 40,510 |

CPU culling is about 5% faster here, so the automatic default (CPU for normal scenes) is right for Sponza on Mali.

**Sponza with mipmaps, Vulkan vs WebGPU (2026-12-24, `--es load_scene 1 --es benchmark 600`, average of 4 runs in alternating order):**

| Path | Frame avg (ms) | GPU total / `shadow` / `world` / `post` (ms) |
| --- | ---: | ---: |
| Vulkan, surface minimum + 1 swapchain images requested (before) | 39.7 | 38.2 / 12.0 / 22.3 / 3.3 |
| Vulkan, `max(surface minimum, frames in flight + 1)` requested (now) | **36.3** | 36.0 / 11.8 / 20.6 / 3.0 |
| WebGPU | 36.6 | 35.8 / 11.2 / 19.5 / 3.0 |

- **The gap to WebGPU came from the number of swapchain images.** Vulkan asked for 8 (the driver created 13), now it asks for 7 (12 created). `wgpu` uses the same rule. Why Mali is slower with one more image was not found out.
- The difference only shows once the phone has settled: use 600 frames or more. In 100-frame runs it is within 1 ms.
- These made little or no difference to Vulkan's frame time (1 run each): mipmaps, 4x instead of 16x anisotropic filtering, 3 frames in flight. Turning anisotropic filtering off saved about 1 ms.
- Mipmaps made WebGPU about 1 ms faster (1 run each) and remove the grainy noise on distant curtains and floors on both backends. On the integrated Renoir GPU they halve the `world` time on Vulkan (4.8 → 2.4 ms).
- One run stopped while loading because `vkQueueSubmit` failed. It had an experimental switch on that removed an upload barrier, and did not happen again in about 30 runs. Failed Vulkan calls now print their error code.

**Sponza with merged render passes (2026-12-24, `--es load_scene 1 --es benchmark 600`, alternating order):**

| Path | Runs | Passes | Frame avg / p50 (ms) | GPU total (ms) |
| --- | ---: | ---: | ---: | ---: |
| Vulkan, before | 3 | 8 | 36.9 / 36.8 | 36.9 |
| Vulkan, merged | 3 | 6 | **36.4 / 36.4** | 36.3 |
| WebGPU, before | 2 | 8 | 37.0 / 36.9 | 35.9 |
| WebGPU, merged | 2 | 6 | **36.6 / 36.6** | 36.0 |
| Vulkan, merged, bloom off | 2 | 3 | 34.2 / 34.2 | 34.3 |

- The skybox and the world share a render pass, and so do tonemapping and the UI (`renderer_renderpass_keep_open()`). The picture is no longer stored and loaded again between them, and the depth buffer is only stored when Hi-Z needs it.
- The gain is about 1%. Every merged run was faster than every run before, but it is far less than the size of the images suggests.
- **Bloom cost about 2.2 ms**, more than all of the above. It is cheaper now, see the next table.
- Mali can't time a part of a render pass, so `post` now includes the UI and `ui` is 0. `world` includes the skybox.

**Sponza with quarter-size bloom (2026-12-24, `--es load_scene 1 --es benchmark 600`, alternating order):**

| Path | Runs | Passes | Frame avg / p50 (ms) | GPU total / `post` (ms) |
| --- | ---: | ---: | ---: | ---: |
| Vulkan, half size, two 9-sample blur passes (before) | 3 | 6 | 36.4 / 36.3 | 35.8 / 3.7 |
| Vulkan, quarter size, one 4-sample blur pass (now) | 3 | 5 | **35.3 / 35.2** | 35.0 / 2.8 |
| Vulkan, bloom off | 2 | 3 | 34.5 / 34.4 | 34.4 / 1.8 |
| WebGPU, before | 2 | 6 | 37.4 / 37.0 | 35.1 / 3.5 |
| WebGPU, now | 2 | 5 | **35.5 / 35.4** | 34.7 / 2.5 |

- Bloom costs about 0.8 ms instead of 1.9 ms on Vulkan.
- The glow is as wide as before. Still pictures differ by 0.03% with the default settings and by 0.13% with bloom exaggerated (threshold 0.3, intensity 1.5). Small bright objects in motion were not compared.

**Sponza, where the shadow time goes (2026-12-24, Vulkan, CPU culling, `--es load_scene 1 --es benchmark 600`):**

| Test | Runs | Frame p50 (ms) | GPU `shadow` (ms) |
| --- | ---: | ---: | ---: |
| 4 cascades, `2048×2048` atlas (now) | 3 | 35.2 | 11.1 |
| Without cascade 0 (nearest) | 1 | 33.1 | 9.2 |
| Without cascade 1 | 1 | 32.2 | 8.3 |
| Without cascade 2 | 1 | 32.5 | 8.3 |
| Without cascade 3 (farthest) | 1 | 32.9 | 9.1 |
| `1024×1024` atlas | 1 | 33.2 | 9.3 |
| No shadow casters | 2 | 24.6 | 0.1 |

- **Triangles are the main cost.** The cascades draw about 244k, 352k, 370k and 370k triangles, 1.34 million per frame. The camera view draws about 9,000. Cascades 2 and 3 cover (almost) the whole scene.
- A quarter of the pixels saves only about 2 ms.
- The fix: [keep the shadows while nothing moves](#shadow-cache-nothing-moves).

**Key Mobile Takeaways (`Mali-G610 MC4`):**
- **GPU-driven culling + Hi-Z is the default for dense scenes (see Automatic Culling Default):**
  - At **100k cubes**, compute frustum culling cut CPU `views` recording by **19×** on Vulkan (`3.113 → 0.164 ms`, **51.0 → 68.0 FPS / +33%**) and **6.6×** on WebGPU (`2.562 → 0.387 ms`).
  - At **1M cubes**, Hi-Z occlusion culling delivered a **2.65× FPS jump on Vulkan** (`20.0 → 53.0 FPS`, `world` GPU `42.508 → 10.973 ms` = **3.9×**) and a **3.7× FPS jump on WebGPU** (`19.0 → 70.0 FPS`, `frame avg 37.38 → 14.39 ms`).
- **Real-world 1M-cube parity:** Without Hi-Z, Vulkan (`20.0 FPS / p50 48.32 ms`) and WebGPU (`19.0 FPS / p50 51.34 ms`) run at nearly identical speed. With Hi-Z on, both run smoothly above 50–70 FPS at `2608×1220`.
- **Android dynamic swapchain count fix (`761fe7e`):** Mali creates 12 swapchain images initially and 13 on recreate — fixed across `vulkan_swapchain.c`, `vulkan_backend.c`, `render_view_system.c`, and `renderer_frontend.c`.
- **Open mobile investigation items:** the `shadow` pass takes about 11 ms in Sponza, a third of the GPU time. The cause is known (see the shadow table above). With a still camera it is skipped now ([shadow cache](#shadow-cache-nothing-moves)).

### Meta Quest 3S Standalone OpenXR Benchmarks (`Adreno (TM) 740`, stereo 2 × 1680×1760, `ReleaseFast`)

Run from `zig-out/bin/YwmaaEngineXR.apk` via Intent extras (`--es cubes N [--es gpu_cull 1] [--es hiz 1] --es benchmark 60`) on **Quest 3S** (`340YC10GCT01XX`, Vulkan `1.2`, `dynamic_rendering=1, sync2=1, bindless=1, mdi=1, indirect_count=1, timestamps=1`, HDR Bloom + ACES). The OpenXR frame loop is paced by the headset compositor (~72 Hz), so FPS tops out around 72–74.

| Cubes | Cull | Hi-Z | FPS | Frame avg / p50 / p95 (ms) | CPU `views` (ms) | GPU total (ms, both eyes) |
| ---: | --- | --- | ---: | ---: | ---: | ---: |
| 100k | CPU | Off | 74.0 | 13.52 / 13.52 / 23.71 | 4.916 | 4.969 |
| 100k | **GPU** | Off | 73.0 | 13.58 / 13.69 / 18.66 | **0.526** | 5.459 |
| 1M | GPU | Off | 53.0 | 20.98 / 22.72 / 31.12 | 0.398 | 20.037 |
| 1M | **GPU** | **On** | **71.0** | **13.93 / 13.48 / 18.97** | 0.466 | **6.628** |

**Key Quest 3S Takeaways:**
- **At 100k cubes,** compute frustum culling cuts CPU `views` recording by **9.3×** (`4.916 → 0.526 ms`). FPS is capped by the compositor either way, but the GPU path leaves much more CPU headroom per frame.
- **At 1M cubes,** Hi-Z occlusion culling brings the headset back to its display rate: **53.0 → 71.0 FPS (+34%)**, with GPU frame time down **3.0×** (`20.04 → 6.63 ms`) and p50 frame time down from `22.72` to `13.48 ms`. Without Hi-Z, 1M cubes misses the 13.9 ms VR frame budget.
- **Quest default:** GPU culling + Hi-Z for dense scenes, matching Mali (see Automatic Culling Default).
- **Known gaps:** In stereo, only the total GPU frame timestamp is reported; the per-pass `world`/`post`/`ui` timestamps read `0.000`. One cold launch shut down right after init (session only reached `IDLE`, no frames); an immediate relaunch worked. Worth investigating as an OpenXR launch race.

### Automatic Culling Default

Culling is now chosen from the **workload**, not the device: CPU frustum culling for normal scenes, compute + Hi-Z once the scene is large. Large means `25,000` objects (`RENDERER_AUTO_GPU_CULL_MIN_INSTANCES`, instanced cubes + scene geometries), or `1,000` scene geometries when they are drawn with one multi-draw (`RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES`, Vulkan only). `--cpu-cull`, `--gpu-cull`, `--hiz` or the **Culling** dropdown in **Settings → Graphics** (Automatic, CPU, GPU, GPU + Hi-Z) turn automatic mode off. `--load-scene` loads Sponza at startup for repeatable benchmarks. Android extras: `cpu_cull`, `load_scene`.

**Scene analysis:** the choice is based on facts gathered when a mesh is loaded, so other automatic choices, such as meshlets, can use them too.
1. `mesh_loader.c` calls `geometry_config_analyze()` on every geometry, for all mesh formats. It fills `GEOMETRY_ANALYSIS` (vertex and triangle count for now).
2. `render_scene.c` sums the visible geometries into `SCENE_ANALYSIS` (meshes, geometries, triangles, largest geometry) and passes it to `renderer_scene_analysis_set()`.
3. `renderer_graphics_settings_resolve_culling()` decides from it. The totals are also in the `[PERF]` line as `scene(...)`.

New facts go into `GEOMETRY_ANALYSIS`. Ones that are slow to compute, such as meshlets, should be saved in the `.y_mesh` file.

**Object data stays on the GPU:** the scene keeps one list of objects (`RENDER_OBJECT_LIST` in `render_objects.h`), and each object has a revision number that goes up when it changes. The world view compares revisions and uploads only objects that changed since that frame's buffer was last written, so a scene where nothing moves uploads nothing (`obj_updates` in the `[PERF]` line). With GPU culling, one compute dispatch culls for the camera and all shadow cascades.
- **Limits:** 4,096 meshes and 4,096 geometries per scene.
- **WebGPU** has no multi-draw, so the CPU still records one draw per geometry. That is why CPU culling stays the default there.

Many separate cubes (`ReleaseFast`, `--no-vsync --load-scene`, 1280×720, Vulkan MDI, one mesh per cube). Frame p50 / CPU `views`, in ms:

| GPU | Meshes | CPU cull | GPU cull | GPU cull + Hi-Z |
| --- | ---: | ---: | ---: | ---: |
| RTX 3070 | 400 | 2.32 / 0.121 | 2.29 / 0.069 | |
| RTX 3070 | 1,000 | 2.56 / 0.209 | **2.31 / 0.067** | 2.32 / 0.075 |
| RTX 3070 | 4,000 | 3.98 / 0.457 | **2.44 / 0.068** | 2.66 / 0.074 |
| RADV Renoir | 1,000 | 5.94 / 0.506 | **5.57 / 0.216** | |
| RADV Renoir | 4,000 | 8.52 / 0.906 | 7.34 / 0.251 | **6.51 / 0.238** |
| Mali-G610 (2712×1220) | 401 (Sponza) | **40.74 / 0.660** | 41.29 / 0.634 | 42.35 / 0.575 |
| Mali-G610 (2712×1220) | 1,000 | 38.11 / 0.983 | 40.46 / 0.830 | **35.93 / 1.095** |
| Mali-G610 (2712×1220) | 4,000 | 72.77 / 10.333 | 73.77 / 2.489 | **67.50 / 2.544** |

On WebGPU with 4,000 meshes (RTX 3070), CPU culling is much faster: 6.58 against 10.55 ms. Mali-G610 confirms the 1,000 limit, but only together with Hi-Z, which is what the automatic mode uses. The limit has **not** been measured on Quest yet.

**Findings on Mali-G610:**
- Sponza dropped from `45.5` to `40.7 ms` (CPU culling, old and new app run on the same day).
- With GPU culling, the shadow pass takes longer on the GPU (4,000 meshes: `11.9 → 21.6 ms`). The cause was the many hidden draws that were still submitted (fixed, see below).
- WebGPU is much faster than Vulkan with 4,000 meshes: `43.9` against `67.5 ms` (single WebGPU run).

**Vulkan uploads no longer stop the GPU:** every upload to a vertex or index buffer used to wait until the GPU had finished all its work. HUD text uploads every frame, so CPU and GPU took turns instead of working in parallel. `vulkan_upload.c` now collects the uploads and sends them with the frame. Uploads over 8 MiB still wait, but those only happen while loading. The two tables above and below are from before this fix. Frame p50 in ms:

| GPU | Scene | Culling | Before | After | WebGPU |
| --- | --- | --- | ---: | ---: | ---: |
| RTX 3070 | Sponza | Automatic (CPU) | 4.0–5.7 | **1.4–1.7** | |
| RADV Renoir | Sponza | Automatic (CPU) | 14.72 | **13.19** | |
| Mali-G610 | Sponza | CPU | 40.7 | **39.5** | 37.5 |
| Mali-G610 | Sponza | GPU + Hi-Z | 42.4 | **41.9** | |
| Mali-G610 | 4,000 meshes | CPU | 72.8 | **63.9** | |
| Mali-G610 | 4,000 meshes | GPU + Hi-Z | 67.5 | **57.7** | 43.8 |

The CPU now spends most of the frame waiting for the GPU, so the rest of the gap to WebGPU on Mali is GPU time. One of six RTX 3070 runs after the fix still showed 4.5 ms; the cause is unknown.

**Only visible draws are submitted:** GPU culling used to switch hidden draws off but still submit them, and Mali spends time on each one. Now `builtin.cull.compute.wgsl` stores one visibility bit per object and view, and `builtin.cull_pack.compute.wgsl` writes a draw command for each visible object, packed together in the original order, plus the number of draws. The CPU uploads no draw commands in this mode. Devices without `supports_draw_indirect_count` run all commands, with the unused ones empty. This applies to multi-draw; one draw per object (WebGPU, `--no-mdi`) works as before. Mali-G610, GPU + Hi-Z, two runs each, in ms:

| Scene | | Frame p50 | GPU shadow | GPU world |
| --- | --- | ---: | ---: | ---: |
| 4,000 meshes | Before | 57.1 / 63.5 | 23.8 / 24.7 | 30.0 / 31.1 |
| 4,000 meshes | After | **45.2 / 46.4** | **11.5 / 13.1** | **24.9 / 24.9** |
| 4,000 meshes | WebGPU, CPU culling (one run) | 43.5 | | |
| Sponza (one run) | Before | 42.7 | 11.4 | 23.8 |
| Sponza (one run) | After | 42.6 | 10.9 | 23.7 |

With 4,000 meshes, CPU culling takes 64.2 ms on Vulkan, so the automatic choice of GPU + Hi-Z is right there. In Sponza the two are about equal (41.7 with CPU culling), and WebGPU is ahead with 37.6. RTX 3070 shows no clear difference; on RADV Renoir the shadow pass is slightly shorter, within the variation between runs.

The Sponza and cube tables below are from before this change and before the frame allocator fix, which made every frame about 2.5 ms shorter on the test laptop (Sponza, RTX 3070: `5.04 → 2.52 ms`).

Sponza (`ReleaseFast`, `--no-vsync --load-scene`, 1280×720, single runs), frame avg in ms:

| Backend | GPU | CPU cull | GPU cull | GPU cull + Hi-Z |
| --- | --- | ---: | ---: | ---: |
| Vulkan | RTX 3070 | **5.19** | 5.24 | 5.29 |
| WebGPU | RTX 3070 | **4.65** | 5.12 | 5.22 |
| Vulkan | RADV Renoir | **14.69** | 14.83 | 15.22 |
| WebGPU | RADV Renoir | **10.87** | 11.08 | 11.16 |

Cube scene, frame avg in ms (25k: mean of two runs):

| Backend | GPU | Cubes | CPU cull | GPU cull + Hi-Z |
| --- | --- | ---: | ---: | ---: |
| Vulkan | RTX 3070 | 10k | 4.42 | **4.16** |
| WebGPU | RTX 3070 | 10k | 3.43 | **3.21** |
| Vulkan | RADV Renoir | 10k | 4.60 | 4.58 |
| WebGPU | RADV Renoir | 10k | **3.47** | 3.83 |
| Vulkan | RADV Renoir | 25k | 5.32 | **4.62** |
| WebGPU | RADV Renoir | 25k | 3.94 | **3.58** |

On WebGPU, GPU culling still records one draw per mesh, so skipping CPU culling raises the draw count (Sponza: `1319 → 1685`). On Mali-G610, CPU culling is also about 5% faster in Sponza. **Not yet measured:** Sponza on Quest 3S.


### Quest 3S check of the changes from 2026-12-24

Sponza in VR (`Adreno (TM) 740`, both eyes, `--es load_scene 1 --es benchmark 1800`, camera at its start position). "Before" is `bcff35b` plus two crash fixes (`c673e5e`, `7503015`): no upload fix, no mipmaps, separate render passes, half-size bloom. "After" is `2c8a281`.

| Version | Culling | Runs | Frame p50 (ms) | GPU total (ms) | CPU `views` (ms) |
| --- | --- | ---: | ---: | ---: | ---: |
| Before | Automatic (CPU) | 1 | 29.6 | 28.0 | 0.87 |
| After | CPU | 2 | **23.4 / 23.5** | 23.4 / 23.7 | 0.85 / 0.75 |
| Before | GPU + Hi-Z | 1 | 21.7 | 19.9 | 0.68 |
| After | GPU + Hi-Z | 2 | **16.4 / 16.4** | 16.0 / 16.1 | 0.73 / 0.75 |
| After, `--no-mdi` | CPU | 1 | 21.8 | 21.6 | 2.19 |
| After, `--vulkan-legacy` | CPU | 1 | 20.8 | 20.8 | 2.44 |

- **The changes made VR 21–25% faster.** Which one helped most was not measured.
- **GPU culling + Hi-Z is 30% faster than CPU culling here**, in both orders of running. The automatic mode picks CPU culling, which was only tuned on PC and phone. Why the difference is this large is not known, and GPU culling without Hi-Z was not measured.
- With CPU culling, multi-draw is slower than one draw per object (23.4 against 21.8 ms), and the legacy path is the fastest. One run each.
- 1 million cubes with GPU + Hi-Z run at 72 FPS before and after (GPU 8.2 and 8.3 ms).
- No crashes, and the only error is the known `yvar 'vsync'` one. The picture is right in both eyes with CPU culling, in the default and legacy modes. No picture was taken with Hi-Z in Sponza, and no cubes were in view in the cube test.

### Culling choice on Quest, and the missing eye

**GPU culling + Hi-Z was never 30% faster on Quest. It drew less, because of bugs in VR.** A picture of both eyes showed it: with GPU + Hi-Z, the left eye had almost only the sky. All Quest numbers above were measured with these bugs, so don't compare them with the ones below.

1. **The second eye overwrote the first.** Both eyes are recorded in one command buffer. Multi-draw and compute picked their descriptor sets and uniforms by command buffer, so both eyes were drawn and culled with the data of the second. Now each eye has its own. This also caused the validation errors in VR with a scene loaded.
2. **Culling used the window's camera,** with a narrower view and without the turn of the head, so objects at the edges were missing. Now it uses the matrices each eye is drawn with (`gpu_driven_view_planes()`).
3. **Hi-Z compared one eye with the depth picture of the other.** Now each eye keeps its own.

VR takes longer now, because both eyes draw everything they should.

**The automatic mode stays as it was, and it is right on all three devices.** It picks CPU culling in Sponza and GPU + Hi-Z from 1,000 meshes. Frame p50 in ms; two values are two runs. Quest with 1,800 frames, phone with 600, PC with 1,500:

| Scene | Device | CPU | GPU | GPU + Hi-Z |
| --- | --- | ---: | ---: | ---: |
| Sponza | Quest 3S | **29.7 / 29.8** | 29.8 / 30.0 | 32.1 / 32.1 |
| Sponza, no shadows | Quest 3S | 19.7 | **18.8** | 21.1 |
| Sponza | Mali-G610 | **35.1 / 35.1** | 35.2 / 35.2 | 35.8 / 36.5 |
| Sponza | RTX 3070 | 2.31 / 2.30 | 2.24 | 2.29 / 2.31 |
| 400 boxes | Quest 3S | 31.4 | 31.2 | **29.9** |
| 1,000 boxes | Quest 3S | 37.4 | 37.4 | **33.9** |
| 2,000 boxes | Quest 3S | 44.4 | 44.7 | **38.6** |
| 4,000 boxes | Quest 3S | 55.2 | 55.6 | **46.8** |
| 400 boxes | Mali-G610 | 44.7 | | **40.4** |
| 1,000 boxes | Mali-G610 | 60.9 | | **49.8** |
| 2,000 boxes | Mali-G610 | 68.9 | | **53.8** |
| 400 boxes | RTX 3070 | **2.32** | | 2.40 |
| 1,000 boxes | RTX 3070 | 2.58 | | **2.46** |

- **On Quest and the phone, Hi-Z helps by leaving out hidden objects.** GPU culling without it is about as fast as CPU culling there.
- **Below 1,000 meshes, the count doesn't decide.** 400 boxes are 5–10% faster with Hi-Z on Quest and phone, but Sponza's 401 meshes are up to 8% slower, probably because little of it is hidden from the start position.
- **Shadows cost about 10 ms on Quest,** a third of the frame.
- **Multi-draw is slower than single draws on Quest** (CPU culling, Sponza, one run each): 27.7 ms with `--no-mdi`, 26.2 with `--vulkan-legacy`. The reason is not known. (Later: the shadow map was wrong in `--vulkan-legacy`, see "Automatic picture tests", so that number may be too good.)
- The boxes come from `--meshes=N`: a grid around the camera, one mesh per box. They are not the cubes from the older tables, so compare only within this table.

**Checked:** 212 unit tests; validation on desktop in all modes and in VR with Monado; rebuild and backend swap without leaks; pictures of both eyes on the Quest with Hi-Z. With the headset on and GPU + Hi-Z, nothing appears or disappears while turning the head, also at the edges. Edges do flicker a little, probably because there is no anti-aliasing yet.

### Skeletal animation: loading and poses

The glTF importer reads joints, weights and animations, `.y_mesh` stores them, and [animation_system.c](../engine/src/systems/animation_system.c) plays and blends them on the CPU. How they are drawn is [below](#skeletal-animation-drawing).

- **Data:** `SKIN_VERTEX` is its own array next to the vertices. A `SKELETON` holds the joints (parents first) and the clips. Loading a mesh with `MESH_RESOURCE_PARAMS` hands it to the caller, otherwise it is freed.
- **Nodes between joints,** such as an armature above the root, are kept as a fixed offset of the joint below, so the pose is the one glTF describes. Their animations are skipped with a warning.
- **Interpolation:** step, linear (slerp for rotations) and cubic spline.
- **Blending:** a player fades from one clip to the next. Only two are mixed, so starting a third one during a fade drops the oldest.
- **De-duplication** keeps vertices apart when only their joints or weights differ.
- **Not supported:** more than one skin per file, more than 4 joints per vertex, morph targets and animations of single nodes without a skin.
- **Old `.y_mesh` files** of skinned models have no skeleton. Delete them, so the glTF file is imported again.

**Checked:** 217 unit tests. One builds a two-joint glTF model, imports it, loads the `.y_mesh` it wrote, and compares vertex positions and poses with values worked out by hand. Four Khronos sample models (CesiumMan, Fox, BrainStem, RiggedFigure) were posed in the middle of their first clip and every skinned vertex compared with a separate implementation: the same up to rounding, also after reloading the `.y_mesh`. None of them has cubic keys, so only the unit test covers those. The Windows, web and Android builds work.

### Automatic picture tests

`zig build pictures` compares what all render modes show, see "Picture tests" in the [roadmap](roadmap-renderer.md#build-test-benchmark). It takes 23 s with ReleaseFast on the RTX 3070 laptop, of which VR takes 7.

- **How:** `--pictures=<folder>` makes the testbed load Sponza, wait until no job is left, take 6 pictures (2 viewpoints, 3 kinds of culling) and quit. The renderer copies the image of the window, or of each eye, into a buffer (`renderer_picture_save()`). `test/pictures/main.zig` starts the testbed once per mode and compares.
- **VR without a headset:** Monado with `XRT_COMPOSITOR_NULL=1` draws nothing to the screen, and its "Qwerty" headset stays still. The eyes are only 320×240.
- **Images can only be copied if the swapchain was created for it,** so that only happens with `--pictures`. Normal runs are unchanged.

**A bug it found on its first run: no sunlight with `--vulkan-legacy`.** Without dynamic rendering, the clear value for depth was always the second one in the list. The shadow pass has no color, so its map was cleared to 0 instead of 1 and everything was in shadow. This also concerns real devices without dynamic rendering, not only the flag.

| Compared at 320 pixels wide | Pixels that differ | Largest difference (of 255) |
| --- | ---: | ---: |
| Vulkan modes and kinds of culling with each other | 0 | 0 |
| WebGPU with Vulkan, RTX 3070 | 0.003% | 10 |
| WebGPU with Vulkan, AMD Renoir | 0.009% | 10 |
| AMD Renoir with the saved pictures of the RTX 3070 | 0 | 15 |
| Allowed between modes | 0.05% differ by more than 6 | |
| Allowed against the saved pictures | 1% differ by more than 16 | |

**Checked:** it fails with `--no-sky` (24 of 66 comparisons), and it failed because of the shadow bug. 222 unit tests; validation in all modes, also in VR; two backend swaps and two rebuilds without leaks; Windows, web and Android builds. Not run on the phone or the Quest.

### Shadow cache: nothing moves

The shadow pass is skipped while the atlas still shows what is needed. In Sponza that saves 11 ms per frame on the phone.

- **One atlas** for all window images and both eyes, instead of one per window image. It takes the place of 3 or more depth images of 2048×2048.
- **When it is drawn again:** `SHADOW_CACHE` remembers the cascades and the object list's revision from the last time. If either is different, all four cascades are redrawn. The revision covers objects that are added, removed, hidden or moved, and geometry that is loaded again. A rebuild or backend swap starts with an empty cache.
- **The world shader samples with the remembered cascades,** because they are what the atlas shows.
- **VR:** the cascades follow the direction of the first eye for both eyes (`shadow_forward` in the view packet), so the second eye finds the cache up to date.
- **No new barrier was needed:** starting a pass that clears an image already waits for earlier frames that sample it.
- **`shadow_draws` in the `[PERF]` line** says how often the atlas was drawn in the last frame: 0 while nothing moves, never more than 1.
- **Not better yet:** any movement of the camera or of one object redraws everything, as before. In VR the head always moves, so there the gain is only that both eyes share one draw.

Phone (Mali-G610, 2712×1220, Sponza, CPU culling, 600 frames):

| Test | Runs | Frame p50 (ms) | GPU `shadow` / `world` (ms) |
| --- | ---: | ---: | ---: |
| Vulkan, before | 2 | 35.3, 35.6 | 11.2 / 20.4 |
| Vulkan, now | 3 | **24.1–24.2** | 0 / 21.2 |
| Vulkan, `no_shadows` | 1 | 21.7 | 0 / 18.3 |
| WebGPU, before | 1 | 35.3 | 12.2 / 19.5 |
| WebGPU, now | 2 | **24.1, 24.3** | 0 / 20.1 |

- The 24.6 ms measured earlier without shadow casters still included looking up the shadows in the world shader. With `no_shadows` that is skipped too, so the lookup costs about 2.4 ms.

**Picture tests for changes:** the first frame after a change is compared with one whose shadows were certainly drawn anew (the camera looks from elsewhere for a frame). Taking it a few frames later would hide a cache that is late. A copy of the engine that ignored changed objects failed 62 of 402 comparisons.

**Checked:** 233 unit tests; the 36 pictures from before are the same to the last bit, also in VR; validation in all modes, also in VR; two backend swaps and two rebuilds without leaks; Windows, web and Android builds. Not run on the Quest.

### Skeletal animation: drawing

Skinned meshes are drawn in their pose, on both backends, in all render modes and in VR. `render_scene_instance_animation_play()` and its neighbors in [render_scene.h](../engine/src/renderer/render_scene.h) start, stop, fade and time a character's animations.

- **One compute dispatch per frame** ([skinning.c](../engine/src/renderer/skinning.c)) bends all characters that have a new pose, 64 vertices per workgroup. The result goes to the instance's own place in the shared vertex buffer, so shadows, picking, multi-draw and the second eye needed no changes.
- **The mesh as it was bound** is in a buffer of its own (52 bytes per vertex), once for all instances of the same mesh. That buffer exists only if a skinned mesh is loaded.
- **Boxes for culling:** each joint has a box around the vertices it moves. The box of the pose holds all of these, so it is never too small.
- **Standing still costs nothing:** without a new pose there is no dispatch, and the object keeps its revision.
- **Limits:** 512K vertices of different skinned meshes, 4 joints per vertex. Each character still loads its own copy of the vertices, so 2 million of them fit (1 million on the web). Hidden characters don't move. No morph targets and no motion vectors.

**Three importer bugs it showed,** all from before: glTF textures were upside down (glTF counts from the top, OBJ from the bottom); models without normals got one made-up normal instead of flat ones; and faces without an area in the texture got a tangent that isn't a number. Importing several models at the same time could also mix up their files, so now it is one at a time.

100 animated characters with shadows, ReleaseFast, 1280×720 on the RTX 3070 laptop, `--no-vsync --characters=100 --benchmark=1500`:

| Model | Triangles | Backend | Frame p50 | GPU | Of it shadows |
| --- | ---: | --- | ---: | ---: | ---: |
| Fox | 57,612 | Vulkan | 2.39 ms | 0.47 ms | 0.14 ms |
| Fox | 57,612 | WebGPU | 3.10 ms | 0.49 ms | 0.14 ms |
| CesiumMan | 467,212 | Vulkan | 3.22 ms | 0.84 ms | 0.49 ms |
| CesiumMan | 467,212 | WebGPU | 3.83 ms | 0.87 ms | 0.48 ms |

The same 100 foxes on the phone (Mali-G610, 2712×1220, 900 frames, one run each). Shadows are drawn every frame here, because something always moves:

| Backend | Frame p50 | GPU | Shadows | World | Post |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 21.9 ms | 22.2 ms | 7.0 ms | 12.3 ms | 2.6 ms |
| WebGPU | 22.1 ms | 20.9 ms | 6.7 ms | 11.3 ms | 2.4 ms |

Bending the vertices has no time of its own in the `[PERF]` line. What the GPU's total leaves for it and everything else is 0.2 ms on Vulkan and 0.4 ms on WebGPU.

Sponza is as fast as before (three runs each, taking turns): the GPU needs 0.80 to 0.81 ms on Vulkan with either build. On the phone it takes 24.3 ms, against 24.2 before. The vertex buffer can now also be written by compute shaders, which could have cost something.

**Checked:** 242 unit tests, new ones for the packed weights, the joint matrices and that the boxes hold every vertex in random poses. Nine foxes look the same on Vulkan (default, `--vulkan-legacy`, `--no-mdi`), WebGPU and in both eyes of the VR simulator, each with CPU, GPU and Hi-Z culling. The picture tests of Sponza pass unchanged. Debug runs with validation without errors, two swaps and two rebuilds without leaks. Windows, web and Android build. Nine foxes also look right in a browser (Brave), in a build with the number written into `start_web()`, as the web version has no flags. Not run on the Quest or on Windows.

### Shadow cache: the camera moves

Each cascade is now redrawn on its own, and only when the camera left the area it covers. With a moving camera in Sponza, 0.19 cascades are drawn per frame instead of 4.

- **A margin around each cascade:** it is drawn 1.25 times larger than needed (`SHADOW_MAP_CACHE_MARGIN`), and stays valid until the area needed now reaches out of that.
- **Not less sharp:** each cascade has 1280×1280 pixels instead of 1024×1024, so a pixel covers the same ground as before. This takes 26 MB instead of 16.
- **Taking turns:** when a cascade has used 60% of its margin and none is overdue, it is redrawn early, one per frame. So the four are rarely due at once. After the camera stops, this settles within four frames.
- **No popping:** the shader chooses the cascade by the area needed now (`shadow_windows`), not by what was drawn. The picture depends only on where the camera is, not on how it got there.
- **Fixed on the way:** a place beside its cascade's area had no shadow, seen at the edge of the wide view in VR. The next larger cascade covers it now.
- **One layer per cascade** in an array texture (`TEXTURE_TYPE_2D_ARRAY`, `depth_array_samp` in `.shadercfg`), each with its own pass. A pass clears a whole layer, which WebGPU can't do for a part of an image.
- **Exact matrices:** the light's axes come only from its direction now. Before, rounding made them depend on the camera's position, so shadows drawn at different times didn't quite match.
- **VR:** only the first eye redraws cascades early, so the second eye still draws none.
- **`shadow_draws` in the `[PERF]` line** now counts cascades: 0 to 4.
- **Not better yet:** one changed object still redraws all four cascades, now with slightly more area each.

PC (RTX 3070 laptop, Sponza, CPU culling, 1280×720, `--no-vsync --benchmark=1500`), two runs each with `--moving-camera`:

| Test | Frame p50 before / now (ms) | GPU `shadow` average before / now (ms) |
| --- | ---: | ---: |
| Vulkan, moving camera | 2.46, 2.47 / **2.04, 2.06** | 0.29 / **0.017** |
| WebGPU, moving camera | 3.36, 3.22 / **2.56, 2.59** | 0.29 / **0.017** |
| Vulkan, still camera (1 run) | 2.00 / 1.99 | 0 / 0 |
| Vulkan, `--characters=100` (1 run) | 2.60 / 2.55 | 0.145 / 0.160 |

Phone (Mali-G610, 2712×1220, CPU culling, 600 frames), old and new builds in turn. Times in ms:

| Test | Runs, old / new | Frame p50 before / now | GPU `shadow` average before / now |
| --- | ---: | ---: | ---: |
| Vulkan, moving camera | 2 / 2 | 35.3–35.7 / **25.1–25.4** | 10.7–11.0 / **0.9–1.0** |
| WebGPU, moving camera | 1 / 1 | 35.7 / **24.4** | 11.0 / **1.0** |
| Vulkan, still camera | 4 / 4 | 24.2–24.5 / 24.7–25.0 | 0 / 0 |
| WebGPU, still camera | 2 / 2 | 24.1, 24.4 / 25.0, 24.6 | 0 / 0 |
| Vulkan, `characters 100` | 1 / 1 | 21.8 / 22.0 | 6.0 / 5.9 |
| WebGPU, `characters 100` | 1 / 1 | 22.3 / 22.6 | 6.2 / 5.8 |

- **A still camera cost about 0.5 ms more** on the phone at first. Grouped reads made up for it, see below.
- Everything moving is not slower, although each cascade covers more.

Quest 3S (both eyes, CPU culling, 1,800 frames, headset lying still on a table), builds in turn. Frame p50 in ms:

| Test | Before | Cascades kept | Also with grouped reads |
| --- | ---: | ---: | ---: |
| Moving camera | 25.99, 26.05, 26.19 | 25.45, 25.47 | **22.01, 21.71** |
| Still camera | 22.28, 22.19, 22.48 | 24.68, 24.61 | **21.66, 21.90** |

- **Grouped reads fixed a slowdown:** keeping the cascades first made a still camera 2.4 ms slower on the Quest. The shader now reads the 3×3 texels of the shadow map with four `textureGather` calls instead of nine `textureLoad` calls. The pictures are the same to the last bit.
- **What it wasn't** (one run each, still camera): 1024×1024 maps (24.8 ms), a search for the cascade without a loop (24.9) or without indexing the uniforms (25.0), and leaving out the shadows that places beside a cascade got (25.0). Without shadows both versions took 19.5–19.7 ms. Only leaving out the search completely helped (22.9). So the shader may have grown past a limit of the GPU, such as its registers. Not proven.
- **Phone, all builds with the same UI, still camera:** 24.58, 24.52 before, 24.74 twice with cascades kept, 23.99, 24.40 with grouped reads. The slowest frames were less even with grouped reads (p95 26.1 and 28.1 instead of 25.4–25.9). Not looked into; the phone was getting warmer.
- **PC:** no difference, 0.42 ms for the world on the GPU.
- `--vulkan-legacy` on the Quest with a still camera, before the grouped reads: 23.5 ms, against 24.6–24.8 with multi-draw (one run).
- **Two earlier rounds didn't count:** in the first the headset was worn and looked elsewhere in each run, in the second the old build had an older UI.

**Picture tests with a moving camera:** it moves and turns for 60 frames, then the picture has to match one with all shadows drawn anew. To be sure those are new, the sun also turns for a frame. Before that, a copy of the engine that never redrew for the camera passed, because its pictures to compare with were just as old. Now it fails 12 of 450 comparisons. A copy that redraws too late (at 3 times the margin) still passes, so the unit tests check that limit.

**Checked:** 248 unit tests; the still pictures in a window are the same to the last bit, in VR 0.8% of a picture differs because of the fixed shadow; validation in all modes, also in VR; two backend swaps and two rebuilds without leaks; Windows, web and Android builds. On the Quest both eyes show the scene.

### Shadow cache: objects move

A changed object now redraws only the cascades it is or was in, and distant ones take turns. With one moving object in Sponza, 2 cascades are drawn per frame instead of 4.

- **Which cascades:** the box of a changed object, before and after the change, is compared with the area each cascade was drawn for (`shadow_cache_box_changed()`). Objects that disappear count with their last box.
- **Lag:** the nearest cascade (up to 18 units) is redrawn in the same frame. Of the others, one is redrawn per frame, the one that waited longest for its limit: 1 frame late for the second cascade, 3 for the third and fourth. If the camera moves too, its early redraws take the same turns.
- **Setting:** "Distant shadows may lag" in the Graphics settings (`shadow_lag_enabled`), on by default. Without it, all cascades with a changed object are redrawn at once.
- **Shadows that were off** start with an empty cache, so they never come back with old content. The same goes for another scene, or one with too many objects for multi-draw.
- **VR:** only the first eye redraws cascades for objects, so the second still draws none.
- **Not better yet:** loading or removing a mesh or texture marks all objects as changed, so all four cascades are redrawn for it, still in turns.
- **Large objects gain only from the lag,** as they are in all cascades. So does everything close to the camera, because the larger cascades contain the smaller ones.

Old and new builds only differ in this change, at least two runs each in turn. `shadow` is the average GPU time.

| Test | Device | Frame p50 before / now (ms) | `shadow` before / now (ms) |
| --- | --- | ---: | ---: |
| One moving object | Mali-G610 | 33.0, 33.0 / **29.0, 28.9** | 10.1, 10.1 / **6.1, 5.9** |
| Also a moving camera | Mali-G610 | 32.3, 32.1 / **28.3, 29.6** | 9.6, 9.6 / **5.2, 5.7** |
| 100 characters | Mali-G610 | 20.5, 20.5 / **19.0, 19.0** | 5.8, 5.9 / **4.1, 4.2** |
| Nothing moves | Mali-G610 | 22.9, 22.9 / 22.8, 22.8 | 0 / 0 |
| One moving object, no lag | Mali-G610 | 33.0, 33.0 / 33.1, 32.7 | 10.1, 10.1 / 10.1, 9.8 |
| One moving object | Quest 3S | 26.4, 26.6, 26.7 / **24.3, 24.3** | – |
| Also a moving camera | Quest 3S | 26.5, 26.6 / **24.0, 24.0** | – |
| 100 characters | Quest 3S | 13.9, 13.9 / 13.9, 13.8 | – |
| Nothing moves | Quest 3S | 21.5, 21.5 / 21.5, 21.7 | – |
| One moving object, no lag | Quest 3S | 26.4, 26.6, 26.7 / 26.6, 26.6 | – |
| One moving object | RTX 3070 | 2.17, 2.17 / **1.95, 1.97** | 0.40, 0.40 / **0.22, 0.22** |
| Also a moving camera | RTX 3070 | 2.15, 2.17 / **1.95, 1.97** | 0.37, 0.38 / **0.18, 0.18** |
| One moving object, WebGPU | RTX 3070 | 3.06, 3.09 / **2.47, 2.47** | 0.38, 0.38 / **0.21, 0.21** |
| 100 characters | RTX 3070 | 2.32, 2.34 / 2.19, 2.41 | 0.16, 0.16 / **0.12, 0.12** |
| Nothing moves | RTX 3070 | 1.71, 1.71 / 1.71, 1.74 | 0 / 0 |

- Phone: Vulkan, 2712×1220, 600 frames, `--es ui none`. PC: 1280×720, 1,500 frames, `--ui=none`. All with CPU culling.
- **Without lag nothing is gained here,** because the moving box is close to the camera and so in all four cascades.
- **Quest 3S:** both eyes, 1,800 frames, lying on a table. It has no times per pass yet. 100 characters already run at the headset's 72 FPS in both builds; there the whole GPU time went from 12.4 and 12.7 to 11.8 and 12.0 ms. One run was left out and repeated, because its picture looked at the floor.
- **`textureGather` is not why the slowest frames on the phone varied.** The same build with the old `textureLoad` shader is slower in both: with a moving camera p50 24.1–24.3 against 23.5–23.8 ms and p95 28.2–29.3 against 27.8–28.2 (7 runs each), with a still one p50 23.4 against 22.9 and p95 24.2–24.7 against 23.7–23.9 (3 runs each). One of the 7 runs with `textureGather` was much slower (p50 26.1, p95 33.9), the reason is not known.

**Picture tests:** a box also moves for 60 frames with lag, and 3 frames after it stops the picture has to match one with new shadows. A distant box must not redraw all four cascades. Three broken copies of the engine fail: one that ignores changed objects, one that forgets where an object was, and one whose farthest cascade never gets its turn (12 of 486 checks).

**Checked:** 291 engine tests and 137 of the UI alone; validation in all modes, also in VR, with only the known messages; two backend swaps and two rebuilds without leaks, with a moving object; Windows, web, Android and Quest builds. Pictures of the moving box and the characters on the phone, and of both eyes on the Quest, look right.

### VR bugs and follow-ups

**Colors.** VR was too bright because colors were converted for the display twice: by the shaders, and by the GPU when it writes to the headset's sRGB images. Now shaders that write to an sRGB image undo it first (`SRGB_TARGET`, set by the Vulkan backend when it compiles a shader for such a render pass). The desktop and phones get the same shaders as before.

- **Tried: a view without sRGB on the same image.** It gives the same picture, but cost 2.7 ms per frame on the Quest (`post` 4.3 instead of 1.6 ms). The image has to allow views with other formats then, and the Quest's runtime doesn't offer the extension that limits these to a list (`XR_KHR_vulkan_swapchain_format_list`). Probably the GPU can't compress such an image.
- **Left over:** translucent UI in the eye images is blended in linear light, on the desktop it isn't, so it can look slightly different. The pictures of panels are drawn as on the desktop.

**Shine.** The shaders now get the position of each eye instead of the camera's. The shadows still use one position for both eyes, the first eye's, so the second one never draws any.

**GPU times per pass.** Each eye has its own timestamps, and the `[PERF]` line shows both added up (`vulkan_timing.c`, now shared by the window and VR). Measuring costs nothing noticeable.

**The launch that ended right after `IDLE`.** On Android the app quit whenever its window was destroyed. In VR nothing is drawn to that window, and the headset takes it away when the app is paused. Now only OpenXR decides when to quit. With the old build, going to the Quest's home and back ended the app; now it goes on where it was. This is the likely cause of that one launch, but it never happened again, so it isn't proven.

**The `yvar 'vsync'` error** came from asking for the variable before creating it. `yvar_int_exists()` asks without an error.

Quest 3S, both eyes, 1,800 frames, `--es ui none`, lying on a table, CPU culling, old and new builds in turn. Several values are several runs. GPU times are from the last frame:

| Test | Frame p50 before (ms) | Now (ms) | GPU now: shadow / world / post (ms) |
| --- | ---: | ---: | ---: |
| Sponza | 20.8, 20.7 | 20.9, 21.1 | 0 / 18.4–19.7 / 1.6–1.8 |
| Sponza, view without sRGB (not used) | 20.8, 20.7 | 23.2–23.9 | 0 / 18.8–19.2 / 3.4–4.4 |
| One moving object | 23.2 | 23.1 | 3.1 / 18.7 / 1.6 |
| Also a moving camera | 23.6 | 23.4 | 2.7 / 19.3 / 2.4 |
| 100 characters | 13.9 | 13.9 | 1.3 / 9.4 / 1.4 |

Phone (Mali-G610, Vulkan, 600 frames, `--es ui none`): 23.5 and 22.7 ms before, 22.7 and 22.9 now.

**Why multi-draw is slower on the Quest.** It still is, by about 2 ms, all of it in the world pass:

| Sponza on Quest 3S | Frame p50 (ms) |
| --- | ---: |
| Multi-draw | 20.7, 21.1 |
| The same commands, drawn one at a time | 20.9, 20.9 |
| Single draws (`--no-mdi`) | 19.1, 19.1 |

- **It isn't the draw call,** as the second row shows, and not the vertices: with a pixel shader that only shows the normals, both take the same GPU time (7.4 and 7.2 ms, one run each).
- **It is the pixel shader.** Without the three material textures the difference shrinks from about 2 to about 1 ms (13.9 and 12.7 ms GPU time, one run each). So about half comes from picking textures by an index that is only known while drawing. The rest is elsewhere in that shader and wasn't found.
- **Reading the material in the vertex shader** instead of for every pixel didn't help (23.6 ms, against 23.6 and 23.9, measured with the slower view).
- Recording 200 single draws instead costs the CPU next to nothing in Sponza (`views` 0.6–0.7 instead of 0.5–1.0 ms).

**Picture tests:** the pictures of VR were saved anew. A build with the old colors fails 12 of 486 checks. The desktop pictures didn't change.

### VR: both eyes at once (multiview)

Every draw was recorded twice, once per eye. Now sky, world, bloom, tonemapping and UI are drawn once into images with two layers, through Vulkan multiview. The bundled `naga` translates WGSL's `view_index` without changes.

- **Images:** OpenXR gives one swapchain with two layers instead of two swapchains. The HDR, depth and bloom images also have two layers.
- **Uniforms:** a field marked `per_eye` in the `.shadercfg` is an array of two in VR. The desktop, phones and WebGPU get the same shaders and sizes as before.
- **Culling runs once.** On the CPU and for GPU culling, both eyes share one set of planes that keeps everything one of them sees. For eyes that look in the same direction it is exact. For eyes turned outwards it is up to 1.45 times as wide as needed, but nothing is ever missed.
- **Hi-Z** has one depth pyramid per eye. An object is hidden only if it is hidden for both.
- **GPU times** come from one set of timestamps per frame, which covers both eyes.

Quest 3S, both eyes, 1,800 frames, `--es ui none`, lying on a table, CPU culling, old and new builds from the same commit in turn, two runs each. GPU world times are from the last frame, so they vary more than p50:

| Test | Frame p50 before (ms) | Now (ms) | GPU world before / now (ms) |
| --- | ---: | ---: | ---: |
| Sponza, multi-draw | 19.6, 19.7 | 19.0, 19.1 | 17.8, 17.3 / 16.8, 16.4 |
| Sponza, single draws | 18.6, 18.7 | 17.9, 17.9 | 17.1, 17.1 / 16.2, 15.7 |
| One moving object, multi-draw | 22.6, 22.3 | 21.6, 21.6 | 18.2, 17.8 / 17.1, 17.4 |
| One moving object, single draws | 21.1, 21.1 | 20.4, 20.4 | 16.4, 16.3 / 15.9, 15.8 |
| 100 characters, multi-draw | 13.8, 13.8 | 13.8, 13.8 | 9.2, 9.5 / 8.2, 8.6 |
| 100 characters, single draws | 13.9, 13.8 | 13.9, 13.8 | 8.8, 8.8 / 8.6, 8.5 |

- **It saves 3 to 4% of the frame.** The Quest is limited by its pixel shader, and multiview doesn't save pixels. It saves vertices, draws (Sponza: 91 instead of 179 single draws) and passes (4 instead of 8).
- **CPU:** recording the views took 0.3–0.6 instead of 0.6–0.8 ms in Sponza, and 1.0 instead of 1.1–1.4 ms with single draws and a moving object. The rest of the CPU time is waiting for the GPU.
- **100 characters** already run at the headset's 72 FPS, so only GPU times can show a difference there.
- **The numbers before are lower than in the last table** (19.6 instead of about 21 ms). The headset was put down again, so it looked elsewhere. Only compare runs of the same table.
- **Single draws** are still about 1.1 ms faster than multi-draw.

**The beam that was missing in the right eye.** At first the shader turned a controller's beam towards each eye. On an RTX 3070 it then vanished for the right eye, only without Hi-Z. The shader got a length near 0 where the CPU got 0.379 from the same values, so it is probably the driver, but that isn't proven. Now the CPU turns the beam to the middle between the eyes, which looks the same (at most 4 of 255 levels different).

**Picture tests:** neither the desktop's nor the VR pictures changed. Builds that use the first eye's view, or the first layer, for both eyes fail in `vr/inside-*_right`.

### Single draws on the Quest

While the CPU culls, the automatic mode now uses single draws in headsets with an Adreno GPU, because multi-draw's pixel shader is slower there (see "Why multi-draw is slower on the Quest" above). GPU culling still uses multi-draw, from 1,000 geometries as before. If culling is chosen by hand, multi-draw stays as the setting says. The backend reports the preference (`RHI_CAPABILITIES.prefers_single_draws`), and `renderer_graphics_settings_multi_draw()` decides.

Quest 3S, measured like the table above, CPU culling, the build with multiview:

| Test | Multi-draw, frame p50 (ms) | Single draws (ms) | Single draws recorded for the world |
| --- | ---: | ---: | ---: |
| Sponza | 19.0, 19.1 | 17.9, 17.9 | 88 |
| 500 boxes | 28.1, 28.1, 28.5 | 24.1, 24.0 | 133 |
| 900 boxes | 29.7, 29.9, 30.0 | 25.0, 25.0 | about 243 |

- **More draws don't take the advantage away:** recording about 243 of them costs the CPU about 0.2 ms more than multi-draw (`views` 0.46 instead of 0.21 ms).
- **Not measured:** more than 1,000 geometries, and the automatic mode itself on the headset. The numbers are from `--no-mdi`.

### From which size the Quest culls on the GPU

The automatic mode changed to GPU culling + Hi-Z with multi-draw from 1,000 geometries. That was measured when the CPU's way used multi-draw, too. With single draws the CPU's way got faster, so the Quest now has a limit of its own: GPU culling above 2,000 geometries (`RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES_SINGLE_DRAWS`). Phones and PCs keep 1,000.

Quest 3S, frame p50 in ms, 1,800 frames, without the UI, two runs each in turns:

| Test | GPU + Hi-Z, multi-draw | CPU, single draws |
| --- | ---: | ---: |
| 1,000 boxes | 28.6, 28.6 | **26.4, 26.4** |
| 2,000 boxes | 31.8, 31.5 | **28.9, 28.9** |
| 3,000 boxes | **27.9, 27.8** | 29.9, 30.0 |
| 4,000 boxes | **29.3, 29.4** | 32.3, 32.3 |

- **The automatic mode does what the unit tests say:** the `[PERF]` line has `cull=cpu mdi=0` in Sponza and had `cull=gpu mdi=1` with 1,000 boxes.
- **3,000 boxes are faster than 2,000 on the GPU** because more of them hide each other, so the exact limit depends on the scene. 2,000 is the largest size measured where single draws win.

**The phone before and after multiview** (3dd049f and ad9bd5f, Mali-G610, Sponza, 1,200 frames, without the UI, two runs each): 23.0 and 22.9 ms before, 22.6 and 22.8 ms after. It isn't slower, and the pictures are practically the same (52.8 dB). Recording the views took 1.6 instead of 0.5–0.7 ms of CPU time in the last frame, which the frame time doesn't show. Why is unknown.

### Picking without waiting

Each time the pointer moved, the CPU waited until the GPU had finished everything (`vkQueueWaitIdle`, on WebGPU a blocking poll). Now the frame that draws the pick image also copies the pixel, and a later frame reads it: `texture_read_pixel_begin` and `texture_read_pixel_poll` instead of `texture_read_pixel`. Only one pixel is on its way at a time. If the pointer moves on in the meantime, it is looked at after that. Vulkan asks the frame's fence, WebGPU maps the buffer asynchronously.

- **Measured** with a pointer that moves in every frame (RTX 3070, Sponza, 1280×720, 1,500 frames, two runs each). CPU time for the views, in the last frame: 0.21 and 0.29 ms before, 0.05 and 0.07 ms now on Vulkan; 0.39 and 0.39 before, 0.19 and 0.21 ms now on WebGPU. Frame p50: 1.35 and 1.81 before, 1.28 and 1.76 ms now on Vulkan; 2.08 and 2.11 before, 2.00 and 1.98 ms now on WebGPU. Not measured on the phone.
- **For the editor:** `render_view_pick_viewport_set` says in which part of the window the world is shown. Beside it, nothing is under the pointer.
- **A rebuild of the renderer forgot where the pointer was.** The pick view is created again and now starts with its last place.
- **The picture tests check it** in all four desktop modes: the building, the sky, both in a small picture, beside it, and a pixel that is on its way while the renderer is rebuilt. The answer came after 2 frames. A backend swap with a pixel on its way takes the same path but isn't tested.
- **Fix in the picture tests:** a rebuild restarts the count of frames, so the "rebuilt" pictures were taken without waiting for 8 frames.

### Less detail at the edge of view in VR

The Quest's runtime says with a small picture (a density map, 53×55 for both eyes) how much detail each part of the eyes needs (`XR_FB_foveation`, `XR_FB_foveation_vulkan`). The sky and world pass now uses it with `VK_EXT_fragment_density_map`, although it draws into our own HDR image and not into the headset's: the Quest's driver allows that for normal images. So bloom, tonemapping and everything else read the image as before. `RENDERER_GRAPHICS_SETTINGS.xr_foveation` sets the strength (0 off, 1 low, 2 medium, 3 high), the graphics settings show it in VR, and `foveation=` is in the `[PERF]` line. Headsets without support draw as before, and the setting says so.

Quest 3S, frame p50 in ms, 1,800 frames, without the UI unless it says so, two runs each in turns. The headset can't show more than 72 pictures per second, so 13.9 ms is the lowest possible:

| Test | Main before | Off | Low | Medium | High |
| --- | ---: | ---: | ---: | ---: | ---: |
| Sponza | 19.2, 19.3 | 19.4, 19.4 | 16.3, 16.2 | 14.0, 14.1 | 13.9, 13.9 |
| World only, on the GPU | 17.5, 17.0 | 17.1, 17.5 | 14.4, 14.4 | 12.2, 12.2 | 11.5, 11.4 |
| One moving object | | 22.3, 22.0 | | 16.4, 16.4 | 15.4, 15.5 |
| 900 boxes | 24.9, 24.9 | 24.9, 25.1 | | 16.3, 16.4 | 16.3, 16.3 |
| 3,000 boxes, GPU culling | | 27.9, 27.8 | | | 20.4 |
| Sponza with a panel (one run) | 19.9 | 19.9 | | | 13.8 |

- **Off costs nothing** beyond what two runs differ by, and the pictures look the same as before.
- **How it looks:** in screenshots of the headset, the middle and a panel's text stay sharp in all strengths. From medium on, edges near the border of the view are jagged.
- **Medium is the default,** chosen after trying the strengths in the headset. Measurements above and in later sections are without it, unless they say so.
- **Not used for tonemapping and the UI:** they take about 1.5 ms, and text has to stay sharp.
- **Checked on the headset:** two rebuilds of the renderer with medium, and `--vulkan-legacy`, which goes on without it.

### 256 point lights

Each pixel calculated all point lights, at most 10. Now what is seen is divided into 16×9 tiles and 24 slices in depth, which get thicker with the distance (`light_grid.h`). The CPU lists the lights that reach each of these cells once per frame, and a pixel only calculates those of its cell. The lights, cells and lists are in one storage buffer, which all three ways of drawing the world share, and no longer in the uniforms of every material. In VR one grid covers what both eyes see.

- **Range:** a light fades to nothing at its `range`, which is new and optional (`RENDER_POINT_LIGHT_DESC`, `range=` in scene files). Without one it reaches to where it has 0.25% of a brightness of 1, so the saved pictures didn't change. For many lights, set a smaller range.
- **Too many lights in one place:** the lists have space for 65,536 entries. If that isn't enough, full cells leave out lights, with a warning.
- **Up to 4 lights** are calculated without looking up a cell. The lookup made Sponza with its 3 lights 0.6 ms slower on the phone.
- **How exact:** a cell lists about 3 times the lights that reach a place in it. The others only cost a comparison of distances. Filling the grid takes 0.1 ms for 256 lights on the PC's CPU. Unit tests check that no light is ever missing, for normal cameras, orthographic ones and both eyes.

Sponza with its 3 lights, and with `--lights=13` and `253` added (range 8), frame p50 in ms without the UI, two runs each in turns, 1,800 frames on the PC (RTX 3070) and 1,200 on the phone (Mali-G610):

| Test | Before, 3 lights | 3 lights | 16 lights | 256 lights |
| --- | ---: | ---: | ---: | ---: |
| PC, Vulkan | 1.70, 1.69 | 1.68, 1.72 | 1.72, 1.75 | 2.14, 2.21 |
| PC, WebGPU | 2.07, 2.11 | 2.06, 2.05 | 2.13, 2.15 | 2.62, 2.58 |
| Phone, Vulkan | 22.8, 22.9, 23.0 | 23.0, 22.9, 22.5 | 24.0, 23.8 | 34.5, 34.4 |
| Phone, WebGPU (1 run) | | 23.0 | | 37.9 |
| Quest 3S, Vulkan | | 19.8, 19.8 | | 31.4, 31.4 |

- **On the PC,** 256 lights take 0.17 ms more of the GPU (world 0.59 instead of 0.42 ms). The rest is the CPU, which moves the lights and fills the grid.
- **On the phone,** cells that follow the lights' round shape save 0.6 ms with 256 lights compared to boxes. Reading only a light's position before leaving it out helps too.
- **Sponza's 3 lights alone take 5.4 ms on the phone.** They have no range and reach through the whole building.

### The sky's baked light is kept

Rebuilding or swapping the renderer baked the light of the same sky again, and read its six images a second time for that. Now `ibl_baker.c` keeps the pixels of the last sky and of the BRDF table, 47 KB together, and only uploads them again. If a sky's images change while the program runs, their light is only baked again after a restart, or after another sky.

- **PC:** 0.65 s less for each rebuild or swap (2.5 s in a Debug build). The first start takes as long as before.
- **Quest:** baking took about 13 of 34 s there in a Debug build. Not measured again, because it was locked.
- **Checked:** the log says once that it bakes, over two rebuilds and two swaps, and the pictures are the same.

### Positions-only vertices for shadows: measured, not built

The shadow pass reads 60-byte vertices and needs only the 12 bytes of the position. A throwaway build gave it a buffer with nothing but the positions. Sponza with `--moving-object`, multi-draw, 2 cascades per frame, average GPU time of the shadows in ms:

| | 60-byte vertices | Positions only |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop) | 0.21, 0.21 | 0.21, 0.21 |
| Phone (Mali-G610) | 5.6, 5.9, 6.1, 6.0 | 5.5, 5.4, 5.2 |

- **Not worth it:** 0.5 ms of a 28.5 ms frame on the phone, and only while something moves. It would take 24 MB more memory, and every way of drawing shadows and of bending skinned meshes would have to keep the second buffer up to date.
- **Fewer triangles** in distant cascades would save more (simpler meshes in the [roadmap](roadmap-renderer.md)).
- Not measured on the Quest, which was locked.

### Debug lines

`debug_lines.h` draws lines, boxes, circles, spheres, arrows, axes and grids in the world, for tools and to see what code does. Whoever wants to see them adds them again in every update. They go into a fixed list of 16,384 lines, so nothing is allocated.

- **How:** the GPU gets the list once per frame and draws each line as a thin rectangle, with a width in pixels and smooth edges, in one draw for all of them. This happens in the UI pass, after tonemapping, so their colours are exactly as given.
- **Hidden by the world or not:** the shader reads the world's depth buffer, as UI panels in the world do, and both now share the code for it (`render_view_ui_depth.h`). Lines with `overlay` skip that and show over everything.
- **UI panels are always in front of lines,** also when a line is nearer.
- **A bug found on the way:** WebGPU could go on reading a depth buffer that no longer existed after a resize, if the new one had the same size and address. This could also hit UI panels. Now the backends count the depth buffers they create.

Sponza with `--debug-lines` (266 lines), frame p50 in ms, runs in turns, 1,800 frames on the PC and 1,200 on the phone:

| | Without | With lines |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop), Vulkan | 1.68, 1.69 | 1.65, 1.70 |
| PC, WebGPU (1 run) | 2.08 | 2.10 |
| Phone (Mali-G610), Vulkan | 22.95, 22.89, 22.92 | 22.80, 22.86, 22.89 |

- **Checked:** the picture tests have a new change, `lines-shown`, which stays through a resize and a rebuild. All modes agree, also both eyes in VR. In a headless browser the shader is created without errors.
- **Not measured on the Quest,** which was locked, nor with thousands of lines.

### Vertex and index buffers that grow

All geometries share one vertex and one index buffer. They had fixed sizes, 120 and 8 MB (60 and 8 MB on the web), and a scene that needed more didn't load completely. Now they start with 3.75 and 0.5 MB and double when they are full. What is in them stays at the same place, so nothing else has to know. The limit is the largest buffer a shader of this GPU can read (`max_storage_buffer_size`), because skinning writes into the vertex buffer. Above it, a geometry isn't created, with an error.

- **Memory:** Sponza needs 15 and 8 MB. On the phone, Android reports 99 and 92 MB less GPU memory for the app (2,004 to 1,905 MB in the first of two runs).
- **Speed:** loading and frame times are the same on the PC (Vulkan and WebGPU, also with 4,000 meshes) and the phone (22.35, 22.92 before, 22.76, 22.84 ms after).
- **Growing waits for the GPU** and copies the buffer, so only create geometry between frames, as the engine does.
- **Bugs fixed in the old, unused code for it:** WebGPU lost what was in the buffer unless a frame was being drawn, and if there wasn't enough memory, the list of free places was already larger than the buffer.
- **Checked:** Sponza makes the buffers grow several times, so the picture tests always cover it. The browser grows them without errors.
- **Picture tests with `--characters=9`** stopped when the camera was to move, because nothing moves there any more that would need new shadows. Now they run to the end, and only the expected comparisons fail.
- **Not measured on the Quest,** which was locked.

### 4,000 meshes on the phone: WebGPU against Vulkan

WebGPU used to be ahead here (43.5 against 46 ms, before the swapchain fix). Measured again on the Mali-G610, frame p50 in ms, two runs each of 900 frames:

| Culling | Vulkan | WebGPU |
| --- | ---: | ---: |
| Automatic | 47.3, 47.0 (GPU + Hi-Z) | 60.5, 60.2 (CPU) |
| CPU | 66.9, 66.9 | see automatic |
| GPU + Hi-Z | see automatic | 47.0, 46.6 |

With the same culling they are about equal, or WebGPU is a little faster. The automatic mode is wrong for WebGPU here, but right on the PC, where CPU culling took 6.58 against 10.55 ms.

### Compressed textures

*Since then the asset cooker makes the compressed textures, and the tool, its option and its cache named here are gone ([history](assets-history.md#step-3-part-2-cooked-textures-memory-footprints-and-builds-without-importers-2026-12-26)).*

The GPU reads the textures of materials compressed: BC7 on PCs, ASTC 4x4 on phones and headsets, 1 byte per pixel instead of 4. The encoder is our own (`texture_compress.c`, about 640 lines) and only runs at import. An image is compressed when it is first loaded and then kept in `.ywmaa/cache/textures`, with a hash of the image, so a changed one is compressed again. Android apps bring their textures along already compressed (`engine/tools/texture_tool.c` runs during the build, `-Dcompress-textures=false` turns it off).

Sponza with everything else in the scene, 1,800 frames, two runs each in turns:

| | Uncompressed | Compressed |
| --- | ---: | ---: |
| Texture memory (96 MiB of it is the sky, which stays uncompressed) | 1,090 MiB | 344 MiB |
| PC (RTX 3070 Laptop), loading textures | 1.12, 1.15 s | 0.35, 0.37 s |
| PC, Vulkan: world pass on the GPU | 0.420, 0.417 ms | 0.377, 0.379 ms |
| PC, Vulkan: frame p50 | 1.70, 1.70 ms | 1.65, 1.64 ms |
| PC, WebGPU (one run): world pass on the GPU | 0.406 ms | 0.370 ms |
| Phone, loading textures | 2.48, 2.65 s | 0.66, 0.65 s |
| Phone, frame p50 | 23.4, 23.3 ms | 23.0, 22.8 ms |
| Quest 3S, loading textures | 2.06, 2.01 s | 0.76, 0.89 s |
| Quest 3S, frame p50 | 20.7, 20.7 ms | 19.9, 19.8 ms |

- **The first time takes longer** if nothing was compressed before: 4.6 s on the PC and 36 s on the phone. That is why Android apps bring them along.
- **Quality:** on 58 of our textures 45.5 dB for BC7 (`bc7enc` 45.3 dB) and 48.1 dB for ASTC (`astcenc -fast` 51.1 dB). Pictures of Sponza differ from uncompressed ones by 45 to 55 dB, and the picture tests pass with the saved pictures. Opaque pixels may get an alpha of 254 of 255 in BC7.
- **What stays uncompressed:** the sky, pictures of the UI, sizes that aren't a multiple of 4, GPUs without the formats, and the web, where a browser would have to compress again on every visit.
- **The app gets bigger,** from 276 to 433 MB for the testbed, because the images are still in it.
- **Android always takes ASTC if the GPU has it.** The Quest also reads BC7 and took that at first, so it ignored the ASTC files in the app and spent 21 s compressing on its first start.

### Anti-aliasing (FXAA)

`RENDERER_GRAPHICS_SETTINGS.antialiasing` (0 off, 1 FXAA), in the graphics settings, `--fxaa`, and off by default. It runs inside the tonemapping shader: a pass of its own would have to store the tonemapped picture and separate tonemapping from the UI, which share a pass. So it reads the HDR picture and tonemaps the pixels it compares. The UI and panels in the world are drawn afterwards and stay sharp.

Sponza, Vulkan, 1,800 frames, in ms. "Bloom and tonemapping" on the GPU includes FXAA:

| | Off | FXAA |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop), bloom and tonemapping | 0.05 | 0.13 |
| PC, frame p50 | 1.70 | 1.79 |
| Phone (Mali-G610, 2712×1220), bloom and tonemapping | 2.2 | 8.2 |
| Phone, frame p50 | 23.0 | 30.1 |
| Quest 3S (both eyes), bloom and tonemapping | 1.7 | 5.1 |
| Quest 3S, frame p50 | 19.3, 19.6 | 23.0, 22.8 |

- **Why it is slow on the phone:** the view is full of cloth close by, whose weave counts as edges: 40% of the pixels. Finding edges takes 1.5 ms, and following them the rest. At this pixel size the phone hardly needs it.
- **First try:** comparing all of the color with one read per neighbor cost 23 ms on the phone and 0.24 ms on the PC, with the same picture. Now it compares only green, reads four pixels at once (`textureGather`), and follows edges with one read per step.

### Ambient occlusion

`RENDERER_GRAPHICS_SETTINGS.ambient_occlusion_enabled`, in the graphics settings, `--ao`, and off by default. It darkens corners and gaps, which light from all around reaches less (`ambient_occlusion.c`). Two passes at half size: the first one searches the world's depth buffer in 2 directions with 4 steps to each side, up to 0.75 units away (GTAO), the second one averages 4×4 pixels, but not across edges. Tonemapping multiplies the picture by the result, before it adds the bloom. In VR both eyes are drawn at once.

- **When off,** no images are created, the world's depth isn't stored, and the pictures and times are as before.
- **It darkens all light,** also the sun's and that of glowing surfaces, not only light from all around as it should. The world shader adds these up in one pass, so tonemapping can't tell them apart.
- **Half size shows** as a darker or lighter edge of at most a pixel around some objects.
- **With foveation in VR,** the edge of the view has blocks of pixels with the same depth. They looked like steps that darkened each other, so surfaces there became much too dark. Now the shader finds the size of the blocks and measures from the middle of one to the middle of another, only while foveation is on. With high foveation, a frame of Sponza takes 17.9 ms on the Quest, 17.6 before the fix and 13.9 without ambient occlusion (one run each).

Sponza, frame p50 in ms, 1,800 frames on the PC (RTX 3070 Laptop) and 1,200 on the phone (Mali-G610). "Post" is the GPU time of ambient occlusion, bloom and tonemapping:

| | Before | Off | On | Post, off | Post, on |
| --- | ---: | ---: | ---: | ---: | ---: |
| PC, Vulkan | 1.71, 1.67 | 1.67, 1.69 | 1.79, 1.82 | 0.05 | 0.15 |
| PC, WebGPU | | 2.07, 2.13 | 2.04, 2.03 | 0.05 | 0.14 |
| Phone, Vulkan | 22.4, 22.9, 23.0, 22.8 | 23.0, 22.8, 22.8, 22.9 | 27.7, 27.9, 27.9, 27.9 | 1.9 | 6.7 |
| Quest 3S, Vulkan (both eyes) | | 20.0, 19.9 | 24.1, 23.9 | 2.1 | 5.5 |

### One buffer for the values of materials

Step 1 of the [materials proposal](materials-proposal.md#steps), with only the built-in material. The color and shininess of all materials are in one buffer of 256 KiB (`material_buffer.h`), directly followed by the numbers of the material's textures: 32 bytes per material. An object of a multi-draw only stores the number of its material, so it takes 80 bytes instead of 96. `material_system_value_set()` changes a value while the game runs. The CPU's copy remembers when each 16 bytes changed, so only those are uploaded, once to the copy of each swapchain image.

**Only multi-draw reads that buffer.** The first version used it everywhere, and the Quest, which draws one by one, became slower. Now single draws and WebGPU get the same 32 bytes as a uniform buffer per material. The sun's light is no longer repeated for every material on any path.

Sponza, frame p50 in ms, 1,800 frames, without the UI, old and new in turns:

| | Before | Storage buffer everywhere | Uniforms for single draws and WebGPU |
| --- | ---: | ---: | ---: |
| PC (RTX 3070 Laptop), multi-draw | 1.67, 1.68, 1.67 | 1.64, 1.69, 1.68 | 1.65, 1.68, 1.97 \* |
| PC, single draws | 1.68, 1.66, 1.68 | 1.68, 1.67, 1.67 | 1.65, 1.69, 1.65 |
| PC, WebGPU | 2.11, 2.06, 2.07 | 2.03, 2.08, 2.07 | 2.10, 2.07, 2.00 |
| Quest 3S, medium foveation | 14.55, 14.53, 14.58 | 15.90, 15.88, 15.93 | 14.63, 14.66, 14.66 |
| Quest 3S, no foveation | 19.50, 19.48, 19.51 | 21.69, 21.67, 21.61 | 19.54, 19.52, 19.59 |

\* Another program was busy during this run. The GPU took as long as in the others (0.43 ms).

- **The phone (Mali-G610) isn't slower either,** measured later with 1,200 frames. Before and after: multi-draw, which reads the new buffer, 22.69, 22.65 and 22.48, 22.54; single draws 21.79, 21.88 and 21.73, 21.62; WebGPU 22.95, 22.74 and 22.83, 23.06.
- **The picture tests change a material's color** while the scene is drawn (`material-changed`), in all five modes. The first frame after it has to show the new color.
- **Bugfix:** every Debug build stopped at start, because the job system's state needs an address that is a multiple of 64. All systems get one now (`systems_manager.c`).

### Fuller materials

Step 2 of the [materials proposal](materials-proposal.md#steps). A material has the values and textures of glTF: color, metallic, roughness, normal, occlusion and emissive, with a strength above 1 for things that glow. It is opaque, cutout or blend, and shows one or both sides. All of it is read from the file instead of guessed.

- **Values:** 64 bytes, followed by the numbers of 5 textures (`MATERIAL_BUILTIN_VALUES` in `material_system.c`). As before, multi-draw reads them from the storage buffer, single draws and WebGPU as a uniform per material. Emissive and a separate occlusion texture are only read by materials that have them.
- **`.y_material` has a new form,** described in `material_loader.h`. The old one is no longer read, and the five files in the repository are converted. Models that were imported before are imported again by themselves (`.y_mesh` versions 4 and 5).
- **OBJ files** have specular maps, whose bright places are smooth. `roughness_range = [1.0, 0.25]` says so in the material, where the shader used to guess by the color of each pixel.
- **Cutout and both sides are variants of the world shader** (`CUTOUT`, `DOUBLE_SIDED`), made when the first material needs them. Multi-draw makes one call per variant that is in use. GPU culling writes one list of draws with its own counter for each: 4 for the camera, 2 per shadow cascade.
- **Shadows:** casters with holes have a list and a pixel shader of their own. All others are drawn without one, as before. Changing `alpha_cutoff` or the color's alpha draws the shadows again.

**What changed in the pictures:**
- The roof, curtains and plants of Sponza lost a shine and white sparkles. Black places in their specular maps were read as roughness 0.41 instead of 1, and colored maps as metal.
- The duck has a stronger yellow: its file says fully rough.
- The goggles of the flight helmet are opaque, as their file says. The alpha channel of the texture used to decide.

**Checked with Khronos' sample models** on Vulkan (multi-draw, legacy, single draws), WebGPU and in VR, and all five draw the same: MetalRoughSpheres with and without textures, AlphaBlendModeTest, NormalTangentTest, EmissiveStrengthTest, DamagedHelmet, BoomBox, TwoSidedPlane, and the Compare models for roughness, metallic, occlusion, emissive strength and alpha coverage. The importer ignores where a glTF file places its parts, so that was applied to the files beforehand.

**The picture tests have a shining box with holes** (`holes-added`, `holes-filled`, `holes-removed`). Its inside is seen through them, and its shadow has to change with `alpha_cutoff`.

Sponza, frame p50 in ms, 1,800 frames, without the UI, old and new in turns. It is still a single multi-draw call.

| | Before | Fuller materials |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop), multi-draw | 1.66, 1.69, 1.67 | 1.65, 1.64, 1.65 |
| PC, single draws | 1.67, 1.67, 1.65 | 1.66, 1.63, 1.65 |
| PC, WebGPU | 1.98, 2.07, 2.02 | 2.05, 2.00, 2.04 |
| Quest 3S, medium foveation | 14.36, 14.37 | 14.21, 14.25 |
| Quest 3S, no foveation | 19.29, 19.45 | 18.78, 18.91 |
| Phone (Mali-G610), multi-draw \* | 22.50, 22.45 | 22.08, 22.25 |
| Phone, single draws \* | 21.96, 21.64 | 21.13, 21.08 |
| Phone, WebGPU \* | 23.07, 22.81 | 22.94, 22.67 |

\* 1,200 frames

- **Materials that don't glow skip all of the emissive calculation,** and draws without multi-draw skip the texture derivatives that only multi-draw needs. The first version always did both, and one of its three rounds on the Quest was 0.3 to 0.4 ms slower than the old version.
- **Bugfix:** parts of a model without a material showed a blue checkerboard with multi-draw and white otherwise. Now they are white everywhere.

### Cameras that draw into textures

What a camera sees can be a texture that the UI shows: the editor's viewport, a mirror, a preview ([camera_texture.h](../engine/src/renderer/camera_texture.h)). There can be any number of them, each with its own camera, scene and size.

- **One is drawn per frame, in turn,** and only if it is shown and something in it changed. The others keep their last picture. Shadows, culling lists and the HDR images exist once and are shared, which is why it is one. How to draw several is [a step in the roadmap](roadmap-renderer.md#11-several-camera-textures-per-frame), and the API stays the same.
- **A frame shows a world in the window or draws a camera texture, not both.** A game whose window shows its world keeps the last pictures of its camera textures.
- **While its place changes size,** the camera sees the new shape at once, and the picture gets its new number of pixels once the size has stayed the same for a few frames. Old images are destroyed when no frame uses them anymore, so nothing waits (0 calls to `vkDeviceWaitIdle` and `vkQueueWaitIdle` while resizing, `texture_retire`, `render_target_retire`).
- **The texture has the window's format** and is written by the same tonemapping pass, so colors are the same as in a window.
- **Picking in it** uses `render_view_pick_request`, which answers for the scene and camera of that texture. The web can't read pixels back, so there the nearest box under the pointer is the answer.

**Known limits:**
- Lights belong to all scenes together. A texture can bring one of its own (`has_own_light`), as the ball of the editor's materials does.
- Not in VR.
- Up to 4 sets of images for different sizes stay allocated.

Checks and numbers: [editor history](editor-history.md#3d-viewport-picking-and-gizmos-2026-12-26).

### Custom fragment()

Step 3 of the [materials proposal](materials-proposal.md#steps). An author writes a `.y_shader.wgsl` file with values, textures and `fragment()`, and a `.y_material` names it. `material_shader.h` has the rules, `assets/shaders/pictures.y_shader.wgsl` is an example, and the built-in material is such a file too.

- **The engine writes the rest** (`material_shader.c`): the function that reads the values, one `sample_<name>()` per texture and the call of `fragment()`, into the world shader and into the shadow pass for materials with holes. Multi-draw reads the values from the storage buffer, single draws and WebGPU from a uniform buffer, as before.
- **One group per shader and variant** in multi-draw, each with its own list and counter from GPU culling: up to 16 for the camera and 4 per shadow cascade. Sponza is still a single call.
- **Missing or broken shaders** are drawn with a plain fallback material, and the log names the author's file and line, on Vulkan and WebGPU. A version that worked stays in use until a new one does.
- **Reading a changed file again while the game runs** works on Linux and Windows, which was planned for step 5.
- **The web doesn't stop** while pipelines are made: they are created in the background, and the material looks plain until they are ready. Checked in Brave with a custom and a broken shader.
- **The picture tests have four new changes** (`shader-added`, `shader-changed`, `shader-wrong`, `shader-removed`), with cutout, both sides and shadows, in all five modes. All older pictures stayed the same: exactly in VR, and elsewhere with single pixels that differ by 1 of 255.
- **With the Render Thread,** the main thread makes and replaces shaders (`material_system_update()`), and waits for the Render Thread only when there is something to do. The time and what to draw with are part of each frame's copy.
- **An author's struct is never the type of a buffer.** `naga` gives its arrays a buffer's layout everywhere, also in local variables, which the validation layer rejects. So single draws read plain numbers and put the struct together, as multi-draw does.
- **The first version was slower on the phone and the Quest,** by 0.1 to 0.5 ms per frame. Three changes together, not measured one by one, removed most or all of it: flags are read from the uniform where they are used instead of from a copy, `branch_dx()` and `branch_dy()` only calculate derivatives with multi-draw, and `normal_direction_from_map()` leaves the normalizing to the engine, so it happens once. Authors can use them too, as `builtin.y_shader.wgsl` does.
- **Bugfix:** every load of a `.shadercfg` leaked three small arrays.
- **Bugfix:** on Linux, a file that was saved twice in a second was only noticed once.
- **Bugfix:** the testbed loaded its game library again when any watched file changed, not only the library (`testbed/src/entry.c`).

Sponza, frame p50 in ms, 1,800 frames, without the UI, old and new in turns:

| | Before | Custom fragment() |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop), multi-draw | 1.60, 1.61, 1.62 | 1.61, 1.62, 1.62 |
| PC, single draws | 1.60, 1.61, 1.60, 1.63, 1.61, 1.63 | 1.65, 1.86 \*, 1.62, 1.60, 1.62, 1.64 |
| PC, WebGPU | 1.97, 1.93, 1.97, 1.87, 2.00, 1.97 | 1.99, 1.97, 1.97, 1.99, 2.03, 1.97 |
| Phone (Mali-G610), multi-draw | 22.27, 22.05, 22.59, 22.15 | 22.32, 22.29, 22.28, 22.40 |
| Phone, single draws | 21.28, 21.21, 21.58, 21.32 | 21.70, 21.44, 21.62, 21.62 |
| Phone, WebGPU | 22.84, 22.63, 22.72, 22.77 | 22.80, 22.77, 22.80, 22.63 |
| Quest 3S, medium foveation | 14.16, 14.23, 13.82, 13.89, 14.62, 14.67 | 14.30, 14.32, 13.93, 14.20, 14.59, 14.64 |
| Quest 3S, without foveation | 18.78, 18.77, 18.59, 18.57 | 18.76, 18.77, 18.61, 18.56 |

\* Another program was busy during this run. The GPU took as long as in the others (0.42 ms).

The phone drew 1,200 frames per run. Single draws on the phone (it uses multi-draw by default) are about 0.2 ms slower, 1%. With foveation, the Quest was 0.1 to 0.3 ms slower in the first four rounds and equal in the last two, which had the final version on a newer main. A trial that prepared the normal and the view direction later wasn't faster, so it was left out.

**When the renderer is rebuilt on Android** (Home, then back), Sponza is there again after 1.6 instead of 1.2 seconds. Pipelines are now made while loading, not when the first object that needs them comes into view, which used to stop the picture for about 0.2 seconds.

### Loading and unloading while textures load (2026-12-26)

Loading and unloading Sponza every 20 frames, while its textures were still loading, crashed after a few rounds on Vulkan and WebGPU. There were three mistakes:

- **A new image looked like a destroyed one.** Descriptor sets and bind groups were kept as long as the ID and generation of a texture were the same, but both start again when a texture is loaded again in the same place, so a set could point to an image that was gone. Now each image has a number that never comes again (`serial` in `VULKAN_IMAGE` and `WEBGPU_IMAGE`), and only that is compared.
- **The texture list of multi-draw only grew.** After enough reloads its 2,048 places would have been used up, and all new textures drawn as the default one. A destroyed image now frees its places.
- **WebGPU (native):** `wgpu-native` refuses a submit when a texture was destroyed whose upload is still waiting. The uploads are now sent off first.

Checked with a temporary switch that loads and unloads the scene every 7, 13 or 20 frames: 20 to 80 rounds in 45 seconds each, without errors, on Vulkan (multi-draw, `--no-mdi`, `--vulkan-legacy`) and WebGPU, most of them in Debug with validation. All pictures stayed the same.

### light() and ambient()

Step 4 of the [materials proposal](materials-proposal.md#steps). A material's shader decides how light looks on it. An author picks a ready-made look with `// @light toon` in the shader or `light = "toon"` in the `.y_material`, or writes an own `light()` and `ambient()`. `material_shader.h` has the rules, and `assets/shaders/look_own.y_shader.wgsl` is an example.

- **The four looks are files:** `light_pbr.wgsl` (realistic, the default), `light_toon.wgsl`, `light_blinn_phong.wgsl` and `light_unlit.wgsl` in `assets/shaders/`. An own `light()` can call them, for example `ambient_toon()`.
- **`light()` runs once per light** and gets its direction, color, shadow and fade; `ambient()` runs once and gets the light of the sky, the reflection and the occlusion. So shadows, the sky, ambient occlusion and all 256 lights work with every look.
- **Both may take the material's values as a third parameter.** Without it, they only see the surface.
- **The key in the material goes before `// @light`,** so one shader can be used with several looks. A `light()` in the shader itself always stays. Each pair of shader and look has its own pipelines, and a changed file is read again for all of them.
- **A look without `light()`,** such as unlit, skips lights and shadows completely.
- **Removed:** `pbr_enabled` and its switch in the testbed. Its Blinn-Phong is now the look `blinn_phong`, calculated with linear colors and lit by the sky, so it looks a bit different than before.
- **`light` can't be the name of a material's value anymore,** because it is now a key.
- **To look at it:** `--look-demo` in the testbed shows five ducks with the four looks and an own one, on a floor with the shadow of a beam. `--look=toon` draws all of Sponza with one look. On Android they are the extras `look_demo` and `look`.
- **The picture tests have two new changes** (`looks-added`, `looks-removed`), in all five modes, also in VR. All older pictures stayed the same. The demo was also checked in Brave, whose shader compiler is stricter than `naga`.

Sponza, frame p50 in ms, without the UI, old and new in turns (1,800 frames on the PC and the Quest, 1,200 on the phone):

| | Before | light() and ambient() |
| --- | ---: | ---: |
| PC (RTX 3070 Laptop), multi-draw | 1.63, 1.64, 1.64 | 1.65, 1.65, 1.75 |
| PC, single draws | 1.60, 1.63, 1.61 | 1.64, 1.83 \*, 1.64 |
| PC, WebGPU | 2.01, 3.57 \*, 2.03 | 1.98, 1.98, 3.90 \* |
| Phone (Mali-G610), multi-draw | 22.50, 22.33, 22.41 | 22.40, 22.10, 22.02 |
| Phone, single draws | 21.73, 21.35, 21.65 | 21.66, 21.77, 21.61 |
| Phone, WebGPU | 23.60, 23.66, 23.58, 23.57, 23.46, 23.53, 23.56 | 23.91, 23.97, 23.90, 23.69, 23.67, 23.59, 23.66 |
| Quest 3S, medium foveation | 14.59, 14.63, 14.59 | 13.84, 13.85, 13.86 |
| Quest 3S, without foveation | 19.50, 20.42, 19.44 | 18.66, 18.53, 18.71 |

\* The GPU took as long as in the other runs.

- **The Quest is 5% faster,** with the same picture. Medium foveation now reaches the 72 pictures per second of its screen (13.9 ms), so there it may have more time left than the table shows. Which part of the new shader does it wasn't measured.
- **On the PC and the phone nothing changed that matters.** On the PC the GPU needs 0.37 to 0.39 ms for the world both before and after. WebGPU on the phone is 0.1 to 0.3 ms slower per frame, about 1%, but the GPU isn't.

The same with 256 lights (`--lights=253`), medium foveation on the Quest, two runs each. All of Sponza has the look (`--look`):

| | Before | Realistic | Toon | Blinn-Phong | Unlit |
| --- | ---: | ---: | ---: | ---: | ---: |
| PC, multi-draw, only the world on the GPU | 0.52 | 0.51, 0.50 | 0.42, 0.42 | 0.39, 0.41 | 0.12, 0.12 |
| Phone, multi-draw, frame p50 | 33.7, 33.1 | 32.6, 32.6 | 29.4, 29.5 | 28.2, 28.1 | 15.6, 15.6 |
| Quest 3S, frame p50 | 23.1, 23.1 | 20.6, 20.6 | 20.8, 20.9 | 19.2, 19.2 | 13.8, 13.8 |

Unlit on the Quest waits for the screen; its GPU needs 9 to 10 ms.

### vertex() and kept shaders

Step 5 of the [materials proposal](materials-proposal.md#steps). An author's `vertex()` moves vertices, for wind and waves, and shaders are only made in the first start.

**vertex()**

- **It works in the world,** like `fragment()`, and its result goes to `fragment()`: position, normal, tangent, UV and color. `assets/shaders/flag.y_shader.wgsl` is an example, and `material_shader.h` has the rules.
- **`// @move_max strength * 2` says how far it moves things at most.** The engine makes the box for culling larger by that, and the shader holds each vertex to it, so a wrong number looks wrong but never makes things disappear. A `vertex()` without the line is an error with the author's line, and so is one with other parameters or one that reads a texture.
- **Shadows and picking run the same function,** in shaders of their own per material (`MOVES`). Objects without `vertex()` keep the shaders they had, and stay in one group.
- **Shadows are never late:** a cascade with an object that moves with the time is drawn anew in every frame. If the scene has no such material, this check is one comparison per frame. Without `in.time` in the shader, the shadow is kept like others.
- **8 instead of 4 lists of shadow casters per cascade** when the GPU culls, because shaders with `vertex()` need lists of their own now.
- **The materials' time can be set** (`material_system_fixed_time_set()`), so that pictures of moving things are always the same.
- **To look at it:** `--flag-demo` shows a flag and one with holes in front of a wall. On Android it is the extra `flag_demo`.
- **The picture tests have five new changes,** in all five modes, also in VR: the flags, the same flags a second later, without them, a box that its shader moves 200 m into the view, and the box moved back. The pointer has to find the box where it is seen. All older pictures stayed the same. The flags were also checked in Brave.

**Kept shaders** (`shader_cache.h`, `vulkan_shader_cache.c`)

- **SPIR-V** is in `.ywmaa/cache/shaders`, in files named after a hash of everything it was made of: the text with its `#ifdef`s resolved, entry point, stage, SPIR-V version, bindings, and a hash of the `naga` library that the build puts in. So an old one is never found. The oldest go when there are more than 1,024.
- **Vulkan's pipelines** are in one file per GPU, which only the driver that made it gets back (version and `pipelineCacheUUID`). It is written on another thread 2 seconds after the last new pipeline, and at the end, and only if something changed.
- **Every file has a checksum.** With files cut off, emptied or changed, exactly those were made again, and the start after it was clean.
- **WebGPU has no such cache,** because its interface has nothing a program could keep. Browsers keep shaders themselves.

The start with Sponza on the PC (RTX 3070 Laptop, three runs each, average). The driver's own cache was turned off for the second row (`__GL_SHADER_DISK_CACHE=0`), as in the first start after installing:

| | First frame, empty | First frame, filled | SPIR-V (24 files) | Pipelines (15) |
| --- | ---: | ---: | ---: | ---: |
| With the driver's own cache | 0.56 s | 0.49 s | 27 → 0.7 ms | 30 → 2.8 ms |
| Without it | 0.96 s | 0.50 s | 26 → 0.7 ms | 432 → 2.7 ms |

Sponza on the PC, old and new in turns, without a screen (Xvfb). It limits frames to about 36 per second, so this is the GPU time of the world in ms, averaged over about 256 frames with a temporary change in both versions:

| | Before | vertex() and kept shaders |
| --- | ---: | ---: |
| Multi-draw, 8 runs each | 1.86 | 1.90 |
| Multi-draw, moving camera, 2 runs each | 2.18 | 2.17 |
| Multi-draw, 253 lights, FXAA, ambient occlusion, 3 runs each | 3.01 | 3.04 |
| Single draws, 3 runs each | 1.80 | 1.80 |
| WebGPU, 3 runs each | 1.77 | 1.71 |

- **No difference that matters:** single runs of the same version differ by up to 0.35 ms, more than old and new do.
- **The phone and the Quest** were measured together with step 6, [below](#outlines-and-effects-over-the-whole-picture). Neither got slower.

### Outlines and effects over the whole picture

Step 6 of the [materials proposal](materials-proposal.md#steps) (2026-12-27). What authors write is described there.

**Outlines**

- **The mesh is drawn once more, larger and from behind** (shader variant `OUTLINE`). Only objects with an outline are drawn twice; with multi-draw they are one more call per shader. The width is in meters.
- **Each vertex has a direction for it,** calculated from all triangles that meet at its place, because the normals of a box or a cloth would tear the outline apart at the edges. It is made while a model loads, for all models, so any material can get an outline at any time. Sponza's 224,806 vertices take 80 ms on the PC, 127 ms on the Quest and 535 ms on the phone, spread over the loading threads. Doing that in the asset cooker would save it, but needs a new version of cooked models.
- **It follows `vertex()`, skinning and holes.** Around a hole, the outline's pixels look whether something solid is near. The box for culling grows by `@move_max` and the outline.
- **Limits:** `blend` has none. A sheet without a back needs `double_sided`. In sharp corners it is at most twice as wide.
- **The flag's tangent was wrong** in the example from step 5 and is corrected. Its picture didn't change visibly.

**Effects over the whole picture** (`picture_effects.h`)

- **The order:** world → `light` effects → bloom → tonemapping and FXAA → `display` effects → UI. Within a stage, the component's number decides.
- **The first `display` effect that only needs its own pixel is a part of the tonemapping shader.** The last one is drawn into the window together with the UI, unless it reads the depth. All others need an image, two per stage at most, which are made when they are first used and stay until the renderer ends.
- **Ambient occlusion** is applied before the first `light` effect instead of in tonemapping, so that fog lies over it.
- **The world's depth is only kept if an effect reads it.** Phones otherwise throw it away.
- **Colors of `display` are the same everywhere,** also on headsets, whose images the GPU converts itself.
- **Camera textures have them too,** as the editor's Viewport shows. Lines and gizmos there stay on top.
- **At most 8 at a time.** While a shader is missing or broken, its effect is left out.
- **Also fixed:** at the end of the program, shaders were destroyed without waiting for the GPU, which Vulkan's validation reported.

**Checked:** pictures of outlines, and of effects of both stages, in all five modes, also in VR; older ones are all the same in Release and Debug. The demos in Brave, the editor on both backends, and on the Quest, where both eyes show the same. `--outline-demo` and `--picture-demo` show them, on Android with extras of the same names (`outline_demo`, `picture_demo`).

**Sponza without outlines and effects,** in turns. GPU time per frame in ms, averaged over about 256 frames with a temporary change in all versions; in brackets the frame's p50. "Before step 5" is `686f6b0`, "before" is main with step 5:

| | Before step 5 | Before | Outlines and effects |
| --- | ---: | ---: | ---: |
| PC, Vulkan (8 and 11 runs) | | 2.44 | 2.47 |
| PC, WebGPU (2 runs each) | | 2.39 | 2.38 |
| Phone, Vulkan (6 runs each) | 21.4 (21.9) | 21.4 (21.8) | 20.7 (21.5) |
| Phone, WebGPU (2 runs each) | 20.5 (23.6) | 20.5 (23.8) | 20.0 (23.5) |
| Quest 3S (5, 6 and 6 runs) | 12.8 (13.9) | 12.6 (13.9) | 12.6 (13.8) |

- **Nothing got slower.** On the PC, runs of the same version differ by up to 0.13 ms. Single draws on the PC (2 runs each) are the same within that, too.
- **The Quest reached its 72 FPS here,** so its frame time says nothing; compare the GPU time.

**What they cost** in Sponza, GPU ms per frame more than without:

| | PC | Phone | Quest 3S |
| --- | ---: | ---: | ---: |
| Outlines around everything (262,000 triangles) | 0.1 to 0.2 | 0.9 | 1.6 |
| `grade`, a part of tonemapping | 0 | 0.3 | 0.1 |
| `lens`, a pass of its own that reads the picture three times | 0.15 | 0.7 | 0.6 |
| `fog`, for light, with depth | 0.3 | 1.4 | 1.6 |
| All three | 0.4 | 2.5 | not measured |

**Kept shaders, step 5's open numbers:** the phone's first frame comes after 0.69 s with an empty cache and 0.35 s with a filled one (2 runs each), where pipelines take 493 instead of 3 ms. On the Quest pipelines take 432 instead of 4 ms. Both make no SPIR-V in the second start.
