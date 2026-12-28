#include "editor_materials.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <renderer/camera_texture.h>
#include <resources/loaders/material_loader.h>
#include <systems/asset_system.h>
#include <systems/material_system.h>
#include <systems/resource_system.h>

#include <stdio.h>
#include <string.h>

#define MATERIAL_ENDING ".y_material"
#define UNUSED_FRAMES_MAX 60

//START Of one material
static char* text_write(const YTEXT* values) {
    u64 length;
    return ytext_write(values, &length);
}

static void shader_forget(EDITOR_MATERIAL* material) {
    if (material->shader_info) yfree(material->shader_info);
    material->shader_info = 0;
    material->shader_error[0] = 0;
    material->shader_modified = 0;
}

static void shader_path_get(const EDITOR_MATERIAL* material, char out_path[VFS_PATH_MAX]) {
    const YTEXT_VALUE* value = ytext_get(ytext_root(material->values), "shader");
    YTEXT_ASSET asset;
    out_path[0] = 0;
    if (!value) return;
    if (value->type != YTEXT_TYPE_STRING) {
        if (!ytext_value_asset(material->values, value, &asset) || !asset_registry_resolve(resource_system_registry(), asset, out_path)) out_path[0] = 0;
    } else if (vfs_path_is(value->string)) {
        snprintf(out_path, VFS_PATH_MAX, "%s", value->string);
    } else if (strncmp(value->string, "shader.builtin.", 15) != 0) {
        snprintf(out_path, VFS_PATH_MAX, "res://shaders/%s.y_shader.wgsl", value->string);
    }
}

// Reads the values that its own shader has, if that is another one or was changed.
static void shader_refresh(EDITOR_MATERIAL* material) {
    char path[VFS_PATH_MAX];
    shader_path_get(material, path);
    u64 size = 0;
    i64 modified = 0;
    if (path[0] && !filesystem_file_info(path, &size, &modified)) modified = 0;
    if (strcmp(path, material->shader) == 0 && modified == material->shader_modified && (!path[0] || material->shader_info || material->shader_error[0])) return;
    shader_forget(material);
    snprintf(material->shader, sizeof(material->shader), "%s", path);
    material->shader_modified = modified;
    if (!path[0]) return;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    if (!bytes) {
        snprintf(material->shader_error, sizeof(material->shader_error), "The file isn't there.");
        return;
    }
    char* text = yallocate_aligned(size + 1, 8, MEMORY_TAG_STRING);
    memcpy(text, bytes, size);
    text[size] = 0;
    yfree(bytes);
    material->shader_info = yallocate_aligned(sizeof(MATERIAL_SHADER_INFO), 8, MEMORY_TAG_GAME);
    if (!material_shader_parse(text, material->shader_info, material->shader_error)) {
        yfree(material->shader_info);
        material->shader_info = 0;
        if (!material->shader_error[0]) snprintf(material->shader_error, sizeof(material->shader_error), "It can't be read.");
    }
    yfree(text);
}

static void material_free(EDITOR_MATERIAL* material) {
    if (editor_material_is_unsaved(material)) material_file_text_set(material->path, 0);
    material_release(material->handle);
    shader_forget(material);
    ytext_destroy(material->values);
    string_free(material->text);
    string_free(material->saved);
    yfree(material);
}

static void material_reload(EDITOR_MATERIAL* material) {
    material->is_loading = true;
    material->is_outdated = false;
    asset_system_reload(material->handle.asset);
}

// Pictures don't notice a number on their own.
static void pictures_redraw(EDITOR* editor) {
    if (editor->viewport.texture) camera_texture_redraw(editor->viewport.texture);
    if (editor->materials.ball.texture) camera_texture_redraw(editor->materials.ball.texture);
    engine_request_redraw();
}

// After its text is another one. @param key A number that changed, and nothing else did. Can be 0.
static void material_show(EDITOR* editor, EDITOR_MATERIAL* material, const char* key, const f32* numbers, u32 count) {
    material_file_text_set(material->path, editor_material_is_unsaved(material) ? material->text : 0);
    MATERIAL* loaded = material_get(material->handle);
    if (key && loaded && material_system_value_set(loaded, key, numbers, count)) material->is_outdated = material->is_loading;
    else material_reload(material);
    pictures_redraw(editor);
}

static void file_state_read(EDITOR_MATERIAL* material) {
    if (!filesystem_file_info(material->path, &material->file_size, &material->file_modified)) {
        material->file_size = 0;
        material->file_modified = 0;
    }
}

