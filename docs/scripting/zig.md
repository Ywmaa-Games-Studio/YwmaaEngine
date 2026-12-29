# The same in Zig

Everything in the guide works in Zig too. Do [First steps](first-steps.md) first, but choose **Zig** at **Code** when you make the project. An open project without code gets it in the pane **Project**, with **Add Zig Code**.

The project has only two files of code: `build.zig` and `src/my_game.zig`. You see them in the Asset Browser at **Code**, and a double-click opens them.

`build.zig` wires up the first-party `@import("ywmaa")` Zig SDK (along with `@import("engine")` for raw C access). Replace everything in `src/my_game.zig` with this:

```zig file=src/my_game.zig
const ywmaa = @import("ywmaa");

const SPINNER = extern struct {
    speed: f32 = 90,

    pub const description = "Turns the entity around, like a wheel that lies on the ground.";
    pub const fields = .{
        .speed = .{ .tooltip = "Degrees per second", .min = -720, .max = 720 },
    };
};

fn update(game: *ywmaa.Game) void {
    var q = game.query(.{ SPINNER, ywmaa.Mut(ywmaa.Transform) });
    while (q.next()) |chunk| {
        for (chunk.get(SPINNER), chunk.getMut(ywmaa.Transform)) |spinner, *transform| {
            ywmaa.rotateY(transform, spinner.speed * game.deltaTime());
        }
    }
}

comptime {
    ywmaa.exportGame("my_game", .{
        .components = .{SPINNER},
        .update = update,
    });
}
```

Then as always: **Ctrl+B**, add **SPINNER** to a box, **F5**.

## What is different from C

- **Components** are an `extern struct`, so that their fields match C layout. `@import("ywmaa")` uses `comptime` `@typeInfo` reflection to generate `YSTRUCT_DESC` and `YPROPERTY_DESC` automatically—no hand-written reflection tables or `src/engine.h` needed.
- **Metadata** lives on the struct itself: optional `pub const description`, `pub const old_name`, and `pub const fields` (with `.tooltip`, `.label`, `.old_name`, `.min`, `.max`, `.step`, `.flags`, `.as_color`, `.as_quat`, and `.hidden`).
- **Typed queries:** `game.query(.{ SPINNER, ywmaa.Mut(ywmaa.Transform) })` returns typed slices without `@ptrCast` or `@alignCast`, and automatically marks `tree->dirty` whenever `ywmaa.Mut(ywmaa.Transform)` is queried.
- **Exports:** `ywmaa.exportGame("my_game", ...)` handles `callconv(.c)` wrappers, component registration, `GAME_LIB_API_VERSION`, and exporting `my_game_create`.
- **Messages:** `ywmaa.log.info("Speed: {d}", .{speed});` (plus `debug`, `warn`, and `err`).
- **Raw C access:** everything in `engine/src/ywmaa.h` is always reachable via `ywmaa.c` or `@import("engine")`.

C and Zig can be mixed in one library: add C files to `library.root_module` in `build.zig`, with `addCSourceFiles`.

Back to the [overview](README.md).
