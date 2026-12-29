const std = @import("std");

pub fn build(b: *std.Build) void {
    const engine = engineFolder(b);
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    // Translate the engine's umbrella header for @import("engine").
    const headers = b.addTranslateC(.{
        .root_source_file = .{ .cwd_relative = b.pathJoin(&.{ engine, "engine/src/ywmaa.h" }) },
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src" }) |folder| {
        headers.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ engine, folder }) });
    }
    headers.defineCMacro("YIMPORT", "1");
    const engine_mod = headers.createModule();

    // First-party Zig SDK module for @import("ywmaa").
    const ywmaa_mod = b.createModule(.{
        .root_source_file = .{ .cwd_relative = b.pathJoin(&.{ engine, "sdk/zig/ywmaa.zig" }) },
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    ywmaa_mod.addImport("engine", engine_mod);

    const library = b.addLibrary(.{
        .name = "my_game",
        .linkage = .dynamic,
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/my_game.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    library.root_module.addImport("engine", engine_mod);
    library.root_module.addImport("ywmaa", ywmaa_mod);

    // The engine's functions are in the program that loads this library. Windows wants to know which one.
    library.linker_allow_shlib_undefined = true;
    if (target.result.os.tag == .windows) {
        for ([_][]const u8{ "engine.lib", "ywmaa_ui.lib" }) |name| {
            library.root_module.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ engine, "zig-out/lib", name }) });
        }
    }
    b.installArtifact(library);
}

/// Where YwmaaEngine is on this computer. The editor writes it to a file when it opens the project.
fn engineFolder(b: *std.Build) []const u8 {
    if (b.option([]const u8, "engine", "The folder of YwmaaEngine")) |folder| return folder;
    const file = ".ywmaa/engine.txt";
    b.dependOnFileMetadata(b.path(file));
    const text = b.root.root_dir.handle.readFileAlloc(b.graph.io, file, b.allocator, .unlimited) catch
        std.process.fatal("Open this project in the editor once, so that it tells where the engine is. Or add -Dengine=<the folder of YwmaaEngine>.", .{});
    return std.mem.trim(u8, text, " \r\n");
}
