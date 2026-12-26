const std = @import("std");
const builtin = @import("builtin");

extern fn engine_main(backend: RendererBackend) i32;
extern fn engine_project_set(path: [*:0]const u8) void;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn engine_vsync_default_set(enabled: bool) void;

// As E_RENDERER_BACKEND_API.
const RendererBackend = enum(c_int) { VULKAN, WEBGPU };

const usage =
    \\ywmaa [project] [options]
    \\
    \\  project                      a folder with a project.yproj, or that file. Without: the last one
    \\  --renderer=VULKAN|WEBGPU     what the editor itself draws with
    \\  --benchmark=<frames>         draws this many frames and quits
    \\  --no-vsync
    \\
;

pub fn main(init: std.process.Init) !u8 {
    const io = init.io;
    const allocator = init.arena.allocator();
    var backend: RendererBackend = .VULKAN;

    var it = try std.process.Args.Iterator.initAllocator(init.minimal.args, allocator);
    _ = it.skip();
    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--renderer=")) {
            backend = std.meta.stringToEnum(RendererBackend, arg["--renderer=".len..]) orelse return fail(arg);
        } else if (std.mem.startsWith(u8, arg, "--benchmark=")) {
            engine_benchmark_frames_set(std.fmt.parseInt(u32, arg["--benchmark=".len..], 10) catch return fail(arg));
        } else if (std.mem.eql(u8, arg, "--no-vsync")) {
            engine_vsync_default_set(false);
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

fn fail(arg: []const u8) u8 {
    std.debug.print("'{s}' isn't an option.\n\n{s}", .{ arg, usage });
    return 2;
}
