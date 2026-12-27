# Renderer Roadmap

The current state of YwmaaEngine's renderer and what to do next. Finished phases, commits and all benchmark tables are in [renderer-history.md](renderer-history.md).

**After each finished step:** update this file (remove the step, move its results to the history), commit, and say whether the next step fits in the same session.

## Architecture

```text
Testbed / game: RENDER_SCENE with opaque handles, never GPU types
        ▼
Renderer frontend (engine/src/renderer/renderer_frontend.c)
  ├── RENDER_GRAPH: order of passes, barriers, short-lived images
  ├── views: skybox, world (with shadows), ui, pick
  └── culling choice from the scene analysis
        ▼
RENDER_DEVICE / RENDERER_PLUGIN (render_device.h, renderer_types.inl)
  ├── Vulkan: the fast path. Bindless multi-draw (MDI), dynamic rendering + sync2,
  │           falls back to VkRenderPass on Vulkan 1.1/1.2. Also OpenXR.
  └── WebGPU: web and compatibility (wgpu-native on desktop and Android)
```

**A frame:** posing skinned meshes (compute, once also in VR) → object upload and culling → shadows (4 cascades, each only if the sun turned, an object in it changed, or the camera left the area it covers; distant ones may be up to 3 frames late) → skybox + world (one HDR pass) → ambient occlusion (half size, if on) → bloom (quarter size) → tonemapping + UI (one pass) → picking, if the pointer moved. In VR all of this runs once for both eyes: images have a layer per eye, and Vulkan multiview draws into both (`view_index` in the shaders, `MULTIVIEW` variants). An object is drawn if one of the eyes can see it.

## Constraints

- **As few dependencies as possible, also at build time.** Shaders are written only in WGSL. Vulkan compiles them at runtime with the bundled `naga` library. A `.shadercfg` can point to a `.spv` file for things WGSL can't do.
- **Both backends show the same picture.** Vulkan also has to work with `--vulkan-legacy` and `--no-mdi`.
- **The renderer can be rebuilt or swapped while running**, without leaks. Game code never holds GPU pointers.
- **No heap allocations while drawing**, no warnings, no validation errors.
- **VR is Vulkan only**, because OpenXR has no WebGPU support. The web can't read pixels back, so there is no picking there.
- **Automatic choices** (such as culling) come from facts the mesh loader gathers, and the user can turn them off.
- **Phones count:** more triangles, passes and stored images cost more there than on a PC.
- **Limits:** 4,096 meshes and 4,096 geometries per scene, 256 point lights. Vertex and index buffers grow up to the largest buffer the GPU allows for shaders. Anti-aliasing is only FXAA so far, no MSAA.

## Key Files

| Files | What they do |
| --- | --- |
| `engine/src/renderer/renderer_frontend.c` | Frame, render graph setup, bloom, tonemapping, culling choice, VR eyes |
| `engine/src/renderer/render_graph.c` | Pass order, barriers, transient images |
| `engine/src/renderer/ambient_occlusion.c` | Ambient occlusion: its two passes and images |
| `engine/src/renderer/render_scene.c`, `render_objects.c` | Scene handles, list of objects with revision numbers |
| `engine/src/renderer/views/render_view_world.c` | World and shadow drawing, object uploads, GPU culling |
| `engine/src/renderer/shadow_map.c` | Cascade sizes, matrices and culling planes, and which cascades are out of date (`SHADOW_CACHE`) |
| `engine/src/renderer/gpu_driven.c` | Compute culling |
| `engine/src/systems/material_system.c`, `engine/src/renderer/material_buffer.c` | Materials, and the buffer with the values of all of them |
| `engine/src/renderer/material_shader.c`, `engine/src/systems/material_shader_system.c` | Shaders of materials: reading an author's file and putting it into the engine's shaders; loading, replacing and the fallback |
| `engine/src/renderer/shader_cache.c`, `vulkan_shader_cache.c` | SPIR-V and Vulkan's pipelines from earlier starts, in `.ywmaa/cache/shaders` |
| `engine/src/renderer/shader_source.c` | Text of generated shaders, and errors with the author's lines |
| `engine/src/systems/animation_system.c` | Skeletal animation: sampling, blending and joint matrices on the CPU |
| `engine/src/renderer/skinning.c`, `builtin.skinning.compute.wgsl` | Bends skinned meshes on the GPU, boxes around their poses |
| `engine/src/renderer/views/render_view_pick.c` | Object under the pointer |
| `vulkan_renderer/src/renderer/vulkan/` | `vulkan_backend.c`, `vulkan_mdi.c` (multi-draw), `vulkan_upload.c`, `vulkan_timing.c` (GPU times), `vulkan_xr.c` (VR) |
| `webgpu_renderer/src/renderer/webgpu/webgpu_backend.c` | WebGPU backend |
| `assets/shaders/shader.wgsl`, `shadow.wgsl` | World material (also samples the shadows), shadow pass. Both have variants: `CUTOUT` and `MOVES` (the material has a `vertex()`), and the world also `DOUBLE_SIDED`. An author's file goes in at the `// @material` line |
| `assets/shaders/material_common.wgsl`, `builtin.y_shader.wgsl` | What an author's functions can use, and the built-in material |
| `assets/shaders/light_*.wgsl` | The ready-made looks: how light falls on a material |
| `builtin.cull.compute.wgsl`, `builtin.cull_pack.compute.wgsl` | GPU culling: what is visible, then one list of draws per pipeline |
| `testbed/src/main.zig` | All command line flags and Android extras |
| `test/pictures/main.zig`, `testbed_lib/src/game_pictures.c` | Picture tests: comparing, and taking the pictures |

