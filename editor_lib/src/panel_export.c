#include "panel_export.h"

#if defined(YUI_YWMAA) && !defined(YASSETS_COOKED_ONLY)
#include "editor_internal.h"

#include <core/engine.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <platform/platform_process.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

static const char* const s_target_labels[EXPORT_TARGET_COUNT] = {"Linux", "Windows", "Web", "Android", "Quest"};
static const char* const s_aot_labels[4] = {"Auto", "C99 (AOT)", "Zig (AOT)", "Off (Tier 1)"};

static f64 bytes_to_mib(u64 bytes) {
    return (f64)bytes / (1024.0 * 1024.0);
}

static void lock_state(PANEL_EXPORT_STATE* state) {
    if (state->lock_ready) ymutex_lock(&state->lock);
}

static void unlock_state(PANEL_EXPORT_STATE* state) {
    if (state->lock_ready) ymutex_unlock(&state->lock);
}

static void export_progress_cb(f32 fraction, const char* stage, void* user) {
    PANEL_EXPORT_STATE* state = user;
    lock_state(state);
    state->progress = fraction;
    if (stage) snprintf(state->progress_stage, sizeof(state->progress_stage), "%s", stage);
    unlock_state(state);
    engine_request_redraw();
}

static u32 export_worker_fn(void* user) {
    PANEL_EXPORT_STATE* state = user;
    EXPORT_RUN_RESULT result = {0};
    export_project_run(&state->pending_cfg, &result);
    lock_state(state);
    state->last_result = result;
    state->progress = 1.0f;
    snprintf(state->progress_stage, sizeof(state->progress_stage), "%s", result.ok ? "Done" : "Failed");
    state->export_done = true;
    unlock_state(state);
    engine_request_redraw();
    return 0;
}

static void status_refresh(EDITOR* editor) {
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    const PROJECT* proj = editor->has_project ? &editor->project : 0;
    state->status_scanned = true;
    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) {
        const b8 cooked_only = proj ? proj->exports[t].cooked_only : true;
        state->template_found[t] = export_template_find((E_EXPORT_TARGET)t, cooked_only, 0, editor->play.program, state->template_paths[t]);
    }
    state->zig_found = export_zig_find_ex(proj, 0, editor->play.program, 0, state->zig_path);
    char engine_root[VFS_PATH_MAX];
    state->engine_source_found = export_engine_source_find(proj, 0, editor->play.program, engine_root);
}

static void analyze_manifest(EDITOR* editor) {
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    state->has_manifest = false;
    state->manifest_target = state->selected_target;
    if (!editor->has_project || !resource_system_registry()) return;
    state->has_manifest = export_analyze_project(&editor->project, resource_system_registry(), state->selected_target, &state->manifest, &state->preflight);
}

static void export_start(EDITOR* editor, b8 pack_only) {
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    if (!editor->has_project || state->is_exporting) return;
    editor_project_save(editor);

    const E_EXPORT_TARGET t = state->selected_target;
    state->pending_project = editor->project;
    state->pending_preset = editor->project.exports[t];
    snprintf(state->pending_program, sizeof(state->pending_program), "%s", editor->play.program);
    state->pending_cfg = (EXPORT_RUN_CONFIG){
        .project_in_memory = &state->pending_project,
        .target = t,
        .preset_override = &state->pending_preset,
        .program_path = state->pending_program,
        .pack_only = pack_only,
        .pack_all_assets = state->pack_all_assets,
        .on_progress = export_progress_cb,
        .user = state,
    };
    state->is_exporting = true;
    state->export_done = false;
    state->has_result = false;
    state->progress = 0.02f;
    snprintf(state->progress_stage, sizeof(state->progress_stage), "%s", pack_only ? "Packing game.ypak..." : "Starting export...");

    if (!ythread_create(export_worker_fn, state, false, &state->worker)) {
        // Inline fallback if thread creation fails.
        export_worker_fn(state);
    }
}

void panel_export_init(PANEL_EXPORT_STATE* state) {
    memset(state, 0, sizeof(*state));
    state->selected_target = EXPORT_TARGET_LINUX;
    state->lock_ready = ymutex_create(&state->lock);
}

