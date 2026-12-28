#pragma once

#include "assets/asset_types.h"
#include "core/uuid.h"
#include "core/ytext.h"
#include "defines.h"
#include "resources/resource_types.h"

/**
 * The IDs of assets, where they are kept:
 * - The engine's own text files (materials, scenes, prefabs) have `id = "..."` inside.
 * - Images, models, fonts and shaders have a file beside them, "fox.glb.import":
 *
 *     !version = 1
 *     id = "6f1e2c4a-9b3d-4e7f-8a1c-2d5e6f7a8b9c"
 *     importer = "gltf"
 *     type = "model"
 *
 *     [settings]             # how to import it. Missing ones have their defaults
 *     scale = 2.0
 *
 *     [sub_assets]           # the IDs of what is in it (assets/asset_model.h)
 *     mesh:Fox = "2c3d4e5f-6071-4892-a3b4-c5d6e7e8f90a"
 *
 *     [sub_asset_overrides]  # changes to a part that stay when the model is exported again
 *     mat:Fur.material = @ext(1)
 *     anim:Walk.events = [{ name = "step", sound = @ext(2), time = 0.2, volume = 0.5 }, { name = "step", time = 0.7 }]
 *
 * Both belong into source control, and are moved together with their file. Nothing in them depends on the computer or on
 * what is in the file apart from its parts, so an edited image or model leaves them as they are.
 */

#define ASSET_IMPORT_EXTENSION ".import"

/** @brief The path of the file with the ID of an asset, "res://models/fox.glb.import". @param out_path At least VFS_PATH_MAX bytes. */
YAPI b8 asset_import_path(const char* asset_path, char* out_path);

/**
 * @brief Gives an asset its ID if it has none, and new parts of a model theirs. IDs that are there never change. Those of
 * parts that are gone are kept, for when they come back.
 * @param out_changed Whether a file was written. Can be 0.
 * @returns False, with an error in the log, if a file is broken. It is left alone then.
 */
YAPI b8 asset_id_ensure(const char* asset_path, b8* out_changed);

//START Settings
typedef enum E_ASSET_SETTING {
    ASSET_SETTING_BOOL,
    ASSET_SETTING_NUMBER,
    ASSET_SETTING_CHOICE,
} E_ASSET_SETTING;

/** @brief A line that can stand in the [settings] of a .import file. */
typedef struct ASSET_SETTING {
    const char* key;
    E_ASSET_SETTING type;
    /** @brief If the line is missing. For a choice the index in it. */
    f64 default_value;
    /** @brief Up to a 0. */
    const char* const* choices;
    /** @brief For editors. */
    const char* label;
    const char* tooltip;
} ASSET_SETTING;

/** @brief What can be set for a type of asset. The cooker (assets/asset_cooker.h) knows these. @returns 0, and a count of 0, if that is nothing. */
YAPI const ASSET_SETTING* asset_import_settings(E_ASSET_TYPE type, u32* out_count);

/** @brief The end of a key in [sub_asset_overrides] that puts another material in place of one in the model: "mat:Fur.material". */
#define ASSET_OVERRIDE_MATERIAL ".material"
/**
 * @brief The material that is used in place of one in a model.
 * @param key Of the part, "mat:Fur".
 * @returns False if it is the one in the model.
 */
YAPI b8 asset_import_material_get(YTEXT* import, const char* key, YTEXT_ASSET* out_asset);

/** @brief The end of a key in [sub_asset_overrides] with the events of an animation: "anim:Walk.events". */
#define ASSET_OVERRIDE_EVENTS ".events"
/** @brief More than any animation should have. */
#define ASSET_EVENTS_MAX 256
/**
 * @brief The events that an animation of a model has been given, by their times.
 * @param key Of the part, "anim:Walk".
 * @returns How many there are. Those that can't be read are left out, with a warning in the log.
 */
YAPI u32 asset_import_events_get(YTEXT* import, const char* key, ANIMATION_EVENT out_events[ASSET_EVENTS_MAX]);
typedef const char* (*PFN_ASSET_PATH_GET)(ASSET_ID id, void* user);
/** @brief Writes them into the document. 0 events take the line away. @param path_get Where the file of a sound is, which is written beside its ID. */
YAPI b8 asset_import_events_set(YTEXT* import, const char* key, const ANIMATION_EVENT* events, u32 count, PFN_ASSET_PATH_GET path_get, void* user);

/** @brief The end of a key in [sub_asset_overrides] with the sockets of a skeleton: "skel:Rig.sockets". */
#define ASSET_OVERRIDE_SOCKETS ".sockets"
#define ASSET_SOCKETS_MAX 64

typedef struct ASSET_IMPORT_SOCKET {
    char name[SKELETON_NAME_MAX_LENGTH];
    char joint[SKELETON_NAME_MAX_LENGTH];
    Vector3 position;
    Quaternion rotation;
    Vector3 scale;
} ASSET_IMPORT_SOCKET;

/** @brief Reads named attachment sockets authored on a skeleton key ("skel:Rig") in [sub_asset_overrides]. */
YAPI u32 asset_import_sockets_get(YTEXT* import, const char* key, ASSET_IMPORT_SOCKET out_sockets[ASSET_SOCKETS_MAX]);
/** @brief Writes named attachment sockets into the document (canonical ytext, omitting identity defaults). 0 sockets removes the line. */
YAPI b8 asset_import_sockets_set(YTEXT* import, const char* key, const ASSET_IMPORT_SOCKET* sockets, u32 count);
//END Settings

/** @brief Gives an asset and its parts new IDs, for a copy of another one. What refers to the old IDs then means the other. */
YAPI b8 asset_id_renew(const char* asset_path);
