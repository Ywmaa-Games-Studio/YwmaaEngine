/**
 * @file platform_drag_out.h
 * @brief For the platform layers: what platform_drag_out_begin was given, kept until the next one, because the program it is
 * dropped on reads it later. Programs use platform_drag_out_begin in platform.h.
 */
#pragma once

#include "platform/platform.h"

/** @brief Keeps a copy. False if there is nothing in it, a file isn't given with its full path, or there is no memory. */
YAPI b8 platform_drag_out_keep(const PLATFORM_DRAG_CONTENT* content);
YAPI u32 platform_drag_out_file_count(void);
/** @brief 0 when index is past the last. */
YAPI const char* platform_drag_out_file_get(u32 index);
/** @brief The files as a "text/uri-list", 0 if there are none. */
YAPI const char* platform_drag_out_uris(u32* out_length);
/** @brief 0 if there is none. */
YAPI const char* platform_drag_out_text(u32* out_length);

/**
 * @brief "/home/me/a b.png" as "file:///home/me/a%20b.png", ended with 0. The other way is platform_file_uri_decode.
 * @param out_uri Needs room for length * 3 + 8 bytes.
 * @return Its length.
 */
YAPI u32 platform_file_uri_encode(const char* path, u32 length, char* out_uri);
