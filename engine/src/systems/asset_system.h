#pragma once

#include "assets/asset_handle.h"
#include "core/uuid.h"
#include "defines.h"

/**
 * Everything that is loaded from a file: once, however many use it, and for as long as somebody does.
 *
 *     MODEL_HANDLE fox = model_acquire("fox");  // Returns at once, a worker thread loads it.
 *     const MODEL* model = model_get(fox);      // 0 while it is loading, or when it is gone.
 *     model_release(fox);                       // The last one to do this unloads it, with the next asset_system_update().
 *
 * An asset is known by its ID (assets/asset_registry.h). A name ("fox"), a path ("res://models/fox.glb") and "asset://<ID>" lead
 * to the same one, and it doesn't matter to those who use it where its file is, or whether that is moved. Files without an ID
 * get one from their path.
 *
 * When a file that an asset was made of changes, the asset is loaded again, and takes the place of the old one once it is
 * complete. Handles stay the same. If it can't be loaded, the old one stays. Not in apps, not on Android and the web, and not in
 * programs without importers: there files don't change.
 *
 * This file knows no kind of asset, and not the renderer. Kinds are added with asset_system_kind_add(): the engine's are in
 * texture_system.c, material_system.c, model_system.c, resources/skybox.c and audio/audio_system.c.
 *
 * Everything but ASSET_KIND.load is for the main thread.
 */

typedef enum E_ASSET_STATE {
    ASSET_STATE_NONE,     // The handle is of nothing, or of something that is gone.
    ASSET_STATE_LOADING,  // For the first time. While it is loaded again it stays ready.
    ASSET_STATE_READY,
    ASSET_STATE_FAILED,   // The log says why. It is tried again when its files change.
} E_ASSET_STATE;

typedef enum E_ASSET_USABLE {
    ASSET_USABLE_YES,
    ASSET_USABLE_LATER,  // Its shader is still being compiled, for example.
    ASSET_USABLE_NEVER,
} E_ASSET_USABLE;

/** @brief One run of loading an asset, for the functions of its kind. */
typedef struct ASSET_LOAD {
    /** @brief What finds its file: a path, or if that is unknown the name that was asked for. */
    const char* name;
    ASSET_ID id;
    /** @brief data_size bytes for what `load` makes and `finish` takes. Zeroed at first. */
    void* data;
    /** @brief preview_size bytes for what can be known early. Fill it in `load` and call asset_load_preview_show(). */
    void* preview;
} ASSET_LOAD;

/** @brief How a kind of asset is loaded. */
typedef struct ASSET_KIND {
    /** @brief "texture". Adding another one with the same name replaces it. */
    const char* name;
    /** @brief The folder in res:// and engine:// where names are looked for. 0: they are paths. */
    const char* folder;
    /** @brief The ends that names don't have, up to a 0, in the order in which they win. Can be 0. */
    const char* const* extensions;
    u64 data_size;
    u64 preview_size;
    /** @brief It has something on the GPU, which goes when the renderer starts again. */
    b8 uses_gpu;

    /** @brief Optional: what is there from the start, before it is loaded, so that its address can stay the same. */
    void* (*create)(const char* name);
    /** @brief Reads the files, on a worker thread. Has to name them with asset_load_source_add(), also when it fails. */
    b8 (*load)(ASSET_LOAD* load);
    /**
     * @brief Makes what is used of it, on the main thread.
     * @param old What is used so far, or 0. It can be returned again if it was changed itself.
     * @returns 0 if that failed. `old` has to work as before then.
     */
    void* (*finish)(ASSET_LOAD* load, void* old);
    /** @brief Optional. A new version only takes the place of the old one when it is usable. Called once per update until then. */
    E_ASSET_USABLE (*usable)(void* value);
    /** @brief Frees what is left in the data: after `finish`, and when that isn't called any more. */
    void (*discard)(void* data);
    /** @brief Frees what `create` or `finish` returned. Frames that show it may still be drawn. */
    void (*destroy)(void* value);
} ASSET_KIND;

YAPI b8 asset_system_init(u64* memory_requirement, void* memory, void* config);
/** @brief Frees all assets, also those somebody still uses. No jobs may be running. */
YAPI void asset_system_shutdown(void* memory);
/** @brief On every turn of the main loop, also when nothing is drawn. */
YAPI void asset_system_update(void);

/** @returns The number of the kind, or INVALID_ID if there is no room. A kind keeps its number. */
YAPI u32 asset_system_kind_add(const ASSET_KIND* kind);

