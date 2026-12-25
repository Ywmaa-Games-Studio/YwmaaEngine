/**
 * @file platform_file_drop.h
 * @brief Files that the user drags from a file manager onto the window.
 *
 * EVENT_CODE_FILES_DRAGGED while they are over it, EVENT_CODE_FILES_DROPPED when they are let go.
 * Android has none, and Windows reports only the drop.
 *
 * All of this is about the window whose input state is current (see START Windows in platform.h).
 */
#pragma once

#include "defines.h"

/**
 * @brief Whether files are being dragged over the window now, and where, in framebuffer pixels.
 * Use it to highlight what would take them.
 */
YAPI b8 platform_file_drag_get(f32* out_x, f32* out_y);

/** @brief The files dropped last, 0 if that was on another window. */
YAPI u32 platform_dropped_file_count(void);
/**
 * @brief A dropped file or folder: its full path, in UTF-8. Valid until the next drop; copy it to
 * keep it. On web it is a copy inside the page, which the next drop deletes.
 * @return 0 when index is past the last.
 */
YAPI const char* platform_dropped_file_get(u32 index);

//START For the platform layers
/**
 * @brief The path in "file:///home/me/a%20b.png". Not ended with 0, and it may contain one.
 * @param out_path Needs room for length bytes.
 * @return Its length, 0 if it is none.
 */
YAPI u32 platform_file_uri_decode(const char* uri, u32 length, char* out_path);
/** @brief Files are over the window, or moved over it. */
YAPI void platform_files_dragged(f32 x, f32 y);
/** @brief They left it again, or the drag was cancelled. */
YAPI void platform_files_drag_ended(void);
/** @brief Starts the list of a new drop. Then add each file, and finish. */
YAPI void platform_files_drop_begin(void);
YAPI void platform_files_drop_add(const char* path, u32 length);
/** @brief Adds the files of a "text/uri-list", the form Linux desktops use. */
YAPI void platform_files_drop_add_uris(const char* text, u32 length);
/** @brief Sends the events. Nothing is sent when there are no files. */
YAPI void platform_files_drop_finish(f32 x, f32 y);
//END For the platform layers
