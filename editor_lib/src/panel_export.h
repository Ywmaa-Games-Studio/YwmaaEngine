#pragma once
// Project Export UI pane (`editor_lib/src/panel_export.{h,c}`).
// Built exclusively on `ywmaa_ui` using `editor_sizes()` / `editor_theme` (Compact & Touch friendly).

#include <defines.h>

#if defined(YUI_YWMAA) && !defined(YASSETS_COOKED_ONLY)
#include <assets/asset_memory_analyzer.h>
#include <core/project.h>
#include <core/ymutex.h>
#include <core/ythread.h>
#include <tools/project_export.h>

typedef struct PANEL_EXPORT_STATE {
    E_EXPORT_TARGET selected_target;
    b8 status_scanned;
    b8 template_found[EXPORT_TARGET_COUNT];
    char template_paths[EXPORT_TARGET_COUNT][VFS_PATH_MAX];
    b8 zig_found;
    b8 engine_source_found;
    char zig_path[VFS_PATH_MAX];
    b8 has_manifest;
    E_EXPORT_TARGET manifest_target;
    LEVEL_MEMORY_MANIFEST manifest;
    LEVEL_PREFLIGHT_RESULT preflight;
    b8 pack_all_assets;

    // Background export thread state.
    b8 is_exporting;
    b8 export_done;
    b8 has_result;
    f32 progress;
    char progress_stage[128];
    EXPORT_RUN_CONFIG pending_cfg;
    PROJECT pending_project;
    PROJECT_EXPORT_PRESET pending_preset;
    char pending_program[VFS_PATH_MAX];
    EXPORT_RUN_RESULT last_result;
    YTHREAD worker;
    YMUTEX lock;
    b8 lock_ready;
} PANEL_EXPORT_STATE;

struct EDITOR;

void panel_export_init(PANEL_EXPORT_STATE* state);
void panel_export_reset(PANEL_EXPORT_STATE* state);
void panel_export_destroy(PANEL_EXPORT_STATE* state);
void panel_export_update(struct EDITOR* editor);
void panel_export_build(struct EDITOR* editor);
#else
typedef struct PANEL_EXPORT_STATE {
    u8 unused;
} PANEL_EXPORT_STATE;

struct EDITOR;

static inline void panel_export_init(PANEL_EXPORT_STATE* state) { (void)state; }
static inline void panel_export_reset(PANEL_EXPORT_STATE* state) { (void)state; }
static inline void panel_export_destroy(PANEL_EXPORT_STATE* state) { (void)state; }
static inline void panel_export_update(struct EDITOR* editor) { (void)editor; }
static inline void panel_export_build(struct EDITOR* editor) { (void)editor; }
#endif
