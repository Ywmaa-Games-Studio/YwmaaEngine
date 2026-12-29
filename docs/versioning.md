# Engine Versioning & Release Process

Ywmaa Engine uses [Semantic Versioning 2.0.0](https://semver.org/spec/v2.0.0.html) (`MAJOR.MINOR.PATCH[-PRERELEASE][+BUILD]`), starting at **`0.1.0`**.

## Version Bump Rules

### Pre-1.0 (`0.x.y`)
While the major version is `0`, the engine API and project formats are still evolving:
- **MINOR (`0.x.0`)**: Breaking changes to engine APIs, ABI contracts, `project.yproj` / `.y_scene` semantics, or major new subsystems.
- **PATCH (`0.1.x`)**: Backward-compatible features, bug fixes, performance improvements, and documentation updates.
- **Prerelease (`0.2.0-alpha.1`, `0.2.0-rc.1`)**: Release candidates and previews; compare strictly lower than the corresponding final release (`0.2.0-rc.1 < 0.2.0`).

### Stable (`1.0.0` and later)
- **MAJOR (`X.0.0`)**: Incompatible public API, ABI, or project format changes that require migration.
- **MINOR (`X.Y.0`)**: Backward-compatible functionality additions.
- **PATCH (`X.Y.Z`)**: Backward-compatible bug fixes.

## Single Source of Truth

The canonical engine version lives in **`build.zig.zon`**:

```zig
.version = "0.1.0",
```

During configuration, `build.zig` parses `build.zig.zon` with `std.SemanticVersion.parse(...)` and generates **`yversion_build.h`** via `addWriteFiles()`. Targets compiled by `build.zig` receive `YVERSION_HAS_BUILD_HEADER=1` and include `yversion_build.h` automatically through `engine/src/core/version.h`.

For out-of-tree C or Zig builds that only pass `-Iengine/src`, `engine/src/core/version.h` keeps fallback `#define YVERSION_*` macros. A unit test (`test/src/core/version_tests.c`) parses `engine/src/core/version.h` from disk and fails if the fallback ever drifts from `build.zig.zon`.

For Android builds, `generateAssetManifest` writes `<version>+<blake3>` as line 1 of `asset_manifest.txt`. That keeps builds deterministic (no wall-clock timestamps) while still ensuring edited assets trigger re-extraction on device.

## Subsystem ABI & File Format Versions

Subsystem ABIs and serialized formats evolve independently of the engine marketing/release version so plugins and projects remain compatible across patch releases when layouts do not change:

| Macro | Header | Current | Purpose |
| --- | --- | --- | --- |
| `GAME_LIB_API_VERSION` | `engine/src/core/game_lib.h` | `2` | Native game library vtable (`GAME_LIB`) |
| `YSCRIPT_API_VERSION` | `engine/src/scripting/yscript_backend.h` | `1` | Scripting backend ABI (`YSCRIPT_BACKEND`) |
| `YPHYSICS_PLUGIN_VERSION` | `engine/src/physics/yphysics_types.h` | `5` | Physics plugin ABI (e.g., Jolt) |
| `UI_PLUGIN_API_VERSION` | `engine/src/ui/ui_plugin.h` | `17` | UI plugin ABI (`ywmaa_ui`, `imgui_ui`) |
| `ASSET_PLUGIN_API_VERSION` | `engine/src/assets/asset_plugin.h` | `1` | Asset plugin ABI |
| `YTEXT_VERSION` | `engine/src/core/ytext.h` | `1` | `.ytext` text format (`!version = 1`) |
| `YPAK_VERSION` | `engine/src/io/vfs_pak.h` | `1` | `.ypak` archive binary format |

Whenever an ABI or format version is bumped, document it in `CHANGELOG.md` and bump the engine version according to the rules above.

## Project Versioning (`project.yproj`)

New projects created with `project_create()` record the engine version in the root of `project.yproj`:

```text
!version = 1
id = "..."
name = "My Game"
engine_version = "0.1.0"
```

When a project is loaded, `yengine_version_check_project()` evaluates compatibility:

| Result | Condition | Behavior |
| --- | --- | --- |
| `YVERSION_COMPAT_EXACT` | Equal per SemVer precedence | Silent |
| `YVERSION_COMPAT_COMPATIBLE` | Project older, same `0.x` minor (or same `MAJOR` when `MAJOR > 0`) | Logs info; editor shows info toast |
| `YVERSION_COMPAT_OLDER_ENGINE` | Project older across a breaking boundary | Logs warning; editor offers upgrade modal |
| `YVERSION_COMPAT_NEWER_ENGINE` | Project newer than the running engine | Logs warning; editor shows caution modal |
| `YVERSION_COMPAT_UNKNOWN` | Missing or invalid `engine_version` | Silent on load; Project pane offers "Update" |

Saving a legacy project without `engine_version` does not automatically insert it, keeping existing files untouched until explicitly migrated via `project_migrate_to_current_engine()` or the editor UI.

## Runtime & SDK Usage

### C (`engine/src/ywmaa.h` or `engine/src/core/version.h`)

```c
#include <ywmaa.h>

const YENGINE_VERSION v = yengine_version();
PRINT_INFO("Running Ywmaa Engine v%s (%u.%u.%u)", v.string, v.major, v.minor, v.patch);

#if YVERSION_AT_LEAST(0, 1, 0)
// Feature available since 0.1.0
#endif
```

### Zig (`sdk/zig/ywmaa.zig`)

```zig
const ywmaa = @import("ywmaa");

const comptime_ver = ywmaa.version_string;
const runtime_ver = ywmaa.engineVersion();
ywmaa.log.info("Engine v{s} ({d}.{d}.{d})", .{ runtime_ver.string, runtime_ver.major, runtime_ver.minor, runtime_ver.patch });
```

### CLI & Exports

- `ywmaa --version` / `-V`
- `testbed --version` / `-V`
- Export template binary `--version` / `-V`
- Web exports inject `<meta name="generator" content="Ywmaa Engine X.Y.Z">` into `index.html`.
- Vulkan (`VkApplicationInfo.engineVersion`) and OpenXR (`XrApplicationInfo.engineVersion`) report the running engine version.
- Startup logs print `Ywmaa Engine vX.Y.Z`.

## Release Checklist

1. Bump `.version` in `build.zig.zon`.
2. Update the fallback `#define YVERSION_*` macros in `engine/src/core/version.h` to match.
3. Update `engine_version` in repository sample projects (`project.yproj`, `games/gem_run/project.yproj`) if migrating them.
4. Move `[Unreleased]` entries in `CHANGELOG.md` into a dated `[X.Y.Z] - YYYY-MM-DD` section.
5. Run the full verification round (`CLAUDE.md`):
   - `zig build test -Dui=ywmaa,imgui`
   - `zig build pictures -Doptimize=ReleaseFast` and `zig build pictures`
   - `--stress-swap=2` and `--stress-rebuild=2`
   - Windows, Web, Android, and Quest (`-Dopenxr=true`) builds
   - Export templates (`zig build export-template` for supported targets)
6. Commit the release on `main`: `release: vX.Y.Z`.
7. Create an annotated git tag: `git tag -a vX.Y.Z -m "Ywmaa Engine vX.Y.Z"`.
8. Push the branch and tag: `git push origin main --follow-tags`.
