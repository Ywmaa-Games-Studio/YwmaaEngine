//! First-party Zig SDK for YwmaaEngine game libraries.
//!
//! Provides comptime `@typeInfo` reflection generating `YSTRUCT_DESC` / `YPROPERTY_DESC`
//! directly from Zig `extern struct`s, typed ECS query iterators with automatic `dirty`
//! tagging for mutable `Transform` queries, transform helpers, `log.*` formatting, and
//! `exportGame(...)` wiring for `<lib_name>_create`.
//!
//! Raw C access remains available through `ywmaa.c` (`@import("engine")`).

const std = @import("std");
pub const c = @import("engine");

// ---- Core type aliases ----

pub const World = c.YWORLD;
pub const SceneTree = c.SCENE_TREE;
pub const Entity = c.ENTITY_HANDLE;
pub const ComponentId = c.COMPONENT_ID;
pub const Transform = c.TRANSFORM_COMP;
pub const Vec2 = c.Vector2;
pub const Vec3 = c.Vector3;
pub const Vec4 = c.Vector4;
pub const Quat = c.Quaternion;
pub const Color = c.Color;
pub const AssetId = c.ASSET_ID;
pub const YName = c.yname;
pub const GameLib = c.GAME_LIB;
pub const PropFlags = c.YPROPERTY_FLAGS;
pub const EngineVersion = c.YENGINE_VERSION;
pub const SemVer = c.YSEMVER;
pub const VersionCompat = c.E_YVERSION_COMPAT;

pub const version_major: u32 = c.YVERSION_MAJOR;
pub const version_minor: u32 = c.YVERSION_MINOR;
pub const version_patch: u32 = c.YVERSION_PATCH;
pub const version_string: [:0]const u8 = c.YVERSION;

pub fn engineVersion() EngineVersion {
    return c.yengine_version();
}

pub fn engineVersionString() [:0]const u8 {
    return std.mem.span(c.yengine_version_string());
}

pub const invalid_entity: Entity = .{ .index = 0, .generation = 0 };
pub const invalid_component: ComponentId = c.COMPONENT_ID_INVALID;

// ---- Math & Transform helpers ----

pub fn vec2(x: f32, y: f32) Vec2 {
    return .{ .unnamed_0 = .{ .unnamed_0 = .{ .x = x, .y = y } } };
}

pub fn vec3(x: f32, y: f32, z: f32) Vec3 {
    return .{ .unnamed_0 = .{ .unnamed_0 = .{ .x = x, .y = y, .z = z } } };
}

pub fn vec4(x: f32, y: f32, z: f32, w: f32) Vec4 {
    return .{ .unnamed_0 = .{ .unnamed_0 = .{ .x = x, .y = y, .z = z, .w = w } } };
}

pub fn move(transform: *Transform, delta: Vec3) void {
    transform.position = c.Vector3_add(transform.position, delta);
}

pub fn rotateAxis(transform: *Transform, axis: Vec3, angle_radians: f32) void {
    const turn = c.Quaternion_from_axis_angle(axis, angle_radians, true);
    transform.rotation = c.Quaternion_multiply(turn, transform.rotation);
}

pub fn rotateY(transform: *Transform, degrees: f32) void {
    rotateAxis(transform, c.Vector3_up(), c.deg_to_rad(degrees));
}

// ---- Logging helpers ----

pub const log = struct {
    fn emit(level: c.E_LOG_LEVEL, comptime fmt: []const u8, args: anytype) void {
        var buf: [1024]u8 = undefined;
        const msg = std.fmt.bufPrint(buf[0 .. buf.len - 1], fmt, args) catch buf[0..0];
        buf[msg.len] = 0;
        c.log_output(level, "%s", buf[0..msg.len :0].ptr);
    }

    pub fn debug(comptime fmt: []const u8, args: anytype) void {
        emit(c.LOG_LEVEL_DEBUG, fmt, args);
    }

    pub fn info(comptime fmt: []const u8, args: anytype) void {
        emit(c.LOG_LEVEL_INFO, fmt, args);
    }

    pub fn warn(comptime fmt: []const u8, args: anytype) void {
        emit(c.LOG_LEVEL_WARNING, fmt, args);
    }

    pub fn err(comptime fmt: []const u8, args: anytype) void {
        emit(c.LOG_LEVEL_ERROR, fmt, args);
    }
};

