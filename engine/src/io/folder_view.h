#pragma once
// What is in a folder, sorted and filtered, for lists of files that a user looks at: file dialogs, an editor's files.
//
// Folders are read, made and, if they are big, sorted on a thread, so a slow disk or a network folder that doesn't answer
// never stops a frame. Ask with folder_view_get each frame: it says FOLDER_LOADING until the answer is there.
// All functions are for one thread, such as the main one.

#include "defines.h"

#define FOLDER_PATH_MAX 512

typedef enum E_FOLDER_ENTRY {
    FOLDER_ENTRY_FILE = 0,
    FOLDER_ENTRY_FOLDER,
    // Places, see folder_view_places_get.
    FOLDER_ENTRY_HOME,
    FOLDER_ENTRY_DESKTOP,
    FOLDER_ENTRY_DOCUMENTS,
    FOLDER_ENTRY_DOWNLOADS,
    FOLDER_ENTRY_PICTURES,
    FOLDER_ENTRY_MUSIC,
    FOLDER_ENTRY_VIDEOS,
    FOLDER_ENTRY_DRIVE
} E_FOLDER_ENTRY;

typedef struct FOLDER_ENTRY {
    const char* name;  // of a place: its full path
    u64 size;          // bytes
    i64 modified;      // seconds since 1970, UTC
    // The same in local time.
    u16 year;
    u8 month, day, hour, minute;
    u8 kind;  // E_FOLDER_ENTRY
    b8 is_hidden;
    b8 is_selected;  // yours to change
} FOLDER_ENTRY;

typedef enum E_FOLDER_SORT { FOLDER_SORT_NAME = 0, FOLDER_SORT_SIZE, FOLDER_SORT_MODIFIED } E_FOLDER_SORT;

typedef struct FOLDER_QUERY {
    const char* folder;    // a full path, with / between folders also on Windows
    E_FOLDER_SORT sort;    // folders are always first
    b8 is_descending;
    const char* search;    // only names with this in them. 0 or empty: all
    const char* patterns;  // only files that fit, such as "*.png;*.jpg". 0: all
    b8 shows_hidden;
    b8 only_folders;
    u32 refresh;           // another number reads the folder again
} FOLDER_QUERY;

typedef enum E_FOLDER_STATE {
    FOLDER_READY = 0,
    FOLDER_LOADING,
    FOLDER_FAILED  // there is no such folder, or it can't be read
} E_FOLDER_STATE;

typedef struct FOLDER_RESULT {
    E_FOLDER_STATE state;
    FOLDER_ENTRY* const* entries;  // valid until the next call
    u32 count;
    b8 is_changed;  // since the last call: other entries, or another order
} FOLDER_RESULT;

typedef struct FOLDER_VIEW FOLDER_VIEW;

YAPI FOLDER_VIEW* folder_view_create(void);
// Doesn't wait for a thread that still reads.
YAPI void folder_view_destroy(FOLDER_VIEW* view);
YAPI void folder_view_get(FOLDER_VIEW* view, const FOLDER_QUERY* query, FOLDER_RESULT* out_result);
// The user's folders and the drives, for a list next to the files. Read once.
YAPI void folder_view_places_get(FOLDER_VIEW* view, FOLDER_RESULT* out_result);
// Makes a folder. folder_view_create_state tells how it went.
YAPI void folder_view_folder_create(FOLDER_VIEW* view, const char* path);
YAPI E_FOLDER_STATE folder_view_create_state(const FOLDER_VIEW* view);
// The user's own folder, with / between folders. Empty if nobody knows.
YAPI void folder_home_get(char out_path[FOLDER_PATH_MAX]);
