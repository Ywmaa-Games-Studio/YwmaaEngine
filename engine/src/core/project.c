#include "project.h"

#include "core/logger.h"
#include "core/ytext.h"
#include "io/filesystem.h"
#include "io/vfs_pak.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROJECT_EXTENSION ".yproj"
#define NEW_SCENE_PATH "scenes/main.y_scene"

static const char* const s_export_target_names[EXPORT_TARGET_COUNT] = {"linux", "windows", "web", "android", "quest"};
static const char* const s_aot_mode_names[4] = {"auto", "c", "zig", "off"};

static E_EXPORT_AOT_MODE aot_mode_from_string(const char* s) {
    if (!s || !s[0]) return EXPORT_AOT_AUTO;
    if (strcmp(s, "c") == 0 || strcmp(s, "c99") == 0 || strcmp(s, "on") == 0) return EXPORT_AOT_C;
    if (strcmp(s, "zig") == 0) return EXPORT_AOT_ZIG;
    if (strcmp(s, "off") == 0) return EXPORT_AOT_OFF;
    return EXPORT_AOT_AUTO;
}

E_EXPORT_AOT_MODE project_effective_aot_mode(const PROJECT* project, const PROJECT_EXPORT_PRESET* preset) {
    if (preset && preset->aot_on_export != EXPORT_AOT_AUTO) return preset->aot_on_export;
    if (project) return project->scripting_aot_on_export;
    return EXPORT_AOT_AUTO;
}

const char* export_target_name(E_EXPORT_TARGET target) {
    return (target >= 0 && target < EXPORT_TARGET_COUNT) ? s_export_target_names[target] : "linux";
}

b8 export_target_from_name(const char* name, E_EXPORT_TARGET* out_target) {
    if (!name || !name[0]) return false;
    for (u32 i = 0; i < EXPORT_TARGET_COUNT; ++i) {
        if (strcmp(name, s_export_target_names[i]) == 0) {
            if (out_target) *out_target = (E_EXPORT_TARGET)i;
            return true;
        }
    }
    return false;
}

E_ASSET_TARGET export_target_asset_target(E_EXPORT_TARGET target) {
    switch (target) {
        case EXPORT_TARGET_WEB: return ASSET_TARGET_WEB;
        case EXPORT_TARGET_ANDROID: return ASSET_TARGET_ANDROID;
        case EXPORT_TARGET_QUEST: return ASSET_TARGET_QUEST;
        default: return ASSET_TARGET_PC;
    }
}

void project_export_preset_defaults(PROJECT_EXPORT_PRESET* out_preset) {
    if (!out_preset) return;
    memset(out_preset, 0, sizeof(*out_preset));
    out_preset->cooked_only = true;
    out_preset->compress_pak = true;
    out_preset->embed_editor = false;
    out_preset->aot_on_export = EXPORT_AOT_AUTO;
    out_preset->keep_original_images = false;
}

void project_export_default_package_name(const PROJECT* project, char out_pkg[128]) {
    char slug[96];
    u32 len = 0;
    const char* name = (project && project->name[0]) ? project->name : "game";
    for (const char* c = name; *c && len + 1 < sizeof(slug); ++c) {
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')) {
            slug[len++] = (char)tolower((unsigned char)*c);
        }
    }
    slug[len] = 0;
    if (!len) snprintf(slug, sizeof(slug), "game");
    if (slug[0] >= '0' && slug[0] <= '9') snprintf(out_pkg, 128, "com.ywmaa.g%s", slug);
    else snprintf(out_pkg, 128, "com.ywmaa.%s", slug);
}

static b8 text_copy(char* out, u64 size, const char* text) {
    const u64 length = strlen(text);
    if (length >= size) return false;
    memcpy(out, text, length + 1);
    return true;
}