// ---- Marker wrapper for mutable query terms ----

pub fn Mut(comptime T: type) type {
    return struct {
        pub const ywmaa_is_mut = true;
        pub const Inner = T;
    };
}

fn isMutTerm(comptime Term: type) bool {
    return @hasDecl(Term, "ywmaa_is_mut") and Term.ywmaa_is_mut;
}

fn unwrapTerm(comptime Term: type) type {
    return if (isMutTerm(Term)) Term.Inner else Term;
}

// ---- Component ID registry ----

fn ComponentStorage(comptime T: type) type {
    return struct {
        pub var id: c.COMPONENT_ID = c.COMPONENT_ID_INVALID;
        const _keep_unique = T;
    };
}

pub fn componentId(comptime T: type) ComponentId {
    return ComponentStorage(T).id;
}

pub fn registerComponent(world: *World, comptime T: type) bool {
    const desc = componentDesc(T);
    const id = c.yworld_component_register(world, &desc);
    ComponentStorage(T).id = id;
    return id != c.COMPONENT_ID_INVALID;
}

// ---- Comptime @typeInfo reflection ----

fn shortTypeName(comptime T: type) [:0]const u8 {
    if (@hasDecl(T, "component_name")) {
        return T.component_name;
    }
    const full = @typeName(T);
    comptime var last_dot: ?usize = null;
    inline for (full, 0..) |ch, i| {
        if (ch == '.') last_dot = i;
    }
    if (last_dot) |idx| {
        return full[idx + 1 .. :0];
    }
    return full;
}

fn optionalCStr(comptime value: anytype) [*c]const u8 {
    const V = @TypeOf(value);
    if (V == @TypeOf(null)) return null;
    if (@typeInfo(V) == .optional) {
        if (value) |s| return @as([:0]const u8, s).ptr;
        return null;
    }
    return @as([:0]const u8, value).ptr;
}

fn getFieldMeta(comptime T: type, comptime field_name: [:0]const u8) FieldMeta {
    var meta: FieldMeta = .{};
    if (!@hasDecl(T, "fields")) return meta;
    const F = @TypeOf(T.fields);
    if (!@hasField(F, field_name)) return meta;
    const cfg = @field(T.fields, field_name);
    const C = @TypeOf(cfg);
    if (@hasField(C, "tooltip")) meta.tooltip = cfg.tooltip;
    if (@hasField(C, "label")) meta.label = cfg.label;
    if (@hasField(C, "old_name")) meta.old_name = cfg.old_name;
    if (@hasField(C, "min")) meta.min = @floatCast(cfg.min);
    if (@hasField(C, "max")) meta.max = @floatCast(cfg.max);
    if (@hasField(C, "step")) meta.step = @floatCast(cfg.step);
    if (@hasField(C, "flags")) meta.flags = @intCast(cfg.flags);
    if (@hasField(C, "asset_type")) meta.asset_type = @intCast(cfg.asset_type);
    if (@hasField(C, "as_color")) meta.as_color = cfg.as_color;
    if (@hasField(C, "as_quat")) meta.as_quat = cfg.as_quat;
    if (@hasField(C, "hidden")) meta.hidden = cfg.hidden;
    return meta;
}

const FieldMeta = struct {
    tooltip: ?[:0]const u8 = null,
    label: ?[:0]const u8 = null,
    old_name: ?[:0]const u8 = null,
    min: f64 = 0,
    max: f64 = 0,
    step: f64 = 0,
    flags: u32 = c.YPROP_ALL,
    asset_type: u32 = 0,
    as_color: bool = false,
    as_quat: bool = false,
    hidden: bool = false,
};

fn EnumTable(comptime E: type) type {
    const info = @typeInfo(E).@"enum";
    return struct {
        pub const values: [info.field_names.len]c.YENUM_VALUE = blk: {
            var arr: [info.field_names.len]c.YENUM_VALUE = undefined;
            for (info.field_names, info.field_values, 0..) |fname, fval, i| {
                arr[i] = .{
                    .name = fname.ptr,
                    .old_name = null,
                    .label = null,
                    .value = @intCast(fval),
                };
            }
            break :blk arr;
        };
    };
}

