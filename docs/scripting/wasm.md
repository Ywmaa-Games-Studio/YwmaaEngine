# WebAssembly (C, Zig, Rust)

Sandboxed WebAssembly scripts (`.wasm`) run identically on desktop, Android, Quest, and the browser:

- **Native, Android, and Quest:** powered by vendored **WAMR** (Apache-2.0, classic pure-C interpreter) with per-module `YHEAP` memory caps and 64-bit per-call instruction fuel budgets so infinite loops and runaway allocations trap cleanly without freezing the frame or leaking host memory.
- **Web:** delegates straight to the browser's native `WebAssembly` API through `web/script_wasm.js` (zero extra runtime bytes).
- **Opt-out:** pass `-Dscript-wasm=false` to compile zero WAMR symbols into lean source builds.

All three languages talk to the engine through the same `"yhost"` handle-based import ABI (64-bit packed generational handles, never raw pointers) and export a binary reflected-property schema so the Editor Inspector, overrides, and hot-reload work identically.

## Sample projects and IDE autocomplete

Working sample projects live in `samples/wasm_scripts/`, each preconfigured for its language server:

- **C (`c_spinner/`):** uses `include/ywmaa_wasm.h`, with `.clangd` and `.ywmaa/compile_flags.txt` for automatic `clangd` completion.
- **Zig (`zig_spinner/`):** uses `zig/ywmaa_wasm.zig` wired through `build.zig` for `zls`.
- **Rust (`rust_spinner/`):** uses the `#![no_std]` path crate `rust/ywmaa_wasm` in `Cargo.toml` for `rust-analyzer`.

## C example

```c file=src/spinner.c
#include "ywmaa_wasm.h"

#define SPINNER_PI 3.14159265358979323846f

typedef struct SPINNER_PROPS {
    yw_f32 speed;
    yw_f32 bob_height;
    yw_u8 enabled;
    yw_u8 pad[3];
    char label[32];
} SPINNER_PROPS;

static SPINNER_PROPS g_props = {
    .speed = 90.0f,
    .bob_height = 0.5f,
    .enabled = 1,
    .pad = {0, 0, 0},
    .label = "spinner",
};

static const SPINNER_PROPS g_defaults = {
    .speed = 90.0f,
    .bob_height = 0.5f,
    .enabled = 1,
    .pad = {0, 0, 0},
    .label = "spinner",
};

typedef struct SPINNER_STATE {
    yw_f32 accum_time;
    yw_u32 fixed_ticks;
    yw_u32 destroyed;
} SPINNER_STATE;

static SPINNER_STATE g_state = {0};

static const YW_PROP_FIELD g_fields[4] = {
    {
        .name_ptr = 0,
        .label_ptr = 0,
        .tooltip_ptr = 0,
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, speed),
        .size = sizeof(yw_f32),
        .min = -720.0,
        .max = 720.0,
        .step = 1.0,
    },
    {
        .type = YW_PROP_F32,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, bob_height),
        .size = sizeof(yw_f32),
        .min = 0.0,
        .max = 10.0,
        .step = 0.1,
    },
    {
        .type = YW_PROP_BOOL,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, enabled),
        .size = sizeof(yw_u8),
    },
    {
        .type = YW_PROP_STRING,
        .flags = YW_FLAG_ALL,
        .offset = (yw_u32)offsetof(SPINNER_PROPS, label),
        .size = 32U,
    },
};

static YW_PROP_FIELD g_fields_rt[4];
static YW_SCHEMA_HEADER g_schema;

static void init_schema(void) {
    if (g_schema.magic == YW_SCHEMA_MAGIC) return;
    for (yw_u32 i = 0; i < 4U; ++i) g_fields_rt[i] = g_fields[i];
    g_fields_rt[0].name_ptr = (yw_u32)(uintptr_t)"speed";
    g_fields_rt[0].tooltip_ptr = (yw_u32)(uintptr_t)"Degrees per second";
    g_fields_rt[1].name_ptr = (yw_u32)(uintptr_t)"bob_height";
    g_fields_rt[1].tooltip_ptr = (yw_u32)(uintptr_t)"Vertical units per second";
    g_fields_rt[2].name_ptr = (yw_u32)(uintptr_t)"enabled";
    g_fields_rt[3].name_ptr = (yw_u32)(uintptr_t)"label";

    g_schema.magic = YW_SCHEMA_MAGIC;
    g_schema.version = YW_SCHEMA_VERSION;
    g_schema.name_ptr = (yw_u32)(uintptr_t)"SpinnerProps";
    g_schema.struct_size = (yw_u32)sizeof(SPINNER_PROPS);
    g_schema.alignment = (yw_u32)_Alignof(SPINNER_PROPS);
    g_schema.field_count = 4U;
    g_schema.fields_ptr = (yw_u32)(uintptr_t)g_fields_rt;
}

YW_EXPORT yw_u32 yscript_abi_version(void) {
    return YW_API_VERSION;
}

YW_EXPORT yw_u32 yscript_props_schema_ptr(void) {
    init_schema();
    return (yw_u32)(uintptr_t)&g_schema;
}

YW_EXPORT yw_u32 yscript_props_data_ptr(void) {
    return (yw_u32)(uintptr_t)&g_props;
}

YW_EXPORT yw_u32 yscript_props_default_ptr(void) {
    return (yw_u32)(uintptr_t)&g_defaults;
}

YW_EXPORT yw_u32 yscript_snapshot_ptr(void) {
    return (yw_u32)(uintptr_t)&g_state;
}

YW_EXPORT yw_u32 yscript_snapshot_size(void) {
    return (yw_u32)sizeof(SPINNER_STATE);
}

YW_EXPORT void on_create(yw_world world, yw_entity entity) {
    (void)entity;
    yw_log_info(world, "spinner_c ready");
}

YW_EXPORT void on_fixed_update(yw_world world, yw_entity entity, yw_f32 fixed_dt) {
    (void)world;
    (void)entity;
    (void)fixed_dt;
    if (g_props.enabled) {
        g_state.fixed_ticks += 1U;
    }
}

YW_EXPORT void on_update(yw_world world, yw_entity entity, yw_f32 dt) {
    if (!g_props.enabled) return;
    g_state.accum_time += dt;
    yw_f32 radians = g_props.speed * dt * (SPINNER_PI / 180.0f);
    (void)yhost_rotate_axis_angle(world, entity, 0.0f, 1.0f, 0.0f, radians);
    (void)yhost_translate(world, entity, 0.0f, g_props.bob_height * dt, 0.0f);
}

YW_EXPORT void on_event(yw_world world, yw_entity entity, yw_name name, yw_entity sender, yw_u64 p0, yw_u64 p1) {
    (void)world;
    (void)entity;
    (void)sender;
    (void)p1;
    if (name == yw_name_of("boost")) {
        g_props.speed += (yw_f32)(yw_i32)p0;
    }
}

YW_EXPORT void on_destroy(yw_world world, yw_entity entity) {
    (void)entity;
    g_state.destroyed = 1U;
    yw_log_info(world, "spinner_c destroyed");
}
```

