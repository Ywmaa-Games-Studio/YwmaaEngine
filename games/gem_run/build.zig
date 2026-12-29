const std = @import("std");

pub fn build(b: *std.Build) void {
    const engine = engineFolder(b);

    const target = b.standardTargetOptions(.{});
    const library = b.addLibrary(.{
        .name = "gem_run",
        .linkage = .dynamic,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = b.standardOptimizeOption(.{}),
            .link_libc = true,
        }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src" }) |folder| library.root_module.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ engine, folder }) });
    library.root_module.addCSourceFiles(.{ .files = &.{ "src/gem_run.c", "src/level.c", "src/menu.c", "src/player.c" }, .flags = &.{ "-DYIMPORT", "-Wall", "-Wno-missing-braces" } });

    // The engine's functions are in the program that loads this library. Windows wants to know which one.
    library.linker_allow_shlib_undefined = true;
    if (target.result.os.tag == .windows) {
        for ([_][]const u8{ "engine", "ywmaa_ui" }) |name| library.root_module.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ engine, "zig-out/lib", b.fmt("{s}.lib", .{name}) }) });
    }
    b.installArtifact(library);
}

/// Where YwmaaEngine is on this computer. Falls back to "../.." when built inside the engine repo.
fn engineFolder(b: *std.Build) []const u8 {
    if (b.option([]const u8, "engine", "The folder of YwmaaEngine")) |folder| return folder;
    const file = ".ywmaa/engine.txt";
    b.dependOnFileMetadata(b.path(file));
    const text = b.root.root_dir.handle.readFileAlloc(b.graph.io, file, b.allocator, .unlimited) catch return "../..";
    const trimmed = std.mem.trim(u8, text, " \r\n");
    return if (trimmed.len > 0) trimmed else "../..";
}