fn ArrayElemDesc(comptime Elem: type, comptime parent_offset: usize, comptime meta: FieldMeta) type {
    return struct {
        pub const desc: c.YPROPERTY_DESC = buildPropDesc(Elem, "item", parent_offset, meta);
    };
}

fn buildPropDesc(
    comptime FieldType: type,
    comptime field_name: [:0]const u8,
    comptime offset: usize,
    comptime meta: FieldMeta,
) c.YPROPERTY_DESC {
    var prop: c.YPROPERTY_DESC = .{
        .name = field_name.ptr,
        .old_name = if (meta.old_name) |s| s.ptr else null,
        .label = if (meta.label) |s| s.ptr else null,
        .tooltip = if (meta.tooltip) |s| s.ptr else null,
        .type = c.YPROPERTY_TYPE_NONE,
        .flags = meta.flags,
        .offset = @intCast(offset),
        .size = @sizeOf(FieldType),
        .min = meta.min,
        .max = meta.max,
        .step = meta.step,
        .asset_type = meta.asset_type,
        .value_count = 0,
        .values = null,
        .structure = null,
        .element = null,
        .count_offset = 0,
    };

    if (FieldType == bool) {
        prop.type = c.YPROPERTY_TYPE_BOOL;
    } else if (FieldType == i32) {
        prop.type = c.YPROPERTY_TYPE_I32;
    } else if (FieldType == u32) {
        prop.type = c.YPROPERTY_TYPE_U32;
    } else if (FieldType == i64) {
        prop.type = c.YPROPERTY_TYPE_I64;
    } else if (FieldType == u64) {
        prop.type = c.YPROPERTY_TYPE_U64;
    } else if (FieldType == f32) {
        prop.type = c.YPROPERTY_TYPE_F32;
    } else if (FieldType == f64) {
        prop.type = c.YPROPERTY_TYPE_F64;
    } else if (FieldType == c.Vector2) {
        prop.type = c.YPROPERTY_TYPE_VEC2;
    } else if (FieldType == c.Vector3) {
        prop.type = c.YPROPERTY_TYPE_VEC3;
    } else if (FieldType == c.Vector4) {
        prop.type = if (meta.as_color) c.YPROPERTY_TYPE_COLOR else if (meta.as_quat) c.YPROPERTY_TYPE_QUAT else c.YPROPERTY_TYPE_VEC4;
    } else if (FieldType == c.ASSET_ID) {
        prop.type = c.YPROPERTY_TYPE_ASSET_ID;
    } else if (FieldType == c.ENTITY_HANDLE) {
        prop.type = c.YPROPERTY_TYPE_ENTITY_HANDLE;
    } else switch (@typeInfo(FieldType)) {
        .array => |arr| {
            if (arr.child == u8) {
                prop.type = c.YPROPERTY_TYPE_STRING;
            } else {
                prop.type = c.YPROPERTY_TYPE_ARRAY;
                const elem_meta: FieldMeta = .{ .flags = 0, .as_color = meta.as_color, .as_quat = meta.as_quat };
                prop.element = &ArrayElemDesc(arr.child, offset, elem_meta).desc;
            }
        },
        .@"enum" => |en| {
            const table = EnumTable(FieldType);
            prop.type = c.YPROPERTY_TYPE_ENUM;
            prop.value_count = en.field_names.len;
            prop.values = &table.values;
        },
        .@"struct" => |st| {
            if (st.layout != .@"extern") {
                @compileError("Nested reflected field '" ++ field_name ++ "' must be an extern struct: " ++ @typeName(FieldType));
            }
            prop.type = c.YPROPERTY_TYPE_STRUCT;
            prop.structure = reflectStruct(FieldType);
        },
        else => {
            @compileError("Unsupported reflected field type '" ++ @typeName(FieldType) ++ "' for field '" ++ field_name ++ "'");
        },
    }

    return prop;
}

