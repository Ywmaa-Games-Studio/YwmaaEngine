#pragma once
// The project's assets as folders and files. It reads the registry, never the disk (apart from the times of files, when they are sorted
// by them), and its lists are only made again when the registry, the folder, the search, the filter or the order changed: an open pane costs the rows that can be seen, however many files there are.

#include <defines.h>
#include <assets/asset_types.h>
#include <io/vfs.h>
#include <math/math_types.h>

#include "asset_browser_places.h"
#include "editor_code_files.h"

struct EDITOR;

typedef struct ASSET_ROW {
    u32 path;  // in the texts
    E_ASSET_TYPE type;
    b8 is_folder;
    b8 is_copy;  // another file has its ID
    i64 time;    // when it was changed, if that is the order
} ASSET_ROW;

typedef enum E_ASSET_FOLDER_ROW {
    ASSET_FOLDER_ROW_FOLDER = 0,
    ASSET_FOLDER_ROW_FAVORITES,  // the title above them
    ASSET_FOLDER_ROW_FAVORITE    // a folder or a file
} E_ASSET_FOLDER_ROW;

typedef struct ASSET_FOLDER_ROW {
    u32 path;
    u32 depth;
    u32 lines;  // editor_tree_lines_build
    E_ASSET_FOLDER_ROW kind;
    b8 is_file;
    b8 has_children;
    b8 is_expanded;
} ASSET_FOLDER_ROW;

/** @brief Two files with the same ID. */
typedef struct ASSET_TWINS {
    char* paths[2];
    i32 renewed;  // which one gets a new ID
} ASSET_TWINS;

typedef struct PANEL_ASSET_BROWSER_STATE {
    char folder[VFS_PATH_MAX];
    char search[128];
    i32 filter;  // in the list of kinds, 0: all
    b8 is_grid;
    ASSET_BROWSER_PLACES places;
    char** expanded;  // folders of the tree, a darray

    //START Lists, made again when they are old. darrays
    b8 is_old;
    u64 revision;
    char search_seen[128];
    i32 filter_seen;
    E_ASSET_SORT sort_seen;
    char* texts;
    ASSET_ROW* rows;
    ASSET_FOLDER_ROW* folders;  // those that can be seen in the tree
    u32 file_count;
    u32 conflict_count;
    //END Lists

    char scroll_to[VFS_PATH_MAX];  // a row that has to be seen, or ""

    char rename_path[VFS_PATH_MAX];  // "": nothing gets another name
    char rename_text[256];
    b8 rename_needs_focus;
    b8 rename_in_tree;  // its row isn't in the list
    b8 has_tree;        // in the last frame
    u64 rename_list;    // the box of the list that its field is in

    char path_text[VFS_PATH_MAX];  // the field above
    b8 path_had_focus;
    b8 path_is_new;  // it has just got the focus
    Vector2 menu_anchor;  // of the menus that aren't for a row

    // Waits for the end of the lists, or for an answer. darrays
    char** move_from;
    char** move_to;
    char** move_breaks;
    b8 is_asking_move;
    char** delete_paths;
    char** delete_users;
    b8 is_asking_delete;
    ASSET_TWINS* twins;
    b8 is_asking_twins;
    char** going;  // to a folder that is being chosen
    char going_to[VFS_PATH_MAX];
    char going_search[128];
    b8 is_asking_folder;
    b8 going_needs_focus;
    char** users;  // what uses an asset
    char used[VFS_PATH_MAX];
    b8 is_showing_users;
} PANEL_ASSET_BROWSER_STATE;

void panel_asset_browser_init(PANEL_ASSET_BROWSER_STATE* state);
void panel_asset_browser_destroy(PANEL_ASSET_BROWSER_STATE* state);
/** @brief Back to the first folder, for another project. */
void panel_asset_browser_reset(PANEL_ASSET_BROWSER_STATE* state);
void panel_asset_browser_build(struct EDITOR* editor);
/** @brief The questions, also while the pane is behind another one. */
void panel_asset_browser_dialogs_build(struct EDITOR* editor);
b8 panel_asset_browser_is_asking(const PANEL_ASSET_BROWSER_STATE* state);

/** @brief Selects a file and shows where it is. */
void panel_asset_browser_show(struct EDITOR* editor, const char* path);
/** @brief Shows where the last selected one is, but keeps a search that finds it. */
void panel_asset_browser_seen(struct EDITOR* editor);
void panel_asset_browser_folder_open(struct EDITOR* editor, const char* folder);
/** @brief A file or folder has another path now. */
void panel_asset_browser_moved(struct EDITOR* editor, const char* from, const char* to);

/** @brief Edits the name of the selected one. */
void panel_asset_browser_rename_begin(struct EDITOR* editor);
/** @brief Files keep their ending, so it isn't in the name. */
void panel_asset_browser_rename_commit(struct EDITOR* editor, const char* name);
/** @brief What was dragged goes into a folder. Asks first if something wouldn't find its files anymore. */
void panel_asset_browser_move_dragged(struct EDITOR* editor, const char* folder);
/** @brief Asks for the folder where the selected ones go. */
void panel_asset_browser_move_ask(struct EDITOR* editor);
/** @brief Shows what uses an asset, or anything in a folder. */
void panel_asset_browser_users_show(struct EDITOR* editor, const char* path);
/** @brief Asks, and says what uses the selected ones. */
void panel_asset_browser_delete_ask(struct EDITOR* editor);
void panel_asset_browser_twins_ask(struct EDITOR* editor);
void panel_asset_browser_twins_fix(struct EDITOR* editor);
b8 panel_asset_browser_folder_new(struct EDITOR* editor);
/** @brief A new file in the folder of the code that is shown. */
b8 panel_asset_browser_code_new(struct EDITOR* editor, E_EDITOR_CODE_FILE kind);
/** @brief A new material in the folder that is shown. */
b8 panel_asset_browser_material_new(struct EDITOR* editor);
/** @brief A new animation graph (.y_anim_graph) in the folder that is shown. */
b8 panel_asset_browser_anim_graph_new(struct EDITOR* editor);
/** @brief A new YScript (.yscript) file in the folder that is shown. */
b8 panel_asset_browser_script_new(struct EDITOR* editor);
/** @brief A new scene with one entity in the folder that is shown. */
b8 panel_asset_browser_scene_new(struct EDITOR* editor);
/** @brief Opens what someone typed into the path. Says it in a toast if it isn't there. */
b8 panel_asset_browser_path_open(struct EDITOR* editor, const char* text);
/** @brief Opens or closes a folder of the tree and all folders in it. */
void panel_asset_browser_expand_all(struct EDITOR* editor, const char* folder, b8 opens);
/** @brief The folder before or after this one. @param step -1 or 1. */
void panel_asset_browser_step(struct EDITOR* editor, i32 step);
/** @brief The project has got code: its folder is there, and open. */
void panel_asset_browser_code_changed(struct EDITOR* editor);
/** @brief Makes the lists again if they are old. */
void panel_asset_browser_refresh(struct EDITOR* editor);
