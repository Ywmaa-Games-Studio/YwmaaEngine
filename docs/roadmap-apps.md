# Cross-Platform Apps Roadmap

How YwmaaEngine builds **Telegram / Flutter-class native consumer and productivity apps** from one C/Zig codebase across **Linux, Windows, macOS, Android, iOS, and Web** — zero Chromium/Electron bloat, instant cold start, battery-friendly idle rendering, native text/touch feel, and full OS integration.

**After each finished step:** update this file (remove the finished step, record results in `docs/apps-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## What's already in place

- **Native C/Zig footprint:** Custom arenas/TLSF memory with zero GC pauses and leak-free rebuildable/swappable GPU backends (TDR/surface-loss resilient).
- **Battery-friendly idle rendering:** `engine_idle_rendering_set(true)` skips frames completely when nothing changes.
- **Cross-platform UI (`ywmaa_ui`):** Flexbox/grids, virtualized lists, sortable tables, UTF-8 text editing/selection/clipboard/IME, themes/opacity, shadows/gradients, docking, node graph, color picker, **81-language CLDR i18n + RTL/Arabic shaping**, **AccessKit** (Windows/Linux) + **Web ARIA**, file drops, multi-touch gestures, pen/stylus, haptics, and both GPU (`RENDERED`) and **Web HTML DOM** backends.
- **The system's file dialogs, notifications and tray icon** (`platform_shell.h`) on Linux and Windows, file dialogs also on web and Android, and a file dialog of our own where the system has none.
- **The system's light or dark theme and reduced motion**, followed while the program runs, on Linux and Windows.
- **Sharp at every scale**, such as 125% and 150%, also when it changes while the program runs.
- **Platforms live:** Linux (Wayland/X11), Windows, macOS, Android, Web — plus **Several windows** done on Wayland, X11 and Windows.

## Architecture

```text
2D-Only Lean App Mode (`-Dapp-2d=true`: built on unified RENDER_2D from roadmap-2d.md; zero 3D overhead)
  ├── RENDER_2D + ywmaa_ui (frosted-glass blur, stencil/alpha masks, AA vector paths, custom 2D shaders)
  │     (GPU on native/Android/iOS, HTML DOM on Web, software fallback)
  ├── Spring / Momentum Touch Physics (overscroll bounce, rubber-band, edge swipe-back, bottom sheets)
  ├── Production Text (optional -Dtext-harfbuzz=true: HarfBuzz + FriBidi + color emoji + subpixel/SDF)
  └── Rich Media Seam (optional -Dvideo=true / -Dcamera=true: native HW decoders & cameras → TEXTURE)
        ▼
OS Shell & Platform Integration (`engine/src/platform/`)
  iOS (UIKit + Metal/MoltenVK or WebGPU) · Several Windows (macOS remaining) · Fractional HiDPI
  native file/folder dialogs · system tray & macOS menu bar · OS notifications · drag-out
  system dark/light theme sync · deep links (custom URL schemes) · push hooks (APNs/FCM/Web Push)
        ▼
App Services & Local Data (all opt-in!)
  async HTTPS / WebSockets / TLS (done, roadmap-networking.md); HTTP/2 planned
  OS Keychain / Secret Service / DPAPI / Android Keystore / Web Crypto · encrypted KV store
  optional vendored SQLite (-Dapp-sqlite=true, routed through ymemory)
```

## Constraints

- **Tiny binary, instant cold start, low RAM:** Competing against Electron/Flutter means measuring cold-start ms, idle CPU/GPU (~0%), RSS, and stripped binary size on every milestone.
- **Modular opt-in bloat control:** `-Dapp-2d=true`, `-Dtext-harfbuzz=true`, `-Dvideo=true`, `-Dapp-sqlite=true` let simple apps stay tiny while full messaging/productivity apps opt into everything they need.
- **Accessibility & RTL parity everywhere:** Every new OS shell feature, sheet, or spring animation respects `ui_direction_set(RTL)`, AccessKit/ARIA, reduced-motion preferences, and dynamic font scaling.
- **Crash-safe, battery-first:** Zero busy loops when idle; clean background pause/resume and GPU context recovery on phones and desktop.

## Steps

Each step fits roughly one session.

### 1. 2D-Only Lean App Mode (`-Dapp-2d=true`) & Cold-Start Profile
- **Scope:** Build directly on the unified **`RENDER_2D` Canvas Renderer** ([roadmap-2d.md](roadmap-2d.md) Steps 1–2) with `-Dapp-2d=true` skipping 3D render passes (`shadow`, `skybox`, `world`, `bloom`, `tonemap`, `IBL`), 3D geometry/scene/material pools, and 3D shaders — keeping `ywmaa_ui`, Dual-Kawase frosted-glass backdrop blur, arbitrary GPU stencil/alpha clip masks, AA vector paths, custom 2D shaders, and optional audio/networking. Add a tiny blank-app sample and benchmark cold-start ms, idle CPU/GPU, RSS, and binary size vs. full 3D engine.
- **Files:** `build.zig`, `engine/src/core/engine.c`, `engine/src/renderer/renderer_frontend.c`, `samples/app_minimal/`.
- **Watch out:** Keep `ui_custom_canvas` / `UI_PAINT_LIST` and sharp alpha-blended SDF rendering crisp straight into the sRGB swapchain.
- **Done when:** Minimal 2D app launches cleanly on Linux, Android, and Web with documented cold-start, RSS, idle-CPU (~0%), and binary-size savings.

### 2. Desktop OS Shell Integration, the rest
File dialogs (also our own, where the system has none), notifications, the tray icon, the system's theme with reduced motion, dragging files and text out, and fractional scaling are done on Linux and Windows, file dialogs also on web and Android: see [apps-history.md](apps-history.md).
- **Scope:** behind `engine/src/platform/platform_shell.h`:
  - macOS: `NSOpenPanel`/`NSSavePanel`, notifications, a status item, and the global menu bar. Needs a Mac.
  - Notifications, a tray icon where there is something like it, and the system's theme with reduced motion on web and Android.
- **Files:** `platform_shell.{h,c}`, `shell_linux.c`, `win32_shell.c`, a macOS one, the "System" section of the testbed (`game_system.c`).
- **Watch out:** nothing may stop a frame, or cost anything before it is first used.
- **Done when:** the same works on macOS, and notifications and the theme work on web and Android.

### 3. iOS Platform Backend (`UIKit`)
- **Scope:** Add `engine/src/platform/ios/` implementing `UIKit` lifecycle (foreground/background/memory warnings), multi-touch/gestures/Apple Pencil, safe-area insets (notch/Dynamic Island/home bar), on-screen keyboard + IME height inset, clipboard, CoreHaptics vibration, audio session hooks, and GPU surface (Metal via MoltenVK or WebGPU). Wire `.ipa`/Xcode/simulator target into `build.zig`.
- **Files:** `engine/src/platform/ios/`, `build.zig`.
- **Watch out:** Requires a Mac/Xcode to link and test on simulator/device; keep platform code clean and isolated behind existing `platform.h` APIs.
- **Done when:** Minimal 2D app and UI widget demo run smoothly on iOS simulator/device with working keyboard inset, safe areas, haptics, and touch momentum.

### 4. Spring Physics & Native Mobile UX Polish
- **Scope:** Add a small critically/under-damped spring animator (`ui_spring`) to `ywmaa_ui` powering overscroll bounce, rubber-band pull, momentum velocity handoff, edge swipe-back navigation, adaptive bottom sheets (the simple ones are from step 9), snackbars, and smooth route transitions (respecting OS reduced-motion setting).
- **Files:** `ywmaa_ui/src/ui/{ui_spring,ui_sheet,ui_scroll}.{h,c}`, tests + UI picture tests.
- **Watch out:** Keep springs zero-alloc, wake idle rendering only while a spring is actively settling, and mirror swipe-back gestures properly in RTL!
- **Done when:** Scrolling, overscroll bounce, bottom sheets, and RTL/LTR swipe-back feel responsive at 60/120 Hz on Linux touch, Android, and Web, settling to 0% idle GPU when stopped.

### 5. Production Text (`HarfBuzz` + `FriBidi`, Color Emoji, Subpixel/SDF Polish)
- **Scope:** Add optional `-Dtext-harfbuzz=true` shaping backend behind `ui_text_layout` supporting Indic/Thai/SE-Asian scripts and full UAX #9 bidi alongside the zero-dep built-in Arabic/bidi fallback. Add color emoji atlas support (`COLRv1` / PNG bitmap emoji fallback) and crisp fractional-DPI text rendering (subpixel AA / tuned gamma).
- **Files:** `ywmaa_ui/src/ui/ui_text_harfbuzz.c`, `ui_emoji.{h,c}`, `build.zig`, text layout tests.
- **Watch out:** Default `-Dtext-harfbuzz=false` keeps MCU/64 KiB standalone UI builds untouched with zero extra dependencies.
- **Done when:** Complex multilingual chat text (English + Arabic + Hindi + Japanese + color emoji) wraps, selects, edits, and copies identically across GPU and HTML backends.

### 6. Hardware Video Playback & Camera Capture
- **Scope:** Define thin pure-C media seams (`yvideo.h`, `ycamera.h`) wrapping platform native hardware decoders and cameras (Linux VA-API/V4L2/PipeWire, Windows Media Foundation, macOS/iOS AVFoundation, Android MediaCodec/Camera2, Web `<video>`/`getUserMedia`) streaming NV12/RGBA frames zero-copy (where supported) into UI `TEXTURE`s synchronized with `YAUDIO`.
- **Files:** `engine/src/media/{yvideo,ycamera}.{h,c}`, platform backends, opt-in `-Dvideo=true` / `-Dcamera=true`.
- **Watch out:** Handle audio/video drift, seek flushes, camera permissions, and background pause cleanly.
- **Done when:** A sample media viewer plays an H.264/VP9 MP4 smoothly at 60 FPS with audio sync and previews live camera frames inside a rounded `ywmaa_ui` box.

### 7. Encrypted Local Storage, OS Keychain & Embedded DB
- **Scope:** Add `platform_keystore.h` wrapping OS secret stores (Linux Secret Service, Win32 DPAPI/CredMan, Apple Keychain, Android Keystore, Web Crypto), an encrypted local KV store for app preferences/tokens, and optional vendored **SQLite** (`-Dapp-sqlite=true`, routed through `ymemory` with FTS5 enabled for fast message/document search).
- **Files:** `engine/src/platform/platform_keystore.h`, `engine/src/storage/{ykv,ysqlite}.{h,c}`, `build.zig`, tests.
- **Watch out:** Never store plaintext tokens in `ytext` config files or `.ywmaa/local.cfg`; verify encrypted KV fails cleanly on tampered bytes.
- **Done when:** Credentials persist securely across restarts via OS Keychain and SQLite queries/FTS5 pass cleanly with `YMEMORY_DEBUG=1` leak checks.

### 8. Deep Links, Push Notifications & Reference App Template
- **Scope:** Add custom URL scheme / deep-link routing (`myapp://...`), push notification hooks (APNs, FCM, Web Push), background fetch/sync lifecycle hooks, and a small reference **Chat/Notes cross-platform app template** showcasing 2D mode, adaptive UI (step 9), springs, encrypted storage, HTTPS/WebSocket sync ([roadmap-networking.md](roadmap-networking.md)), notifications, RTL/i18n, and idle battery stats.
- **Files:** `engine/src/platform/platform_app_services.h`, `samples/app_chat_template/`.
- **Done when:** Reference app builds cleanly across Linux, Android, and Web with documented binary size, cold start, idle GPU/CPU, and memory footprint.

### 9. Adaptive UI: One UI for Phones, Tablets and Desktops
Before step 4, whose sheets and transitions build on it, and before step 15 of the [editor](roadmap-editor.md) (step 14 Compact/Touch is done). Needs none of the other steps.
- **Scope:** three things that a program chooses apart from each other:
  - **Look:** colors and corners, as now in `UI_THEME`.
  - **Density:** Compact for a mouse, Touch for fingers. **Done** (2026-12-27): `ui_theme_density_set`, see [UISystem.md](UISystem.md#density-compact-and-touch) and [apps-history.md](apps-history.md#density-compact-and-touch-2026-12-27).
  - **Arrangement**, the rest of this step: narrow, medium or wide, by the room there is. On top of that a bar for navigation (at the bottom when narrow, at the side when wide), a list with details (one after the other, or beside each other), and a simple sheet.
- **Files:** `ywmaa_ui/src/ui/{ui_adaptive,ui_sheet}.{h,c}`, `ui_types.h`, `ui_widgets.c`, a window in the testbed, tests and picture tests.
- **Watch out:** width counts for a window, a panel or a box, not for the screen: with [several windows](roadmap-engine.md#several-windows), panels in the world and docked panes, one program has different ones at once. A narrow window on a PC stays Compact, and a tablet is wide but Touch. When the arrangement changes, focus, scrolling and text that is being typed stay. Right-to-left, HTML panels, and the size of the library for microcontrollers.
- **Also helps:** hands and rays in XR, which need large targets; settings and menus of games on phones and PCs; the node graph of [visual scripts](roadmap-scripting.md) on a phone; the app template of step 8.
- **Done when:** one small sample with navigation, list and details works at 360, 800 and 1,600 units in both densities, on the GPU and in HTML. Programs that choose nothing look as before.

### Steps 10 to 15: Creative Apps
What [My Touch](https://github.com/ywmaa/My-Touch) needs, a paint and photo app made with Godot that is to be ported (about 47,000 lines), besides the 2D renderer with its [paint surfaces](roadmap-2d.md) (steps 1, 2, 4 and 9 there; step 5 for its light layers) and a timeline ([animation](roadmap-animation.md) step 1 is done, step 7 remains). Most of it helps other apps too. Steps 10 to 14 don't need each other. **Order:** 10 and 11, then 15, which decides about the port, then the rest.

### 10. Files That Stay in the Browser
- **Scope:** `user://` and `cache://` stay on the web when the page closes; now they are [gone](assets-history.md#L14). In the browser's own storage for files (OPFS), with IndexedDB where that is missing. An event when a file is really saved, how much room there is, and asking the browser not to clear it.
- **Files:** `engine/src/platform/web/`, `engine/src/io/{filesystem,vfs}.c`, tests.
- **Watch out:** the page can be closed at any moment, so a half-written file must never replace a good one. Two tabs with the same program. Private windows, where nothing stays. The main thread can't wait. Starting must not wait for large files.
- **Done when:** a file of 100 MB and 1,000 small ones are there after closing and opening the page in Chromium and Firefox, and a page that is closed while saving still has the old version.

### 11. Pictures as Files and in the Clipboard
- **Scope:**
  - Writing compressed PNG, JPEG and WebP, to a file or to memory, on any thread. Now there is only `image_png_write`, without compression.
  - Reading WebP.
  - Pictures in the clipboard, in both directions, with transparency. Now it takes only text.
  - Reading and writing ZIP files, to pack a project into one file (pure-C `yzip_*` helpers already exist in `engine/src/tools/apk_sign.{h,c}` and can be shared or moved to `engine/src/io/zip.{h,c}`).
- **Files:** `engine/src/resources/{image_png,image_encode,image_decode}.{h,c}`, `engine/src/io/zip.{h,c}`, `platform_clipboard.h` and each platform, `build.zig`, tests.
- **Watch out:** each format can be left out of a build, and small programs must not grow. In browsers, their own encoders cost no download. Files from others can be broken on purpose: check all sizes, and names in ZIP files that lead out of the folder.
- **Done when:** pictures with and without transparency come back exactly from PNG and lossless WebP, other programs open all files, and a picture is copied to and from another program on Linux (X11 and Wayland), Windows, web and Android.

### 12. Sharing, Video Files and What Else the System Has
- **Scope:**
  - Android and web: the system's share dialog for files. Android: saving to the gallery.
  - Pictures to video: MP4 with the encoder of the system (MediaCodec, Media Foundation, WebCodecs), or with `ffmpeg` where it is installed; GIF and animated WebP with own code everywhere. The other direction of step 6, with the same interface if possible.
  - `platform_process` can also send data to a program, which `ffmpeg` needs. Now it only reads lines.
  - The fonts installed on the system, by name.
  - A color from anywhere on the screen: the desktop portal on Linux, and the ways of Windows and Chromium. Not possible on Android.
- **Files:** `platform_shell.{h,c}` and each platform, `platform_process.{h,c}`, `engine/src/media/yvideo_encode.{h,c}`, `android/src/`, tests.
- **Watch out:** encoding runs on other threads, can be cancelled, and never holds all pictures in memory. H.264 can need licenses, so no encoder of our own.
- **Done when:** 300 pictures become an MP4, a GIF and an animated WebP on Linux, Windows, Android and web, which other programs play with the right length, and a file is shared from the phone and from a browser.

### 13. Commands That Describe Themselves, and AI Agents
- **Scope:** a list of commands with a name, a description, parameters with types and defaults, and results. Menus, shortcuts, scripts, the command line and other programs call the same ones. It writes its own description as JSON and Markdown. On top of it, a server for AI agents (MCP) over standard input and output, and over a local port.
- **Files:** `engine/src/core/ycommand.{h,c}`, `engine/src/net/net_http_server.{h,c}` (networking steps 1 and 3 are done in [networking-history.md](networking-history.md); those cover a server only for WebSocket), tests. `console.h` has commands with untyped parameters: they become part of this, so that there aren't two lists.
- **Watch out:** the server is off by default, only reachable from the same computer, needs a secret, and refuses web pages. What a program lets it do is up to the user. One call can be one undo step.
- **Also helps:** the [editor](roadmap-editor.md) (search for commands, automation, agents) and the functions for [scripts](roadmap-scripting.md).
- **Done when:** the testbed has ten commands that work from its console, the command line, a script file and an MCP client, all from one definition.

### 14. Undo Steps in Files, and the Missing Widgets
- **Scope:**
  - `yundo`: steps can be saved with a project and still work after loading it. As an option, a new change after an undo keeps the old way as a branch, and a list shows all of them.
  - Widgets: a curve, and a color ramp with stops, as `ywmaa_ui` widgets that the editor's panels use too; rulers with guides.
  - `UI_PAINT`: pictures, filled shapes with any corners, and clipping. [UISystem.md](UISystem.md#8-complex-tools-reference-target-my-touch) names the first two, but they aren't built.
- **Files:** `engine/src/core/yundo.{h,c}`, `ywmaa_ui/src/ui/{ui_curve,ui_color_ramp,ui_ruler,ui_paint}.{h,c}`, `web/ui_dom.js`, tests and UI picture tests.
- **Watch out:** a step type decides itself how it is saved, with a version. A type that can't be saved ends the history there, instead of breaking it. The editor doesn't pay for branches it doesn't use.
- **Done when:** a program is closed and opened, and undoes and redoes through two branches; the widgets work with mouse, finger and keyboard, on the GPU and in HTML, right to left too.

### 15. A Small Paint App, to Decide About the Port
After steps 10 and 11 and the paint surfaces.
- **Scope:** `samples/app_paint/`: one canvas with zoom and turning, a few layers, a brush with pressure, an eraser, a fill, undo, and saving as a project and as PNG. Compared with My Touch on the same devices: delay from pen to picture, frame times with a large brush, memory per layer, start, size.
- **Watch out:** no features beyond that; it is there to find what is missing. The web needs WebGPU here, while My Touch runs on WebGL2: note which browsers would be lost.
- **Then:** the owner decides about the port. If yes, it gets its own roadmap, in the project of My Touch. Its commands come first: its example projects are scripts of commands, so the same scripts can run in both apps and their pictures be compared. Old projects are Godot files (`.tres`), so the Godot version should learn to save them in a neutral format.
- **Done when:** it runs on the PC, the phone and in a browser, the numbers are in `apps-history.md`, and the decision is written down.

## Later / Backlog (Post-v1)

- **Files of other paint apps:** opening and saving layers as PSD and OpenRaster.

- **Multi-window pop-outs:** finishes [Several windows](roadmap-engine.md#several-windows) Part 5 on macOS, the only one left.
- **Printing & PDF export:** generate/print clean vector PDFs directly from `UI_PAINT_LIST`.
- **In-app purchases & store billing hooks** (App Store, Google Play).
- **Embedded WebView escape hatch:** strictly optional system WebView slot for apps that must embed third-party web pages/OAuth flows.
- **Desktop auto-updater:** signed delta updates over `net_http` ([roadmap-networking.md](roadmap-networking.md)).

## Decisions

- **Full Telegram/Flutter-class app track** (owner, 2026-12-25): 2D-only lean app mode (`-Dapp-2d=true`), desktop OS shell integration, iOS `UIKit` backend, spring touch physics, optional `HarfBuzz`/`FriBidi` + color emoji, native HW video/camera, OS Keychain + encrypted KV + optional SQLite, deep links, and push hooks.
- **Plan what a port of [My Touch](https://github.com/ywmaa/My-Touch) needs** (owner, 2026-12-27): steps 10 to 15, and paint surfaces in the [2D renderer](roadmap-2d.md). Whether it is ported is decided after step 15.
- **Opt-in dependencies keep minimal apps tiny** (owner, 2026-12-25): core zero-dep `ywmaa_ui` stays default for lean apps and MCUs; HarfBuzz, video, camera, and SQLite are strictly opt-in flags.
