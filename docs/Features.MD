# Features

A complete overview of the features currently implemented in **YwmaaEngine** (AMRT Engine), organized by subsystem.

---

## 1. Platforms & Build System

- **Language & build:** C engine and game libraries orchestrated by Zig (`build.zig`), with reproducible Linux dev environment via NixOS (`shell.nix`).
- **Desktop targets:**
  - **Linux:** X11 and Wayland (`xdg-shell`, `xkb`), runtime clipboard support on both.
  - **Windows:** `x86_64-windows` (`platform_win32.c`).
  - **macOS:** Cocoa / QuartzCore / Foundation (`platform_macos.m`).
- **Android:** `aarch64` / `x86_64` APK packaging via `NativeActivity` and `android_native_app_glue`, automatic `asset_manifest.txt` generation and extraction on first launch, optional Vulkan validation layer packaging (`-Dandroid-validation-layer`), and launcher renderer selection (`-Dandroid-renderer`).
- **Web:** `wasm32-emscripten` static build with WebAssembly atomics and bulk-memory support, hosted via `web/index.html` and `web/ui_dom.js`.
- **Several windows (`platform_window_open`):** On Linux (X11 and Wayland) and Windows, drawn on Vulkan and WebGPU (`RENDER_PACKET.windows`), with title, size, position (not on Wayland) and display scale each (sharp at 125% and 150%, too, and followed when it changes), and handles that go stale when a window closes. A program can refuse closing, to ask about unsaved changes first. Each has its own mouse, keys, touches, focus, text input, cursor shape, clipboard answers and dropped files (`EVENT_CODE_WINDOW_INPUT`, see [Input.MD](Input.MD#several-windows)), and shortcuts can work in all of them. A window that is hidden or on a slower screen doesn't hold up the others, and only those that changed are drawn. Docked tabs can be dragged out into one, see Docking. On Windows they also go on while one is moved or resized. macOS has only one window so far, see [several windows](roadmap-engine.md#several-windows).
- **File dialogs, notifications and tray icon (`platform_shell.h`):** The system's own, on Linux (desktop portal, notification service, StatusNotifierItem) and Windows. Every request returns at once and is answered by an event, so no frame waits. Dialogs open one or several files, save, or choose a folder, with filters and a window they belong to. Where the system has no file dialog, the program's own one opens. **On web** the browser's dialogs open for the same request: files are read through addresses (`picked://`) that the whole filesystem takes, Chromium also saves in place and writes in chosen folders, and other browsers download. The tray icon has a tooltip and a menu with check marks. A program can ask what the desktop has, and one that uses none of it starts no thread and no connection.
- **Reading without waiting (`filesystem_read_async`):** Reads a part of any file on another thread and answers with an event, so that a file of any size stops no frame, on every platform.
- **The system's theme and reduced motion (`ui_theme_follow_system`):** One call, and the UI is light or dark as the user chose for the desktop, changes with it while it runs, and stops its animations if the user wants less motion. On Linux and Windows. A program that doesn't ask for it pays nothing.
- **Hot-reloading game library:** `testbed_lib` builds as a shared library and can be reloaded live via platform file watching.

---

## 2. Rendering & XR

- **Plugin loader (`core/plugin_loader.h`):** Finds renderers and UIs by name, compiled in or in a dynamic library.
- **Dual runtime-selectable renderer plugins:**
  - **Vulkan** (`vulkan_renderer`, `--renderer=VULKAN`): primary high-performance backend using Vulkan 1.3 dynamic rendering (`vkCmdBeginRendering`) and Synchronization2 (`vkCmdPipelineBarrier2`) with automatic legacy Vulkan 1.1/1.2 `VkRenderPass` + Sync1 fallback (`--vulkan-legacy`), Vulkan 1.2+ Bindless Multi-Draw Indirect (`vkCmdDrawIndexedIndirectCount` + `VK_EXT_descriptor_indexing`) for opaque world and 4-cascade shadows, uncapped `IMMEDIATE → MAILBOX → FIFO` fallback, dynamic swapchain image count handling across recreate, push constants, per-pass state caching, per-sampler dirty tracking, mipmaps, 16x anisotropic filtering, and persistent pick readback buffers.
  - **WebGPU** (`webgpu_renderer`, `--renderer=WEBGPU`): cross-platform compatibility & web backend (native `wgpu-native`, Android `Mali-G610 MC4`, and browser WebGPU) with hardware adapter & GPU info reporting (`WGPUAdapterInfo`), power-preference selection (`--gpu=high|low`, defaulting to `low-power` on Web), compute pipelines + indirect draw, dynamic UBO ring buffers, per-pass state caching, sampler deduplication, mipmaps, 4x anisotropic filtering, and 60 FPS hardware WebGPU rendering.
- **Decoupled & swappable renderer architecture:** CPU-persistent vs. GPU-lifetime system split (`systems_manager.c`), opaque generational handles & one-way `RENDER_SCENE` (`render_scene.h/.c`), zero-leak mid-game renderer rebuild (`R`, `--stress-rebuild=<N>`, verified 100×), runtime Vulkan ↔ WebGPU swap (`B`, `--stress-swap=<N>`, **Settings → Graphics** dropdown), and active GPU readout + High Performance / Low Power switcher (`--gpu=high|low`).
- **GPU-driven rendering & Hi-Z occlusion culling:** Compute pipeline & dispatch RHI (`RHI_COMPUTE_PIPELINE`), `STORAGE`/`INDIRECT` buffers, compute frustum culling (`builtin.cull.compute.*`, `--gpu-cull`) with CPU fallback, 2-dispatch `256×128` 9-mip compute Hi-Z depth pyramid (`builtin.hiz_build.compute.*` + `builtin.hiz_reduce.compute.*`, `--hiz`, 2 ping-pong slots per eye, 1-frame skip on resize/rebuild/swap), Vulkan Bindless MDI (`MDI` variants of `shader.wgsl` and `shadow.wgsl`, `--no-mdi`), and a lazy 1,000,000-cube GPU-driven instanced stress scene (`--cubes=<N>`, CPU vs. compute & Hi-Z toggles). The automatic mode picks CPU or GPU culling by the size of the scene, with a limit of its own for the Quest. In VR, both eyes are culled at once, and only what neither can see is left out.
- **Hybrid RHI (`render_device.h`):** Thin `RENDER_DEVICE` boundary with typed opaque `u32` handles, `RHI_CAPABILITIES`, shared frontend geometry pool (vertex/index buffers), shared sampler cache, and unified frontend per-pass state caching.
- **Declarative Render Graph (`render_graph.h/.c`):** Zero-heap-allocation frame graph with RAW/WAW/WAR dependency edges, Kahn's topological sort, cycle detection, dead-pass culling, automatic layout transitions/barriers, and a transient render-target pool with frame-lifetime aliasing and idle TTL eviction. Executes the desktop's frame, and in OpenXR one frame for both eyes.
- **Render views:** Modular views for `skybox`, `world`, `ui`, and GPU `pick` (`render_view_system`). Each camera has its own field of view and clip distances (`camera_lens_set`).
- **HDR & post-processing:** Internal `RGBA16F` offscreen color targets for `skybox` and `world`, quarter-res HDR Bloom (`shader.builtin.bloom`), and a Render Graph-scheduled fullscreen ACES filmic tone-mapping pass (`shader.builtin.tonemap`, with Reinhard and passthrough modes, exposure, and optional gamma) before SDR UI across Vulkan, WebGPU native, and Web — with live toggles in **Settings → Graphics**.
  - Ambient occlusion (GTAO) at half size, which darkens corners and gaps, off by default.
- **Directional cascaded shadow mapping (`shadow_map.h/.c`):** 4 cascades in a depth array texture (`1280×1280` each, splits at `18/48/105/220`) with per-cascade floor texel-snapped orthographic frustums, per-cascade light-space AABB culling, two-sided casters, layer-clamped 3×3 PCF filtering, smooth cascade blending, edge fade, and a live **Debug shadow cascades** visualization toggle in **Settings → Graphics**.
  - **Shadow cache:** a cascade is only drawn again when the sun turns, an object in it changes, or the camera leaves the area it covers. Distant shadows of moving objects may be up to 3 frames late, which **Settings → Graphics** can turn off. Both eyes in VR share them.
- **Skeletal animation (`skinning.h/.c`, `animation_system.h/.c`):** Characters from glTF files with up to 4 joints per vertex. Their clips are played, faded into each other, sped up and stopped through `render_scene_instance_animation_*`. CPU pose sampling and matrix evaluation run in parallel across `job_system` v2's Frame-Compute pool (`animation_batch_evaluate`, zero steady-state allocations, per-worker stack/`scratch_arena` scratch buffers, bit-exact 1-thread vs. N-thread results, inline single-threaded fallback), while GPU skinning buffer uploads stay serialized after the barrier. A compute shader bends each character once per frame, so shadows, picking, multi-draw and VR work with them, on Vulkan, WebGPU and web. 100 characters with shadows run at about 45 FPS on a Mali-G610 phone (`--characters=<N>`, `--job-threads=<N>`).
- **Materials & lighting:**
  - The values of all materials are in one GPU buffer (`material_buffer.h`), and each multi-draw object only stores the number of its material. `material_system_value_set()` changes any of them while the game runs and uploads only the bytes that changed. Single draws and WebGPU read the same values as a uniform, which is faster on the Quest.
  - **Values and textures as in glTF:** color, metallic, roughness, normal, occlusion and emissive (also brighter than white, `KHR_materials_emissive_strength`), read from glTF, OBJ (`.mtl`) and `.y_material` files.
  - **Cutout and both sides:** leaves and fences with real holes, also in their shadows, and surfaces seen from behind. Only objects that use them have a pixel shader in the shadow pass; multi-draw makes one call per kind.
  - Cook-Torrance metallic-roughness PBR shader (GGX NDF, Smith Schlick-GGX, Schlick Fresnel) with **precomputed split-sum IBL** (`ibl_baker.h/.c`: baked `16×16×6` irradiance cubemap, `32×32×6` GGX prefiltered specular cubemap, and `64×64` 2D BRDF integration LUT) and live toggle back to Blinn-Phong in **Settings → Graphics** — with specular maps read as roughness (`roughness_range`) and NaN/Inf safety.
  - Per-binding Vulkan global descriptors allowing mixed global sampler types (`sampler2D shadow_map` + `samplerCube env_cubemap` / `irradiance_map` / `prefilter_map` + `sampler2D brdf_lut`) and default 1×1×6 cubemap fallback.
  - Directional and point lights (`light_system`) with live **Sun azimuth**, **Sun elevation**, and **Auto-rotate sun** controls in **Settings → Graphics**. Up to 256 moving point lights (`--lights=<N>` shows them): what is seen is divided into cells (`light_grid.h`), and each pixel only calculates the lights that reach its cell. A light's optional `range` says how far it reaches.
  - Skies: a `.y_sky` file names six pictures, and also lights the scene (`resources/loaders/sky_loader.h`).
- **Performance instrumentation:** Zero-stall per-frame GPU timestamp profiling (`VkQueryPool` on Vulkan, `WGPUFeatureName_TimestampQuery` on WebGPU, `frame`/`shadow`/`world`/`post`/`ui` breakdown), rolling 120-frame percentiles (`avg`/`p50`/`p95`/`p99`), `RENDERER_FRAME_STATS` (CPU phase timings, passes, draws, tris, shader/uniform/state/barrier counts), HUD stats line, `perf` console command, and automated CLI/Android Intent benchmarking (`--benchmark=<N>`, `--no-vsync`, `--no-mdi`, `--no-shadows`, `--meshes=<N>` for a grid of separate boxes).
- **GPU picking:** World object picking (`shader.builtin.worldpick`) and UI element picking (`shader.builtin.uipick`). Nothing waits for the GPU: the pixel under the pointer arrives a frame or two later. Also works when the world is shown in a part of the window (`render_view_pick_viewport_set`). Not on the web or in VR.
- **Debug lines (`renderer/debug_lines.h`):** Lines, boxes, circles, spheres, arrows, axes and grids in the world for one frame, with a colour and a width in pixels. The world hides them, or they show over everything. On Vulkan and WebGPU, and in VR.
- **UI rendering:** Batched orthographic UI pass with an SDF rounded-box, glyph, and image shader (`shader.builtin.uibox`), indexed UI meshes such as Dear ImGui's (`shader.builtin.uimesh`), plus legacy UI shader support (`shader.builtin.ui`).
- **OpenXR support:**
  - Desktop OpenXR via `--xr` runtime flag (`platform_xr.c`).
  - Standalone Android headset APKs (e.g., Meta Quest) via `-Dopenxr=true` with bundled Khronos `libopenxr_loader.so`.
  - Per-frame head pose and per-hand controller tracking.
  - Both eyes are drawn at once (Vulkan multiview): one set of draws, one culling, shared shadows.
  - Less detail at the edge of view (foveated rendering) on headsets with `XR_FB_foveation`, such as the Quest, in three strengths, medium by default. UI panels in the world stay sharp.
  - Smooth edges (FXAA) inside the tonemapping pass, off by default. UI and panels stay sharp.
  - On a Quest, normal scenes use single draws and large ones multi-draw, whichever is faster there.
  - The same colors as on the desktop, highlights from each eye's own position, and GPU times per pass for both eyes together.
  - On a Quest, going to its home and back pauses the app and goes on where it was.
- **On-demand idle rendering:** Optional mode (`engine_idle_rendering_set` / `engine_request_redraw`) that skips redundant frames when nothing changes.

---

## 3. UI System

An immediate-style API backed by a retained box pool, in the optional library `ywmaa_ui` (core and layout remain free of renderer, platform, and Emscripten dependencies).

### Architecture & Backends
- **Multi-context safe:** State lives in `UI_CONTEXT` (including drag-and-drop and virtualised list state).
- **Dual per-panel backends:**
  - `RENDERED`: Engine-drawn batched GPU quads rendered through the active Vulkan or WebGPU backend.
  - `HTML`: Web DOM backend driven by a diffed command buffer (`ui_html.c` + `web/ui_dom.js`) with zero-flush idle frames.
- **Without the engine:** `zig build ui-library` builds the UI as a static library that also compiles for microcontrollers (Cortex-M7, RISC-V); it hasn't run on one yet.
- **Fonts inside a program (`zig build ui-font`):** Writes a TrueType or `.fnt` font at one size as a C file, with the characters chosen by sets, ranges or texts and all joined Arabic forms. It is drawn straight from flash, so the program needs no files, no atlas in memory and no `stb_truetype`: the settings panel takes 38 KB of memory instead of 57.
- **Drawing without a GPU (`ui_paint_software.h`):** A software painter with the GPU's look, for microcontrollers with a display and for pictures. It paints strips of a few rows and sends only what changed, so hovering a button paints only the button. RGB565 in both byte orders, RGBA, grey, and black and white. The settings panel at 320x240 runs in 33 KB plus the strips. `zig build ui-window` shows it in a window; it hasn't run on a board yet.
- **Sizes and memory from the program:** Every size can be set, and all memory can come from one block or the program's own functions. A small settings panel runs in 58 KB without allocating anything after its start, and the UI goes on when memory runs out.
- **6-pass flexbox-subset layout (`ui_layout.c`):** `FIXED`, `FIT`, and `GROW` sizing, weights, min/max constraints, wrapping, scrolling, floating boxes at any side or in the middle of their parent or the window, explicit popup layering (`UI_BOX_FLAG_POPUP` with z-index tiers), and RTL mirroring.
- **Shadows and gradients:** Soft shadows on windows, popups or any box, and backgrounds that go from one color to another. The same in HTML, and no extra draw calls.
- **Themes and opacity for a part:** A light panel in a dark screen, with its popups, tooltips and toasts (`ui_theme_push`), and fading a box with everything in it (`ui_box_opacity_set`). In HTML too.
- **Small screens and fingers:** Windows and dialogs stay on the screen and go back to their place when it grows, tabs wrap, and a theme can set the least height of everything that is pressed (`UI_THEME.control_height`).
- **Grids:** Columns that are fixed, fit their content or share the space by weight, repeated as often as they fit, and children over several columns. Also right to left and in HTML.
- **UI host with plugins (`ui/ui_host.h`, `ui/ui_plugin.h`):** Runs any number of UIs side by side in layers, or none. Each pointer goes to one UI, one UI has the keyboard, and all of them are drawn in layer order. The engine's own UI is the plugin `ywmaa_ui`.
- **UI libraries chosen per project:** `-Dui=ywmaa` (default), `imgui`, `ywmaa,imgui` or `none` decides what is built, and `--ui=` what is loaded at launch. With `none`, no UI code, shaders or fonts are included.
- **Dear ImGui plugin (`imgui_ui`):** Dear ImGui 1.92.9b through `cimgui`, drawn by the engine on Vulkan, WebGPU and web, alone or on top of the engine's own UI. ImGui functions can be called directly.
- **Panels in the world (`ui/ui_world_panel.h`):** A panel in the 3D scene is one more instance of any UI library, so the engine's own UI and Dear ImGui both work. Used with the rays of XR controllers (trigger and thumbstick), the mouse or a finger. Instances share fonts and working memory, a panel's picture is only drawn again when it changes, and things in front of a panel hide it. On Vulkan, WebGPU and web. In a headset, a panel can be an OpenXR quad layer instead (`xr_layer`): sharper, but always in front.
- **Common widgets (`gui_*`, `ui/gui.h`):** Windows, rows, text, buttons, checkboxes, sliders, text inputs, dropdowns, tabs and more, written once and built by whichever UI is loaded. They do nothing when there is none.
- **Input gating:** `ui_host_wants_pointer()` and `ui_host_wants_keyboard()` to prevent UI interactions from leaking into gameplay controls.
- **Pointer capture:** Consistent mouse/touch capture across widgets (e.g., sliders, scrollbar thumbs, splitters, custom canvases).
- **Undo edit hooks:** Lifecycle hooks (`edit_started` / `edit_committed`) for integrating editor undo/redo stacks.

### Text, Bidirectional Layout & Editing
- **International text layout (`ui_text_layout.c`, `ui_arabic.h`):** Arabic contextual letter joining, lam-alef ligatures, combining marks, and a UAX #9 bidi subset with shared runs between layout and rendering.
- **Languages (`core/language.h`, `assets/languages/`):** Texts from a table per language, changed while running without losing focus or state. Named placeholders, plural rules of 81 languages after CLDR, and right-to-left layout for the whole program. `zig build language` finds missing texts, and can write a language as a C file for devices without files. The testbed's settings are in English and Arabic.
- **Fonts (`ui_font.c`, `ui_font_files.c`):** Several fonts at once, with fallback for missing characters (Arabic, Chinese, Japanese, Korean). Exact glyphs at normal sizes, distance fields at large ones, and pixel fonts from `.fnt` files.
- **Rich text:** Colors, sizes, underline, strikethrough and links in one paragraph, text alignment, ellipsis, and labels whose text can be selected.
- **Full UTF-8 text editing (`ui_text_edit.c`):** One line or many, caret movement, selection by word and paragraph, undo and redo, and multi-platform system clipboard (`platform_clipboard.h`: Linux X11/Wayland, Windows, Android, Web, macOS).
- **Sharp at any scale:** Follows the display's scale on every platform, and keeps clear of notches on Android and web.
- **Web IME:** Real `<input>` elements in HTML panels for native browser IME and clipboard integration.

### Widgets & Tooling Components
- **Layout & containers:** Panel, row, column, scroll area in both directions (mouse wheel, draggable scrollbars, touch with momentum), windows that stay inside the screen, are resized by their edges and come to the front when pressed, tabs, collapsible section, virtualised lists with rows of the same height (`ui_vlist`) or of different ones (`ui_list`), and nine-slice styled boxes.
- **Basic controls:** Label, paragraph, button, checkbox, radio button, switch, slider (smooth or in steps), dropdown, dropdown with a filter, progress bar, spinner, separator, tooltip, image box, tree item, text input, text area, and number input (type or drag).
- **Table (`ui_table.c`):** Virtualised rows under a header that stays, with sortable and resizable columns.
- **Menus (`ui_menu.c`):** Menu bar, submenus and context menus with icons, shortcuts and check marks, used with the pointer or the keyboard.
- **Icons:** The Lucide icon font; icons are characters that go in any text (`ui_icons.h`).
- **Overlays:** Popup menu, short messages (toasts), and modal dialog with backdrop, focus trap, and focus restoration.
- **Custom canvas (`UI_ROLE_CUSTOM` + `UI_PAINT`):** Immediate-mode vector/primitive paint lists drawn on both `RENDERED` quads and HTML `<canvas>`, including lines, curves, and exact 4-corner bilinear gradients on both backends.
- **Viewport widget (`UI_ROLE_VIEWPORT`):** Embeddable scene viewport with `ResizeObserver` rect synchronization on HTML.
- **Drag and drop:** Core-owned typed drag payloads, drop targets and a preview beside the pointer, in engine-drawn UI and HTML, with mouse and finger. Any box can take files dropped from other programs (`ui_file_target`), and is highlighted while they are over it. Any box can also be dragged out (`ui_drag_out`): files and text into other programs on Linux and Windows, and the program's own item into all of its windows.
- **Docking (`ui_dock.c`):** Panes in tabs and resizable splits. Tabs are dragged to other panes, to the sides of panes, or out into a window, and can be closed. On Linux and Windows, a tab let go outside becomes a window of the system, which works like the main one and gives its panes back when it closes. Layouts are saved as text, with those windows.
- **Node graph (`ui_graph.c`):** Blender-style canvas, panned by dragging and zoomed around the pointer by wheel, touchpad pinch or two fingers, with minor/major grid, zoom limits and pan clamping, off-screen node culling, draggable/collapsible nodes with colored headers, color-coded typed sockets, and interactive single-layer bezier wire connections (drag-to-connect and click-to-connect).
- **Color picker (`ui_color_picker.c`):** Inline widget and floating window with RGB/HSV conversion, hex formatting/parsing, layered SV square, Hue bar, optional checkerboard Alpha bar, preview swatch, RGB/HSV slider tabs, and preset swatches.
- **File picker (`ui_file_picker.c`):** Opens one or several files, saves, or chooses a folder, in English and Arabic: the user's folders and drives, a path to click or type, search, sorting, new folders, hidden files, and everything by keyboard. Folders are read on a thread (`io/folder_view.h`), also with 20,000 files. The program's own file dialog is made of it.

- **Inspector (`ui_inspector.c`):** A window for developers with the tree of boxes and the bounds, ID, key, size rules, style and state of the one under the pointer. For the screen, HTML panels and panels in the world. Costs nothing while closed. F8 in the testbed.

### Styling, Transitions & Navigation
- **Theming:** Dark and light presets with theme tokens, mirrored as CSS custom properties on the HTML backend.
- **Transitions:** Smooth hover, press, and focus visual transitions.
- **Focus navigation:** Keyboard focus traversal (`Tab` / `Shift+Tab`, arrow keys, `Space`, `Enter`, `Escape`) and gamepads: directional pad or stick to move, buttons to press and go back, triggers for values and tabs. Works for engine-drawn and HTML panels and Dear ImGui.
- **Screen readers on web:** HTML panels give names, roles and states of all widgets to the browser, and toasts are announced.
- **Screen readers on Windows and Linux:** engine-drawn panels are read and operated through AccessKit, including typing in text fields. `-Daccessibility=false` leaves it out, and so do musl builds on Linux (`-Dtarget=x86_64-linux-gnu` has it).

---

## 4. Input System

- **Keyboard (`input.h`):** Press/release state polling (`is`/`was`), engine-timed key repeat, and Unicode `EVENT_CODE_KEY_CHAR` events.
- **Actions (`input_action.h`):** Named button, axis and vector2 actions with rebindable, saveable bindings to keys, mouse, gamepads and XR controllers, stackable action sets, and plain-data per-tick snapshots that a network, replay or AI can fill too.
- **Record and replay (`input_record.h`):** Exact tick-by-tick playback of all input, saved to a file.
- **Separate input states:** Independent, per-thread input states for servers, simulations and tests, fed from code.
- **Keymaps (`keymap.h`):** Stackable keymaps with modifier support and suspend/resume behavior.
- **Mouse:** Button state polling, current and previous cursor position, smooth and horizontal scrolling, and cursor lock with relative motion for mouse look (Linux, Windows, macOS, web).
- **Input methods:** Chinese, Japanese and others on Linux (Wayland and X11) and Windows, with the text being composed shown at the caret and the suggestions next to it.
- **Android typing:** On-screen keyboard (also the Quest's, for panels in the world) with swipe typing, suggestions and any language, real keyboards, and how much of the window the keyboard covers.
- **Multi-touch:** Up to 10 tracked touch points with previous positions and events on Android, web, Windows, Wayland and X11. The first finger also acts as the mouse.
- **File drops (`platform_file_drop.h`):** Files dragged from a file manager onto the window, on Wayland, X11, Windows, macOS and web. Files and text dragged out into other programs, on Wayland, X11 and Windows, with an answer whether they took a copy (`platform_drag_out.h`).
- **Gestures (`input_gesture.h`):** Taps and double taps with any number of fingers, long press, press and drag, pan, pinch, turn and glide speed, separately for each view. Also pinches and turns on a touchpad (Wayland, X11, web, Windows, macOS), on web over HTML panels too, where they never zoom the page.
- **Pen / stylus:** Coalesced sample buffer (`INPUT_PEN_SAMPLE`) recording pressure, tilt, eraser state, and timestamps — populated via Web Pointer Events `getCoalescedEvents()` on web, `AMotionEvent` stylus history on Android and tablet-v2 on Linux Wayland, XInput 2 on X11 and pointer messages on Windows (all four with hover, side buttons and palm rejection), with a mouse fallback on macOS.
- **Vibration:** Short ticks that answer touches, and longer vibration with strength for games, on Android and in its browsers. The UI answers long presses, picking up, dropping, and each step of a slider or number with it, and it can be switched off.
- **Gamepads:** Up to four on Linux (evdev), Windows (XInput, and raw input for PlayStation and others), Android and web (Gamepad API), with hotplug, buttons named by position, sticks, triggers and rumble.
- **OpenXR input:** Head pose and per-hand controller state (grip and aim pose, thumbstick, trigger, grip, buttons). Bindings for Touch, Index, Vive and Windows Mixed Reality controllers, and the generic one. Tracked hands, with 26 joints, aim and pinches, also use UI panels, on both sides or next to one controller, and scroll by pinching and moving.

---

## 5. Core, Memory & Concurrency

- **Memory management (`ymemory.h`, `engine/src/memory/`):**
  - Heap that starts small and grows, or stays in a fixed block. Allocating and freeing take constant time (TLSF). Sizes are set in `APPLICATION_CONFIG.memory`, including `single_threaded` (and compile-time `-DYMEMORY_NO_THREADS` / `YPLATFORM_NONE`) for lockless, zero-mutex, zero-`malloc` use on small devices.
  - Lock mode (`memory_system_lock` / `yheap_lock`) refuses allocations/reallocations with rate-limited logging outside the lock while allowing frees; optional per-tag byte caps (`ymemory_set_tag_budget`).
  - Small blocks up to 256 bytes come from 4 KiB pages inside 64 KiB TLSF slabs (`small_blocks`), with per-thread caches and lock-free cross-thread freeing (disabled automatically in single-threaded / no-threads mode or when `max_size < 1 MiB`).
  - A tag for each block, with use and peak in numbers; blocks freed twice are reported, and `ymemory_check()` finds writes past the end of a block.
  - Debug diagnostics (`_DEBUG` / `-DYMEMORY_DEBUG=1`, off in Release and on `YPLATFORM_NONE`): inline headers record `file:line`, size, tag, and `alloc_seq` with 8-byte front/rear guard bytes checked on `yfree`, `yreallocate*`, and `ymemory_check()` (always logging outside locks); `file:line` propagates through `allocator.h`, `darray`, `ystring`, and `YHEAP`. Freed clean blocks are poisoned with `0xDD` and held in a bounded quarantine (64 slots, ≤ 4 KiB each, ≤ 64 KiB total) to detect use-after-free. `ymemory_checkpoint_begin/diff/end` supports scoped leak checks, and unfreed allocations are reported (summary, per-tag totals, and capped list of up to 32 entries) on `memory_system_shutdown` and `yheap_destroy`.
  - Per-tag history ring buffer (`ymemory_history_record`, 120 snapshots, zero heap allocations, 0 bytes on `YPLATFORM_NONE`) and toggleable **F9** memory-per-tag debug overlay (`editor_memory_overlay.c`) compatible with both `ywmaa_ui` and `imgui_ui` (and no-op with `-Dui=none`), with Checkpoint/Reset CP, Flush Q (Debug), and GPU VRAM budget reporting (`VK_EXT_memory_budget` on Vulkan with tag fallback). Console commands: `mem_check`, `mem_leaks`, `mem_budget <tag> <size>`, and `mem_overlay`.
  - Allocators: `tlsf`, `small_blocks`, `yheap` (named memory areas / independent fixed, multi-bank, or growable TLSF heaps with static registry and Debug guards/leaks), `allocator` (lightweight handle interface wrapping heap, linear arenas, scratch arenas, or `YHEAP` with Debug `file:line` forwarding), `linear_allocator` (alignment, peak tracking, rewind markers, growable chunk chaining, in-place top resize), `scratch_arena` (thread-local conflict-avoiding growable scratch arenas with inline spinlock init and thread-exit cleanup), `pool_allocator` (paged fixed-size objects with 32-bit generational handles), and `freelist`. `ui_memory` uses TLSF for caller-provided blocks.
  - Zero steady-state per-frame heap allocations in the testbed, and right-sized system/frame arenas (**42.75 MiB** total reserved vs 160 MiB previously).
  - `zig build test-memory` (Release and Debug × 64-bit, `-Dmalloc`, `-DYMEMORY_NO_THREADS`, 32-bit musl), `zig build memory-library` (builds cleanly for Cortex-M7 and RISC-V 32), and `zig build memory-benchmark`. Plan: [roadmap-memory.md](roadmap-memory.md). Finished steps and numbers: [memory-history.md](memory-history.md).
- **Data structures (`engine/src/data_structures/`):** `darray` (optional `ALLOCATOR`, 16-byte-aligned header, single-zero create, in-place growth), `hashtable`, `ring_queue`, `rope`, and `stack`.
- **Worlds (`scene/yworld.h`, `scene/yworld_jobs.h`):** Entities made of components, for games and simulations. Any number of worlds at once, each with its own memory, without global state.
  - Entities with the same components are packed in 16 KiB chunks, one array per component, aligned for SIMD. Going through 100,000 of them takes about 0.1 ms on one thread, and `yworld_query_parallel` runs matching chunks across `job_system` v2 workers with optional `reads[]`/`writes[]` checks, staged sparse tags, and per-worker command buffers merged deterministically in canonical `(chunk_index, local_seq)` order (bit-identical 1-thread vs. N-thread results, inline fallback when single-threaded or `-DYMEMORY_NO_THREADS`).
  - Queries by the components entities must and must not have. Tags that change often (`COMP_FLAG_SPARSE_TAG`) are bits: setting one moves nothing.
  - Handles of removed entities never reach new ones. Changes made in a query wait until it ends, or for `yworld_flush`, and are applied in order. No allocations once a world runs steadily.
  - Component types are known by name, the same in every run and after a library was reloaded.
  - Deterministic fixed-timestep runner (`YFIXED_STEPPER`) and parallel multi-world batch stepper (`yworld_step_batch`) for headless RTS/AI/robotics workloads.
  - **Scene trees (`scene/scene_tree.h`):** A world whose entities have parents and are drawn, so a scene can be put into another one. Children move with their parents and are removed with them. Only what changed costs time: with 100,000 entities in groups of 10, 0.3 ms if 1% of them move, and parallel `scene_tree_update` updates flat chunks and disjoint minimal dirty root subtrees in parallel (8+ workers: 4.18 ms → 0.42 ms headless with all 100k moving) while keeping `RENDER_SCENE` sync serialized.
  - **Properties (`core/yreflect.h`):** A component can have a table of its fields with names, types, defaults and limits, written with C macros. Fields are read, written, compared and reset by name (`yworld_property_set`), and the scene tree notices. When a library is reloaded with other fields, all entities keep their values, also of renamed fields. For any struct, with enums, flags, texts, lists and structs in structs.
  - Components for meshes, point lights, the sun, the sky, cameras and names (`scene/builtin_components.h`). Without a GPU, such as on a server, nothing is drawn and the rest works the same.
  - **Scene files (`scene/scene_file.h`, `.y_scene`):** Any entity with everything below it is saved as readable text and loaded into any tree. Unchanged scenes give the same bytes, and IDs and numbers stay, so diffs are small. What isn't understood, such as the components of a missing plugin, is kept.
  - **Scenes in scenes (`scene/scene_inherit.h`):** A scene can be made of other scenes and models, or be another scene with changes, over any number of levels. Its file has only what is different, so a change to an enemy reaches every level. Changed values can be shown and reverted one by one. A file is read once, and each further copy of a small scene takes 1.5 µs.
  - **Undo and redo (`core/yundo.h`, `scene/scene_undo.h`):** For everything in a scene: changed values, components, parents, new and removed entities, and reverted changes, for one or many entities at once. A drag is one step. What was removed comes back with everything below it and the same IDs, so saving gives the same bytes as before. The oldest steps go at a limit of memory, and a program can ask if anything is unsaved. The journal knows nothing about scenes, so apps can use it for their own data.
  - Plan: [roadmap-scenes.md](roadmap-scenes.md). Finished steps and numbers: [scenes-history.md](scenes-history.md).
- **Event system (`event.h`):** Publish/subscribe engine event bus.
- **Logging (`logger.h`):** Multi-level logging with console consumers and file output.
- **Console & variables:** Interactive command console (`console.h`), runtime variables (`yvar.h`), and a debug console UI rebuilt on the new UI system.
- **Layer stack (`layers_system.h`):** Ordered application/overlay layers.
- **Concurrency:** Zero-alloc work-stealing `job_system` v2 (`systems/job_system.h`), Bevy-style parallel frame schedule DAG (`core/plugin_schedule.h`), cross-platform OS park/unpark (`core/ythread_park.h`: Linux/Android futex, Windows `WaitOnAddress`, macOS/POSIX condvar), threads with clean join (`ythread.h`), and mutexes (`ymutex.h`). Two isolated pools (**Frame-Compute** Chase-Lev work-stealing with 64-byte inline job descriptors vs. lower-priority **Background/I/O** pool for blocking asset/disk jobs), 4-byte stack-safe atomic `YJOB_COUNTER` with wait-while-helping, `job_parallel_for`, per-job `owner_tag` + `job_system_quiesce(owner_tag)`, legacy `job_create*`/`job_system_submit` compatibility, and inline single-threaded fallback (`-DYMEMORY_NO_THREADS`, `YPLATFORM_NONE`, Web without `SharedArrayBuffer`). The declarative frame schedule (`STAGE_INPUT` → `STAGE_RENDER_EXTRACT`) compiles `COMPONENT_ID`/`yname` `reads[]`/`writes[]` conflicts and `before`/`after` tags into transitively reduced per-stage DAGs with cycle detection, `MAIN_THREAD_ONLY`/`EXCLUSIVE_WORLD` flags, `owner_tag` hot-reload removal, zero steady-state heap allocations, deterministic `YWORLD` stage-barrier command merging, and Debug undeclared-access checks. Plan: [roadmap-threading.md](roadmap-threading.md). Finished steps and numbers: [threading-history.md](threading-history.md).
- **Utilities & math (`engine/src/core/`, `engine/src/math/`):** UUIDs, unique identifiers, clocks, frame metrics, string utilities, assertions, filesystem I/O (`io/filesystem.h`), vectors/matrices/quaternions (`ymath.h`), transforms, geometry utilities, frustum, and camera math.

### Audio

- **Mixer (`audio/yaudio.h`):** 64 voices at once (up to 4,096 if asked for), mixed on the audio thread, which never allocates, locks, logs or reads files. Voices start, stop, and change volume, side and pitch without clicks, through handles that can't reach a voice that has ended. Buses and effects are planned in [roadmap-audio.md](roadmap-audio.md).
- **Sounds and music (`audio/yaudio_clip.h`):** WAV, FLAC, MP3 and OGG Vorbis files, loaded by background jobs. Short ones are decoded into memory once for any number of voices, long ones are decoded while they play, also while the program is minimized. Loops without a gap, pitch, jumping to another place without a click, and any sample rate. A voice can be started before its file is loaded. The memory each clip takes is known exactly. Console: `audio_play res://music.ogg`, `audio_stop`.
- **Output on every platform:** PulseAudio (PipeWire too), ALSA, WASAPI, Core Audio, AAudio, OpenSL ES and Web Audio, through [miniaudio](https://miniaud.io). It is opened when something is first played. The console command `audio_tone 440 2` plays a tone.
- **Without a device:** `yaudio_render_frames` mixes into memory, the same way on each run. `-Daudio=none` builds only that, without miniaudio.
- `zig build test-audio` needs no device. `zig build audio-tone` plays three tones without a window.

### Physics

- **3D physics (`yphysics.h`, library `physics_jolt`):** [Jolt Physics](https://github.com/jrouwe/JoltPhysics) 5.7.0 behind a plain C interface, for now with boxes and spheres that are static, kinematic or dynamic. Up to 1,024 independent worlds, with handles that go stale safely. Steps run on the engine's jobs or on one thread, with the same result bit for bit, and take their memory from the engine's heap. `-Dphysics=none` leaves it out. Not yet part of scenes; next steps in [roadmap-physics.md](roadmap-physics.md).

---

## 6. Resources & Asset Pipeline

- **Loader-per-type `resource_system` (`engine/src/resources/loaders/`):**
  - Text (`text_loader`) and binary (`binary_loader`).
  - Images (`image_loader`, powered by `stb_image`).
  - Materials (`material_loader`, `.y_material` in the `ytext` format).
  - Shaders (`shader_loader`, `.shadercfg`).
  - Meshes (`mesh_loader`, OBJ and glTF via `cgltf` imported to `.y_mesh`, with skeletons and animations from glTF).
  - System/TrueType fonts (`system_font_loader`, powered by `stb_truetype`).
- **Paths with mounts (`io/vfs.h`):** `res://` (the program's assets), `engine://` (the engine's, read only), `cache://` and `user://` (settings and saved games in the user's own folder), and more from plugins. A path can't leave its mount. Files missing in `res://` come from `engine://`.
- **Asset IDs and names:** `ASSET_ID` (`core/uuid.h`), a UUID in 16 bytes that stays when a file is renamed, and `yname` (`core/yname.h`), a text as a number for fast comparing.
- **Text format (`core/ytext.h`):** sections, lists, tables and references to other assets. The same data is always written as the same bytes, for small git diffs.
- **`.import` files and asset registry (`assets/asset_import.h`, `assets/asset_registry.h`):** every file and every part of a model (meshes, materials, textures, skeletons, animations) has a lasting ID. The registry finds them by ID or path, knows what uses them, and reports IDs that are used twice. `zig build assets` gives new files their ID; Android and web builds contain a ready index. Loaders still find files by name.
- **Managed resource systems (`engine/src/systems/`):** Reference-counted `texture_system` (with async texture loading via the job system), `material_system`, `geometry_system`, `shader_system`, `light_system`, `camera_system`, `render_view_system`, and `ui_host_system`.
- **Compressed textures (`texture_compress.h`, `texture_file.h`):** materials use BC7 on PCs and ASTC on phones and headsets, a quarter of the memory. Our own encoder compresses images at import and keeps the results in `.ywmaa/cache/`; Android apps ship them ready.

---

## 7. Testbed & Testing

- **Unit test suite (`test/`, `zig build test`):** Built-in C test runner with **537 passing tests** (1 skipped), 164 of the UI's run a second time without the engine, standalone parallel animation tests (`zig build test-animation`, threaded + `-DYMEMORY_NO_THREADS`, `ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`: **4/4** on all 4 targets, ThreadSanitizer **4/4** with 0 data races), standalone parallel schedule DAG tests (`zig build test-schedule`, threaded + `-DYMEMORY_NO_THREADS`, `ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`: **10/10** on all 4 targets, ThreadSanitizer **10/10** with 0 data races), standalone job system tests (`zig build test-jobs`, threaded + `-DYMEMORY_NO_THREADS`, `ReleaseSafe` + `Debug` `YMEMORY_DEBUG=1`: **10/10, 10/10, 6/6, 6/6**), standalone audio tests (`zig build test-audio`, `ReleaseSafe` + `Debug`, without and with worker threads: **13/13**, ThreadSanitizer **13/13** with 0 data races), plus the tests of worlds without the engine (`zig build test-scene`, 64-bit, `-DYMEMORY_NO_THREADS`, and 32-bit musl, with and without the heap's checks: **76/76** on all 6 targets, and ThreadSanitizer (before scene files) **52/52** with 0 data races) and standalone memory tests (`zig build test-memory`, Release & Debug: 64-bit **25/25**, `-Dmalloc` **22/22**, `-DYMEMORY_NO_THREADS` **23/23**, 32-bit musl **25/25**), covering memory (`tlsf`, `small_blocks`, `yheap`, `freelist`, `linear_allocator`, `scratch_arena`, `allocator`, `pool_allocator`, `darray`, renderer arena, 32 KiB fixed block, fail-after-N, lock mode, per-tag budgets, lockless zero-alloc, Debug leak tracking and wrapper `file:line` propagation, leak checkpoints, front/rear guard byte overwrite detection on small/large/aligned blocks and `YHEAP`, `0xDD` UAF poisoning with bounded quarantine, and history ring buffer), `job_system` v2 (zero-alloc 10k fork-join + `job_parallel_for`, nested `YJOB_COUNTER` wait-while-helping with 1 worker, 25k work-stealing/overflow stress, Background/I/O pool isolation, scoped `owner_tag` `job_system_quiesce`, idle wakeup latency & zero idle spin, legacy API compatibility, runtime & compile-time single-threaded fallback), `plugin_schedule` parallel DAG (stages/ordering/validation, conflict DAG/transitive reduction/true concurrency/exclusion, `MAIN_THREAD_ONLY` 1-worker no-deadlock, cycle detection & recovery, 1-vs-2-vs-4 determinism with staged spawns & `yworld_query_parallel`, `owner_tag` hot-reload partial rebuild, zero steady-state allocs, Debug undeclared component/resource checks, fallbacks, 24-system concurrency stress), parallel `YWORLD` & `scene_tree_update` (1-vs-2-vs-4 bit-exact determinism, zero steady-state allocs, multi-world `yworld_step_batch` + external threads, access/safety/placeholder guards, fixed stepper, single-threaded fallback), data structures (`hashtable`), UI layout, UI text layout, UI text editing, UI widgets, menus and docking, color picker math/hex, node graph/docking, HTML backend diffing/commands, declarative Render Graph compilation/barriers/aliasing/TTL, directional shadow map math/texel snapping/culling, `RENDER_SCENE` handles/recipes, GPU-driven struct alignment/Hi-Z/culling, object list revisions, skeletal animation and parallel CPU batching (unit/edge cases, 1-vs-2-vs-4-vs-8 bit-exact determinism, zero steady-state allocs on stack & `scratch_arena` paths, TSan contention stress, 100-char CPU scaling benchmark) and skinning, the text format, property tables, asset IDs and registry, materials and model import, and the shader preprocessor.
- **Picture tests (`test/pictures/`, `zig build pictures`):** Compare what all render modes show with each other and with saved pictures, on Vulkan, WebGPU and in both eyes of a simulated headset, also right after something changed.
- **UI picture tests (`test/ui_pictures/`, `zig build ui-pictures`, also part of `zig build test`):** Draw 34 screens of the UI without a GPU and compare them with saved pictures. A changed colour or corner fails, with a picture of what differs.
- **Testbed application (`testbed_lib/`):**
  - 3D Sponza scene with cubemap skybox, interactive camera, a 1,000,000-cube GPU-driven stress scene (`--cubes=<N>`), and a scene of animated characters (`--characters=<N>`, `--character-model=<name>`).
  - Live **Settings → Graphics** controls (backend switcher, GPU power preference, rebuild/stress buttons, PBR/IBL/Bloom/ACES/shadow cascades/sun rotation, culling mode (Automatic, CPU, GPU, GPU + Hi-Z), Bindless MDI, cube stress selector).
  - On-screen touch controls (`game_touch_controls.c`) and XR controls (`game_xr_controls.c`).
  - Rebuilt Debug Console (`debug_console.c`) using the new UI system.
  - Tabbed UI widget showcase (`game_ui.c`), with the Graphics settings shown in both UIs from the same `gui_*` code.
  - Window with the newer widgets (`game_widgets.c`): controls, windows, menus, lists.
  - Editor Mock-Up (`game_editor_mockup.c`) with a menu bar and panes that can be rearranged by dragging: a 1,000-layer list, a sortable table of 2,000 assets, curve editor, paint canvas with Color Picker Window, and 200-node Blender-style shader graph.
- **Editor (`editor_lib/`, `zig build editor`), a beginning:** a program of its own that makes and opens projects (`project.yproj`), with a menu bar, panes that can be docked, a layout saved per project, and a console with search and commands. It draws only when something changes. `-Deditor=true` builds it into the testbed (**F7**). It can't edit scenes yet. More: [editor-history.md](editor-history.md).
- **Cross-platform verification:** Runtime-verified on Linux (Vulkan 1.3, Vulkan legacy 1.1/1.2 fallback, WebGPU native), Web (WebGPU + HTML DOM via Chromium/Brave), and Android (`Mali-G610 MC4`, Vulkan 1.3 + WebGPU, including 100k & 1M-cube Hi-Z benchmarks).

---

## Known Limits & Planned Next

- **UI panels in the world:** Transparent objects in front of a panel are drawn behind it, and rays go through walls. Tried on a Quest 3S.
- **Native pen / tablet backends:** Coalesced pen sample buffering is implemented on web, Android, Linux and Windows; macOS tablet events are on the input roadmap.
- **GPU stencil clipping:** Arbitrary non-rectangular clipping via stencil buffer is deferred.
- **Upcoming rendering features:** See [Renderer Roadmap](roadmap-renderer.md) for FXAA/TAA, and dynamic/on-demand geometry buffers.
- **X11 clipboard INCR:** Very large pastes using the X11 `INCR` protocol are not yet handled.
- **Skeletal animation:** No morph targets, one skeleton per file, and hidden characters stand still.
- **Unverified runtime targets:** Linux, Web, Android (Vulkan 1.3 + WebGPU) and the Quest 3S are runtime-verified; animated characters haven't run on the Quest yet. Windows and macOS await verification (the Windows build works).
