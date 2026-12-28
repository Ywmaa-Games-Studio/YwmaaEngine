const std = @import("std");

pub fn build(b: *std.Build) void {
    // This game is in the engine's own folder, and the build runs in the folder of the game. A copy somewhere else needs another path.
    const engine = b.option([]const u8, "engine", "The folder of YwmaaEngine") orelse "../..";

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
