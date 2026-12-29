#![no_std]
//! Guest `#![no_std]` Rust SDK for YwmaaEngine WebAssembly scripts (`wasm32-unknown-unknown`).
//! Declares all `"yhost"` engine imports and binary reflected-property schema descriptors.

pub type World = u64;
pub type Entity = u64;
pub type Name = u64;

pub const API_VERSION: u32 = 1;
pub const SCHEMA_MAGIC: u32 = 0x5957_534D;
pub const SCHEMA_VERSION: u32 = 1;

pub const PROP_BOOL: u32 = 1;
pub const PROP_I32: u32 = 2;
pub const PROP_U32: u32 = 3;
pub const PROP_I64: u32 = 4;
pub const PROP_U64: u32 = 5;
pub const PROP_F32: u32 = 6;
pub const PROP_F64: u32 = 7;
pub const PROP_VEC2: u32 = 8;
pub const PROP_VEC3: u32 = 9;
pub const PROP_VEC4: u32 = 10;
pub const PROP_QUAT: u32 = 11;
pub const PROP_COLOR: u32 = 12;
pub const PROP_STRING: u32 = 13;
pub const PROP_YNAME: u32 = 14;
pub const PROP_ASSET_ID: u32 = 15;
pub const PROP_ENTITY_HANDLE: u32 = 16;

pub const FLAG_ALL: u32 = 0x7;

pub const LOG_DEBUG: u32 = 0;
pub const LOG_INFO: u32 = 1;
pub const LOG_WARN: u32 = 2;
pub const LOG_ERROR: u32 = 3;

#[repr(C)]
#[derive(Copy, Clone)]
pub struct PropField {
    pub name_ptr: u32,
    pub old_name_ptr: u32,
    pub label_ptr: u32,
    pub tooltip_ptr: u32,
    pub ty: u32,
    pub flags: u32,
    pub offset: u32,
    pub size: u32,
    pub min: f64,
    pub max: f64,
    pub step: f64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SchemaHeader {
    pub magic: u32,
    pub version: u32,
    pub name_ptr: u32,
    pub struct_size: u32,
    pub alignment: u32,
    pub field_count: u32,
    pub fields_ptr: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct RayHit {
    pub entity: Entity,
    pub pos: [f32; 3],
    pub normal: [f32; 3],
    pub distance: f32,
    pub reserved: f32,
}

#[link(wasm_import_module = "yhost")]
extern "C" {
    pub fn yname_hash(ptr: *const u8, len: u32) -> Name;
    pub fn last_error(world: World) -> u32;

    pub fn entity_is_alive(world: World, entity: Entity) -> i32;
    pub fn entity_spawn(world: World, name: Name) -> Entity;
    pub fn entity_despawn(world: World, entity: Entity) -> i32;
    pub fn entity_name_get(world: World, entity: Entity) -> Name;
    pub fn entity_name_set(world: World, entity: Entity, name: Name) -> i32;
    pub fn entity_find_by_name(world: World, name: Name) -> Entity;
    pub fn entity_parent_set(world: World, entity: Entity, parent: Entity) -> i32;

    pub fn position_get(world: World, entity: Entity, out_xyz: *mut f32) -> i32;
    pub fn position_set(world: World, entity: Entity, x: f32, y: f32, z: f32) -> i32;
    pub fn translate(world: World, entity: Entity, dx: f32, dy: f32, dz: f32) -> i32;
    pub fn rotation_get(world: World, entity: Entity, out_xyzw: *mut f32) -> i32;
    pub fn rotation_set(world: World, entity: Entity, x: f32, y: f32, z: f32, w: f32) -> i32;
    pub fn rotate_axis_angle(world: World, entity: Entity, ax: f32, ay: f32, az: f32, angle_rad: f32) -> i32;
    pub fn scale_get(world: World, entity: Entity, out_xyz: *mut f32) -> i32;
    pub fn scale_set(world: World, entity: Entity, x: f32, y: f32, z: f32) -> i32;

    pub fn component_has(world: World, entity: Entity, comp_name: Name) -> i32;
    pub fn property_get_bytes(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_buf: *mut u8, size: u32) -> i32;
    pub fn property_set_bytes(world: World, entity: Entity, comp_name: Name, prop_name: Name, buf: *const u8, size: u32) -> i32;
    pub fn property_get_f32(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *mut f32) -> i32;
    pub fn property_set_f32(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: f32) -> i32;
    pub fn property_get_i32(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *mut i32) -> i32;
    pub fn property_set_i32(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: i32) -> i32;
    pub fn property_get_bool(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_val: *mut u8) -> i32;
    pub fn property_set_bool(world: World, entity: Entity, comp_name: Name, prop_name: Name, val: u32) -> i32;
    pub fn property_get_vec3(world: World, entity: Entity, comp_name: Name, prop_name: Name, out_xyz: *mut f32) -> i32;
    pub fn property_set_vec3(world: World, entity: Entity, comp_name: Name, prop_name: Name, x: f32, y: f32, z: f32) -> i32;

    pub fn input_action_down(world: World, ptr: *const u8, len: u32) -> i32;
    pub fn input_action_just_pressed(world: World, ptr: *const u8, len: u32) -> i32;
    pub fn input_action_just_released(world: World, ptr: *const u8, len: u32) -> i32;
    pub fn input_action_value(world: World, ptr: *const u8, len: u32) -> f32;
    pub fn input_action_vector2(world: World, ptr: *const u8, len: u32, out_xy: *mut f32) -> i32;

    pub fn physics_raycast(world: World, ox: f32, oy: f32, oz: f32, dx: f32, dy: f32, dz: f32, max_dist: f32, out_hit: *mut RayHit) -> i32;
    pub fn physics_force_add(world: World, entity: Entity, fx: f32, fy: f32, fz: f32) -> i32;
    pub fn physics_impulse_add(world: World, entity: Entity, ix: f32, iy: f32, iz: f32) -> i32;
    pub fn physics_torque_add(world: World, entity: Entity, tx: f32, ty: f32, tz: f32) -> i32;
    pub fn physics_velocity_set(world: World, entity: Entity, lx: f32, ly: f32, lz: f32, ax: f32, ay: f32, az: f32) -> i32;

    pub fn audio_play(world: World, entity: Entity) -> i32;
    pub fn audio_stop(world: World, entity: Entity) -> i32;
    pub fn audio_pause(world: World, entity: Entity, paused: u32) -> i32;
    pub fn audio_is_playing(world: World, entity: Entity) -> i32;

    pub fn event_emit(world: World, name: Name, sender: Entity, p0: u64, p1: u64) -> i32;
    pub fn log(world: World, level: u32, ptr: *const u8, len: u32) -> i32;
}

#[inline]
pub fn name_of(s: &str) -> Name {
    unsafe { yname_hash(s.as_ptr(), s.len() as u32) }
}

#[inline]
pub fn log_info(world: World, msg: &str) {
    unsafe {
        let _ = log(world, LOG_INFO, msg.as_ptr(), msg.len() as u32);
    }
}
