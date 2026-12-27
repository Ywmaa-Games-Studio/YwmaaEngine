# 2D Renderer Roadmap

A unified Godot-style **2D Canvas renderer (`RENDER_2D`)** built on YwmaaEngine's `RENDER_GRAPH` and `RENDER_DEVICE` RHI (Vulkan & WebGPU) — serving **both** full 2D games (sprites, tilemaps, 2D lighting/shadows, **2D Radiance Cascades GI**, GPU particles, custom 2D shaders) **and** [Cross-Platform Apps](roadmap-apps.md) (`-Dapp-2d=true`: `ywmaa_ui`, crisp vector graphics, backdrop frosted-glass blur, arbitrary clip masks, video compositing) without pulling in 3D PBR/shadow-cascade/IBL overhead.

**After each finished step:** update this file (remove the finished step, record results in `docs/2d-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
Callers
  ├── YWORLD 2D Components (Sprite2D, TileMap2D, Camera2D, Light2D, Occluder2D, Particles2D, CanvasLayer)
  └── ywmaa_ui (UI_PAINT_LIST, SDF boxes, glyphs, video frames, backdrop blur, arbitrary clip masks)
        ▼
Unified 2D Canvas Pipeline (RENDER_2D over RENDER_GRAPH + RENDER_DEVICE)
  ├── 64-bit Sort-Key Bucketed Sorter (zero per-frame allocs in frame_allocator / scratch_arena)
  │     key: (canvas_layer, z_index, y_sort_key, shader_id, blend_mode, texture_slot)
  ├── Single Instanced/Batched Stream: Sprites · 9-Slice · TileMap Chunks · SDF Shapes · Vector/Mesh2D · Glyphs
  │     (bindless texture slots on Vulkan; atlas/array batching on WebGPU & Web)
  ├── App-Grade Compositing Passes (RENDER_GRAPH):
  │     Backdrop Blur (Dual-Kawase frosted glass) · Stencil & Alpha Clip Masks · SubViewports · 2D HDR Bloom
  ├── 2D Lighting & GI:
  │     Classic 2D Lights (normal maps + polygon shadow occluders)
  │     2D Radiance Cascades GI (compute SDF jump-flood + emissive capture + soft colored multi-bounce GI)
  └── 2D GPU Particles (compute-simulated instanced emitters, 100k+ particles)

Build Modes:
  ├── Full Engine:   3D + 2D + ywmaa_ui seamlessly composable (3D-in-2D & 2D-in-3D SubViewports)
  └── -Dapp-2d=true: 2D-only lean build stripping 3D pipelines, shadow cascades, PBR/IBL, and 3D scene pools
```

## Constraints

- **Single WGSL shader pipeline:** Compiled via `naga` on Vulkan and native on WebGPU/Web — identical output across Linux, Windows, macOS, Android, iOS, Quest, and Web.
- **Zero steady-state per-frame heap allocations:** Sort buffers, draw streams, and scratch passes live in `frame_allocator` / `scratch_arena`; static `TileMap2D` chunks retain persistent GPU buffers rebuilt only when dirty.
- **Pixel-art AND HiDPI crispness:** Supports nearest filtering, integer viewport scaling, and pixel-perfect camera snapping alongside smooth fractional-DPI anti-aliased vector rendering for HD 2D games and consumer apps.
- **First-class app parity:** `ywmaa_ui` and 2D games share `RENDER_2D`, so apps automatically inherit backdrop blur, stencil/alpha masks, crisp vector paths, and custom 2D shaders.

## Core Design

### Unified 64-Bit Sort-Key Batcher

Every drawable 2D item (sprite, tile chunk, SDF box, vector mesh, glyph run, UI widget) submits a lightweight command with a 64-bit sort key `(canvas_layer, z_index, y_sort_key, shader_id, blend_mode, texture_slot)`. Sorting runs inside `scratch_arena` and merges contiguous runs into minimal draw calls. Vulkan bindless texture slots eliminate texture-switch batch breaks entirely.

### Chunked `TileMap2D`

- Divides large maps into fixed chunks (16×16 or 32×32 tiles) with dirty-only GPU buffer rebuilds.
- Supports Y-sorted rows, autotile bitmasks, animated tiles, multiple parallax/overlay layers, canonical `ytext` `.y_tilemap` storage, and automatic merged **Box2D v3** polygon colliders ([roadmap-physics.md](roadmap-physics.md)).

### 2D Lighting & Radiance Cascades GI

- **Classic `Light2D` + `Occluder2D`:** Point/spot/directional 2D lights over normal/specular-mapped sprites with polygon shadow occluders and soft penumbra.
- **2D Radiance Cascades GI (compute):** Builds a 2D distance field via jump-flooding from occluders, captures emissive sprites/UI shapes, and merges angular/spatial radiance cascades in compute shaders — delivering real-time, noise-free, soft colored 2D global illumination (neon signs, fireballs, area lights) on Vulkan and WebGPU.

### App-Grade Compositing (`roadmap-apps.md` Synergy)

- **Dual-Kawase Backdrop Blur:** Low-cost Render-Graph frosted-glass blur behind sheets, sidebars, popups, and floating bars (Telegram / iOS / macOS look).
- **True GPU Stencil & Alpha Masks:** Resolves the deferred stencil-clip item in [UISystem.md](UISystem.md) — supports rotated, rounded, and arbitrary vector-shape clipping for both UI and 2D games.
- **Anti-Aliased Vector Paths:** GPU AA line/curve/polygon tessellation powering charts, icons, and smooth UI shapes straight from `UI_PAINT_LIST`.
- **Zero-Copy Video Textures:** Native decoded NV12/RGBA frames from `yvideo`/`ycamera` ([roadmap-apps.md](roadmap-apps.md)) drop straight into any `RENDER_2D` layer or rounded mask.

### Seamless 2D ↔ 3D Compositing (`SubViewport`)

- **3D-in-2D:** Render a 3D `RENDER_SCENE` into an offscreen `SubViewport` texture displayed inside a 2D game HUD, character preview, app widget, or Editor 3D viewport.
- **2D-in-3D:** Render a `RENDER_2D` canvas onto a 3D mesh surface, in-world screen, or VR quad layer.

## Steps

Each step fits roughly one session.

### 1. Core `RENDER_2D` Canvas Batcher, `Camera2D`, Parallax & Lean `-Dapp-2d=true` Cut
- **Scope:** Implement the 64-bit sort-key `RENDER_2D` batcher over `RENDER_GRAPH` + `RENDER_DEVICE` (sprites, texture atlases, 9-slice, SDF boxes, unified `ywmaa_ui` draw path), `Camera2D` (zoom, smoothing, screen shake, pixel-perfect snap), parallax layers, reflected `YWORLD` components (`Sprite2D`, `Camera2D`, `CanvasLayer`), and the `-Dapp-2d=true` build mode stripping 3D passes/pools.
- **Files:** `engine/src/renderer/r2d/{render_2d,r2d_components}.{h,c}`, `assets/shaders/r2d_*.wgsl`, `build.zig`, tests.
- **Watch out:** Keep `ywmaa_ui` batch performance equal or faster than today's UI stress test; verify zero steady-state heap allocations per frame.
- **Done when:** A 10,000-sprite parallax scene renders smoothly on Vulkan, WebGPU, and Web with crisp pixel-snap option, and `-Dapp-2d=true` boots cleanly with zero 3D pipelines/passes.

### 2. App-Grade Compositing: Backdrop Blur, Stencil/Alpha Masks & Vector Paths
- **Scope:** Add a Render-Graph dual-Kawase **Backdrop Blur** pass (frosted-glass panels/sheets), true GPU **stencil & alpha clip masks** (arbitrary rounded/rotated/polygon clipping shared with `ywmaa_ui`), and smooth anti-aliased 2D vector path/line/curve drawing.
- **Files:** `engine/src/renderer/r2d/{r2d_blur,r2d_mask,r2d_vector}.{h,c}`, `assets/shaders/r2d_blur.wgsl`, UI picture tests.
- **Watch out:** Skip blur passes completely when no frosted-glass surface is visible (`RENDER_GRAPH` dead-pass culling) so idle/plain apps pay zero GPU cost.
- **Done when:** Frosted-glass UI sheets blur live content underneath at 60/120 Hz on PC and mobile, rotated/shaped clips render cleanly on both Vulkan and WebGPU, and all UI picture tests pass.

### 3. Chunked `TileMap2D`, Autotiling & Box2D v3 Collision Merging
- **Scope:** Implement 16×16 / 32×32 GPU tilemap chunks with dirty-only rebuilds, Y-sorted rows, autotile bitmasks, animated tiles, canonical `ytext` `.y_tilemap` storage, and automatic merged **Box2D v3** polygon collider generation ([roadmap-physics.md](roadmap-physics.md)).
- **Files:** `engine/src/renderer/r2d/r2d_tilemap.{h,c}`, tests.
- **Watch out:** Pad atlas tile UVs (half-texel inset or extruded border) to eliminate texture bleeding during zoom/fractional scaling.
- **Done when:** Editing tiles rebuilds only the touched chunk with zero seams, Y-sorting interleaves characters behind/in front of walls cleanly, and merged Box2D v3 colliders match tile geometry.

### 4. Custom 2D Shaders, Blend Modes & 2D Post-Processing
- **Scope:** Add user WGSL 2D shader hooks (dissolve, outline, water wave, palette swap, chromatic aberration, CRT), full blend modes (alpha, premultiplied, additive, subtract, multiply, screen, and replace, which overwrites), canvas modulate tinting, and optional 2D HDR glow/bloom.
- **Files:** `engine/src/renderer/r2d/r2d_materials.{h,c}`, shader examples, tests.
- **Done when:** Multiple custom 2D shaders and blend modes batch cleanly across Vulkan, WebGPU, and Web with documented mobile frame cost.

### 5. Classic 2D Lighting & Shadow Occluders
- **Scope:** Add `Light2D` (point, spot, directional, textured cookies), 2D normal/specular maps on sprites, `Occluder2D` polygon shadow casters, soft penumbra, and ambient canvas tinting.
- **Files:** `engine/src/renderer/r2d/r2d_lighting.{h,c}`, `assets/shaders/r2d_light.wgsl`, tests.
- **Done when:** Normal-mapped sprites react accurately to moving colored 2D lights casting soft shadows on both Vulkan and WebGPU.

### 6. 2D Radiance Cascades Global Illumination (Compute GI)
- **Scope:** Implement compute-shader **2D Radiance Cascades**: capture emissive sprites/shapes + occluder masks, build a 2D SDF via jump-flooding, and merge hierarchical radiance cascades for real-time soft colored multi-bounce 2D GI — with quality presets (`off`/`low`/`high`) for mobile and WebGPU.
- **Files:** `engine/src/renderer/r2d/r2d_radiance_cascades.{h,c}`, `assets/shaders/r2d_jfa.wgsl`, `assets/shaders/r2d_rc.wgsl`.
- **Watch out:** Watch VRAM bandwidth and cascade resolution on Mali-G610 / WebGPU; benchmark frame time at 1080p and phone resolution.
- **Done when:** Glowing emissive objects softly illuminate rooms and bend around corners with zero ray noise across Vulkan and WebGPU.

### 7. 2D GPU Particles, `Mesh2D` / Skeletal 2D & `SubViewport` Compositing
- **Scope:** Add compute-simulated instanced `Particles2D` (100k+ particles), deformable `Mesh2D` / 2D bone rigs (reusing `yanim_curve` / `ANIM_GRAPH` from [roadmap-animation.md](roadmap-animation.md)), and seamless `SubViewport` compositing (3D-in-2D and 2D-in-3D).
- **Files:** `engine/src/renderer/r2d/{r2d_particles,r2d_mesh,r2d_viewport}.{h,c}`, tests.
- **Done when:** 100k+ 2D particles simulate on GPU smoothly, a rigged 2D sprite animates cleanly, and a live 3D model renders inside a 2D rounded card / app widget.

### 8. Editor 2D Mode & TileMap / Occluder Authoring Tools
- **Scope:** Add a switchable 2D Viewport tab inside `editor_lib` ([roadmap-editor.md](roadmap-editor.md)) with 2D Move/Rotate/Scale gizmos, pixel grid/rulers/snap, `TileMap2D` brush/bucket/autotile palette, and `Occluder2D` / `Light2D` polygon editing wired to `yundo`.
- **Files:** `editor_lib/src/{panel_viewport_2d,panel_tilemap}.{h,c}`.
- **Done when:** Users can paint a tilemap, place lights/occluders, drag sprites with 2D gizmos, undo/redo edits, and save canonical `.y_scene`/`.y_tilemap` files.

### 9. Paint Surfaces: Textures That an App Draws Into
After steps 1 and 2, and before step 3 if a paint app comes before 2D games. Needs the blend modes of step 4, which can be built here first. For [My Touch](https://github.com/ywmaa/My-Touch), and also for painting on terrain, masks and drawing in games.
- **Scope:**
  - **Surfaces:** a texture that keeps its content between frames. A program draws into it with its own WGSL shaders and any blend mode, reads other surfaces in them, and shows it in `RENDER_2D` and in `ui_image` / `ui_viewport`. Several draws into one surface in a frame, and two surfaces that take turns, for effects that read their own result (smudge, fill, liquify).
  - **Blend modes per shader,** as a key in `.shadercfg`. Now both backends have only normal blending, fixed in `vulkan_pipeline.c` and `webgpu_backend.c`. Pixels in surfaces are premultiplied.
  - **Reading back a rectangle** without waiting: a request and an event some frames later, several at once, also in browsers. Now there is only one pixel (`renderer_texture_read_pixel_begin`), or a whole texture while everything waits (`renderer_texture_read_data`).
  - **Writing a rectangle,** for undo and loading. `renderer_texture_write_data` always writes the whole texture.
  - **Formats:** `RGBA8`, `R8` for masks, and `RGBA16F`.
- **Files:** `engine/src/renderer/r2d/r2d_surface.{h,c}`, `renderer_frontend.{h,c}`, `render_device.h`, `render_graph.h`, `shader_loader.c`, both backends, tests and picture tests.
- **Watch out:**
  - Surfaces hold work that isn't in any file. When the renderer is rebuilt or swapped, or an Android app was in the background, their content has to come back, so it has to be saved on the CPU in time.
  - The render graph takes 32 passes and 64 resources per frame. Many layers with effects need more.
  - Phones store and load the whole picture for each pass, so all dabs of a frame belong in one pass, limited to the changed rectangle.
  - No compute shaders where drawing is enough, and no more than one surface in memory per layer.
- **Done when:** a brush with 1,000 dabs per frame, an eraser and a fill draw the same into a 4096 × 4096 surface on Vulkan, WebGPU and in a browser; a rectangle is read back and written again exactly, without a long frame; `--stress-rebuild=2` and `--stress-swap=2` keep the content; times on the PC and the phone are noted.

## Later / Backlog (Post-v1)

- **Tiled paint surfaces:** memory only where something is painted. A layer of 4096 × 4096 pixels takes 64 MB however little is on it. Also helps canvases larger than the largest texture.
- **Exact colors:** 16 bits per channel from file to file, color profiles (ICC) in pictures and of screens, and screens with more colors than sRGB (Display P3).

- **2D fluid / smoke compute simulation** feeding interactive fog/effects.
- **Direct SVG importer** into `UI_PAINT_LIST` / tessellated `Mesh2D` via `ASSET_DOC`.
- **Spine / DragonBones 2D rigging importer** plugin behind `ASSET_IMPORTER_PLUGIN`.

## Decisions

- **Unified `RENDER_2D` sharing `RENDER_GRAPH` & `RENDER_DEVICE` with `ywmaa_ui`** (owner, 2026-12-25): one 2D GPU pipeline powers both 2D games and `-Dapp-2d=true` Cross-Platform Apps (backdrop blur, masks, vector paths, custom 2D shaders, video).
- **Full Godot-grade 2D feature set** (owner, 2026-12-25): batched sprites/atlases/9-slice, chunked tilemaps with Box2D v3 merging, Y-sort/Z-layers, `Camera2D`/parallax/pixel-snap, normal-mapped 2D lighting + shadows, **2D Radiance Cascades GI**, 2D GPU particles, custom 2D shaders, and 2D↔3D `SubViewport` compositing.
- **Paint surfaces belong to the 2D renderer** (owner, 2026-12-27): what a port of [My Touch](https://github.com/ywmaa/My-Touch) needs is planned here (step 9) and in [apps](roadmap-apps.md) (steps 10 to 15).
- **Dedicated `docs/roadmap-2d.md`** (owner, 2026-12-25): cross-linked from `roadmap-engine.md`, `roadmap-renderer.md`, and `roadmap-apps.md`.
