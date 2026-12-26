#include "editor_settings.h"

#include <core/logger.h>
#include <core/ystring.h>
#include <core/ytext.h>
#include <io/filesystem.h>

#include <string.h>

static const char* const theme_names[EDITOR_THEME_COUNT] = {"system", "light", "dark"};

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
    ytext_destroy(text);
}

b8 editor_settings_save(const char* path, const EDITOR_SETTINGS* settings) {
    YTEXT* text = file_load_or_create(path);
    YTEXT_TABLE* root = ytext_root(text);
    ytext_set_string(text, root, "last_project", settings->last_project);
    ytext_set_b8(text, root, "idle_rendering", settings->idle_rendering);
    ytext_set_string(text, root, "theme", theme_names[settings->theme < EDITOR_THEME_COUNT ? settings->theme : 0]);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    if (!result) PRINT_WARNING("The editor's settings can't be written.");
    return result;
}

static const char* layout_key(b8 is_embedded) {
    return is_embedded ? "layout_in_game" : "layout";
}

b8 editor_layout_load(const PROJECT* project, b8 is_embedded, char out_layout[EDITOR_LAYOUT_MAX]) {
    char path[VFS_PATH_MAX];
    YTEXT* text = project_path(project, ".ywmaa/local.cfg", path) ? file_load(path) : 0;
    if (!text) return false;
    const YTEXT_SECTION* section = ytext_section(text, "editor");
    const char* layout = ytext_get_string(section ? &section->values : 0, layout_key(is_embedded), "");
    const u64 length = strlen(layout);
    const b8 result = length > 0 && length < EDITOR_LAYOUT_MAX;
    if (result) memcpy(out_layout, layout, length + 1);
    ytext_destroy(text);
    return result;
}

b8 editor_layout_save(const PROJECT* project, b8 is_embedded, const char* layout) {
    char path[VFS_PATH_MAX];
    if (!project_path(project, ".ywmaa/local.cfg", path) || !filesystem_create_parent_folders(path)) return false;
    YTEXT* text = file_load_or_create(path);
    ytext_set_string(text, &ytext_section_ensure(text, "editor")->values, layout_key(is_embedded), layout);
    const b8 result = ytext_save(text, path, 0);
    ytext_destroy(text);
    if (!result) PRINT_WARNING("The layout can't be written to '%s'.", path);
    return result;
}
