//! Pure-Zig runtime ABI mirror for YScript AOT-transpiled modules (`yscript_aot.h`).
//! Zero `@cImport` dependencies so generated `.zig` scripts compile cleanly with any Zig target.

pub const YSCRIPT_AOT_API_VERSION: u32 = 1;

pub const E_YSCRIPT_STATUS = u32;
pub const YSCRIPT_OK: E_YSCRIPT_STATUS = 0;
pub const YSCRIPT_ERR_RUNTIME_TRAP: E_YSCRIPT_STATUS = 9;

pub const YSAOT_STR_FLAG_GLOBAL: u32 = 0x80000000;
pub const YSAOT_STR_FLAG_CONST: u32 = 0x40000000;
pub const YSAOT_ARR_FLAG_GLOBAL: u32 = 0x80000000;

pub const YSCRIPT_TYPE_VOID: u32 = 0;
pub const YSCRIPT_TYPE_BOOL: u32 = 1;
pub const YSCRIPT_TYPE_I32: u32 = 2;
pub const YSCRIPT_TYPE_I64: u32 = 3;
pub const YSCRIPT_TYPE_F32: u32 = 4;
pub const YSCRIPT_TYPE_F64: u32 = 5;
pub const YSCRIPT_TYPE_VEC2: u32 = 6;
pub const YSCRIPT_TYPE_VEC3: u32 = 7;
pub const YSCRIPT_TYPE_VEC4: u32 = 8;
pub const YSCRIPT_TYPE_QUAT: u32 = 9;
pub const YSCRIPT_TYPE_COLOR: u32 = 10;
pub const YSCRIPT_TYPE_STRING: u32 = 11;
pub const YSCRIPT_TYPE_ENTITY: u32 = 12;
pub const YSCRIPT_TYPE_NAME: u32 = 13;
pub const YSCRIPT_TYPE_ARRAY: u32 = 14;

pub const AssetId = extern struct {
    lo: u64 = 0,
    hi: u64 = 0,
};

pub const EntityHandle = extern struct {
    index: u32 = 0,
    generation: u32 = 0,
};

pub const YsaotValPayload = extern union {
    b: u8,
    i: i64,
    f: f64,
    u: u64,
    vec: [4]f32,
    entity: EntityHandle,
    name: u64,
    str_id: u32,
    arr_id: u32,
};

pub const YsaotVal = extern struct {
    type: u8 = 0,
    pad: [7]u8 = @splat(0),
    as: YsaotValPayload = .{ .u = 0 },
};

pub const YscriptCallArgs = extern struct {
    world: EntityHandle,
    entity: EntityHandle,
    delta_time: f32,
    pad0: u32 = 0,
    time: f64,
    tick: u64,
    event: ?*const anyopaque,
    fuel_budget: u64,
};

pub const Allocator = extern struct {
    vtable: ?*const anyopaque = null,
    context: ?*anyopaque = null,
    default_tag: u8 = 0,
    pad0: [7]u8 = @splat(0),
};

pub const YsaotCtx = extern struct {
    base_alloc: Allocator,
    mod: ?*const YscriptAotModule,
    entity: EntityHandle,
    memory_cap_bytes: u64,
    memory_used_bytes: u64,
    memory_peak_bytes: u64,
    max_call_depth: u32,
    call_depth: u32,
    initialized: u8,
    pad0: [7]u8 = @splat(0),
    globals: [*]YsaotVal,
    global_count: u32,
    pad1: u32 = 0,
    global_strings: ?*anyopaque,
    global_arrays: ?*anyopaque,
    temp_strings: ?*anyopaque,
    temp_str_count: u32,
    temp_str_cap: u32,
    temp_arrays: ?*anyopaque,
    temp_arr_count: u32,
    temp_arr_cap: u32,
};