// Another program can write the file at any time.
static void file_look(EDITOR_MATERIAL* material) {
    const u64 size = material->file_size;
    const i64 modified = material->file_modified;
    file_state_read(material);
    if (size == material->file_size && modified == material->file_modified) return;
    YTEXT* values = filesystem_exists(material->path) ? ytext_load(material->path, false) : 0;
    if (!values) return;  // it may be half written
    char* text = text_write(values);
    const b8 is_unsaved = editor_material_is_unsaved(material), is_other = strcmp(text, material->saved) != 0;
    if (is_other) {
        string_free(material->saved);
        material->saved = string_duplicate(text);
    }
    if (is_other && !is_unsaved) {
        // Those who draw it have noticed by themselves.
        string_free(material->text);
        material->text = string_duplicate(text);
        ytext_destroy(material->values);
        material->values = values;
        values = 0;
    } else if (is_other) {
        material->is_changed_outside = editor_material_is_unsaved(material);
        if (!material->is_changed_outside) material_file_text_set(material->path, 0);
    }
    if (values) ytext_destroy(values);
    yfree(text);
}

b8 editor_material_is_unsaved(const EDITOR_MATERIAL* material) {
    return strcmp(material->text, material->saved) != 0;
}

b8 editor_material_can_change(const EDITOR* editor, const EDITOR_MATERIAL* material) {
    return editor->assets.can_change && strncmp(material->path, "res://", 6) == 0;
}

static EDITOR_MATERIAL* open_find(const EDITOR* editor, ASSET_ID id) {
    EDITOR_MATERIAL** open = editor->materials.open;
    for (u32 i = 0; open && i < darray_length(open); ++i) if (asset_id_equal(open[i]->id, id)) return open[i];
    return 0;
}

EDITOR_MATERIAL* editor_material_get(EDITOR* editor, ASSET_ID id) {
    EDITOR_MATERIALS* materials = &editor->materials;
    ASSET_REGISTRY* registry = resource_system_registry();
    EDITOR_MATERIAL* material = open_find(editor, id);
    if (!material) {
        ASSET_INFO info;
        if (!registry || !materials->open || !asset_id_is_valid(id) || !asset_registry_get(registry, id, &info) || info.type != ASSET_TYPE_MATERIAL || info.key[0] || !info.path[0]) return 0;
        YTEXT* values = ytext_load(info.path, false);
        if (!values) return 0;
        material = yallocate_aligned(sizeof(EDITOR_MATERIAL), 16, MEMORY_TAG_GAME);
        *material = (EDITOR_MATERIAL){.id = id, .values = values};
        snprintf(material->path, sizeof(material->path), "%s", info.path);
        char* text = text_write(values);
        material->text = string_duplicate(text);
        material->saved = string_duplicate(text);
        yfree(text);
        file_state_read(material);
        char name[8 + UUID_TEXT_SIZE] = "asset://";
        asset_id_to_string(id, name + 8);
        material->handle = material_acquire(name);
        material->shown = material_get(material->handle);
        material->is_loading = !material->shown;
        darray_push(materials->open, material);
    } else {
        file_look(material);
    }
    material->unused_frames = 0;
    shader_refresh(material);
    return material;
}
//END Of one material

//START Undo
typedef struct TEXT_STEP {
    ASSET_ID id;
    char text[];  // the other one
} TEXT_STEP;

static E_YUNDO_RESULT text_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)direction;
    EDITOR* editor = user_data;
    const TEXT_STEP* other = step->data;
    EDITOR_MATERIAL* material = editor_material_get(editor, other->id);
    YTEXT* values = material ? ytext_parse(other->text, strlen(other->text), material->path, false) : 0;
    if (!values) return YUNDO_NOTHING;
    const u64 length = strlen(material->text) + 1, size = sizeof(TEXT_STEP) + length;
    TEXT_STEP* now = yundo_allocate(undo, size);
    if (!now) {
        ytext_destroy(values);
        return YUNDO_FAILED;
    }
    now->id = material->id;
    memcpy(now->text, material->text, length);
    string_free(material->text);
    material->text = string_duplicate(other->text);
    ytext_destroy(material->values);
    material->values = values;
    yundo_free(undo, step->data, step->size);
    *step = (YUNDO_STEP){.data = now, .size = size};
    shader_refresh(material);
    material_show(editor, material, 0, 0, 0);
    editor->materials.color_picker.initialized = false;
    return YUNDO_DONE;
}

void editor_materials_journal_set(EDITOR* editor) {
    YUNDO* journal = editor->edit.journal;
    editor->materials.undo_type = journal ? yundo_type_register(journal, &(YUNDO_TYPE_DESC){.name = "material", .apply = text_apply, .user_data = editor}) : 0;
}

