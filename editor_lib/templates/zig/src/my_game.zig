const c = @import("engine");

// Called once, when the game starts.
fn start(game: [*c]c.GAME) callconv(.c) bool {
    _ = game; // Not used yet.
    c.log_output(c.LOG_LEVEL_INFO, "Hello from my game!");
    return true;
}

// The editor and the game look for this function. Its name is the library's name and _create.
export fn my_game_create(out_library: *c.GAME_LIB) bool {
    out_library.* = .{ .api_version = c.GAME_LIB_API_VERSION, .start = start };
    return true;
}