## Zig example

```zig file=src/spinner.zig
const yw = @import("ywmaa_wasm");

const SPINNER_PI: f32 = 3.14159265358979323846;

const SpinnerProps = extern struct {
    speed: f32 = 90.0,
    bob_height: f32 = 0.5,
    enabled: u8 = 1,
    pad: [3]u8 = .{ 0, 0, 0 },
    label: [32]u8 = makeLabel("spinner"),
};

fn makeLabel(comptime text: []const u8) [32]u8 {
    var buf: [32]u8 = @splat(0);
    for (text, 0..) |c, i| buf[i] = c;
    return buf;
}

const SpinnerState = extern struct {
    accum_time: f32 = 0.0,
    fixed_ticks: u32 = 0,
    destroyed: u32 = 0,
};

var g_props: SpinnerProps = .{};
const g_defaults: SpinnerProps = .{};
var g_state: SpinnerState = .{};

var g_fields: [4]yw.PropField = undefined;
var g_schema: yw.SchemaHeader = .{
    .magic = 0,
    .name_ptr = 0,
    .struct_size = 0,
    .alignment = 0,
    .field_count = 0,
    .fields_ptr = 0,
};

fn initSchema() void {
    if (g_schema.magic == yw.SCHEMA_MAGIC) return;
    g_fields = .{
        .{
            .name_ptr = yw.ptrInt("speed"),
            .tooltip_ptr = yw.ptrInt("Degrees per second"),
            .type = @intFromEnum(yw.PropType.f32),
            .flags = yw.FLAG_ALL,
            .offset = @offsetOf(SpinnerProps, "speed"),
            .size = @sizeOf(f32),
            .min = -720.0,
            .max = 720.0,
            .step = 1.0,
        },
        .{
            .name_ptr = yw.ptrInt("bob_height"),
            .tooltip_ptr = yw.ptrInt("Vertical units per second"),
            .type = @intFromEnum(yw.PropType.f32),
            .flags = yw.FLAG_ALL,
            .offset = @offsetOf(SpinnerProps, "bob_height"),
            .size = @sizeOf(f32),
            .min = 0.0,
            .max = 10.0,
            .step = 0.1,
        },
        .{
            .name_ptr = yw.ptrInt("enabled"),
            .type = @intFromEnum(yw.PropType.bool),
            .flags = yw.FLAG_ALL,
            .offset = @offsetOf(SpinnerProps, "enabled"),
            .size = @sizeOf(u8),
        },
        .{
            .name_ptr = yw.ptrInt("label"),
            .type = @intFromEnum(yw.PropType.string),
            .flags = yw.FLAG_ALL,
            .offset = @offsetOf(SpinnerProps, "label"),
            .size = 32,
        },
    };
    g_schema = .{
        .magic = yw.SCHEMA_MAGIC,
        .version = yw.SCHEMA_VERSION,
        .name_ptr = yw.ptrInt("SpinnerProps"),
        .struct_size = @sizeOf(SpinnerProps),
        .alignment = @alignOf(SpinnerProps),
        .field_count = g_fields.len,
        .fields_ptr = yw.ptrInt(&g_fields[0]),
    };
}

export fn yscript_abi_version() u32 {
    return yw.API_VERSION;
}

export fn yscript_props_schema_ptr() u32 {
    initSchema();
    return yw.ptrInt(&g_schema);
}

export fn yscript_props_data_ptr() u32 {
    return yw.ptrInt(&g_props);
}

export fn yscript_props_default_ptr() u32 {
    return yw.ptrInt(&g_defaults);
}

export fn yscript_snapshot_ptr() u32 {
    return yw.ptrInt(&g_state);
}

export fn yscript_snapshot_size() u32 {
    return @sizeOf(SpinnerState);
}

export fn on_create(world: yw.World, entity: yw.Entity) void {
    _ = entity;
    yw.logInfo(world, "spinner_zig ready");
}

export fn on_fixed_update(world: yw.World, entity: yw.Entity, fixed_dt: f32) void {
    _ = world;
    _ = entity;
    _ = fixed_dt;
    if (g_props.enabled != 0) {
        g_state.fixed_ticks += 1;
    }
}

export fn on_update(world: yw.World, entity: yw.Entity, dt: f32) void {
    if (g_props.enabled == 0) return;
    g_state.accum_time += dt;
    const radians = g_props.speed * dt * (SPINNER_PI / 180.0);
    _ = yw.rotate_axis_angle(world, entity, 0.0, 1.0, 0.0, radians);
    _ = yw.translate(world, entity, 0.0, g_props.bob_height * dt, 0.0);
}

export fn on_event(world: yw.World, entity: yw.Entity, name: yw.Name, sender: yw.Entity, p0: u64, p1: u64) void {
    _ = world;
    _ = entity;
    _ = sender;
    _ = p1;
    if (name == yw.nameOf("boost")) {
        const delta: i32 = @truncate(@as(i64, @bitCast(p0)));
        g_props.speed += @floatFromInt(delta);
    }
}

export fn on_destroy(world: yw.World, entity: yw.Entity) void {
    _ = entity;
    g_state.destroyed = 1;
    yw.logInfo(world, "spinner_zig destroyed");
}
```

