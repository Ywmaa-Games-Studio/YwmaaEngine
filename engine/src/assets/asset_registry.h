#pragma once

#include "assets/asset_cooked.h"
#include "assets/asset_types.h"
#include "core/uuid.h"
#include "core/ytext.h"
#include "defines.h"

/**
 * Which assets there are: finds the file for an ID, and the ID for a file.
 *
 * It is filled by looking through res:// (and engine://, once that is another folder), or from a file that
 * `zig build` makes of the assets folder for phones and the web. A folder with a file called ".yignore" in it is left out,
 * and so are names that begin with a dot.
 *
 * All functions can be used by several threads, also while another one scans.
 */

/** @brief In the assets folder of apps. The engine reads it instead of looking through the folder. */
#define ASSET_INDEX_PATH "res://asset_index.bin"

typedef struct ASSET_REGISTRY ASSET_REGISTRY;

/** @brief What a scan found, until it is applied. */
typedef struct ASSET_SCAN ASSET_SCAN;

/** @brief A file, or a part of a model. The texts and dependencies stay valid until asset_registry_old_free(), also after another scan. */
typedef struct ASSET_INFO {
    ASSET_ID id;
    /** @brief For a part, the ID of the file it is in. ASSET_ID_NONE for a file. */
    ASSET_ID file_id;
    E_ASSET_TYPE type;
    /** @brief "res://models/fox.glb", also for its parts. */
    const char* path;
    /** @brief "mesh:Fox". "" for a file. */
    const char* key;
    /** @brief What the cooker made of it and the engine loads (assets/asset_cooked.h). "" if it wasn't cooked yet, or is loaded itself. */
    const char* cooked_path;
    /** @brief The assets that a text file, or a .import file, names in [ext_resource]. */
    const ASSET_ID* dependencies;
    u32 dependency_count;
} ASSET_INFO;

/** @brief Two files, or parts of them, with the same ID, usually as one is a copy. The first one has it, and "path" is left out. */
typedef struct ASSET_CONFLICT {
    ASSET_ID id;
    const char* path;
    const char* key;
    const char* other_path;
    const char* other_key;
} ASSET_CONFLICT;

typedef struct ASSET_SCAN_RESULT {
    u32 file_count;
    u32 part_count;
    /** @brief Files whose content was read, as they changed since the last scan or are new. */
    u32 read_count;
    /** @brief Files that got an ID, or new parts. */
    u32 written_count;
    /** @brief Files without an ID. They are left out. */
    u32 missing_count;
    /** @brief IDs that are there twice, and broken files. All are in the log, and left out. */
    u32 error_count;
    /** @brief Assets that something needs and that aren't there. */
    u32 missing_dependency_count;
} ASSET_SCAN_RESULT;

YAPI ASSET_REGISTRY* asset_registry_create(void);
YAPI void asset_registry_destroy(ASSET_REGISTRY* registry);

/**
 * @brief Looks through the assets, and replaces what the registry knew. Moved and renamed files keep their IDs. Only files that
 * are new or changed since the last scan are read.
 * @param write_ids Gives files without an ID one (assets/asset_import.h). For tools and the editor, on the folder that is in
 * source control: `zig build run` works on a copy of it.
 * @param out_result Can be 0.
 * @returns False if res:// can't be read.
 */
YAPI b8 asset_registry_scan(ASSET_REGISTRY* registry, b8 write_ids, ASSET_SCAN_RESULT* out_result);

/** @brief The slow part of a scan, for a thread of its own: it changes nothing in the registry. Hand the result to asset_registry_scan_apply(). */
YAPI ASSET_SCAN* asset_registry_scan_prepare(ASSET_REGISTRY* registry, b8 write_ids);

/**
 * @brief Takes over what a scan found, and frees it.
 * @returns False if the folder can't be read, or if the registry changed meanwhile, so that what the scan found is old. Then the
 * registry stays as it is, and another scan is needed.
 */
YAPI b8 asset_registry_scan_apply(ASSET_SCAN* scan, ASSET_SCAN_RESULT* out_result);

/** @brief Frees the texts of assets from before the last scans. Only when nobody has an ASSET_INFO from then. */
YAPI void asset_registry_old_free(ASSET_REGISTRY* registry);

/** @brief What the cooked files that it finds are for. Without this, what the program was built for. Call it before a scan. */
YAPI void asset_registry_target_set(ASSET_REGISTRY* registry, E_ASSET_TARGET target);

