# Terrain System Roadmap (Optional Plugin)

How YwmaaEngine supports **open-world heightfield terrain, foliage, spline roads, procedural erosion, and Editor sculpting** as an **optional, out-of-tree-capable plugin** (`plugins/terrain/`, **off by default**) built strictly on generic public engine plugin seams — zero terrain-specific code inside `engine/`.

It delivers **streamed tiled CDLOD heightfield terrain** and **packed `Texture2DArray` splat shading** that scale from **Mali-G610 phones, Quest 3S VR multiview, and WebGPU/Web** up to **high-end PC**, alongside GPU-instanced foliage, spline roads/decals, Jolt physics & Recast/Grid navmesh hooks, Editor brushes with stylus pressure, and a clean cross-plugin query seam (`YTERRAIN_QUERY_API`) for a separate future **Water plugin** (`plugins/water/`).

**After each finished step:** update this file (remove the finished step, record results in `docs/terrain-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Generic Engine Plugin Seams (in engine/ & editor_lib/ — zero terrain types; reusable by Water & 3rd-party plugins)
  ├── Plugin loader & VFS: core/plugin_loader.h (`terrain_create` .so/.dll or builtin) + io/vfs.h (`terrain://` mount)
  ├── Scene & Reflection:  YWORLD component registration + YPROPERTY_DESC (unknown blocks preserved in .y_scene)
  ├── Renderer extension:  RENDER_WORLD_EXT (shadow, world HDR, VR multiview, Hi-Z, pick) + materials-proposal.md
  ├── Asset pipeline:      ASSET_IMPORTER_PLUGIN / cooker hook + ASSET_MEMORY_FOOTPRINT / LEVEL_MEMORY_MANIFEST
  ├── Physics & Nav seams: yphysics_shape_create_heightfield (Jolt HeightFieldShape) + ynav_geom_provider (Recast/Grid)
  ├── Editor tool seam:    YEDITOR_TOOL_PLUGIN + shared yundo + INPUT_PEN_SAMPLE stylus pressure/tilt
  └── Plugin services:     named service registry (`YTERRAIN_QUERY_API` for separate plugins/water/, audio, vehicles)
        ▼
Optional Terrain Plugin (`plugins/terrain/`, `-Dterrain=false` default; enabled via project.yproj [plugins] or `-Dterrain=true`)
  ├── Components & Format: TerrainWorld / TerrainRegion + canonical ytext `.y_terrain` manifest + binary tile blobs
  ├── Tiled CDLOD Mesh:    CPU/compute quadtree select · shared static patch mesh · GPU vertex morphing
  │                        frustum + Hi-Z occlusion culling · hole masks · shadow-cascade LOD bias · VR multiview
  ├── Splat Shading:       packed R32Uint control map (≤32 materials) + Texture2DArray (albedo+height, normal+rough/AO)
  │                        mobile/Quest/Web 2-layer ASTC ↔ PC 4-layer height-blend + triplanar + anti-tiling + macro BC7
  ├── Foliage & Scatter:   compute density/slope/splat scatter · frustum + Hi-Z culling · wind + actor trail bend · LODs
  ├── Splines & Decals:    Catmull-Rom / cubic Bezier conforming · road/riverbed carve · splat paint · ribbon meshes
  ├── Procedural & I/O:    Simplex/Worley/fBM + hydraulic/thermal erosion (ui_graph.c) · 16-bit PNG/RAW/GeoTIFF import
  └── Editor Brush Suite:  sculpt/smooth/flatten/ramp/terrace/splat/hole/foliage brushes · pen pressure · chunk-diff yundo
```

## Constraints

- **Off by default & zero terrain code in `engine/`:** Default builds (`-Dterrain=false`) compile zero terrain code, shaders, or assets. `plugins/terrain/` compiles strictly against public engine headers so it can move out-of-tree into its own repository at any time. Opening a `.y_scene` without the plugin loaded preserves unknown terrain component blocks cleanly ([roadmap-scenes.md](roadmap-scenes.md) Step 4).
- **No hardware tessellation dependency:** All displacement uses pure WGSL vertex-shader heightmap sampling + continuous GPU geomorphing (`naga` on Vulkan, native on WebGPU/Web). Works identically on Vulkan (default, `--vulkan-legacy`, `--no-mdi`), WebGPU, Android (Mali-G610), Quest 3S VR multiview + foveation, and browsers.
- **PC quality ↔ mobile/Quest/Web scalability from one asset:** Quality tiers adjust CDLOD distance/depth, 2-layer vs. 4-layer + triplanar shading, foliage density, and shadow-caster LOD without authoring separate terrains per platform.
- **Zero steady-state per-frame heap allocations:** Tile pools, quadtree patch buffers, foliage instance buffers, and brush scratch live in fixed `YHEAP` / `POOL_ALLOCATOR` / `frame_allocator` arenas tracked by `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST`.
- **Headless & deterministic:** Height queries, physics heightfield tiles, and navmesh geometry providers run identically with `attach_gpu = false` (dedicated servers, RTS lockstep, robotics/RL sims) with reproducible floating-point sampling.
- **Rebuild/swap resilient:** Survives mid-game renderer rebuild (`--stress-rebuild`) and Vulkan ↔ WebGPU swap (`--stress-swap`) cleanly with zero leaks (`YMEMORY_DEBUG=1`).

## Core Design

### Strict External Plugin Boundary & Generic Engine Seams

Rather than baking terrain into `engine/`, the engine exposes six small, **domain-agnostic** extension seams — specified in full in [roadmap-plugins.md](roadmap-plugins.md) (`plugin.yproj`, `YPLUGIN_DESC`, `YENGINE_HOST_API`, `plugin_services`, source/prebuilt loading, and full hot-reload) — that benefit terrain, the future separate **Water plugin** (`plugins/water/`), **Destruction plugin** (`plugins/destruction/`), and third-party plugins alike:

1. **Lifecycle & VFS:** `plugin_loader.h` (`terrain_create` dynamic `.so`/`.dll` on desktop, builtin registration on Android/Web) + `terrain://` read-only asset mount via `io/vfs.h`.
2. **ECS & Reflection:** Standard `YWORLD` component registration + `YPROPERTY_DESC` tables; `.y_scene` preserves unrecognized plugin blocks with a warning when the plugin is absent.
3. **World Renderer Hook (`RENDER_WORLD_EXT`):** Generic callbacks allowing plugins to register frustum/Hi-Z-culled instanced draws into shadows, sky/world HDR, VR multiview, and GPU picking — plus custom `fragment()`/`light()`/`ambient()` shaders from [materials-proposal.md](materials-proposal.md).
4. **Asset Cooker Hook:** Registers `.y_terrain` and heightmap importers behind `ASSET_IMPORTER_PLUGIN`, emitting target-specific BC7/ASTC tile blobs and exact `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST` sizes.
5. **Physics & Navigation Providers:** `yphysics_shape_create_heightfield` (Jolt `HeightFieldShape`) and `ynav_geom_provider` (walkable triangle/heightfield stream for Recast & Grid/Flow Fields).
6. **Editor Tool Mode & Named Services:** `YEDITOR_TOOL_PLUGIN` registers tool modes, Viewport brush overlays, and `yundo` commands in `editor_lib`; a small named plugin service registry publishes `YTERRAIN_QUERY_API`.

Projects opt in via `project.yproj` ([roadmap-editor.md](roadmap-editor.md#project-layout-projectyproj)) or `-Dterrain=true`:

```ini
[plugins]
game_lib = "my_game_lib"
terrain = true
# water = true  # separate optional plugin (plugins/water/)
```

### Streamed Tiled CDLOD & Hole Masks

- **Tile layout:** World divided into a regular grid of fixed-size regions (e.g., 256×256 or 512×512 samples per tile), each storing an `R16Unorm` / `R16F` heightmap and a min/max Y mip pyramid for tight frustum & Hi-Z AABBs.
- **Shared patch instancing:** One static regular grid mesh is instanced for every visible quadtree node (~1 draw call via MDI/instancing). Neighboring LOD levels transition via continuous vertex-shader **geomorphing** — zero cracks, zero T-junction skirts, zero mesh rebuilds.
- **Hole masks:** A 1-bit hole flag in the control map discards triangles/vertices cleanly so regular 3D cliff, cave, and tunnel meshes slot seamlessly into openings (volumetric/voxel caves stay post-v1).
- **VR & shadows:** Both eyes in OpenXR multiview share one culled patch list and one set of shadow cascades; distant shadow cascades apply a configurable **cascade LOD bias** to cut shadow triangle cost on Mali-G610 and Quest 3S.

| Preset | CDLOD Detail / Max Depth | Splat Layers / Cliffs | Foliage Density & Shadows | Typical Target |
|---|---|---|---|---|
| **Mobile / Web** | Coarser LOD distance (≥1 m spacing), shadow LOD bias | **2-layer blend**, ASTC `Texture2DArray`, simple macro | Reduced radius/density, no grass shadows | Mali-G610, browsers, low-end |
| **Quest VR** | Balanced LOD, aggressive Hi-Z + multiview shared list | **2-layer blend**, ASTC, optional macro | Tight near radius, impostors early | Quest 3S (72/90 Hz target) |
| **PC High** | Tight LOD (0.25–0.5 m spacing), far horizon streaming | **4-layer height-blend**, slope-gated triplanar cliffs, stochastic anti-tiling, macro colormap, BC7 | Full density, wind + trail bend, near grass shadows | Desktop Vulkan / RTX 3070+ |

### Packed Control Map + `Texture2DArray` Splatting (`materials-proposal.md`)

- **Packed `R32Uint` control map** (1 texel per height sample, fixed cost regardless of biome count): encodes top material indices (up to **32 terrain materials** per terrain), blend weight, auto-slope override bit, and the **hole cutout bit**.
- **Two `Texture2DArray` atlases** (`albedo + height`, `normal + roughness/AO`), compressed via YwmaaEngine's existing **BC7** (PC) and **ASTC** (Android/Quest) encoder — zero bindless requirement, core in Vulkan, WebGPU, and browsers.
- **Scalable shader tiers:**
  - **Mobile / Quest / Web tier:** blends the top **2 layers** (minimal fetches/pixel) with optional macro tint.
  - **PC tier:** blends the top **4 layers** with **height-based sharp transitions**, **slope-gated triplanar projection** on steep cliffs (zero UV stretching), **stochastic anti-tiling**, and a **macro colormap** breaking up repetition at horizon distance.
- **Materials & stylized parity:** Outputs standard `surface` values into [materials-proposal.md](materials-proposal.md) (`fragment()`, `light()`, `ambient()`), so **PBR**, **toon/stylized**, **Blinn-Phong**, shadows, IBL, 256 point lights, AO, and VR multiview work automatically without maintaining a second lighting shader.

### Physics, Navigation & Separate Water Plugin Cooperation

- **Physics (`YPHYSICS_WORLD`):** Each resident terrain tile maps 1:1 to a Jolt `HeightFieldShape` via `yphysics_shape_create_heightfield`, respecting hole cutouts and per-cell surface material IDs (driving friction, footsteps, tire grip).
- **Navigation (`YNAV_WORLD`):** `ynav_geom_provider` streams terrain heights, slope walkability, hole cutouts, and material traversal costs into offline **Recast/Detour 3D navmesh baking** and **RTS Grid / Flow Fields** ([roadmap-navigation.md](roadmap-navigation.md)).
- **Separate Water plugin ([roadmap-water.md](roadmap-water.md)):** Water is **not** bundled inside `plugins/terrain/`. Instead, `plugins/terrain/` registers **`YTERRAIN_QUERY_API`** in the named plugin service registry, providing deterministic CPU/headless queries for:
  - `sample_height(x, z)` / `sample_normal(x, z)` / `sample_material(x, z)`
  - Shoreline depth & wetness mask hooks (lets `plugins/water/` drive shoreline foam, bank darkening, and caustics)
  - Spline riverbed carving hook (lets `plugins/water/` lower/smooth terrain beds along river splines without linking terrain internals)
  - Crater/scorch hook (lets the optional Destruction plugin, [roadmap-destruction.md](roadmap-destruction.md), depress shallow explosion craters and paint scorch splat layers without coupling)
  - Audio footsteps, vehicles, and gameplay AI reuse the exact same query interface.

### GPU-Instanced Foliage, Grass & Scatter

- Compute scatter generates instance buffers inside tiled rings around the camera driven by **height, slope, splat-layer, and painted density masks**.
- Per-tile **frustum + Hi-Z occlusion culling** writes indirect draw counts (zero CPU per-instance overhead).
- Vertex-shader **wind animation** + compact camera-centered **actor/vehicle trail bend buffer** flattens grass dynamically under feet and wheels.
- Distance **LOD crossfade / billboard impostors** and strict mobile/Quest density & shadow distance caps keep frame times predictable.

### Spline Roads, Paths & Terrain-Conforming Decals

- **Catmull-Rom / cubic Bezier splines** with per-control-point width, falloff, bank, and surface material.
- Non-destructively **conform terrain heights** (raise embankments, flatten shoulders, or carve riverbeds for `plugins/water/`), paint road/verge splat layers automatically, and generate terrain-conforming **ribbon meshes** and **decal strips** (tracks, dirt paths, cracks).

### Procedural Generation, Erosion & Editor Sculpting

- **Procedural stack:** Compute/CPU **Simplex / Perlin / Worley / fBM / ridged** noise, **hydraulic & thermal erosion**, and automatic slope/altitude/concavity mask generation feeding splat layers and foliage scatter — authored on `ui_graph.c` and saved as canonical `ytext` `.y_terrain_graph`.
- **External DCC round-trip:** Import/export **16-bit PNG**, **RAW**, and **GeoTIFF** heightmaps + control masks (Gaea, World Machine, Houdini, QGIS).
- **Editor Sculpt/Paint Suite:** Uses `INPUT_PEN_SAMPLE` stylus **pressure and tilt curves** ([roadmap-input.md](roadmap-input.md)) for raise/lower, smooth, flatten, ramp, terrace, noise/erosion, splat-layer, hole-mask, and foliage-density brushes. Dirty tiles re-upload GPU mip bounds, physics tiles, and nav dirty flags incrementally; every stroke records a compact **tile-patch delta** inside shared `yundo`.

## Steps

Each step fits roughly one session.

### 1. Generic Engine Plugin Seams & `plugins/terrain/` Skeleton (`-Dterrain=false` default)
- **Scope:** Add the minimal, domain-agnostic plugin seams in `engine/` and `editor_lib/`: `RENDER_WORLD_EXT` world-pass callback hook (shadows, HDR world, VR multiview, Hi-Z, pick), `yphysics_shape_create_heightfield` stub/seam, `ynav_geom_provider` seam, named plugin service registry, and `YEDITOR_TOOL_PLUGIN` registration hook. Create `plugins/terrain/` skeleton with `terrain_create` entry point, `terrain://` VFS mount, `-Dterrain=true|false` build option (default `false`), and reflected `TerrainWorld` component.
- **Files:** `engine/src/core/plugin_services.{h,c}`, `engine/src/renderer/render_world_ext.h`, `engine/src/physics/yphysics.h` (seam), `engine/src/nav/ynav.h` (seam), `plugins/terrain/`, `build.zig`.
- **Watch out:** Zero terrain-specific structs, enums, or `#include`s inside `engine/` or `editor_lib/`. Verify `-Dterrain=false` (default) builds identically with zero terrain code, shaders, or assets.
- **Done when:** `plugins/terrain/` loads dynamically on desktop (and as a builtin on Android/Web builds with `-Dterrain=true`), mounts `terrain://`, registers `TerrainWorld`, publishes a stub `YTERRAIN_QUERY_API`, and default `-Dterrain=false` builds are untouched.

### 2. Core Tiled CDLOD Renderer, GPU Vertex Morphing & Hole Masks
- **Scope:** Implement single- and multi-tile CDLOD quadtree selection (CPU + optional compute), shared static grid patch mesh, `R16Unorm`/`R16F` heightmaps with min/max Y mip bounds, WGSL vertex-shader displacement + continuous geomorphing, hole-mask vertex discard, frustum + Hi-Z occlusion culling, 4-cascade shadow casting with cascade LOD bias, GPU picking support, and VR multiview parity.
- **Files:** `plugins/terrain/src/terrain_cdlod.{h,c}`, `plugins/terrain/assets/shaders/terrain_cdlod.wgsl`, tests in `plugins/terrain/tests/`.
- **Watch out:** Match vertex morph range strictly to quadtree split distances so transitions never crack or pop. Verify zero hardware tessellation usage and check WebGPU + Vulkan (`--vulkan-legacy`, `--no-mdi`, and VR multiview).
- **Done when:** Multi-tile hills render crack-free with hole cutouts, accurate shadows, Hi-Z culling, and picking on Vulkan, WebGPU, and VR simulator, surviving `--stress-rebuild` and `--stress-swap` with zero leaks.

### 3. Packed Control Map, `Texture2DArray` Splatting & Quality Tiers
- **Scope:** Implement packed `R32Uint` control map (≤32 materials + blend + auto-slope + hole bits) and `Texture2DArray` (`albedo+height`, `normal+roughness/AO`) atlases compressed via BC7 (PC) and ASTC (Android/Quest). Wire terrain surface output into [materials-proposal.md](materials-proposal.md) (`fragment()`, `light()`, `ambient()`). Ship both **Mobile/Quest/Web 2-layer** and **PC 4-layer height-blend + slope-gated triplanar cliffs + stochastic anti-tiling + macro colormap** presets.
- **Files:** `plugins/terrain/src/terrain_material.{h,c}`, `plugins/terrain/assets/shaders/terrain_splat.y_shader.wgsl`, tests.
- **Watch out:** Branch around triplanar and extra layer texture samples cleanly on mobile/Web (`select()` in WGSL evaluates both sides — see [roadmap-renderer.md](roadmap-renderer.md#gotchas)). Measure frame time on Mali-G610 and Quest 3S.
- **Done when:** A 16-material PBR terrain and a stylized/toon terrain both render seamlessly with shadows, IBL, point lights, and cliff triplanar mapping on PC, with a documented 2-layer fast-tier benchmark on phone/Quest.

### 4. Open-World Tile Streaming, `.y_terrain` Format & Asset Cooker
- **Scope:** Define canonical `ytext` `.y_terrain` manifest + versioned binary tile blobs, register `ASSET_IMPORTER_PLUGIN` / cooker support (`zig build assets` generating per-target BC7/ASTC tile blobs + `ASSET_MEMORY_FOOTPRINT` / `LEVEL_MEMORY_MANIFEST`), and implement async `job_system` tile streaming with a fixed `YHEAP` / VRAM tile pool and LRU eviction.
- **Files:** `plugins/terrain/src/terrain_io.{h,c}`, `plugins/terrain/src/terrain_stream.{h,c}`, `plugins/terrain/src/terrain_cook.{h,c}`, tests.
- **Watch out:** Handle tile edge stitching (shared border texels or 1-texel apron) so adjacent streamed tiles have identical heights and normals with zero visible seams. Guarantee zero steady-state allocations while flying across tile boundaries.
- **Done when:** An 8×8+ tiled terrain cooks incrementally via `zig build assets`, streams tiles smoothly at runtime within a fixed memory cap, and reports exact CPU/VRAM bytes in `LEVEL_MEMORY_MANIFEST`.

### 5. Physics Heightfield, Navigation Hook & `YTERRAIN_QUERY_API` (Water Seam)
- **Scope:** Bind resident tiles 1:1 to Jolt `HeightFieldShape` via `yphysics_shape_create_heightfield` (hole cutouts + surface material IDs), wire `ynav_geom_provider` into Recast/Detour 3D navmesh baking and RTS Grid/Flow Fields, and implement the full headless-safe deterministic **`YTERRAIN_QUERY_API`** (`sample_height`, `sample_normal`, `sample_material`, wetness/shoreline mask read/write, riverbed carve hook).
- **Files:** `plugins/terrain/src/terrain_physics.{h,c}`, `plugins/terrain/src/terrain_nav.{h,c}`, `plugins/terrain/src/terrain_query.{h,c}`, tests.
- **Watch out:** Keep CPU height sampling mathematically identical to the GPU vertex shader's triangle diagonal split so physics contacts, footsteps, and foliage never float or sink inside steep slopes.
- **Done when:** Rigid bodies/characters walk, roll, and drop through hole cutouts accurately; Recast bakes terrain tiles; and a mock Water consumer tests height/normal/shoreline/river-carve queries headlessly with `attach_gpu = false`.

### 6. GPU-Instanced Foliage, Grass & Scatter System
- **Scope:** Implement compute scatter driven by height, slope, splat-layer, and painted density masks inside tiled camera rings. Add GPU frustum + Hi-Z occlusion culling + indirect draw, vertex-shader wind animation + actor/vehicle trail bend buffer, LOD crossfade / billboard impostors, and mobile/Quest/PC density & shadow-distance presets.
- **Files:** `plugins/terrain/src/terrain_foliage.{h,c}`, `plugins/terrain/assets/shaders/terrain_foliage*.wgsl`, benchmarks.
- **Watch out:** Avoid drawing grass shadows at long range on phones/Quest; keep WebGPU indirect buffers within binding caps and verify zero per-frame allocations.
- **Done when:** Dense grass, rocks, and trees scatter automatically across slope/biome masks, bend dynamically under wind and moving actors, cull cleanly behind hills via Hi-Z, and hit documented budgets on PC and phone/Quest.

### 7. Spline Roads, Paths & Terrain-Conforming Decals
- **Scope:** Implement Catmull-Rom / cubic Bezier terrain splines with non-destructive height conforming (embankments, flattened shoulders, riverbed carving callable by `plugins/water/`), automatic splat-layer painting along spline corridors, terrain-conforming ribbon mesh generation, and projected/conforming terrain decals.
- **Files:** `plugins/terrain/src/terrain_spline.{h,c}`, `plugins/terrain/src/terrain_decal.{h,c}`, tests.
- **Watch out:** Layer spline height modifiers deterministically by priority so intersecting roads and rivers blend cleanly without order-dependent glitches or destructive overwrite of base sculpted heights.
- **Done when:** Placing and editing a curved road flattens shoulders, paints gravel/verge layers, and conforms a ribbon mesh seamlessly; a riverbed spline carves a clean channel through `YTERRAIN_QUERY_API`.

### 8. Procedural Generation, Hydraulic/Thermal Erosion & Heightmap Import
- **Scope:** Implement compute/CPU noise stack (Simplex/Perlin/Worley/fBM/ridged), hydraulic and thermal erosion passes, automatic slope/altitude/concavity mask outputs feeding splat & foliage layers, node-graph authoring on `ui_graph.c` saved as canonical `ytext` `.y_terrain_graph`, and 16-bit PNG / RAW / GeoTIFF heightmap import/export (Gaea, World Machine, QGIS).
- **Files:** `plugins/terrain/src/terrain_proc.{h,c}`, `plugins/terrain/src/terrain_erosion.{h,c}`, `plugins/terrain/src/terrain_heightmap_io.{h,c}`, `plugins/terrain/src/panel_terrain_graph.{h,c}`, tests.
- **Watch out:** Keep seeded noise/erosion deterministic across runs and handle seam-free tile borders (halo padding) so procedural tiles stitch seamlessly across open worlds.
- **Done when:** Generating a multi-tile eroded mountain range produces matching deterministic heightmaps, exports/re-imports 16-bit heightmaps cleanly, and drives biome splats + foliage automatically.

### 9. Editor Terrain Sculpting, Painting, Pen Pressure & `yundo`
- **Scope:** Register the Terrain Tool Mode in `editor_lib` via `YEDITOR_TOOL_PLUGIN`: height brushes (raise/lower, smooth, flatten, ramp, terrace, noise/erosion), splat-layer & hole-mask brushes, foliage density brush, spline road/river handle editing, `INPUT_PEN_SAMPLE` stylus pressure/tilt curves, live incremental GPU/physics/nav tile refresh, and compact tile-patch delta `yundo` transactions.
- **Files:** `plugins/terrain/src/editor_terrain_tool.{h,c}`, `plugins/terrain/src/terrain_brush.{h,c}`, `plugins/terrain/src/terrain_undo.{h,c}`.
- **Watch out:** Group continuous drag strokes into one `yundo` transaction via `edit_started`/`edit_committed` and store only touched tile-region diffs (never snapshot the entire world per stroke).
- **Done when:** Users can sculpt, paint splats/holes/foliage, drag road splines with pen pressure, undo/redo multi-tile strokes cleanly, and save canonical `.y_terrain` + `.y_scene` files.

## Later / Backlog (Post-v1)

- **Runtime Virtual Texturing (RVT) optional PC tier:** GPU feedback + page-table cache baking unlimited terrain layers, spline roads, and runtime decals on PC while keeping `Texture2DArray` splatting on mobile/Quest/Web.
- **Volumetric / Voxel caves & overhangs:** Dual Contouring / Marching Cubes chunks attached to heightfield hole regions for true overhangs, arches, and runtime digging.
- **Separate Water Plugin ([roadmap-water.md](roadmap-water.md)):** Optional out-of-tree-capable plugin (`plugins/water/`) consuming `YTERRAIN_QUERY_API` for oceans, lakes, spline rivers, shoreline foam, underwater caustics, and Jolt buoyancy.
- **Separate Destruction Plugin ([roadmap-destruction.md](roadmap-destruction.md)):** Optional out-of-tree-capable plugin (`plugins/destruction/`) optionally calling `YTERRAIN_QUERY_API` for explosion craters and scorch splats.
- **Runtime terrain deformation & networking:** Dynamic craters, footprints, and trenching with dirty-tile delta replication over `ynet` ([roadmap-networking.md](roadmap-networking.md)).
- **Planetary / spherical terrain mode:** Cube-sphere quadtree + floating-origin rebasing for space-to-ground worlds.

## What other engines do

| Engine | Approach | Worth taking |
|---|---|---|
| **Unreal Landscape** | Tiled heightfield chunks + layer splatting baseline; optional PC RVT; landscape splines | Tiled LOD chunks, spline road/riverbed carving, optional PC-only RVT tier |
| **Godot `Terrain3D`** | Optional plugin (not core), packed control map + `Texture2DArray`, hole cutouts, GPU instanced scatter | Strict plugin isolation, packed control map + `Texture2DArray` fixed fetch cost |
| **Unity Terrain (+ MicroSplat)** | Heightfield + brush suite; serious PC/mobile projects adopt `Texture2DArray` splatting & height-blending | Height-blended splat transitions, brush UX, and avoiding multi-pass RGBA splat explosion |

## Decisions

- **Strict external-plugin ABI under `plugins/terrain/`, off by default** (owner, 2026-12-25): `-Dterrain=false` default, enabled per project in `project.yproj` `[plugins]` or `-Dterrain=true`. Zero terrain-specific code in `engine/`; interacts strictly via generic public seams so it stays CI-tested in-repo yet can move out-of-tree anytime.
- **Streamed Tiled CDLOD geometry model** (owner, 2026-12-25): quadtree heightfield regions + continuous GPU vertex morphing + hole masks (scales cleanly across Mali-G610 phones, Quest 3S VR multiview, WebGPU/Web, and high-end PC; voxel caves post-v1).
- **Packed Control Map + `Texture2DArray` texturing & shading** (owner, 2026-12-25): up to 32 materials with fixed per-pixel cost — 2-layer ASTC fast path on mobile/Quest/Web and 4-layer height-blended + triplanar cliffs + stochastic anti-tiling + macro colormap BC7 path on PC, plugged into `materials-proposal.md` for PBR + stylized parity; optional PC RVT post-v1.
- **Full v1 terrain plugin scope + separate Water plugin** (owner, 2026-12-25): core rendering, splat shading, Jolt/Recast hooks, GPU-instanced foliage/grass/wind, spline roads & decals, Editor sculpting/painting with pen pressure + `yundo`, and procedural noise/erosion + heightmap I/O. Water (lakes, rivers, ocean) will ship as its own separate optional plugin (`plugins/water/`) cooperating via `YTERRAIN_QUERY_API`.
