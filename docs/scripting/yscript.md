# YScript

YScript (`.yscript`) is the engine's own typed scripting language, designed for instant hot-reload during development and future live bi-directional editing with the visual node graph.

- **Pipeline:** forgiving Recursive Descent + Pratt parser → lossless structured AST & canonical formatter → flat structured CFG `YSCRIPT_IR` (contiguous arrays, lightweight constant folding and DCE) → flat register bytecode VM behind `SCRIPT_BACKEND`.
- **Opt-out:** pass `-Dscript-yscript=false` to compile zero YScript parser, formatter, IR, or VM symbols into lean source builds (auto-off on freestanding targets).

## Example

```yscript
@range(0.0, 100.0, 0.5)
@label("Move Speed")
var speed: float = 10.0;
var ticks: int = 0;

func on_create() {
    log("yscript ready");
    Audio.play();
}

func on_update(dt: float) {
    ticks += 1;
    var delta: Vector3 = Vector3(speed * dt, 0.0, 0.0);
    translate(delta);
    rotate_axis_angle(Vector3(0.0, 1.0, 0.0), deg_to_rad(90.0 * dt));
    if (Input.action_down("jump")) {
        Physics.add_impulse(Vector3(0.0, 5.0, 0.0));
        Events.emit(Name("boost"), 5);
    }
}

func on_event(name: Name, sender: Entity, payload: int64) {
    if (name == Name("boost")) {
        speed += payload;
    }
}
```

## Types and built-ins

- **Primitive types:** `bool`, `int` (`i32`), `int64` (`i64`), `float` (`f32`), `float64` (`f64`), `string`, `Entity`, `Name` (`yname`).
- **Math and containers:** `Vector2`, `Vector3`, `Vector4`, `Quat`, `Color`, `Array`. Vector components are read and written with `.x/.y/.z/.w` (or `.r/.g/.b/.a`).
- **Lifecycle hooks:** `on_create()`, `on_fixed_update(dt: float)`, `on_update(dt: float)`, `on_event(name: Name, sender: Entity, payload: int64)`, and `on_destroy()`.
- **Direct entity-scoped calls:** `self` is implicit (with an optional leading `Entity` parameter for operating on another entity). Every call routes through the engine's capability-enforced `yhost_*` C ABI under the hood, so sandbox checks and `tree->dirty` auto-marking match native and WebAssembly scripts:
  - **Transforms:** `get_position`, `set_position`, `translate`, `get_rotation`, `set_rotation`, `rotate_axis_angle`, `get_scale`, `set_scale`.
  - **Components & properties:** `has_component`, `get_property_float`, `set_property_float`, `get_property_int`, `set_property_int`, `get_property_bool`, `set_property_bool`, `get_property_vec3`, `set_property_vec3`.
  - **Logging & diagnostics:** `log(msg)` (or `log(level, msg)`), `last_error()`, `print`, `print_info`, `print_warning`, `print_error`, `print_debug`, `print_trace`.
- **Namespaced APIs:**
  - **`Entity.*`:** `Entity.spawn(name)`, `Entity.despawn(entity)`, `Entity.is_alive(entity)`, `Entity.find(name)`, `Entity.set_parent([entity,] parent)`.
  - **`Input.*`:** `Input.action_down(action)`, `Input.action_just_pressed(action)`, `Input.action_just_released(action)`, `Input.action_value(action)`, `Input.action_vector2(action)`.
  - **`Physics.*`:** `Physics.add_force([entity,] force)`, `Physics.add_impulse([entity,] impulse)`, `Physics.add_torque([entity,] torque)`, `Physics.set_velocity([entity,] linear, angular)`.
  - **`Audio.*`:** `Audio.play([entity])`, `Audio.stop([entity])`, `Audio.pause([entity,] paused)`, `Audio.is_playing([entity])`.
  - **`Events.*`:** `Events.emit(name[, payload[, sender]])`.
- **Math and utilities:** `Name(str)`, `sin`, `cos`, `tan`, `sqrt`, `abs`, `floor`, `ceil`, `min`, `max`, `clamp`, `lerp`, `deg_to_rad`, `rad_to_deg`, `vec3_length`, `vec3_normalize`, `vec3_dot`, `vec3_cross`, `len`, and `push`.

