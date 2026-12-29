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
