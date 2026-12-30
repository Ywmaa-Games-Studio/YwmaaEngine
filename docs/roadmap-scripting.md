# Scripting & Modding Roadmap

How YwmaaEngine lets developers and modders write game logic — combining **zero-overhead hot-reloadable C/Zig `game_lib`** with a pluggable **`SCRIPT_BACKEND` plugin ABI** supporting **sandboxed WebAssembly (WAMR / browser WebAssembly)**, optional **YScript** (revived from the `y_script` branch), and **Visual Scripting** authored on `ui_graph.c`, plus capability-sandboxed **`.ypak` mod loading**.

For first-party **YScript** and **Visual Scripting**, there is **one language and one source file (`.yscript`)**: Visual Scripting on `ui_graph.c` is a **live bi-directional graph view** over the `.yscript` AST (editing nodes rewrites `.yscript` live, and editing `.yscript` text updates the graph live). Scripts run **interpreted by default** for zero-compile-wait hot reload in development, and **on export** (when a `zig` compiler is detected and not disabled in config) the `.yscript` AST lowers through typed **`YSCRIPT_IR`** and transpiles straight into **C99 or Zig** compiled natively into the shipped binary.

**After each finished step:** update this file (remove the finished step, record results in `docs/scripting-history.md`), update [Features.MD](Features.MD), commit, and note whether the next step fits in the same session.

## Architecture

```text
YWORLD Archetype ECS + YPROPERTY_DESC Reflection
  ├── Script component (backend_id, script ASSET_ID, instance_handle, reflected property overrides)
  ├── Shared engine host API (stable C ABI generated/exported from YPROPERTY_DESC + engine commands)
  └── Events & deterministic tick hooks (on_create, on_fixed_update, on_update, on_event, on_destroy)
        ▼
Pluggable SCRIPT_BACKEND Plugin ABI (each backend independently opt-outable!)
  ├── Native C / Zig game_lib   (primary, zero overhead, live hot-reload .so/.dll)
  ├── WebAssembly (-Dscript-wasm)
  │     ├── Native/Android/Quest/MCU: WAMR (Apache-2.0, tiny C interpreter/AOT, zero heavy deps)
  │     └── Web: browser native WebAssembly.instantiate (zero extra runtime bytes!)
  └── YScript + Visual Graph (-Dscript-yscript / -Dscript-graph)
        Visual Graph (ui_graph.c)  ⇄  Lossless Structured AST  ⇄  [Recursive Descent + Pratt]  ⇄  .yscript
              │
              └── Flat Structured CFG YSCRIPT_IR (contiguous arena arrays; lightweight const-fold / DCE)
                    ├── Dev / Zero-Compiler: Flat Register Bytecode VM
                    │     (instant hot reload, exact line/node breakpoints & live wire highlight)
                    └── Export (if `zig` detected & enabled): clean C99 or Zig emitter → native binary
                        (Zig/LLVM handles heavy optimizations; optionally strips VM; falls back cleanly)
        ▼
Capability-Based Mod Sandbox & Packaging
  ├── mod.yproj (ytext manifest: ID, version, deps, requested capabilities, entry script/assets)
  ├── Layered .ypak VFS mount (higher-priority mod overrides base assets by ASSET_ID)
  └── Hard limits: per-mod YHEAP memory cap · fuel/instruction budget · read-only VFS · net/fs/audio gates
```

## Constraints

