#pragma once

#include "editor.h"
#include "editor_console.h"
#include "editor_memory_overlay.h"
#include "editor_settings.h"
#include "panel_profiler.h"

#include <input/input.h>
#include <ui/ui_dock.h>

// Saved in layouts: a pane keeps its number, and new ones go at the end.
typedef enum E_EDITOR_PANE {
    EDITOR_PANE_PROJECT = 0,
    EDITOR_PANE_CONSOLE,
    EDITOR_PANE_PROFILER,
    EDITOR_PANE_COUNT
} E_EDITOR_PANE;

typedef struct EDITOR_SCENE_LIST {
    char** paths;  // darrays
    ASSET_ID* ids;
} EDITOR_SCENE_LIST;

struct EDITOR {
    b8 is_embedded;
    EDITOR_SETTINGS settings;
    EDITOR_SETTINGS settings_saved;
    b8 is_theme_set;
    char message[256];  // on the start screen

    b8 has_project;
    PROJECT project;
    PROJECT project_saved;
    EDITOR_SCENE_LIST scenes;

    UI_DOCK_SPACE dock;
    UI_DOCK_SPACE dock_seen;  // to notice changes cheaply
    char layout_saved[EDITOR_LAYOUT_MAX];

    u32 dialog;  // the file dialog that is open, or 0
    b8 dialog_creates;
    char pending_path[VFS_PATH_MAX];  // what it answered

    E_KEYS shortcut;  // pressed with Ctrl since the last frame, or 0

    EDITOR_CONSOLE console;
    EDITOR_MEMORY_OVERLAY_STATE memory_overlay;
    PANEL_PROFILER_STATE profiler;
};

void editor_project_pane_build(EDITOR* editor);
void editor_scenes_find(EDITOR* editor);
void editor_scenes_clear(EDITOR* editor);
