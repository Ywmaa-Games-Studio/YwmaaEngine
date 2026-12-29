//! Guest Zig SDK for YwmaaEngine WebAssembly scripts (wasm32-freestanding).
//! Provides typed `extern "yhost"` imports, handle aliases, and binary schema structs.

pub const World = u64;
pub const Entity = u64;
pub const Name = u64;

pub const API_VERSION: u32 = 1;
pub const SCHEMA_MAGIC: u32 = 0x5957534D;
pub const SCHEMA_VERSION: u32 = 1;

pub const PropType = enum(u32) {
    bool = 1,
    i32 = 2,
    u32 = 3,
    i64 = 4,
    u64 = 5,
    f32 = 6,
    f64 = 7,
    vec2 = 8,
    vec3 = 9,
    vec4 = 10,
    quat = 11,
    color = 12,
    string = 13,
    yname = 14,
    asset_id = 15,
    entity_handle = 16,
};

pub const FLAG_SERIALIZE: u32 = 0x1;
pub const FLAG_INSPECT: u32 = 0x2;
pub const FLAG_NETWORK: u32 = 0x4;
pub const FLAG_READONLY: u32 = 0x8;
pub const FLAG_ALL: u32 = 0x7;

pub const LOG_DEBUG: u32 = 0;
pub const LOG_INFO: u32 = 1;
pub const LOG_WARN: u32 = 2;
pub const LOG_ERROR: u32 = 3;

pub const PropField = extern struct {
    name_ptr: u32 = 0,
    old_name_ptr: u32 = 0,
    label_ptr: u32 = 0,
    tooltip_ptr: u32 = 0,
    type: u32,
    flags: u32 = FLAG_ALL,
    offset: u32,
    size: u32,
    min: f64 = 0,
    max: f64 = 0,
    step: f64 = 0,
};

pub const SchemaHeader = extern struct {
    magic: u32 = SCHEMA_MAGIC,
    version: u32 = SCHEMA_VERSION,
    name_ptr: u32,
    struct_size: u32,
    alignment: u32,
    field_count: u32,
    fields_ptr: u32,
    reserved: u32 = 0,
};

pub const RayHit = extern struct {
    entity: Entity,
    pos: [3]f32,
    normal: [3]f32,
    distance: f32,
    reserved: f32,
};

pub extern "yhost" fn yname_hash(ptr: [*]const u8, len: u32) Name;
pub extern "yhost" fn last_error(world: World) u32;

pub extern "yhost" fn entity_is_alive(world: World, entity: Entity) i32;
pub extern "yhost" fn entity_spawn(world: World, name: Name) Entity;
pub extern "yhost" fn entity_despawn(world: World, entity: Entity) i32;
pub extern "yhost" fn entity_name_get(world: World, entity: Entity) Name;
pub extern "yhost" fn entity_name_set(world: World, entity: Entity, name: Name) i32;
pub extern "yhost" fn entity_find_by_name(world: World, name: Name) Entity;
pub extern "yhost" fn entity_parent_set(world: World, entity: Entity, parent: Entity) i32;

pub extern "yhost" fn position_get(world: World, entity: Entity, out_xyz: *[3]f32) i32;
pub extern "yhost" fn position_set(world: World, entity: Entity, x: f32, y: f32, z: f32) i32;
pub extern "yhost" fn translate(world: World, entity: Entity, dx: f32, dy: f32, dz: f32) i32;
pub extern "yhost" fn rotation_get(world: World, entity: Entity, out_xyzw: *[4]f32) i32;
pub extern "yhost" fn rotation_set(world: World, entity: Entity, x: f32, y: f32, z: f32, w: f32) i32;
pub extern "yhost" fn rotate_axis_angle(world: World, entity: Entity, ax: f32, ay: f32, az: f32, angle_rad: f32) i32;
pub extern "yhost" fn scale_get(world: World, entity: Entity, out_xyz: *[3]f32) i32;
pub extern "yhost" fn scale_set(world: World, entity: Entity, x: f32, y: f32, z: f32) i32;

pub extern "yhost" fn component_has(world: World, entity: Entity, comp_name: Name) i32;
pub extern "yhost" fn property_get_bytes(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_buf: [*]u8, size: u32) i32;
pub extern "yhost" fn property_set_bytes(world: World, entity: Entity, comp_name: Name, prop_name: Name, buf: [*]const u8, size: u32) i32;
pub extern "yhost" fn property_get_f32(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *f32) i32;
pub extern "yhost" fn property_set_f32(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: f32) i32;
pub extern "yhost" fn property_get_i32(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *i32) i32;
pub extern "yhost" fn property_set_i32(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: i32) i32;
pub extern "yhost" fn property_get_bool(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *u8) i32;
pub extern "yhost" fn property_set_bool(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: u32) i32;
pub extern "yhost" fn property_get_vec3(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_xyz: *[3]f32) i32;
pub extern "yhost" fn property_set_vec3(world: World, entity: Entity, comp_name: Name, prop_name: Name, x: f32, y: f32, z: f32) i32;

pub extern "yhost" fn input_action_down(world: World, ptr: [*]const u8, len: u32) i32;
pub extern "yhost" fn input_action_just_pressed(world: World, ptr: [*]const u8, len: u32) i32;
pub extern "yhost" fn input_action_just_released(world: World, ptr: [*]const u8, len: u32) i32;
pub extern "yhost" fn input_action_value(world: World, ptr: [*]const u8, len: u32) f32;
pub extern "yhost" fn input_action_vector2(world: World, ptr: [*]const u8, len: u32, out_xy: *[2]f32) i32;

pub extern "yhost" fn physics_raycast(world: World, ox: f32, oy: f32, oz: f32, dx: f32, dy: f32, dz: f32, max_dist: f32, out_hit: *RayHit) i32;
pub extern "yhost" fn physics_force_add(world: World, entity: Entity, fx: f32, fy: f32, fz: f32) i32;
pub extern "yhost" fn physics_impulse_add(world: World, entity: Entity, ix: f32, iy: f32, iz: f32) i32;
pub extern "yhost" fn physics_torque_add(world: World, entity: Entity, tx: f32, ty: f32, tz: f32) i32;
pub extern "yhost" fn physics_velocity_set(world: World, entity: Entity, lx: f32, ly: f32, lz: f32, ax: f32, ay: f32, az: f32) i32;

pub extern "yhost" fn audio_play(world: World, entity: Entity) i32;
pub extern "yhost" fn audio_stop(world: World, entity: Entity) i32;
pub extern "yhost" fn audio_pause(world: World, entity: Entity, paused: u32) i32;
pub extern "yhost" fn audio_is_playing(world: World, entity: Entity) i32;

pub extern "yhost" fn event_emit(world: World, name: Name, sender: Entity, p0: u64, p1: u64) i32;
pub extern "yhost" fn log(world: World, level: u32, ptr: [*]const u8, len: u32) i32;

pub inline fn nameOf(comptime text: []const u8) Name {
    return yname_hash(text.ptr, text.len);
}

pub inline fn logInfo(world: World, msg: []const u8) void {
    _ = log(world, LOG_INFO, msg.ptr, @intCast(msg.len));
}

pub inline fn ptrInt(ptr: anytype) u32 {
    return @intCast(@intFromPtr(ptr));
}
