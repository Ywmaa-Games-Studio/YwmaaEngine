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

**A frame:** object upload and culling → shadow atlas (4 cascades) → skybox + world (one HDR pass) → bloom (quarter size) → tonemapping + UI (one pass) → picking, if the pointer moved. In VR all of this runs once per eye.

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
| `engine/src/renderer/shadow_map.c` | Cascade sizes, matrices and culling planes |
| `engine/src/renderer/gpu_driven.c` | Compute culling |
| `engine/src/renderer/views/render_view_pick.c` | Object under the pointer |
| `vulkan_renderer/src/renderer/vulkan/` | `vulkan_backend.c`, `vulkan_mdi.c` (multi-draw), `vulkan_upload.c`, `vulkan_xr.c` (VR) |
| `webgpu_renderer/src/renderer/webgpu/webgpu_backend.c` | WebGPU backend |
| `assets/shaders/shader.wgsl`, `shadow.wgsl` | World material (also samples the shadows), shadow pass |
| `testbed/src/main.zig` | All command line flags and Android extras |

## Build, Test, Benchmark

On NixOS, run these inside `nix-shell`.

```sh
zig build -Doptimize=ReleaseFast                                # Linux
zig build test                                                  # unit tests
zig build -Dtarget=x86_64-windows
zig build -Dtarget=wasm32-emscripten -Doptimize=ReleaseSmall    # web, needs the emsdk submodule
zig build -Dtarget=aarch64-linux-android -Doptimize=ReleaseFast # phone; add -Dopenxr=true for Quest
```

**Checks for a renderer change:** unit tests; a Debug run with validation in the default, `--vulkan-legacy` and `--no-mdi` modes, and on WebGPU; `--stress-swap=2` and `--stress-rebuild=2`; Windows, web and Android builds; and a look at the picture, including the sky, from inside and outside the scene.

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

**Where it stands** (Sponza, Mali-G610 phone, 2712×1220, frame p50): Vulkan 35.2 ms, WebGPU 35.4 ms. Of Vulkan's GPU time, shadows take 11 ms, the world 20.5 ms, bloom, tonemapping and UI 2.8 ms.

Quest 3S (both eyes, frame p50): 23.4 ms with CPU culling, 16.4 ms with GPU + Hi-Z. 72 FPS needs 13.9 ms.

## Next Steps, by Priority

Each step should fit in one session.

### 1. Culling choice on Quest
In Sponza, GPU culling + Hi-Z is 30% faster than CPU culling on Quest 3S (16.4 against 23.4 ms), but the automatic mode picks CPU culling. On the phone, CPU culling is slightly faster.
- **Scope:** find out why. Measure GPU culling without Hi-Z, shadows off, and multi-draw against one draw per object (which is faster there with CPU culling). Then make the automatic mode choose right, if possible from facts about the GPU or the workload and not from a device name. Also compare 400–4,000 meshes, because the limit of 1,000 was only measured on PC and phone.
- **Files:** `renderer_graphics_settings_resolve_culling()` in `renderer_frontend.c`, `render_view_world.c`, `vulkan_xr.c`.
- **Watch out:** Hi-Z uses the last depth picture, which in VR may come from the other eye. Look for objects that disappear at the edges while turning the head.
- **Done when:** the reason is written down, the automatic mode picks the faster option in Sponza on Quest, phone and PC, and nothing disappears in either eye.

### 2. Automatic picture tests
The tests check logic, not pictures. The missing sky was only found by chance.
- **Scope:** a flag that draws a fixed scene, camera and time, saves a picture and exits. A script compares it with a saved one and allows small differences. Run it for Vulkan (default, `--vulkan-legacy`, `--no-mdi`), WebGPU, CPU culling and GPU + Hi-Z, from inside and outside Sponza.
- **Files:** `renderer_frontend.c`, picture reading in both backends, `testbed/src/main.zig`, `test/`.
- **Watch out:** GPUs differ slightly, so compare the modes with each other on one machine, and keep saved pictures small.
- **Done when:** one command checks all modes in about a minute, and it fails if the sky is switched off.

