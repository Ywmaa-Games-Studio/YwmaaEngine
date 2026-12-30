# Mods

Mods let players and creators override game assets and add sandboxed code using a `mod.yproj` manifest and either a `.ypak` archive or a folder. The mod loader (`engine/src/scripting/ymod_loader.h`) resolves dependencies, enforces least-privilege capabilities, mounts `.ypak` overlays above the base game on `res://`, and unloads cleanly.

## Manifest (`mod.yproj`)

Each mod carries a `ytext` manifest named `mod.yproj` at its root:

```ini
!version = 1
id = "b81f3a2c-4d5e-4f6a-8b9c-0d1e2f3a4b5c"
name = "AwesomeMod"
version = "1.0.0"
engine_version = "0.1.0"
priority = 0

[entry]
backend = "wasm"
script = "scripts/main.wasm"

[dependencies]
11111111-2222-3333-4444-555555555555 = ">=1.0.0"
optional_helper = { version = "^2.0.0", optional = true }

[capabilities]
assets_override = true
world_read = true
world_write = true
audio_play = true
log = true
fs_user_read = false
fs_user_write = false
net_http = false

[limits]
memory_mib = 16
tick_fuel = 500000
```

- `id`, `name`, and SemVer `version` are required.
- `engine_version` is optional; mods targeting a newer engine version than the running binary are rejected on stage.
- `[entry]` is optional. Asset-only mods omit it and override base files by `ASSET_ID` with zero code.
- `entry.script` must be a clean relative path (no leading slash, backslashes, `:`, `.`, or `..` segments).

## Capabilities and sandboxing

Every capability defaults to `false`. When no custom approval callback is provided, the loader grants only requested safe capabilities (`world_read`, `world_write`, `input_read`, `physics_read`, `physics_write`, `audio_play`, `events`, `log`, and `assets_override`).

Dangerous capabilities are never granted silently:

- `fs_user_read` — read relative paths strictly inside `user://`
- `fs_user_write` — write relative paths strictly inside `user://`
- `net_http` — perform HTTP/HTTPS GET requests through bound host network hooks

A host application can supply `YMOD_LOADER_CONFIG.approve_fn` to prompt the user or apply a custom policy before loading each mod. Denied capabilities are logged as warnings, and host calls (`yhost_*`) enforce the granted bitmask on every call.

Resource limits (`memory_mib` and `tick_fuel`) are clamped against `YMOD_LOADER_CONFIG.max_memory_cap_bytes` (default 64 MiB) and `YMOD_LOADER_CONFIG.max_tick_fuel` (default 5,000,000).

## Dependencies and load order

`ymod_loader_resolve_order` validates required dependencies, checks SemVer constraints (`*`, exact, `=`, `==`, `>=`, `>`, `<=`, `<`, and caret `^`), rejects self-dependencies and cycles, and computes a deterministic topological order sorted by `(priority, name, id)`.

Higher load-order indices mount at higher VFS overlay priorities (`YMOD_OVERLAY_PRIORITY_BASE + index`), so dependent mods override their dependencies and all mods override the base game (priority `0`).

## `.ypak` overlays and unloading

- `.ypak` mods mount onto `res://` only when `assets_override` is granted.
- Directory mods mount read-only under private mount names so writes fail.
- `entry.script` bytes are read from the mod's own archive or read-only folder so higher-priority mods cannot hijack another mod's entry script.
- `ymod_loader_unload` refuses to unload a mod that still has loaded dependents unless `cascade` is `true`, unloads the mod's script module via `yscript_module_unload`, and unmounts its overlay to restore lower-priority mods and base game assets.

See [WebAssembly](wasm.md) for writing sandboxed `.wasm` code mods.
