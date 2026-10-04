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

// Android entry point, called by android_native_app_glue on its own thread.
extern fn platform_android_set_app(app: *anyopaque) void;
extern fn platform_android_get_launch_extra(name: [*:0]const u8, out_value: [*]u8, out_size: u32) bool;
fn android_main(app: *anyopaque) callconv(.c) void {
    platform_android_set_app(app);

    // Same as --renderer on desktop, passed as an Intent extra: adb shell am start ... --es renderer WEBGPU
    var backend: RendererBackend = .VULKAN;
    var value_buffer: [32]u8 = undefined;
    if (platform_android_get_launch_extra("renderer", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        backend = std.meta.stringToEnum(RendererBackend, value) orelse .VULKAN;
    }
    _ = engine_main(backend);
    // The engine's global state can't be re-initialized, so don't let Android
    // reuse this process if the app is launched again.
    std.process.exit(0);
}
comptime {
    if (builtin.abi.isAndroid()) {
        @export(&android_main, .{ .name = "android_main" });
    }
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