/** @brief Looks again for the cooked files of a model and its parts. The cooker does this. */
YAPI void asset_registry_cooked_update(ASSET_REGISTRY* registry, ASSET_ID model, E_ASSET_TARGET target);

typedef b8 (*PFN_asset_index_filter)(const ASSET_INFO* info, void* user);
typedef b8 (*PFN_asset_index_cooked)(const char* cooked_path, void* user);
typedef void (*PFN_asset_index_deps)(const ASSET_INFO* info, ASSET_ID** out_deps, void* user);

/**
 * @brief Builds the binary `asset_index.bin` buffer in memory with optional entry filtering, cooked availability check,
 *        and augmented dependencies (e.g. cooked model -> texture/material edges). Free with yfree().
 */
YAPI u8* asset_registry_index_build(
    ASSET_REGISTRY* registry,
    PFN_asset_index_filter include,
    PFN_asset_index_cooked is_there,
    PFN_asset_index_deps extra_deps,
    void* user,
    u64* out_size);

/**
 * @brief Saves what the registry knows as one file, with what each asset takes in memory.
 * @param is_there Whether an app has this cooked file: it may leave some out, whose sources it has. Can be 0, then it has all.
 */
YAPI b8 asset_registry_index_write(ASSET_REGISTRY* registry, const char* path, b8 (*is_there)(const char* cooked_path, void* user), void* user);
YAPI b8 asset_registry_index_read(ASSET_REGISTRY* registry, const char* path);

/** @brief Another number after each scan that found something else than before, or index that was read. Not after cooking. */
YAPI u64 asset_registry_revision_get(ASSET_REGISTRY* registry);

/** @brief Files and parts, in the order of their paths. */
YAPI u32 asset_registry_count(ASSET_REGISTRY* registry);
YAPI b8 asset_registry_at(ASSET_REGISTRY* registry, u32 index, ASSET_INFO* out_info);

/** @brief The folders with assets, without a '/' at the end apart from "res://" itself, in the order of their paths. In apps those without files are missing. */
YAPI u32 asset_registry_folder_count(ASSET_REGISTRY* registry);
/** @brief Valid as long as the texts of an ASSET_INFO. 0 if there is none with this index. */
YAPI const char* asset_registry_folder_at(ASSET_REGISTRY* registry, u32 index);

/** @brief Assets that were left out, as another one has their ID. */
YAPI u32 asset_registry_conflict_count(ASSET_REGISTRY* registry);
YAPI b8 asset_registry_conflict_at(ASSET_REGISTRY* registry, u32 index, ASSET_CONFLICT* out_conflict);

YAPI b8 asset_registry_get(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_INFO* out_info);
/** @brief Finds an asset by its path. @param key A part of the model, or "" for the file. */
YAPI b8 asset_registry_find(ASSET_REGISTRY* registry, const char* path, const char* key, ASSET_INFO* out_info);

/**
 * @brief What an asset or a part of a model takes in memory, for the target of the registry. Reads it from its cooked file, or in
 * apps from the index.
 * @returns False, and 0 everywhere, if it isn't known: it wasn't cooked yet, or is of a kind that isn't.
 */
YAPI b8 asset_registry_footprint(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_MEMORY_FOOTPRINT* out_footprint);

/**
 * @brief The same for another target. If it isn't cooked for that one, what is known of a target with textures of the same size counts:
 * PCs have BC7, Android and Quest ASTC with blocks of 4x4, and both take 16 bytes for 16 pixels.
 */
YAPI b8 asset_registry_footprint_for(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, ASSET_MEMORY_FOOTPRINT* out_footprint);

/** @brief The files that name an asset in [ext_resource], in themselves or in their .import file. @returns How many there are, which can be more than max_count. */
YAPI u32 asset_registry_users(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_ID* out_ids, u32 max_count);

/**
 * @brief The file to load for an asset that a text file refers to: by its ID, or by its path if the ID is unknown.
 * For a picture inside a model that is asset_cooked_texture_name().
 * @param registry Can be 0, then only the path counts.
 * @param out_path At least VFS_PATH_MAX bytes.
 * @returns False if neither is known, or it is a part of a model that wasn't cooked yet.
 */
YAPI b8 asset_registry_resolve(ASSET_REGISTRY* registry, YTEXT_ASSET asset, char* out_path);
