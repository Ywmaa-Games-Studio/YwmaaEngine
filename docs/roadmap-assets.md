# Asset System Roadmap

How YwmaaEngine identifies, imports, cooks, caches, hot-reloads, packages, and exchanges assets with external DCC tools (**glTF**, **USD**, **`.blend`**) so the Editor and every runtime target (Linux, Windows, macOS, Android, Quest, Web, headless) share one pipeline.

**After each finished step:** update this file (remove the finished step, record results in `docs/assets-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

One shared **`ASSET_DOC`** pipeline powers both **offline cooking** (`zig build assets` / Editor) and **dynamic runtime importing** (enabled by default in the engine, just like Godot, and stripped cleanly with `-Druntime-importers=false` for lean shipped or small-device builds):

```text
Authoring / Editor / CLI Cooker (`zig build assets`)  [+ default runtime when -Druntime-importers=true]
  assets/ (clean source files: .gltf/.glb, .usda/.usdc/.usdz, .blend, .obj, .png/.ktx2, .wgsl, .wav)
  + native text assets (.y_material, .y_scene, .y_prefab) + .import sidecars
        │
        ├── Core importers (in engine by default): cgltf (glTF/GLB), .obj, images, native text
        ├── Optional/external plugins: Blender bridge (.blend), tinyusdz / OpenUSD (-Dusd=true)
        ▼
  ASSET_DOC (engine-neutral CPU interchange IR: nodes, meshes, materials, textures,
             skeletons, animations, cameras, lights, custom properties, up-axis & units)
        │
        ├── Reverse path (Exporters): Engine scene/assets ──► ASSET_DOC ──► .glb/.gltf, .usda/.usdc/.usdz
        ▼
  Cooker (normalize axes/units, tangents, LODs, BC7/ASTC compression per target,
          memory analyzer → ASSET_MEMORY_FOOTPRINT & LEVEL_MEMORY_MANIFEST)
        ▼
  .ywmaa/cache/<uuid>.<target>  +  asset_registry index  (gitignored)

Runtime (Game / Phone / Quest / Web / Headless)
  Package-scoped VFS (engine://, res://, cache://, user://, plugin/DLC .ypak mounts)
        ▼
  asset_registry (ASSET_ID ↔ path ↔ cooked blob ↔ footprint) + interned u64 yname
        ▼
  Pre-flight check (LEVEL_MEMORY_MANIFEST vs budgets/VRAM)
  → exact-sized level LINEAR_ALLOCATOR / shared YHEAP + typed ASSET_HANDLEs
        ▼
  Loads cooked binary/native blobs (RESOURCE_MAGIC); with -Druntime-importers=true,
  falls back to importing raw .glb/.obj/.png dynamically on demand (mods, UGC, tools)
```

## Constraints

- **Lean runtime option (importers on by default):** Lightweight core importers (glTF/GLB, `.obj`, images, native text) share one `ASSET_DOC` module linked into the engine **by default** (so apps/games can load raw `.glb`/`.png` dynamically at runtime, like Godot). Shipped/lean/small-device builds opt out with **`-Druntime-importers=false`** (automatic on `YPLATFORM_NONE`) to load strictly cooked blobs (`RESOURCE_MAGIC`) with zero importer/encoder bloat. Heavy external plugins (**OpenUSD** via `-Dusd=true`, **Blender headless bridge** on desktop) are always optional plugins.
- **Source-control-first design:** Source files stay untouched in `assets/`. Committed text files (`.import` sidecars, `.y_material`, `.y_scene`, `.y_prefab`, `.shadercfg`) use **one unified canonical text format** (sorted keys, `[ext_resource]`, `[sub_resource]`, omitted defaults, UTF-8/LF, zero machine-local state, zero central manifest merge hotspots). `.ywmaa/cache/` and `.ywmaa/local.cfg` are gitignored.
- **Rename/move-safe references:** References store a 128-bit `ASSET_ID` (UUID) as primary key plus a human-readable `res://` path hint (like Godot 4's `uid://` + `res://`).
- **Deterministic, incremental cooking:** Cache keys combine source content hash + `.import` settings hash + target platform (`pc`, `android`, `quest`, `web`, `headless`). Unchanged files never re-cook.
- **Multi-platform outputs:** One source asset cooks to different target blobs (e.g., BC7 for PC, ASTC for Android/Quest, uncompressed/fallback for Web, metadata-only for headless).
- **Zero steady-state heap allocations:** Handle lookup and streaming integrate with `POOL_ALLOCATOR`, `ALLOCATOR`, `job_system`, and `YMEMORY_DEBUG`.

## How it works now

| Part | What it does |
|---|---|
| [resource_system.h](../engine/src/systems/resource_system.h) | Loader-by-type registry (`RESOURCE_LOADER`), loads directly by raw relative path under `asset_base_path` |
| [resource_types.h](../engine/src/resources/resource_types.h) | `RESOURCE_MAGIC` (`0xcafef00d`), `RESOURCE_HEADER`, and `E_RESOURCE_TYPE` enum |
| [mesh_loader.c](../engine/src/resources/loaders/mesh_loader.c) | Imports `.obj`/`.gltf`/`.glb` (vendored `cgltf.h`) at runtime under `import_mutex` and writes `.y_mesh` / `.y_material` beside source files |
| [image_loader.c](../engine/src/resources/loaders/image_loader.c) | Decodes images via `stb_image` and generates mipmaps at runtime |
| [material_loader.c](../engine/src/resources/loaders/material_loader.c) | Parses key-value `.y_material` text files (shader, diffuse color, diffuse/specular/normal map names) |
| [shader_loader.c](../engine/src/resources/loaders/shader_loader.c) | Loads `.shadercfg` and `.wgsl`/`.spv` sources |
| [simple_scene_loader.c](../engine/src/resources/loaders/simple_scene_loader.c) | Parses section-based `.y_simple_scene` text files (`!version`, `[mesh]`, `[point_light]`, `[skybox]`) |
| [system_font_loader.c](../engine/src/resources/loaders/system_font_loader.c) | Loads TrueType / bitmap font assets |
| [filesystem.h](../engine/src/io/filesystem.h) | Direct OS file I/O; no virtual mount points (`res://`) or archive (`.ypak`) backend yet |
| [uuid.h](../engine/src/core/uuid.h) | Generates 36-char UUID strings (`uuid`); no compact binary 128-bit `ASSET_ID` yet |
| `engine/src/systems/{texture,material,geometry,shader,animation}_system.{h,c}` | String-keyed refcounted runtime resource caches |

**What's missing for an Editor:**
- String paths break whenever a file is moved or renamed.
- No `.import` sidecars to store per-file import settings (mipmaps, sRGB vs. normal map, scale, compression, LODs).
- No sub-asset IDs (one `.gltf`/`.usd`/`.blend` holds many meshes, materials, skeletons, animations, and textures).
- Importing runs inside the runtime next to source files instead of an offline/editor cooker writing to a cache.
- No virtual filesystem (VFS) or `.ypak` archive packaging for shipped builds.
- No file-watcher hot-reload or in-place GPU/resource swap.
- No DCC export path (glTF / USD) from scenes or assets.

## Core Design

### Godot-style source + sidecar + cache (why not Unreal `.uasset`)

| | **Unreal (`.uasset`)** | **Godot 4 / Unity (source + `.import` + cache)** |
|---|---|---|
| On disk | Imported into opaque binary `.uasset` files | Source files stay clean + tiny text `.import` sidecar + gitignored `.ywmaa/cache/` |
| Git / diffs | Hard to diff/merge; needs binary redirectors on rename | Clean text diffs for `.import`, `.y_material`, `.y_scene`, `.y_prefab` |
| Fit for YwmaaEngine | Heavy serialization stack; fights minimal C/Zig design | **Chosen** — extends existing `.y_mesh` / `.y_material` / `RESOURCE_MAGIC` and `uuid.h` |

### Asset Identity (`ASSET_ID`) & Sub-Assets

Every asset is identified by a compact 128-bit `ASSET_ID` (`struct { u64 lo, hi; }`), formatted as a canonical 36-char UUID string in text files.

**Native text assets** (`.y_material`, `.y_scene`, `.y_prefab`, `.shadercfg`) embed `id = "<uuid>"` directly in their header — avoiding Godot 4.4's extra `.uid` sidecar clutter. **Only external source files** (`.png`, `.glb`, `.usd`, `.blend`, `.wav`, `.ttf`) carry a `.import` sidecar.

Container formats (`.gltf`, `.glb`, `.usd`, `.blend`) produce multiple **sub-assets** from one source file — scene/prefab, meshes, materials, skeletons, animations, and embedded textures. Each sub-asset gets its own stable `ASSET_ID` recorded in the source file's `.import` sidecar, keyed by deterministic logical path (e.g., `mesh:Body`, `mat:Bark`, `anim:Run`). Re-exporting from Blender preserves every UUID so scene and material references never break.

Example `assets/models/fox.glb.import` (declarative only — hashes and tool versions live in gitignored `.ywmaa/cache/`):

```ini
!version = 1
id = "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c"
type = "model"
importer = "gltf"

[settings]
scale = 1.0
generate_tangents = true
generate_lods = false
import_animations = true
extract_materials = false

[sub_assets]
anim:Run = "5f607182-93a4-4bc5-d6e7-e8f90a1b2c3d"
mat:FoxMat = "3d4e5f60-7182-49a3-b4c5-d6e7e8f90a1b"
mesh:Fox = "2c3d4e5f-6071-4892-a3b4-c5d6e7e8f90a"
scene:Fox = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9"
skel:Armature = "4e5f6071-8293-4ab4-c5d6-e7e8f90a1b2c"

[sub_asset_overrides]
anim:Run.loop = false
mat:FoxMat.material = "res://materials/fox_fur.y_material"
```

Native text files (`.y_scene`, `.y_prefab`, `.y_material`) declare external references once in a sorted `[ext_resource]` header (Godot `.tscn`/`.tres` style) with both `id` and `res://` path hint, plus optional inline `[sub_resource]` blocks for small one-off data that can later be promoted to an external asset:

```ini
!version = 1
id = "a1b2c3d4-e5f6-4789-9abc-def012345678"

[ext_resource]
1 = { id = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9", path = "res://models/fox.glb" }
2 = { id = "7c8d9e0f-1a2b-4c3d-8e4f-5a6b7c8d9e0f", path = "res://materials/fox_fur.y_material" }

[sub_resource]
local_curve = { type = "curve", keys = [0.0, 0.5, 1.0] }
```

This lets the dependency scanner and cook-time Memory Analyzer build the full dependency DAG from the header block alone without parsing the whole file, while keeping `git diff` readable.

### Source-Control-Friendly Design

Every file format and tool in the asset pipeline is designed so Git diffs stay tiny, merges rarely conflict, and teams never fight machine-local churn:

- **Strict committed vs. gitignored boundary:**
  - *Committed:* clean source assets, declarative `.import` sidecars (external files only), native text `.y_scene` / `.y_prefab` / `.y_material` / `.shadercfg`, and `.yignore`.
  - *Gitignored:* `.ywmaa/cache/` (cooked blobs, source/settings hashes, detected Blender version, binary registry index, thumbnails, temp exports) and `.ywmaa/local.cfg` (local Blender path, machine-specific editor preferences, viewport camera state).
- **Zero-noise deterministic text serialization:**
  - Keys, `[ext_resource]`, `[sub_assets]`, and `[sub_asset_overrides]` are always written in sorted canonical order (never hashtable iteration order).
  - Default values are omitted (delta serialization), so adding a new engine property never dirties untouched assets.
  - Canonical float formatting (no `-0.0`, shortest exact round-trip precision), UTF-8, LF (`\n`) line endings on every OS, and a single trailing newline.
  - Never write `mtime`, content hashes, absolute paths, usernames, or editor camera state into tracked files — re-saving an unchanged asset or editing a binary `.glb` produces a **zero-line diff**.
- **Zero merge hotspots:**
  - Decentralized per-file `.import` sidecars (no central committed manifest like Kohi's `asset_manifest.kson`) — two people adding different assets never touch the same file.
  - **Inherited scenes / delta prefabs:** imported `.glb`/`.blend`/`.usd` models stay read-only base scenes; `fox.y_prefab` inherits from `fox.glb` and stores only overrides and extra components so artist re-exports and gameplay edits don't collide.
  - **Inline `[sub_resource]` promotion:** keep tiny one-off tweaks inline to avoid file spam, and promote to an external `ASSET_ID` with one click when reused.
- **Readable diffs & safe file operations:**
  - Dual `id` + `path` in `[ext_resource]` gives reviewers human-readable diffs while keeping references safe across renames/moves.
  - `.yignore` (Godot's `.gdignore`) lets artists keep raw WIP/reference folders inside the repo without the scanner, cooker, or exporter touching them.
  - Duplicate-UUID detection catches accidental OS copy-paste of a file plus its `.import` and offers a one-click re-UUID fix in the Editor.
  - Clean **Git LFS** boundary: binary source assets (`.glb`, `.usd`, `.blend`, `.png`, `.wav`) route cleanly through `.gitattributes` LFS while all sidecars, scenes, prefabs, and materials stay plain mergeable text.

### Engine-Neutral Interchange IR (`ASSET_DOC`)

Importers and exporters never convert straight from one file format to another. Both directions meet at one CPU document (`ASSET_DOC`):

- **Contents:** node hierarchy (`TRS` + parent index + visibility + tags), meshes (positions, normals, tangents, UVs, vertex colors, skin weights/indices, submesh ranges, bounds), materials (PBR metallic-roughness, emissive, AO, alpha mode/cutout, texture refs), textures (image refs or embedded bytes, color space, sampler hints), skeletons (joints, inverse bind matrices, hierarchy), animations (tracks, interpolation, target node/joint), cameras, lights (directional, point, spot), custom properties, and source coordinate/unit metadata.
- **Single-point normalization:** The cooker converts every `ASSET_DOC` into YwmaaEngine's canonical space (**right-handed, Y-up, meters**):
  - **glTF 2.0:** right-handed, Y-up, meters (no axis conversion needed).
  - **`.blend`:** right-handed, Z-up, meters (convert Z-up → Y-up).
  - **USD:** honor stage metadata (`upAxis` = `Y` or `Z`, `metersPerUnit`).

### Pluggable Format Strategy (glTF, USD, `.blend`)

All importers and exporters sit behind C plugin vtables (`ASSET_IMPORTER_PLUGIN` / `ASSET_EXPORTER_PLUGIN`) registered with the asset cooker / editor — mirroring the engine's existing renderer and UI plugin pattern:

1. **glTF 2.0 (import + export) — built into the asset tool:**
   - Reuses vendored `cgltf.h` for import and adds `cgltf_write.h` (or a small C writer) for export.
   - Baseline interchange format for the cooker, automated round-trip tests, and DCC hand-offs.
2. **`.blend` (import):**
   - **Phase A (primary):** headless Blender bridge (`blender --background --python export_gltf.py -- <in.blend> <out.glb>`), then feed the `.glb` into the glTF importer → `ASSET_DOC`. Version-proof across Blender 3.x/4.x/5.x, preserves modifiers, Geometry Nodes, Principled BSDF, armatures, and actions. Cache key includes both `.blend` hash and detected Blender version so Blender only runs when the file changes.
   - **Phase B (optional/later):** native C SDNA reader for raw meshes/transforms when Blender is not installed (no modifiers, Geometry Nodes, or shader node evaluation).
3. **OpenUSD (`.usda`, `.usdc`, `.usdz`, import + export) — isolated plugin:**
   - Kept behind `ASSET_IMPORTER_PLUGIN` / `ASSET_EXPORTER_PLUGIN` so core builds stay fast and dependency-free.
   - **Phase A:** lightweight `tinyusdz` plugin (C++14, minimal dependencies) for `.usda`, `.usdc`, and `.usdz` reading/writing into/from `ASSET_DOC`.
   - **Phase B (optional/later):** full OpenUSD plugin backend if full composition arcs (sublayers, variants, payloads, overrides, MaterialX, Hydra) are needed.

### Cook-Time Memory Analyzer & Deterministic Level Arenas

Because cooking already inspects every vertex, texture mip, skeleton, animation, and dependency, it can compute exact **per-target** memory footprints offline — turning level loading into a single deterministic arena allocation with zero heap growths, zero fragmentation, and O(1) unload.

- **Per-asset `ASSET_MEMORY_FOOTPRINT`** (written into every cooked binary header and into `asset_registry`, per target since PC BC7 ≠ Android/Quest ASTC):
  - `cpu_persistent_bytes`: aligned size of everything retained in RAM (mesh metadata, skeletons, animations, collision shapes, material/scene structs, `darray` headers + padding).
  - `cpu_load_scratch_bytes`: peak transient memory needed while reading/decompressing (sizes `scratch_arena` / staging buffers).
  - GPU VRAM buckets: vertex buffer, index buffer, skinning buffers, and full texture mip chain for that target's compressed format.
  - Pool / slot counts: geometries, materials, textures, skeletons, bones, lights (so `POOL_ALLOCATOR`s and `RENDER_SCENE` tables can be pre-sized too).
- **Per-level `LEVEL_MEMORY_MANIFEST`** (stored at the start of cooked `.y_scene` / `.ypak`):
  - Computed by walking the scene's deduplicated `ASSET_ID` dependency DAG — shared assets (e.g., 200 trees sharing one mesh/bark texture) are counted **once**, plus `200×` per-instance transform/slot bytes.
  - Records `level_cpu_bytes` (exact level arena size + alignment slack), `level_scratch_peak_bytes` (max across concurrent load jobs, not sum), `level_vram_bytes` (by bucket), and exact slot counts (`instances`, `meshes`, `materials`, `textures`, `lights`).
- **Deterministic load & unload lifecycle:**
  1. **Pre-flight budget check:** read the tiny `LEVEL_MEMORY_MANIFEST` and check against `ymemory_get_tag_budget()` and `renderer_vram_budget_get()` *before* loading (fail cleanly or lower mip bias/LOD on phones/Quest instead of running out mid-load).
  2. **Single-block allocation:** allocate one exact-sized `LINEAR_ALLOCATOR` for immutable level assets (plus an optional fixed-size `YHEAP` for dynamic level entities), pass `allocator_linear()` / `allocator_yheap()` into loaders, and lock the immutable arena once loaded.
  3. **O(1) unload:** wait for the in-flight frame fence, release GPU handles, and destroy/rewind the level arena in one call — zero fragmentation, zero leaked blocks.
- **3 lifetime tiers (handling overlapping / streamed levels):** assets referenced by more than one active level cannot live inside a single level's linear arena. The dependency graph classifies them automatically:
  1. **Persistent arena:** engine, UI, player, global shaders.
  2. **Shared asset `YHEAP` (refcounted):** assets shared across multiple levels or streamed zones.
  3. **Level-exclusive `LINEAR_ALLOCATOR`:** assets used only by one level — one block in, one call out.
- **Editor feedback:** Asset Browser and Inspector display per-target cost directly on import (e.g., CPU bytes, PC BC7 vs. Quest ASTC VRAM) and warn when an asset exceeds a level's budget.

### Boundary with Scenes, Materials & Editor

- **Scenes & prefabs:** Native text `.y_scene` and `.y_prefab` (see [roadmap-scenes.md](roadmap-scenes.md)) store `ASSET_ID` plus an optional `res://` path hint inside `[ext_resource]`.
- **Project manifest:** `project.yproj` (see [roadmap-editor.md](roadmap-editor.md)) uses the same `ytext` format and references the entry scene by `ASSET_ID`.
- **Renderer integration:** Renderer Step 4/5 (fuller PBR materials, emissive, AO, alpha cutout, custom shaders) and Step 6 (BC7/ASTC compressed textures) plug directly into `ASSET_DOC` and target-specific cooking.
- **Editor integration:** The Asset Browser ([roadmap-editor.md](roadmap-editor.md)) reads `asset_registry` (types, thumbnails, dependency counts, "used by" warnings on delete, drag-and-drop by `ASSET_ID`). The Inspector edits both scene objects and `.import`/`.y_material` files through the same `YPROPERTY_DESC` reflection schema.

## Steps

Each step fits roughly one session.

### 1. Package-scoped VFS, 128-bit `ASSET_ID`, and interned `yname`
- **Scope:** Add a package-scoped mount table (`engine://`, `res://`, `cache://`, `user://`, plus named plugin/package mounts) over OS files, Android APK assets, and Web, behind `filesystem_open` / `vfs_*`. Add compact 128-bit `ASSET_ID` (`{ u64 lo, hi; }`) with parse/format/hash/compare helpers in `core/uuid.{h,c}` (keeping existing string `uuid` compatible). Add interned `u64` `yname` (`core/yname.{h,c}`, Kohi `kname`-style) for fast runtime node, bone, sub-asset, and shader-parameter comparisons without replacing `ASSET_ID` for asset references.
- **Files:** `engine/src/io/vfs.{h,c}`, `engine/src/io/filesystem.{h,c}`, `engine/src/core/uuid.{h,c}`, `engine/src/core/yname.{h,c}`, tests in `test/src/io/` and `test/src/core/`.
- **Watch out:** Keep `res://` normalized (forward slashes, no `..` escape) across Linux, Windows, Android, and Web; avoid heap allocation on hot path lookups.
- **Done when:** Existing loaders resolve paths through `res://` / `engine://` without changing behavior, `ASSET_ID` round-trips cleanly (zero/invalid IDs, formatting, hashing), and `yname` interns/compares strings identically across threads.

### 2. Unified text format, `.import` sidecars, sub-assets, and Asset Registry
- **Scope:** Build one small, canonical structured text parser/writer (inspired by Kohi's KSON and Godot's `.tscn`/`.tres`: nested blocks, arrays, strings, numbers, sorted keys, default omission, UTF-8/LF) shared by `.import`, `.y_material`, `.y_scene`, and `.y_prefab`. Define `.import` sidecars (primary UUID, importer name, `[settings]`, `[sub_assets]`, and non-destructive `[sub_asset_overrides]` — no hashes or machine-local state). Support embedded `id` headers in native text files, fast `[ext_resource]` header dependency scanning, inline `[sub_resource]` blocks, and `.yignore` directory skipping. Build `asset_registry` mapping `ASSET_ID ↔ res:// path ↔ type ↔ cooked path ↔ dependencies`, populated by scanning `assets/` in dev/editor or loading a compact binary index in shipped builds.
- **Files:** `engine/src/core/ytext.{h,c}` (unified text format), `engine/src/assets/asset_types.h`, `engine/src/assets/asset_import.{h,c}`, `engine/src/assets/asset_registry.{h,c}`, tests in `test/src/assets/`.
- **Watch out:** Moving/renaming a file together with its `.import` keeps every `ASSET_ID` intact. If a `.import` is missing, generate one with a fresh UUID (dev/editor mode only). Re-saving an unchanged file must produce zero diff bytes.
- **Done when:** Scanning `assets/` produces stable UUIDs for assets and sub-assets, skips `.yignore` folders, parses `[ext_resource]`/`[sub_resource]` headers, preserves `[sub_asset_overrides]`, updates the registry on rename without changing IDs, and logs a clear error on duplicate UUIDs.

### 3. `ASSET_DOC` interchange IR, Asset Cooker (`zig build assets`), & optional runtime importers
- **Scope:** Define `ASSET_DOC` and the `ASSET_IMPORTER_PLUGIN` / `ASSET_EXPORTER_PLUGIN` C ABI. Build a shared importer/cooker module (`engine/src/assets/`) plus the standalone CLI cooker (`asset_tool` via `zig build assets`) that reads source files + `.import` sidecars, converts via importers into `ASSET_DOC`, normalizes coordinates/units, runs the memory analyzer to compute `ASSET_MEMORY_FOOTPRINT` per target, and writes versioned binary blobs (`RESOURCE_MAGIC` + footprint header) into `.ywmaa/cache/<uuid>.<target>` plus the registry index and cache hash manifest. Core lightweight importers (`.obj`, images, `.y_material`, and glTF/GLB in Step 6) are linked into the engine **by default** (`-Druntime-importers=true`, Godot-style dynamic runtime import) and compiled out cleanly with **`-Druntime-importers=false`** (automatic on `YPLATFORM_NONE`).
- **Files:** `engine/src/assets/asset_doc.{h,c}`, `engine/src/assets/asset_plugin.h`, `tools/asset_cooker/`, `build.zig`.
- **Watch out:** Store source content hash, `.import` settings hash, and tool/Blender version strictly in `.ywmaa/cache/` (never in committed `.import` files) so unchanged files skip re-cooking without dirtying Git. Ensure `-Druntime-importers=false` links with zero `cgltf`/`stb_image`/encoder symbols.
- **Done when:** `zig build assets -- --target=pc` cooks Sponza and test models into `.ywmaa/cache/` with accurate per-asset `ASSET_MEMORY_FOOTPRINT` metadata incrementally (second run cooks 0 files); default runtime builds can load raw assets dynamically via `ASSET_DOC`; and `-Druntime-importers=false` builds and runs strictly from cooked blobs.

### 4. Typed generational `ASSET_HANDLE`s, async loading, and hot-reload
- **Scope:** Wrap runtime assets in typed generational handles (`ASSET_HANDLE` / `MESH_HANDLE` / `TEXTURE_HANDLE` / `MATERIAL_HANDLE`) backed by `POOL_ALLOCATOR`, refcounting, placeholder fallback assets while `job_system` streams asynchronously, and safe in-place replacement when a file changes on disk (file watcher triggers re-cook → swap).
- **Files:** `engine/src/systems/asset_system.{h,c}`, `engine/src/systems/{texture,material,geometry}_system.c`, platform file-watcher hook, `test/src/assets/`.
- **Watch out:** Handle replacement must never free GPU/CPU resources while a frame is still referencing them (defer via frame fence/retirement queue). Keep steady-state frame allocations at zero.
- **Done when:** Modifying a texture or `.y_material` while the testbed runs re-cooks and updates visibly without restart, leaks, or validation errors, and stale handles fail safely.

### 5. Dependency graph, `.ypak` packaging, level memory manifests, and game export
- **Scope:** Record `ASSET_ID` dependency edges in `asset_registry` (scene → mesh → material → texture, prefab → nested prefab). Walk the deduplicated dependency DAG to classify level-exclusive vs. shared assets and emit a `LEVEL_MEMORY_MANIFEST` per scene/level (CPU arena size, peak load scratch, VRAM buckets, slot counts) into the cooked `.y_scene` / `.ypak`. Add a `.ypak` archive format (header + binary `ASSET_ID` table + manifests + compressed/stored cooked blobs) mounted by VFS at runtime. Add `zig build assets -- --pack --target=<pc|android|quest|web>` to emit only reachable assets and the runtime index.
- **Files:** `engine/src/io/vfs_pak.{h,c}`, `tools/asset_cooker/pak_writer.c`, `tools/asset_cooker/memory_analyzer.c`, `build.zig`, tests in `test/src/io/`.
- **Watch out:** Coordinate with **Memory Roadmap Step 4** (static `LEVEL_MEMORY_MANIFEST` sizes asset/level arenas deterministically, while runtime profiles cover dynamic gameplay/frame allocations) and support patch/DLC override mounts later by stacking `.ypak` priorities.
- **Done when:** The testbed launches, pre-flight checks the manifest, loads Sponza strictly from a single `.ypak` archive into an exact-sized level `LINEAR_ALLOCATOR` with **0 heap growths**, unloads it cleanly in O(1) after the frame fence, and runs with zero loose files under `assets/`.

### 6. Full glTF 2.0 import & export
- **Scope:** Move full glTF/GLB import (including full PBR metallic-roughness, emissive, AO, alpha mode, cameras, lights, skins, animations, and sub-asset UUID preservation) into the `gltf` importer plugin targeting `ASSET_DOC`. Implement the `gltf` exporter plugin (`ASSET_DOC` → `.glb` / `.gltf` + `.bin`).
- **Files:** `tools/asset_cooker/plugins/gltf_plugin.{h,c}`, `engine/src/assets/asset_doc.{h,c}`, round-trip tests.
- **Watch out:** Preserve original node/mesh/material names so sub-asset UUID keys in `.import` remain deterministic across DCC re-exports.
- **Done when:** Sample glTF models (including animated characters and PBR materials) import into `.ywmaa/cache/`, and exporting an `ASSET_DOC` to `.glb` and re-importing produces matching hierarchy, geometry, materials, and animations.

### 7. `.blend` import via headless Blender bridge
- **Scope:** Add a `blend` importer plugin that locates Blender (`PATH`, env var, or gitignored `.ywmaa/local.cfg` — never in tracked files), runs a small bundled Python script (`blender --background --python ...`) to export a temp `.glb`, and feeds it through the glTF importer into `ASSET_DOC`. Store the detected Blender version string in the `.ywmaa/cache/` key (not in `.import`).
- **Files:** `tools/asset_cooker/plugins/blend_plugin.{h,c}`, `tools/asset_cooker/scripts/blender_export_gltf.py`.
- **Watch out:** Support exporting selected collections or skipping hidden/helper objects via `[settings]` in `.import`. Fail with a clear actionable error when Blender isn't installed (never crash or silently drop assets). Clean up temp files even on export failure.
- **Done when:** Dropping a `.blend` file with a rigged mesh, Principled BSDF material, and action into `assets/` cooks cleanly, preserves sub-asset UUIDs across edits, and skips re-running Blender when unchanged.

### 8. OpenUSD (`.usda`, `.usdc`, `.usdz`) import & export
- **Scope:** Add an isolated optional `usd` plugin implementing `ASSET_IMPORTER_PLUGIN` / `ASSET_EXPORTER_PLUGIN`, built only when `-Dusd=true` (keeping default builds fast). Start with `tinyusdz` for `.usda`, `.usdc`, and `.usdz` reading/writing into/from `ASSET_DOC`, including `upAxis` and `metersPerUnit` normalization, meshes, UsdPreviewSurface materials, transforms, lights, cameras, and skeletal animations where supported.
- **Files:** `tools/asset_cooker/plugins/usd_plugin.{h,cpp}`, `build.zig`, USD round-trip tests.
- **Watch out:** Keep the plugin boundary pure C ABI (`extern "C"`) so C++ dependencies never leak into the engine. Leave room for a full OpenUSD backend later if layered composition, variants, payloads, or MaterialX are required.
- **Done when:** Sample `.usda`/`.usdc`/`.usdz` scenes import cleanly into `ASSET_DOC` (both Y-up and Z-up normalized to Y-up meters), export back to `.usda`/`.usdc`, and default builds without `-Dusd=true` remain unchanged.

## Later / Backlog

- **Native C `.blend` SDNA fallback reader:** read raw meshes/transforms directly from `.blend` without requiring Blender installed (limited: no modifiers, Geometry Nodes, or shader evaluation).
- **Full OpenUSD composition:** sublayers, variants, payloads, overrides, MaterialX, and live collaborative sync.
- **Editor Asset Browser thumbnail cache:** render previews of meshes, materials, and prefabs into `.ywmaa/cache/thumbs/<uuid>.png`.
- **Patch / DLC `.ypak` overlays:** stack archives by priority so updates override base assets by `ASSET_ID`.
- **Progressive streaming:** mip-level texture streaming and mesh LOD streaming (pairs with [Renderer Roadmap](roadmap-renderer.md) Steps 6 and 10).
- **Audio & video importers:** plug into `ASSET_IMPORTER_PLUGIN` once Audio and Video land in [Engine Roadmap](roadmap-engine.md).

## What other engines do

| Engine | Approach | Worth taking |
|---|---|---|
| **Godot 4** | Source files + text `.import` sidecars + `uid://` + `.godot/imported/` cache; Blender imported via headless glTF bridge | Sidecars, `uid://` + `res://` dual refs, sub-assets, and Blender→glTF bridge |
| **Unreal** | Opaque binary `.uasset` packages + Interchange Framework (neutral IR for glTF/USD/FBX) | Interchange IR (`ASSET_DOC`) decoupling importers/exporters from engine types |
| **Unity** | Source files + `.meta` GUID sidecars + `Library/` artifact cache + Addressables | Clean Git diffs and GUID-based dependency tracking / asset packs |
| **Bevy** | `AssetServer` + typed generational `Handle<T>` + `AssetProcessor` + `.meta` files | Typed handles, async loading, and clean hot-reload semantics |

## Decisions

- **Unified canonical text format (`ytext`)** (owner, 2026-12-25): Godot-style `[section]` blocks (`[ext_resource]`, `[sub_resource]`, `[settings]`, `[entity]`) with sorted `key = value` and inline `{ ... }` / `[ ... ]` literals, omitted defaults, and UTF-8/LF — shared by `.import`, `.y_material`, `.y_scene`, `.y_prefab`, and `project.yproj`.
- **Package-scoped VFS mounts & `yname`** (owner, 2026-12-25): named mounts (`engine://`, `res://`, plugins, `.ypak` overlays) over one VFS layer, plus interned `u64` `yname` (Kohi `kname`-style) for runtime node/bone/sub-asset/parameter names while assets use 128-bit `ASSET_ID` + `res://` path hints.
- **Runtime importers enabled by default, optional to exclude** (owner, 2026-12-25): core importers share the `ASSET_DOC` pipeline and stay in the engine by default (`-Druntime-importers=true`) so apps can import `.glb`/images dynamically at runtime (like Godot); `-Druntime-importers=false` (automatic on `YPLATFORM_NONE`) strips them for lean cooked-only builds.
- **Source-control-first sidecars & Godot patterns** (owner, 2026-12-25): commit declarative `.import` sidecars (external files only; native text files embed `id`), `.yignore` folders, non-destructive `[sub_asset_overrides]`, and inherited delta prefabs; gitignore `.ywmaa/cache/` (hashes, cooked blobs, registry index, Blender version) and `.ywmaa/local.cfg` (local tool paths, editor prefs); route source binaries through Git LFS.
- **Pluggable DCC format strategy** (owner, 2026-12-25): built-in glTF 2.0 import/export (`cgltf.h` + writer), headless Blender→glTF bridge for `.blend`, and optional `-Dusd=true` C-ABI plugin starting with `tinyusdz` for OpenUSD (`.usda`/`.usdc`/`.usdz`).
