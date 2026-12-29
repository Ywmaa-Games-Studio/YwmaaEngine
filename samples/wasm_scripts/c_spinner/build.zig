const std = @import("std");

pub fn build(b: *std.Build) void {
    const optimize = b.standardOptimizeOption(.{ .preferred_optimize_mode = .ReleaseSmall });
    const target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .freestanding,
    });
    const mod = b.addExecutable(.{
        .name = "spinner_c",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
        }),
    });
    mod.entry = .disabled;
    mod.rdynamic = true;
    mod.stack_size = 32 * 1024;
    mod.initial_memory = 2 * 65536;
    mod.max_memory = 8 * 65536;
    mod.root_module.addIncludePath(b.path("../include"));
    mod.root_module.addCSourceFile(.{
        .file = b.path("src/spinner.c"),
        .flags = &.{ "-O2", "-Wall", "-Werror", "-Wno-missing-braces", "-ffreestanding" },
    });
    b.installArtifact(mod);
}
