#pragma once

#include "defines.h"

// Paths that name a mount instead of a folder of the system: "res://textures/logo.png". filesystem_open and
// filesystem_exists take them like any other path, so most code only needs to write them.
//
//     res://     the program's assets
//     engine://  the engine's own assets, such as its shaders. Read only
//     cache://   what can be made again from other files, in .ywmaa/cache
//     user://    settings and saved games, in the user's own folder. On the web it is gone when the page closes
//
// "picked://3/a.png" isn't a mount, but a file the user chose, see filesystem.h.
//
// Plugins and packages can add more. Names are case-sensitive on every platform, even where the system's files aren't.

// The longest path, with its end, both before and after a mount's folder is put in its place.
#define VFS_PATH_MAX 512
#define VFS_MOUNT_NAME_MAX 32
#define VFS_MOUNT_COUNT_MAX 16

/** @brief Whether a path begins with a mount, known or not. "C:/file" and "folder/file" don't. */
YAPI b8 vfs_path_is(const char* path);

/**
 * @brief Writes a path in its one normal form: forward slashes only, without empty parts, "." and "..".
 * @param path A path with a mount.
 * @param out_path Where to write it. May not overlap path.
 * @param size The size of out_path in bytes.
 * @returns False if it has no mount, leaves it with "..", or doesn't fit.
 */
YAPI b8 vfs_path_normalize(const char* path, char* out_path, u64 size);

/**
 * @brief Adds a mount, or changes the folder of one. The folder doesn't have to exist yet: writing a file creates it.
 * Adding is safe while other threads open files. Changing and removing one isn't, if they use the same mount.
 * @param name Two or more letters, digits, '-' or '_', beginning with a letter, without "://".
 * @param folder A folder of the system, absolute or relative to the working directory.
 * @param is_read_only Whether opening its files for writing fails.
 */
YAPI b8 vfs_mount(const char* name, const char* folder, b8 is_read_only);

/** @brief Removes a mount. Does nothing if there is none with this name. */
YAPI void vfs_unmount(const char* name);

/**
 * @brief Adds cache:// and user://. The engine does this when it starts.
 * @param application_name Names the program's folder among those of the user's other programs.
 */
YAPI b8 vfs_mount_defaults(const char* application_name);

/** @brief Whether two mounts are both there and show the same folder or archive. */
YAPI b8 vfs_mounts_same(const char* name0, const char* name1);

/** @brief Whether a mount currently points to an OS folder. */
YAPI b8 vfs_mount_has_folder(const char* name);

/**
 * @brief Finds the system's path for one with a mount. Doesn't allocate, and doesn't look whether the file exists.
 * @param path A path with a mount.
 * @param for_writing Fails for mounts that are read only.
 * @param out_path Where to write the system's path.
 * @param size The size of out_path in bytes.
 * @returns False, with an error in the log, if the path is wrong or its mount is unknown or read only.
 */
YAPI b8 vfs_resolve(const char* path, b8 for_writing, char* out_path, u64 size);