static void step_push(EDITOR* editor, const EDITOR_MATERIAL* material, const char* label) {
    YUNDO* journal = editor->edit.journal;
    const u32 type = editor->materials.undo_type;
    if (!journal || !type) return;
    const u64 key = asset_id_hash(material->id) | 1u;
    const b8 is_in_group = yundo_is_in_group(journal);
    if (is_in_group && yundo_has(journal, type, key)) return;
    if (!is_in_group) yundo_group_begin(journal, label);
    const u64 length = strlen(material->text) + 1;
    TEXT_STEP* step = yundo_push(journal, type, key, 0, sizeof(TEXT_STEP) + length);
    if (step) {
        step->id = material->id;
        memcpy(step->text, material->text, length);
    }
    if (!is_in_group) yundo_group_end(journal);
}
//END Undo

//START Changes
static EDITOR_MATERIAL* change_begin(EDITOR* editor, ASSET_ID id) {
    EDITOR_MATERIAL* material = editor_material_get(editor, id);
    return material && editor_material_can_change(editor, material) ? material : 0;
}

// After its values were changed. False if they are the same as before.
static b8 change_end(EDITOR* editor, EDITOR_MATERIAL* material, const char* label, const char* key, const f32* numbers, u32 count) {
    char* text = text_write(material->values);
    if (strcmp(text, material->text) == 0) {
        yfree(text);
        return false;
    }
    step_push(editor, material, label);
    string_free(material->text);
    material->text = string_duplicate(text);
    yfree(text);
    shader_refresh(material);
    material_show(editor, material, key, numbers, count);
    return true;
}

b8 editor_material_numbers_set(EDITOR* editor, ASSET_ID id, const char* key, const f32* numbers, u32 count, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    if (count == 1) ytext_set_f32(material->values, ytext_root(material->values), key, numbers[0]);
    else ytext_set_f32s(material->values, ytext_root(material->values), key, numbers, count);
    return change_end(editor, material, label, key, numbers, count);
}

b8 editor_material_whole_number_set(EDITOR* editor, ASSET_ID id, const char* key, i64 number, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    ytext_set_i64(material->values, ytext_root(material->values), key, number);
    const f32 as_real = (f32)number;
    return change_end(editor, material, label, (i64)as_real == number ? key : 0, &as_real, 1);
}

b8 editor_material_text_set(EDITOR* editor, ASSET_ID id, const char* key, const char* text, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    ytext_set_string(material->values, ytext_root(material->values), key, text);
    return change_end(editor, material, label, 0, 0, 0);
}

b8 editor_material_switch_set(EDITOR* editor, ASSET_ID id, const char* key, b8 is_on, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    ytext_set_b8(material->values, ytext_root(material->values), key, is_on);
    return change_end(editor, material, label, 0, 0, 0);
}

// Takes files out of [ext_resource] that nothing names anymore, so that the material doesn't count as using them.
static void references_clean(YTEXT* values) {
    YTEXT_SECTION* section = ytext_section(values, "ext_resource");
    const YTEXT_TABLE* root = ytext_root(values);
    for (u32 i = section ? section->values.count : 0; i-- > 0;) {
        const char* name = section->values.entries[i].key;
        b8 is_used = false;
        for (u32 k = 0; k < root->count && !is_used; ++k) {
            const YTEXT_VALUE* value = &root->entries[k].value;
            is_used = value->type == YTEXT_TYPE_REFERENCE && strcmp(value->reference.kind, "ext") == 0 && strcmp(value->reference.name, name) == 0;
        }
        if (!is_used) ytext_remove(&section->values, name);
    }
    if (section && !section->values.count) ytext_section_remove(values, section);
}

// What every material has, whatever its shader is.
static b8 key_is_general(const char* key) {
    static const char* const keys[] = {"id", "shader", "light", "alpha", "alpha_cutoff", "double_sided", "outline", "outline_color"};
    for (u32 i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) if (strcmp(key, keys[i]) == 0) return true;
    return false;
}

static b8 shader_has(const MATERIAL_SHADER_INFO* info, const char* key) {
    for (u32 i = 0; i < info->texture_count; ++i) if (strcmp(info->textures[i].name, key) == 0) return true;
    return material_shader_value_find(info, key) != 0;
}