### 3. Shadow cache: nothing moves
Today all four cascades are redrawn every frame: 1.34 million triangles against 9,000 for the camera, 11 ms on the phone.
- **Scope:** one shadow atlas instead of one per swapchain image. Skip the whole shadow pass if the cascade matrices, the object list's revision, the atlas and the settings are the same as when it was last drawn. The cascades are remembered with the atlas and the shader gets those. In VR the second eye should reuse the first one's shadows, so compute the cascades once per frame instead of once per eye.
- **Files:** `render_view_world.c`, `shadow_map.c`, `vulkan_mdi.c` (one descriptor set per swapchain image today), `renderer_frontend.c`.
- **Watch out:** redraw after the sun turns, objects are added, removed, hidden or changed, a resize, a rebuild or a backend swap. The GPU may still be reading the atlas for the previous frame, so it needs a barrier before it is redrawn.
- **Done when:** with a still camera, Sponza on the phone is close to the 24.6 ms measured without shadows; the picture is identical; all checks pass on both backends; VR draws shadows at most once per frame.

### 4. Shadow cache: the camera moves
- **Scope:** decide per cascade. Each covers a bit more than it needs and its center moves in larger steps, so it stays valid for a while. Far cascades take turns. WebGPU can't clear part of a depth image when a pass begins, so give each cascade its own image or array layer, or clear its tile by drawing over it.
- **Files:** as in the step before, plus `shader.wgsl` and `shadow.wgsl`.
- **Watch out:** the shadows get slightly less sharp, because the same number of pixels covers more ground. In VR the head always moves, so this step matters most there.
- **Done when:** a benchmark with a moving camera shows clearly less shadow time; no popping or missing shadows when turning or moving fast; unit tests cover when a cascade is out of date.

### 5. Shadow cache: objects move
- **Scope:** redraw only cascades that contain a changed object, both where it was and where it is now. Near cascades update every frame.
- **Decision needed:** may distant shadows of moving objects lag by a few frames by default, with a setting to turn that off? Suggested: yes.
- **Files:** as in the step before, plus `render_objects.c` and the Graphics settings in `testbed_lib/src/game_ui.c`.
- **Done when:** one moving object in Sponza costs clearly less than redrawing everything; a scene where everything moves is not slower than before; no shadows stay behind when an object moves or disappears.

### 6. VR bugs and follow-ups
Do this before the other VR steps. Both bugs were seen in Monado's simulator on PC.
- **Colors are too bright:** the headset's images use an sRGB format, which brightens what is written, but the shaders already write values ready for display (the desktop window uses a format without that). Write through a view without sRGB, or leave out one of the two conversions.
- **Validation errors with a scene loaded:** a descriptor set is changed while it is in use, and after that the command buffer is reported as invalid. Probably the second eye updates a set that the first eye already used. Not confirmed yet.
- **Also:** GPU times per pass in stereo (only the total works today); the harmless `yvar 'vsync'` error at start; the launch that once ended right after `IDLE` (seen once, never again).
- **Files:** `vulkan_xr.c`, `vulkan_backend.c`, `platform_xr.c`, `renderer_frontend.c`.
- **Done when:** VR and desktop show the same colors, validation is clean in VR with Sponza, the `[PERF]` line shows shadow, world and post times on Quest, and ten launches in a row work.

### 7. VR: draw both eyes at once (multiview)
Every draw is recorded twice today, once per eye.
- **Scope:** draw into an image with two layers through Vulkan multiview, for sky, world, bloom, tonemapping and UI. Cull once for both eyes.
- **Files:** `vulkan_xr.c`, `vulkan_pipeline.c`, `vulkan_mdi.c`, `renderer_frontend.c`, the shaders (`view_index`).
- **Watch out:** first check that `naga` can translate `view_index`. Hi-Z and the culling uniforms have one view today. Desktop and non-VR phones must not change.
- **Done when:** both eyes look the same as before, and the CPU and GPU times on Quest are measured against two passes.