static b8 paths_set(PROJECT* project, const char* path) {
    char folder[VFS_PATH_MAX];
    if (!path || !path[0] || !text_copy(folder, sizeof(folder), path)) return false;
    for (char* c = folder; *c; ++c) if (*c == '\\') *c = '/';
    u64 length = strlen(folder);
    const u64 extension_length = sizeof(PROJECT_EXTENSION) - 1;
    const b8 is_file = length > extension_length && strcmp(folder + length - extension_length, PROJECT_EXTENSION) == 0;
    if (is_file) {
        text_copy(project->path, sizeof(project->path), folder);
        char* slash = strrchr(folder, '/');
        if (!slash) {
            text_copy(folder, sizeof(folder), ".");
        } else {
            slash[slash == folder] = 0;  // "/" stays
        }
    } else {
        while (length > 1 && folder[length - 1] == '/') folder[--length] = 0;
        const i32 written = snprintf(project->path, sizeof(project->path), "%s/" PROJECT_FILE_NAME, folder);
        if (written < 0 || written >= (i32)sizeof(project->path)) return false;
    }
    return text_copy(project->folder, sizeof(project->folder), folder);
}

b8 project_path(const PROJECT* project, const char* name, char out_path[VFS_PATH_MAX]) {
    const i32 written = snprintf(out_path, VFS_PATH_MAX, "%s/%s", project->folder, name);
    return written > 0 && written < VFS_PATH_MAX;
}

b8 project_exists(const char* folder) {
    PROJECT project;
    return paths_set(&project, folder) && filesystem_exists(project.path);
}

static b8 renderer_is_known(const char* name) {
    return strcmp(name, "VULKAN") == 0 || strcmp(name, "WEBGPU") == 0;
}

// Shortens what doesn't fit, without half a character at the end.
static void value_read(char* out, u64 size, const YTEXT_TABLE* table, const char* key, const char* default_value) {
    const char* text = ytext_get_string(table, key, default_value);
    u64 length = strlen(text);
    if (length >= size) {
        length = size - 1;
        while (length && ((u8)text[length] & 0xC0) == 0x80) --length;
        PRINT_WARNING("The project's '%s' is too long and was shortened.", key);
    }
    memcpy(out, text, length);
    out[length] = 0;
}

static const YTEXT_TABLE* section_values(YTEXT* text, const char* name) {
    YTEXT_SECTION* section = ytext_section(text, name);
    return section ? &section->values : 0;
}

// 0, the default, for what makes no sense.
static u32 count_read(const YTEXT_TABLE* table, const char* key, i64 most) {
    const i64 count = ytext_get_i64(table, key, 0);
    return count < 0 || count > most ? 0 : (u32)count;
}

