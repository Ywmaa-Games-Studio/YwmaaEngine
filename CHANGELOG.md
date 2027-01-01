# Changelog

All notable changes to Ywmaa Engine are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html). See [docs/versioning.md](docs/versioning.md) for the versioning policy, ABI version table, and release process.

## [Unreleased]

### Added
- Graphs of scripts and animations: reroutes (dots on a wire that lead it around nodes), zoom from 5% to 231%, and a question before all nodes are arranged.
- Script Code: the shortcuts of Godot's script editor, and a bar to find, replace, rename, and go to a line or a function.
- `ui_text_keys_filter()`: a program can use keys before a text area does.

### Changed
- Both graphs and the code match Unreal, Godot and Blender more closely in the themes named after them, with new icons.

### Fixed
- Script Code: the completion list can be used with the keyboard.

## [0.1.0] - 2026-12-29

Initial versioned baseline of Ywmaa Engine.

### Added
- **Engine Versioning**:
  - Single source of truth in `build.zig.zon` (`0.1.0`), generating `yversion_build.h` at build time for `engine/src/core/version.h`.
  - Deterministic Android `asset_manifest.txt` header (`<version>+<blake3>`) replacing per-second build timestamps.
  - Runtime version API (`yengine_version()`, `yengine_version_string()`, `YVERSION_PACK`, `YVERSION_AT_LEAST`, strict SemVer 2.0 `ysemver_parse`/`format`/`compare`, and `yengine_version_check_compat`/`project`) exposed through `engine/src/ywmaa.h` and `sdk/zig/ywmaa.zig`.
  - Vulkan `VkApplicationInfo.engineVersion` and OpenXR `XrApplicationInfo.engineVersion` populated from `yengine_version()`.
  - `engine_version` recorded in `project.yproj` on creation, compatibility logging on load, and `project_migrate_to_current_engine()`.
  - Editor version display in window title, start screen, Project pane (with upgrade/update button), Help -> About Ywmaa Engine modal (with clipboard copy), and project version mismatch modal.
  - `--version` / `-V` flags on `ywmaa`, `testbed`, and export template executables, plus engine version logging in `template/src/runner.c` and generator meta tag patching in Web exports.
  - Release guide in `docs/versioning.md` and drift-guard unit tests in `test/src/core/version_tests.c`.
- **Core Engine & Platform**: Multi-platform support (Linux, Windows, Web/Emscripten, Android, Meta Quest/OpenXR), custom memory allocator with arenas and debug tracking, job system v2, deterministic threading mode, and canonical `.ytext` / `.ypak` formats.
- **Rendering**: Dual Vulkan and WebGPU renderers with runtime backend swap, GPU-driven rendering, bindless MDI, shadows, IBL, ambient occlusion, and shader cache/preprocessor.
- **ECS, Scenes & Assets**: Archetype `YWORLD`, scene hierarchy & inheritance, undo/redo journal, asset registry, dependency graph, cooking pipeline, and level memory manifests.
- **Physics**: Jolt physics backend with deterministic mode, binary snapshot/restore, and character controllers.
- **Audio**: Lock-free `YAUDIO_GRAPH` DSP node graph and named mixer buses (miniaudio and headless backends).
- **Networking**: Platform sockets, `NET_TRANSPORT` vtable, deterministic simulator, reliable-UDP with Monocypher AEAD, TLS/HTTP/WS protocols, WebRTC DataChannel bridge, and headless dedicated server replication.
- **Scripting**: `SCRIPT_BACKEND` ABI, `yhost_*` handle-based API, native C/Zig backend, `ywmaa.h` umbrella header, and first-party Zig SDK (`sdk/zig/ywmaa.zig`).
- **UI & Editor**: Standalone `ywmaa_ui` and optional Dear ImGui plugins, docking editor with scene tabs, inspector, asset browser, profiler, help book, and multi-platform project export pipeline with pure-C APK v2 signing.