//START Using assets
/** @brief Takes part in an asset, and starts to load it if nobody did yet. */
YAPI ASSET_HANDLE asset_system_acquire(u32 kind, const char* name);
YAPI ASSET_HANDLE asset_system_acquire_id(u32 kind, ASSET_ID id);
/** @brief One more user for something that is there. @returns False, and nothing happens, if it is gone. */
YAPI b8 asset_system_reference_add(ASSET_HANDLE handle);
/** @brief The other end of acquiring. With one that is gone it only says so in the log. An unset one is fine. */
YAPI void asset_system_release(ASSET_HANDLE handle);
/** @brief The asset with this name if it is there, without another user. */
YAPI ASSET_HANDLE asset_system_find(u32 kind, const char* name);

/** @brief What `finish` or `create` of its kind returned. 0 if there is nothing, or the handle is of another kind. Don't keep it: ask again each time. */
YAPI void* asset_system_value_get(ASSET_HANDLE handle, u32 kind);
YAPI E_ASSET_STATE asset_system_state_get(ASSET_HANDLE handle);
/** @brief What the kind knows before the asset is loaded, or 0. */
YAPI const void* asset_system_preview_get(ASSET_HANDLE handle);
/** @brief Waits until an asset is loaded, and all others that are loading. For tools and the start of a program. */
YAPI void asset_system_wait(ASSET_HANDLE handle);
/** @brief Changes when any asset is ready, replaced, or known a bit better. */
YAPI u64 asset_system_revision_get(void);
/** @brief Loads an asset again, as when its file changed. */
YAPI void asset_system_reload(ASSET_HANDLE handle);
/**
 * @brief For ASSET_KIND.finish, when the file that an asset is inside of was loaded again: loads it again too, if it is a part of a
 * model ("cooked://<ID>"). Does nothing for others, and when it is being loaded again already.
 */
void asset_system_part_reload(ASSET_HANDLE handle);
/** @brief Whether changed files are noticed here. */
YAPI b8 asset_system_is_watching(void);

/**
 * @brief Looks for files that are new, moved or gone, on a worker thread. Only files that changed are read. Those that are loaded are
 * noticed without it, so this is for editors: when their window gets the focus, for example. Does nothing where files don't change.
 * @param write_ids New files get their IDs (assets/asset_import.h).
 */
YAPI void asset_system_look(b8 write_ids);
YAPI b8 asset_system_is_looking(void);

typedef enum E_ASSET_IMPORT {
    ASSET_IMPORT_NONE,  // Nobody asked for it yet.
    ASSET_IMPORT_RUNNING,
    ASSET_IMPORT_DONE,
    ASSET_IMPORT_FAILED,  // The log says why. What was there before stays.
} E_ASSET_IMPORT;

/**
 * @brief Cooks a model or a texture on a worker thread, if something changed.
 * @param id The asset or a part of it.
 * @param is_reload Loads it again after that wherever it is used, also if nothing changed. Works for all kinds.
 * @returns False if it is unknown, or can't be cooked here: in apps and in programs without importers.
 */
YAPI b8 asset_system_import(ASSET_ID id, b8 is_reload);
/** @brief How the last asset_system_import() of an asset goes. */
YAPI E_ASSET_IMPORT asset_system_import_state(ASSET_ID id);

typedef struct ASSET_USE {
    ASSET_HANDLE handle;
    u32 kind;
    const char* kind_name;
    ASSET_ID id;
    /** @brief Its file, or "" if that is unknown. Until the next update. */
    const char* path;
    u32 reference_count;
    E_ASSET_STATE state;
} ASSET_USE;
/** @brief For lists of what is loaded. Counts up; places in between can be free. */
YAPI u32 asset_system_place_count(void);
YAPI b8 asset_system_place_get(u32 place, ASSET_USE* out_use);
//END Using assets

//START For ASSET_KIND.load, on a worker thread
/** @brief Names a file that the asset was made of, or would be if it was there. */
YAPI void asset_load_source_add(ASSET_LOAD* load, const char* path);
/** @brief The preview is filled in and may be used. Don't change it any more. */
YAPI void asset_load_preview_show(ASSET_LOAD* load);
//END For ASSET_KIND.load

//START For the engine, when the renderer starts again
/** @brief Frees everything that has something on the GPU. Its handles and users stay. Nothing may be loading. */
void asset_system_gpu_release(void);
/** @brief Loads it again. */
void asset_system_gpu_restore(void);
//END For the engine
