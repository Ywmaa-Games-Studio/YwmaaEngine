#pragma once

#include "defines.h"

/**
 * The system's trash, from which the user can take things back with the file manager.
 *
 * Linux and the BSDs (the "Trash" of freedesktop.org, as GNOME, KDE and others have it), Windows and macOS have one. Android, the
 * web and the Quest don't.
 */

/** @brief Whether there is one on this system. A folder on some network drives and phones may still have none. */
YAPI b8 platform_trash_is_supported(void);

/**
 * @brief Moves a file, or a folder with everything in it, into the trash.
 * @param path A path of the system, or one with a mount (io/vfs.h).
 * @returns False, and nothing changed, if that isn't possible. The log says why.
 */
YAPI b8 platform_trash(const char* path);