pub const YscriptAotGlobalDesc = extern struct {
    name: [*:0]const u8,
    type: u32,
    is_const: u8 = 0,
    hidden: u8 = 0,
    is_readonly: u8 = 0,
    has_default: u8 = 0,
    default_b: u8 = 0,
    pad0: [7]u8 = @splat(0),
    default_i: i64 = 0,
    default_f: f64 = 0.0,
    default_u: u64 = 0,
    default_vec: [4]f32 = @splat(0.0),
    default_str: ?[*:0]const u8 = null,
};

pub const YscriptAotPropMap = extern struct {
    global_idx: u32,
    offset: u32,
    size: u32,
    type: u32,
};

pub const YpropertyDesc = extern struct {
    name: [*:0]const u8,
    old_name: ?[*:0]const u8 = null,
    label: ?[*:0]const u8 = null,
    tooltip: ?[*:0]const u8 = null,
    type: u32,
    flags: u32,
    offset: u32,
    size: u32,
    min: f64 = 0.0,
    max: f64 = 0.0,
    step: f64 = 0.0,
    asset_type: u32 = 0,
    value_count: u32 = 0,
    values: ?*const anyopaque = null,
    structure: ?*const anyopaque = null,
    element: ?*const anyopaque = null,
    count_offset: u32 = 0,
    pad0: u32 = 0,
};

pub const YstructDesc = extern struct {
    name: [*:0]const u8,
    size: u32,
    alignment: u32,
    property_count: u32,
    pad0: u32 = 0,
    properties: [*]const YpropertyDesc,
    default_value: ?*const anyopaque,
};

pub const YscriptAotExecFn = *const fn (
    host: *const YscriptAotHostApi,
    ctx: *YsaotCtx,
    call_args: *const YscriptCallArgs,
    func_idx: u32,
    args: ?[*]const YsaotVal,
    arg_count: u32,
    out_ret: *YsaotVal,
) callconv(.c) E_YSCRIPT_STATUS;

pub const YscriptAotModule = extern struct {
    api_version: u32,
    pad0: u32 = 0,
    asset_id: AssetId,
    path: ?[*:0]const u8,
    name: ?[*:0]const u8,
    const_strings: ?[*]const [*:0]const u8,
    const_string_lens: ?[*]const u32,
    const_string_count: u32,
    global_count: u32,
    globals: ?[*]const YscriptAotGlobalDesc,
    schema: ?*const YstructDesc,
    prop_maps: ?[*]const YscriptAotPropMap,
    prop_count: u32,
    init_func: i32,
    lifecycle_funcs: [5]i32,
    pad1: u32 = 0,
    exec_func: YscriptAotExecFn,
};

