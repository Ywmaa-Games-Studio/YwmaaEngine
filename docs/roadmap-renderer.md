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

### 2. Shadow cache: nothing moves
Today all four cascades are redrawn every frame: 1.34 million triangles against 9,000 for the camera, 11 ms on the phone.
- **Scope:** one shadow atlas instead of one per swapchain image. Skip the whole shadow pass if the cascade matrices, the object list's revision, the atlas and the settings are the same as when it was last drawn. The cascades are remembered with the atlas and the shader gets those. In VR the second eye should reuse the first one's shadows, so compute the cascades once per frame instead of once per eye.
- **Files:** `render_view_world.c`, `shadow_map.c`, `vulkan_mdi.c` (one descriptor set per swapchain image today), `renderer_frontend.c`.
- **Watch out:** redraw after the sun turns, objects are added, removed, hidden or changed, a resize, a rebuild or a backend swap. The GPU may still be reading the atlas for the previous frame, so it needs a barrier before it is redrawn.
- **Done when:** with a still camera, Sponza on the phone is close to the 24.6 ms measured without shadows; the picture is identical; all checks pass on both backends; VR draws shadows at most once per frame.

### 3. Shadow cache: the camera moves
- **Scope:** decide per cascade. Each covers a bit more than it needs and its center moves in larger steps, so it stays valid for a while. Far cascades take turns. WebGPU can't clear part of a depth image when a pass begins, so give each cascade its own image or array layer, or clear its tile by drawing over it.
- **Files:** as in step 2, plus `shader.wgsl` and `shadow.wgsl`.
- **Watch out:** the shadows get slightly less sharp, because the same number of pixels covers more ground. In VR the head always moves, so this step matters most there.
- **Done when:** a benchmark with a moving camera shows clearly less shadow time; no popping or missing shadows when turning or moving fast; unit tests cover when a cascade is out of date.

### 4. Shadow cache: objects move
- **Scope:** redraw only cascades that contain a changed object, both where it was and where it is now. Near cascades update every frame.
- **Decision needed:** may distant shadows of moving objects lag by a few frames by default, with a setting to turn that off? Suggested: yes.
- **Files:** as in step 3, plus `render_objects.c` and the Graphics settings in `testbed_lib/src/game_ui.c`.
- **Done when:** one moving object in Sponza costs clearly less than redrawing everything; a scene where everything moves is not slower than before; no shadows stay behind when an object moves or disappears.

### 5. Picking without waiting
Each time the pointer moves, the CPU waits until the GPU has finished: `vkQueueWaitIdle` on Vulkan, a blocking device poll on WebGPU.
- **Scope:** copy the pixel within the frame and read it one or two frames later.
- **Files:** `render_view_pick.c`, `texture_read_pixel` in both backends, `renderer_types.inl`.
- **Done when:** nothing waits while the pointer moves, hover still finds the right object, and a rebuild or swap with a read in progress is safe.

### 6. VR follow-ups
- **Scope:** GPU times per pass in stereo (only the total works today); the harmless `yvar 'vsync'` error at start; the launch that once ended right after `IDLE` (seen once, never again).
- **Files:** `vulkan_xr.c`, `platform_xr.c`, `renderer_frontend.c`.
- **Done when:** the `[PERF]` line shows shadow, world and post times on Quest, starts are free of errors, and ten launches in a row work.

### 7. Anti-aliasing (FXAA)
- **Scope:** FXAA after tonemapping and before the UI, with a setting. TAA is a separate, later step because it needs motion vectors.
- **Files:** a new `.wgsl` and `.shadercfg`, `renderer_frontend.c`, `game_ui.c`.
- **Watch out:** tonemapping and UI share a pass today, and FXAA has to read the tonemapped picture, so this splits it. Measure that on the phone.
- **Done when:** edges are smoother on both backends, text stays sharp, and the cost on the phone is known. Off by default there if it is over 1 ms.

### 8. Many lights
- **Decision needed first:** clustered (3D grid) or tiled lights, and whether culling runs on the CPU or in compute. Bring a proposal.
- **Scope of the first session:** lights in a storage buffer instead of 16 uniforms, clusters, the world shader reads only its cluster's lights. Shadows for point lights are not included.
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
- **4,000 meshes, WebGPU against Vulkan on the phone:** the last numbers (43.5 against 46 ms) are from before the swapchain fix, so measure again before looking into it.
- **Positions-only vertex data for the shadow pass:** it reads whole 60-byte vertices today. Measure how much this saves before building it.
- **Vertex and index buffers that grow** instead of the fixed size.
- **HUD at the bottom of the phone screen:** the padding was too small at 2608×1220. The HUD was rebuilt since, so check whether it still happens.
- **Tonemapping as a subpass (low priority):** see "Tried" below.

**Long-term directions** (embedded, networked games, apps, AI training and LLMs) are described in the history under [Architectural Spinoffs](renderer-history.md#architectural-spinoffs-embeddedrobotics-networked-games-apps--ai).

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

- `vkQueueSubmit` failed once while loading on the phone. An experiment that removed an upload barrier was on. Not seen again in about 50 runs; failed calls now print their error code.
- One of six RTX 3070 runs took 4.5 instead of 1.4–1.7 ms per frame. The cause is unknown.
