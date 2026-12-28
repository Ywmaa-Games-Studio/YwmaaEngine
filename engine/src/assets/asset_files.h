#pragma once

#include "assets/asset_registry.h"
#include "defines.h"

/**
 * Changes the files of assets from inside a program, for editors: moving, renaming, copying and deleting them.
 *
 * An asset is known by its ID, so it stays the same one wherever its file is. These functions take care of what belongs to it:
 * - Its .import file goes along, and with a model its .bin or .mtl file.
 * - Other files that name it have its path beside its ID, for people who read them. It is corrected right away, and nothing else
 *   in those files changes: comments, the order and all other bytes stay.
 * - The registry is up to date when they return.
 *
 * Everything is in res://. Only on the main thread. A text for the user is written to out_reason if something isn't possible.
 */

#define ASSET_FILES_REASON_MAX 768

/** @brief A file or a folder, with their whole paths: "res://models/fox.glb", "res://models". */
typedef struct ASSET_MOVE {
    const char* from;
    const char* to;
} ASSET_MOVE;

/** @brief What happens while files are moved. Each can be 0. */
typedef struct ASSET_MOVE_EVENTS {
    /** @brief A file or folder of the list has its new path. */
    void (*moved)(const char* from, const char* to, void* user);
    /** @brief A file was written as it named something that has moved. The path is its new one if it was moved itself. */
    void (*corrected)(const char* path, void* user);
    void* user;
} ASSET_MOVE_EVENTS;

/** @param user_path The file that needs the other one. */
typedef void (*PFN_asset_files_use)(const char* user_path, const char* path, void* user);

/** @brief Whether a file or folder can have this name on all systems, "fox.glb". @param out_reason At least ASSET_FILES_REASON_MAX bytes. */
YAPI b8 asset_files_name_check(const char* name, char* out_reason);

/** @brief Whether they can be moved: nothing is replaced, and files keep their kind. asset_files_move() looks itself. */
YAPI b8 asset_files_move_check(const ASSET_MOVE* moves, u32 count, char* out_reason);

/**
 * @brief Calls a function for each file that is found by its place and not by its ID, and that the model which needs it wouldn't find
 * any more: the pictures of .gltf, .obj and .glb files that are outside of them. Models that were never cooked aren't known.
 * @returns How many there are.
 */
YAPI u32 asset_files_move_breaks(ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count, PFN_asset_files_use function, void* user);

/**
 * @brief Moves files and folders, or gives them other names. What is inside of another one of the list goes along with it.
 * @param events Can be 0.
 * @returns False, and all is where it was, if one of them can't be moved.
 */
YAPI b8 asset_files_move(ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count, const ASSET_MOVE_EVENTS* events, char* out_reason);

/**
 * @brief Copies files and folders. Each copy is an asset of its own right away, with a new ID also for the parts of a model.
 * @param copies The paths of the copies are new ones. The files can also be in engine://.
 * What a copy refers to stays the same: a scene that is copied together with its material still has the first one.
 * A license beside a file always comes along: "fox_license.txt" is for all files there that begin with "fox".
 * @returns False, and there are no copies, if one of them can't be made.
 */
YAPI b8 asset_files_copy(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, char* out_reason);

/**
 * @brief The same, but the copies refer to each other, and no longer to what they are copies of. For taking assets out of engine://.
 * The folders of the copies are made.
 * @param links Files that have a copy already, which is used too.
 */
YAPI b8 asset_files_copy_linked(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, const ASSET_MOVE* links, u32 link_count, char* out_reason);

/** @brief A file that a copy needs. */
typedef struct ASSET_COPY_NEED {
    const char* user_path;
    const char* path;
    /** @brief Where its own copy goes: the same place in res://, or where the model that needs it finds it. */
    const char* to;
    /** @brief The same file is there already, so it is one for `links`. */
    b8 is_there;
} ASSET_COPY_NEED;
typedef void (*PFN_asset_copy_need)(const ASSET_COPY_NEED* need, void* user);

/**
 * @brief Calls a function for each file outside of res:// that copies would still need from there, and for what those need in turn.
 * Each once, and none that is copied anyway. Pictures that a model finds by their place are only known if it was cooked.
 * @param function Can be 0. The texts are only valid in it.
 * @returns How many there are.
 */
YAPI u32 asset_files_copy_needs(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, PFN_asset_copy_need function, void* user);

/** @brief As asset_files_move_breaks(), for the models that are copied. */
YAPI u32 asset_files_copy_breaks(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, PFN_asset_files_use function, void* user);

/**
 * @brief Calls a function for each file that needs one of these files, or a part of it, or something in these folders, and isn't
 * among them itself. For asking before they are deleted.
 * @param function Can be 0.
 * @returns How many there are.
 */
YAPI u32 asset_files_users(ASSET_REGISTRY* registry, const char* const* paths, u32 count, PFN_asset_files_use function, void* user);

/**
 * @brief Deletes files and folders with everything in them.
 * @param to_trash Moves them into the trash of the system (platform/platform_trash.h). Otherwise they are gone for good.
 * @returns False if one of them couldn't be deleted. Those before it are gone then.
 */
YAPI b8 asset_files_remove(ASSET_REGISTRY* registry, const char* const* paths, u32 count, b8 to_trash, char* out_reason);

/** @brief Makes a folder, "res://models/animals". */
YAPI b8 asset_files_folder_create(ASSET_REGISTRY* registry, const char* path, char* out_reason);