## Build, Test, Benchmark

On NixOS, run these inside `nix-shell`.

```sh
zig build -Doptimize=ReleaseFast                                # Linux
zig build test                                                  # unit tests
zig build pictures -Doptimize=ReleaseFast                       # picture tests, all render modes
zig build -Dtarget=x86_64-windows
zig build -Dtarget=wasm32-emscripten -Doptimize=ReleaseSmall    # web, needs the emsdk submodule
zig build -Dtarget=aarch64-linux-android -Doptimize=ReleaseFast # phone; add -Dopenxr=true for Quest
```

**Checks for a renderer change:** unit tests; a Debug run with validation in the default, `--vulkan-legacy` and `--no-mdi` modes, and on WebGPU; `--stress-swap=2` and `--stress-rebuild=2`; Windows, web and Android builds; the picture tests; and a look at the picture, including the sky, from inside and outside the scene.

**Picture tests** (`zig build pictures`, about 55 s, up to 25 s longer the first time): draws Sponza from inside and outside with CPU, GPU and GPU + Hi-Z culling, on Vulkan (default, `--vulkan-legacy`, `--no-mdi`), on WebGPU, and in VR with both eyes, in Monado's simulator without a headset. Vulkan runs alone first, because it prepares the models, then the other modes at the same time. On Windows they run one after the other.

- **Changes that need new shadows:** the sun turns, a box is added, moved, hidden, shown, given another color, moved for 60 frames and removed, shadows are switched off and on, a resize, a rebuild, the camera moves and turns for 60 frames. The first frame after each has to look the same as one whose shadows were certainly drawn anew. Distant shadows may not lag there, except for the box that moves for 60 frames: after it stops, they have 3 frames to catch up.
- It also fails if the shadows are drawn again while nothing moves, twice in one frame (VR), all the time while the camera moves, or all four for a distant box.
- Each picture is compared with Vulkan's (strictly) and with the small ones in `test/pictures/saved` (loosely, as GPUs differ). In VR the strict comparison is with CPU culling.
- If it fails, `zig-out/pictures` has the full pictures, what differs (three times brighter) and the logs.
- **After a wanted change of the picture:** look at the new pictures, then save them with `zig build pictures -Doptimize=ReleaseFast -- --update` and commit them.
- Other testbed flags go behind `--` too: `--gpu=low` tests the other GPU, and `--no-sky` has to fail. With `--characters=9`, the comparisons with the saved pictures fail, and so do the changes of the box, which is outside the view there. Everything else must not.
- The testbed draws at 1280×720 here, whatever size its window gets. The UI is off, so UI changes don't matter.
- In a Debug build it also checks with validation (about 75 s): `zig build pictures`, then `grep -E "VUID|ERROR" zig-out/pictures/*/log.txt`. The message about `VkPhysicalDeviceTimelineSemaphoreFeatures` comes from Monado. The first time takes about 30 s longer, for preparing the models.
- Not covered: phones, the Quest, the web, Windows, a backend swap (use `--stress-swap=2`).

**Benchmark** (print only errors and the `[PERF]` line):

```sh
testbed --no-vsync --load-scene --benchmark=600 --renderer=VULKAN
adb install --no-incremental -r YwmaaEngine.apk
adb shell am start -n com.ywmaa.ywmaaengine/android.app.NativeActivity \
  --es no_vsync 1 --es load_scene 1 --es benchmark 600 --es renderer VULKAN
adb logcat -d -s YwmaaEngine | grep -E 'PERF|ERROR|FATAL'
```

