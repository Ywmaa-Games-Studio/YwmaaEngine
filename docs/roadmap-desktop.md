# Desktop Environment Roadmap (Flat and VR/AR)

How YwmaaEngine could become a **desktop environment on Linux** that shows normal programs, such as a browser or a terminal, on monitors, in VR and in AR. One program does all three, and switching between them keeps everything open.

**Status:** a direction for later. Nothing is started, and no other roadmap waits for it. Steps 1 to 5 already give something useful without replacing anyone's desktop: normal programs in windows inside VR.

**After each finished step:** update this file (remove the finished step, record results in `docs/desktop-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## What's already in place

- **VR:** OpenXR with controllers and tracked hands, UI panels in the world (`ui_world_panel.h`), and quad layers that the headset shows itself, for sharp text (up to 32 layers in a frame, or fewer if the runtime allows fewer).
- **For the shell:** docking, themes, virtual lists, rich text, typing in any language, and frames only when something changes.
- **Several windows** with input of their own, on Wayland and X11.
- **As a Wayland client:** fractional scales, pens, touchpad gestures, input methods, drag and drop. The desktop needs the other side of the same protocols.

**Missing:** the engine is only a client. It can't take in windows of other programs, and Vulkan here can't use images that another program made. XR takes the first blend mode that the runtime names, usually opaque, so there is no AR.

## Architecture

```text
Programs (Wayland · X11 through Xwayland)
        │ pictures as DMA-BUF or shared memory · input, clipboard, popups
        ▼
Compositor core (no rendering, no XR)
  windows · focus · workspaces · seat · clipboard · frame timing · permissions
        │ the same list of windows for every presenter
        ├── Flat presenter: windows on monitors
        │     nested (a window on another desktop) · session (DRM/KMS + libinput)
        └── XR presenter: windows as panels in the room (OpenXR)
              VR (own surroundings) · AR (the real room, passthrough)
        ▲
Shell, as a process of its own: bar · launcher · notifications · settings
```

## Constraints

- **Optional:** a program of its own in `desktop/`, not a part of the engine library. Games, apps and the editor get no code, dependency or cost from it.
- **Linux and Vulkan only.** WebGPU has no portable way to take in DMA-BUF images.
- **One core, several presenters:** the core doesn't know whether a window is on a monitor or in a room. Neither presenter may keep state that the other one needs.
- **A crash must stay small.** If the compositor ends, most programs end too. The shell, extensions and 3D surroundings made by others therefore run in other processes, and the GPU can be lost and rebuilt without closing windows.
- **A program that hangs stops nobody:** its last picture stays, and no frame waits for it.
- **In VR the headset's pace comes first.** A slow or busy window may update late, but head movement never waits for it.
- **An idle desktop draws nothing** on monitors. A full-screen program is shown without a copy where the hardware can do that.
- **Private by default:** programs can't read other windows, keys or the headset's cameras without being allowed to.

## Steps

Steps 1 to 6 fit roughly one session each. The later ones are larger and are split when they get closer.

### 1. Find Out: wlroots or Our Own Server
- **Scope:** a small program that runs nested, takes in one window of a real program (`foot` or `weston-terminal`) from shared memory, shows it with the engine's renderer and passes keys and mouse to it. Built on wlroots, but only with its protocols and seat, not its renderer.
- **Find out:** whether wlroots' event loop fits into the engine's frame, how its buffers reach our Vulkan device, what it adds in size and packages, and how much changes between its versions.
- **Files:** `desktop/`, `build.zig`, `shell.nix`.
- **Watch out:** wlroots changes its interface between versions, so pin one. Its headers are made for C and some use C++ keywords or `static` array sizes, which can trouble Zig's C import; keep that code in C files.
- **Done when:** typing in the terminal works, and the choice between wlroots and plain `libwayland-server` is written down here with its reasons.

### 2. Pictures From Other Programs Without Copies
- **Scope:** images from DMA-BUF in the Vulkan renderer (`VK_EXT_external_memory_dma_buf`, `VK_EXT_image_drm_format_modifier`), and waiting for the other program's GPU work without stopping the CPU (`linux-drm-syncobj-v1`, or fences from the buffer for older programs). Shared memory stays as the fallback.
- **Shared with:** the running game in a pane of the editor (step 13 in [roadmap-editor.md](roadmap-editor.md)). The renderer gets one interface for "an image from another process", whoever sends it.
- **Files:** `vulkan_renderer/src/renderer/vulkan/`, `renderer_frontend.{h,c}`, tests with a second process.
- **Watch out:** a buffer goes back to the program only after the last frame that shows it, in every presenter. Test NVIDIA as well as Mesa. Video often comes as YCbCr with several planes.
- **Done when:** a program drawing on the GPU at the monitor's rate is shown without a copy on the CPU or validation errors, and the time per window is measured.

### 3. Everyday Windows, Nested
- **Scope:** the core: moving, resizing, closing, popups, focus, several windows, clipboard, drag and drop, cursor shapes, scale per window, touch, and input methods. X11 programs through Xwayland.
- **Files:** `desktop/src/core/`, `desktop/src/present_flat.{h,c}`, tests with small clients that run without a screen.
- **Watch out:** popups have to stay on the screen. The clipboard has to outlive the program that filled it.
- **Done when:** a browser, a terminal, a file manager and an X11 program can be used for an hour inside a nested window.

### 4. The Same Windows in VR
- **Scope:** the XR presenter: each window is a panel that can be grabbed, moved, turned and resized. Rays, hands and pinches become mouse, touch and scrolling. The windows in use get quad layers, the others are drawn into the scene. A real mouse and keyboard keep working, and the pointer goes from window to window.
- **Files:** `desktop/src/present_xr.{h,c}`, `ui_world_panel.{h,c}` or what both can share.
- **Watch out:** quad layers are always in front of the scene and there are only a few. A window needs a curve or a size that keeps text readable: check on the headset, not in the simulator.
- **Done when:** Monado shows three real programs in a room, they can be used with controllers and hands, and text is readable on the Quest 3S.

### 5. Switching Between Monitor and Headset
- **Scope:** putting on the headset moves the windows into the room, taking it off brings them back to where they were. Each presenter remembers its own arrangement. The headset can come and go while the desktop runs.
- **Files:** `desktop/src/core/`, `engine/src/platform/xr/`, `engine.c`.
- **Watch out:** today XR is chosen at the start (`--xr`) and picks the GPU. Here the session starts and ends later, on the device that already holds the windows' images.
- **Done when:** a video plays on through ten changes between both, without a program noticing more than a new size.

### 6. AR: Seeing the Real Room
- **Scope:** passthrough behind the windows. The runtime either blends by alpha (`XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND`) or has `XR_FB_passthrough`; support both and choose by what is there. The scene is drawn with a clear background. After that, windows that stay in their place in the room between sessions (anchors).
- **Files:** `engine/src/platform/xr/platform_xr.{h,c}`, `render_view_*`, `android/AndroidManifest.openxr.xml`.
- **Watch out:** tone mapping, bloom and the sky must keep alpha. Useful for games as well, so it belongs in the engine and can be done **before all other steps**.
- **Done when:** a panel stands in the real room on the Quest 3S, and scenes without passthrough look and cost the same as before.

### 7. A Session of Its Own
- **Scope:** starting from a login screen or a TTY, without another desktop: `DRM/KMS` and `libinput`, several monitors with their own rate and scale, plugging in and out, changing to another TTY, sleep, and screen lock. With wlroots much of this comes from its backends.
- **Headset on a cable:** it is a display of the same GPU, so the compositor lends it to the OpenXR runtime (`wp_drm_lease_device_v1`). Headsets over Wi-Fi don't need this.
- **Shared with:** direct display on small Linux computers (step 6 in [roadmap-embedded.md](roadmap-embedded.md)), as far as step 1 decides against wlroots' backends.
- **Watch out:** the lock screen must stay locked if its process crashes (`ext-session-lock-v1`). Keep a way out to a TTY that always works.
- **Done when:** a whole work day passes in the session on a PC with two monitors, including sleep and unplugging one.

### 8. Shell and Settings
- **Scope:** bar, launcher, notifications, workspaces, window overview, sound, network and Bluetooth, made with `ywmaa_ui` as clients in processes of their own (`wlr-layer-shell`). In VR the same parts are panels near the hand or the wrist.
- **Portals** (`xdg-desktop-portal`): screenshots, sharing the screen through PipeWire, and choosing files, each with a question to the user.
- **Accessibility:** screen reader, magnifier and keys for everything.
- **Done when:** the shell can be killed and comes back without closing a program, and a video call can share one window.

### 9. A Whole Operating System
- **Scope:** an image of an existing Linux distribution, such as NixOS, that starts straight into the desktop, flat or in the headset, with updates that can be undone.
- **Devices:** a PC with a headset, or a headset that allows its own Linux. On a Quest the system can't be replaced: there, this can only be an app that shows windows, perhaps from a PC.
- **Done when:** a clean PC starts from the image into the desktop and finds a headset that is switched on later.

## Later / Backlog

- 3D programs beside each other in one room, each with a volume of its own instead of a flat window
- Room surfaces: windows that snap to a wall or a desk, and real things in front of windows (depth)
- Windows sent from a PC to a standalone headset, each as its own video
- Extra monitors that exist only in the headset
- HDR and colour management, variable refresh rate
- Eye tracking to choose windows, only with the user's consent
- Several people in one room with shared windows

## What others do

| Project | What it is | For us |
| --- | --- | --- |
| [WayVR](https://github.com/wayvr-org/wayvr) (was wlx-overlay-s) | Shows the existing desktop in VR and starts programs in a compositor of its own. OpenXR and OpenVR | Closest to steps 3 and 4. Also works over a running game |
| [Stardust XR](https://wiki.archlinux.org/title/Virtual_reality) | A display server for XR in modules; flat Wayland windows are one of its clients | An example for 3D programs from several processes |
| [Simula](https://simulavr.com/blog/software-overview/) | A VR desktop on Godot and a changed wlroots | Shows that a game engine with wlroots is possible |
| [wxrd](https://www.collabora.com/news-and-blog/news-and-events/wxrd-a-standalone-wayland-compositor-for-xrdesktop.html), from [wxrc](https://git.sr.ht/~sircmpwn/wxrc) | Small wlroots compositors for VR, from about 2021 | Sharing buffers on NVIDIA was a problem then: test early |

None of these is known to offer one session for both a full flat desktop and VR; that would be the reason to build this one. Looked up on 2026-12-27, from their own pages and not by trying them.

## Decisions

**Agreed** (owner, 2026-12-27): this is planned as a direction, with one core for flat and VR, in the order nested, VR, AR, own session.

**Open:**
- **wlroots or our own server:** leaning towards wlroots, which has the protocols, Xwayland, monitors and input. Our own on `libwayland-server` fits the engine more closely but is much more work. Step 1 decides.
- **How the shell looks and works**, and whether windows are tiled or free: before step 8.
- **A name.**