static b8 project_parse_ytext(YTEXT* text, PROJECT* project) {
    const YTEXT_TABLE* root = ytext_root(text);
    project->id = ytext_get_id(root, "id");
    if (!asset_id_is_valid(project->id)) {
        PRINT_ERROR("'%s' has no valid ID.", project->path);
        return false;
    }
    value_read(project->name, sizeof(project->name), root, "name", "Unnamed");
    value_read(project->engine_version, sizeof(project->engine_version), root, "engine_version", "");
    const E_YVERSION_COMPAT ver_compat = yengine_version_check_project(project->engine_version);
    if (ver_compat == YVERSION_COMPAT_NEWER_ENGINE) {
        PRINT_WARNING("Project '%s' was created with newer Ywmaa Engine v%s (running v%s). Some features or settings may not load properly.",
                      project->name, project->engine_version, yengine_version_string());
    } else if (ver_compat == YVERSION_COMPAT_OLDER_ENGINE) {
        PRINT_WARNING("Project '%s' targets older Ywmaa Engine v%s (running v%s). Consider migrating the project.",
                      project->name, project->engine_version, yengine_version_string());
    } else if (ver_compat == YVERSION_COMPAT_COMPATIBLE) {
        PRINT_INFO("Project '%s' targets Ywmaa Engine v%s (compatible with running v%s).",
                   project->name, project->engine_version, yengine_version_string());
    }

    const YTEXT_TABLE* app = section_values(text, "app");
    value_read(project->renderer, sizeof(project->renderer), app, "renderer", "VULKAN");
    if (!renderer_is_known(project->renderer)) {
        PRINT_WARNING("'%s': there is no renderer '%s', so it is Vulkan.", project->path, project->renderer);
        text_copy(project->renderer, sizeof(project->renderer), "VULKAN");
    }
    const YTEXT_VALUE* scene = ytext_get(app, "entry_scene");
    YTEXT_ASSET asset;
    if (scene && ytext_value_asset(text, scene, &asset) && text_copy(project->entry_scene_path, sizeof(project->entry_scene_path), asset.path)) {
        project->entry_scene = asset.id;
    } else if (scene) {
        PRINT_WARNING("'%s': entry_scene isn't an asset of [ext_resource].", project->path);
    }

    project->initial_size_mib = count_read(section_values(text, "memory"), "initial_size_mib", 1024 * 1024);
    value_read(project->game_lib, sizeof(project->game_lib), section_values(text, "plugins"), "game_lib", "");
    const YTEXT_TABLE* scripting = section_values(text, "scripting");
    project->scripting_aot_on_export = aot_mode_from_string(ytext_get_string(scripting, "aot_on_export", "auto"));
    project->scripting_strip_interpreter_when_aot = ytext_get_b8(scripting, "strip_interpreter_when_aot", true);
    const YTEXT_TABLE* physics = section_values(text, "physics");
    project->has_gravity = ytext_get_f32s(physics, "gravity", project->gravity.elements, 3);
    project->physics_steps_per_second = count_read(physics, "steps_per_second", 1000);
    project->physics_max_bodies = count_read(physics, "max_bodies", 1000 * 1000);

    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) {
        project_export_preset_defaults(&project->exports[t]);
        char sec_name[64];
        snprintf(sec_name, sizeof(sec_name), "export.%s", s_export_target_names[t]);
        YTEXT_SECTION* sec = ytext_section(text, sec_name);
        if (!sec) continue;
        PROJECT_EXPORT_PRESET* p = &project->exports[t];
        const YTEXT_TABLE* tbl = &sec->values;
        p->enabled = true;
        value_read(p->output_path, sizeof(p->output_path), tbl, "output_path", "");
        p->cooked_only = ytext_get_b8(tbl, "cooked_only", true);
        p->compress_pak = ytext_get_b8(tbl, "compress_pak", true);
        p->embed_editor = ytext_get_b8(tbl, "embed_editor", false);
        p->aot_on_export = aot_mode_from_string(ytext_get_string(tbl, "aot_on_export", "auto"));
        value_read(p->package_name, sizeof(p->package_name), tbl, "package_name", "");
        value_read(p->app_label, sizeof(p->app_label), tbl, "app_label", "");
        p->version_code = count_read(tbl, "version_code", 2000000000);
        value_read(p->version_name, sizeof(p->version_name), tbl, "version_name", "");
        p->keep_original_images = ytext_get_b8(tbl, "keep_original_images", false);
        value_read(p->keystore_path, sizeof(p->keystore_path), tbl, "keystore_path", "");
        const YTEXT_VALUE* icon_val = ytext_get(tbl, "icon");
        YTEXT_ASSET icon_asset;
        if (icon_val && ytext_value_asset(text, icon_val, &icon_asset) && text_copy(p->icon_path, sizeof(p->icon_path), icon_asset.path)) {
            p->icon = icon_asset.id;
        }
    }
    return true;
}

b8 project_load(const char* path, PROJECT* out_project) {
    PROJECT project = {0};
    if (!paths_set(&project, path)) {
        PRINT_ERROR("'%s' can't be the path of a project.", path ? path : "");
        return false;
    }
    if (!filesystem_exists(project.path)) {
        PRINT_ERROR("There is no project at '%s'.", project.path);
        return false;
    }
    YTEXT* text = ytext_load(project.path, false);
    if (!text) return false;
    const b8 ok = project_parse_ytext(text, &project);
    ytext_destroy(text);
    if (!ok) return false;
    *out_project = project;
    return true;
}

