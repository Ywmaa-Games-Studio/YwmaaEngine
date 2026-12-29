#pragma once
// The project's own library (core/game_lib.h): loaded from a copy, so that it can be built again meanwhile, and loaded again
// when that is done. Entities keep their values. What goes wrong is told, and the library before stays. Inside a game the game
// has its own library, and nothing of this happens.

#include <defines.h>
#include <core/game_lib.h>
#include <io/file_watch.h>
#include <io/vfs.h>
#include <scripting/script_native.h>
#include <scripting/yscript_backend.h>

struct EDITOR;
struct SCENE_TREE;

typedef enum E_EDITOR_GAME_LIB {
    EDITOR_GAME_LIB_NONE = 0,  // the project names none
    EDITOR_GAME_LIB_LOADED,
    EDITOR_GAME_LIB_MISSING,
    EDITOR_GAME_LIB_BROKEN,  // the one on disk. An older one can still be in use.
} E_EDITOR_GAME_LIB;

typedef struct EDITOR_GAME_LIB {
    char name[64];
    E_EDITOR_GAME_LIB state;
    char message[640];

    b8 is_loaded;
    YSCRIPT_RUNTIME* script_runtime;
    YSCRIPT_BACKEND_ID native_backend;
    YSCRIPT_MODULE_HANDLE module_handle;

    // Where it can be.
    char places[GAME_LIB_PLACES][VFS_PATH_MAX];
    u32 watches[GAME_LIB_PLACES];
    FILE_LOOK looks[GAME_LIB_PLACES];  // when it was looked at last
    u32 place_count;
    b8 has_changed;

    //START Building
    char zig[VFS_PATH_MAX];
    b8 can_build;  // there are Zig and a build.zig
    u32 process;
    char build_error[256];  // the first one
    //END Building
} EDITOR_GAME_LIB;

/** @brief For the project that is open. Before its first scene. */
void editor_game_lib_open(struct EDITOR* editor);
/** @brief After the scene is closed. */
void editor_game_lib_close(struct EDITOR* editor);
/** @brief Loads the newest file again. False: the message says why, and everything is as before. */
b8 editor_game_lib_reload(struct EDITOR* editor);
/** @brief In a new world. */
b8 editor_game_lib_types_register(struct EDITOR* editor, struct SCENE_TREE* tree);
/** @brief Number of reflected custom components discovered from the loaded game library. */
u32 editor_game_lib_component_count(const struct EDITOR* editor);
/** @brief Discovered reflected custom component metadata (valid until next reload/close). */
const SCRIPT_NATIVE_COMPONENT_INFO* editor_game_lib_component_get(const struct EDITOR* editor, u32 index);

/** @brief Runs `zig build` in the project's folder. */
void editor_game_lib_build(struct EDITOR* editor);
/** @brief EVENT_CODE_FILE_CHANGED. */
void editor_game_lib_file_changed(struct EDITOR* editor, u32 watch);
/** @brief Every frame. */
void editor_game_lib_update(struct EDITOR* editor);
