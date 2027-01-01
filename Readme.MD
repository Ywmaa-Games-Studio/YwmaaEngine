# AMRT Engine / YWMAA Engine

Made with C & Zig, the goal is to write a neat engine that is 1024% usable, low dependency, future proof for Zig Programming Language.

![LoadingSponzaScene](docs/YwmaaEngineDemo.gif)

![Empty3DScene](docs/Empty3DScene.png)

![Skybox](docs/SponzaAndCubemap.png)

![Sponza](docs/Sponza.png)

## Documentation

- [Features](docs/Features.MD) — complete feature overview by subsystem
- [Versioning & Releases](docs/versioning.md) — SemVer policy, ABI version table, project compatibility, and release checklist
- [Changelog](CHANGELOG.md) — release history and notable changes
- [Scripting](docs/scripting/README.md) — how to write a game's own code in C or Zig: a guide and a reference, also in the editor with F1
- [Scripting Roadmap](docs/roadmap-scripting.md) · [History](docs/scripting-history.md) — `SCRIPT_BACKEND` ABI, native C/Zig SDK, WebAssembly, YScript, Visual Scripting, and modding
- [Assets Roadmap](docs/roadmap-assets.md) · [History](docs/assets-history.md) — VFS mounts, `ASSET_ID`, `ASSET_DOC` cooker, `.ypak`, and level memory manifests
- [Scenes Roadmap](docs/roadmap-scenes.md) · [History](docs/scenes-history.md) — `YWORLD` Archetype ECS, scene trees, inheritance, reflection, and undo/redo
- [Threading Roadmap](docs/roadmap-threading.md) · [History](docs/threading-history.md) — `job_system` v2, parallel scheduler DAG, pipelined Render Thread, and CPU topology
- [Physics Roadmap](docs/roadmap-physics.md) · [History](docs/physics-history.md) — Jolt 3D physics, characters, deterministic snapshots, and planned Box2D 2D
- [Audio Roadmap](docs/roadmap-audio.md) · [History](docs/audio-history.md) — `miniaudio`, `YAUDIO_GRAPH` DSP runtime, named buses, and 3D scene audio
- [Animation Roadmap](docs/roadmap-animation.md) · [History](docs/animation-history.md) — curves, timelines, `ANIM_GRAPH`, root motion, attachments, and LOD
- [Networking Roadmap](docs/roadmap-networking.md) · [History](docs/networking-history.md) — sockets, `ynet`, TLS/HTTP/WebSocket/WebRTC, replication, RPCs, and dedicated server
- [Memory Roadmap](docs/roadmap-memory.md) · [History](docs/memory-history.md) — how the heap works, benchmarks and next steps
- [Engine Roadmap](docs/roadmap-engine.md) — what is missing outside rendering and long-term directions
- [Editor Roadmap](docs/roadmap-editor.md) · [History](docs/editor-history.md) — how the editor is planned, and what it can do so far
- [Renderer Roadmap](docs/roadmap-renderer.md) · [History](docs/renderer-history.md) — architecture, how to build, test and benchmark, and next steps
- [UI System](docs/UISystem.md) · [History](docs/ui-history.md) — `ywmaa_ui` layout, widgets, text, accessibility, and HTML/software backends
- [Input](docs/Input.MD) · [Roadmap](docs/roadmap-input.md) — keyboard, mouse, touch, pen, gamepad, IME, and XR input
- [VR and AR Roadmap](docs/roadmap-xr.md) — what works on headsets today, and the way to grabbing, teleporting, passthrough, phones and the browser
- [Apps Roadmap](docs/roadmap-apps.md) · [History](docs/apps-history.md) — programs that aren't games, on desktops and phones

# why AMRT as a name 

AMRT stands for "أمرت" in arabic which means "I Commanded"
and actually its letters stand for :

أ : العاب (Games)

م : محاكاة (Simulation)

ر : روبوتات (Robotics)

ت : تطبيقات (Apps)

also AMRT is the brand name, while in code you will find the engine is named "YWMAA", and its API is prefixed with the letter "Y".

# Building

Full-Recommended command to build ```zig build --summary all -Doptimize=ReleaseFast```

Build : ```zig build```

Build & Run : ```zig build run```

Build & Run + choosing renderer : ```zig build run -- --renderer=VULKAN/WEBGPU```

Build & Run the editor : ```zig build editor``` opens this repository as a project, ```zig build editor -- <folder>``` another one. ```zig build run -Deditor=true``` builds it into the testbed (F7).

Example scenes, one for each topic, are in ```assets/scenes/examples```. Open them in the editor, or show one with ```zig build run -- --example=lights```. ```zig build run -- --fair``` is a walk past all of them

A small, complete game made in the editor is in [games/gem_run](games/gem_run/README.md).

Choosing the UI libraries : ```zig build -Dui=ywmaa,imgui``` builds the engine's own UI (`ywmaa`, the default), Dear ImGui (`imgui`), both, or neither (`none`). Add ```-- --ui=imgui``` to `zig build run` to load only some of the built ones.

