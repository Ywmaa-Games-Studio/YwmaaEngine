#![no_std]

use core::panic::PanicInfo;
use core::ptr::addr_of_mut;
use ywmaa_wasm as yw;

const SPINNER_PI: f32 = core::f32::consts::PI;

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SpinnerProps {
    pub speed: f32,
    pub bob_height: f32,
    pub enabled: u8,
    pub pad: [u8; 3],
    pub label: [u8; 32],
}

const fn make_label() -> [u8; 32] {
    let src = b"spinner";
    let mut dst = [0u8; 32];
    let mut i = 0;
    while i < src.len() {
        dst[i] = src[i];
        i += 1;
    }
    dst
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SpinnerState {
    pub accum_time: f32,
    pub fixed_ticks: u32,
    pub destroyed: u32,
}

static mut G_PROPS: SpinnerProps = SpinnerProps {
    speed: 90.0,
    bob_height: 0.5,
    enabled: 1,
    pad: [0; 3],
    label: make_label(),
};

static G_DEFAULTS: SpinnerProps = SpinnerProps {
    speed: 90.0,
    bob_height: 0.5,
    enabled: 1,
    pad: [0; 3],
    label: make_label(),
};

static mut G_STATE: SpinnerState = SpinnerState {
    accum_time: 0.0,
    fixed_ticks: 0,
    destroyed: 0,
};

static S_STRUCT_NAME: &[u8] = b"SpinnerProps\0";
static S_SPEED: &[u8] = b"speed\0";
static S_SPEED_TIP: &[u8] = b"Degrees per second\0";
static S_BOB: &[u8] = b"bob_height\0";
static S_BOB_TIP: &[u8] = b"Vertical units per second\0";
static S_ENABLED: &[u8] = b"enabled\0";
static S_LABEL: &[u8] = b"label\0";

static mut G_FIELDS: [yw::PropField; 4] = [yw::PropField {
    name_ptr: 0,
    old_name_ptr: 0,
    label_ptr: 0,
    tooltip_ptr: 0,
    ty: 0,
    flags: 0,
    offset: 0,
    size: 0,
    min: 0.0,
    max: 0.0,
    step: 0.0,
}; 4];

static mut G_SCHEMA: yw::SchemaHeader = yw::SchemaHeader {
    magic: 0,
    version: 0,
    name_ptr: 0,
    struct_size: 0,
    alignment: 0,
    field_count: 0,
    fields_ptr: 0,
    reserved: 0,
};

fn init_schema() {
    unsafe {
        if G_SCHEMA.magic == yw::SCHEMA_MAGIC {
            return;
        }
        G_FIELDS[0] = yw::PropField {
            name_ptr: S_SPEED.as_ptr() as u32,
            old_name_ptr: 0,
            label_ptr: 0,
            tooltip_ptr: S_SPEED_TIP.as_ptr() as u32,
            ty: yw::PROP_F32,
            flags: yw::FLAG_ALL,
            offset: 0,
            size: 4,
            min: -720.0,
            max: 720.0,
            step: 1.0,
        };
        G_FIELDS[1] = yw::PropField {
            name_ptr: S_BOB.as_ptr() as u32,
            old_name_ptr: 0,
            label_ptr: 0,
            tooltip_ptr: S_BOB_TIP.as_ptr() as u32,
            ty: yw::PROP_F32,
            flags: yw::FLAG_ALL,
            offset: 4,
            size: 4,
            min: 0.0,
            max: 10.0,
            step: 0.1,
        };
        G_FIELDS[2] = yw::PropField {
            name_ptr: S_ENABLED.as_ptr() as u32,
            old_name_ptr: 0,
            label_ptr: 0,
            tooltip_ptr: 0,
            ty: yw::PROP_BOOL,
            flags: yw::FLAG_ALL,
            offset: 8,
            size: 1,
            min: 0.0,
            max: 0.0,
            step: 0.0,
        };
        G_FIELDS[3] = yw::PropField {
            name_ptr: S_LABEL.as_ptr() as u32,
            old_name_ptr: 0,
            label_ptr: 0,
            tooltip_ptr: 0,
            ty: yw::PROP_STRING,
            flags: yw::FLAG_ALL,
            offset: 12,
            size: 32,
            min: 0.0,
            max: 0.0,
            step: 0.0,
        };
        G_SCHEMA = yw::SchemaHeader {
            magic: yw::SCHEMA_MAGIC,
            version: yw::SCHEMA_VERSION,
            name_ptr: S_STRUCT_NAME.as_ptr() as u32,
            struct_size: core::mem::size_of::<SpinnerProps>() as u32,
            alignment: core::mem::align_of::<SpinnerProps>() as u32,
            field_count: 4,
            fields_ptr: addr_of_mut!(G_FIELDS) as u32,
            reserved: 0,
        };
    }
}

#[no_mangle]
pub extern "C" fn yscript_abi_version() -> u32 {
    yw::API_VERSION
}

#[no_mangle]
pub extern "C" fn yscript_props_schema_ptr() -> u32 {
    init_schema();
    addr_of_mut!(G_SCHEMA) as u32
}

#[no_mangle]
pub extern "C" fn yscript_props_data_ptr() -> u32 {
    addr_of_mut!(G_PROPS) as u32
}

#[no_mangle]
pub extern "C" fn yscript_props_default_ptr() -> u32 {
    (&G_DEFAULTS as *const SpinnerProps) as u32
}

#[no_mangle]
pub extern "C" fn yscript_snapshot_ptr() -> u32 {
    addr_of_mut!(G_STATE) as u32
}

#[no_mangle]
pub extern "C" fn yscript_snapshot_size() -> u32 {
    core::mem::size_of::<SpinnerState>() as u32
}

#[no_mangle]
pub extern "C" fn on_create(world: yw::World, _entity: yw::Entity) {
    yw::log_info(world, "spinner_rust ready");
}

#[no_mangle]
pub extern "C" fn on_fixed_update(_world: yw::World, _entity: yw::Entity, _fixed_dt: f32) {
    unsafe {
        if G_PROPS.enabled != 0 {
            G_STATE.fixed_ticks += 1;
        }
    }
}

#[no_mangle]
pub extern "C" fn on_update(world: yw::World, entity: yw::Entity, dt: f32) {
    unsafe {
        if G_PROPS.enabled == 0 {
            return;
        }
        G_STATE.accum_time += dt;
        let radians = G_PROPS.speed * dt * (SPINNER_PI / 180.0);
        let _ = yw::rotate_axis_angle(world, entity, 0.0, 1.0, 0.0, radians);
        let _ = yw::translate(world, entity, 0.0, G_PROPS.bob_height * dt, 0.0);
    }
}

#[no_mangle]
pub extern "C" fn on_event(_world: yw::World, _entity: yw::Entity, name: yw::Name, _sender: yw::Entity, p0: u64, _p1: u64) {
    if name == yw::name_of("boost") {
        let delta = p0 as i32;
        unsafe {
            G_PROPS.speed += delta as f32;
        }
    }
}

#[no_mangle]
pub extern "C" fn on_destroy(world: yw::World, _entity: yw::Entity) {
    unsafe {
        G_STATE.destroyed = 1;
    }
    yw::log_info(world, "spinner_rust destroyed");
}

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    core::arch::wasm32::unreachable();
}