- **Per-backend opt-out (full suite on in Editor & Export Templates):** Every scripting backend compiles out cleanly (`-Dscript-wasm=false`, `-Dscript-yscript=false`, `-Dscript-graph=false`) so lean source builds pay zero runtime cost (`YPLATFORM_NONE` builds only what is explicitly enabled). Conversely, the **downloadable Editor & zero-compiler Export Templates enable `YScript`, `Visual Scripting`, and `WAMR` by default** so users build and export complete games with zero compiler and optional `game_lib`.
- **Zero C/ABI fragility across plugins & WASM:** The host API is a small versioned pure-C/WASM ABI (`YSCRIPT_API_VERSION`) driven by generational handles (`ENTITY_HANDLE`, `ASSET_ID`) and `YPROPERTY_DESC` — never raw internal engine pointers.
- **Deterministic & rollback-safe:** Script instance state exposes `snapshot_save`/`snapshot_restore` hooks (so GGPO rollback and RTS lockstep work cleanly for deterministic WASM/visual scripts) and never bypasses `YWORLD` command buffers during iteration.
- **Safe untrusted mods:** Third-party mods cannot read/write arbitrary disk paths, exhaust RAM, infinite-loop the main thread, or open network sockets without explicit user-approved capabilities.
- **Hot-reload without losing scene state:** Reloading `game_lib`, a `.wasm` mod, or a `.yscript` (text or visually edited) snapshots reflected properties via `YPROPERTY_DESC`, swaps the module, and restores field values cleanly.
- **Automatic language-server visibility (zero manual setup):** Every scripting language exposes its types, APIs, and project-reflected components to language servers out of the box — generated compilation databases/SDK configs for compiled languages (`clangd`, VS Code `cpptools`, `zls`, `rust-analyzer`, AssemblyScript) and a built-in LSP server (`ywmaa lsp`) for `.yscript`.

## How it works now

