# The same in Zig

Everything in the guide works in Zig too. The engine's functions and types have the same names. This page shows `SPINNER` from [A first component](first-component.md) in Zig, and what is different. Do [First steps](first-steps.md) first, but choose **Zig** at **Code** when you make the project. An open project without code gets it in the pane **Project**, with **Add Zig Code**.

The project then has three files of code: `build.zig`, `src/engine.h` and `src/my_game.zig`. You see them in the Asset Browser at **Code**, and a double-click opens them.

`src/engine.h` lists the engine's headers that you use:

```c file=src/engine.h
// The engine's headers that the game uses, for @import("engine"). Add more when you need them.
#include "core/game_lib.h"
#include "core/logger.h"
#include "input/input.h"
#include "math/ymath.h"
#include "scene/scene_file.h"
#include "scene/scene_tree.h"
```

`build.zig` makes them ready for `@import("engine")`. Replace everything in `src/my_game.zig` with this:

```zig file=src/my_game.zig
const c = @import("engine");

const SPINNER = extern struct {
    speed: f32 = 90,
};

// What the editor and the scene's file need to know about it.
const spinner_default: SPINNER = .{};
const spinner_properties = [_]c.YPROPERTY_DESC{.{
    .name = "speed",
    .tooltip = "Degrees per second",
    .type = c.YPROPERTY_TYPE_F32,
    .flags = c.YPROP_ALL,
    .offset = @offsetOf(SPINNER, "speed"),
    .size = @sizeOf(f32),
    .min = -720,
    .max = 720,
}};
const spinner_struct: c.YSTRUCT_DESC = .{
    .name = "SPINNER",
    .size = @sizeOf(SPINNER),
    .alignment = @alignOf(SPINNER),
    .property_count = spinner_properties.len,
    .properties = &spinner_properties,
    .default_value = &spinner_default,
};

var spinner: c.COMPONENT_ID = 0;

fn typesRegister(world: ?*c.YWORLD) callconv(.c) bool {
    spinner = c.yworld_component_register(world, &.{
        .name = "SPINNER",
        .description = "Turns the entity around, like a wheel that lies on the ground.",
        .size = @sizeOf(SPINNER),
        .alignment = @alignOf(SPINNER),
        .properties = &spinner_struct,
    });
    return spinner != c.COMPONENT_ID_INVALID;
}

fn update(game: [*c]c.GAME) callconv(.c) void {
    const tree = game.*.tree;
    var wanted: c.YQUERY_DESC = .{};
    wanted.with[0] = spinner;
    wanted.with[1] = tree.*.transform;
    var query = c.yquery_begin(tree.*.world, &wanted);
    while (c.yquery_next(&query)) {
        const spinners: [*]const SPINNER = @ptrCast(@alignCast(c.yquery_column(&query, spinner)));
        const transforms: [*]c.TRANSFORM_COMP = @ptrCast(@alignCast(c.yquery_column(&query, tree.*.transform)));
        for (spinners[0..query.count], transforms[0..query.count]) |one, *transform| {
            const angle = c.deg_to_rad(one.speed * game.*.delta_time);
            const turn = c.Quaternion_from_axis_angle(c.Vector3_up(), angle, true);
            transform.rotation = c.Quaternion_multiply(turn, transform.rotation);
        }
        c.yquery_tag_add(&query, tree.*.dirty);
    }
}

export fn my_game_create(out_library: *c.GAME_LIB) bool {
    out_library.* = .{ .api_version = c.GAME_LIB_API_VERSION, .types_register = typesRegister, .update = update };
    return true;
}
```

Then as always: **Ctrl+B**, add **SPINNER** to a box, **F5**.

## What is different from C

- **Functions that the engine calls** need `callconv(.c)`, and the one with `_create` needs `export`.
- **Components** are an `extern struct`, so that their fields are where C expects them.
- **`YPROPERTY_STRUCT` and the other big macros** don't exist in Zig. Write the table by hand as above. The kinds are `c.YPROPERTY_TYPE_BOOL`, `c.YPROPERTY_TYPE_VEC3` and so on: see [Properties](reference/properties.md).
- **Messages:** `c.log_output(c.LOG_LEVEL_INFO, "Speed: %f", @as(f64, speed));` It is what `PRINT_INFO` does in C.

C and Zig can be mixed in one library: add C files to `library.root_module` in `build.zig`, with `addCSourceFiles`.

Back to the [overview](README.md).
