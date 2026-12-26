const std = @import("std");
const builtin = @import("builtin");

extern fn engine_main(backend: RendererBackend) i32;
extern fn asset_cook_project(path: [*:0]const u8, target: [*:0]const u8) i32;
extern fn engine_project_set(path: [*:0]const u8) void;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn engine_vsync_default_set(enabled: bool) void;
extern fn engine_render_thread_mode_set(mode: u32) void;
extern fn engine_vulkan_legacy_set(enabled: bool) void;
extern fn engine_bindless_mdi_set(enabled: bool) void;
extern fn engine_stress_rebuild_set(count: u32) void;
extern fn engine_stress_swap_set(count: u32) void;

// As E_RENDERER_BACKEND_API.
const RendererBackend = enum(c_int) { VULKAN, WEBGPU };

const usage =
    \\ywmaa [project] [options]
    \\ywmaa cook [project] [--target=pc|android|quest|web|headless]
    \\
    \\  cook                         gives new assets their IDs and cooks what changed, without a window
    \\  project                      a folder with a project.yproj, or that file. Without: the last one
    \\  --renderer=VULKAN|WEBGPU     what the editor itself draws with
    \\  --render-thread=auto|on|off  pipelined render thread mode
    \\  --benchmark=<frames>         draws this many frames and quits
    \\  --no-vsync
    \\
    \\For testing, as in the testbed:
    \\  --vulkan-legacy  --no-mdi  --stress-rebuild=<times>  --stress-swap=<times>
    \\
;

pub fn main(init: std.process.Init) !u8 {
    const io = init.io;
    const allocator = init.arena.allocator();
    var backend: RendererBackend = .VULKAN;

    var it = try std.process.Args.Iterator.initAllocator(init.minimal.args, allocator);
    _ = it.skip();
    var is_first = true;
    while (it.next()) |arg| : (is_first = false) {
        if (is_first and std.mem.eql(u8, arg, "cook")) return cook(allocator, &it);
        if (std.mem.startsWith(u8, arg, "--renderer=")) {
            backend = std.meta.stringToEnum(RendererBackend, arg["--renderer=".len..]) orelse return fail(arg);
        } else if (std.mem.startsWith(u8, arg, "--benchmark=")) {
            engine_benchmark_frames_set(std.fmt.parseInt(u32, arg["--benchmark=".len..], 10) catch return fail(arg));
        } else if (std.mem.eql(u8, arg, "--no-vsync")) {
            engine_vsync_default_set(false);
        } else if (std.mem.eql(u8, arg, "--vulkan-legacy")) {
            engine_vulkan_legacy_set(true);
        } else if (std.mem.eql(u8, arg, "--no-mdi")) {
            engine_bindless_mdi_set(false);
        } else if (std.mem.startsWith(u8, arg, "--stress-rebuild=")) {
            engine_stress_rebuild_set(std.fmt.parseInt(u32, arg["--stress-rebuild=".len..], 10) catch return fail(arg));
        } else if (std.mem.startsWith(u8, arg, "--stress-swap=")) {
            engine_stress_swap_set(std.fmt.parseInt(u32, arg["--stress-swap=".len..], 10) catch return fail(arg));
        } else if (std.mem.startsWith(u8, arg, "--render-thread=")) {
            const value = arg["--render-thread=".len..];
            if (std.mem.eql(u8, value, "auto")) {
                engine_render_thread_mode_set(0);
            } else if (std.mem.eql(u8, value, "on")) {
                engine_render_thread_mode_set(1);
            } else if (std.mem.eql(u8, value, "off")) {
                engine_render_thread_mode_set(2);
            } else {
                return fail(arg);
            }
        } else if (std.mem.eql(u8, arg, "--help")) {
            std.debug.print("{s}", .{usage});
            return 0;
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            // Before the folder changes below.
            const folder = try std.process.currentPathAlloc(io, allocator);
            const path = try std.fs.path.resolve(allocator, &.{ folder, arg });
            engine_project_set(try allocator.dupeSentinel(u8, path, 0));
        }
    }

    // The engine's own assets are next to the program, wherever it was started from.
    try std.process.setCurrentPath(io, try std.process.executableDirPathAlloc(io, allocator));
    return if (engine_main(backend) == 0) 0 else 1;
}

fn cook(allocator: std.mem.Allocator, it: *std.process.Args.Iterator) !u8 {
    var project: [:0]const u8 = ".";
    var target: [:0]const u8 = "pc";
    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--target=")) {
            target = try allocator.dupeSentinel(u8, arg["--target=".len..], 0);
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            project = try allocator.dupeSentinel(u8, arg, 0);
        }
    }
    return if (asset_cook_project(project, target) == 0) 0 else 1;
}

fn fail(arg: []const u8) u8 {
    std.debug.print("'{s}' isn't an option.\n\n{s}", .{ arg, usage });
    return 2;
}