- Use at least 600 frames on the phone and 1,800 on the Quest. The phone is faster right after launch, so 100-frame runs mislead.
- The numbers cover the last 120 frames. Check that `meshes=4 geometries=401` is in the line, otherwise Sponza was still loading.
- Alternate old and new builds, and compare `p50`.
- `--moving-camera` walks through Sponza and looks around, the same in every run. On Android: `--es moving_camera 1`. `shadow_avg` in the line shows how many cascades were drawn per frame, and their GPU time, over about 256 frames.
- `--moving-object` moves a box to and fro in front of the start position in Sponza, by frames too. `geometries` is 402 then. `--no-shadow-lag` never lets distant shadows be late. On Android: `--es moving_object 1` and `--es no_shadow_lag 1`.
- `--debug-lines` shows every kind of debug line, in Sponza and above it. On Android: `--es debug_lines 1`.
- `--meshes=N` (up to 4,096) draws a grid of boxes instead of Sponza, and `--no-shadows` turns shadows off. On Android: `--es meshes N` and `--es no_shadows 1`.
- `--lights=N` adds up to 253 point lights that fly in circles through Sponza, by frames too. The scene has 3 of its own. On Android: `--es lights N`.
- `--look-demo` adds a duck with each look beside the building and starts in front of them. `--look=toon` (or `blinn_phong`, `unlit`) gives that look to all materials with the built-in shader that don't choose one, for measuring. On Android: `--es look_demo 1` and `--es look toon`.
- `--flag-demo` puts two waving flags with their shadows in front of the start position. On Android: `--es flag_demo 1`.
- `--clear-shader-cache` starts as if for the first time: all shaders are made again. On Android: `--es clear_shader_cache 1`. `[PERF] start` has the time until the first frame, and `[PERF] shaders` how many were made and loaded, about 2 seconds after the last one. Drivers keep shaders of their own too; on NVIDIA, `__GL_SHADER_DISK_CACHE=0` turns that off.
- `gpu_ms` in the `[PERF]` line is of the last frame only and jumps by 15% when the GPU has little to do. Compare several runs.
- `--no-texture-compression` keeps the textures of materials uncompressed. On Android: `--es no_texture_compression 1`. `textures(...)` in the `[PERF]` line has their number, memory and loading time. Compressed ones are made by the asset cooker in `.ywmaa/cache/assets`, which can be deleted. Builds with `-Druntime-importers=false` have only those, so this shows no textures there.
- `--fxaa` smooths edges. On Android: `--es fxaa 1`. `aa=` in the `[PERF]` line says whether it is on.
- `--foveation=N` draws the edge of view in VR with less detail, from 0 (off) to 3 (high), 2 (medium) if not given. On Android: `--es foveation N`. A picture from the Quest needs a long enough run (2,600 frames), because runs above 72 FPS end earlier.
- `--ao` turns ambient occlusion on. On Android: `--es ao 1`. `ao=` in the `[PERF]` line says whether it was drawn.
- `--characters=N` draws N animated foxes on a floor, and `--character-model=<name>` another model from `assets/models`. On Android: `--es characters N` and `--es character_model <name>`.
- In VR, also take a picture of both eyes (`adb exec-out screencap -p`). A missing eye looks like a speedup.

**Where it stands** (Sponza, Mali-G610 phone, 2712×1220, frame p50): 24.8 ms on Vulkan and WebGPU while nothing moves, 25.3 ms with a moving camera, which redraws a cascade in about every fifth frame, and about 35.5 ms when all shadows are redrawn (`shadow_draws=4` in the `[PERF]` line). Of Vulkan's GPU time, redrawing shadows takes 11 ms, the world 21 ms, bloom, tonemapping and UI 2.8 ms. That was with the smaller settings panel from before `6aac595`. The new one covers most of the phone's screen, and with it bloom, tonemapping and UI take 5.2 ms and the frame about 27 ms. Leave the UI out with `--es ui none`, or measure old and new builds with the same one. Measured again later without the UI, on Vulkan: 22.9 ms while nothing moves, 29.0 ms with one moving object, which was 33.0 ms before distant shadows could lag.