b8 project_load_memory(const char* text_buf, u64 size, const char* virtual_folder, PROJECT* out_project) {
    if (!text_buf || !size || !out_project) return false;
    PROJECT project = {0};
    const char* folder = (virtual_folder && virtual_folder[0]) ? virtual_folder : ".";
    if (!paths_set(&project, folder)) {
        text_copy(project.folder, sizeof(project.folder), ".");
        text_copy(project.path, sizeof(project.path), PROJECT_FILE_NAME);
    }
    YTEXT* text = ytext_parse(text_buf, size, project.path, false);
    if (!text) return false;
    const b8 ok = project_parse_ytext(text, &project);
    ytext_destroy(text);
    if (!ok) return false;
    *out_project = project;
    return true;
}

b8 project_load_from_pak(const char* pak_path, PROJECT* out_project) {
    if (!pak_path || !pak_path[0] || !out_project) return false;
    void* bytes = 0;
    u64 size = 0;
    if (!vfs_pak_peek_file(pak_path, PROJECT_FILE_NAME, &bytes, &size)) return false;
    const b8 ok = project_load_memory((const char*)bytes, size, ".", out_project);
    free(bytes);
    return ok;
}

//START Saving
static b8 value_refers_to(const YTEXT_VALUE* value, const char* name);

static b8 table_refers_to(const YTEXT_TABLE* table, const char* name) {
    for (u32 i = 0; i < table->count; ++i) if (value_refers_to(&table->entries[i].value, name)) return true;
    return false;
}

static b8 value_refers_to(const YTEXT_VALUE* value, const char* name) {
    if (value->type == YTEXT_TYPE_REFERENCE) return strcmp(value->reference.kind, "ext") == 0 && strcmp(value->reference.name, name) == 0;
    if (value->type == YTEXT_TYPE_TABLE) return table_refers_to(value->table, name);
    if (value->type != YTEXT_TYPE_ARRAY) return false;
    for (u32 i = 0; i < value->count; ++i) if (value_refers_to(&value->items[i], name)) return true;
    return false;
}

// Takes out the lines of [ext_resource] that nothing uses anymore, such as the entry scene before this one.
static void unused_assets_remove(YTEXT* text) {
    YTEXT_SECTION* assets = ytext_section(text, "ext_resource");
    if (!assets) return;
    for (u32 i = assets->values.count; i-- > 0;) {
        const char* name = assets->values.entries[i].key;
        b8 is_used = table_refers_to(ytext_root(text), name);
        for (YTEXT_SECTION* section = ytext_sections(text); section && !is_used; section = section->next) {
            if (section != assets) is_used = table_refers_to(&section->values, name) || table_refers_to(&section->attributes, name);
        }
        if (!is_used) ytext_remove(&assets->values, name);
    }
    if (!assets->values.count) ytext_section_remove(text, assets);
}

// A value that is the default isn't written, and a section without any isn't either.
static void default_remove(YTEXT* text, const char* section_name, const char* key) {
    YTEXT_SECTION* section = ytext_section(text, section_name);
    if (!section) return;
    ytext_remove(&section->values, key);
    if (!section->values.count && !section->attributes.count) ytext_section_remove(text, section);
}

static void count_write(YTEXT* text, const char* section, const char* key, u32 count) {
    if (count) ytext_set_i64(text, &ytext_section_ensure(text, section)->values, key, count);
    else default_remove(text, section, key);
}