void panel_export_reset(PANEL_EXPORT_STATE* state) {
    if (!state) return;
    if (state->is_exporting) {
        ythread_join(&state->worker);
        state->is_exporting = false;
    }
    state->status_scanned = false;
    state->has_manifest = false;
    state->has_result = false;
    state->export_done = false;
    state->progress = 0.0f;
    state->progress_stage[0] = 0;
}

void panel_export_destroy(PANEL_EXPORT_STATE* state) {
    if (!state) return;
    if (state->is_exporting) {
        ythread_join(&state->worker);
        state->is_exporting = false;
    }
    if (state->lock_ready) {
        ymutex_destroy(&state->lock);
        state->lock_ready = false;
    }
}

void panel_export_update(EDITOR* editor) {
    if (!editor) return;
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    if (!state->is_exporting) return;

    lock_state(state);
    const b8 done = state->export_done;
    unlock_state(state);
    if (!done) {
        engine_request_redraw();
        return;
    }

    ythread_join(&state->worker);
    state->is_exporting = false;
    state->export_done = false;
    state->has_result = true;
    // The export may have built a template with zig.
    state->status_scanned = false;
    if (state->last_result.ok) {
        state->manifest = state->last_result.manifest;
        state->preflight = state->last_result.preflight;
        state->has_manifest = (state->manifest.level_cpu_bytes > 0 || state->manifest.scene_path[0] != 0);
        ui_toast(UI_TOAST_SUCCESS, state->pending_cfg.pack_only ? "Packed game.ypak." : "Export finished successfully.", 6.0f);
    } else {
        ui_toast(UI_TOAST_ERROR, state->last_result.error[0] ? state->last_result.error : "Export failed.", 10.0f);
    }
    engine_request_redraw();
}

static void card_begin(const char* key) {
    UI_BOX* card = ui_column_begin(key);
    card->size[UI_AXIS_X] = UI_GROW(1);
    card->style.background = editor_card_color();
    card->style.corner_radius = editor_sizes()->corner_radius;
    card->layout.padding = UI_EDGES_ALL(editor_sizes()->padding);
    card->layout.gap = editor_sizes()->gap_small;
}

static void field_label(const char* text, const char* tip) {
    editor_muted(ui_label(text));
    if (tip) ui_tooltip(tip);
}

static void output_folder_show(const EDITOR* editor, const PANEL_EXPORT_STATE* state) {
    if (state->has_result && state->last_result.output_path[0]) {
        platform_file_show(state->last_result.output_path);
        return;
    }
    char path[VFS_PATH_MAX];
    char rel[VFS_PATH_MAX];
    snprintf(rel, sizeof(rel), ".ywmaa/export/%s", export_target_name(state->selected_target));
    if (project_path(&editor->project, rel, path)) {
        filesystem_create_parent_folders(path);
        if (!filesystem_exists(path)) filesystem_folder_create(path);
        platform_file_show(path);
    }
}

