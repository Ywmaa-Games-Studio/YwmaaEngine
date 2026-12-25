# Destruction System Roadmap (Optional Plugin)

How YwmaaEngine supports **hierarchical pre-fractured destructibles, structural collapse, explosion fields, budgeted debris, and dynamic navmesh/network sync** as an **optional, out-of-tree-capable plugin** (`plugins/destruction/`, **off by default**) built strictly on generic public engine plugin seams — zero destruction-specific code inside `engine/`.

It follows the proven **Unreal Chaos / NVIDIA Blast** architecture: **intact destructibles cost a single static mesh and single collider**, fracture patterns and Jolt convex hulls are **cooked offline** (`ASSET_DOC` → `.y_fracture`), runtime **structural connectivity/support graphs** drive progressive collapse, and a **fixed-pool debris budgeter** scales cleanly from **PC high-detail rubble** down to **Mali-G610 phones, Quest 3S VR, and WebGPU/Web**.

**After each finished step:** update this file (remove the finished step, record results in `docs/destruction-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Generic Engine Plugin Seams (in engine/ & editor_lib/ — zero destruction types; shared with Terrain, Water & 3rd-party plugins)
  ├── Plugin loader & VFS: core/plugin_loader.h (`destruction_create` .so/.dll or builtin) + io/vfs.h (`destruction://`)
  ├── Scene & Reflection:  YWORLD component registration + YPROPERTY_DESC (unknown blocks preserved in .y_scene)
  ├── Rendering:           RENDER_SCENE opaque handles (intact static mesh / instanced & MDI chunk draws)
  ├── Asset pipeline:      ASSET_DOC / ASSET_IMPORTER_PLUGIN + ASSET_MEMORY_FOOTPRINT / LEVEL_MEMORY_MANIFEST
  ├── Physics & Nav seams: YPHYSICS_WORLD (compound/convex rigid bodies, contacts) + YNAV_WORLD dynamic obstacle carving
  ├── Networking seam:     ynet deterministic damage/fracture RPCs & bitmask state snapshots
  ├── Editor tool seam:    YEDITOR_TOOL_PLUGIN + shared yundo + debug lines
  └── Plugin services:     optional `YTERRAIN_QUERY_API` consumer (explosion craters & scorch splats)
        ▼
Optional Destruction Plugin (`plugins/destruction/`, `-Ddestruction=false` default; enabled via project.yproj [plugins] or `-Ddestruction=true`)
  ├── Fracture Cooker:     hierarchical Voronoi / uniform / radial / clustered / wood-splinter / brick-mortar
  │                        interior cap UVs + material slot · cooked Jolt convex hulls · `.y_fracture` binary + ytext
  ├── Structural Engine:   Destructible & DestructionField components · intact 1-mesh fast path
  │                        connectivity/support graph · anchored nodes · damage/stress propagation · progressive collapse
  ├── Debris Budgeter:     fixed YHEAP / POOL_ALLOCATOR chunk pool · PC ↔ mobile/Quest active-body caps
  │                        sleep-to-static / fade eviction · GPU-instanced micro-debris & dust/splinter particles
  ├── System Bridges:      dynamic Recast/Grid navmesh carving · deterministic ynet sync · terrain crater hook
  └── Editor Tool:         fracture preview + exploded-view slider · anchor painting · bond debug lines · yundo
```

## Constraints

- **Off by default & zero destruction code in `engine/`:** Default builds (`-Ddestruction=false`) compile zero destruction code, cookers, or assets. `plugins/destruction/` compiles strictly against public engine headers so it can move out-of-tree at any time. Opening a `.y_scene` without the plugin loaded preserves unknown component blocks safely ([roadmap-scenes.md](roadmap-scenes.md) Step 4).
- **Zero overhead for intact objects:** An undamaged building, crate, or pillar renders as one ordinary static mesh with one collider — zero connectivity traversal, zero per-chunk transforms, and zero extra draw calls until struck.
- **Zero runtime CSG/Boolean hitches in v1:** All Voronoi, clustered, radial, splinter, and brick fracture trees and Jolt convex hulls are pre-cooked offline (`zig build assets`) with exact byte sizes recorded in `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST`. (Runtime single-plane slicing is post-v1.)
- **Strict debris memory & physics budgets:** Dynamic chunk bodies draw from a fixed `YHEAP` / `POOL_ALLOCATOR` pool with zero steady-state allocations; per-tier active-body caps keep Mali-G610, Quest 3S VR, and WebGPU frame times bounded even under chain-reaction explosions.
- **Deterministic & headless-safe:** Bond breaking, island detachment, and damage propagation run identically with `attach_gpu = false` for dedicated servers, RTS lockstep, and GGPO rollback. `ynet` replicates compact damage/fracture events and chunk state bitmasks — never hundreds of streaming debris transforms.
- **Rebuild/swap resilient:** Survives mid-game renderer rebuild (`--stress-rebuild`) and Vulkan ↔ WebGPU swap (`--stress-swap`) cleanly with zero leaks (`YMEMORY_DEBUG=1`).

## Core Design

### Strict External Plugin Boundary & `project.yproj` Opt-In

`plugins/destruction/` follows the canonical plugin architecture in [roadmap-plugins.md](roadmap-plugins.md) (`plugin.yproj`, `YPLUGIN_DESC`, `YENGINE_HOST_API`, source/prebuilt loading, full hot-reload) and reuses the domain-agnostic extension seams defined in [roadmap-terrain.md](roadmap-terrain.md#strict-external-plugin-boundary--generic-engine-seams). Projects opt in via `project.yproj` ([roadmap-editor.md](roadmap-editor.md#project-layout-projectyproj)) or `-Ddestruction=true`:

```ini
[plugins]
game_lib = "my_game_lib"
destruction = true
# terrain = true  # optional; enables cratering/scorch via YTERRAIN_QUERY_API
```

### Pre-Fractured Hierarchical Assets (`.y_fracture`) & Cook-Time Convex Hulls

- **Hierarchy tree:** Level 0 (intact mesh) → Level 1 (coarse structural pieces: wall panels, pillars, roof slabs) → Level 2+ (fine sub-chunks/rubble). Low-end targets or distant LODs can cap traversal depth automatically.
- **Fracture pattern generators (offline cooker):**
  - **Voronoi & Clustered Voronoi** (concrete, stone, boulders, organic chunks)
  - **Uniform / Grid** (tiles, glass panes, ceiling blocks)
  - **Radial / Spiderweb** (bullet impacts, windshields, floor breaches)
  - **Wood Splinter** (anisotropic elongated shards for planks, crates, doors)
  - **Brick / Mortar** (staggered masonry courses with weak mortar bonds)
- **Interior faces & materials:** Sliced interior caps are triangulated watertight with planar/triplanar UVs assigned to a dedicated **interior material slot** (e.g., exposed rebar/concrete, raw wood grain).
- **Cook-time Jolt convex hulls:** Each leaf/intermediate chunk cooks its own simplified convex hull offline via `ASSET_DOC` so spawning debris at runtime triggers zero BVH/hull builds on phones or Quest.

### Runtime Connectivity / Support Graph & Progressive Collapse

- **Bond adjacency graph:** Every `.y_fracture` stores a compact sparse graph of neighboring chunk faces with contact area and bond strength.
- **Anchored / ground supports:** Designer-painted or auto-detected base chunks are flagged `ANCHORED` (immovable static support).
- **Damage & stress propagation:** Point impacts, melee hits, and radial `DestructionField` explosion/impulse/strain spheres weaken or sever bonds according to distance falloff, material toughness, and structural depth.
- **Island detachment:** Fast **BFS / Union-Find** connectivity check finds any subgraph disconnected from all `ANCHORED` chunks and promotes those islands to dynamic rigid bodies (or clustered compound assemblies that break further on high-energy ground impact — **secondary sub-fracture**).

### Fixed-Pool Debris Budgeter, Sleep-to-Static & GPU Micro-Debris

| Preset | Max Active Dynamic Chunks | Max Fracture Depth | Micro-Debris Particles | Eviction Policy | Typical Target |
|---|---|---|---|---|---|
| **Mobile / Web** | 40–100 bodies | Level 1 (coarse) | Low GPU-instanced chips + dust | Aggressive sleep-freeze + fade/shrink | Mali-G610, browsers |
| **Quest VR** | 60–120 bodies | Level 1–2 (near) | Tuned dust/splinters (72/90 Hz) | Distance/size fade + freeze | Quest 3S VR |
| **PC High** | 500–2,000 bodies | Full hierarchy | Dense GPU rubble + dust plumes | Long settle → merge to static mesh | Desktop Vulkan / RTX 3070+ |

- Excess small fragments beyond the active-body budget automatically downgrade to **GPU-instanced micro-debris particles** (zero physics cost) paired with dust/spark bursts and **audio impact hooks** (`YAUDIO` velocity/material event callback).
- Settled debris sleeps cleanly and can optionally **freeze/merge into static geometry** to keep long battles smooth.

### Navigation, Networking & Optional Terrain Cratering

- **Dynamic navigation (`YNAV_WORLD`):** Opening a destructible wall or dropping large settled rubble notifies `YNAV_WORLD` (`DetourTileCache` dynamic obstacle carving on Recast 3D navmeshes, walkability bit updates on RTS Grid/Flow Fields).
- **Deterministic replication (`ynet`):** Only compact **damage/explosion RPCs** (`entity_id`, `hit_pos`, `dir`, `radius`, `damage`, `seed`) and a **chunk state bitmask** (for late-joiners & rollback snapshots) cross the wire — preserving bit-exact structural state across clients and servers ([roadmap-networking.md](roadmap-networking.md)).
- **Optional terrain cratering:** When `plugins/terrain/` is active, explosion fields optionally call `YTERRAIN_QUERY_API` to depress shallow craters and paint scorch splat layers without coupling plugin binaries.

## Steps

Each step fits roughly one session.

### 1. `plugins/destruction/` Skeleton, `destruction://` VFS & `.y_fracture` Format
- **Scope:** Create `plugins/destruction/` (`-Ddestruction=true|false`, default `false`), `destruction_create` entry point, `destruction://` VFS mount, reflected `Destructible` and `DestructionField` components, `.y_fracture` binary + canonical `ytext` settings sidecar specification, and intact 1-mesh/1-collider fast-path registration.
- **Files:** `plugins/destruction/`, `build.zig`, tests in `plugins/destruction/tests/`.
- **Watch out:** Zero destruction-specific code inside `engine/` or `editor_lib/`; verify `-Ddestruction=false` (default) builds identically with zero destruction symbols or assets.
- **Done when:** `plugins/destruction/` loads dynamically on desktop (builtin on Android/Web with `-Ddestruction=true`), registers components, mounts `destruction://`, and renders intact destructibles with zero extra draw calls.

### 2. Cook-Time Fracture Generator (Voronoi, Clustered, Splinter, Brick) & Convex Hulls
- **Scope:** Implement the offline `ASSET_DOC` fracture cooker (`zig build assets` plugin hook) supporting hierarchical **Voronoi**, **uniform/grid**, **radial**, **clustered**, **wood-splinter**, and **brick-mortar** slicing. Generate watertight interior face caps with planar/triplanar UVs + interior material slot, compute sparse face-adjacency bond graphs, cook per-chunk Jolt convex hulls, and record exact sizes in `ASSET_MEMORY_FOOTPRINT`.
- **Files:** `plugins/destruction/src/fracture_cook.{h,cpp}`, `plugins/destruction/src/fracture_patterns.{h,cpp}`, `plugins/destruction/src/fracture_io.{h,c}`, tests.
- **Watch out:** Isolate any C++ clipping/hull library strictly behind `extern "C"` inside `plugins/destruction/`. Gracefully handle thin/non-manifold artist meshes with clear cook diagnostics instead of crashing.
- **Done when:** Sample stone pillar, brick wall, and wooden crate `.glb` assets cook into multi-level `.y_fracture` blobs with watertight interiors, valid bond graphs, and exact memory footprints.

### 3. Runtime Connectivity Graph, Support Anchors & Radial Force Fields
- **Scope:** Implement the runtime structural connectivity/support graph, `ANCHORED` ground/wall flags, point/directional/radial `DestructionField` damage + impulse + strain queries, fast BFS/Union-Find unsupported-island detachment, dynamic Jolt rigid-body activation from a fixed `POOL_ALLOCATOR`, and optional secondary sub-fracture triggered by high-energy impacts.
- **Files:** `plugins/destruction/src/destruction_graph.{h,c}`, `plugins/destruction/src/destruction_field.{h,c}`, `plugins/destruction/src/destruction_physics.{h,c}`, tests.
- **Watch out:** Pre-allocate BFS queues, bond arrays, and island scratch buffers so giant chain-reaction collapses allocate **zero bytes** during gameplay. Keep island ordering deterministic (sorted chunk IDs).
- **Done when:** Blasting out load-bearing pillars collapses an upper floor naturally, undamaged sections remain static and cheap, and secondary shattering breaks falling slabs cleanly on impact.

### 4. Fixed-Pool Debris Budgeter, Sleep-to-Static & GPU Micro-Debris
- **Scope:** Implement global and per-region active rigid-body budgets with PC, Quest VR, and Mobile/Web presets. Add LRU/distance/size eviction (fade/shrink or freeze-to-static), promote overflow tiny shards to **GPU-instanced micro-debris + dust/splinter particles**, and fire velocity/material **audio impact events**.
- **Files:** `plugins/destruction/src/destruction_budget.{h,c}`, `plugins/destruction/src/destruction_debris_gpu.{h,c}`, `plugins/destruction/assets/shaders/destruction_debris.wgsl`, benchmarks.
- **Watch out:** Ensure sleeping-chunk promotion and GPU debris recycling survive renderer rebuild/swap (`--stress-rebuild`, `--stress-swap`) with zero leaks.
- **Done when:** Chain-reacting 10+ exploding structures stays strictly inside configured body/memory caps on PC and Quest/phone presets with zero steady-state allocations.

### 5. Dynamic Navmesh Updates, `ynet` Replication & Terrain Crater Hook
- **Scope:** Emit dynamic `YNAV_WORLD` obstacle/tile carving notifications when walls breach or large rubble settles. Implement deterministic `ynet` damage/explosion event replication + compact chunk state bitmasks (late-join & rollback snapshot/restore). Wire optional cratering & scorch splat calls through `YTERRAIN_QUERY_API` when `plugins/terrain/` is loaded.
- **Files:** `plugins/destruction/src/destruction_nav.{h,c}`, `plugins/destruction/src/destruction_net.{h,c}`, `plugins/destruction/src/destruction_terrain_bridge.{h,c}`, tests.
- **Watch out:** Never link directly against `plugins/terrain/` — resolve `YTERRAIN_QUERY_API` exclusively via `plugin_services`. Throttle navmesh dirty notifications while rubble is still actively tumbling (update on breach and settle).
- **Done when:** AI agents reroute through freshly blasted doorways, two simulated clients stay bit-exact via damage events + bitmask snapshots, and explosions optionally scar loaded terrain tiles.

### 6. Editor Fracture Tool & Stress-Graph Visualization
- **Scope:** Register a Fracture Authoring mode in `editor_lib` via `YEDITOR_TOOL_PLUGIN`: pattern selector & parameter sliders (cell count, clustering, splinter axis, brick size, interior material), live **exploded-view preview slider**, anchor-region paint/box selection, debug-line **bond/support graph overlay**, one-click cook, and shared `yundo`.
- **Files:** `plugins/destruction/src/editor_fracture_tool.{h,c}`, `plugins/destruction/src/destruction_debug.{h,c}`.
- **Watch out:** Run heavy preview re-fracturing on `job_system` worker threads so dragging parameter sliders never stalls the Editor viewport.
- **Done when:** Users can fracture any model visually, inspect bond connectivity and anchors, hit Cook, test-blast it in Play mode, and undo/redo all authoring changes cleanly.

### 7. Multi-Platform Stress Suite & Benchmarks
- **Scope:** Build reproducible stress scenes (multi-story collapsing building, chain-reaction bridge/wall breach, high-rate crate splinters) and benchmark CPU, Jolt step, draw calls, VRAM, and frame p50/p95 across PC Vulkan, WebGPU, Mali-G610 Android, Quest 3S VR, and headless `attach_gpu = false` server mode (verifying deterministic bitmask checksums).
- **Files:** `plugins/destruction/tests/bench_destruction.c`, `docs/destruction-history.md`.
- **Done when:** All target platforms stay within documented budgets with zero leaks (`YMEMORY_DEBUG=1`), zero validation errors, and bit-exact headless determinism across runs.

## Later / Backlog (Post-v1)

- **Runtime single-plane mesh slicing:** Arbitrary-angle melee/laser cuts on tagged watertight convex/simple props (capped cuts/frame to stay mobile/VR-safe).
- **Soft/plastic deformation & bending:** Vertex-cage / skinning denting for vehicles, doors, and sheet metal before tearing.
- **Voxel destruction plugin (separate optional):** Specialized voxel-grid destruction for *Teardown*-style freeform micro-carving.
- **Pre-baked cinematic collapses (VAT / bone-baked):** Ultra-cheap scripted destruction playback for distant background buildings on mobile and VR.

## What other engines do

| Engine | Approach | Worth taking |
|---|---|---|
| **Unreal Chaos Destruction** | Hierarchical Geometry Collections, connectivity/strain graph, force fields, GC clustering | Hierarchical fracture tree, strain/support graph, zero-overhead intact path |
| **NVIDIA Blast** | Pre-fractured bond graph, deterministic damage programs, engine-agnostic core | Clean separation of graph logic from physics/render, deterministic replication |
| **Frostbite / Red Faction** | Structural stress collapse + budgeted debris + dynamic navmesh carving | Progressive support collapse, strict debris pooling, navmesh breach updates |

## Decisions

- **Strict external-plugin ABI under `plugins/destruction/`, off by default** (owner, 2026-12-25): `-Ddestruction=false` default, enabled per project via `project.yproj` `[plugins]` or `-Ddestruction=true`. Zero destruction code in `engine/`.
- **Pre-fractured hierarchical Voronoi/clustered/splinter/brick + connectivity graph (Chaos/Blast model)** (owner, 2026-12-25): cooked offline with interior UVs/materials and Jolt convex hulls; intact objects cost 1 mesh + 1 collider; runtime single-plane slicing and voxel destruction deferred to post-v1.
- **Full v1 destruction scope** (owner, 2026-12-25): cook-time fracture + Editor preview tool, structural support graph & radial explosion fields, fixed-pool debris budgeter (PC ↔ mobile/Quest) + sleep-to-static + GPU micro-debris/dust, dynamic `YNAV_WORLD` updates, deterministic `ynet` event/bitmask replication, and optional terrain cratering via `YTERRAIN_QUERY_API`.