Standalone CLI & export : `ywmaa run <project|.ypak|bundle>`, `ywmaa cook [project]`, `ywmaa pack <project>`, and `ywmaa export <project>`. Pre-compiled export templates are built with ```zig build export-template```.

Headless dedicated server : ```zig build headless-server -Dui=none``` builds the multi-world server sample in `samples/headless_server/`.

Optional build flags : ```-Daudio=none``` (no audio output), ```-Dphysics=none``` (no 3D physics), ```-Dphysics-deterministic=true|false``` (default `true`), ```-Dnet=false``` (no networking/crypto/TLS), ```-Dwebrtc=true``` (optional native `libdatachannel` WebRTC plugin), ```-Druntime-importers=false``` (cooked assets only), ```-Daccessibility=false``` (no AccessKit screen-reader integration), ```-Dscript-wasm=false```, ```-Dscript-yscript=false``` and ```-Dscript-graph=false``` (no WebAssembly, YScript or visual scripting).

You can find the binaries in zig-out : ```zig-out/bin/ & zig-out/lib/```

For Build info add ```--summary all``` ex: ```zig build --summary all```

### Build Modes

it is adviced to use ```-Doptimize=ReleaseFast```, as personally I think for a game engine we should look for best runtime performance.

extracted from https://ziglang.org/documentation/master/#Build-Mode

```-Doptimize=Debug```

    Optimizations off and safety on (default)

```-Doptimize=ReleaseSafe```

    Optimizations on and safety on

```-Doptimize=ReleaseFast```

    Optimizations on and safety off

```-Doptimize=ReleaseSmall```

    Size optimizations on and safety off


## Dependencies

### Windows

 - `zig 0.17` the compiler
 - There shouldn't be other required dependencies, if it fails please report.

### Linux

Install these via package manager:
 - `zig 0.17` the compiler
 - There shouldn't be other required dependencies, if it fails please report.

You can also check the required dependecies for linux in shell.nix

### Mac OS
 - `zig 0.17` the compiler
 - There shouldn't be other required dependencies, if it fails please report.
 - Note: Unfortunately it isn't possible to cross-compile from linux/windows to Mac OS for now.

#### Nix OS

use the provided shell.nix

## Building For The Web

Notes: The Web only works of course with WebGPU Backend, no Vulkan stuff here

Build & Run Command: ```zig build run -Dtarget=wasm32-emscripten -Doptimize=ReleaseSmall```

 - git submodules must be init

```
# Get the emsdk repo
git submodule update --init --recursive

then run the build command
```

## Building For Android

Notes: Android supports both Vulkan (default) and WebGPU. WebGPU is only available on ARM (`aarch64`/`arm`), since those are the vendored wgpu-native builds.

Build Command: ```zig build -Dtarget=aarch64-linux-android``` (use `x86_64-linux-android` for an x86_64 emulator, Vulkan only)

Build, Install & Run on a connected device: ```zig build run -Dtarget=aarch64-linux-android```

Choosing the renderer: ```zig build run -Dtarget=aarch64-linux-android -Dandroid-renderer=WEBGPU```, or when launching by hand: ```adb shell am start -n com.ywmaa.ywmaaengine/android.app.NativeActivity --es renderer WEBGPU```

Touch controls (testbed): drag on the left half of the screen to move, drag on the right half to look around. The settings panel has the button that loads and unloads the scene.

The APK is written to ```zig-out/bin/YwmaaEngine.apk```, logs go to logcat: ```adb logcat -s YwmaaEngine```

Requirements:
 - `ANDROID_HOME` pointing to the Android SDK, with `build-tools;35.0.0`, `platforms;android-35` and `ndk;28.0.13004108` installed (versions are set in build.zig)
 - A JDK (for `keytool`/`apksigner`)

Notes:
 - Assets are packed into the APK and extracted to the app's internal storage on the first launch of each build.
 - There is no hot-reloading of the game library on Android.
 - Leaving the app pauses it. When it comes back, the renderer is built again, which takes a second or two with a large scene.
 - On NixOS, the build-tools need their bundled libc++ (shell.nix does this for you): ```export LD_LIBRARY_PATH=$ANDROID_HOME/build-tools/35.0.0/lib64:$LD_LIBRARY_PATH```

## VR (OpenXR)

VR rendering goes through OpenXR and the Vulkan renderer only. Tried on a Quest 3S, and on Linux with Monado's simulated headset. What is there: both eyes drawn at once, less detail at the edge of view (foveated rendering, where the headset has it), controllers, tracked hands, and UI panels in the world. The OpenXR code lives in `engine/src/platform/xr/` (session, frames, head, controller and hand input) and `vulkan_renderer/src/renderer/vulkan/vulkan_xr.c` (Vulkan device and eye swapchains).

### Standalone headsets (Meta Quest)

Build an APK for the headset: ```zig build -Dtarget=aarch64-linux-android -Dopenxr=true```

Build, Install & Run on a connected headset: ```zig build run -Dtarget=aarch64-linux-android -Dopenxr=true```

