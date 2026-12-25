#pragma once
// Choosing files to open, a place to save, or a folder: places, a path to click or type, search, sorting, new folders.
// The program's own file dialog is made of it (ywmaa_ui_file_dialog.h); in an editor it can also be in a pane.
// No renderer, platform or Emscripten includes. Where the files come from is a UI_FILE_SOURCE.
//
//     static UI_FILE_PICKER picker;  // big: keep it with your data. Zeroed, with the folder it starts in
//     switch (ui_file_picker("files", &picker, &config, &source)) {
//         case UI_FILE_PICKER_CHOSEN: size = ui_file_picker_paths(&picker, paths, sizeof(paths), &count); break;
//         ...
//     }

#include "ui_widgets.h"
#include "io/folder_view.h"

#define UI_FILE_PICKER_HISTORY 16

typedef enum E_UI_FILE_PICKER_KIND { UI_FILE_PICKER_OPEN = 0, UI_FILE_PICKER_SAVE, UI_FILE_PICKER_FOLDER } E_UI_FILE_PICKER_KIND;

typedef struct UI_FILE_PICKER_FILTER {
    const char* name;
    const char* patterns;  // "*.png;*.jpg"
} UI_FILE_PICKER_FILTER;

typedef struct UI_FILE_PICKER_CONFIG {
    E_UI_FILE_PICKER_KIND kind;
    b8 is_multiple;  // for opening
    b8 is_alone;     // it has a window to itself, so it always has the keyboard
    const UI_FILE_PICKER_FILTER* filters;
    u32 filter_count;
} UI_FILE_PICKER_CONFIG;

// As the functions of io/folder_view.h, which belong here outside of tests: {view, folder_view_get, folder_view_places_get,
// folder_view_folder_create, folder_view_create_state}.
typedef struct UI_FILE_SOURCE {
    FOLDER_VIEW* view;
    void (*get)(FOLDER_VIEW* view, const FOLDER_QUERY* query, FOLDER_RESULT* out_result);
    void (*places_get)(FOLDER_VIEW* view, FOLDER_RESULT* out_result);
    void (*folder_create)(FOLDER_VIEW* view, const char* path);
    E_FOLDER_STATE (*create_state)(const FOLDER_VIEW* view);
} UI_FILE_SOURCE;

typedef enum E_UI_FILE_PICKER_PROBLEM {
    UI_FILE_PROBLEM_NONE = 0,
    UI_FILE_PROBLEM_MISSING,   // a name that was typed
    UI_FILE_PROBLEM_CREATE,    // the new folder can't be made
    UI_FILE_PROBLEM_TOO_LONG
} E_UI_FILE_PICKER_PROBLEM;

typedef struct UI_FILE_PICKER {
    char folder[FOLDER_PATH_MAX];  // a full path, with / between folders
    char name[FOLDER_PATH_MAX];    // for saving: what is in the field
    i32 filter;
    b8 shows_hidden;
    //START Its own
    b8 is_started, has_loaded;
    UI_TABLE_STATE table;
    f32 table_width;
    char search[64];
    u32 refresh;
    char history[UI_FILE_PICKER_HISTORY][FOLDER_PATH_MAX];
    u32 history_count, history_at;
    b8 edits_path, starts_path;
    char path[FOLDER_PATH_MAX];
    b8 names_folder, creates_folder;
    char new_name[128], new_path[FOLDER_PATH_MAX];
    // A name that was typed. What it is shows once its folder has been read.
    b8 has_wanted, wanted_from_path;
    char wanted[FOLDER_PATH_MAX];
    b8 asks_replace;
    char chosen[FOLDER_PATH_MAX];  // empty: the marked entries
    E_UI_FILE_PICKER_PROBLEM problem;
    u32 cursor, anchor;            // rows
    b8 moves_cursor;               // the cursor's row gets the focus
    UI_ID row_id;                  // the row that has it
    b8 had_focus;                  // the list
    b8 had_popup;
    f32 loading_time;
    char typed[32];                // finds a row
    f32 typed_age;
    FOLDER_ENTRY* const* entries;  // of this frame
    u32 entry_count;
    //END Its own
} UI_FILE_PICKER;

typedef enum E_UI_FILE_PICKER { UI_FILE_PICKER_NONE = 0, UI_FILE_PICKER_CHOSEN, UI_FILE_PICKER_CANCELLED } E_UI_FILE_PICKER;

// Fills its parent. The answer comes once.
YAPI E_UI_FILE_PICKER ui_file_picker(const char* label, UI_FILE_PICKER* picker, const UI_FILE_PICKER_CONFIG* config, const UI_FILE_SOURCE* source);
// Right after UI_FILE_PICKER_CHOSEN: the full paths one after another, each with its 0. Returns how many bytes that takes,
// and writes only what fits. out may be 0.
YAPI u64 ui_file_picker_paths(const UI_FILE_PICKER* picker, char* out, u64 capacity, u32* out_count);
YAPI void ui_file_picker_go(UI_FILE_PICKER* picker, const char* folder);
