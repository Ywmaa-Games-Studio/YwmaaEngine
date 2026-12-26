#pragma once
// What a project's own library gives the editor: its component types, so that they are in the Inspector and in scene files.
// project.yproj names the library ([plugins] game_lib = "my_game"), and the editor loads it again whenever it was built.
//
//     static b8 types_register(struct YWORLD* world) {
//         return yworld_component_register(world, &COMPONENT_DESC_OF(ENEMY, .properties = YSTRUCT_OF(ENEMY))) != COMPONENT_ID_INVALID;
//     }
//
//     // Named like the library.
//     GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
//         *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register};
//         return true;
//     }
//
// The project's build.zig makes a dynamic library with this name, with the engine's src folder as an include path and
// `linker_allow_shlib_undefined = true`: the engine's functions are those of the program that loads it. `zig build` puts it
// into zig-out/lib (zig-out/bin on Windows), where the editor looks. A library that was built somewhere else goes into
// bin/<system>, such as bin/x86_64-linux.
//
// What a reload keeps: all properties, found by their names, with the same rules as files (core/yreflect.h). A type that
// isn't registered anymore stays with its entities and in the scene's file until somebody removes it.

#include "defines.h"

struct YWORLD;

/** @brief Rises when older libraries can't be used anymore. New members at the end don't need that. */
#define GAME_LIB_API_VERSION 1
#define GAME_LIB_API_VERSION_OLDEST 1

#ifdef _WIN32
#define GAME_LIB_EXPORT __declspec(dllexport)
#else
#define GAME_LIB_EXPORT __attribute__((visibility("default")))
#endif

typedef struct GAME_LIB {
    /** @brief GAME_LIB_API_VERSION, as the library was compiled with. */
    u32 api_version;
    /**
     * @brief Registers the component types in a world. Called for each world that the editor makes, also for some that it
     * only tries this with, so it can't expect to be called once. The last call is for the scene that is open. False: it
     * didn't work, and the editor goes on with the library it had.
     */
    b8 (*types_register)(struct YWORLD* world);
    /** @brief Optional: before the library goes. Its types aren't used anymore. */
    void (*unload)(void);
} GAME_LIB;

/** @brief <name>_create. False: the library can't be used here. */
typedef b8 (*PFN_game_lib_create)(GAME_LIB* out_library);
