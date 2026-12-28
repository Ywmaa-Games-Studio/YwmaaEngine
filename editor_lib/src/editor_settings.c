#include "editor_settings.h"

#include <core/logger.h>
#include <core/ystring.h>
#include <core/ytext.h>
#include <io/filesystem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* const theme_names[EDITOR_THEME_COUNT] = {"system", "light", "dark", "ywmaa", "cyberpunk", "unreal", "blender", "godot"};
static const char* const density_names[EDITOR_DENSITY_COUNT] = {"auto", "compact", "touch"};

// A file that is broken counts as missing: nothing in it is worth stopping for.
static YTEXT* file_load(const char* path) {
    return filesystem_exists(path) ? ytext_load(path, false) : 0;
}

static YTEXT* file_load_or_create(const char* path) {
    YTEXT* text = file_load(path);
    return text ? text : ytext_create();
}

void editor_settings_load(const char* path, EDITOR_SETTINGS* out_settings) {
    *out_settings = (EDITOR_SETTINGS){.idle_rendering = true};
    YTEXT* text = file_load(path);
    if (!text) return;
    const YTEXT_TABLE* root = ytext_root(text);
    string_ncopy(out_settings->last_project, ytext_get_string(root, "last_project", ""), sizeof(out_settings->last_project) - 1);
    out_settings->idle_rendering = ytext_get_b8(root, "idle_rendering", true);
    const char* theme = ytext_get_string(root, "theme", "");
    for (u32 i = 0; i < EDITOR_THEME_COUNT; ++i) if (strings_equal(theme, theme_names[i])) out_settings->theme = (E_EDITOR_THEME)i;
    const char* density = ytext_get_string(root, "density", "");
    for (u32 i = 0; i < EDITOR_DENSITY_COUNT; ++i) if (strings_equal(density, density_names[i])) out_settings->density = (E_EDITOR_DENSITY)i;
    const char* performance = ytext_get_string(root, "performance", "");
    for (u32 i = 0; i < PERFORMANCE_OVERLAY_COUNT; ++i) if (strings_equal(performance, performance_overlay_name((E_PERFORMANCE_OVERLAY)i))) out_settings->performance = (E_PERFORMANCE_OVERLAY)i;
    string_ncopy(out_settings->text_editor.id, ytext_get_string(root, "text_editor", ""), sizeof(out_settings->text_editor.id) - 1);
    string_ncopy(out_settings->text_editor.command, ytext_get_string(root, "text_editor_command", ""), sizeof(out_settings->text_editor.command) - 1);
    ytext_destroy(text);
}

b8 editor_settings_save(const char* path, const EDITOR_SETTINGS* settings) {
    YTEXT* text = file_load_or_create(path);
    YTEXT_TABLE* root = ytext_root(text);
    ytext_set_string(text, root, "last_project", settings->last_project);
    ytext_set_b8(text, root, "idle_rendering", settings->idle_rendering);
    ytext_set_string(text, root, "theme", theme_names[settings->theme < EDITOR_THEME_COUNT ? settings->theme : 0]);
    ytext_set_string(text, root, "density", density_names[settings->density < EDITOR_DENSITY_COUNT ? settings->density : 0]);
    ytext_set_string(text, root, "performance", performance_overlay_name(settings->performance));
    ytext_set_string(text, root, "text_editor", settings->text_editor.id);
    ytext_set_string(text, root, "text_editor_command", settings->text_editor.command);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    if (!result) PRINT_WARNING("The editor's settings can't be written.");
    return result;
}

static const char* layout_key(b8 is_embedded) {
    return is_embedded ? "layout_in_game" : "layout";
}

b8 editor_local_load(const PROJECT* project, const char* key, char* out_value, u64 capacity) {
    char path[VFS_PATH_MAX];
    YTEXT* text = project_path(project, ".ywmaa/local.cfg", path) ? file_load(path) : 0;
    if (!text) return false;
    const YTEXT_SECTION* section = ytext_section(text, "editor");
    const char* value = ytext_get_string(section ? &section->values : 0, key, "");
    const u64 length = strlen(value);
    const b8 result = length > 0 && length < capacity;
    if (result) memcpy(out_value, value, length + 1);
    ytext_destroy(text);
    return result;
}

b8 editor_local_save(const PROJECT* project, const char* key, const char* value) {
    char path[VFS_PATH_MAX];
    if (!project_path(project, ".ywmaa/local.cfg", path) || !filesystem_create_parent_folders(path)) return false;
    YTEXT* text = file_load_or_create(path);
    ytext_set_string(text, &ytext_section_ensure(text, "editor")->values, key, value);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    if (!result) PRINT_WARNING("The layout can't be written to '%s'.", path);
    return result;
}

static const char* panes_key(b8 is_embedded) {
    return is_embedded ? "layout_in_game_panes" : "layout_panes";
}

b8 editor_layout_load(const PROJECT* project, b8 is_embedded, char out_layout[EDITOR_LAYOUT_MAX], u32* out_pane_count) {
    char count[16];
    // Before this was written, there were six.
    *out_pane_count = editor_local_load(project, panes_key(is_embedded), count, sizeof(count)) ? (u32)strtoul(count, 0, 10) : 6;
    return editor_local_load(project, layout_key(is_embedded), out_layout, EDITOR_LAYOUT_MAX);
}

b8 editor_layout_save(const PROJECT* project, b8 is_embedded, const char* layout, u32 pane_count) {
    char count[16];
    snprintf(count, sizeof(count), "%u", pane_count);
    return editor_local_save(project, layout_key(is_embedded), layout) && editor_local_save(project, panes_key(is_embedded), count);
}

b8 editor_view_load(const PROJECT* project, char out_view[256]) {
    return editor_local_load(project, "view", out_view, 256);
}

b8 editor_view_save(const PROJECT* project, const char* view) {
    return editor_local_save(project, "view", view);
}

b8 editor_zig_load(const PROJECT* project, char out_path[VFS_PATH_MAX]) {
    return editor_local_load(project, "zig", out_path, VFS_PATH_MAX);
}
