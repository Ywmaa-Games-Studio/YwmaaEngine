#pragma once
// Runs the scripts that entities have (the Script component, scripting/script_components.h) for a game or for the editor.
//
// A project needs no library of its own for this: `.yscript` and `.wasm` files are assets, found by the ASSET_ID that
// SCRIPT_COMP::script_asset names, and loaded from loose `res://` files or from a `.ypak`.
//
//     SCRIPT_HOST* scripts = script_host_create(&(SCRIPT_HOST_CONFIG){.tree = tree, .physics = physics, .audio = audio});
//     ...
//     script_host_fixed_update(scripts, step_time, time, step);   // on_fixed_update, once per step of the physics
//     script_host_update(scripts, delta_time, time, frame);       // on_update, once per frame
//     script_host_destroy(scripts);                               // on_destroy of everything that is left
//
// A host without a tree (the editor's) only loads: it gives the property schema of a script for the Inspector, and loads it
// again when its file is saved. A host with a tree does the same, and the instances of that script keep their values
// (yscript_module_reload). A script that doesn't compile is told about once, and the one before stays.

#include "core/uuid.h"
#include "defines.h"
#include "input/input_action.h"
#include "scripting/yscript_backend.h"

struct SCENE_AUDIO;
struct SCENE_PHYSICS;
struct SCENE_TREE;

typedef struct SCRIPT_HOST SCRIPT_HOST;

/** @brief Where an asset is. Without one, the registry of the resource system is asked. */
typedef b8 (*PFN_script_host_resolve)(void* user, ASSET_ID id, char* out_path, u32 path_size);

typedef struct SCRIPT_HOST_CONFIG {
    /** @brief The scene that the scripts are in. 0: nothing runs, scripts are only loaded (the editor). */
    struct SCENE_TREE* tree;
    struct SCENE_PHYSICS* physics;
    struct SCENE_AUDIO* audio;
    const INPUT_ACTION_MAP* input_map;
    const INPUT_ACTION_SNAPSHOT* input_snapshot;
    PFN_script_host_resolve resolve;
    void* resolve_user;
    /** @brief Ask io/file_watch.h about the files of the scripts, so script_host_file_changed hears of a saved file at once (the editor, where nothing runs). */
    b8 watches_files;
} SCRIPT_HOST_CONFIG;

/** @brief 0 without memory. Backends that are not built in (-Dscript-yscript=false, -Dscript-wasm=false) are left out. */
YAPI SCRIPT_HOST* script_host_create(const SCRIPT_HOST_CONFIG* config);
/** @brief Calls on_destroy of what is left, while the scene is still there. Can be 0. */
YAPI void script_host_destroy(SCRIPT_HOST* host);

/** @brief Loads the scripts that new Script components name, then on_create of new instances and on_fixed_update. */
YAPI void script_host_fixed_update(SCRIPT_HOST* host, f32 fixed_dt, f64 time, u64 step);
/** @brief Loads the scripts that new Script components name, then on_create of new instances and on_update. Loads changed files again, four times per second at most. */
YAPI void script_host_update(SCRIPT_HOST* host, f32 delta_time, f64 time, u64 frame);

/** @brief Loads the script (once, then it is kept). False, with the reason in the log, if it can't be found or doesn't compile. */
YAPI b8 script_host_module_get(SCRIPT_HOST* host, ASSET_ID script, YSCRIPT_MODULE_HANDLE* out_module);
/** @brief The reflected `var`s of a script, as the Inspector shows them. 0 if it can't be loaded. Valid until the script is loaded again. */
YAPI const YSTRUCT_DESC* script_host_schema(SCRIPT_HOST* host, ASSET_ID script);
/** @brief The last load/reload error for `script`, or "" if ok or unknown. */
YAPI const char* script_host_error(const SCRIPT_HOST* host, ASSET_ID script);
/** @brief Re-resolves previously missing or moved script entries (updates file watches and reloads if paths changed). */
YAPI void script_host_refresh_paths(SCRIPT_HOST* host);
/**
 * @brief Looks at the files of the loaded scripts, and loads those again that changed and stayed the same for one more look
 * (as in io/file_watch.h). A script that doesn't compile is told about, and the old one goes on.
 * @returns How many were loaded again. `generation` counts them all: it rises with each, so panels know to draw again.
 */
YAPI u32 script_host_reload_changed(SCRIPT_HOST* host);
YAPI u32 script_host_generation(const SCRIPT_HOST* host);
/** @brief EVENT_CODE_FILE_CHANGED of a watch (SCRIPT_HOST_CONFIG::watches_files): loads that script again without waiting for another look. Returns true if it reloaded or its error state changed. */
YAPI b8 script_host_file_changed(SCRIPT_HOST* host, u32 watch);

YAPI YSCRIPT_RUNTIME* script_host_runtime(SCRIPT_HOST* host);
/** @brief Instances that are running. */
YAPI u32 script_host_active_count(const SCRIPT_HOST* host);
/** @brief Copies deduplicated source lines executed recently by active instances of `script`. */
YAPI u32 script_host_exec_trace(const SCRIPT_HOST* host, ASSET_ID script, u32* out_lines, u32 max_lines, u64* out_seq);
/** @brief Returns the first active instance handle running `script`, or YSCRIPT_INSTANCE_HANDLE_INVALID. */
YAPI YSCRIPT_INSTANCE_HANDLE script_host_first_instance(const SCRIPT_HOST* host, ASSET_ID script);
/** @brief Enables/syncs breakpoints onto all live YScript instances running `script`. Returns instances updated. */
YAPI u32 script_host_debug_sync_breakpoints(SCRIPT_HOST* host, ASSET_ID script, const u32* lines, u32 count);
