# Water System Roadmap (Optional Plugin)

How YwmaaEngine supports **oceans, lakes, spline rivers, interactive wakes, buoyancy, and underwater rendering** as an **optional, out-of-tree-capable plugin** (`plugins/water/`, **off by default**) built strictly on generic public engine plugin seams — zero water-specific code inside `engine/`.

It combines a **dual-tier wave engine** — analytical **Gerstner waves** (Mali-G610 mobile, Quest 3S VR, WebGPU/Web, and exact CPU=GPU buoyancy) plus **compute FFT / JONSWAP ocean cascades** (high-end PC) and an optional **local interactive SWE wake/ripple ring** — with Beer-Lambert absorption, depth-safe refraction, shoreline foam, Fresnel/IBL reflections, stylized `light()`/`ambient()` support, Jolt rigid-body buoyancy, and optional cooperation with `plugins/terrain/` through `YTERRAIN_QUERY_API`.

**After each finished step:** update this file (remove the finished step, record results in `docs/water-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Generic Engine Plugin Seams (in engine/ & editor_lib/ — zero water types; shared with Terrain, Destruction & 3rd-party plugins)
  ├── Plugin loader & VFS: core/plugin_loader.h (`water_create` .so/.dll or builtin) + io/vfs.h (`water://` mount)
  ├── Scene & Reflection:  YWORLD component registration + YPROPERTY_DESC (unknown blocks preserved in .y_scene)
  ├── Renderer extension:  RENDER_WORLD_EXT (opaque color/depth copy, transparent pass, post pass, VR multiview)
  │                        + materials-proposal.md (`fragment()`, `light()`, `ambient()`)
  ├── Asset pipeline:      ASSET_IMPORTER_PLUGIN / cooker hook + ASSET_MEMORY_FOOTPRINT / LEVEL_MEMORY_MANIFEST
  ├── Physics seam:        YPHYSICS_WORLD forces/impulses/overlaps (Jolt rigid-body buoyancy & drag)
  ├── Editor tool seam:    YEDITOR_TOOL_PLUGIN + shared yundo
  └── Plugin services:     consumes optional `YTERRAIN_QUERY_API` · publishes `YWATER_QUERY_API` (height/normal/flow/depth)
        ▼
Optional Water Plugin (`plugins/water/`, `-Dwater=false` default; enabled via project.yproj [plugins] or `-Dwater=true`)
  ├── Components & Format: WaterOcean · WaterBody · WaterRiverSpline · BuoyancyBody · canonical ytext `.y_water`
  ├── Dual-Tier Waves:     Analytical Gerstner (mobile/Quest/Web + CPU buoyancy)
  │                        Compute FFT / JONSWAP cascades (PC high tier: displacement, normals, Jacobian foam)
  │                        Optional local SWE wake/ripple ring (camera-centered ping-pong heightfield)
  ├── Surface & Underwater: infinite CDLOD/projected ocean mesh · lake/river meshes · Beer-Lambert absorption
  │                        depth-safe screen refraction · shoreline/crest foam · Fresnel IBL/SSR · stylized light()
  │                        underwater fog, caustics projection & half-submerged waterline split
  ├── Hydrodynamics:       multi-pontoon / hull buoyancy · hydrodynamic drag · river current forces
  └── Editor Water Tools:  spline river & lake polygon handles · flow-map paint · live terrain riverbed carve · yundo
```

## Constraints

- **Off by default & zero water code in `engine/`:** Default builds (`-Dwater=false`) compile zero water code, shaders, or assets. `plugins/water/` compiles strictly against public engine headers so it can move out-of-tree at any time. Works **100% standalone** when `plugins/terrain/` is absent (falling back to scene depth buffer for shoreline foam and absorption).
- **Pure WGSL & no hardware tessellation:** All ocean displacement, FFT cascades, SWE ripples, and refraction/underwater passes use pure WGSL (`naga` on Vulkan, native on WebGPU/Web). Identical visual parity across Vulkan (default, `--vulkan-legacy`, `--no-mdi`), WebGPU, Android (Mali-G610), Quest 3S VR multiview + foveation, and browsers.
- **PC ↔ mobile/Quest/Web scalability from one asset:** One `.y_water` asset scales cleanly from Gerstner + IBL on mobile/Quest/Web to multi-cascade FFT + SSR + wake ring + caustics on PC.
- **Zero steady-state per-frame heap allocations:** FFT textures, SWE ping-pong targets, river meshes, opaque scene copy targets (`RENDER_GRAPH` transient), and pontoon scratch live in fixed `YHEAP` / arena pools.
- **Deterministic headless hydrodynamics:** Buoyancy and `YWATER_QUERY_API` run identically with `attach_gpu = false` for dedicated servers, lockstep naval games, and marine robotics simulations (USV/AUV in [roadmap-robotics.md](roadmap-robotics.md)).
- **Rebuild/swap resilient:** Survives mid-game renderer rebuild (`--stress-rebuild`) and Vulkan ↔ WebGPU swap (`--stress-swap`) cleanly with zero leaks (`YMEMORY_DEBUG=1`).

## Core Design

### Strict External Plugin Boundary & Cross-Plugin Services

`plugins/water/` follows the canonical plugin architecture in [roadmap-plugins.md](roadmap-plugins.md) (`plugin.yproj`, `YPLUGIN_DESC`, `YENGINE_HOST_API`, source/prebuilt loading, full hot-reload) and reuses the six domain-agnostic extension seams defined in [roadmap-terrain.md](roadmap-terrain.md#strict-external-plugin-boundary--generic-engine-seams). Projects opt in via `project.yproj` ([roadmap-editor.md](roadmap-editor.md#project-layout-projectyproj)) or `-Dwater=true`:

```ini
[plugins]
game_lib = "my_game_lib"
terrain = true  # optional; water works standalone without it
water = true
```

- **Publishes `YWATER_QUERY_API`:** deterministic CPU/headless queries for `sample_height(x, z)`, `sample_normal(x, z)`, `sample_flow(x, z)`, and `sample_depth(x, z)` — used by boats, swimming characters, audio splashes, AI, and marine robotics.
- **Consumes optional `YTERRAIN_QUERY_API`:** when `plugins/terrain/` is loaded, water requests **riverbed carving** along river splines, queries exact terrain depth for **shoreline foam & caustics**, and feeds **bank wetness** back to terrain splat shading. Without terrain, depth comes strictly from the opaque scene depth buffer.

### Dual-Tier Wave Simulation & Quality Presets

- **Tier 1 — Analytical Gerstner Waves (Universal Baseline):** 8–16 directional Gerstner waves evaluated identically in WGSL and C. Zero compute passes, minimal vertex cost on Mali-G610 / Quest 3S / Web, and **bit-exact CPU = GPU height sampling** for buoyancy and networking.
- **Tier 2 — Compute FFT / JONSWAP Ocean Cascades (PC High Tier):** 2–4 tileable compute-FFT cascades driven by wind speed, direction, and fetch, producing displacement, sharp normals, and **Jacobian whitecap foam** maps without visible tiling. Automatically falls back to Gerstner when disabled or unsupported.

| Preset | Wave Engine | Reflections & Refraction | Interactive Wake Ring | Underwater & Foam | Typical Target |
|---|---|---|---|---|---|
| **Mobile / Web** | 8–12 Gerstner waves | IBL/skybox Fresnel + cheap depth tint / optional copy | Off or 128² | Depth shoreline foam, simple fog tint | Mali-G610, browsers |
| **Quest VR** | 8–12 Gerstner waves | IBL Fresnel + multiview opaque copy refraction | Off or 128² | Depth foam, fast tint (72/90 Hz budget) | Quest 3S (multiview) |
| **PC High** | 2–4 Compute FFT / JONSWAP cascades | IBL + SSR + full Beer-Lambert refraction | 256²–512² toroidal SWE ring | Jacobian whitecaps + caustics + waterline split | Desktop Vulkan / RTX 3070+ |

### Local Interactive SWE Wake & Ripple Ring

- Camera-centered **toroidal ping-pong heightfield** (128²–512²) running a cheap shallow-water wave equation (SWE) kernel.
- Boat hulls, swimming characters, splashes, and projectiles submit lightweight ripple/wake stampers that blend additively on top of either Gerstner or FFT ocean displacement, plus foam trail decay and automatic shoreline damping.
- Can be toggled off cleanly on low-end mobile/Quest/Web presets with zero GPU cost.

### Oceans, Lakes & Spline Rivers

- **Ocean (`WaterOcean`):** Camera-following CDLOD / projected grid extending to the horizon with wave-height AABB padding and VR multiview shared draw.
- **Lakes / Ponds (`WaterBody`):** Masked flat or gently rippled water volumes with per-body tint, turbidity, and depth absorption.
- **Spline Rivers (`WaterRiverSpline`):** Catmull-Rom / cubic Bezier splines with per-control-point width, slope, and flow speed; builds conforming ribbon meshes with **dual-phase flow-map UVs** (eliminates visible UV stretching/reset) and downstream velocity fields for floating objects. Optionally calls `YTERRAIN_QUERY_API` to carve riverbeds and paint wet banks.

### Shading, Stylized Parity & Underwater Post-Process

- **Opaque color/depth copy:** Uses a `RENDER_GRAPH` transient copy of the opaque HDR world pass before water draws, clamping refraction offsets by scene depth so foreground objects never bleed onto water.
- **Beer-Lambert absorption & scattering:** Physically inspired exponential RGB depth attenuation with configurable turbidity and sun backlit subsurface scatter.
- **Stylized parity:** Outputs into [materials-proposal.md](materials-proposal.md) (`fragment()`, `light()`, `ambient()`), allowing **photorealistic PBR**, **toon/cel-shaded**, and **painterly** water styles with shadows, IBL, point lights, and VR multiview.
- **Underwater post-process:** Camera-submersion check triggers tinted depth fog, animated **caustics projection** onto submerged geometry, and a **half-submerged waterline split** meniscus pass when the near clip plane straddles the surface.

### Hydrodynamics, Buoyancy & Headless Determinism

- **`BuoyancyBody` component:** Supports multi-pontoon sample points or simplified convex-hull slices pushing force/torque impulses into `YPHYSICS_WORLD` (Jolt), plus linear/angular hydrodynamic drag and river current drift.
- **Determinism:** Dedicated servers, RTS lockstep, and marine robotics sims evaluate the deterministic CPU Gerstner model (or synced low-frequency FFT crest samples) inside `attach_gpu = false` worlds.

## Steps

Each step fits roughly one session.

### 1. `plugins/water/` Skeleton, `water://` VFS & `YWATER_QUERY_API`
- **Scope:** Create `plugins/water/` (`-Dwater=true|false`, default `false`), `water_create` entry point, `water://` VFS mount, reflected `WaterOcean`, `WaterBody`, `WaterRiverSpline`, and `BuoyancyBody` components, and register `YWATER_QUERY_API` in `plugin_services`. Add the generic opaque color/depth copy & transparent/post callback hooks to `RENDER_WORLD_EXT` (zero water types in `engine/`).
- **Files:** `plugins/water/`, `engine/src/renderer/render_world_ext.h` (generic opaque-copy hook), `build.zig`.
- **Watch out:** Keep default `-Dwater=false` builds completely untouched (zero water code, shaders, or assets). Verify compiling both with and without `plugins/terrain/`.
- **Done when:** `plugins/water/` loads dynamically on desktop (builtin on Android/Web with `-Dwater=true`), mounts `water://`, exposes reflected water components, and answers stub `YWATER_QUERY_API` queries headlessly.

### 2. Analytical Gerstner Waves, Infinite Ocean Mesh & Mobile/VR Shading
- **Scope:** Build the camera-following CDLOD / projected ocean mesh, 8–16 directional **Gerstner waves** (matching C and WGSL math), Beer-Lambert absorption, depth-clamped screen-space refraction, depth-based shoreline foam, Fresnel IBL reflections, and [materials-proposal.md](materials-proposal.md) `light()`/`ambient()` integration for both realistic PBR and stylized/toon water.
- **Files:** `plugins/water/src/water_gerstner.{h,c}`, `plugins/water/src/water_ocean.{h,c}`, `plugins/water/assets/shaders/water_surface.wgsl`, tests.
- **Watch out:** Handle VR multiview per-eye refraction/depth sampling (`view_index`, `MULTIVIEW` variant) and avoid `select()` around texture samples in WGSL ([roadmap-renderer.md](roadmap-renderer.md#gotchas)). Verify `--vulkan-legacy`, `--no-mdi`, WebGPU, and Web.
- **Done when:** Infinite realistic and stylized oceans render cleanly across Vulkan, WebGPU, and VR simulator with crisp depth absorption, refraction, and shoreline foam, surviving `--stress-rebuild` and `--stress-swap` with zero leaks.

### 3. Compute FFT / JONSWAP Ocean Cascades (PC High-Quality Tier)
- **Scope:** Implement WGSL compute **JONSWAP spectrum** initialization + Stockham/radix-2 inverse FFT producing 2–4 tileable ocean cascades (height/choppy displacement, analytic/derived normals, and **Jacobian whitecap foam**). Wire quality-preset selection falling back seamlessly to Gerstner on mobile/Quest/Web.
- **Files:** `plugins/water/src/water_fft.{h,c}`, `plugins/water/assets/shaders/water_fft*.wgsl`, benchmarks.
- **Watch out:** Watch WebGPU's 128 MiB storage-buffer limits and `f16` / workgroup shared-memory constraints across browsers and mobile drivers. Ensure seamless cascade wrapping with zero tile-edge seams.
- **Done when:** PC High tier renders multi-cascade wind-driven stormy and calm oceans with Jacobian whitecaps under 1–2 ms GPU time on RTX 3070, with clean runtime switching to/from Gerstner.

### 4. Lakes, Spline Rivers & Optional `YTERRAIN_QUERY_API` Cooperation
- **Scope:** Implement bounded `WaterBody` lake/pond meshes and Catmull-Rom / cubic Bezier `WaterRiverSpline` ribbon meshes with **dual-phase flow-map UVs** and downstream velocity fields. Integrate optional `YTERRAIN_QUERY_API` calls for riverbed carving, exact shoreline distance, and bank wetness (cleanly falling back to scene depth when `plugins/terrain/` is absent).
- **Files:** `plugins/water/src/water_river.{h,c}`, `plugins/water/src/water_lake.{h,c}`, `plugins/water/src/water_terrain_bridge.{h,c}`, tests.
- **Watch out:** Never link directly against `plugins/terrain/` symbols — resolve `YTERRAIN_QUERY_API` exclusively via `plugin_services`.
- **Done when:** Lakes and curved rivers flow naturally with foam and velocity fields both standalone (over plain meshes) and cooperating with `plugins/terrain/` (carved riverbeds + wet banks).

### 5. Local Interactive SWE Wake & Ripple Ring
- **Scope:** Implement a camera-centered toroidal ping-pong shallow-water heightfield compute/fragment pass (128²–512²) with boat hull, character, and projectile wake/splash stampers, persistent foam trail decay, and shoreline damping.
- **Files:** `plugins/water/src/water_wake.{h,c}`, `plugins/water/assets/shaders/water_wake.wgsl`, tests.
- **Watch out:** Recenter the toroidal ring cleanly on camera movement without stretching or smearing existing ripples; ensure disabling wakes strips the pass completely via `RENDER_GRAPH` dead-pass culling.
- **Done when:** Moving objects carve crisp V-wakes and concentric splash ripples on top of both Gerstner and FFT oceans with zero steady-state heap allocations.

### 6. Jolt Buoyancy, Hydrodynamic Drag, River Currents & Underwater Post-Process
- **Scope:** Implement `BuoyancyBody` multi-pontoon & hull-slice buoyancy applying forces/torques and linear/angular water drag to `YPHYSICS_WORLD` bodies plus river flow drift. Build the **underwater post-process** (depth fog, animated caustics projection on submerged meshes, and half-submerged waterline split meniscus pass).
- **Files:** `plugins/water/src/water_buoyancy.{h,c}`, `plugins/water/src/water_underwater.{h,c}`, `plugins/water/assets/shaders/water_underwater.wgsl`, tests.
- **Watch out:** Clamp buoyancy/drag impulses for large fixed-step `dt` to prevent violent jittering of small props; test headless determinism with `attach_gpu = false` and VR eye-by-eye submersion checks.
- **Done when:** Boats, crates, and debris float, bob, and drift down spline rivers accurately (including headlessly); diving underwater transitions smoothly through the waterline split into fog and caustics.

### 7. Editor Water/River Tools, `.y_water` Cooker & Benchmarks
- **Scope:** Register water/river authoring tools in `editor_lib` via `YEDITOR_TOOL_PLUGIN` (lake polygon & river spline handles, flow-direction paint, live riverbed carve preview, `yundo`), define canonical `ytext` `.y_water` asset cooking with `ASSET_MEMORY_FOOTPRINT`, and benchmark PC, Mali-G610, Quest 3S VR, and WebGPU presets.
- **Files:** `plugins/water/src/editor_water_tool.{h,c}`, `plugins/water/src/water_io.{h,c}`, benchmarks.
- **Done when:** Users can author oceans, lakes, and flowing rivers visually with undo/redo, save canonical `.y_water` / `.y_scene` files, and verify documented frame budgets across PC, phone, and Quest.

## Later / Backlog (Post-v1)

- **Optional planar reflection camera:** Mirror-accurate reflections for calm indoor pools and mountain lakes on PC.
- **Water Screen-Space Reflections (SSR):** Upgrade reflections once Renderer Backlog SSR lands (or standalone raymarched water SSR).
- **Splash, spray & waterfall particles:** GPU-instanced foam spray emitters driven by Jacobian crests, wake impulses, and river drop-offs.
- **Full-scene 2D shallow-water simulation:** Dynamic dam breaks, flooding, and interactive pools across terrain heightfields.

## What other engines do

| Engine | Approach | Worth taking |
|---|---|---|
| **Unreal Water** | Spline rivers/lakes/oceans, FFT/Gerstner waves, landscape riverbed carving, buoyancy plugin | Plugin separation, spline riverbed carving, dual FFT/Gerstner scalability |
| **Unity HDRP Water** | Compute FFT cascades + CPU height queries, foam/caustics, underwater volume | Tileable multi-cascade FFT + Jacobian foam, clean quality presets |
| **Godot Water addons** | Gerstner waves + depth refraction + stylized shaders | Lightweight Gerstner baseline ideal for mobile/Quest/Web and stylized looks |

## Decisions

- **Strict external-plugin ABI under `plugins/water/`, off by default** (owner, 2026-12-25): `-Dwater=false` default, enabled per project via `project.yproj` `[plugins]` or `-Dwater=true`. Zero water code in `engine/`; cooperates optionally with `plugins/terrain/` via `YTERRAIN_QUERY_API` and publishes `YWATER_QUERY_API`.
- **Dual-tier waves + local SWE wake ring** (owner, 2026-12-25): analytical Gerstner waves (mobile/Quest/Web + exact deterministic CPU=GPU buoyancy) + compute FFT/JONSWAP cascades (PC high tier) + optional camera-centered SWE wake/ripple ring.
- **Full v1 water scope (planar reflections post-v1)** (owner, 2026-12-25): oceans, lakes, spline rivers, Beer-Lambert absorption, screen-space refraction, shoreline/crest foam, Fresnel/IBL/SSR + stylized `light()` parity, underwater caustics/fog/waterline split, and Jolt rigid-body buoyancy + river currents; optional planar reflection camera deferred to post-v1.
