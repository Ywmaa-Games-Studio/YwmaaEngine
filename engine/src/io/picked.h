/**
 * @file picked.h
 * @brief Files and folders that the user chose in a dialog of the system, where that gives no path: on web and Android.
 *
 * They have addresses such as "picked://3/My photo.png", and in a chosen folder "picked://4/Pictures/2026/a.png". All of
 * filesystem.h takes them. This is for the platform layers: they say what was chosen, and give the streams.
 *
 * Nothing is here before the first dialog.
 */
#pragma once

#include "defines.h"
#include "io/filesystem.h"

#define PICKED_PREFIX "picked://"

/** @brief All may be called on any thread. A reference is the platform's own number for a file or folder. */
typedef struct PICKED_BACKEND {
    /** @brief A FILE* at the start of the file. 0: it can't, and has said why in the log. */
    void* (*read)(u64 reference, const char* path);
    /** @brief A FILE* that takes the new content. After it is closed, picked_save_ended has to come. */
    void* (*write)(u32 node, u64 reference, const char* path);
    /** @brief A new file or folder in one. It may be made later: write waits for it. */
    b8 (*create)(u64 parent, const char* name, b8 is_folder, u64* out_reference);
    b8 (*remove)(u64 reference);
    /** @brief Reads what is in a folder and calls picked_add for each. May wait for the system. */
    b8 (*list)(u32 node, u64 reference);
    /** @brief The program is done with it. */
    void (*release)(u64 reference);
} PICKED_BACKEND;

typedef struct PICKED_ITEM {
    const char* name;
    u64 reference;
    u64 size;
    i64 modified;  // seconds since 1970
    b8 is_folder;
    b8 is_writable;  // only for what was chosen itself: all in a folder is as the folder
    b8 is_listed;    // a folder whose content is added right after it
} PICKED_ITEM;

/** @brief Has to come before everything else here. */
YAPI void picked_start(const PICKED_BACKEND* backend);
/** @brief Forgets everything. Waits a moment for saves that aren't done. */
YAPI void picked_stop(void);
/**
 * @param parent A folder's node, 0: this was chosen itself.
 * @return Its node, never 0. The one that is there already, if the folder has that name.
 */
YAPI u32 picked_add(u32 parent, const PICKED_ITEM* item);
/** @brief Its address. @return Its length without the end, also if out is 0 or too small. */
YAPI u32 picked_path_get(u32 node, char* out, u32 size);
/** @brief The platform's reference of an address, 0: there is none. */
YAPI u64 picked_reference_get(const char* path);
/** @brief A save is over. The program hears of it in its next frame. On any thread. */
YAPI void picked_save_ended(u32 node, E_FILE_SAVE_RESULT result, u64 size);

/** @brief For the engine: sends the events of saves. In each round of its loop. */
YAPI void picked_update(void);

//START For filesystem.c
/** @brief What filesystem.c calls for these addresses, once there are any. Tools use it without the rest of the engine. */
typedef struct PICKED_FILES {
    b8 (*visit)(const char* path, PFN_filesystem_visit function, void* user);
    b8 (*info)(const char* path, FILESYSTEM_ENTRY* out_entry);  // the name isn't set
    b8 (*is_writable)(const char* path);
    b8 (*folder_create)(const char* path);
    b8 (*remove)(const char* path);
    void* (*open)(const char* path, b8 for_writing);
    void (*release)(const char* path);
} PICKED_FILES;
void filesystem_picked_set(const PICKED_FILES* files);
//END For filesystem.c