fn defaultStructValue(comptime T: type) T {
    const info = @typeInfo(T).@"struct";
    var value: T = std.mem.zeroes(T);
    inline for (info.field_names, info.field_types, info.field_attrs) |fname, ftype, fattr| {
        if (fattr.defaultValue(ftype)) |dv| {
            @field(value, fname) = dv;
        }
    }
    return value;
}

fn reflectedFieldCount(comptime T: type) usize {
    const info = @typeInfo(T).@"struct";
    comptime var count: usize = 0;
    inline for (info.field_names) |fname| {
        const meta = getFieldMeta(T, fname);
        if (!meta.hidden) count += 1;
    }
    return count;
}

fn StructReflection(comptime T: type) type {
    const info = @typeInfo(T).@"struct";
    if (info.layout != .@"extern") {
        @compileError("Reflected component/struct '" ++ @typeName(T) ++ "' must be declared as an `extern struct`.");
    }
    const prop_count = reflectedFieldCount(T);
    return struct {
        pub const default_value: T = defaultStructValue(T);
        pub const properties: [prop_count]c.YPROPERTY_DESC = blk: {
            var arr: [prop_count]c.YPROPERTY_DESC = undefined;
            var idx: usize = 0;
            for (info.field_names, info.field_types) |fname, ftype| {
                const meta = getFieldMeta(T, fname);
                if (meta.hidden) continue;
                arr[idx] = buildPropDesc(ftype, fname, @offsetOf(T, fname), meta);
                idx += 1;
            }
            break :blk arr;
        };
        pub const desc: c.YSTRUCT_DESC = .{
            .name = shortTypeName(T).ptr,
            .size = @sizeOf(T),
            .alignment = @alignOf(T),
            .property_count = prop_count,
            .properties = if (prop_count > 0) &properties else null,
            .default_value = &default_value,
        };
    };
}

pub fn reflectStruct(comptime T: type) *const c.YSTRUCT_DESC {
    return &StructReflection(T).desc;
}

pub fn componentDesc(comptime T: type) c.COMPONENT_DESC {
    const info = @typeInfo(T).@"struct";
    if (info.layout != .@"extern") {
        @compileError("Component '" ++ @typeName(T) ++ "' must be declared as an `extern struct`.");
    }
    return .{
        .name = shortTypeName(T).ptr,
        .old_name = if (@hasDecl(T, "old_name")) optionalCStr(T.old_name) else null,
        .description = if (@hasDecl(T, "description")) optionalCStr(T.description) else null,
        .size = @sizeOf(T),
        .alignment = @alignOf(T),
        .flags = 0,
        .properties = reflectStruct(T),
        .init = null,
        .drop = null,
        .changed = null,
        .user_data = null,
    };
}

// ---- Typed Query Iterator ----

fn resolveComponentId(tree: *const SceneTree, comptime T: type) ComponentId {
    if (T == c.TRANSFORM_COMP) return tree.transform;
    if (T == c.NAME_COMP) return tree.name;
    if (T == c.MESH_INSTANCE_COMP) return tree.mesh_instance;
    if (T == c.DIRECTIONAL_LIGHT_COMP) return tree.directional_light;
    if (T == c.POINT_LIGHT_COMP) return tree.point_light;
    if (T == c.CAMERA_COMP) return tree.camera;
    if (T == c.RIGID_BODY_COMP) return tree.rigid_body;
    if (T == c.COLLIDER_COMP) return tree.collider;
    if (T == c.TRIGGER_AREA_COMP) return tree.trigger_area;
    if (T == c.CHARACTER_CONTROLLER_COMP) return tree.character_controller;
    if (T == c.AUDIO_SOURCE_COMP) return tree.audio_source;
    if (T == c.AUDIO_LISTENER_COMP) return tree.audio_listener;
    if (T == c.ANIMATOR_COMP) return tree.animator;
    if (T == c.TEXT_COMP) return tree.text;
    return ComponentStorage(T).id;
}

fn hasMutTransform(comptime terms: anytype) bool {
    const len = terms.len;
    inline for (0..len) |i| {
        const Term = terms[i];
        if (isMutTerm(Term) and unwrapTerm(Term) == c.TRANSFORM_COMP) return true;
    }
    return false;
}