Quest 3S (both eyes, frame p50, CPU culling, which the automatic mode picks, without the UI): 17.9 ms while nothing moves, of which the world takes about 16 ms and bloom and tonemapping about 1.6 ms. With one moving object it takes 20.4 ms, of which shadows take 2.3 ms. That is with single draws, measured with `--no-mdi`, which the automatic mode now uses there. With multi-draw it is 19.0 and 21.6 ms. 100 characters reach 72 FPS. Measured with the headset on a table, so don't compare with the older 29.7 ms (CPU culling) and 32.1 ms (GPU + Hi-Z). 72 FPS needs 13.9 ms. With 2,000 boxes it takes 28.9 ms, and with 3,000 and GPU culling 27.9 ms. Older, faster numbers don't count, because one eye was missing most of the scene ([history](renderer-history.md#culling-choice-on-quest-and-the-missing-eye)).

## Next Steps, by Priority

Each step should fit in one session. Finished steps are removed, and the others keep their numbers, because other roadmaps refer to them.

### 4. Materials and custom shaders
The design is agreed: [materials-proposal.md](materials-proposal.md). Materials are values and textures plus an author's `fragment()`, and `light()` and `ambient()` for stylized looks, in plain WGSL.
- **Its steps 1 to 5 are done:** one buffer for the values of all materials with multi-draw, and a uniform buffer per material for single draws and WebGPU ([history](renderer-history.md#one-buffer-for-the-values-of-materials)); then metallic, roughness, emissive, occlusion, cutout and both sides ([history](renderer-history.md#fuller-materials)); then shaders by authors with `fragment()` ([history](renderer-history.md#custom-fragment)); then looks: realistic, toon, Blinn-Phong, unlit and an author's own ([history](renderer-history.md#light-and-ambient)); then `vertex()`, and shaders that are kept for the next start ([history](renderer-history.md#vertex-and-kept-shaders)).
- **Still to measure and look at on the phone and the Quest,** because neither was ready when step 5 was built (2026-12-27; the Quest waited for its power button). The builds for both pass.
  - **Sponza, old and new in turns:** `686f6b0` against the commit of step 5, as under [Benchmark](#build-test-benchmark), the phone also with `--es renderer WEBGPU`. It must not be slower. On the PC it isn't.
  - **The start:** once with `--es clear_shader_cache 1`, then without. `[PERF] shaders` has to say `made=0` the second time, and `[PERF] start` tells the time.
  - **The flags,** `--es flag_demo 1 --es load_scene 1`: they wave without tearing at the edges, their shadows on the wall move with them and have the same holes, both eyes show the same, and nothing disappears at the edge of the view when the head turns.
- **Next is its step 6: outlines and looks for the whole picture.** Outlines per material, such as for toon, and an author's own full-screen passes.
- **To decide first:** how outlines are drawn (the mesh once more, a bit larger and from behind, or found in the depth and normals of the finished picture), and where an author's full-screen passes go: before or after bloom and tonemapping, and in which order.
- **Watch out:** a second draw per object costs phones and headsets the most; an outline that is made larger in `vertex()` also has to be known to culling (`@move_max`); a full-screen pass that reads neighboring pixels can't stay in tile memory.
- **Files:** `material_shader.c`, `material_shader_system.c`, `render_view_world.c`, `renderer_frontend.c`, `render_graph.c`, `tonemap.wgsl`.
- **Done when:** a toon object has an outline that follows its `vertex()`, and an author's pass changes the whole picture, on both backends and in VR, and Sponza without them is not slower.

### 6. Compressed textures: size of Android apps
Built and measured on PC, phone and Quest ([history](renderer-history.md#compressed-textures)). `-Druntime-importers=false` leaves the images out: 231 instead of 445 MB for the testbed ([history](assets-history.md#step-3-part-2-cooked-textures-memory-footprints-and-builds-without-importers-2026-12-26)).
- **Decided:** each project chooses in its export settings (`project.yproj`, see [roadmap-editor.md](roadmap-editor.md#project-layout-projectyproj)). Only this setting is missing.
- **Watch out:** without the images, a GPU that can't read ASTC has no textures.

### 7. Anti-aliasing in VR
FXAA is built and off by default ([history](renderer-history.md#anti-aliasing-fxaa)).
- **Still to do:** 4x MSAA in VR for comparison with FXAA, which costs 3.4 ms per frame on the Quest: a 4x HDR image and depth buffer for the world pass, resolved at its end so that they never leave the tile memory. Edges flicker visibly on the Quest when the head moves, so VR needs it most.
- **Decision needed:** FXAA or MSAA in VR, after looking at both in the headset. TAA is a separate, later step because it needs motion vectors.

### 9. Better and faster ambient occlusion
Ambient occlusion is built and off by default ([history](renderer-history.md#ambient-occlusion)). It costs 0.1 ms on a PC, 5 ms on the phone and 4 ms on the Quest, too much to turn it on there.
- **Darken only the light from all around,** not the sun and glowing surfaces. The world shader then needs the result, so the depth has to be drawn before the world. That costs extra, so only do it while ambient occlusion is on.
- **Quality levels,** with a cheap one for phones and headsets: fewer searches (2 instead of 4 steps), 8-bit images instead of `RGBA16F`, and a smaller copy of the depth for the steps furthest away.
- **Settings** for radius and strength.
- **Done when:** sunlit places keep their brightness, and the cheap level takes at most 2 ms on the phone and the Quest.

### 10. Simpler meshes for distant objects (LOD)
- **Decided (owner, 2026-12-25):** as Godot does it, with meshoptimizer bundled. Import makes a few simpler versions of each mesh, as extra index lists for the same vertices, and culling picks one by its size on the screen. Only its simplifier is used, behind a small header of our own.
  - **It can be turned off for each mesh** in its `.import` file, because some look broken when simplified, above all skinned ones.
  - **Not chosen:** clusters as in Nanite, which need strong PCs and don't suit phones or headsets. They could follow later for PCs. Simpler meshes made by artists can follow too.
  - **Measured:** meshoptimizer (MIT, its simplifier and allocator are 3,139 lines of C++). It builds with our Zig for Linux, Windows, Android and the web, and needs no C++ library, only a 4-line `operator new` and `delete`. A program grows by about 30 KB; `libengine.so` has 6.3 MB.
  - Sponza goes from 262,267 to 132,365 triangles with at most 1% error, and to 26,076 with at most 5%, in 1.4 s on one core. How that looks and how much faster frames get wasn't checked: do that first, and leave it out if it doesn't help.
- **Scope:** the cooker creates them and saves them in `.y_model`; culling picks one by size on screen; far shadow cascades use the simpler ones.
- **Files:** `asset_cook_model.c`, `asset_cooked_model.c`, `render_scene.c`, `gpu_driven.c`, `builtin.cull.compute.wgsl`.
- **Done when:** Sponza's shadow triangles drop clearly without a visible difference.

### 11. Several camera textures per frame
Cameras draw into textures ([history](renderer-history.md#cameras-that-draw-into-textures)), but only one per frame, and none in a frame whose window shows a world. That is enough for the editor and for previews.
- **Why:** split view in the editor, minimaps, mirrors, and a game with a second live view, all moving at the same time.
- **Scope:** culling lists, instance data, uniforms, shadow cascades and picking per camera instead of once; HDR images shared between cameras of the same size; a limit per frame, so that the rest take turns as now.
- **The API stays** ([camera_texture.h](../engine/src/renderer/camera_texture.h)), so nothing that uses it changes.
- **Files:** `camera_texture.c`, `render_scene.c`, `render_extract.c`, `renderer_frontend.c`, `render_view_world.c`, `gpu_driven.c`.
- **Done when:** a world in the window and three moving camera textures are drawn in the same frame, on both backends and with the Render Thread, and one view costs what it does today.

### Smaller items
- **Unlit materials of glTF files** (`KHR_materials_unlit`) are still drawn realistically. The importer only has to write `light = "unlit"`, and all models are cooked again then.
- **New letters make Vulkan wait:** `vulkan_renderer_texture_write_data` waits for the queue (`vulkan_command_buffer_end_single_use`), once each time the UI's font atlas gets letters that were never shown. Copying them with the frame's own commands would avoid it.
- **Automatic culling on WebGPU uses the CPU up to 25,000 objects.** That is right on a PC, but with 4,000 meshes on the phone GPU + Hi-Z takes 46.8 instead of 60.4 ms, as fast as Vulkan (47.2 ms). Other phones and numbers of meshes have to be measured before a rule for it ([numbers](renderer-history.md#4000-meshes-on-the-phone-webgpu-against-vulkan)).
- **Point lights, further steps:** fill the grid of lights in a compute shader once more than 256 are needed, and give each cell a tighter fit (cells have about 3 times the lights that reach a place in them). Measure first: filling it on the CPU takes 0.1 ms on the PC.
- **Sponza's 3 lights cost 5.4 of 22.8 ms on the phone,** because without a range they reach through the whole building. A `range` in the scene file would save most of that, but changes the pictures.
- **Sponza's plants and chains are drawn as *blend*,** as before, because their textures have an alpha channel. Cutout would sort them right and give their shadows holes, but changes the pictures.
- **Generated tangents are turned around** where the texture isn't mirrored (`geometry_generate_tangents` multiplies the direction with the handedness), so bumps of normal maps probably look like dents there. Found with the flag, from before it. Fixing it changes the pictures, and all models have to be cooked again (`ASSET_COOKED_VERSION`).
- **The pointer doesn't notice what moves under it:** picking only looks again when the pointer moves.
- **Validation at the end of a Debug run on Vulkan:** `vkDestroyPipeline` says 1 or 2 pipelines are still in use. It was there before and does no harm that was seen.
- **Tonemapping as a subpass (low priority):** see "Tried" below.

## Renderer Backlog

Ideas without a place in the order above. **(G)** means Godot 4 has it. Most come from its [feature list](https://docs.godotengine.org/en/stable/about/list_of_features.html) (development version, read 2026-12-24); a few that the list leaves out, such as morph targets, billboards, saved pipelines and debug views, are from memory. Before starting one, turn it into a step with scope, files and "done when".

**Lights and shadows**
- Spot lights **(G)**, area lights **(G)**, and pictures projected by lights **(G)**
- Shadows for point and spot lights **(G)**
- Soft shadows that get blurrier with distance **(G)**; shadow edges use a fixed blur today
- Contact shadows from the depth picture **(G)**
- Lights and shadows that fade out with distance **(G)**
- Layers that decide which lights affect which objects **(G)**

**Indirect light (global illumination)**

The plan is one system of light probes that different sources can fill. The world shader only asks how much light arrives at a point, so games don't need to know which source is active. In this order:
1. **Baked probes (G):** works on every device, also phones, Quest and the web. Needs a path tracer in compute shaders to bake them, with its own search tree over the triangles (BVH). Watch out for light leaking through thin walls.
2. **SSIL (G):** small-scale detail from the screen, and it reacts to moving objects. Build it together with ambient occlusion (step 9), as both read depth and normals (`ambient_occlusion.wgsl` works out normals from the depth).
3. **Live probe updates on PC:** for scenes and lights that change. Trace the light through distance fields, which is the useful part of SDFGI **(G)**, or with ray tracing hardware.
4. **Neural Irradiance Volume (NIV):** a small neural network (1–5 MB) that stores the baked light of a mostly static scene, from [this paper](https://arxiv.org/html/2602.12949v1). It can be trained with the path tracer from 1 and would suit the AI layer in the [engine roadmap](roadmap-engine.md#directions) as a first project.
   - **For:** about 10 times less error than probes with the same memory, no noise, lights moving objects, and can learn one or two changing values such as the time of day.
   - **Against:** diffuse light only; moving objects don't change the light around them; large worlds must be split; Sponza bakes for about 30 minutes on an RTX 4090.
   - **Speed at 1080p, largest version:** 1.35 ms on RTX 4090, 5.2 ms on RTX 2080 Ti (half resolution: 0.37 and 1.3 ms). It relies on the GPU's matrix units, which plain WGSL can't use. Too slow per pixel on phones (about 100 ms at half resolution, estimated from 0.19 TFLOPS on Mali-G610). There it could be unpacked into probes while loading.
   - **Before shipping:** check for patents.

Not planned: **voxel GI (G)**, which does much the same as 3 and would be a second system to maintain, and **radiance cascades in 3D**, which need a lot of memory. Radiance cascades do suit 2D lights — planned together with the unified 2D Canvas renderer in [roadmap-2d.md](roadmap-2d.md).

Also: baked lightmaps for static surfaces, if probes aren't detailed enough **(G)**.

**Reflections**
- Reflection probes with box correction **(G)**, and screen-space reflections **(G)**
- Ray tracing for shadows, reflections and indirect light. Possible through `.spv` shaders on Vulkan; `naga` covers only part of it

**Sky, fog and weather**
- Sky from an HDR panorama **(G)**, and a calculated sky that follows the sun **(G)**. Only cubemap pictures work today
- Updating the sky's light while the game runs **(G)**; it is baked on the CPU when a sky loads
- Distance and height fog **(G)**, volumetric fog with light shafts **(G)**, clouds

**Materials**
- Node editor for shaders **(G)**; the UI already has a node graph widget
- Depth from textures (parallax) **(G)**, detail textures **(G)**, projection from three sides (triplanar) **(G)**, vertex colors **(G)**
- Clear coat, anisotropic highlights, skin (subsurface), glass with refraction **(G)**
- Outlines and own full-screen looks (step 6 of the [materials proposal](materials-proposal.md#steps))
- Fading objects by distance, with dithering **(G)**
- Fewer sparkles on shiny bumpy surfaces (roughness limiter) **(G)**
- Texture filter and repeat set per material **(G)**

**Effects and objects**
- Particles on the GPU **(G)**, with trails, collisions and forces **(G)**
- Decals **(G)**
- Many copies of any mesh in one draw, for grass and crowds **(G)**. Only the cube stress test does this today
- Shapes that blend (morph targets), for faces **(G)**. They would run in the skinning shader
- Characters that share their vertices while in the same pose, and fewer updates for distant ones
- Pictures that face the camera, and text in the 3D world **(G)**. UI panels in the world exist
- Terrain and wind-bent GPU grass: planned as an optional off-by-default plugin in [roadmap-terrain.md](roadmap-terrain.md). Water (oceans, lakes, spline rivers, underwater) is planned in [roadmap-water.md](roadmap-water.md), and pre-fractured destruction in [roadmap-destruction.md](roadmap-destruction.md)
- Transparent objects that overlap each other in the right order (they are sorted by object today)

**Cameras and post-processing**
- Orthographic world camera **(G)**, several cameras or split screen **(G)**. Drawing a camera into a texture is built
- Automatic exposure **(G)**
- Depth of field **(G)**, motion blur, lens effects such as vignette and film grain
- Color grading with a lookup texture **(G)**, brightness, contrast and saturation **(G)**
- AgX tonemapping **(G)**, and dithering against visible color steps **(G)**
- HDR displays **(G)**
- Custom full-screen effects written by the game **(G)**

**Smooth edges and resolution**
- MSAA **(G)**, which is cheap on phones and usual in VR. Compare it with FXAA there
- Motion vectors, then TAA **(G)** and upscaling such as FSR **(G)**
- World at a lower resolution than the UI **(G)**, changing by itself to hold the frame rate

**Speed**
- Meshlets, chosen automatically from the scene analysis. Needs mesh shaders or a compute version
- Drawing depth first to avoid shading hidden pixels **(G)**. Not expected to help on phones; measure
- Variable shading rate outside VR **(G)**
- Preparing shaders before they are first seen **(G)**
- Loading textures and meshes when needed, and staying within the GPU's memory **(G for textures)**
- Compute work next to drawing (async compute)
- Recording draws on several threads, or a separate render thread **(G)** — planned in [roadmap-threading.md](roadmap-threading.md) as a compact double-buffered `STAGE_RENDER_EXTRACT` snapshot + configurable 2-stage Pipelined Render Thread (`0-lag` mode kept for OpenXR VR & Web)
- Steady frame times on Android (frame pacing)
- Hiding objects by distance **(G)**

**2D games**
- Sprites, animated sprites, tile maps, 2D cameras, parallax layers **(G)**
- 2D lights and shadows **(G)**, with radiance cascades for bounced light
- A mode without the 3D passes, also useful for apps

**Safety and tools**
- Rebuilding the renderer by itself after the GPU is lost. Rebuilding works, but nothing starts it in that case
- Lines, boxes and shapes for debugging **(G)**, and names for passes in RenderDoc
- Views for wireframe, normals, overdraw, lights per pixel **(G)**
- A list of GPU memory per texture, mesh and buffer **(G)**
- Screenshots in the game **(G)** (`renderer_picture_save()` exists for the picture tests, but the window has to be set up for it) and video recording frame by frame **(G)**
- Checking on macOS, iOS, and on GPUs from Intel and Qualcomm phones

The rest of the engine (physics, audio, editor and so on) and long-term directions such as embedded, networked games, apps and AI are in the [engine roadmap](roadmap-engine.md).

## Decisions and Reasons

- **WGSL + `naga` instead of Slang or GLSL:** one language for both backends, no tools to install, and shaders can change at runtime. Slang worked in a pilot but adds a large compiler for no gain in speed.
- **CPU culling for normal scenes, GPU + Hi-Z for large ones:** on the phone, CPU culling is slightly faster in Sponza. The GPU wins from about 1,000 meshes with multi-draw, or 25,000 objects without. On the Quest, the CPU's way draws one at a time, which is faster there, so the GPU only takes over above 2,000. Below 1,000 it depends on how much is hidden behind other things, which the scene analysis doesn't know: 400 boxes are faster with Hi-Z on phone and Quest, Sponza's 401 meshes are not.
- **Swapchain images:** `max(surface minimum, frames in flight + 1)`. One more made Mali 9% slower; why is unknown.
- **Bloom at a quarter of the size:** 0.8 instead of 1.9 ms on the phone, and it looks the same.
- **Skinning in a compute shader, as Godot does:** each mesh is bent once per frame, and everything that draws it (4 shadow cascades, both eyes, picking, multi-draw) works as with a static mesh. Bending in each vertex shader would repeat it for all of them. The price is memory: every character has its own vertices.
- **Skin data beside the vertices, not in them:** 24 bytes per vertex that static meshes, the large majority, don't pay.
- **One skeleton per mesh file, 4 joints per vertex:** the first glTF skin and `JOINTS_0`. This covers a character per file without a way to name and share skeletons.

## Tried, Little or No Gain

- **Shadow atlas at half the width and height:** saves only 2 of 11 ms on the phone. Triangles are the cost, not pixels.
- **Fewer image stores by merging passes:** kept, but only 1% faster.
- **Tonemapping as a subpass of the world pass:** saved 0.4 ms in a small test. It doesn't work with bloom, which reads neighboring pixels and is on by default. `naga` also needs a SPIR-V fix-up for it.
- **Reading the shadow map with `textureLoad` instead of `textureGather`:** 0.5 ms slower on the phone too, and its slowest frames are no better (p95 28.2–29.3 against 27.8–28.2 ms with a moving camera).
- **3 frames in flight, or 4x instead of 16x anisotropic filtering:** little or no difference on the phone.
- **Drawing hidden objects with 0 instances (GPU culling):** Mali spends time on each such draw, so only visible ones are written now.

## Gotchas

- **Foveated rendering:** only render passes that draw both eyes into HDR images of their size use the headset's density map (`is_foveated`), so sky and world. Their pipelines need a flag for it, also while it is off. It needs dynamic rendering, so `--vulkan-legacy` goes without.
- **Both eyes are drawn by one draw:** a value that differs per eye has to be an array of two in the uniform (`,per_eye` in the `.shadercfg`), which the shader reads with `view_index`. A shader for a render pass with `per_eye` needs a `MULTIVIEW` variant, and has to read the previous pass's image from the same layer. Leave `layerCount` at 1: `viewMask` chooses the layers.
- **Look at panels and controller beams in VR, too:** the picture tests have the UI off. A beam once was missing in the right eye, only without Hi-Z, on an NVIDIA driver ([history](renderer-history.md#vr-both-eyes-at-once-multiview)).
- **Run `--stress-swap` and `--stress-rebuild` one after the other:** six at once, in a Debug build, filled the graphics memory (`vkAllocateMemory` failed), and two of them crashed in `vulkan_image_create`.
- **Headset images are sRGB,** so the GPU converts what is written to them. Colors here are already ready for the display, so every shader that writes to the window or an eye has to return `target_color(...)`, as `tonemap.wgsl` does. Do not use a view without sRGB instead: it cost 2.7 ms per frame on the Quest.
- **Cull with the matrices of the eyes that are drawn,** not with the window's camera. An eye sees more to the sides and turns with the head.
- **Shared passes:** viewport and scissor carry over from what was drawn before. The sky once disappeared on Vulkan only, and only seen from outside the scene. Call `renderer_viewport_reset()` and `renderer_scissor_reset()`.
- **Mali can't time part of a pass:** in-pass timestamps read 0, so `post` includes the UI and `world` the skybox.
- **WebGPU GPU times** need about 2 seconds to appear, because the length of a timestamp tick is measured against the CPU clock.
- **`adb install` without `--no-incremental`** can start the app before the APK has arrived. It then crashes with `SIGBUS` in `extract_assets`.
- **Android signing key:** the build silently makes a new one if `.zig-cache` was cleared, and the APK then no longer installs over the old one. Save `.zig-cache/o/bc1f7e04f2bc572724ba1eca2726fdd9/zig-generated.keystore` first. A new worktree also makes its own: build once, copy the project's key over it, and build again. A key that is there before the first build makes `keytool` fail.
- **`apksigner`:** two at the same time can crash.
- **After changes to how models are read or cooked**, raise the importer's `version` or `ASSET_COOKED_VERSION`, so that all models are cooked again.
- **A change that shadows depend on** (`alpha_cutoff`, the color's alpha, cutout itself) has to raise `material_system_shadow_revision_get()`, or the shadow cache shows the old one.
- **A material with a `vertex()` and the time** draws the shadow cascades it is in anew in every frame. Without the time (`in.time`), its shadows are kept like others.
- **A model's generated tangents can point against the texture's x direction,** see "Smaller items". In a `vertex()`, don't rely on their direction.
- **A shader with another look counts as another shader,** here and in the next point.
- **More than 16 pairs of shader and variant in one scene,** or more than 7 kinds of shadows (shaders with holes or a `vertex()`), are drawn one by one instead of with multi-draw (`GPU_CULL_CAMERA_LISTS`, `GPU_CULL_SHADOW_LISTS`). A warning says so.
- **An array in workgroup memory** must not have the same type and length as one in a storage buffer: `naga` then makes SPIR-V that the validation layer rejects.
- **WGSL:** `select()` evaluates both sides, so branch around texture samples. Browsers are stricter than `naga`, so check new shaders in one.
- **Testing on Quest:** the headset pauses the app or goes to sleep when it is taken off. To compare builds, don't wear it, because each run then looks elsewhere. Put it on a table, keep it awake with `adb shell am broadcast -a com.oculus.vrpowermanager.prox_close`, and afterwards go back to normal with `... -a com.oculus.vrpowermanager.automation_disable`. If it shows "Press the power button to enable cameras and microphones", no VR app starts until someone presses it. Compare a screenshot of each run. Connecting the phone at the same time makes `adb` fail with "more than one device", so use `adb -s`.

## Known Bugs

- `vulkan_renderer_texture_read_data` takes the image from an undefined layout, so a driver may throw its content away before it is copied. Found by reading the code on 2026-12-27, not seen: nothing calls it. To fix with step 9 of the [2D renderer](roadmap-2d.md).
- `vkQueueSubmit` failed once while loading on the phone. An experiment that removed an upload barrier was on. Not seen again in about 50 runs; failed calls now print their error code.
- When the testbed closes after the picture tests, validation says that one or two pipelines are destroyed while a command buffer still uses them (`VUID-vkDestroyPipeline-pipeline-00765`; with `--vulkan-legacy` also a framebuffer and a render pass). Seen on 2026-12-27 in all Vulkan modes and in VR; nothing visible comes of it.
- One of six RTX 3070 runs took 4.5 instead of 1.4–1.7 ms per frame. The cause is unknown.
