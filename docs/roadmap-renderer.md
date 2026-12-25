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

**A frame:** posing skinned meshes (compute, once also in VR) → object upload and culling → shadows (4 cascades, each only if the sun turned, an object in it changed, or the camera left the area it covers; distant ones may be up to 3 frames late) → skybox + world (one HDR pass) → bloom (quarter size) → tonemapping + UI (one pass) → picking, if the pointer moved. In VR all of this runs once for both eyes: images have a layer per eye, and Vulkan multiview draws into both (`view_index` in the shaders, `MULTIVIEW` variants). An object is drawn if one of the eyes can see it.

## Constraints

- **As few dependencies as possible, also at build time.** Shaders are written only in WGSL. Vulkan compiles them at runtime with the bundled `naga` library. A `.shadercfg` can point to a `.spv` file for things WGSL can't do.
- **Both backends show the same picture.** Vulkan also has to work with `--vulkan-legacy` and `--no-mdi`.
- **The renderer can be rebuilt or swapped while running**, without leaks. Game code never holds GPU pointers.
- **No heap allocations while drawing**, no warnings, no validation errors.
- **VR is Vulkan only**, because OpenXR has no WebGPU support. The web can't read pixels back, so there is no picking there.
- **Automatic choices** (such as culling) come from facts the mesh loader gathers, and the user can turn them off.
- **Phones count:** more triangles, passes and stored images cost more there than on a PC.
- **Limits:** 4,096 meshes and 4,096 geometries per scene, 16 point lights, a fixed vertex buffer of 2 million vertices (1 million on the web) and 2 million indices. No MSAA or other anti-aliasing yet.

## Key Files

| Files | What they do |
| --- | --- |
| `engine/src/renderer/renderer_frontend.c` | Frame, render graph setup, bloom, tonemapping, culling choice, VR eyes |
| `engine/src/renderer/render_graph.c` | Pass order, barriers, transient images |
| `engine/src/renderer/render_scene.c`, `render_objects.c` | Scene handles, list of objects with revision numbers |
| `engine/src/renderer/views/render_view_world.c` | World and shadow drawing, object uploads, GPU culling |
| `engine/src/renderer/shadow_map.c` | Cascade sizes, matrices and culling planes, and which cascades are out of date (`SHADOW_CACHE`) |
| `engine/src/renderer/gpu_driven.c` | Compute culling |
| `engine/src/systems/animation_system.c` | Skeletal animation: sampling, blending and joint matrices on the CPU |
| `engine/src/renderer/skinning.c`, `builtin.skinning.compute.wgsl` | Bends skinned meshes on the GPU, boxes around their poses |
| `engine/src/renderer/views/render_view_pick.c` | Object under the pointer |
| `vulkan_renderer/src/renderer/vulkan/` | `vulkan_backend.c`, `vulkan_mdi.c` (multi-draw), `vulkan_upload.c`, `vulkan_timing.c` (GPU times), `vulkan_xr.c` (VR) |
| `webgpu_renderer/src/renderer/webgpu/webgpu_backend.c` | WebGPU backend |
| `assets/shaders/shader.wgsl`, `shadow.wgsl` | World material (also samples the shadows), shadow pass |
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

**Picture tests** (`zig build pictures`, about 65 s, 40 s longer the first time): draws Sponza from inside and outside with CPU, GPU and GPU + Hi-Z culling, on Vulkan (default, `--vulkan-legacy`, `--no-mdi`), on WebGPU, and in VR with both eyes, in Monado's simulator without a headset.