The APK is written to ```zig-out/bin/YwmaaEngineXR.apk```. It bundles the Khronos OpenXR loader (`engine/thirdparty/openxr`) and uses `android/AndroidManifest.openxr.xml`, so it always runs in VR. Developer mode must be enabled on the headset for adb.

### PC VR (Linux)

Run with ```zig build run -- --xr``` (or ```./testbed --xr```). It needs the OpenXR loader (`libopenxr_loader.so.1`, provided by shell.nix) and an OpenXR runtime with a headset (SteamVR, Monado, ...). Without them, the engine logs why and runs on the desktop as usual.

To try it without a headset, Monado has a simulated one: ```SIMULATED_ENABLE=1 monado-service```, then run with ```XR_RUNTIME_JSON=<monado>/share/openxr/1/openxr_monado.json```.

### Controls (testbed)

 - Left thumbstick: move where you look
 - Right thumbstick: turn (left/right), fly (up/down)
 - A button, right trigger or a pinch of the right hand: load/unload the scene
 - Point at a UI panel in the world with a controller or a hand to use it: trigger or pinch to press, thumbstick or pinch and move to scroll. That hand doesn't move the player meanwhile
 - With ```--character-course``` (on the Quest: ```--ez character_course true```), you walk through a course instead: right thumbstick up jumps, down crouches, and the moving platforms hum from where they are. On a PC and a phone, the camera is behind the character, and C on the keyboard changes to its eyes
 - With ```--fair``` (on Android and the Quest: ```--ez fair true```, on the web: ```index.html?fair```), you walk past all example scenes in the same way. ```--fair=3``` starts in the third room

### Known limitations

 - The UI of the screen is drawn in each eye like a HUD. For a UI that can be pointed at, use [panels in the world](docs/UISystem.md): controllers and hands work on them, the mouse doesn't.
 - Objects can't be picked through the renderer (GPU picking) in VR. Use a physics ray from the controller or hand.
 - A panel drawn by the headset itself (`xr_layer`, sharper) is always in front, also of things that are closer. Other panels are hidden by them correctly.
 - The desktop window stays black while rendering in VR (no mirror view yet), and there are no further windows.
 - Vibration of the controllers, the height of the real floor and the play area aren't there yet: the start position of the head is the origin.
 - No ready parts for teleporting, turning in steps or grabbing, and real steps don't move the character yet.
 - No passthrough or other AR, and no VR with WebGPU or in the browser.
 - PC VR is only for Linux so far. On Windows, the OpenXR loader isn't loaded yet.
 - Smooth edges are only FXAA, off by default because of its cost on the Quest.

The [roadmap](docs/roadmap-xr.md) says what comes next.

# Contributing Guide

### Naming Conventions
```
Macros & Constants  ALL_CAPS

Struct              ALL_CAPS
Struct Members      lower_case

Enum                E_ALL_CAPS
Enum Members        ALL_CAPS

Public functions    pfx_lower_case (pfx = two or three letter module prefix)
Private functions   lower_case
Trivial variables   i,x,n,f etc...
Local variables     lower_case
Global variables    g_lower_case (searchable by g_ prefix)
```
#### Variables
variables must/should be named snake_case.

examples:
```
u64 this_is_a_long_int = 42;
f64 this_is_a_double = 3.14159265359f;
b8 this_is_a_bool = True;
```
#### Functions
functions must/should be named snake_case.

examples:
```
void function_name(args);
```

#### Structs & Enums
any struct or enum must be named all upper case.

examples:
```
typedef enum E_RENDERER_BACKEND_API {
    RENDERER_BACKEND_API_VULKAN,
    RENDERER_BACKEND_API_OPENGL,
    RENDERER_BACKEND_API_DIRECTX
} E_RENDERER_BACKEND_API;

typedef struct RENDERER_PLUGIN {
    struct PLATFORM_STATE* platform_state;  
} RENDERER_PLUGIN;
```
Why ? This helps differentiating the struct name from the struct type, the name is in all snake_case, and the type is UPPER_CASE
### Commenting

It is encouraged to provide good commenting to the contributed code, also it is adviced to have the idea of encapsulating code blocks in comments that shows the start and the end, like:
```
    //START Setup Vulkan instance.
    VkApplicationInfo app_info = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app_info.apiVersion = VK_API_VERSION_1_3;
    app_info.pApplicationName = application_name;
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "Ywmaa Engine";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);

    VkInstanceCreateInfo create_info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    create_info.pApplicationInfo = &app_info;

    more code..........................................

    //END Setup Vulkan instance.
```
As seen above the code is encapsulated inside these two comments and with a big START & END that has no space between it and the comment start // 
```
    //START Setup Vulkan instance.

    //END Setup Vulkan instance.
```
This should help others quickly navigate & analyze the code.

# Credits

A lot of the code is taken and tweaked from [kohi](https://github.com/travisvroman/kohi), it serves this project as the base foundation, for the later to be expanded engine.

also this means watching the kohi series is sort of an explanation of what happens here.