b8 editor_material_asset_set(EDITOR* editor, ASSET_ID id, const char* key, ASSET_ID asset, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    YTEXT_TABLE* root = ytext_root(material->values);
    ASSET_INFO info;
    if (!asset_id_is_valid(asset)) ytext_remove(root, key);
    else if (asset_registry_get(resource_system_registry(), asset, &info)) ytext_set_asset(material->values, root, key, asset, info.path);
    else return false;
    if (strcmp(key, "shader") == 0) {
        shader_refresh(material);
        // One that can't be read now may still have them.
        const b8 is_known = !material->shader[0] || material->shader_info;
        for (u32 i = is_known ? root->count : 0; i-- > 0;) {
            const char* name = root->entries[i].key;
            if (!key_is_general(name) && (!material->shader_info || !shader_has(material->shader_info, name))) ytext_remove(root, name);
        }
    }
    references_clean(material->values);
    return change_end(editor, material, label, 0, 0, 0);
}

b8 editor_material_value_remove(EDITOR* editor, ASSET_ID id, const char* key, const char* label) {
    EDITOR_MATERIAL* material = change_begin(editor, id);
    if (!material) return false;
    ytext_remove(ytext_root(material->values), key);
    references_clean(material->values);
    return change_end(editor, material, label, 0, 0, 0);
}

static b8 values_set(EDITOR_MATERIAL* material, const char* text) {
    YTEXT* values = ytext_parse(text, strlen(text), material->path, false);
    if (!values) return false;
    ytext_destroy(material->values);
    material->values = values;
    return true;
}

b8 editor_material_revert(EDITOR* editor, ASSET_ID id) {
    EDITOR_MATERIAL* material = editor_material_get(editor, id);
    if (!material || !values_set(material, material->saved)) return false;
    material->is_changed_outside = false;
    return change_end(editor, material, "Revert Material", 0, 0, 0);
}

ASSET_ID editor_material_asset_get(const EDITOR_MATERIAL* material, const char* key) {
    ASSET_REGISTRY* registry = resource_system_registry();
    const YTEXT_VALUE* value = ytext_get(ytext_root(material->values), key);
    YTEXT_ASSET asset = {.path = ""};
    ASSET_INFO info;
    if (!value || !registry) return ASSET_ID_NONE;
    if (value->type != YTEXT_TYPE_STRING) {
        if (!ytext_value_asset(material->values, value, &asset)) return ASSET_ID_NONE;
        return asset_id_is_valid(asset.id) || !asset_registry_find(registry, asset.path, "", &info) ? asset.id : info.id;
    }
    if (vfs_path_is(value->string)) return asset_registry_find(registry, value->string, "", &info) ? info.id : ASSET_ID_NONE;
    // Only a name: the file in the folder of its type.
    static const char* const endings[] = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr", ".y_shader.wgsl"};
    for (u32 i = 0; i < sizeof(endings) / sizeof(endings[0]); ++i) {
        char path[VFS_PATH_MAX];
        const b8 is_shader = i + 1 == sizeof(endings) / sizeof(endings[0]);
        if (snprintf(path, sizeof(path), "res://%s/%s%s", is_shader ? "shaders" : "textures", value->string, endings[i]) < (int)sizeof(path) && asset_registry_find(registry, path, "", &info)) return info.id;
    }
    return ASSET_ID_NONE;
}
//END Changes

//START Files
b8 editor_materials_are_unsaved(const EDITOR* editor) {
    EDITOR_MATERIAL** open = editor->materials.open;
    for (u32 i = 0; open && i < darray_length(open); ++i) if (editor_material_is_unsaved(open[i])) return true;
    return false;
}

static b8 material_save(EDITOR* editor, EDITOR_MATERIAL* material) {
    if (!editor_material_is_unsaved(material)) return true;
    editor_error_begin(editor);
    if (!ytext_save(material->values, material->path, 0)) {
        char what[VFS_PATH_MAX + 64];
        snprintf(what, sizeof(what), "'%s' wasn't saved, and the file is as it was.", editor_assets_name(material->path));
        return editor_error_end(editor, what);
    }
    string_free(material->saved);
    material->saved = string_duplicate(material->text);
    material->is_changed_outside = false;
    file_state_read(material);
    material_file_text_set(material->path, 0);
    PRINT_INFO("Saved '%s'.", material->path);
    return true;
}

b8 editor_materials_save(EDITOR* editor) {
    if (!editor_materials_are_unsaved(editor)) return true;
    editor_edits_finish(editor);
    b8 ok = true;
    EDITOR_MATERIAL** open = editor->materials.open;
    for (u32 i = 0; i < darray_length(open); ++i) ok &= material_save(editor, open[i]);
    // They may use other textures now.
    asset_system_look(editor->assets.can_change);
    return ok;
}