- **Changes that need new shadows:** the sun turns, a box is added, moved, hidden, shown, moved for 60 frames and removed, shadows are switched off and on, a resize, a rebuild, the camera moves and turns for 60 frames. The first frame after each has to look the same as one whose shadows were certainly drawn anew. Distant shadows may not lag there, except for the box that moves for 60 frames: after it stops, they have 3 frames to catch up.
- It also fails if the shadows are drawn again while nothing moves, twice in one frame (VR), all the time while the camera moves, or all four for a distant box.
- Each picture is compared with Vulkan's (strictly) and with the small ones in `test/pictures/saved` (loosely, as GPUs differ). In VR the strict comparison is with CPU culling.
- If it fails, `zig-out/pictures` has the full pictures, what differs (three times brighter) and the logs.
- **After a wanted change of the picture:** look at the new pictures, then save them with `zig build pictures -Doptimize=ReleaseFast -- --update` and commit them.
- Other testbed flags go behind `--` too: `--gpu=low` tests the other GPU, and `--no-sky` has to fail. With `--characters=9`, the comparisons with the saved pictures fail, and so do the changes of the box, which is outside the view there. Everything else must not.
- The testbed draws at 1280×720 here, whatever size its window gets. The UI is off, so UI changes don't matter.
- In a Debug build it also checks with validation (about a minute): `zig build pictures`, then `grep -E "VUID|ERROR" zig-out/pictures/*/log.txt`. The message about `VkPhysicalDeviceTimelineSemaphoreFeatures` comes from Monado. The first start takes minutes, because Debug imports the models slowly.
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
- `--meshes=N` (up to 4,096) draws a grid of boxes instead of Sponza, and `--no-shadows` turns shadows off. On Android: `--es meshes N` and `--es no_shadows 1`.
- `--characters=N` draws N animated foxes on a floor, and `--character-model=<name>` another model from `assets/models`. On Android: `--es characters N` and `--es character_model <name>`.
- In VR, also take a picture of both eyes (`adb exec-out screencap -p`). A missing eye looks like a speedup.

**Where it stands** (Sponza, Mali-G610 phone, 2712×1220, frame p50): 24.8 ms on Vulkan and WebGPU while nothing moves, 25.3 ms with a moving camera, which redraws a cascade in about every fifth frame, and about 35.5 ms when all shadows are redrawn (`shadow_draws=4` in the `[PERF]` line). Of Vulkan's GPU time, redrawing shadows takes 11 ms, the world 21 ms, bloom, tonemapping and UI 2.8 ms. That was with the smaller settings panel from before `6aac595`. The new one covers most of the phone's screen, and with it bloom, tonemapping and UI take 5.2 ms and the frame about 27 ms. Leave the UI out with `--es ui none`, or measure old and new builds with the same one. Measured again later without the UI, on Vulkan: 22.9 ms while nothing moves, 29.0 ms with one moving object, which was 33.0 ms before distant shadows could lag.

