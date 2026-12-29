# VR and AR Roadmap (XR)

How YwmaaEngine gets what most VR and AR games need, as Godot and Unity offer it: on PC headsets, the Quest and Android XR through **OpenXR**, on phones through **ARCore** and **ARKit**, and in the browser through **WebXR**.

**"Complete" means** that a game can be made from scenes and ready parts without calling OpenXR itself. It doesn't mean every extension of every headset: rare ones belong in [plugins](roadmap-plugins.md).

**After each finished step:** update this file (remove the finished step, record results in `docs/xr-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## What's already in place

- **OpenXR on Vulkan**, on PC and as an app on the Quest: both eyes in one pass, and less detail at the edge of view.
- **Input:** head, controllers, and hands with 26 joints, also one hand and one controller together ([Features.MD](Features.MD)).
- **UI:** panels in the world for rays and pinches, and quad layers for sharp text.
- **Trying it without a headset:** Monado, also for picture tests.

**Missing:** vibration of controllers, the height of the floor and the play area (only the `LOCAL` space is used), ready parts for moving and grabbing, everything for AR, phones, and the web.

**Planned elsewhere:**

| What | Where |
| --- | --- |
| Smooth edges (MSAA or FXAA) | [Renderer](roadmap-renderer.md), step 7 |
| Avatars that follow head and hands | [Animation](roadmap-animation.md), step 4 |
| 3D sound for headphones (HRTF) | [Audio](roadmap-audio.md), step 7 |
| Several cameras drawn into textures per frame | [Renderer](roadmap-renderer.md), step 11 |
| Worlds larger than the room, curved worlds | [Non-Euclidean geometry](roadmap-non-euclidean.md) |
| Windows of normal programs in VR and AR | [Desktop environment](roadmap-desktop.md) |

## Architecture

```text
Game: scenes and scripts
  XROrigin · XRCamera · XRHand · Grabbable · TeleportArea · ARAnchor · ARPlanes
        ▼
XR interface (no OpenXR types): says what the device can do
  views · frame timing · spaces · input · vibration
  passthrough · planes · anchors · hit tests · depth · light of the room
        ├── OpenXR   PC · Quest · Android XR            Vulkan
        ├── ARCore   Android phones                     Vulkan
        ├── ARKit    iPhone and iPad                    after the iOS backend
        ├── WebXR    browsers                           WebGPU
        └── Simulated: made-up room and hands, for tests and the editor
```

## Constraints

- **A game asks what is possible** and never which device it is. Something missing is a normal answer: a game without planes still runs.
- **Costs nothing without XR:** a program that does not start XR does no work for it in the frame, and Android builds without `-Dopenxr=true` get no new dependency.
- **The headset's frame rate comes first.** Every step is measured on the Quest 3S, old and new in turns.
- **Two views or one:** a phone has one view with the camera's picture behind it, a headset two. Nothing after the interface may assume two.
- **Comfort is the default:** turning in steps, teleporting and darker edges while moving are on until the player changes them.
- **Private by default:** camera pictures, the room's shape, eyes and faces need the user's permission, are asked for only when used, and never go to logs or recordings by themselves.

## Steps

Each step fits roughly one session, unless it says otherwise.

### 1. The Basics Every VR Game Needs
- **Scope:**
  - Vibration: strength, length and frequency, from C and scripts, with the same call as for gamepads if that fits.
  - The floor: `LOCAL_FLOOR` and `STAGE` spaces, with a guess from `LOCAL` if a runtime has neither. The size of the play area, and recentering by the system.
  - The display's rate: which ones there are, and choosing one (`XR_FB_display_refresh_rate`).
  - Events: headset taken off, menu open, tracking lost.
- **Files:** `engine/src/platform/xr/platform_xr.{h,c}`, `engine/src/input/input.{h,c}`, `platform_vibration.h`, `testbed_lib/src/game_xr_controls.c`, tests.
- **Watch out:** changing the space moves everything that is placed in it. Input recordings need to know which space they were made in.
- **Done when:** on the Quest 3S the virtual floor is at the real one, sitting and standing, vibration is felt in the right hand, and 72, 90 and 120 Hz can be chosen.

### 2. An XR Rig in Scenes
- **Scope:** components `XROrigin`, `XRCamera` and `XRHand` (controller or tracked hand), with reflected properties, so that a project starts in VR from its scene file. Models for controllers and hands. The same scene runs without a headset, with the mouse and keyboard. A `GAME.xr` for scripts.
- **Files:** `engine/src/scene/`, `engine/src/scene/builtin_components.{h,c}`, `docs/scripting/`.
- **Watch out:** head and hands are read again just before drawing, so what hangs on them has to follow in that same frame. With a [separate render thread](roadmap-threading.md) too.
- **Done when:** a new project made in the editor runs on the Quest with hands that hold an entity, without C code for XR.

### 3. Moving Around
- **Scope:** teleporting with an arc and allowed areas, walking with the stick, turning in steps or smoothly, darker edges while moving, climbing, and crouching. Walking in the real room moves the character, and the picture gets dark where the head is inside a wall.
- **Files:** `engine/src/scene/xr_locomotion.{h,c}`, `CharacterController`, a VR course in the testbed.
- **Watch out:** this closes the gap named in [roadmap-physics.md](roadmap-physics.md): real steps don't move the character today.
- **Done when:** the course can be finished with each way of moving, with controllers and with hands, and settings change while playing.

### 4. Touching and Grabbing
- **Scope:** `Grabbable` with places to hold, near by touch and far by ray, throwing, two hands on one thing, changing hands, sockets where things snap in, and buttons, levers and drawers. Poking UI panels with a finger. Vibration and sound when touching.
- **Files:** `engine/src/scene/xr_interaction.{h,c}`, tests with recorded input.
- **Watch out:** held things push against the world and don't go through it, which needs the joints of step 5 in [roadmap-physics.md](roadmap-physics.md). What comes before them moves held things directly.
- **Done when:** the testbed has a table with things to stack, throw, open and hold with two hands, with controllers and with hands.

### 5. One Interface, Several Devices
Before the first AR work on phones or the web, so that OpenXR's types don't spread.
- **Scope:** today the renderer gets `XrSwapchain` and other OpenXR types from `platform_xr.h`. Put an interface in front that has none, move OpenXR behind it, and add the simulated backend, which needs no runtime. XR can start and stop while the program runs, which [the desktop](roadmap-desktop.md) needs too.
- **Files:** `engine/src/platform/xr/xr_backend.h`, `xr_openxr.c`, `xr_simulated.c`, `vulkan_renderer/src/renderer/vulkan/vulkan_xr.c`, `renderer_frontend.h`.
- **Watch out:** no change in speed on the Quest. OpenXR chooses the GPU, so starting later must cope with another one.
- **Done when:** nothing outside the OpenXR backend and its part of the Vulkan renderer includes OpenXR, unit tests grab and teleport on the simulated backend, and pictures are the same as before.

### 6. AR on Headsets: Seeing the Real Room
- **Scope:** passthrough behind the scene, switched on and off while running, for the whole view or through a window. The runtime either blends by alpha (`XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND`) or has `XR_FB_passthrough`: support both and choose by what is there.
- **Files:** `xr_openxr.c`, `render_view_*`, `android/AndroidManifest.openxr.xml`.
- **Watch out:** today the engine takes the first blend mode that the runtime names, usually opaque. The sky, bloom and tone mapping have to keep alpha.
- **Done when:** things stand in the real room on the Quest 3S, and scenes without passthrough look and cost the same as before.

### 7. AR on Headsets: Knowing the Room
- **Scope:** planes (floor, walls, table), hit tests, anchors that stay in their place and come back at the next start, the room's mesh for physics and shadows, and depth, so that real things cover virtual ones. Components `ARAnchor` and `ARPlanes`, and shadows on a surface that is otherwise invisible.
- **With:** the extensions shared by all makers (`XR_EXT_spatial_entity`, `XR_EXT_spatial_anchor`, `XR_EXT_spatial_plane_tracking`), and those of one maker only for what is missing. `XR_EXT_plane_detection` is outdated.
- **Watch out:** an extension that is named may still not be able to do it on this device: ask for its capabilities. Permissions can be refused at any time.
- **Done when:** a ball rolls off the real table and disappears behind it, and a lamp put on a wall is there after a restart.

### 8. AR on Android Phones (ARCore)
- **Scope:** the ARCore backend: the camera's picture as the background, the phone's position, planes, hit tests, anchors, depth, and an estimate of the room's light for the engine's lighting. Pictures and faces as things to find come later.
- **With:** `AR_TEXTURE_UPDATE_MODE_EXPOSE_HARDWARE_BUFFER`, made for Vulkan (ARCore 1.37 or later). The camera's picture comes as an `AHardwareBuffer`, usually YCbCr, so importing it shares work with [the desktop](roadmap-desktop.md) (step 2) and with cameras in [apps](roadmap-apps.md) (step 6).
- **Files:** `engine/src/platform/xr/xr_arcore.c`, `vulkan_renderer/`, `android/`, `build.zig` (`-Darcore=true`).
- **Watch out:** ARCore is a Google library with its own terms and needs Google Play services on the phone, so it stays optional and is loaded only when asked for. Phones without it say "not supported". It isn't available through WebGPU here.
- **Done when:** the scene from step 7 runs on an Android phone without changes to its logic, and an APK without the option is as large as before.

### 9. XR in the Browser (WebXR)
- **Find out first** whether it is time. The web build draws with WebGPU, and WebXR has to give us its images as WebGPU textures (`XRGPUBinding`). As of the second half of 2026 that is shipped only in Safari on Vision Pro, for VR only; Chrome and the Quest's browser have it behind a flag. A WebGL backend only for this is **not planned**.
- **Scope:** VR and, where it is offered, AR sessions, starting from a button (browsers demand it), controllers, hands, hit tests and anchors.
- **Files:** `engine/src/platform/web/`, `engine/src/platform/xr/xr_webxr.c`, `webgpu_renderer/`.
- **Watch out:** both eyes in one pass aren't available in WebGPU everywhere, so drawing them one after the other must be possible. The browser's frame loop changes during a session. iPhones have no WebXR in Safari.
- **Done when:** the VR course runs in the Quest's browser, at the start with its flag on, and the page works as before without a headset.

### 10. XR in the Editor
- **Scope:** Play on the headset with one click (build, install, start, log — see [Editor Step 22](roadmap-editor.md#22-one-click-android--quest-debug-deploy-adb)), a preview with the simulated backend, warnings for scenes that are too heavy for a standalone headset, and ready scenes: "VR game" and "AR app". Settings for hands, passthrough and rates in `project.yproj`, which fill in the Android manifest.
- **Files:** `editor_lib/src/`, `build.zig`, `android/`.
- **Done when:** from a new project to a running VR scene on the Quest without a terminal.

### 11. AR on iPhone and iPad (ARKit)
After the iOS backend (step 3 in [roadmap-apps.md](roadmap-apps.md)). Needs a Mac.
- **Scope:** the same as step 8 through ARKit. Vision Pro is another platform with rules of its own and is decided later.
- **Done when:** the scene from step 7 runs on an iPhone without changes to its logic.

### 12. More Speed and Better Tracking
Each is a session of its own and optional:
- Frames made up by the headset from every second one (`XR_FB_space_warp`). Needs motion vectors, as TAA does.
- Depth given to the runtime, for steadier pictures when a frame is late
- Eye tracking: detail where the eye looks, and for choosing things
- Body and face tracking for avatars
- Trackers and pens, and more controllers
- Curved layers for large screens and films, and films in 180 and 360 degrees

## Later / Backlog

- Several people in one room who share anchors, over [networking](roadmap-networking.md)
- Drawing the player into a film of the game (mixed reality capture), and a view for spectators on the PC's screen
- Pictures, objects and faces as things to find in AR
- Places on Earth as anchors (ARCore Geospatial). Needs Google's servers
- PC pictures sent to a headset over Wi-Fi: WiVRn, ALVR and Link do this already below OpenXR
- Building levels while wearing the headset

## What other engines do

- **Godot:** an `XRInterface` with OpenXR and WebXR behind it, and nodes for origin, camera and hands. Makers' extensions are a plugin, and grabbing and moving are in the separate Godot XR Tools. Phone AR comes from plugins.
- **Unity:** a common layer with a plugin per device. AR Foundation gives one interface over ARCore, ARKit and OpenXR, and the XR Interaction Toolkit has grabbing and moving. WebXR comes from others.
- **For us:** Unity's split between "what a game asks for" and devices fits step 5. Unlike both, grabbing and moving are part of the engine, so that a new project has them.

From general knowledge of both engines, not compared by trying them.

**Looked up on 2026-12-27:** [OpenXR extensions by runtime](https://github.khronos.org/OpenXR-Inventory/runtime_extension_support.html), [Android XR extensions](https://developer.android.com/develop/xr/openxr/extensions), [ARCore with Vulkan](https://developers.google.com/ar/develop/c/vulkan), [WebGPU in WebXR, Khronos, July 2026](https://www.khronos.org/assets/uploads/developers/presentations/WebGL%2BWebGPU_-_SIGGRAPH_Jul26.pdf), [browsers, November 2026](https://threejsresources.com/webgpu/browser-support). Look again before steps 7 to 9.

## Decisions

**Agreed** (owner, 2026-12-27): a roadmap for all of XR in this order: basics, rig and interaction, AR on headsets, phones, web. AR moved here from the desktop roadmap.

**Open:**
- Whether grabbing and moving are in the engine or an optional plugin that comes with it: before step 3.
- Whether step 6 comes earlier. It doesn't need steps 2 to 4, and a small version works before step 5.