## Inspector properties and hot-reload

Mutable top-level `var` declarations of reflectable types are automatically exposed as a `YSTRUCT_DESC` for the Inspector, `SCRIPT_COMP` overrides, and snapshots.

Attributes customize how properties appear and migrate across reloads:

- `@old_name("previous_name")` — keeps values when renaming a `var` across hot-reloads via `ystruct_convert`.
- `@range(min, max)` or `@range(min, max, step)` — Inspector bounds and step.
- `@label("Display Name")` — custom Inspector label.
- `@tooltip("Help text")` — Inspector tooltip.
- `@readonly` — shows the field without editing in the Inspector.
- `@hidden` — excludes the variable from reflection.

If a reloaded `.yscript` fails to parse or lower, the previous module and all live instance values remain untouched.

## Sandbox limits

- **Instruction fuel:** set `YSCRIPT_MODULE_DESC.tick_fuel_budget` (default `1,000,000`). Infinite loops stop cleanly with `YSCRIPT_ERR_FUEL_EXHAUSTED`.
- **Call depth:** bounded by `SCRIPT_YSCRIPT_CONFIG.max_call_depth` (default `64`), returning `YSCRIPT_ERR_RUNTIME_TRAP` on overflow.
- **Runtime traps:** division/modulo by zero and out-of-bounds array indexing return `YSCRIPT_ERR_RUNTIME_TRAP`.
- **Capabilities:** every built-in and namespaced host call enforces the module's granted `YSCRIPT_CAPABILITIES` bitmask through the internal `yhost_*` ABI.

## Using YScript in the Editor and `ywmaa --run`

No C or Zig `game_lib` is required to attach and run `.yscript` (or `.wasm`) scripts:

- **Create and attach:** Right-click in the Asset Browser and choose **Create New → New Script** to create a starter `.yscript` asset (also filterable under **Scripts**). Add a **Script** component to any entity in the Inspector and select the `.yscript` or `.wasm` asset.
- **Edit properties:** Top-level mutable `var` declarations appear dynamically under **Script Properties** in the Inspector. Edits are saved as per-entity overrides inside `.y_scene`, support **Undo/Redo** (`yundo`), and include a reset-to-default button.
- **Live hot-reload:** In the Editor, `file_watch` reloads reflected property schemas on file save without executing script code. If a save fails to parse or lower, the previous schema stays active and the error is shown above the fields and in the Console. While playing, changed `.yscript` files reload automatically with live state migration.
- **Run everywhere:** Play scenes directly via Editor Play (`F5`/`F6`), `ywmaa --run`, exported `.ypak` bundles, or headless `GAME_RUN` (`core/game_run.h`). Script execution pauses automatically when `game->is_paused` is set.

## Visual Script Graph

Visual Scripting (`-Dscript-graph=true|false`) is a **live bi-directional node-graph view** over the exact same `.yscript` file — there is never a separate logic format.

- **Single source of truth:** Wiring, adding, moving, or editing nodes in the **Script Graph** pane (`ui_graph.c`) immediately emits canonical formatted `.yscript` text. Editing the text in the split **Code View** or an external editor immediately rebuilds/diffs the graph live.
- **Lossless fallback nodes:** Any hand-written syntax without a dedicated visual node (`for`, `break`, `continue`, array literals, indexing, field expressions, attributes, or recovered parse errors) renders as an inline **`Code`** or **`Expression`** node so comments, unknown syntax, and formatting are never dropped.
- **The layout is in a file of its own:** Places of nodes, collapsed state and reroutes are in a `.yscript.graph` file next to the script, so the script stays clean. Old scripts with `# @layout` comments are still read. Nodes without a place are laid out by themselves, always in the same way.
- **Color-coded sockets & safety:** Execution **Flow** wires (white) are strictly separated from typed **Data** wires (color-coded by `bool`, `int`, `float`, `Vector`, `Color`, `string`, `Entity`, `Name`, and `any`), rejecting incompatible links and Flow/Data cycles.
- **Live execution highlighting & Undo:** Clicking **Test** runs one sandboxed VM tick with a fuel budget and highlights executed nodes and connecting wires using `script_yscript_instance_exec_trace`. Connected `SCRIPT_HOST` instances drive the same live trace highlights via `script_host_exec_trace`. All graph and text edits integrate with **`yundo`** (`Ctrl+Z` / `Ctrl+Shift+Z` / `Ctrl+Y`).
- **Opt-out:** Pass `-Dscript-graph=false` (also automatically off when `-Dscript-yscript=false` or freestanding) to compile out `yscript_graph_bridge.c` and the Editor panel cleanly, leaving only the `yscript_graph_is_available()` stub.