Quest 3S (both eyes, frame p50, CPU culling, which the automatic mode picks, without the UI): 17.9 ms while nothing moves, of which the world takes about 16 ms and bloom and tonemapping about 1.6 ms. With one moving object it takes 20.4 ms, of which shadows take 2.3 ms. That is with single draws, measured with `--no-mdi`, which the automatic mode now uses there. With multi-draw it is 19.0 and 21.6 ms. 100 characters reach 72 FPS. Measured with the headset on a table, so don't compare with the older 29.7 ms (CPU culling) and 32.1 ms (GPU + Hi-Z). 72 FPS needs 13.9 ms. Older, faster numbers don't count, because one eye was missing most of the scene ([history](renderer-history.md#culling-choice-on-quest-and-the-missing-eye)).

## Next Steps, by Priority

Each step should fit in one session.

### 1. VR: from which size the Quest should cull on the GPU
Small. Both eyes are drawn at once, and the automatic mode uses single draws on the Quest while it culls on the CPU ([history](renderer-history.md#single-draws-on-the-quest)).
- **Open:** from 1,000 geometries it changes to GPU culling + Hi-Z with multi-draw. That limit is from before, when the CPU also used multi-draw. At 900 boxes, single draws are now 5 ms faster than multi-draw, so the limit may be too low there.
- **Scope:** measure `--meshes=1000`, `2000` and `4000` with `--no-mdi` and in the automatic mode, and give the Quest its own limit if needed. Also check in the `[PERF]` line that the automatic mode has `mdi=0` in Sponza and `mdi=1` with 1,000 boxes: so far only unit tests check this.
- **Also:** compare the phone before and after multiview. It draws one view as before, but shares some of the code.
- **Done when:** the automatic mode is as fast as the best choice in every scene measured.

### 2. VR: less detail at the edge of view (foveated rendering)
- **Scope:** use the headset's own support (`XR_FB_foveation` with a Vulkan density map), with a setting for its strength.
- **Files:** `platform_xr.c`, `vulkan_xr.c`, `vulkan_device.c`.
- **Watch out:** it works on the images the headset provides, but our world is drawn into an HDR image first. That one needs the density map.
- **Done when:** Sponza is clearly faster on Quest, text in the middle stays sharp, and the setting can turn it off.

### 3. Picking without waiting
Each time the pointer moves, the CPU waits until the GPU has finished: `vkQueueWaitIdle` on Vulkan, a blocking device poll on WebGPU.
- **Scope:** copy the pixel within the frame and read it one or two frames later. Also supports mapping pointer coordinates to an offscreen viewport rect for [roadmap-editor.md](roadmap-editor.md).
- **Files:** `render_view_pick.c`, `texture_read_pixel` in both backends, `renderer_types.inl`.
- **Done when:** nothing waits while the pointer moves, hover still finds the right object, and a rebuild or swap with a read in progress is safe.

### 4. Materials and custom shaders: the design
- **Decision needed:** this session ends with a proposal, not with code. Plan materials, custom shaders and the later node editor together, so the work isn't done twice.
- **Questions:** how a material lists its values and textures; how a custom shader plugs into the world shader (like Godot's `fragment()` functions, in WGSL); how multi-draw handles materials with different shaders; how shaders are cached; what works on the web.
- **Files to read:** `material_system.c`, `shader_system.c`, `shader_preprocessor.c`, `vulkan_mdi.c`, `shader.wgsl`.
- **Done when:** the design is agreed and split into steps here.

### 5. Fuller materials
Materials have color, specular and normal maps, a color and shininess. Metallic and roughness come from glTF textures or are guessed; their plain numbers and the transparency value are ignored.
- **Scope:** metallic, roughness, glow (emissive) and baked occlusion as values and textures, and alpha cutout for leaves and fences, also in the shadow pass. Follow the design above.
- **Files:** `resource_types.h`, `mesh_loader.c`, `material_loader.c`, `material_system.c`, `shader.wgsl`, `shadow.wgsl`, `vulkan_mdi.c`.
- **Watch out:** cutout makes shadows slower on phones, so only draw those objects that way.
- **Done when:** the glTF sample models for these features look right on both backends, and Sponza is not slower.

### 6. Compressed textures
Textures are uploaded uncompressed (4 bytes per pixel).
- **Decision needed first:** which encoder, as it is a new dependency or our own code, and whether textures are compressed at import or shipped in both formats.
- **Scope:** BC7 for PC, ASTC for phones and Quest, with mipmaps stored in the file. Uncompressed as the fallback.
- **Files:** `image_loader.c`, `texture_system.c`, `vulkan_image.c`, `webgpu_image.c`, `RHI_CAPABILITIES`.
- **Done when:** Sponza looks the same, and its texture memory, loading and frame time are measured on PC, phone and Quest.

### 7. Anti-aliasing (FXAA)
- **Scope:** FXAA after tonemapping and before the UI, with a setting. TAA is a separate, later step because it needs motion vectors.
- **VR needs it most:** edges flicker visibly on the Quest when the head moves. Compare with MSAA there before choosing.
- **Files:** a new `.wgsl` and `.shadercfg`, `renderer_frontend.c`, `game_ui.c`.
- **Watch out:** tonemapping and UI share a pass today, and FXAA has to read the tonemapped picture, so this splits it. Measure that on the phone.
- **Done when:** edges are smoother on both backends, text stays sharp, and the cost on the phone is known. Off by default there if it is over 1 ms.

### 8. Many lights
- **Decision needed first:** clustered (3D grid) or tiled lights, and whether culling runs on the CPU or in compute. Bring a proposal.
- **Scope of the first session:** lights in a storage buffer instead of 16 uniforms, clusters, the world shader reads only its cluster's lights. Shadows for point lights and spot lights are not included, but leave room for spot lights.
- **Files:** `render_scene.c`, `render_view_world.c`, `shader.wgsl`, a new compute shader, both backends.
- **Done when:** 256 moving lights in Sponza run on both backends, and 16 lights are not slower than today.

### 9. Ambient occlusion (GTAO)
- **Scope:** half size, from the depth buffer, with a setting. It needs the depth to be stored, which costs memory bandwidth on phones.
- **Files:** a new shader, `renderer_frontend.c`, `render_view_world.c`.
- **Done when:** it works on both backends and its cost is measured on PC and phone.

### 10. Simpler meshes for distant objects (LOD)
- **Decision needed first:** write the mesh simplifier ourselves or bundle one.
- **Scope:** the loader creates them and saves them in `.y_mesh`; culling picks one by size on screen; far shadow cascades use the simpler ones.
- **Files:** `mesh_loader.c`, `render_scene.c`, `gpu_driven.c`, `builtin.cull.compute.wgsl`.
- **Done when:** Sponza's shadow triangles drop clearly without a visible difference.

### Smaller items
- **Camera-to-texture offscreen viewport (for [Editor](roadmap-editor.md), portals, minimaps):** render a `RENDER_SCENE` + `Camera` into a resizable `TEXTURE` (`TEXTURE_FLAG_IS_WRITEABLE`) displayed by `ywmaa_ui` inside `UI_ROLE_VIEWPORT`, with picking mapped to viewport-local coordinates. Done when resizing, rebuilding, or swapping Vulkan ↔ WebGPU leaves zero leaks or validation errors.
- **Debug lines & simple overlay shapes (for [Editor](roadmap-editor.md) gizmos, grid, bounds, physics):** zero-allocation per-frame batched unlit line/wireframe pass with two modes — depth-tested (editor grid, colliders, bounds) and depth-disabled overlay (Move/Rotate/Scale gizmos, selection outlines) — on both Vulkan and WebGPU.
- **Several windows:** a surface and swapchain per window, part 2 of [Several windows](roadmap-engine.md#several-windows).
- **Keep the sky's baked light across a renderer rebuild:** the CPU bakes the same light again each time. On Quest that was about 13 of the 34 s a rebuild took (Debug build, from the log of one run); most of the rest is loading textures. Keep the baked pixels in memory and only upload them again; the same goes for a backend swap. Done when a rebuild on Quest doesn't bake, the picture is the same, and the extra memory is noted. Files: `skybox.c`, `ibl_baker.c`, `material_system.c` (the BRDF table is baked there).
- **4,000 meshes, WebGPU against Vulkan on the phone:** the last numbers (43.5 against 46 ms) are from before the swapchain fix, so measure again before looking into it.
- **Positions-only vertex data for the shadow pass:** it reads whole 60-byte vertices today. Measure how much this saves before building it.
- **Vertex and index buffers that grow** instead of the fixed size.
- **HUD at the bottom of the phone screen:** the padding was too small at 2608×1220. The HUD was rebuilt since, so check whether it still happens.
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
2. **SSIL (G):** small-scale detail from the screen, and it reacts to moving objects. Build it together with ambient occlusion (step 9), as both read depth and normals.
3. **Live probe updates on PC:** for scenes and lights that change. Trace the light through distance fields, which is the useful part of SDFGI **(G)**, or with ray tracing hardware.
4. **Neural Irradiance Volume (NIV):** a small neural network (1–5 MB) that stores the baked light of a mostly static scene, from [this paper](https://arxiv.org/html/2602.12949v1). It can be trained with the path tracer from 1 and would suit the AI layer in the [engine roadmap](roadmap-engine.md#directions) as a first project.
   - **For:** about 10 times less error than probes with the same memory, no noise, lights moving objects, and can learn one or two changing values such as the time of day.
   - **Against:** diffuse light only; moving objects don't change the light around them; large worlds must be split; Sponza bakes for about 30 minutes on an RTX 4090.
   - **Speed at 1080p, largest version:** 1.35 ms on RTX 4090, 5.2 ms on RTX 2080 Ti (half resolution: 0.37 and 1.3 ms). It relies on the GPU's matrix units, which plain WGSL can't use. Too slow per pixel on phones (about 100 ms at half resolution, estimated from 0.19 TFLOPS on Mali-G610). There it could be unpacked into probes while loading.
   - **Before shipping:** check for patents.

Not planned: **voxel GI (G)**, which does much the same as 3 and would be a second system to maintain, and **radiance cascades in 3D**, which need a lot of memory. Radiance cascades do suit 2D lights (see 2D games), and their screen-space version is an alternative to SSIL.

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
- Toon shading **(G)** and outlines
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
- Terrain, water, grass that bends in the wind
- Transparent objects that overlap each other in the right order (they are sorted by object today)

**Cameras and post-processing**
- Orthographic world camera **(G)**, several cameras or split screen **(G)**, drawing a camera into a texture **(G)** for mirrors and monitors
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
- Saved Vulkan pipelines and SPIR-V, for faster starts and fewer hitches **(G)**
- Preparing shaders before they are first seen **(G)**
- Loading textures and meshes when needed, and staying within the GPU's memory **(G for textures)**
- Compute work next to drawing (async compute)
- Recording draws on several threads, or a separate render thread **(G)**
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
- **CPU culling for normal scenes, GPU + Hi-Z for large ones:** on the phone, CPU culling is slightly faster in Sponza. The GPU wins from about 1,000 meshes with multi-draw, or 25,000 objects without. Quest follows the same rule, but draws one at a time while the CPU culls. Below 1,000 it depends on how much is hidden behind other things, which the scene analysis doesn't know: 400 boxes are faster with Hi-Z on phone and Quest, Sponza's 401 meshes are not.
- **Swapchain images:** `max(surface minimum, frames in flight + 1)`. One more made Mali 9% slower; why is unknown.
- **Bloom at a quarter of the size:** 0.8 instead of 1.9 ms on the phone, and it looks the same.
- **Skinning in a compute shader, as Godot does:** each mesh is bent once per frame, and everything that draws it (4 shadow cascades, both eyes, picking, multi-draw) works as with a static mesh. Bending in each vertex shader would repeat it for all of them. The price is memory: every character has its own vertices.
- **Skin data beside the vertices, not in them:** 24 bytes per vertex that static meshes, the large majority, don't pay. A `.y_mesh` without a skeleton is written as before (version 2), one with a skeleton is version 3.
- **One skeleton per mesh file, 4 joints per vertex:** the first glTF skin and `JOINTS_0`. This covers a character per file without a way to name and share skeletons.

## Tried, Little or No Gain

- **Shadow atlas at half the width and height:** saves only 2 of 11 ms on the phone. Triangles are the cost, not pixels.
- **Fewer image stores by merging passes:** kept, but only 1% faster.
- **Tonemapping as a subpass of the world pass:** saved 0.4 ms in a small test. It doesn't work with bloom, which reads neighboring pixels and is on by default. `naga` also needs a SPIR-V fix-up for it.
- **Reading the shadow map with `textureLoad` instead of `textureGather`:** 0.5 ms slower on the phone too, and its slowest frames are no better (p95 28.2–29.3 against 27.8–28.2 ms with a moving camera).
- **3 frames in flight, or 4x instead of 16x anisotropic filtering:** little or no difference on the phone.
- **Drawing hidden objects with 0 instances (GPU culling):** Mali spends time on each such draw, so only visible ones are written now.

## Gotchas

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
- **Meshes imported before 2026-12-24 from glTF** have upside down textures, and wrong light if the file has no normals. Delete their `.y_mesh` files, so they are imported again.
- **WGSL:** `select()` evaluates both sides, so branch around texture samples. Browsers are stricter than `naga`, so check new shaders in one.
- **Testing on Quest:** the headset pauses the app or goes to sleep when it is taken off. To compare builds, don't wear it, because each run then looks elsewhere. Put it on a table, keep it awake with `adb shell am broadcast -a com.oculus.vrpowermanager.prox_close`, and afterwards go back to normal with `... -a com.oculus.vrpowermanager.automation_disable`. If it shows "Press the power button to enable cameras and microphones", no VR app starts until someone presses it. Compare a screenshot of each run. Connecting the phone at the same time makes `adb` fail with "more than one device", so use `adb -s`.

## Known Bugs

- `vkQueueSubmit` failed once while loading on the phone. An experiment that removed an upload barrier was on. Not seen again in about 50 runs; failed calls now print their error code.
- One of six RTX 3070 runs took 4.5 instead of 1.4–1.7 ms per frame. The cause is unknown.