### 8. VR: less detail at the edge of view (foveated rendering)
- **Scope:** use the headset's own support (`XR_FB_foveation` with a Vulkan density map), with a setting for its strength.
- **Files:** `platform_xr.c`, `vulkan_xr.c`, `vulkan_device.c`.
- **Watch out:** it works on the images the headset provides, but our world is drawn into an HDR image first. That one needs the density map.
- **Done when:** Sponza is clearly faster on Quest, text in the middle stays sharp, and the setting can turn it off.

### 9. Picking without waiting
Each time the pointer moves, the CPU waits until the GPU has finished: `vkQueueWaitIdle` on Vulkan, a blocking device poll on WebGPU.
- **Scope:** copy the pixel within the frame and read it one or two frames later.
- **Files:** `render_view_pick.c`, `texture_read_pixel` in both backends, `renderer_types.inl`.
- **Done when:** nothing waits while the pointer moves, hover still finds the right object, and a rebuild or swap with a read in progress is safe.

### 10. Materials and custom shaders: the design
- **Decision needed:** this session ends with a proposal, not with code. Plan materials, custom shaders and the later node editor together, so the work isn't done twice.
- **Questions:** how a material lists its values and textures; how a custom shader plugs into the world shader (like Godot's `fragment()` functions, in WGSL); how multi-draw handles materials with different shaders; how shaders are cached; what works on the web.
- **Files to read:** `material_system.c`, `shader_system.c`, `shader_preprocessor.c`, `vulkan_mdi.c`, `shader.wgsl`.
- **Done when:** the design is agreed and split into steps here.

### 11. Fuller materials
Materials have color, specular and normal maps, a color and shininess. Metallic and roughness come from glTF textures or are guessed; their plain numbers and the transparency value are ignored.
- **Scope:** metallic, roughness, glow (emissive) and baked occlusion as values and textures, and alpha cutout for leaves and fences, also in the shadow pass. Follow the design above.
- **Files:** `resource_types.h`, `mesh_loader.c`, `material_loader.c`, `material_system.c`, `shader.wgsl`, `shadow.wgsl`, `vulkan_mdi.c`.
- **Watch out:** cutout makes shadows slower on phones, so only draw those objects that way.
- **Done when:** the glTF sample models for these features look right on both backends, and Sponza is not slower.

### 12. Skeletal animation: loading and poses
- **Scope:** read bones, weights and animations from glTF, save them in `.y_mesh`, play and blend them on the CPU. No drawing yet.
- **Files:** `mesh_loader.c`, `resource_types.h`, a new animation system, tests.
- **Watch out:** keep bone weights in their own vertex data, so normal meshes don't grow.
- **Done when:** unit tests compare poses of a sample model with known values.

### 13. Skeletal animation: drawing
- **Decision needed first:** bend the vertices in a compute shader (once per frame, then shadows, picking and multi-draw work unchanged) or in each vertex shader. Suggested: compute.
- **Files:** a new compute shader, `render_scene.c`, `render_objects.c`, `render_view_world.c`, both backends.
- **Watch out:** the bounding boxes change with the pose, for culling and shadows.
- **Done when:** 100 animated characters with shadows run on both backends and on the phone.

### 14. Compressed textures
Textures are uploaded uncompressed (4 bytes per pixel).
- **Decision needed first:** which encoder, as it is a new dependency or our own code, and whether textures are compressed at import or shipped in both formats.
- **Scope:** BC7 for PC, ASTC for phones and Quest, with mipmaps stored in the file. Uncompressed as the fallback.
- **Files:** `image_loader.c`, `texture_system.c`, `vulkan_image.c`, `webgpu_image.c`, `RHI_CAPABILITIES`.
- **Done when:** Sponza looks the same, and its texture memory, loading and frame time are measured on PC, phone and Quest.

### 15. Anti-aliasing (FXAA)
- **Scope:** FXAA after tonemapping and before the UI, with a setting. TAA is a separate, later step because it needs motion vectors.
- **Files:** a new `.wgsl` and `.shadercfg`, `renderer_frontend.c`, `game_ui.c`.
- **Watch out:** tonemapping and UI share a pass today, and FXAA has to read the tonemapped picture, so this splits it. Measure that on the phone.
- **Done when:** edges are smoother on both backends, text stays sharp, and the cost on the phone is known. Off by default there if it is over 1 ms.

### 16. Many lights
- **Decision needed first:** clustered (3D grid) or tiled lights, and whether culling runs on the CPU or in compute. Bring a proposal.
- **Scope of the first session:** lights in a storage buffer instead of 16 uniforms, clusters, the world shader reads only its cluster's lights. Shadows for point lights and spot lights are not included, but leave room for spot lights.
- **Files:** `render_scene.c`, `render_view_world.c`, `shader.wgsl`, a new compute shader, both backends.
- **Done when:** 256 moving lights in Sponza run on both backends, and 16 lights are not slower than today.

### 17. Ambient occlusion (GTAO)
- **Scope:** half size, from the depth buffer, with a setting. It needs the depth to be stored, which costs memory bandwidth on phones.
- **Files:** a new shader, `renderer_frontend.c`, `render_view_world.c`.
- **Done when:** it works on both backends and its cost is measured on PC and phone.

### 18. Simpler meshes for distant objects (LOD)
- **Decision needed first:** write the mesh simplifier ourselves or bundle one.
- **Scope:** the loader creates them and saves them in `.y_mesh`; culling picks one by size on screen; far shadow cascades use the simpler ones.
- **Files:** `mesh_loader.c`, `render_scene.c`, `gpu_driven.c`, `builtin.cull.compute.wgsl`.
- **Done when:** Sponza's shadow triangles drop clearly without a visible difference.

### Smaller items
- **4,000 meshes, WebGPU against Vulkan on the phone:** the last numbers (43.5 against 46 ms) are from before the swapchain fix, so measure again before looking into it.
- **Positions-only vertex data for the shadow pass:** it reads whole 60-byte vertices today. Measure how much this saves before building it.
- **Vertex and index buffers that grow** instead of the fixed size.
- **HUD at the bottom of the phone screen:** the padding was too small at 2608×1220. The HUD was rebuilt since, so check whether it still happens.
- **Tonemapping as a subpass (low priority):** see "Tried" below.

## Not Planned Yet

Ideas without a place in the order above. **(G)** means Godot 4 has it. Most come from its [feature list](https://docs.godotengine.org/en/stable/about/list_of_features.html) (development version, read 2026-12-24); a few that the list leaves out, such as morph targets, billboards, saved pipelines and debug views, are from memory. Before starting one, turn it into a step with scope, files and "done when".

**Lights and shadows**
- Spot lights **(G)**, area lights **(G)**, and pictures projected by lights **(G)**
- Shadows for point and spot lights **(G)**
- Soft shadows that get blurrier with distance **(G)**; shadow edges use a fixed blur today
- Contact shadows from the depth picture **(G)**
- Lights and shadows that fade out with distance **(G)**
- Layers that decide which lights affect which objects **(G)**

**Indirect light and reflections**
- Baked lightmaps, with probes for moving objects **(G)**
- Real-time indirect light: voxels, distance fields or screen space **(G)**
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
- Shapes that blend (morph targets), for faces **(G)**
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
- 2D lights and shadows **(G)**
- A mode without the 3D passes, also useful for apps

**Safety and tools**
- Rebuilding the renderer by itself after the GPU is lost. Rebuilding works, but nothing starts it in that case
- Lines, boxes and shapes for debugging **(G)**, and names for passes in RenderDoc
- Views for wireframe, normals, overdraw, lights per pixel **(G)**
- A list of GPU memory per texture, mesh and buffer **(G)**
- Screenshots **(G)** and video recording frame by frame **(G)**
- Checking on macOS, iOS, and on GPUs from Intel and Qualcomm phones

**Long-term directions** (embedded, networked games, apps, AI training and LLMs) are described in the history under [Architectural Spinoffs](renderer-history.md#architectural-spinoffs-embeddedrobotics-networked-games-apps--ai).

## Engine Backlog: Outside Rendering

Parts of the engine that still need a plan. They are collected here until each gets its own roadmap, like [input](roadmap-input.md) has. The UI also has its own documents and is not covered here. **(G)** means Godot 4 has it.

None of these exist yet unless noted. For each one, plan first: what the first version must do, whether we write it ourselves or bundle a library (as few dependencies as possible), and how it works on the web, on phones, in VR and without a window.

**Physics**
- Rigid bodies, joints, character movement and vehicles **(G)**; soft bodies and ragdolls **(G)**, which need skeletal animation
- Collision shapes: box, sphere, capsule and shapes made from meshes **(G)**; rays, and areas that notice what enters them **(G)**
- 2D physics **(G)**
- *Plan around:* fixed time steps with smooth drawing in between, and the same result on every run. Robotics, AI training and networked games need that, and many simulations at once without a window

**Audio**
- Playing sounds and music on every platform, with volume, pitch and many sounds at once **(G)**
- Sounds in 3D space, which VR needs most **(G)**; mixing groups and effects **(G)**
- Recording from a microphone, and text to speech **(G)**
- *Plan around:* a mixer on its own thread that never waits or allocates, and the output of each platform (PipeWire/ALSA, WASAPI, CoreAudio, AAudio, Web Audio)

**Animation**
- Animating any value with curves and timelines, sound and function calls included **(G)**
- Mixing and switching between animations (state machine), and inverse kinematics for feet and hands **(G)**
- Skeletal animation is steps 12 and 13 above
- *Plan around:* one system for UI, objects, cameras and bones

**Networking**
- TCP, UDP, HTTP, WebSocket, WebRTC and encryption **(G)**
- Multiplayer: copying objects and their changes to other players, remote calls **(G)**, prediction and rollback, servers without a window
- *Plan around:* the ideas under Architectural Spinoffs in the history (recipes, stable handles, sending only changes). Browsers allow only HTTP, WebSocket and WebRTC

**Scenes and game objects**
- How a game is built from objects: a tree of nodes (Godot), entities with components, or plain structs. **This decision comes before the editor, prefabs and saving**
- Saving and loading scenes **(G)**, reusable object templates (prefabs) **(G)**, save games
- Loading parts of a large world as needed

**Editor**
- Scene view with move, rotate and scale handles, an object tree, a property panel and an asset browser **(G)**; undo for everything **(G)**
- Running the game inside the editor, and changing it from outside while it runs **(G)**
- Project creation and export for every platform **(G)**
- *Already there:* docking, tables, menus, color picker, curve editor and node graph in the UI, a mock-up of the editor in the testbed, picking, and reloading of game code
- *Needs first:* the scene format, debug lines, and drawing a camera into a texture

**Scripting and plugins**
- A language for game logic besides C and Zig **(G)**, possibly WebAssembly so that any language works
- Visual scripting with the node graph
- Mods and plugins from others **(G)**. Renderers and UI libraries are plugins already
- *Plan around:* whether game code reloading in C and Zig is already enough

**Assets**
- An import step with settings per file, that runs again only for changed files **(G)**
- Packing a game's files into one archive **(G)**, and downloading extra content
- Swapping textures, meshes and shaders in the running game when the file changes **(G)**
- Video playback **(G)**

**Navigation and game AI**
- Finding paths on grids and on meshes, and avoiding others **(G)**
- Behavior trees or state machines
- Neural networks: see AI Training & Inference under Architectural Spinoffs in the history

**Languages and accessibility**
- Translated texts with plurals **(G)**. Arabic text and right-to-left lines exist
- Screen readers **(G)**, subtitles, settings for color blindness

**Windows and system**
- Several windows, file dialogs, notifications, tray icon **(G)**
- iOS, consoles, and shop features such as purchases and achievements

**Tools for developers**
- A profiler that shows CPU, GPU and memory over time **(G)**. The `[PERF]` line and the HUD show the current numbers
- Crash reports with the place in the code, and logs from players' machines
- Automatic tests of whole games, using recorded input. Recording and replaying input exists
- Documentation for the API, examples and a template for new games

**Suggested order:** scenes and game objects → physics and audio → animation → assets → editor → networking. The first decision shapes all the others. Physics and audio depend on it least, so they can start early if it takes long.

## Decisions and Reasons

- **WGSL + `naga` instead of Slang or GLSL:** one language for both backends, no tools to install, and shaders can change at runtime. Slang worked in a pilot but adds a large compiler for no gain in speed.
- **CPU culling for normal scenes, GPU + Hi-Z for large ones:** on the phone, CPU culling is slightly faster in Sponza. The GPU wins from about 1,000 meshes with multi-draw, or 25,000 objects without. Quest is different, see step 1.
- **Swapchain images:** `max(surface minimum, frames in flight + 1)`. One more made Mali 9% slower; why is unknown.
- **Bloom at a quarter of the size:** 0.8 instead of 1.9 ms on the phone, and it looks the same.

## Tried, Little or No Gain

- **Shadow atlas at half the width and height:** saves only 2 of 11 ms on the phone. Triangles are the cost, not pixels.
- **Fewer image stores by merging passes:** kept, but only 1% faster.
- **Tonemapping as a subpass of the world pass:** saved 0.4 ms in a small test. It doesn't work with bloom, which reads neighboring pixels and is on by default. `naga` also needs a SPIR-V fix-up for it.
- **3 frames in flight, or 4x instead of 16x anisotropic filtering:** little or no difference on the phone.
- **Drawing hidden objects with 0 instances (GPU culling):** Mali spends time on each such draw, so only visible ones are written now.

## Gotchas

- **Shared passes:** viewport and scissor carry over from what was drawn before. The sky once disappeared on Vulkan only, and only seen from outside the scene. Call `renderer_viewport_reset()` and `renderer_scissor_reset()`.
- **Mali can't time part of a pass:** in-pass timestamps read 0, so `post` includes the UI and `world` the skybox.
- **WebGPU GPU times** need about 2 seconds to appear, because the length of a timestamp tick is measured against the CPU clock.
- **`adb install` without `--no-incremental`** can start the app before the APK has arrived. It then crashes with `SIGBUS` in `extract_assets`.
- **Android signing key:** the build silently makes a new one if `.zig-cache` was cleared, and the APK then no longer installs over the old one. Save `.zig-cache/o/bc1f7e04f2bc572724ba1eca2726fdd9/zig-generated.keystore` first.
- **`apksigner`:** two at the same time can crash.
- **WGSL:** `select()` evaluates both sides, so branch around texture samples. Browsers are stricter than `naga`, so check new shaders in one.
- **Testing on Quest:** the headset pauses the app or goes to sleep when it is taken off, so it has to be worn. Connecting the phone at the same time makes `adb` fail with "more than one device", so use `adb -s`.

## Known Bugs

- VR: colors are too bright, and there are validation errors with a scene loaded. See step 6.
- `vkQueueSubmit` failed once while loading on the phone. An experiment that removed an upload barrier was on. Not seen again in about 50 runs; failed calls now print their error code.
- One of six RTX 3070 runs took 4.5 instead of 1.4–1.7 ms per frame. The cause is unknown.