| Part | What it does |
|---|---|
| `testbed_lib` hot-reload | Proven live shared-library reload loop on desktop |
| `y_script` branch (`fc8b047`, `engine/plugins/yscript/`) | Early plugin-based typed interpreter prototype (`.yscript` syntax with `var x : int`, `func add(a: int, b: int) -> int`, built-in `Vector2/3/4` & `Array`, 1,257-line interpreter) |
| [yscript_backend.h](../engine/src/scripting/yscript_backend.h) | Step 1 ([scripting-history.md](scripting-history.md)): `SCRIPT_BACKEND` plugin ABI (`YSCRIPT_API_VERSION`), `YSCRIPT_CAPABILITIES` bitmask, generational module/instance/world handles, zero-global `YSCRIPT_RUNTIME`, reflected property get/set/reset, hot-reload with `ystruct_convert` schema migration & failure rollback, and optional snapshot/restore hooks |
| [yhost_api.h](../engine/src/scripting/yhost_api.h) | Step 1 ([scripting-history.md](scripting-history.md)): handle-based pure-C `yhost_*` host API (entity/tree, auto-dirty transform helpers, reflected properties, input actions, physics/audio with injectable ops or `scene_physics_*`/`scene_audio_*`, bounded event ring queue, logging, capability stack enforcement, and stale-handle safety) |
| [script_components.h](../engine/src/scripting/script_components.h) | Step 1 ([scripting-history.md](scripting-history.md)): `YPROPERTY_DESC`-reflected `Script` ECS component (`SCRIPT_COMP` + `SCRIPT_PROPERTY_OVERRIDE`), override apply/capture helpers, and `SCRIPT_WORLD_RUNNER` (`on_create`, `on_fixed_update`, `on_update`, `on_event`, `on_destroy` outside open queries) |
| [script_native.h](../engine/src/scripting/script_native.h) | Step 2 ([scripting-history.md](scripting-history.md)): formalized native C/Zig `SCRIPT_BACKEND` adapter wrapping dynamic/static `GAME_LIB` modules (API version checks, reflected custom component discovery, unregister-before-unload `on_exchange` hook shared with live-reload during Play, zero-overhead direct tick access) and per-entity `YNATIVE_SCRIPT_DESC` behaviors with schema-migrated hot-reload and snapshots; wired into `editor_game_lib.{h,c}` |
| [script_wasm.h](../engine/src/scripting/script_wasm.h), [script_wasm/](../script_wasm/README.md), [web/script_wasm.js](../web/script_wasm.js) | Step 3 ([scripting-history.md](scripting-history.md)): opt-outable WebAssembly `SCRIPT_BACKEND` (`-Dscript-wasm=true|false`) backed by minimal vendored **WAMR-2.4.6** classic interpreter (per-module `YHEAP` linear-memory caps, 64-bit instruction fuel budgets, raw `"yhost"` imports with bounds/capability/world-handle checks, reflected `YSTRUCT_DESC` schema, `ystruct_convert` hot-reload, deterministic snapshots) on native/Android/Quest, and thin browser `WebAssembly` JS bridge (`web/script_wasm.js`, zero WAMR bytes) on Web; sample scripts & LSP configs in [samples/wasm_scripts/](../samples/wasm_scripts/README.md) (C, Zig, Rust) and guide in [docs/scripting/wasm.md](scripting/wasm.md) |
| [ymod_loader.h](../engine/src/scripting/ymod_loader.h) | Step 4 ([scripting-history.md](scripting-history.md)): capability-based mod loader parsing `mod.yproj` (`ytext`) manifests from `.ypak` files, in-memory archives, or directories; deterministic Kahn topological dependency sort with SemVer constraints & cycle detection; least-privilege capability enforcement (dangerous `fs_user_read`/`fs_user_write`/`net_http` never granted silently); resource-limit clamping; priority-stacked `.ypak` `res://` overlays (`ASSETS_OVERRIDE`-gated) and read-only directory mounts; safe per-mod/cascade unload restoring base assets; sandboxed `yhost_vfs_path_is_safe`/`yhost_asset_*`/`yhost_fs_user_*`/`yhost_net_http_get`; guide in [docs/scripting/mods.md](scripting/mods.md) |
| [script_yscript.h](../engine/src/scripting/script_yscript.h), [yscript_ir.h](../engine/src/scripting/yscript_ir.h), [script_yscript/](../script_yscript/src/) | Step 5 ([scripting-history.md](scripting-history.md)): opt-outable YScript backend (`-Dscript-yscript=true|false`, auto-off on freestanding) with arena-allocated Recursive Descent + Pratt parser & forgiving error recovery, lossless structured AST + idempotent canonical formatter (preserving comments, `# @layout`, attributes, and raw error slices), flat structured CFG `YSCRIPT_IR` (contiguous arrays, intra-block const-fold, trap-safe DCE, validator, deterministic dump), flat register bytecode VM behind `SCRIPT_BACKEND` (per-call fuel budget, call-depth cap, tracked instance memory cap, `yhost_*` bindings), reflected `var` properties via `YSTRUCT_DESC`/`@old_name`/`@range`/`@label`/`@tooltip`/`@readonly`/`@hidden`, `ystruct_convert` hot-reload with failure rollback, and deterministic snapshots; guide in [docs/scripting/yscript.md](scripting/yscript.md) |
| [ywmaa.h](../engine/src/ywmaa.h) & [ywmaa.zig](../sdk/zig/ywmaa.zig) | Step 2 ([scripting-history.md](scripting-history.md)): C umbrella header with inline auto-dirty transform/entity/query helpers, plus first-party Zig SDK (`@import("ywmaa")`) with `comptime` `@typeInfo` reflection, typed query iterators auto-marking `tree->dirty`, `ywmaa.log.*`, and `ywmaa.exportGame(...)` (removing manual Zig reflection tables and `src/engine.h`) |
| Automatic C & Zig LSP configs (`editor_code.c`, `editor_lib/templates/`) | C projects get `.clangd`, `.vscode/c_cpp_properties.json`, and editor-maintained `.ywmaa/compile_flags.txt` + `.ywmaa/compile_commands.json` (refreshed on open/build/code file changes, without overwriting existing configs); Zig projects work with `zls` automatically via `build.zig` + `.ywmaa/engine.txt` |
| [roadmap-scenes.md](roadmap-scenes.md) | `YWORLD`, `YPROPERTY_DESC` reflection, and `Script` component (`SCRIPT_COMP`, implemented in Step 1) |
| [roadmap-assets.md](roadmap-assets.md) | Package-scoped VFS mounts (`res://`, priority-stacked `.ypak` overlays via `vfs_pak.h`) and `ASSET_ID` (Assets Steps 1–5 done) |
| [ui_graph.c](../ywmaa_ui/src/ui/ui_graph.c) | Existing Blender-style node graph canvas ready for Visual Scripting |