In the graph, the wheel zooms far out and close in around the pointer. A double click on a wire, or **Reroute** in the menu on it, puts a dot there that can be dragged, to lead the wire around nodes. Dots belong to the layout, not to the script. **Arrange All Nodes** asks first, because it replaces the places that you gave the nodes.

### Writing it as text

The **Script Code** pane (**View → Script Code**) has the keys of Godot's script editor:

| Keys | What they do |
| --- | --- |
| Ctrl+Space | Complete. The list also opens while you type: up and down choose, Enter inserts, Tab replaces the rest of the word too, Escape closes it |
| Ctrl+F, Ctrl+R, F3, Shift+F3 | Find, replace, next, previous |
| Ctrl+G, Ctrl+Alt+F | Go to a line, go to a function |
| F2 | Give the name at the caret another one, everywhere in the script |
| Alt+Up, Alt+Down | Move lines |
| Ctrl+Shift+D, Ctrl+Alt+Down | Duplicate the selection, duplicate lines |
| Ctrl+Shift+K, Ctrl+Shift+J | Delete lines, join lines |
| Ctrl+K or Ctrl+/ | Comment lines, and back |
| Tab, Shift+Tab, Ctrl+I | Indent, unindent, indent as the brackets say |
| Ctrl+Enter, Ctrl+Shift+Enter | A new line below, above |
| Ctrl+X, Ctrl+C without a selection | Cut or copy the whole line |
| Alt+G, Ctrl+D | Select the word, select its next place |
| Shift+F4, Shift+F5, Shift+F6 | Upper case, lower case, capitals |
| Ctrl+Alt+T | Remove spaces at the ends of lines |
| F9, Ctrl+Shift+F9, Ctrl+. and Ctrl+, | Breakpoint on or off, remove all, next, previous |
| Ctrl+Shift+X, F10, F11, F12 | Debug, step over, step into, continue |
| Ctrl++, Ctrl+-, Ctrl+0 | Larger, smaller, normal text |

## Ahead-of-Time (AOT) Export to C / Zig

On export, `.yscript` scripts (whether written as text or authored in the Visual Script Graph) can be transpiled through `YSCRIPT_IR` into native C11 or Zig 0.17 code running behind the zero-interpreter `"yscript_aot"` backend — keeping identical semantics and byte-for-byte identical `"YSSP"` snapshots with the bytecode VM.

Configure defaults per project in `project.yproj`:

```ini
[scripting]
aot_on_export = "auto"   # "auto" (C if zig found) | "c" | "zig" | "off"
strip_interpreter_when_aot = true
```

- **Compiler detection:** probes `--zig`, `YWMAA_ZIG`, `.ywmaa/local.cfg` (`[editor]`/`[toolchain]` `zig`), `.ywmaa/toolchain/`, engine toolchain directories, and `PATH`. If `zig` is absent or `aot_on_export = "off"`, export logs a clear line and falls back to interpreted `.yscript`.
- **Interpreter stripping:** when AOT compilation succeeds and `strip_interpreter_when_aot = true`, raw `.yscript` / `.yscript.graph` files are omitted from `game.ypak` and export selects a `-no-yscript` export template (`zig build export-template -Dscript-yscript=false -Dscript-graph=false`) when available.
- **Standalone CLI:** run `zig build script-transpiler` to invoke `script_transpiler --lang=c|zig --out=<file>|--out-dir=<dir> [--bundle-out=<file>] --input <path>[=<uuid>[:<symbol>]]`.

Back to the [overview](README.md).
