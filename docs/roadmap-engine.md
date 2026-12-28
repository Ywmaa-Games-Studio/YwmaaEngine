# Engine Roadmap

What YwmaaEngine needs outside rendering, and the directions it could grow in. Except for [several windows](#several-windows), nothing here is planned in detail yet. Once an area is, it gets its own roadmap, as the [renderer](roadmap-renderer.md), [2D renderer](roadmap-2d.md), [input](roadmap-input.md), [memory](roadmap-memory.md), [threading](roadmap-threading.md), [assets](roadmap-assets.md), [scenes](roadmap-scenes.md), [editor](roadmap-editor.md), [networking](roadmap-networking.md), [physics](roadmap-physics.md), [audio](roadmap-audio.md), [animation](roadmap-animation.md), [navigation](roadmap-navigation.md), [plugins](roadmap-plugins.md), [scripting](roadmap-scripting.md), [terrain](roadmap-terrain.md), [water](roadmap-water.md), [destruction](roadmap-destruction.md), [AI/ML](roadmap-ai.md), [embedded](roadmap-embedded.md), [robotics](roadmap-robotics.md), [apps](roadmap-apps.md), [VR and AR](roadmap-xr.md), [non-Euclidean geometry](roadmap-non-euclidean.md) and a [desktop environment](roadmap-desktop.md) have. The UI system has its own documents too.

**Suggested order** (2026-12-27), so that a game can be made in the editor as soon as possible:

1. [The fair](roadmap-scenes.md#steps): step B of the scenes, made of the example scenes, which are finished
2. [What the first game was missing](roadmap-editor.md#19-what-the-first-game-was-missing). [Gem Run](../games/gem_run/README.md), a small, complete game made in the editor, is finished ([how it went](editor-history.md#a-first-game-made-in-the-editor-2026-12-28))
3. [Animation](roadmap-animation.md) step 2 (mixing walking and running, state machines); steps 1 and 3 when something needs them
4. [Assets](roadmap-assets.md) step 5 (`.ypak`), then [export](roadmap-editor.md) (step 8 of the editor)
5. [Networking](roadmap-networking.md), with physics step 7 before it, as rollback needs its snapshots. Networking step 7 (snapshots of the world, the same result everywhere) can come earlier, also for [time travel in the editor](roadmap-editor.md#18-time-travel-and-recordings)

YScript and visual scripting ([scripting](roadmap-scripting.md)) are easier to design once scripts have physics, sound and animation to call. If games without a compiler matter more, they come first.

## Backlog

**(G)** means Godot 4 has it. Most come from its [feature list](https://docs.godotengine.org/en/stable/about/list_of_features.html) (development version, read 2026-12-24), a few are from memory.

None of these exist yet unless noted. For each one, plan first: what the first version must do, whether we write it ourselves or bundle a library (as few dependencies as possible), and how it works on the web, on phones, in VR and without a window.

### Threading & concurrency

Planned in [roadmap-threading.md](roadmap-threading.md) (zero-alloc work-stealing `job_system` v2 with isolated Frame-Compute vs. Background/I/O pools and futex/condvar wakeup, Bevy-style `reads[]`/`writes[]` parallel DAG inside `plugin_schedule.c`, thread-safe `YWORLD` with deterministic per-worker command buffers, wide in-frame `STAGE_PHYSICS` instead of a laggy async physics thread, configurable 2-stage Pipelined Render Thread with 0-lag VR/Web mode, big.LITTLE core budgeting, and TSan/determinism CI).

### Physics

Started: Jolt runs behind the C interface, with all shapes, layers, rays, sweeps and overlaps, and scenes have bodies, colliders, areas and characters ([physics-history.md](physics-history.md)). Planned in [roadmap-physics.md](roadmap-physics.md) (pure C plugin seams with Jolt Physics 3D + Box2D v3 2D, `YHEAP`/`job_system` integration, fixed-step interpolation, deterministic snapshot/restore for rollback/lockstep/robotics, cooked BVH shapes, `-Dphysics=none` / `-Dphysics2d=none` opt-outs).

- Rigid bodies, joints, character movement and vehicles **(G)**; soft bodies and ragdolls **(G)**, which need skeletal animation
- Collision shapes: box, sphere, capsule and shapes made from meshes **(G)**; rays, and areas that notice what enters them **(G)**
- 2D physics **(G)**
- *Plan around:* fixed time steps with smooth drawing in between, and the same result on every run. Robotics, AI training and networked games need that, and many simulations at once without a window

### Audio

Started: sounds and music from files play on every platform, with volume, pitch and many at once, and from places in a scene ([audio-history.md](audio-history.md)). Planned in [roadmap-audio.md](roadmap-audio.md) (vendored `miniaudio` device I/O + custom lock-free zero-alloc `YAUDIO` node-graph synth/FX engine, modular patch editor on `ui_graph.c`, named mixer buses, 3D spatial + optional VR HRTF plugin, mic capture ring buffer, `-Daudio=none` opt-out).

- Hearing above, below and behind in VR **(G)**; mixing groups and effects **(G)**
- Recording from a microphone, and text to speech **(G)**
- *Plan around:* a mixer on its own thread that never waits or allocates, and the output of each platform (PipeWire/ALSA, WASAPI, CoreAudio, AAudio, Web Audio)

### Animation

Started: characters from glTF files play their animations in scenes, fade between them, and tell when a foot touches the ground, with an `Animator` ([animation-history.md](animation-history.md)). Planned in [roadmap-animation.md](roadmap-animation.md) (unified curve/keyframe timelines for skeletal + reflected `YPROPERTY_DESC` properties, compiled flat `ANIM_GRAPH` with state machines/1D-2D blend trees/masks/additive layers, procedural IK incl. VR & foot grounding, root motion, GPU morph targets, compression/retargeting, and Editor panels on `ui_graph.c` + curve canvas).

- Animating any value with curves and timelines, sound and function calls included **(G)**
- Mixing and switching between animations (state machine), and inverse kinematics for feet and hands **(G)**
- Skeletal animation: works, from glTF files to the screen ([how](renderer-history.md#skeletal-animation-drawing))
- *Plan around:* one system for UI, objects, cameras and bones

### Networking

Planned in [roadmap-networking.md](roadmap-networking.md) (3-layer stack: sockets/HTTPS/WebSocket/WebRTC + deterministic NetSim, lean encrypted reliable-UDP `ynet`, and `YWORLD` state replication + GGPO-style rollback + RTS deterministic lockstep + P2P + matches without a host over a relay + host migration + headless dedicated servers).

- TCP, UDP, HTTP, WebSocket, WebRTC and encryption **(G)**
- Multiplayer: copying objects and their changes to other players, remote calls **(G)**, prediction and rollback, servers without a window
- *Plan around:* the ideas under [Directions](#directions) (recipes, stable handles, sending only changes). Browsers allow only HTTP, WebSocket and WebRTC

### Scenes and game objects

Planned in [roadmap-scenes.md](roadmap-scenes.md) (zero-global Archetype ECS `YWORLD`, bitset/sparse transient tags, scene trees & inherited scenes, static `YPROPERTY_DESC` reflection, `ytext` serialization, shared `engine/core` Undo/Redo). What is done: [scenes-history.md](scenes-history.md). Left: example scenes and a fair of the features.

- A game is built from scenes, as in Godot: trees of entities with components
- Saving and loading scenes **(G)**, reusable object templates (prefabs) **(G)**, save games
- Loading parts of a large world as needed

### Editor

Planned in [roadmap-editor.md](roadmap-editor.md) (Godot-style single downloadable `ywmaa` Editor/Runner binary built exclusively on `ywmaa_ui`, `project.yproj`, crash-isolated `ywmaa --run` Play, in-process cooker/`.ypak`/APK v2 signer + pre-compiled zero-compiler Export Templates, optional Pro/Native `zig` tier for `game_lib`/AOT/static linking, `-Deditor=true` embedded mode, post-v0.1 Remote Inspector).

- Scene view with move, rotate and scale handles, an object tree, a property panel and an asset browser **(G)**; undo for everything **(G)**
- Running the game inside the editor, and changing it from outside while it runs **(G)**: steps 13, 7 and 17 of the [editor](roadmap-editor.md)
- Project creation and export for every platform **(G)**
- *Already there:* docking, tables, menus, color picker, curve editor and node graph in the UI, a mock-up of the editor in the testbed, picking, and reloading of game code
- *Needs first:* the scene format, debug lines, and drawing a camera into a texture

### Scripting and plugins

- **Native engine plugins:** planned in [roadmap-plugins.md](roadmap-plugins.md) (self-contained `plugin.yproj` folders with source and/or prebuilt `bin/<target>/` binaries and no `build.zig.zon`, `[runtime]`/`[cooker]`/`[editor]` split + `load_phase`, `host_get_proc_address` + `api_min`/`api_max` additive C ABI, `zig build plugin-api-dump`, live-patched `plugin_services` + 1-to-many `plugin_impl`, declarative frame schedule stages, built-in `tests/` & `.yignore` `samples/`, per-plugin `YHEAP`, full hot-reload incl. driver-pinned renderers/UIs, and Editor Plugin Manager).
- **Scripting & sandboxed player mods:** planned in [roadmap-scripting.md](roadmap-scripting.md) (pluggable `SCRIPT_BACKEND` ABI with C/Zig `game_lib`, sandboxed WebAssembly via WAMR/browser WebAssembly, optional YScript revived from `y_script` branch with live bi-directional Visual Scripting ⇄ `.yscript` on `ui_graph.c`, interpreted by default with auto-transpile to C99/Zig on export when `zig` is detected, and capability-sandboxed `mod.yproj` / `.ypak` mod overlays — each independently opt-outable).

- C/Zig components and systems in hot-reloadable `game_lib` come first, with a pluggable `Script` component slot reserved in [roadmap-scenes.md](roadmap-scenes.md)
- A language for game logic besides C and Zig **(G)** — candidates include **YScript** (early plugin interpreter on the `y_script` branch), WebAssembly, or visual scripting with the node graph
- Mods and plugins from others **(G)**. Renderers and UI libraries are plugins already
- *Plan around:* whether game code reloading in C and Zig is already enough

### Assets

Planned in [roadmap-assets.md](roadmap-assets.md) (UUIDs, `.import` sidecars, sub-assets, cooked cache, `.ypak`, hot-reload, glTF/USD import & export, `.blend` import).

- An import step with settings per file, that runs again only for changed files **(G)**
- Packing a game's files into one archive **(G)**, and downloading extra content
- Swapping textures, meshes and shaders in the running game when the file changes **(G)**
- Video playback **(G)**

### Navigation and game AI

Planned in [roadmap-navigation.md](roadmap-navigation.md) (pure-C `YNAV_WORLD` seam with vendored Recast/Detour 3D navmesh + pure-C Grid A\*/RTS Flow Fields/ORCA crowd avoidance, cook-time baking + lockstep determinism, and individually opt-outable Blackboard/Behavior Trees/FSM/Utility AI authored on `ui_graph.c`).

- Finding paths on grids and on meshes, and avoiding others **(G)**
- Behavior trees or state machines
- Neural networks: see AI Training & Inference under [Directions](#directions)

### Terrain (optional plugin)

Planned in [roadmap-terrain.md](roadmap-terrain.md) (off-by-default strict external-ABI plugin under `plugins/terrain/` with zero terrain code in `engine/`, streamed tiled CDLOD heightfields + hole masks, packed `Texture2DArray` splatting with 2-layer mobile/Quest/Web and 4-layer PC PBR/stylized tiers, GPU-instanced foliage/grass/wind, spline roads & decals, Jolt/Recast hooks, procedural noise/erosion + Editor brushes with stylus pressure & `yundo`, and `YTERRAIN_QUERY_API` for separate Water and Destruction plugins).

### Water (optional plugin)

Planned in [roadmap-water.md](roadmap-water.md) (off-by-default strict external-ABI plugin under `plugins/water/` with zero water code in `engine/`, dual-tier Gerstner + PC compute FFT/JONSWAP waves, optional local SWE wake/ripple ring, oceans/lakes/spline rivers, Beer-Lambert absorption, refraction, shoreline/crest foam, underwater caustics & waterline split, Jolt buoyancy/river currents, standalone or cooperating with terrain via `YTERRAIN_QUERY_API`, and publishing `YWATER_QUERY_API`).

### Destruction (optional plugin)

Planned in [roadmap-destruction.md](roadmap-destruction.md) (off-by-default strict external-ABI plugin under `plugins/destruction/` with zero destruction code in `engine/`, pre-fractured hierarchical Voronoi/clustered/splinter/brick `.y_fracture` assets + cook-time Jolt convex hulls, zero-overhead intact fast path, structural connectivity/support graph & radial explosion fields, fixed-pool debris budgeter with PC ↔ mobile/Quest caps + GPU micro-debris/dust, dynamic `YNAV_WORLD` carving, deterministic `ynet` event/bitmask sync, and optional terrain cratering via `YTERRAIN_QUERY_API`).

### Languages and accessibility

- Translated texts with plurals **(G)**. Arabic text and right-to-left lines exist
- Screen readers **(G)**, subtitles, settings for color blindness

### Windows and system

- Several windows **(G)**: done on Linux and Windows. macOS is left, and needs a Mac: part 5 [below](#several-windows)
- File dialogs, notifications, tray icon **(G)** — done on Linux and Windows, file dialogs also on web and Android, the rest is planned in [roadmap-apps.md](roadmap-apps.md)
- iOS (planned in [roadmap-apps.md](roadmap-apps.md)), consoles, and shop features such as purchases and achievements

#### Several windows

A program opens more windows of the system: tool windows of an editor on a second screen, or a settings window of an app. It is here because it goes through the platform layer, both renderers, input and the UI.

**Today** the platform layer can open more windows on Linux and Windows (part 1), draw into them on Vulkan and WebGPU (part 2), and each has its own input (part 3). A docked tab dragged out of the main window becomes one of them (part 4). macOS still has only one (part 5).

**First version:** more windows show only UI, which may contain pictures of the 3D world (`ui_viewport`). One GPU device, one thread, one frame for all windows. Linux first, then Windows, then macOS (needs a Mac). On the web, on phones, in VR and without a window, asking for one fails, and the UI keeps the panel floating inside the main window.

Each part fits about one session and leaves everything working with one window:

1. **The interface and platform layer: done.** `platform_window_open` and the functions after it in `platform.h`, and three events in `event.h`: a window is about to close (a listener can refuse), was closed, or has another size or scale. What all platforms share is in `platform_window.c`; a platform only fills in `PLATFORM_WINDOW_BACKEND`. In the testbed, N opens and closes a second window, and so do `window_open` and `window_close` in its console.
2. **Renderers: done.** A program puts what its windows show into `RENDER_PACKET.windows` in every frame: a list of UI layers and a background colour for each, and whether they changed. Each window has a surface and swapchain of its own (`vulkan_window.c`, `webgpu_window.c`), and all share the device, the thread and one submit per frame. `render_view_ui_windows.c` draws them after the main window. The testbed's second window shows a few boxes that react to the mouse (`game_windows.c`).
   - **Waiting:** no window waits for another. Only those are drawn that changed and that the system wants a picture of (`platform_window_can_draw`): on Wayland once it has shown the last one, on X11 while they aren't minimized. The others stay marked for a later frame. The main window follows the same rule, but only while others are open, so one window works as before.
   - **Idle rendering:** input in another window doesn't draw the main one. `engine_request_frame` does the same for a program that changes a window by itself.
   - **Closing:** the renderer waits for the GPU and frees its part before the system's window goes away. If a window closes while a frame is being recorded, that waits until the end of the frame (`platform_windows_hold`).
   - **For part 5:** a platform fills in `handle_info_get`, and calls `platform_window_hidden_set` and `platform_window_picture_lost`. When the main window is minimized, the engine goes on for the others, and only stops if there are none (`frame_run` in `engine.c`).
   - **Not possible:** a window whose surface doesn't have the main one's colour format stays empty, with an error in the log.
   - **Not tried on real devices:** screens with different refresh rates, a lost surface, and AMD and Intel GPUs.
3. **Input and events: done.** Each other window has an `INPUT_STATE` of its own, which the engine updates together with the main one. Its events come as `EVENT_CODE_WINDOW_INPUT`, so what listens for the main window's never sees them. The mouse, touches, focus, text input, cursor shape, clipboard answers and dropped files belong to the window whose state is current. How to use it is in [Input.MD](Input.MD#several-windows).
   - **In a platform layer:** call `platform_window_input_use` with the event's window before any `input_process_*`, and go back to state 0 at the end.
   - **Not tried on real devices:** fingers and pens in a second window. Tests cover the shared code.
4. **UI and docking: done.** Each window shows a UI instance of its own, and tabs move between them. How it works is in [UISystem.md](UISystem.md#other-windows-of-the-system), and what was checked in [ui-history.md](ui-history.md).
   - **For part 5:** a platform also fills in `position_set`, `move_begin` and `resize_begin` (only if it can't draw title bars), and `drag_begin`, which reports through `platform_window_drag_moved` (or `platform_window_drag_moved_at`, if the platform finds the window under the pointer itself) and `platform_window_drag_ended`. Then the UI needs no changes.
   - **Not tried on real devices:** GNOME, KDE and niri, and screens with different scales.
5. **Windows: done. macOS is left**, and needs a Mac: parts 1, 3 and 4 for `platform_macos.m`. Its main window already has a handle and sends the new events.
   - **How Windows does it:** `platform_win32.c` keeps a `WIN32_WINDOW` for each, and every message goes to the input state of its window. While a mouse button is held, the window has the mouse (`SetCapture`), also past its edge.
   - **Dragged tabs** follow the captured mouse, with the picture in a see-through window of its own that the pointer doesn't find. Windows' own drag and drop would have stopped the program meanwhile.
   - **While a title bar or an edge is held,** and while the menu of a title bar is open, Windows runs a loop of its own. A timer goes on running frames from there (`platform_windows_frame_set`), also with only one window. macOS has such a loop while a window is resized, and can use the same function.
   - **Checked** in Wine, on Vulkan and WebGPU, in English and Arabic: what [ui-history.md](ui-history.md) lists under "15.7 on Windows".
   - **Not tried on real Windows:** snapping to the sides of the screen, screens with different scales, fingers and pens in a second window, input methods there, and how the taskbar shows the windows.

**Watch out for:**
- **Wayland** doesn't tell a program where its windows are and doesn't let it place them, so positions aren't saved there, and a dragged tab uses the system's own drag and drop. With `xdg_toplevel_drag_v1`, where the compositor has it, the window itself could follow the pointer.
- **Title bars on Wayland:** the compositor is asked to draw one for every window but the main one. KDE and sway do. GNOME doesn't, so there the UI draws one. niri with `prefer-no-csd` says it does but draws none.
- **Several UIs in one frame:** `draw_data_get` is only valid until another one begins its frame. Panels in the world already live with that.

**Decided (2026-12-25): each window gets its own UI instance**, run by the one `ui_host`, as panels in the world are.
- Each window can have its own scale, and unchanged ones aren't drawn again. One instance for all would need a scale and a coordinate space for every box, and to know where the windows are, which Wayland doesn't tell.
- `ui_core` stays mostly as it is, and other UI plugins can work the same way.
- The price: dragging a tab to another window needs a handover in `ui_host`, a moved pane loses its scroll position and caret unless they are copied, and each window needs memory of its own.

### Tools for developers

- A profiler that shows CPU, GPU and memory over time **(G)**. The current numbers and the last 120 frame times are in the performance overlay (F3, [performance_overlay.h](../engine/src/systems/performance_overlay.h)) and in the `[PERF]` line
- Crash reports with the place in the code, and logs from players' machines
- Automatic tests of whole games, using recorded input. Recording and replaying input exists
- Documentation for the API, examples and a template for new games

## Directions

Uses for the engine beyond games on one machine, written down during the renderer work (first called "Architectural Spinoffs"). P1, P2 and P6 are phases in the [renderer history](renderer-history.md).

- **Embedded & Robotics:** Planned in [roadmap-embedded.md](roadmap-embedded.md) (Tier 1 bare-metal/RTOS MCUs with `micro-core`, `YHAL`, software strip painter, real silicon bring-up; Tier 2 Linux SBCs with `DRM/KMS` + `gpiod`/I2C/SPI/SocketCAN) and [roadmap-robotics.md](roadmap-robotics.md) (sim-to-real `URDF`/`SDF`/`MJCF`/`USD` import, `YROBOT_HW_INTERFACE`, PD/PID/torque actuators, simulated sensors, 100-world headless RL loop, MAVLink/Zenoh/ROS 2 bridges, and Editor digital-twin dashboard).
  - **Linux SBCs (Raspberry Pi / Jetson):** The P1 CPU-vs-GPU lifetime split and P2 `render_scene_create(attach_gpu = false)` map directly to a headless simulation core (no window, no Vulkan/WebGPU, no VRAM). Because `ui_core`/`ui_layout` are already pure CPU layout, decoupling the UI renderer later is straightforward.
  - **Microcontrollers (ESP32 / Arduino):** The full engine is too heavy as-is (e.g., `RENDER_SCENE`'s fixed 4,096-instance table takes several MiB, plus threads/OS assumptions). For MCUs, share a stripped "micro-core" (math, transforms, ring queues, fixed-size pools) with configurable capacities rather than porting the full runtime.
- **VR and AR:** Planned in [roadmap-xr.md](roadmap-xr.md): vibration and floor height, a rig, moving and grabbing for scenes, AR on headsets, on phones (ARCore, ARKit) and in the browser (WebXR).
- **Non-Euclidean Geometry:** Planned in [roadmap-non-euclidean.md](roadmap-non-euclidean.md): portals and impossible rooms, also to walk through large worlds in a small room in VR, and curved spaces as an optional plugin.
- **Desktop Environment, Flat and VR/AR:** Planned in [roadmap-desktop.md](roadmap-desktop.md): a Wayland compositor for Linux that shows normal programs on monitors, as panels in VR, and in the real room in AR. First as a window on another desktop, last as a session of its own.
- **Networked Games:**
  - **Dedicated headless servers:** Run the same game library without GPU/display by skipping GPU systems and creating `RENDER_SCENE` with `attach_gpu = false`.
  - **Recipe-based replication & delta updates:** Spawning remote objects transmits the small CPU recipe (`resource_name`, `transform`, `parent_name`, `material_override`, light `desc`); clients hydrate GPU resources locally. A future per-slot `dirty_flags` bitmask (`TRANSFORM`, `VISIBILITY`, `MATERIAL`, `LIGHT`) can drive both network delta compression and P6 GPU-driven SSBO uploads.
  - **Stable handles across rollback / reconnect / map swaps:** Generational `(index, generation)` handles automatically reject stale packets for destroyed slots, and reconciliation mutates CPU slot state without touching GPU pointers.
- **Cross-Platform App Development (Telegram / Flutter-class):** Planned in [roadmap-apps.md](roadmap-apps.md) (2D-only lean `-Dapp-2d=true` mode, desktop OS shell integration, iOS `UIKit` backend, spring touch physics, optional `HarfBuzz`/`FriBidi` + color emoji, native HW video/camera, OS Keychain + encrypted KV + optional SQLite, deep links, and push notification hooks).
  - **Already in place:** Native C/Zig footprint with custom arenas (no Chromium/GC/JS bridge); one codebase across Linux (Wayland/X11), Windows, macOS, Android, and Web; hybrid Web DOM backend (`ui_html.c` + `ui_dom.js`) alongside GPU-rendered native UI; battery-friendly idle rendering (`engine_idle_rendering_set`); flexbox layout, virtualized lists, text editing/selection, clipboard, themes, docking, node graphs, color picker, early RTL/Arabic shaping, typing in any language with on-screen keyboards, font fallback, rich text, files dropped onto the window; and crash-resilient rebuildable/swappable GPU backends (P1–P4) for TDR/surface-loss recovery.
  - **Missing for consumer-grade apps:** OS integration (iOS backend, screen-reader accessibility, multi-window/tray/menu/dialogs/dragging things out to other apps/notifications/fractional HiDPI), production text & media (HarfBuzz + FriBidi, color emoji, SDF/subpixel text, hardware video/audio/camera/mic), 2D-only app mode (skipping 3D shadow/HDR/bloom/IBL passes and 3D pools) plus springy touch feel, and async app services (HTTP/2 + WebSockets + TLS, encrypted local storage, push notifications).
- **AI Training & Inference (Neural Networks without CUDA):** Planned in [roadmap-ai.md](roadmap-ai.md) (standalone `zig build ai-library` / `-Dai-ml=false` default, compute-only headless GPU device, `YAI_COMPUTE_PLUGIN` with WGSL baseline + Vulkan `VK_KHR_cooperative_matrix` `.spv` fast path + optional CUDA/ROCm/Metal plugins, `safetensors`/`GGUF`/`ONNX`, Q4/Q8 quantized LLM inference with KV-cache & CPU offload, autograd/RL training in headless `YWORLD`+`YPHYSICS_WORLD`, and multi-GPU collectives).
  - **Goal:** Train and run neural networks on the engine's own compute layer, using Vulkan or whichever backend fits, instead of requiring CUDA. The same code should then work on NVIDIA, AMD, Intel and mobile GPUs. Natural uses are in-game NPCs and robotics policies trained inside the engine's own simulation, LLMs and other large models, small on-device models in apps, and neural rendering (denoising, upscaling).
  - **Already in place:** Portable compute pipelines and dispatches on Vulkan and WebGPU (`renderer_compute_pipeline_create()`, `renderer_compute_dispatch()`), storage buffers, buffer copy/read, and GPU timestamps. The headless core above (`attach_gpu = false`) suits running many simulations at once to generate training data.
  - **Measured (4096×4096 matrix multiply, RTX 3070, in TFLOPS):** the speed comes from the GPU's matrix units, not from CUDA itself. Without them, plain WGSL is about 7× slower than CUDA at 16-bit.

    | Path | 16-bit floats | 32-bit floats |
    | --- | ---: | ---: |
    | CUDA (cuBLAS) | 41–44 (32 with 32-bit accumulation) | 7.8 |
    | Vulkan, GLSL + NVIDIA flexible cooperative matrix | 35–36 | — |
    | Vulkan, GLSL + `VK_KHR_cooperative_matrix` | 27–31 | — |
    | Vulkan, WGSL + `VK_KHR_cooperative_matrix` | 25–28 | — |
    | Vulkan, plain WGSL compute | 5.5–6 | 4.3 |

  - **Mobile:** Mali-G610 reached only about 0.19 TFLOPS, so phones suit running small models, not training.
  - **LLMs & large models:** In scope for both running and training, from small on-device LLMs up to models that need several GPUs. Generating text is limited mostly by memory speed and size rather than raw TFLOPS, so these need 4/8-bit weights, KV-cache management, weights streamed from disk and split across several buffers (GPUs cap the size of one buffer binding, and WebGPU's default cap is only 128 MiB), and CPU offload when VRAM runs out. Training adds gradient checkpointing, mixed precision and resumable checkpoints.
  - **Multi-GPU:** Design for it from the start, even if one GPU ships first: tensors and compute calls should name their device instead of assuming a single global one. Vulkan has no equivalent of CUDA's NCCL library, so the engine needs its own data exchange between GPUs: copies through system memory first (works across vendors), then direct sharing through Vulkan external memory where drivers allow it, then several machines over the network. Split work by data (each GPU trains on different samples) first, then by layers or tensors for models too big for one GPU.
  - **Missing:** a compute-only GPU device (no window or swapchain), `.spv` compute shaders (compute loads only WGSL), 16-bit float and cooperative matrix support in `RHI_CAPABILITIES` with a plain-compute fallback, a small `naga` fix-up for cooperative matrix output (it omits the required extensions and memory model), and the AI layer itself: tensors, core operations (matmul, convolution, attention, normalization), automatic differentiation, optimizers, model import (e.g. safetensors/ONNX), and quantization. It also needs the large-model and multi-GPU pieces above. Suggested order: single-GPU inference, single-GPU training, then multi-GPU.