## Core Design

### Unified `SCRIPT_BACKEND` Plugin ABI

Every scripting backend implements one compact C vtable registered with the engine:
- `load_module` / `unload_module` / `reload_module` (hot-reload support)
- `create_instance` / `destroy_instance` (bound to an `ENTITY_HANDLE` inside a `YWORLD`)
- `call_lifecycle` (`on_create`, `on_fixed_update`, `on_update`, `on_event`, `on_destroy`)
  - In C and Zig, `fixed_update` and systems in `game->fixed_schedule` are separate, because the engine can't see what C code reads and writes. In YScript and visual scripts it can: they could run on several cores by themselves, without the author saying so. An idea for later.
- `reflect_properties` (returns `YPROPERTY_DESC` metadata so the Editor Inspector edits C, Zig, Rust/WASM, YScript, and Visual Graph properties identically!)
- `snapshot_save` / `snapshot_restore` (optional, for savegames, undo, and GGPO rollback)

### Host API & Language Bindings (Generated from One Schema)

Rather than hand-maintaining separate bindings per language, expose a flat versioned C host API (`yhost_*`) using integer handles (`ENTITY_HANDLE`, `ASSET_ID`, `YNAME`) covering: `YWORLD` entity/component get/set, `input_action` polling, `YPHYSICS_WORLD` raycasts/forces, `YAUDIO` play/param, `YNAV` path requests, event emit/subscribe, logging, and timer/math helpers. From that single schema, generate thin idiomatic bindings for **C**, **Zig**, **Rust** (`wasm32`), **AssemblyScript**, and **YScript**.

### WebAssembly Sandbox (WAMR on Native, Native WebAssembly on Web)

- **Native / Android / Quest / MCU:** **WAMR** (Apache-2.0, tiny C footprint, zero heavy deps) supporting fast interpreter mode (great for dev/Quest/MCU/iOS where JIT is restricted) and optional AOT compilation for near-native speed on desktop/servers.
- **Web:** delegates straight to the browser's built-in `WebAssembly` API through a thin JS bridge (zero extra WASM runtime weight!).
- **Strict resource isolation:**
  - Per-mod memory cap backed by a dedicated `YHEAP` / linear-memory page limit.
  - Instruction/fuel budget per tick (aborts runaway infinite loops cleanly without freezing the frame).
  - Deterministic floating-point/no-thread options for lockstep/rollback compatibility.

### Capability-Based Modding (`mod.yproj` & `.ypak` Overlays)

A mod is simply a small directory or `.ypak` archive containing `mod.yproj` (`ytext` manifest):

```ini
!version = 1
id = "b81f3a2c-4d5e-4f6a-8b9c-0d1e2f3a4b5c"
name = "AwesomeMod"
version = "1.0.0"

[capabilities]
assets_override = true
audio_play = true
fs_user_read = false
fs_user_write = false
net_http = false

[limits]
memory_mib = 32
tick_fuel = 500000
```

- **Priority-stacked VFS:** mods mount above the base game `.ypak` (`mod://` / `res://` overrides by `ASSET_ID`), so asset-only mods (textures, models, `.y_material`, `.y_audio_graph`) work with zero code!
- **Explicit capability gates:** every host API call checks the mod's granted capability bitmask; denied calls fail cleanly with a logged warning.

### Shared Typed IR (`YSCRIPT_IR`), Bi-Directional `.yscript` & Auto-Transpile on Export

