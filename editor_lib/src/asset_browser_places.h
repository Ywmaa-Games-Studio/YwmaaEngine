#pragma once
// Where one was in the Asset Browser, what is kept at the top of its folders, and how it looks: all of it is saved with the project,
// in .ywmaa/local.cfg.

#include <defines.h>
#include <io/vfs.h>

struct EDITOR;

// Of the grid: how much smaller and larger it can be.
#define ASSET_CELL_SCALE_MIN 0.75f
#define ASSET_CELL_SCALE_MAX 3.0f

typedef enum E_ASSET_SORT {
    ASSET_SORT_NAME = 0,
    ASSET_SORT_NAME_DOWN,
    ASSET_SORT_KIND,
    ASSET_SORT_KIND_DOWN,
    ASSET_SORT_NEWEST,
    ASSET_SORT_OLDEST,
    ASSET_SORT_COUNT
} E_ASSET_SORT;

typedef struct ASSET_BROWSER_PLACES {
    char** visited;    // folders, a darray
    u32 at;            // the one that is shown
    char** favorites;  // files and folders, a darray

    E_ASSET_SORT sort;
    f32 cell_scale;    // of the grid, 1: as always
    f32 tree_width;    // times the font size
    b8 hides_tree;

    b8 is_loaded;
    char saved[256];
} ASSET_BROWSER_PLACES;

void asset_browser_places_init(ASSET_BROWSER_PLACES* places);
void asset_browser_places_destroy(ASSET_BROWSER_PLACES* places);
/** @brief For another project. */
void asset_browser_places_reset(ASSET_BROWSER_PLACES* places);

/** @brief A folder was opened, other than by going back. */
void asset_browser_visited_add(ASSET_BROWSER_PLACES* places, const char* folder);
/** @param step -1 or 1. @returns The folder, or 0 if there is none that way. */
const char* asset_browser_visited_step(ASSET_BROWSER_PLACES* places, i32 step);
b8 asset_browser_visited_can(const ASSET_BROWSER_PLACES* places, i32 step);

b8 asset_browser_favorite_is(const ASSET_BROWSER_PLACES* places, const char* path);
void asset_browser_favorite_toggle(struct EDITOR* editor, const char* path);
/** @brief A file or folder has another path now. */
void asset_browser_places_moved(struct EDITOR* editor, const char* from, const char* to);

/** @brief Every frame of the pane: loads them once, and saves them when they changed and nothing is dragged. */
void asset_browser_places_update(struct EDITOR* editor);

/**
 * @brief What someone typed as a path: "models", "res://models/", "res://models/fox.glb", or the full path of the system.
 * @returns False if it isn't in the project.
 */
b8 asset_browser_path_read(const struct EDITOR* editor, const char* text, char out_path[VFS_PATH_MAX], b8* out_is_folder);

//START Other programs
/** @brief Whether the system's file manager and terminal can be opened here. */
b8 asset_browser_system_is_supported(void);
void asset_browser_file_manager_open(const char* path, b8 is_folder);
void asset_browser_terminal_open(const char* folder);
//END Other programs