## Rust example

See `samples/wasm_scripts/rust_spinner/src/lib.rs` (built with `ywmaa_wasm` as a `#![no_std]` `cdylib` targeting `wasm32-unknown-unknown`).

## Sandbox limits & hot-reload

- **Memory cap:** set `YSCRIPT_MODULE_DESC.memory_cap_bytes` (default 4 MiB). Modules declaring initial memory above the cap fail to load with `YSCRIPT_ERR_NO_MEMORY`, and runtime `memory.grow` past the cap fails cleanly inside linear memory without exceeding the per-module `YHEAP` budget.
- **Instruction fuel:** set `YSCRIPT_MODULE_DESC.tick_fuel_budget` (default 1,000,000). Infinite loops trap with `YSCRIPT_ERR_FUEL_EXHAUSTED` and leave the host runtime healthy.
- **Capabilities:** every `"yhost"` import checks the module's granted `YSCRIPT_CAPABILITIES` bitmask and records `YSCRIPT_ERR_CAPABILITY_DENIED` on denial.
- **Hot-reload:** calling `yscript_module_reload` keeps live `YSCRIPT_INSTANCE_HANDLE` values valid, migrates reflected fields through `ystruct_convert` (including `.old_name` renames and numeric conversions), and leaves the previous module intact if the replacement fails to load.
- **Snapshots:** `yscript_instance_snapshot_save` and `yscript_instance_snapshot_restore` serialize either the optional guest snapshot slice (`yscript_snapshot_ptr` / `yscript_snapshot_size`) or the full linear memory for deterministic rollback and savegames.

Back to the [overview](README.md).
