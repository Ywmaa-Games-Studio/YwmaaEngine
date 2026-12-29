const ywmaa = @import("ywmaa");

// Called once, when the game starts.
fn start(game: *ywmaa.Game) bool {
    _ = game; // Not used yet.
    ywmaa.log.info("Hello from my game!", .{});
    return true;
}

// Exports my_game_create with GAME_LIB_API_VERSION wiring.
comptime {
    ywmaa.exportGame("my_game", .{ .start = start });
}
