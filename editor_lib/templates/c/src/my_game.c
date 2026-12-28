#include "core/game_lib.h"
#include "core/logger.h"

// Called once, when the game starts.
static b8 start(GAME* game) {
    (void)game;  // Not used yet.
    PRINT_INFO("Hello from my game!");
    return true;
}

// The editor and the game look for this function. Its name is the library's name and _create.
GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .start = start};
    return true;
}