fn assertTermPresent(comptime terms: anytype, comptime T: type, comptime require_mut: bool) void {
    comptime var found = false;
    inline for (0..terms.len) |i| {
        const Term = terms[i];
        if (unwrapTerm(Term) == T and (!require_mut or isMutTerm(Term))) {
            found = true;
        }
    }
    if (!found) {
        if (require_mut) {
            @compileError("Query does not declare ywmaa.Mut(" ++ @typeName(T) ++ ")");
        } else {
            @compileError("Query does not include component " ++ @typeName(T));
        }
    }
}

pub fn Query(comptime terms: anytype) type {
    const term_count = terms.len;
    if (term_count > c.YQUERY_MAX_TERMS) {
        @compileError("Query exceeds YQUERY_MAX_TERMS");
    }
    const auto_dirty_transform = hasMutTransform(terms);

    return struct {
        raw: c.YQUERY,
        tree_ptr: *SceneTree,

        const Self = @This();

        pub const Chunk = struct {
            query: *Self,
            count: usize,
            entities: []const Entity,

            pub fn get(self: *const Chunk, comptime T: type) []const T {
                comptime assertTermPresent(terms, T, false);
                const id = resolveComponentId(self.query.tree_ptr, T);
                const ptr = c.yquery_column(&self.query.raw, id).?;
                return @as([*]const T, @ptrCast(@alignCast(ptr)))[0..self.count];
            }

            pub fn getMut(self: *const Chunk, comptime T: type) []T {
                comptime assertTermPresent(terms, T, true);
                const id = resolveComponentId(self.query.tree_ptr, T);
                const ptr = c.yquery_column(&self.query.raw, id).?;
                return @as([*]T, @ptrCast(@alignCast(ptr)))[0..self.count];
            }
        };

        pub fn init(tree_ptr: *SceneTree) Self {
            var desc: c.YQUERY_DESC = std.mem.zeroes(c.YQUERY_DESC);
            inline for (0..term_count) |i| {
                const Inner = unwrapTerm(terms[i]);
                desc.with[i] = resolveComponentId(tree_ptr, Inner);
            }
            return .{
                .raw = c.yquery_begin(tree_ptr.world, &desc),
                .tree_ptr = tree_ptr,
            };
        }

        pub fn next(self: *Self) ?Chunk {
            if (!c.yquery_next(&self.raw)) return null;
            if (comptime auto_dirty_transform) {
                c.yquery_tag_add(&self.raw, self.tree_ptr.dirty);
            }
            return .{
                .query = self,
                .count = self.raw.count,
                .entities = self.raw.entities[0..self.raw.count],
            };
        }

        pub fn end(self: *Self) void {
            c.yquery_end(&self.raw);
        }
    };
}

// ---- Game wrapper ----