b8 project_save(const PROJECT* project) {
    // Read again, so that changes from outside aren't lost. A broken file isn't replaced.
    YTEXT* text = filesystem_exists(project->path) ? ytext_load(project->path, false) : ytext_create();
    if (!text) {
        PRINT_ERROR("'%s' has a mistake, so the project wasn't saved.", project->path);
        return false;
    }
    ytext_set_id(text, ytext_root(text), "id", project->id);
    ytext_set_string(text, ytext_root(text), "name", project->name);
    if (project->engine_version[0]) {
        ytext_set_string(text, ytext_root(text), "engine_version", project->engine_version);
    } else {
        ytext_remove(ytext_root(text), "engine_version");
    }

    ytext_set_string(text, &ytext_section_ensure(text, "app")->values, "renderer", project->renderer);
    if (asset_id_is_valid(project->entry_scene) || project->entry_scene_path[0]) {
        ytext_set_asset(text, &ytext_section_ensure(text, "app")->values, "entry_scene", project->entry_scene, project->entry_scene_path);
    } else {
        default_remove(text, "app", "entry_scene");
    }

    count_write(text, "memory", "initial_size_mib", project->initial_size_mib);
    if (project->game_lib[0]) {
        ytext_set_string(text, &ytext_section_ensure(text, "plugins")->values, "game_lib", project->game_lib);
    } else {
        default_remove(text, "plugins", "game_lib");
    }
    if (project->scripting_aot_on_export != EXPORT_AOT_AUTO) {
        ytext_set_string(text, &ytext_section_ensure(text, "scripting")->values, "aot_on_export", s_aot_mode_names[project->scripting_aot_on_export]);
    } else {
        default_remove(text, "scripting", "aot_on_export");
    }
    if (!project->scripting_strip_interpreter_when_aot) {
        ytext_set_b8(text, &ytext_section_ensure(text, "scripting")->values, "strip_interpreter_when_aot", false);
    } else {
        default_remove(text, "scripting", "strip_interpreter_when_aot");
    }
    if (project->has_gravity) ytext_set_f32s(text, &ytext_section_ensure(text, "physics")->values, "gravity", project->gravity.elements, 3);
    else default_remove(text, "physics", "gravity");
    count_write(text, "physics", "steps_per_second", project->physics_steps_per_second);
    count_write(text, "physics", "max_bodies", project->physics_max_bodies);

    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) {
        const PROJECT_EXPORT_PRESET* p = &project->exports[t];
        char sec_name[64];
        snprintf(sec_name, sizeof(sec_name), "export.%s", s_export_target_names[t]);
        if (!p->enabled) {
            YTEXT_SECTION* existing = ytext_section(text, sec_name);
            if (existing) ytext_section_remove(text, existing);
            continue;
        }
        if (p->output_path[0]) ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "output_path", p->output_path);
        else default_remove(text, sec_name, "output_path");
        if (!p->cooked_only) ytext_set_b8(text, &ytext_section_ensure(text, sec_name)->values, "cooked_only", false);
        else default_remove(text, sec_name, "cooked_only");
        if (!p->compress_pak) ytext_set_b8(text, &ytext_section_ensure(text, sec_name)->values, "compress_pak", false);
        else default_remove(text, sec_name, "compress_pak");
        if (p->embed_editor) ytext_set_b8(text, &ytext_section_ensure(text, sec_name)->values, "embed_editor", true);
        else default_remove(text, sec_name, "embed_editor");
        if (p->aot_on_export != EXPORT_AOT_AUTO) {
            ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "aot_on_export", s_aot_mode_names[p->aot_on_export]);
        } else {
            default_remove(text, sec_name, "aot_on_export");
        }
        if (p->package_name[0]) ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "package_name", p->package_name);
        else default_remove(text, sec_name, "package_name");
        if (p->app_label[0]) ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "app_label", p->app_label);
        else default_remove(text, sec_name, "app_label");
        count_write(text, sec_name, "version_code", p->version_code);
        if (p->version_name[0]) ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "version_name", p->version_name);
        else default_remove(text, sec_name, "version_name");
        if (asset_id_is_valid(p->icon) || p->icon_path[0]) {
            ytext_set_asset(text, &ytext_section_ensure(text, sec_name)->values, "icon", p->icon, p->icon_path);
        } else {
            default_remove(text, sec_name, "icon");
        }
        if (p->keep_original_images) ytext_set_b8(text, &ytext_section_ensure(text, sec_name)->values, "keep_original_images", true);
        else default_remove(text, sec_name, "keep_original_images");
        if (p->keystore_path[0]) ytext_set_string(text, &ytext_section_ensure(text, sec_name)->values, "keystore_path", p->keystore_path);
        else default_remove(text, sec_name, "keystore_path");
    }
    unused_assets_remove(text);
    const b8 result = ytext_save(text, project->path, 0);
    ytext_destroy(text);
    if (!result) PRINT_ERROR("The project '%s' can't be written.", project->path);
    return result;
}
//END Saving

