#pragma once
// The files with what belongs to this computer, not to the project.

#include <defines.h>
#include <core/project.h>
#include <systems/performance_overlay.h>

#include "editor_text_editor.h"

#define EDITOR_LAYOUT_MAX 8192

typedef enum E_EDITOR_THEME {
    EDITOR_THEME_SYSTEM = 0,
    EDITOR_THEME_LIGHT,
    EDITOR_THEME_DARK,
    EDITOR_THEME_YWMAA,    // in the colors of the logo
    EDITOR_THEME_CYBERPUNK,
    EDITOR_THEME_UNREAL,   // as Unreal 5
    EDITOR_THEME_BLENDER,  // as Blender
    EDITOR_THEME_GODOT,    // as Godot 4.8, which calls it "Modern"
    EDITOR_THEME_COUNT
} E_EDITOR_THEME;

/** @brief How large everything is, see editor_theme.h. */
typedef enum E_EDITOR_DENSITY {
    EDITOR_DENSITY_AUTO = 0,
    EDITOR_DENSITY_COMPACT,
    EDITOR_DENSITY_TOUCH,
    EDITOR_DENSITY_COUNT
} E_EDITOR_DENSITY;

/** @brief user://editor.cfg: the same for all projects. Inside a game that is the game's folder, so each has its own. */
typedef struct EDITOR_SETTINGS {
    char last_project[VFS_PATH_MAX];
    E_EDITOR_THEME theme;
    E_EDITOR_DENSITY density;
    /** @brief Draws only when something changes. */
    b8 idle_rendering;
    /** @brief In the Viewport. */
    E_PERFORMANCE_OVERLAY performance;
    /** @brief For code. */
    EDITOR_TEXT_EDITOR text_editor;
} EDITOR_SETTINGS;

/** @brief The defaults for what isn't there or is broken. */
void editor_settings_load(const char* path, EDITOR_SETTINGS* out_settings);
/** @brief Keeps what else is in the file. */
b8 editor_settings_save(const char* path, const EDITOR_SETTINGS* settings);

/**
 * @brief The layout in a project's .ywmaa/local.cfg. The one inside a game has its own. False: none was saved.
 * @param out_pane_count How many panes the editor had that saved it. Later ones aren't in it because they didn't exist, not because
 * they were closed.
 */
b8 editor_layout_load(const PROJECT* project, b8 is_embedded, char out_layout[EDITOR_LAYOUT_MAX], u32* out_pane_count);
b8 editor_layout_save(const PROJECT* project, b8 is_embedded, const char* layout, u32 pane_count);

/** @brief Where the Viewport's camera is, and its tools' settings. The same file. */
b8 editor_view_load(const PROJECT* project, char out_view[256]);
b8 editor_view_save(const PROJECT* project, const char* view);

/** @brief Other lines in [editor] of the same file. False: it isn't there, or is longer. */
b8 editor_local_load(const PROJECT* project, const char* key, char* out_value, u64 capacity);
b8 editor_local_save(const PROJECT* project, const char* key, const char* value);

/** @brief The Zig that builds this project, on this computer: zig = "/path/to/zig" in [editor]. False: none is chosen. */
b8 editor_zig_load(const PROJECT* project, char out_path[VFS_PATH_MAX]);
