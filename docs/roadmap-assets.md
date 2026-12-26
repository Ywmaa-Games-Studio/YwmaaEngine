# Asset System Roadmap

How YwmaaEngine identifies, imports, cooks, caches, hot-reloads, packages, and exchanges assets with external DCC tools (**glTF**, **USD**, **`.blend`**) so the Editor and every runtime target (Linux, Windows, macOS, Android, Quest, Web, headless) share one pipeline.

**After each finished step:** update this file (remove the finished step, record results in `docs/assets-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

One shared **`ASSET_DOC`** pipeline powers **in-process Editor/CLI cooking** (`ywmaa cook` / `ywmaa export` — zero compiler required for end users), **offline CLI cooking** (`zig build assets` for engine contributors), and **dynamic runtime importing** (enabled by default in the engine, just like Godot, and stripped cleanly with `-Druntime-importers=false` for lean shipped or small-device builds):

```text
Authoring / Editor / CLI Cooker (`zig build assets`)  [+ default runtime when -Druntime-importers=true]
  assets/ (clean source files: .gltf/.glb, .usda/.usdc/.usdz, .blend, .obj, .png/.ktx2, .wgsl, .wav)
  + native text assets (.y_material, .y_scene) + .import sidecars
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
  .ywmaa/cache/assets/<uuid>.<target>.y_model  +  asset_registry index  (gitignored)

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
- **Source-control-first design:** Source files stay untouched in `assets/`. Committed text files (`.import` sidecars, `.y_material`, `.y_scene`, `.shadercfg`) use **one unified canonical text format** (sorted keys, `[ext_resource]`, `[sub_resource]`, omitted defaults, UTF-8/LF, zero machine-local state, zero central manifest merge hotspots). `.ywmaa/cache/` and `.ywmaa/local.cfg` are gitignored.
- **Rename/move-safe references:** References store a 128-bit `ASSET_ID` (UUID) as primary key plus a human-readable `res://` path hint (like Godot 4's `uid://` + `res://`).
- **Deterministic, incremental cooking:** Cache keys combine source content hash + `.import` settings hash + target platform (`pc`, `android`, `quest`, `web`, `headless`). Unchanged files never re-cook.
- **Multi-platform outputs:** One source asset cooks to different target blobs (e.g., BC7 for PC, ASTC for Android/Quest, uncompressed/fallback for Web, metadata-only for headless).
- **Zero steady-state heap allocations:** Handle lookup and streaming integrate with `POOL_ALLOCATOR`, `ALLOCATOR`, `job_system`, and `YMEMORY_DEBUG`.

## How it works now

| Part | What it does |
|---|---|
| [resource_system.h](../engine/src/systems/resource_system.h) | Loader-by-type registry (`RESOURCE_LOADER`), loads by name from the type's folder in `res://`, then in `engine://` |
| [resource_types.h](../engine/src/resources/resource_types.h) | `RESOURCE_MAGIC` (`0xcafef00d`), `RESOURCE_HEADER`, and `E_RESOURCE_TYPE` enum |
| [mesh_loader.c](../engine/src/resources/loaders/mesh_loader.c) | Finds the `.obj`, `.glb` or `.gltf` file of a model, has it cooked if that is necessary, and loads the cooked file |
| [asset_doc.h](../engine/src/assets/asset_doc.h) | `ASSET_DOC`: a model as plain lists, in no format in particular. Importers fill it, the cooker and later exporters read it |
| [asset_plugin.h](../engine/src/assets/asset_plugin.h) | What an importer or exporter is. Built in: [glTF](../engine/src/assets/importers/importer_gltf.c) and [`.obj`](../engine/src/assets/importers/importer_obj.c) |
| [asset_cooker.h](../engine/src/assets/asset_cooker.h) | Makes the cooked files, only if something changed: in `zig build assets`, in `ywmaa cook`, and in the engine when a model is loaded |
| [asset_cooked.h](../engine/src/assets/asset_cooked.h) | The form of the cooked files in `cooked://`, and what loads them |
| [image_loader.c](../engine/src/resources/loaders/image_loader.c) | Decodes images via `stb_image` and generates mipmaps at runtime |
| [material_loader.c](../engine/src/resources/loaders/material_loader.c) | Reads and writes `.y_material` files (`ytext`): shader, color, metallic, roughness, normal, occlusion, emissive, opaque/cutout/blend, both sides |
| [shader_loader.c](../engine/src/resources/loaders/shader_loader.c) | Loads `.shadercfg` and `.wgsl`/`.spv` sources |
| [sky_loader.h](../engine/src/resources/loaders/sky_loader.h) | Reads `.y_sky` files, which name the six pictures of a sky |
| [system_font_loader.c](../engine/src/resources/loaders/system_font_loader.c) | Loads TrueType / bitmap font assets |
| [filesystem.h](../engine/src/io/filesystem.h) | File I/O. Takes the system's paths and paths with a mount |
| [vfs.h](../engine/src/io/vfs.h) | Mounts: `res://`, `engine://` (read only), `cache://`, `cooked://` (in `cache://`, or in the assets of an app), `user://` and those of plugins. Each shows one folder; no archives (`.ypak`) yet |
| [uuid.h](../engine/src/core/uuid.h) | `ASSET_ID` (a UUID in 16 bytes) from the system's random numbers, and to and from text |
| [ytext.h](../engine/src/core/ytext.h) | The text format of `.import` and `.y_material` files, later of scenes, prefabs and projects |
| [asset_import.h](../engine/src/assets/asset_import.h) | `.import` files: the IDs of a file and its parts. `zig build assets` writes the missing ones |
| [asset_registry.h](../engine/src/assets/asset_registry.h) | Finds assets and parts by ID or path, and what uses them. Scans the folders on PCs, reads `asset_index.bin` on Android and the web |
| [yname.h](../engine/src/core/yname.h) | `yname`: a text as a `u64`, the same in every run. Nothing uses it yet |
| `engine/src/systems/{texture,material,geometry,shader,animation}_system.{h,c}` | String-keyed refcounted runtime resource caches |

**What's missing for an Editor:**
- Assets have IDs, but the loaders and systems still find files by name, so moving a file still breaks what uses its name.
- Of `[settings]` and `[sub_asset_overrides]` in `.import` files, only those of the example below are applied. Loops of animations, for one, aren't.
- Models share nothing yet: two entities with the same model load and upload it twice. The IDs of the cooked parts are what step 4 can share them by.
- Textures aren't cooked yet, see step 3.
- No `.ypak` archive packaging for shipped builds.
- `res://` and `engine://` still show the same folder, `assets/`. The engine's shaders and fonts can move to their own without changing any loader; the build script then has to copy both.
- No file-watcher hot-reload or in-place GPU/resource swap.
- No DCC export path (glTF / USD) from scenes or assets.

## Core Design

### Godot-style source + sidecar + cache (why not Unreal `.uasset`)

| | **Unreal (`.uasset`)** | **Godot 4 / Unity (source + `.import` + cache)** |
|---|---|---|
| On disk | Imported into opaque binary `.uasset` files | Source files stay clean + tiny text `.import` sidecar + gitignored `.ywmaa/cache/` |
| Git / diffs | Hard to diff/merge; needs binary redirectors on rename | Clean text diffs for `.import`, `.y_material`, `.y_scene` |
| Fit for YwmaaEngine | Heavy serialization stack; fights minimal C/Zig design | **Chosen** — extends existing `.y_material` / `RESOURCE_MAGIC` and `uuid.h` |

### Asset Identity (`ASSET_ID`) & Sub-Assets

Every asset is identified by a compact 128-bit `ASSET_ID` (`struct { u64 lo, hi; }`), formatted as a canonical 36-char UUID string in text files.

**Native text assets** (`.y_material`, `.y_scene`, `.shadercfg`) embed `id = "<uuid>"` directly in their header — avoiding Godot 4.4's extra `.uid` sidecar clutter. (`.shadercfg` still has its own format, until the custom shaders of [renderer](roadmap-renderer.md) step 4.) **Only external source files** (`.png`, `.glb`, `.usd`, `.blend`, `.wav`, `.ttf`) carry a `.import` sidecar.

Container formats (`.gltf`, `.glb`, `.usd`, `.blend`) produce multiple **sub-assets** from one source file — scene/prefab, meshes, materials, skeletons, animations, and embedded textures. Each sub-asset gets its own stable `ASSET_ID` recorded in the source file's `.import` sidecar, keyed by deterministic logical path (e.g., `mesh:Body`, `mat:Bark`, `anim:Run`). A part without a name has its number (`"tex:#0"`), and a second one with the same name is `"mesh:Body#2"`. Re-exporting from Blender preserves every UUID so scene and material references never break.

Example `assets/models/fox.glb.import` (declarative only — hashes and tool versions live in gitignored `.ywmaa/cache/`):

```ini
!version = 1
id = "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c"
importer = "gltf"
type = "model"

[settings]
import_animations = true
scale = 1.0
separate_parts = false

[sub_assets]
anim:Run = "5f607182-93a4-4bc5-d6e7-e8f90a1b2c3d"
mat:FoxMat = "3d4e5f60-7182-49a3-b4c5-d6e7e8f90a1b"
mesh:Fox = "2c3d4e5f-6071-4892-a3b4-c5d6e7e8f90a"
scene:Fox = "1b2c3d4e-5f60-4781-92a3-b4c5d6e7e8f9"
skel:Armature = "4e5f6071-8293-4ab4-c5d6-e7e8f90a1b2c"

[sub_asset_overrides]
mat:FoxMat.material = "res://materials/fox_fur.y_material"
```

Native text files (`.y_scene`, `.y_material`) declare external references once in a sorted `[ext_resource]` header (Godot `.tscn`/`.tres` style) with both `id` and `res://` path hint, plus optional inline `[sub_resource]` blocks for small one-off data that can later be promoted to an external asset:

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
  - *Committed:* clean source assets, declarative `.import` sidecars (external files only), native text `.y_scene` / `.y_material` / `.shadercfg`, and `.yignore`.
  - *Gitignored:* `.ywmaa/cache/` (cooked blobs, source/settings hashes, detected Blender version, binary registry index, thumbnails, temp exports) and `.ywmaa/local.cfg` (local Blender path, machine-specific editor preferences, viewport camera state).
- **Zero-noise deterministic text serialization:**
  - Keys, `[ext_resource]`, `[sub_assets]`, and `[sub_asset_overrides]` are always written in sorted canonical order (never hashtable iteration order).
  - Default values are omitted (delta serialization), so adding a new engine property never dirties untouched assets.
  - Canonical float formatting (no `-0.0`, shortest exact round-trip precision), UTF-8, LF (`\n`) line endings on every OS, and a single trailing newline.
  - Never write `mtime`, content hashes, absolute paths, usernames, or editor camera state into tracked files — re-saving an unchanged asset or editing a binary `.glb` produces a **zero-line diff**.
- **Zero merge hotspots:**
  - Decentralized per-file `.import` sidecars (no central committed manifest like Kohi's `asset_manifest.kson`) — two people adding different assets never touch the same file.
  - **Inherited scenes:** imported `.glb`/`.blend`/`.usd` models stay read-only base scenes; `fox.y_scene` inherits from `fox.glb` and stores only overrides and extra components so artist re-exports and gameplay edits don't collide. The scenes' side is done ([history](scenes-history.md#step-5-scenes-in-scenes-2026-12-26)): `instance=` can be a model, and a scene keeps its changes to one. A model is still one entity. Its cooked file has the tree of its nodes, for when it becomes several, which then need IDs that stay the same when it is exported again.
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
   - Uses vendored `cgltf.h` for import (done) and adds `cgltf_write.h` (or a small C writer) for export.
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

- **Scenes:** Native text `.y_scene` files (see [roadmap-scenes.md](roadmap-scenes.md)) store `ASSET_ID` plus an optional `res://` path hint inside `[ext_resource]`.
- **Project manifest:** `project.yproj` (see [roadmap-editor.md](roadmap-editor.md)) uses the same `ytext` format and references the entry scene by `ASSET_ID`.
- **Renderer integration:** Renderer Step 4/5 (fuller PBR materials, emissive, AO, alpha cutout, custom shaders) and Step 6 (BC7/ASTC compressed textures) plug directly into `ASSET_DOC` and target-specific cooking.
- **Editor integration:** The Asset Browser ([roadmap-editor.md](roadmap-editor.md)) reads `asset_registry` (types, thumbnails, dependency counts, "used by" warnings on delete, drag-and-drop by `ASSET_ID`). The Inspector edits both scene objects and `.import`/`.y_material` files through the same `YPROPERTY_DESC` reflection schema.

## Steps

Each step fits roughly one session. Finished steps are in [assets-history.md](assets-history.md): 1 (paths with mounts, `ASSET_ID`, `yname`), 2 (`ytext`, `.import` files, parts, registry) and the first part of 3 (`ASSET_DOC`, cooker, glTF and `.obj` through it).

**Order:** [scenes](roadmap-scenes.md) are done, so the rest of step 3 and on.

### 3. Cooked textures, memory footprints and builds without importers
The second part of this step. The first is done ([history](assets-history.md#step-3-part-1-asset_doc-the-cooker-and-gltf-through-it-2026-12-26)): `ASSET_DOC`, the cooker, and glTF and `.obj` models through it.
- **Scope:** The cooker also makes textures: BC7 for PCs, ASTC for Android and Quest, plain pictures for the web, with their mipmaps, as `cooked://<id>.<target>.<extension>`. This replaces the separate tool behind `-Dcompress-textures` and the cache in `cache://textures`. It computes an `ASSET_MEMORY_FOOTPRINT` per asset and target, and writes it into the cooked files and the registry's index. **`-Druntime-importers=false`** (automatic on `YPLATFORM_NONE`) leaves the importers, `cgltf` and the picture decoders out, and apps then don't need the sources in their package.
- **Files:** `engine/src/assets/asset_cook_texture.{h,c}`, `engine/src/assets/asset_cooker.c`, `asset_cooked.h`, `image_loader.c`, `texture_system.c`, `build.zig`.
- **Watch out:** A texture is compressed by what it is used for (color, normal, roughness), which only its materials know. Pictures inside models are written as they are for now, as `cooked://<id>.png`, and need the same. Compressing is slow, so files have to be made on several threads.
- **Done when:** `zig build assets -- --target=pc` cooks all models and textures with correct footprints, a second run cooks 0 files, and a build with `-Druntime-importers=false` runs from cooked files alone, without the symbols of `cgltf` and `stb_image`.

### 4. Typed generational `ASSET_HANDLE`s, async loading, and hot-reload
- **Scope:** Wrap runtime assets in typed generational handles (`ASSET_HANDLE` / `MESH_HANDLE` / `TEXTURE_HANDLE` / `MATERIAL_HANDLE`) backed by `POOL_ALLOCATOR`, refcounting, placeholder fallback assets while `job_system` streams asynchronously, and safe in-place replacement when a file changes on disk (file watcher triggers re-cook → swap).
- **Files:** `engine/src/systems/asset_system.{h,c}`, `engine/src/systems/{texture,material,geometry}_system.c`, platform file-watcher hook, `test/src/assets/`.
- **Watch out:** Handle replacement must never free GPU/CPU resources while a frame is still referencing them (defer via frame fence/retirement queue). Keep steady-state frame allocations at zero.
- **Done when:** Modifying a texture or `.y_material` while the testbed runs re-cooks and updates visibly without restart, leaks, or validation errors, and stale handles fail safely.

### 5. Dependency graph, `.ypak` packaging, level memory manifests, and game export
- **Scope:** Record `ASSET_ID` dependency edges in `asset_registry` (scene → mesh → material → texture, prefab → nested prefab). Walk the deduplicated dependency DAG to classify level-exclusive vs. shared assets and emit a `LEVEL_MEMORY_MANIFEST` per scene/level (CPU arena size, peak load scratch, VRAM buckets, slot counts) into the cooked `.y_scene` / `.ypak`. Add a `.ypak` archive format (header + binary `ASSET_ID` table + manifests + compressed/stored cooked blobs) mounted by VFS at runtime. Expose packing both inside the Editor/CLI (`ywmaa export`, zero `zig` required) and via `zig build assets -- --pack --target=<pc|android|quest|web>` to emit only reachable assets and the runtime index.
- **Files:** `engine/src/io/vfs_pak.{h,c}`, `tools/asset_cooker/pak_writer.c`, `tools/asset_cooker/memory_analyzer.c`, `build.zig`, tests in `test/src/io/`.
- **Watch out:** Coordinate with **Memory Roadmap Step 4** (static `LEVEL_MEMORY_MANIFEST` sizes asset/level arenas deterministically, while runtime profiles cover dynamic gameplay/frame allocations) and support patch/DLC override mounts later by stacking `.ypak` priorities.
- **Done when:** The testbed launches, pre-flight checks the manifest, loads Sponza strictly from a single `.ypak` archive into an exact-sized level `LINEAR_ALLOCATOR` with **0 heap growths**, unloads it cleanly in O(1) after the frame fence, and runs with zero loose files under `assets/`.

### 6. glTF 2.0 export, and the rest of the import
- **Scope:** Import goes through `ASSET_DOC` since step 3, with cameras, lights and custom properties read into the document. What is left: cooking cameras and lights, vertex colors and second texture coordinates once the shaders use them, more than one moving skeleton per model, and models whose parts become entities of their own ([scenes](roadmap-scenes.md)). Then the exporter plugin (`ASSET_DOC` → `.glb` / `.gltf` + `.bin`).
- **Files:** `engine/src/assets/importers/importer_gltf.c`, `engine/src/assets/exporters/exporter_gltf.c`, `engine/src/assets/asset_doc.{h,c}`, round-trip tests.
- **Watch out:** Preserve original node/mesh/material names so sub-asset UUID keys in `.import` remain deterministic across DCC re-exports.
- **Done when:** Exporting an `ASSET_DOC` to `.glb` and importing it again produces matching hierarchy, geometry, materials, and animations.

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

- **Cooked models are one file, their parts by choice** (owner, 2026-12-26): nodes, meshes, skeletons and animations are together in one `.y_model`, each part with its ID. `separate_parts = true` in the `.import` file makes each its own file, in the same form. Materials and pictures are always files of their own.
- **`ASSET_DOC` is open structs** (owner, 2026-12-26): lists in one arena that refer to each other by index, a list per vertex attribute, and plugins as small tables of functions.
- **Nodes of a model place its meshes** (owner, 2026-12-26): a model stays one entity, and looks as in other programs.
- **Apps contain cooked models and their sources** (owner, 2026-12-26): until `-Druntime-importers=false` comes, together with cooked textures.
- **Which files use `ytext`** (owner, 2026-12-25): `.y_material` now, `.shadercfg` with renderer step 4, `.fontcfg` when a font's `.import` file can hold the names of its faces. `.y_simple_scene` was replaced by `.y_scene`.
- **Unified canonical text format (`ytext`)** (owner, 2026-12-25): Godot-style `[section]` blocks (`[ext_resource]`, `[sub_resource]`, `[settings]`, `[entity]`) with sorted `key = value` and inline `{ ... }` / `[ ... ]` literals, omitted defaults, and UTF-8/LF — shared by `.import`, `.y_material`, `.y_scene`, and `project.yproj`.
- **Package-scoped VFS mounts & `yname`** (owner, 2026-12-25): named mounts (`engine://`, `res://`, plugins, `.ypak` overlays) over one VFS layer, plus interned `u64` `yname` (Kohi `kname`-style) for runtime node/bone/sub-asset/parameter names while assets use 128-bit `ASSET_ID` + `res://` path hints.
- **Runtime importers enabled by default, optional to exclude** (owner, 2026-12-25): core importers share the `ASSET_DOC` pipeline and stay in the engine by default (`-Druntime-importers=true`) so apps can import `.glb`/images dynamically at runtime (like Godot); `-Druntime-importers=false` (automatic on `YPLATFORM_NONE`) strips them for lean cooked-only builds.
- **Source-control-first sidecars & Godot patterns** (owner, 2026-12-25): commit declarative `.import` sidecars (external files only; native text files embed `id`), `.yignore` folders, non-destructive `[sub_asset_overrides]`, and inherited delta prefabs; gitignore `.ywmaa/cache/` (hashes, cooked blobs, registry index, Blender version) and `.ywmaa/local.cfg` (local tool paths, editor prefs); route source binaries through Git LFS.
- **In-process cooker & `.ypak` packer for zero-compiler users** (owner, 2026-12-25): the cooker and `.ypak` writer compile as a linkable library embedded straight into the `ywmaa` Editor/CLI binary (`ywmaa cook`, `ywmaa export`) alongside `zig build assets` for engine contributors.
- **Pluggable DCC format strategy** (owner, 2026-12-25): built-in glTF 2.0 import/export (`cgltf.h` + writer), headless Blender→glTF bridge for `.blend`, and optional `-Dusd=true` C-ABI plugin starting with `tinyusdz` for OpenUSD (`.usda`/`.usdc`/`.usdz`).