Instead of maintaining two diverging scripting formats (the trap Godot 3's VisualScript fell into), **Visual Scripting and YScript are two live views of the exact same `.yscript` source file**:

- **Live bi-directional round-trip:**
  - Dragging, wiring, or tweaking a node in `ui_graph.c` immediately emits canonical formatted `.yscript` text.
  - Editing `.yscript` text (in the Editor or an external IDE) immediately rebuilds and updates the visual graph.
  - **Lossless fallback:** any hand-written `.yscript` construct without a dedicated visual node renders cleanly as an inline **`Code` / `Expression` node**, so switching between text and visual mode never drops or corrupts user code.
  - **Clean Git diffs:** `.yscript` stays pure, canonical, readable text code — optional node canvas positions `(x, y)` live either in compact deterministic `# @layout` metadata (or auto-layout cleanly when hand-written code adds statements).
- **Compiler pipeline (why flat structured CFG, not Sea of Nodes):**
  - **Parser:** **Recursive Descent + Pratt expression parsing** in arena-allocated C (zero parser-generator dependencies), with forgiving error recovery so half-typed lines keep the live `ui_graph.c` view intact as inline `Code`/`Error` nodes and preserve comments/layout trivia losslessly.
  - **IR (`YSCRIPT_IR`):** **Flat structured CFG** stored in contiguous index arrays inside `scratch_arena`/`YHEAP` — *not* Sea of Nodes. Sea of Nodes destroys source order/scoping, complicates memory anti-dependence edges, and requires Global Code Motion + CFG re-structuring to emit readable C99/Zig; flat structured CFG maps 1-to-1 to exact line/node breakpoints, compiles straight to a fast **flat register bytecode VM** for dev/zero-compiler runs, and emits clean C99/Zig so **Zig/LLVM** handles all heavy optimizations (GVN, LICM, inlining, SIMD).
- **Fast prototyping (default):** During development — or whenever AOT is disabled or no `zig` compiler is found — `.yscript` → `YSCRIPT_IR` runs directly in the flat register bytecode VM for instant Godot-style edits, live breakpoints, and zero-compile hot reload.
- **Max native performance (on export):** When exporting a game, the exporter probes for `zig` (`PATH`, engine toolchain, or gitignored `.ywmaa/local.cfg`). If found and enabled, it emits clean **C99 or Zig** source from `YSCRIPT_IR`, compiles those scripts straight into the shipped binary behind `SCRIPT_BACKEND`, and can even strip the interpreter completely.
- **Identical semantics:** Because both views share the same `.yscript` AST and `YSCRIPT_IR`, CI runs every test **both interpreted and transpiled to C/Zig** and asserts identical results (preserving determinism for rollback/lockstep).
- **Clean split with mods:** AOT C/Zig compilation targets **first-party game scripts** (Desktop, Android, Quest VR, WebAssembly, and MCUs); **WebAssembly (`.wasm`)** remains the sandboxed runtime path for **third-party untrusted mods** loaded after export.

Configured per project in `project.yproj` (or overridden per export preset):

```ini
[scripting]
aot_on_export = "auto"   # "auto" (compile if zig found) | "c" | "zig" | "off" (keep interpreted)
strip_interpreter_when_aot = true
```

### Optional YScript (`-Dscript-yscript`) & Visual View (`-Dscript-graph`)

- **YScript:** ports the existing `engine/plugins/yscript/` prototype from the `y_script` branch onto `SCRIPT_BACKEND` with a clean lossless AST, canonical formatter, and lowering to `YSCRIPT_IR` — compiling out completely when disabled.
- **Visual View (`ui_graph.c`):** live bi-directional graph editor over `.yscript` (never a separate logic file) with color-coded flow vs. data sockets, inline `Code`/`Expression` nodes for arbitrary syntax, live wire execution highlighting, breakpoints, and `yundo` integration. Can be compiled out independently (`-Dscript-graph=false`) for non-editor / runtime builds.

## Steps

Each step fits roughly one session. Steps 1–5 are complete (see [scripting-history.md](scripting-history.md)). What exists already—the C and Zig library, WebAssembly (C, Zig, Rust), YScript, and Mods—is explained in [docs/scripting](scripting/README.md), which the editor shows too ([how that works](editor-history.md#documentation-for-scripting-and-a-help-pane-2026-12-27)). Each new backend adds its pages there, with examples that `zig build test-docs` compiles and runs, and changes the table of languages in its README.

### 5.5. `game_run` & Editor Inspector Integration (`.yscript` / `.wasm` Live Play & Hot-Reload)
- **Scope:** Hook `SCRIPT_COMP`, `YSCRIPT_RUNTIME`, `yhost_world_register`, and `SCRIPT_WORLD_RUNNER` into `GAME_RUN` (`engine/src/core/game_run.{h,c}`) and the Editor (`editor_lib/src/{editor_game_lib,panel_inspector,editor_assets,editor_code}.{h,c}`, `engine/src/assets/asset_types.{h,c}` if `.yscript`/`.wasm` asset recognition is needed). Automatically register enabled `"yscript"` and `"wasm"` backends in `game_run`, load `.yscript`/`.wasm` modules referenced by `SCRIPT_COMP.script_asset` through VFS (supporting both loose `res://` files and `.ypak` exports with zero compiler / optional `game_lib`), tick `SCRIPT_WORLD_RUNNER` on `on_fixed_update` / `on_update` / `on_event` / `on_destroy` (respecting `game->is_paused` and scene reloads), and expose `Script` in the Editor Inspector with an asset picker, dynamic reflected `YPROPERTY_DESC` property override editors (including reset-to-default and `yundo`), and live `file_watch` hot-reload of `.yscript`/`.wasm` schemas.
- **Files:** `engine/src/core/game_run.{h,c}`, `engine/src/assets/asset_types.{h,c}`, `editor_lib/src/{editor_game_lib,panel_inspector,editor_assets,editor_scene_io}.{h,c}`, `test/src/scripting/`, `test/src/editor/`, `docs/scripting/yscript.md`.
- **Watch out:** Keep `game_lib` completely optional so zero-compiler `.yscript`/`.wasm` projects run via `ywmaa --run` and in exported `.ypak` bundles; keep `-Dscript-yscript=false` and `-Dscript-wasm=false` builds compiling cleanly without warnings; update `test/editor_pictures/screens.c` only if new Inspector screens are added, keeping existing screenshots green.
- **Done when:** A project with zero C/Zig `game_lib` can attach a `.yscript` (or `.wasm`) asset to an entity via the Editor Inspector, edit its reflected `var` properties with `yundo` and save `.y_scene`, run in Editor Play / `ywmaa --run` / headless `game_run` moving the entity on `on_update`, and reflect edited `.yscript` property schemas live on file save.

### 6. Live Bi-Directional Visual Scripting (`-Dscript-graph`, `ui_graph.c` ⇄ `.yscript`)
- **Scope:** Build the Editor Visual Script panel on existing `ui_graph.c` as a **live bi-directional view over `.yscript`** (not a separate file format): graph edits emit canonical `.yscript` text live, and text edits rebuild/diff the graph live. Represent any hand-written syntax without a dedicated node as a lossless **`Code` / `Expression` fallback node**. Store optional canvas positions in compact deterministic `# @layout` metadata (with auto-layout for new hand-written statements), add color-coded flow vs. data sockets, live execution highlighting, and `yundo` integration.
- **Files:** `engine/src/scripting/yscript_graph_bridge.{h,c}`, `editor_lib/src/panel_script_graph.{h,c}`, round-trip tests in `test/src/scripting/`.
- **Watch out:** Never lose comments, unknown expressions, or formatting when toggling between graph and text views; guard loop/flow execution in the VM against infinite loops.
- **Done when:** Visually wiring `OnUpdate` / `OnTriggerEnter` generates clean readable `.yscript` live, hand-editing that `.yscript` updates the graph cleanly (preserving unknown code in `Code` nodes), and `text → graph → text` round-trips identically.

### 7. `YSCRIPT_IR` → C / Zig Auto-Transpiler & Export Compiler Detection
- **Scope:** Add `zig` compiler auto-detection (`PATH`, `.ywmaa/toolchain/`, engine toolchain, or gitignored `.ywmaa/local.cfg`) and the `project.yproj` `[scripting]` config (`aot_on_export = "auto" | "c" | "zig" | "off"`, `strip_interpreter_when_aot`). Implement `YSCRIPT_IR` emitters producing clean **C99** or **Zig** source for `.yscript` (covering both visually authored and text-authored scripts through the same pipeline), register compiled functions directly behind `SCRIPT_BACKEND` with zero interpreter overhead, and support stripping the interpreter when all first-party scripts are AOT-compiled.
- **Files:** `tools/script_transpiler/`, `engine/src/scripting/yscript_ir.{h,c}`, `editor_lib/src/panel_export.c`, `build.zig`, dual-execution tests.
- **Watch out:** Keep generated C99/Zig deterministic (sorted symbols, clean `#line` / source-map comments for crash diagnostics) and fall back cleanly with a clear log line when `zig` is absent or `aot_on_export = "off"`.
- **Done when:** Dual-execution CI tests run sample `.yscript` modules (both text-written and graph-authored) interpreted and transpiled to C99 and Zig with identical outputs (including determinism checks), and export builds strip the interpreter cleanly when enabled.

### 8. Modding SDK, Bindings Generator & Editor Mod Manager
- **Scope:** Auto-generate LSP-friendly C, Zig, Rust (`wasm32`), and AssemblyScript host bindings (typed signatures + doc comments) and doc stubs from the single `yhost_*` schema, automatically generate/refresh language-server configs for mod projects (`.clangd`/`.ywmaa/compile_flags.txt`, `build.zig` for `zls`, `Cargo.toml` for `rust-analyzer`, `tsconfig.json`/`.d.ts` for AssemblyScript), add a simple `zig build mod` packaging command, and add an Editor Mod Manager panel showing installed mods, load order, requested capabilities, memory/fuel usage, and enable/disable toggles.
- **Files:** `tools/gen_script_bindings/`, `editor_lib/src/panel_mods.{h,c}`, docs.
- **Done when:** Running one command generates valid bindings with working LSP autocomplete configs and compiles a working external `.wasm` mod packed into a `.ypak`, loaded and managed from the Editor UI.

### 9. YScript Language Server (`ywmaa lsp`) & IDE Autocomplete
- **Scope:** Add a lightweight in-process JSON-RPC stdio LSP (`ywmaa lsp`) reusing Step 5's forgiving Recursive Descent + Pratt parser, lossless AST, and typed `YSCRIPT_IR` symbol resolver. Expose built-in YScript types, `yhost_*` APIs, `YPROPERTY_DESC`-reflected engine + project components (synced into gitignored `.ywmaa/yscript_api.json` whenever the Editor opens a project or reloads `game_lib`/components), and `res://` asset paths. Provide autocomplete, live diagnostics, hover docs, signature help, and go-to-definition, plus minimal editor setup/wiring for VS Code, Zed, Neovim, Helix, and Kate.
- **Files:** `tools/yscript_lsp/` (or `engine/src/scripting/yscript_lsp.{h,c}`), `editor/src/main.zig`, `editor_lib/src/editor_code.c`, tests in `test/src/scripting/`.
- **Watch out:** Keep the LSP tolerant of half-typed expressions (matching Step 5's error recovery) and ensure `.ywmaa/yscript_api.json` stays gitignored and refreshes cleanly without overwriting user IDE configs.
- **Done when:** Opening a `.yscript` file in an LSP-capable editor provides live diagnostics, hover docs, signature help, go-to-definition, and autocomplete for built-in types, `yhost_*`, `res://` assets, and project `YPROPERTY_DESC` components with zero manual configuration.

## Later / Backlog (Post-v1)

- **Pause as a choice of each entity:** `game->is_paused` stops all physics and animation. A character that moves in a pause menu needs an exception, as Godot's `process_mode`. Sounds go on, and should be a choice too.
- **Loading the next scene in the background:** `game_scene_change` loads it at once, so a large one stops the picture. It needs a loading screen or two scenes at the same time.
- **A project that is a game and has its own tests:** `test/games/main.c` plays Gem Run with a bot, but only inside this repository.
- **WASM AOT compilation pipeline:** pre-compile `.wasm` mods to native AOT modules on desktop/servers for near-native speed.
- **Remote mod browser / Workshop integration:** download/verify signed `.ypak` mods over `net_http` ([roadmap-networking.md](roadmap-networking.md)).
- **Code-signed mods & deterministic verification:** verify signatures and deterministic WASM hashes before allowing mods into multiplayer lockstep/rollback lobbies.
- **Lightweight `YSCRIPT_IR` optimization passes:** optional constant folding, copy propagation, and dead-code elimination on the flat CFG IR for faster dev/zero-compiler bytecode execution (or optional JIT only if ever needed).

## Decisions

- **Pluggable `SCRIPT_BACKEND` with 4 opt-outable backends** (owner, 2026-12-25): C/Zig `game_lib` (primary), WebAssembly sandbox, optional YScript (`y_script` branch), and Visual Scripting (`ui_graph.c`) — each independently toggleable.
- **WAMR for WebAssembly** (owner, 2026-12-25): Apache-2.0 tiny C runtime behind `-Dscript-wasm=true|false` on native/Android/Quest/MCU; browser native `WebAssembly` API on Web.
- **Recursive Descent + Pratt → Lossless AST → Flat Structured CFG `YSCRIPT_IR` → Register Bytecode VM / C99-Zig emitter** (owner, 2026-12-25): forgiving arena-allocated Recursive Descent + Pratt parsing powers live bi-directional `text ⇄ graph` editing; flat structured CFG (chosen over Sea of Nodes) keeps cache locality, exact line/node breakpoints, simple register bytecode execution, and clean C99/Zig emission while Zig/LLVM handles heavy machine optimizations.
- **Bi-directional Visual Scripting ⇄ `.yscript`** (owner, 2026-12-25): Visual Scripting on `ui_graph.c` is a live bi-directional graph view over canonical `.yscript` source/AST (zero drifting parallel logic format, lossless `Code`/`Expression` fallback nodes, `# @layout` metadata or auto-layout).
- **Interpreted by default + auto-transpile to C/Zig on export** (owner, 2026-12-25): `.yscript` (text or visually authored) lowers to typed `YSCRIPT_IR`, runs interpreted for instant Godot-style hot reload during dev, and automatically transpiles to native C99 or Zig on export when a `zig` compiler is detected (configurable via `aot_on_export = "auto"|"c"|"zig"|"off"` and optional interpreter stripping).
- **Zero-compiler defaults in Editor & Export Templates** (owner, 2026-12-25): downloadable Editor and Export Templates enable `YScript`, `Visual Scripting`, and `WAMR` by default (`game_lib` optional), while source builds keep every backend individually opt-outable (`-Dscript-*=false`).
- **Capability-based mod sandbox in v1** (owner, 2026-12-25): `mod.yproj` manifest, priority-stacked `.ypak` overlays, per-mod `YHEAP` memory cap, instruction fuel budget, read-only VFS, and explicit permission gates.
- **Ergonomic native C & Zig SDK layer** (owner, 2026-12-29): include a first-party `comptime` Zig SDK (`@import("ywmaa")`), a C umbrella header + auto-dirty entity helpers, and optional per-entity script registration on `SCRIPT_BACKEND` in Step 2 so straightforward C/Zig gameplay code stays concise without sacrificing raw ECS/multi-core access.
- **Out-of-the-box language-server visibility for every backend** (owner, 2026-12-29): scripting interfaces must be automatically visible to language servers without manual include-path setup — `.clangd`/`.ywmaa/compile_flags.txt`/`.ywmaa/compile_commands.json` + VS Code config for C, `build.zig` + `.ywmaa/engine.txt` for Zig (`zls`), generated typed bindings + project configs for WASM/mod languages (C, Zig, Rust, AssemblyScript), and an in-process `ywmaa lsp` server backed by `.ywmaa/yscript_api.json` for `.yscript`.