pub const Game = struct {
    raw: *c.GAME,

    pub fn deltaTime(self: *const Game) f32 {
        return self.raw.delta_time;
    }

    pub fn time(self: *const Game) f64 {
        return self.raw.time;
    }

    pub fn frame(self: *const Game) u64 {
        return self.raw.frame;
    }

    pub fn step(self: *const Game) u64 {
        return self.raw.step;
    }

    pub fn quit(self: *Game) void {
        self.raw.quits = true;
    }

    pub fn tree(self: *Game) *SceneTree {
        return self.raw.tree;
    }

    pub fn world(self: *Game) *World {
        return self.raw.tree.*.world;
    }

    pub fn query(self: *Game, comptime terms: anytype) Query(terms) {
        return Query(terms).init(self.raw.tree);
    }

    pub fn entityFind(self: *const Game, name: [:0]const u8) ?Entity {
        const ent = c.yentity_find(self.raw.tree, self.raw.scene, name.ptr);
        return if (ent.generation != 0) ent else null;
    }

    pub fn setPosition(self: *Game, entity: Entity, pos: Vec3) bool {
        const tree_ptr = self.raw.tree;
        if (c.yworld_is_alive(tree_ptr.world, entity) == false) return false;
        const raw_ptr = c.yworld_get(tree_ptr.world, entity, tree_ptr.transform) orelse return false;
        const tr: *Transform = @ptrCast(@alignCast(raw_ptr));
        tr.position = pos;
        _ = c.yworld_add(tree_ptr.world, entity, tree_ptr.dirty, null);
        return true;
    }

    pub fn moveEntity(self: *Game, entity: Entity, delta: Vec3) bool {
        const tree_ptr = self.raw.tree;
        if (c.yworld_is_alive(tree_ptr.world, entity) == false) return false;
        const raw_ptr = c.yworld_get(tree_ptr.world, entity, tree_ptr.transform) orelse return false;
        const tr: *Transform = @ptrCast(@alignCast(raw_ptr));
        move(tr, delta);
        _ = c.yworld_add(tree_ptr.world, entity, tree_ptr.dirty, null);
        return true;
    }

    pub fn rotateEntityY(self: *Game, entity: Entity, degrees: f32) bool {
        const tree_ptr = self.raw.tree;
        if (c.yworld_is_alive(tree_ptr.world, entity) == false) return false;
        const raw_ptr = c.yworld_get(tree_ptr.world, entity, tree_ptr.transform) orelse return false;
        const tr: *Transform = @ptrCast(@alignCast(raw_ptr));
        rotateY(tr, degrees);
        _ = c.yworld_add(tree_ptr.world, entity, tree_ptr.dirty, null);
        return true;
    }
};

// ---- exportGame helper ----

fn hasComponents(comptime config: anytype) bool {
    const C = @TypeOf(config);
    return @hasField(C, "components") and config.components.len > 0;
}

fn hasCustomTypesRegister(comptime config: anytype) bool {
    const C = @TypeOf(config);
    if (!@hasField(C, "types_register")) return false;
    return @TypeOf(config.types_register) != @TypeOf(null);
}

fn callGameFn(comptime func: anytype, game_ptr: *c.GAME) bool {
    const Ret = @typeInfo(@TypeOf(func)).@"fn".return_type orelse void;
    var g: Game = .{ .raw = game_ptr };
    if (Ret == bool) {
        return func(&g);
    } else {
        func(&g);
        return true;
    }
}

pub fn exportGame(comptime lib_name: []const u8, comptime config: anytype) void {
    const C = @TypeOf(config);
    const need_types = hasComponents(config) or hasCustomTypesRegister(config);

    const Wrappers = struct {
        fn typesRegister(w: ?*c.YWORLD) callconv(.c) bool {
            const world_ptr = w orelse return false;
            if (comptime hasComponents(config)) {
                inline for (0..config.components.len) |i| {
                    if (!registerComponent(world_ptr, config.components[i])) return false;
                }
            }
            if (comptime hasCustomTypesRegister(config)) {
                return config.types_register(world_ptr);
            }
            return true;
        }

        fn start(g: [*c]c.GAME) callconv(.c) bool {
            return callGameFn(config.start, g);
        }

        fn update(g: [*c]c.GAME) callconv(.c) void {
            var game: Game = .{ .raw = g };
            config.update(&game);
        }

        fn fixedUpdate(g: [*c]c.GAME) callconv(.c) void {
            var game: Game = .{ .raw = g };
            config.fixed_update(&game);
        }

        fn stop(g: [*c]c.GAME) callconv(.c) void {
            var game: Game = .{ .raw = g };
            config.stop(&game);
        }

        fn unload() callconv(.c) void {
            config.unload();
        }

        fn create(out_library: *c.GAME_LIB) callconv(.c) bool {
            out_library.* = .{
                .api_version = c.GAME_LIB_API_VERSION,
                .types_register = if (need_types) &typesRegister else null,
                .unload = if (@hasField(C, "unload")) &unload else null,
                .start = if (@hasField(C, "start")) &start else null,
                .update = if (@hasField(C, "update")) &update else null,
                .stop = if (@hasField(C, "stop")) &stop else null,
                .fixed_update = if (@hasField(C, "fixed_update")) &fixedUpdate else null,
            };
            return true;
        }
    };

    @export(&Wrappers.create, .{ .name = lib_name ++ "_create" });
}