pub const YscriptAotHostApi = extern struct {
    api_version: u32,
    reserved: u32,
    binary: *const fn (*YsaotCtx, u32, YsaotVal, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    unary_neg: *const fn (*YsaotCtx, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    unary_not: *const fn (*YsaotCtx, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    cast: *const fn (*YsaotCtx, u32, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    global_set: *const fn (*YsaotCtx, u32, YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    array_new: *const fn (*YsaotCtx, ?[*]const YsaotVal, u32, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    array_get: *const fn (*YsaotCtx, YsaotVal, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    array_set: *const fn (*YsaotCtx, YsaotVal, YsaotVal, YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    array_len: *const fn (*YsaotCtx, YsaotVal, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    array_push: *const fn (*YsaotCtx, YsaotVal, YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    call_host: *const fn (*YsaotCtx, *const YscriptCallArgs, u32, ?[*]const YsaotVal, u32, *YsaotVal) callconv(.c) E_YSCRIPT_STATUS,
    as_bool: *const fn (YsaotVal) callconv(.c) u8,
    as_f64: *const fn (YsaotVal) callconv(.c) f64,
    as_i64: *const fn (YsaotVal) callconv(.c) i64,
    registry_add: *const fn (*const YscriptAotModule) callconv(.c) u8,
    registry_remove: *const fn (*const YscriptAotModule) callconv(.c) void,
};

comptime {
    if (@sizeOf(YsaotVal) != 24) @compileError("YsaotVal must be 24 bytes");
    if (@alignOf(YsaotVal) != 8) @compileError("YsaotVal must be 8-byte aligned");
    if (@sizeOf(AssetId) != 16) @compileError("AssetId must be 16 bytes");
    if (@sizeOf(EntityHandle) != 8) @compileError("EntityHandle must be 8 bytes");
    if (@sizeOf(Allocator) != 24) @compileError("Allocator must be 24 bytes");
    if (@sizeOf(YscriptCallArgs) != 56) @compileError("YscriptCallArgs must be 56 bytes");
    if (@offsetOf(YsaotCtx, "call_depth") != 68) @compileError("YsaotCtx.call_depth offset mismatch");
    if (@offsetOf(YsaotCtx, "globals") != 80) @compileError("YsaotCtx.globals offset mismatch");
}

pub inline fn valVoid() YsaotVal {
    return .{};
}

pub inline fn constBool(b: bool) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_BOOL), .as = .{ .b = if (b) 1 else 0 } };
}

pub inline fn constI32(i: i32) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_I32), .as = .{ .i = i } };
}

pub inline fn constI64(i: i64) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_I64), .as = .{ .i = i } };
}

pub inline fn constF32(f: f64) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_F32), .as = .{ .f = f } };
}

pub inline fn constF64(f: f64) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_F64), .as = .{ .f = f } };
}

pub inline fn constStr(string_id: u32) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_STRING), .as = .{ .str_id = YSAOT_STR_FLAG_CONST | string_id } };
}

pub inline fn valEntity(h: EntityHandle) YsaotVal {
    return .{ .type = @intCast(YSCRIPT_TYPE_ENTITY), .as = .{ .entity = h } };
}

pub inline fn asBool(v: YsaotVal) bool {
    return switch (v.type) {
        YSCRIPT_TYPE_BOOL => v.as.b != 0,
        YSCRIPT_TYPE_I32, YSCRIPT_TYPE_I64 => v.as.i != 0,
        YSCRIPT_TYPE_F32, YSCRIPT_TYPE_F64 => v.as.f != 0.0,
        YSCRIPT_TYPE_ENTITY => v.as.entity.generation != 0,
        else => false,
    };
}

pub inline fn asF64(v: YsaotVal) f64 {
    return switch (v.type) {
        YSCRIPT_TYPE_F32, YSCRIPT_TYPE_F64 => v.as.f,
        YSCRIPT_TYPE_I32, YSCRIPT_TYPE_I64 => @floatFromInt(v.as.i),
        YSCRIPT_TYPE_BOOL => if (v.as.b != 0) 1.0 else 0.0,
        else => 0.0,
    };
}

pub inline fn makeVec(vec_type: u32, args: []const YsaotVal) YsaotVal {
    var v: YsaotVal = .{ .type = @intCast(vec_type), .as = .{ .vec = .{ 0.0, 0.0, 0.0, 0.0 } } };
    if (vec_type == YSCRIPT_TYPE_QUAT or vec_type == YSCRIPT_TYPE_COLOR) v.as.vec[3] = 1.0;
    const n = @min(args.len, 4);
    var i: usize = 0;
    while (i < n) : (i += 1) {
        v.as.vec[i] = @floatCast(asF64(args[i]));
    }
    return v;
}

pub inline fn fieldGet(obj: YsaotVal, idx: u32) YsaotVal {
    const i: usize = if (idx < 4) idx else 0;
    return .{ .type = @intCast(YSCRIPT_TYPE_F32), .as = .{ .f = @floatCast(obj.as.vec[i]) } };
}

pub inline fn fieldSet(obj: *YsaotVal, idx: u32, val: YsaotVal) void {
    const i: usize = if (idx < 4) idx else 0;
    obj.as.vec[i] = @floatCast(asF64(val));
}