//START New projects
b8 project_scene_create(const char* path, ASSET_ID* out_id) {
    if (filesystem_exists(path)) {
        YTEXT* scene = ytext_load(path, true);
        *out_id = scene ? ytext_get_id(ytext_root(scene), "id") : ASSET_ID_NONE;
        ytext_destroy(scene);
        return asset_id_is_valid(*out_id);
    }
    *out_id = asset_id_generate();
    if (!asset_id_is_valid(*out_id) || !filesystem_create_parent_folders(path)) return false;
    YTEXT* scene = ytext_create();
    ytext_set_id(scene, ytext_root(scene), "id", *out_id);
    YTEXT_SECTION* entity = ytext_section_add(scene, "entity");
    ytext_set_string(scene, &entity->attributes, "id", "1");
    ytext_set_string(scene, &entity->attributes, "name", "main");
    const b8 result = ytext_save(scene, path, 0);
    ytext_destroy(scene);
    return result;
}

b8 project_create(const char* folder, const char* name, PROJECT* out_project) {
    PROJECT project = {.renderer = "VULKAN", .scripting_strip_interpreter_when_aot = true};
    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) project_export_preset_defaults(&project.exports[t]);
    if (!paths_set(&project, folder)) {
        PRINT_ERROR("'%s' can't be the folder of a project.", folder ? folder : "");
        return false;
    }
    if (filesystem_exists(project.path)) {
        PRINT_ERROR("There is a project at '%s' already.", project.path);
        return false;
    }
    if (!name || !name[0]) {
        const char* slash = strrchr(project.folder, '/');
        name = slash && slash[1] ? slash + 1 : project.folder;
    }
    project.id = asset_id_generate();
    snprintf(project.engine_version, sizeof(project.engine_version), "%s", yengine_version_string());
    char path[VFS_PATH_MAX];
    b8 result = asset_id_is_valid(project.id) && text_copy(project.name, sizeof(project.name), name);
    result = result && project_path(&project, "assets/" NEW_SCENE_PATH, path) && project_scene_create(path, &project.entry_scene);
    text_copy(project.entry_scene_path, sizeof(project.entry_scene_path), "res://" NEW_SCENE_PATH);
    if (result && project_path(&project, ".gitignore", path) && !filesystem_exists(path)) {
        static const char ignored[] = "# What the engine and the build make again, and this computer's settings\n.ywmaa/\n.zig-cache/\nzig-out/\n";
        result = filesystem_write_file(path, ignored, sizeof(ignored) - 1);
    }
    // Last, so that a folder with this file is a whole project.
    result = result && project_save(&project);
    if (!result) {
        PRINT_ERROR("The project '%s' can't be made.", project.path);
        return false;
    }
    *out_project = project;
    return true;
}
//END New projects

E_YVERSION_COMPAT project_engine_version_check(const PROJECT* project) {
    return project ? yengine_version_check_project(project->engine_version) : YVERSION_COMPAT_UNKNOWN;
}

b8 project_migrate_to_current_engine(PROJECT* project) {
    if (!project || !project->path[0]) return false;
    char previous[YVERSION_STRING_MAX];
    snprintf(previous, sizeof(previous), "%s", project->engine_version);
    const char* current = yengine_version_string();
    snprintf(project->engine_version, sizeof(project->engine_version), "%s", current);
    if (!project_save(project)) {
        snprintf(project->engine_version, sizeof(project->engine_version), "%s", previous);
        return false;
    }
    if (previous[0]) {
        PRINT_INFO("Migrated project '%s' from engine v%s to v%s.", project->name, previous, current);
    } else {
        PRINT_INFO("Recorded engine v%s in project '%s'.", current, project->name);
    }
    return true;
}
