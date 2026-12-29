const std = @import("std");
const builtin = @import("builtin");
const build_options = @import("build_options");

extern fn engine_main(backend: RendererBackend) i32;
extern fn yengine_version_string() [*:0]const u8;
extern fn template_run_prepare(pak_path: [*:0]const u8, exe_dir: [*:0]const u8, scene_override: [*:0]const u8) i32;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn performance_overlay_set_by_name(name: [*:0]const u8) bool;
extern fn engine_vsync_default_set(enabled: bool) void;
extern fn engine_render_thread_mode_set(mode: u32) void;
extern fn engine_vulkan_legacy_set(enabled: bool) void;
extern fn engine_bindless_mdi_set(enabled: bool) void;
extern fn platform_xr_request() void;

extern fn platform_android_set_app(app: *anyopaque) void;
extern fn platform_android_extract_game_pak() bool;
extern fn platform_android_get_launch_extra(name: [*:0]const u8, out_value: [*]u8, out_size: u32) bool;

const RendererBackend = enum(c_int) { VULKAN, WEBGPU, _ };

pub export fn start_web() void {
    const backend_i = template_run_prepare("/game.ypak", "/", "");
    if (backend_i < 0) return;
    _ = engine_main(.WEBGPU);
}

fn android_extra_bool(name: [*:0]const u8) bool {
    var buf: [16]u8 = undefined;
    if (platform_android_get_launch_extra(name, &buf, buf.len)) {
        const val = std.mem.sliceTo(&buf, 0);
        return std.mem.eql(u8, val, "1") or std.mem.eql(u8, val, "true");
    }
    return false;
}

fn android_extra_u32(name: [*:0]const u8) ?u32 {
    var buf: [32]u8 = undefined;
    if (platform_android_get_launch_extra(name, &buf, buf.len)) {
        const val = std.mem.sliceTo(&buf, 0);
        return std.fmt.parseInt(u32, val, 10) catch null;
    }
    return null;
}

fn android_main(app: *anyopaque) callconv(.c) void {
    platform_android_set_app(app);
    _ = platform_android_extract_game_pak();

    var value_buffer: [256]u8 = undefined;
    var backend_override: ?RendererBackend = null;
    if (platform_android_get_launch_extra("renderer", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        backend_override = std.meta.stringToEnum(RendererBackend, value);
    }
    if (android_extra_u32("benchmark")) |frames| engine_benchmark_frames_set(frames);
    if (android_extra_bool("no_vsync")) engine_vsync_default_set(false);
    if (platform_android_get_launch_extra("performance", &value_buffer, value_buffer.len)) {
        _ = performance_overlay_set_by_name(@ptrCast(&value_buffer));
    }
    if (android_extra_bool("vulkan_legacy")) engine_vulkan_legacy_set(true);
    if (android_extra_bool("no_mdi")) engine_bindless_mdi_set(false);
    if (platform_android_get_launch_extra("render_thread", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        if (std.mem.eql(u8, value, "auto")) engine_render_thread_mode_set(0)
        else if (std.mem.eql(u8, value, "on")) engine_render_thread_mode_set(1)
        else if (std.mem.eql(u8, value, "off")) engine_render_thread_mode_set(2);
    }

    const prep = template_run_prepare("game.ypak", ".", "");
    if (prep < 0) std.c._exit(1);
    var backend: RendererBackend = backend_override orelse @enumFromInt(prep);
    if (build_options.openxr) {
        platform_xr_request();
        backend = .VULKAN;
    }
    _ = engine_main(backend);
    std.c._exit(0);
}

comptime {
    if (builtin.abi.isAndroid()) {
        @export(&android_main, .{ .name = "android_main" });
    }
}

pub fn main(init: std.process.Init) !u8 {
    const io = init.io;
    const allocator = init.arena.allocator();
    const exe_dir = try allocator.dupeSentinel(u8, try std.process.executableDirPathAlloc(io, allocator), 0);
    var pak_path: [:0]const u8 = try std.fs.path.joinZ(allocator, &.{ exe_dir, "game.ypak" });
    var scene: [:0]const u8 = "";
    var backend_override: ?RendererBackend = null;

    var it = try std.process.Args.Iterator.initAllocator(init.minimal.args, allocator);
    _ = it.skip();
    while (it.next()) |arg| {
        if (std.mem.eql(u8, arg, "--version") or std.mem.eql(u8, arg, "-V")) {
            std.debug.print("Ywmaa Engine {s}\n", .{std.mem.span(yengine_version_string())});
            return 0;
        } else if (std.mem.startsWith(u8, arg, "--pak=")) {
            const p = arg["--pak=".len..];
            const cwd = try std.process.currentPathAlloc(io, allocator);
            pak_path = try allocator.dupeSentinel(u8, try std.fs.path.resolve(allocator, &.{ cwd, p }), 0);
        } else if (std.mem.startsWith(u8, arg, "--scene=")) {
            scene = try allocator.dupeSentinel(u8, arg["--scene=".len..], 0);
        } else if (std.mem.startsWith(u8, arg, "--renderer=")) {
            backend_override = std.meta.stringToEnum(RendererBackend, arg["--renderer=".len..]);
        } else if (std.mem.startsWith(u8, arg, "--benchmark=")) {
            engine_benchmark_frames_set(std.fmt.parseInt(u32, arg["--benchmark=".len..], 10) catch 0);
        } else if (std.mem.eql(u8, arg, "--no-vsync")) {
            engine_vsync_default_set(false);
        } else if (std.mem.eql(u8, arg, "--vulkan-legacy")) {
            engine_vulkan_legacy_set(true);
        } else if (std.mem.eql(u8, arg, "--no-mdi")) {
            engine_bindless_mdi_set(false);
        } else if (std.mem.startsWith(u8, arg, "--performance=")) {
            _ = performance_overlay_set_by_name(try allocator.dupeSentinel(u8, arg["--performance=".len..], 0));
        } else if (std.mem.startsWith(u8, arg, "--render-thread=")) {
            const value = arg["--render-thread=".len..];
            if (std.mem.eql(u8, value, "auto")) engine_render_thread_mode_set(0)
            else if (std.mem.eql(u8, value, "on")) engine_render_thread_mode_set(1)
            else if (std.mem.eql(u8, value, "off")) engine_render_thread_mode_set(2);
        }
    }

    const prep = template_run_prepare(pak_path, exe_dir, scene);
    if (prep < 0) return 1;
    const backend: RendererBackend = backend_override orelse @enumFromInt(prep);
    return if (engine_main(backend) == 0) 0 else 1;
}
