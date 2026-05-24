const std = @import("std");
const builtin = @import("builtin");

pub extern fn engine_main(backend: RendererBackend) i32;

// The main entry point of the application.

// Define renderer options (matches C enum)
pub const RendererBackend = enum(c_int) {
    VULKAN, // 0 (default)
    WEBGPU, // 1
    _,
};
// Web entry point
pub export fn start_web() void {
    //std.debug.print("Zig starting C engine...\n", .{});
    const backend: RendererBackend = .WEBGPU;
    _ = engine_main(backend);
}

pub fn main(init: std.process.Init) !void {
    var backend: RendererBackend = .VULKAN;

    var it = switch (builtin.os.tag) {
        .windows => blk: {
            const i = try std.process.Args.Iterator.initAllocator(init.minimal.args, init.gpa);
            break :blk i;
        },
        else => std.process.Args.Iterator.init(init.minimal.args),
    };
    defer it.deinit();
    _ = it.skip(); // skip argv[0]

    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--renderer=")) {
            const value = arg["--renderer=".len..];
            backend = std.meta.stringToEnum(RendererBackend, value) orelse {
                std.debug.print("Unknown renderer: '{s}'. Using Vulkan.\n", .{value});
                continue;
            };
            std.debug.print("Renderer set to: {s}\n", .{value});
        }
    }

    // Pass the parsed backend to C
    _ = engine_main(backend);
}