void panel_export_build(EDITOR* editor) {
    PANEL_EXPORT_STATE* state = &editor->export_panel;
    if (!editor->has_project) {
        ui_paragraph("Open a project to export it.");
        return;
    }
    if (!state->status_scanned) status_refresh(editor);

    const UI_THEME* sizes = editor_sizes();
    UI_BOX* scroll = ui_scroll_begin("export_scroll", 0.0f);
    scroll->size[UI_AXIS_X] = UI_GROW(1);
    scroll->layout.gap = sizes->gap;
    scroll->layout.padding = UI_EDGES_ALL(sizes->padding);
    const b8 is_narrow = scroll->rect.w > 0.0f && scroll->rect.w < sizes->font_size * 26.0f;

    // 1. Target selector buttons (wrap cleanly on narrow / Touch screens).
    UI_BOX* targets_row = ui_row_begin("export_targets");
    targets_row->size[UI_AXIS_X] = UI_GROW(1);
    targets_row->layout.wrap = 1;
    targets_row->layout.gap = sizes->gap_small;
    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) {
        char key[32];
        snprintf(key, sizeof(key), "exp_target_%u", t);
        if (ui_button_key(key, s_target_labels[t])) {
            state->selected_target = (E_EXPORT_TARGET)t;
            state->has_manifest = false;
        }
        UI_BOX* btn = ui_last_box();
        if (btn && state->selected_target == (E_EXPORT_TARGET)t) {
            btn->style.background = ui_selected_background();
            btn->style.text_color = sizes->text;
        }
    }
    ui_row_end();

    const E_EXPORT_TARGET target = state->selected_target;
    PROJECT_EXPORT_PRESET* preset = &editor->project.exports[target];
    const b8 is_android = (target == EXPORT_TARGET_ANDROID || target == EXPORT_TARGET_QUEST);
    const b8 has_template = state->template_found[target];
    // Independent of each other: a missing template is built with zig when it is there.
    const b8 zig_disabled = (preset->aot_on_export == EXPORT_AOT_OFF);
    const b8 zig_builds_template = !has_template && state->zig_found && state->engine_source_found && !zig_disabled;
    const b8 can_export = has_template || zig_builds_template;

    // 2. Template & Tier status card.
    card_begin("export_status");
    UI_BOX* status_hdr = ui_row_begin("exp_status_hdr");
    status_hdr->size[UI_AXIS_X] = UI_GROW(1);
    status_hdr->layout.cross_align = UI_ALIGN_CENTER;
    UI_BOX* hdr_lbl = ui_label("Template & Toolchain");
    hdr_lbl->size[UI_AXIS_X] = UI_GROW(1);
    hdr_lbl->style.font_size = sizes->font_size_heading;
    if (ui_button_key("exp_refresh", UI_ICON_UNDO_2 " Refresh")) status_refresh(editor);
    ui_row_end();

    if (has_template) {
        char line[VFS_PATH_MAX + 32];
        snprintf(line, sizeof(line), UI_ICON_ARCHIVE " %s template ready: %s", s_target_labels[target], state->template_paths[target]);
        ui_paragraph(line);
    } else if (zig_builds_template) {
        char line[256];
        snprintf(line, sizeof(line), UI_ICON_ARCHIVE " No %s export template yet: it is built with zig on export.", s_target_labels[target]);
        ui_paragraph(line);
    } else if (state->zig_found && state->engine_source_found && zig_disabled) {
        char line[256];
        snprintf(line, sizeof(line), UI_ICON_ALERT_TRIANGLE " Missing %s export template (Zig is disabled by 'Off (Tier 1)').", export_target_name(target));
        ui_paragraph(line)->style.text_color = sizes->accent;
    } else if (state->zig_found && !state->engine_source_found && !zig_disabled) {
        char line[256];
        snprintf(line, sizeof(line), UI_ICON_ALERT_TRIANGLE " Missing %s export template (engine build.zig not found for zig).", export_target_name(target));
        ui_paragraph(line)->style.text_color = sizes->accent;
    } else {
        char line[256];
        snprintf(line, sizeof(line), UI_ICON_ALERT_TRIANGLE " Missing %s export template. Install zig to build it on export, or run `zig build export-template`.", export_target_name(target));
        ui_paragraph(line)->style.text_color = sizes->accent;
    }
    if (state->zig_found) {
        char line[VFS_PATH_MAX + 48];
        snprintf(line, sizeof(line), "Tier 2 (zig) detected: %s", state->zig_path);
        editor_muted(ui_paragraph(line));
    } else {
        editor_muted(ui_paragraph("Tier 1 (Zero-Compiler): using pre-compiled Export Templates only (no zig/JDK/SDK required)."));
    }
    ui_column_end();

    // 3. Preset settings form.
    card_begin("export_preset");
    ui_label("Preset Settings")->style.font_size = sizes->font_size_heading;
    UI_SIZE field_col = UI_GROW(1);
    field_col.min = sizes->font_size * 9.0f;
    const UI_SIZE cols[2] = {UI_FIT(), field_col};
    UI_BOX* form = is_narrow ? ui_grid_begin("exp_form", &cols[1], 1) : ui_grid_begin("exp_form", cols, 2);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;
    b8 edited = false;

    field_label("Output path", "Relative to project folder or absolute path. Empty: .ywmaa/export/<target>/");
    if (ui_text_input("##exp_out", preset->output_path, sizeof(preset->output_path)) & UI_TEXT_INPUT_CHANGED) edited = true;
    ui_accessible_name("Output path");

    field_label("Cooked only", "Ship only cooked binary models and compressed textures in game.ypak");
    if (ui_checkbox_key("exp_cooked", "Omit raw source files", &preset->cooked_only)) {
        edited = true;
        state->status_scanned = false;
    }

    field_label("Compress .ypak", "Apply LZ4 block compression when it shrinks entries");
    if (ui_checkbox_key("exp_compress", "LZ4 compression", &preset->compress_pak)) edited = true;

    field_label("Pack all assets", "Include every asset in res:// instead of only scene-reachable ones");
    ui_checkbox_key("exp_pack_all", "Include unused assets", &state->pack_all_assets);

    field_label("AOT / Zig tier", "Use optional zig toolchain to build game_lib and transpile .yscript to C99/Zig");
    i32 aot_idx = (i32)preset->aot_on_export;
    if (ui_dropdown("##exp_aot", &aot_idx, s_aot_labels, 4)) {
        preset->aot_on_export = (E_EXPORT_AOT_MODE)aot_idx;
        edited = true;
    }
    ui_accessible_name("AOT mode");

    field_label("Strip YScript VM", "Omit raw .yscript sources and use -no-yscript template when AOT succeeds");
    ui_checkbox_key("exp_strip_vm", "Strip interpreter when AOT", &editor->project.scripting_strip_interpreter_when_aot);

    if (!is_android) {
        field_label("Embed editor", "Tier 2 only: compile editor_lib into the exported binary");
        if (ui_checkbox_key("exp_embed_editor", "Include in-game editor", &preset->embed_editor)) edited = true;
    } else {
        field_label("Package ID", "Android applicationId, e.g. com.example.game");
        if (ui_text_input("##exp_pkg", preset->package_name, sizeof(preset->package_name)) & UI_TEXT_INPUT_CHANGED) edited = true;
        ui_accessible_name("Android package name");

        field_label("App label", "Display name shown on the device home screen");
        if (ui_text_input("##exp_label", preset->app_label, sizeof(preset->app_label)) & UI_TEXT_INPUT_CHANGED) edited = true;
        ui_accessible_name("Android app label");

        field_label("Version code", "Integer build number (0 = default 1)");
        i32 vc = (i32)preset->version_code;
        if (ui_number_input_i32("##exp_vcode", &vc, 0, 1000000)) {
            preset->version_code = (u32)vc;
            edited = true;
        }
        ui_accessible_name("Version code");

        field_label("Version name", "Display version string (empty = 1.0.0)");
        if (ui_text_input("##exp_vname", preset->version_name, sizeof(preset->version_name)) & UI_TEXT_INPUT_CHANGED) edited = true;
        ui_accessible_name("Version name");

        field_label("Original images", "Keep uncompressed PNG/JPG sources alongside ASTC textures");
        if (ui_checkbox_key("exp_keep_orig", "Keep original images", &preset->keep_original_images)) edited = true;

        field_label("Icon path", "Optional PNG asset path (e.g. res://textures/icon.png)");
        if (ui_text_input("##exp_icon", preset->icon_path, sizeof(preset->icon_path)) & UI_TEXT_INPUT_CHANGED) edited = true;
        ui_accessible_name("Icon path");

        field_label("Signing key", "Optional 32-byte P-256 key file for APK v2 signing");
        if (ui_text_input("##exp_key", preset->keystore_path, sizeof(preset->keystore_path)) & UI_TEXT_INPUT_CHANGED) edited = true;
        ui_accessible_name("Signing key path");
    }
    ui_grid_end();
    if (edited) preset->enabled = true;
    ui_column_end();

    // 4. Target memory / VRAM manifest summary.
    card_begin("export_manifest");
    UI_BOX* man_hdr = ui_row_begin("exp_man_hdr");
    man_hdr->size[UI_AXIS_X] = UI_GROW(1);
    man_hdr->layout.cross_align = UI_ALIGN_CENTER;
    UI_BOX* man_lbl = ui_label("Memory & VRAM Manifest");
    man_lbl->size[UI_AXIS_X] = UI_GROW(1);
    man_lbl->style.font_size = sizes->font_size_heading;
    if (ui_button_key("exp_analyze", UI_ICON_SEARCH " Analyze")) analyze_manifest(editor);
    ui_row_end();

    if (state->has_manifest) {
        const LEVEL_MEMORY_MANIFEST* m = &state->manifest;
        char buf[384];
        snprintf(buf, sizeof(buf),
                 "Scene: %s\nLevel CPU Arena: %.2f MiB (ECS %.2f MiB) | Shared CPU: %.2f MiB | Scratch Peak: %.2f MiB\n"
                 "GPU VRAM: %.2f MiB (Textures %.2f, VB %.2f, IB %.2f) | Assets: %u | Geoms: %u | Lights: %u",
                 m->scene_path[0] ? m->scene_path : "(entry)",
                 bytes_to_mib(m->level_cpu_bytes), bytes_to_mib(m->scene_ecs_bytes),
                 bytes_to_mib(m->shared_cpu_bytes), bytes_to_mib(m->level_scratch_peak_bytes),
                 bytes_to_mib(m->level_vram_bytes), bytes_to_mib(m->gpu_texture_bytes),
                 bytes_to_mib(m->gpu_vertex_bytes), bytes_to_mib(m->gpu_index_bytes),
                 m->unique_asset_count, m->geometry_count, m->light_count);
        ui_paragraph(buf);
        if (!state->preflight.ok && state->preflight.message[0]) {
            ui_paragraph(state->preflight.message)->style.text_color = sizes->accent;
        }
    } else {
        editor_muted(ui_paragraph("Click Analyze to compute target memory/VRAM footprints for the entry scene."));
    }
    ui_column_end();

    // 5. Actions & progress.
    UI_BOX* actions = ui_row_begin("exp_actions");
    actions->size[UI_AXIS_X] = UI_GROW(1);
    actions->layout.wrap = 1;
    actions->layout.gap = sizes->gap_small;
    char export_lbl[64];
    snprintf(export_lbl, sizeof(export_lbl), UI_ICON_ARCHIVE " Export %s", s_target_labels[target]);
    if (ui_button_key("exp_run", export_lbl) && !state->is_exporting) {
        if (!can_export) {
            const char* msg = "Export template not found. Install zig to build it on export, or run `zig build export-template`.";
            if (state->zig_found && state->engine_source_found && zig_disabled) {
                msg = "Export template not found and Zig is disabled ('Off (Tier 1)').";
            } else if (state->zig_found && !state->engine_source_found && !zig_disabled) {
                msg = "Export template not found and engine build.zig was not found for zig.";
            }
            ui_toast(UI_TOAST_WARNING, msg, 8.0f);
        } else {
            export_start(editor, false);
        }
    }
    UI_BOX* run_btn = ui_last_box();
    if (run_btn && can_export && !state->is_exporting) {
        run_btn->style.background = sizes->accent;
        run_btn->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    }
    if (ui_button_key("exp_pack_only", UI_ICON_SAVE " Pack .ypak Only") && !state->is_exporting) export_start(editor, true);
    if (ui_button_key("exp_open_out", UI_ICON_FOLDER_OPEN " Open Output")) output_folder_show(editor, state);
    ui_row_end();

    if (state->is_exporting) {
        lock_state(state);
        const f32 prog = state->progress;
        char stage[128];
        snprintf(stage, sizeof(stage), "%s", state->progress_stage);
        unlock_state(state);
        ui_progress("exp_progress", prog);
        ui_accessible_name("Export progress");
        editor_muted(ui_label(stage));
    }

    if (state->has_result) {
        card_begin("export_result");
        if (state->last_result.ok) {
            char line[VFS_PATH_MAX + 128];
            snprintf(line, sizeof(line), "Output: %s", state->last_result.output_path);
            ui_paragraph(line);
            if (state->last_result.aot_scripts_compiled) {
                char aot_line[160];
                snprintf(aot_line, sizeof(aot_line), "YScript AOT: %u script(s) compiled (interpreter stripped: %s)",
                         state->last_result.aot_script_count,
                         state->last_result.interpreter_stripped ? "yes" : "sources only");
                editor_muted(ui_paragraph(aot_line));
            }
            if (state->last_result.warning[0]) ui_paragraph(state->last_result.warning)->style.text_color = sizes->accent;
        } else {
            ui_paragraph(state->last_result.error[0] ? state->last_result.error : "Export failed.")->style.text_color = sizes->accent;
        }
        ui_column_end();
    }

    ui_scroll_end();
}
#endif  // YUI_YWMAA && !YASSETS_COOKED_ONLY