b8 editor_material_save(EDITOR* editor, ASSET_ID id) {
    editor_edits_finish(editor);
    EDITOR_MATERIAL* material = editor_material_get(editor, id);
    if (!material || !material_save(editor, material)) return false;
    asset_system_look(editor->assets.can_change);
    return true;
}

void editor_materials_forget_changes(EDITOR* editor) {
    EDITOR_MATERIAL** open = editor->materials.open;
    for (u32 i = 0; open && i < darray_length(open); ++i) {
        EDITOR_MATERIAL* material = open[i];
        if (!editor_material_is_unsaved(material) || !values_set(material, material->saved)) continue;
        string_free(material->text);
        material->text = string_duplicate(material->saved);
        material->is_changed_outside = false;
        material_show(editor, material, 0, 0, 0);
    }
}

b8 editor_material_file_new(EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]) {
    for (u32 number = 1; number < 1000; ++number) {
        char name[48];
        if (number == 1) snprintf(name, sizeof(name), "new_material" MATERIAL_ENDING);
        else snprintf(name, sizeof(name), "new_material_%u" MATERIAL_ENDING, number);
        if (!editor_assets_path_join(folder, name, out_path)) return false;
        if (filesystem_exists(out_path)) continue;
        YTEXT* values = ytext_create();
        ytext_set_id(values, ytext_root(values), "id", asset_id_generate());
        const b8 ok = ytext_save(values, out_path, 0);
        ytext_destroy(values);
        if (!ok) {
            ui_toast(UI_TOAST_ERROR, "The material can't be written there. The console may say why.", 8.0f);
            return false;
        }
        asset_registry_scan(resource_system_registry(), false, 0);
        return true;
    }
    return false;
}

void editor_materials_file_corrected(EDITOR* editor, const char* path) {
    EDITOR_MATERIAL** open = editor->materials.open;
    for (u32 i = 0; open && i < darray_length(open); ++i) {
        EDITOR_MATERIAL* material = open[i];
        if (strcmp(material->path, path) != 0) continue;
        // Only the paths beside the IDs are other ones. Those with changes get them when they are saved.
        if (editor_material_is_unsaved(material)) file_state_read(material);
        else file_look(material);
    }
}
//END Files

//START Lifecycle
void editor_materials_init(EDITOR* editor) {
    editor->materials = (EDITOR_MATERIALS){.open = darray_create(EDITOR_MATERIAL*), .unfolded = darray_create(u64), .color_position = {{{420.0f, 160.0f}}}};
}

void editor_materials_clear(EDITOR* editor) {
    EDITOR_MATERIALS* materials = &editor->materials;
    for (u32 i = 0; materials->open && i < darray_length(materials->open); ++i) material_free(materials->open[i]);
    if (materials->open) darray_clear(materials->open);
    if (materials->unfolded) darray_clear(materials->unfolded);
    materials->is_color_open = false;
    editor_material_ball_destroy(editor);
}

void editor_materials_destroy(EDITOR* editor) {
    editor_materials_clear(editor);
    if (editor->materials.open) darray_destroy(editor->materials.open);
    if (editor->materials.unfolded) darray_destroy(editor->materials.unfolded);
    editor->materials = (EDITOR_MATERIALS){0};
}

void editor_materials_update(EDITOR* editor) {
    EDITOR_MATERIAL** open = editor->materials.open;
    ASSET_REGISTRY* registry = resource_system_registry();
    for (u32 i = open ? (u32)darray_length(open) : 0; i-- > 0;) {
        EDITOR_MATERIAL* material = open[i];
        const b8 is_unsaved = editor_material_is_unsaved(material);
        ASSET_INFO info;
        const b8 is_there = registry && asset_registry_get(registry, material->id, &info) && info.path[0];
        if (!is_there || (!is_unsaved && ++material->unused_frames > UNUSED_FRAMES_MAX)) {
            material_free(material);
            darray_pop_at(open, i, &material);
            continue;
        }
        if (strcmp(info.path, material->path) != 0) {
            // It was moved or renamed.
            if (is_unsaved) material_file_text_set(material->path, 0);
            snprintf(material->path, sizeof(material->path), "%s", info.path);
            if (is_unsaved) material_file_text_set(material->path, material->text);
            file_state_read(material);
        }
        const MATERIAL* loaded = material_get(material->handle);
        if (loaded == material->shown) continue;
        material->shown = loaded;
        material->is_loading = false;
        // What was changed meanwhile went into the one before.
        if (material->is_outdated) material_reload(material);
        pictures_redraw(editor);
    }
}
//END Lifecycle
#endif  // YUI_YWMAA
