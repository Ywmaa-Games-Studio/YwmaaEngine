#include "editor_assets.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_import.h>
#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <math/ymath.h>
#include <renderer/render_scene.h>
#include <scene/scene_file.h>
#include <systems/asset_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

//START Paths
const char* editor_assets_name(const char* path) {
    const char* name = path;
    for (const char* c = path; *c; ++c) if (*c == '/') name = c + 1;
    if (*name) return name;
    return strncmp(path, "engine://", 9) == 0 ? "Engine" : editor_code_is_path(path) ? "Code" : "Assets";
}

void editor_assets_folder_of(const char* path, char out_folder[VFS_PATH_MAX]) {
    snprintf(out_folder, VFS_PATH_MAX, "%s", path);
    char* root = strstr(out_folder, "://");
    char* start = root ? root + 3 : out_folder;
    char* slash = strrchr(start, '/');
    *(slash ? slash : start) = 0;
}

b8 editor_assets_path_join(const char* folder, const char* name, char out_path[VFS_PATH_MAX]) {
    const u64 length = strlen(folder);
    return snprintf(out_path, VFS_PATH_MAX, "%s%s%s", folder, length && folder[length - 1] == '/' ? "" : "/", name) < VFS_PATH_MAX;
}

b8 editor_assets_is_inside(const char* path, const char* folder) {
    const u64 length = strlen(folder);
    if (strncmp(path, folder, length) != 0) return false;
    return !path[length] || path[length] == '/' || (length && folder[length - 1] == '/');
}

E_ASSET_TYPE editor_assets_type(const char* path) {
    const ASSET_FILE_TYPE* type = asset_file_type(path);
    return type ? type->type : ASSET_TYPE_NONE;
}

const char* editor_assets_icon(E_ASSET_TYPE type) {
    static const char* const icons[ASSET_TYPE_COUNT] = {
        [ASSET_TYPE_NONE] = UI_ICON_FILE, [ASSET_TYPE_TEXTURE] = UI_ICON_IMAGE, [ASSET_TYPE_MODEL] = UI_ICON_BOX, [ASSET_TYPE_FONT] = UI_ICON_TYPE,
        [ASSET_TYPE_SHADER] = UI_ICON_FILE_CODE, [ASSET_TYPE_MATERIAL] = UI_ICON_PALETTE, [ASSET_TYPE_SCENE] = UI_ICON_FILE_BOX, [ASSET_TYPE_PREFAB] = UI_ICON_PACKAGE,
        [ASSET_TYPE_SKY] = UI_ICON_CLOUD_SUN, [ASSET_TYPE_MESH] = UI_ICON_BOXES, [ASSET_TYPE_SKELETON] = UI_ICON_BONE, [ASSET_TYPE_ANIMATION] = UI_ICON_FILM,
        [ASSET_TYPE_AUDIO] = UI_ICON_MUSIC, [ASSET_TYPE_ANIM_GRAPH] = UI_ICON_GIT_BRANCH, [ASSET_TYPE_ANIM_CLIP] = UI_ICON_FILM, [ASSET_TYPE_SCRIPT] = UI_ICON_FILE_CODE};
    return (u32)type < ASSET_TYPE_COUNT ? icons[type] : icons[0];
}

Color editor_assets_icon_color(E_ASSET_TYPE type, Color otherwise) {
    switch (type) {
        case ASSET_TYPE_TEXTURE: case ASSET_TYPE_SHADER: case ASSET_TYPE_MATERIAL: case ASSET_TYPE_SKY: return editor_icon_color(EDITOR_ICON_SHADING, otherwise);
        case ASSET_TYPE_MODEL: case ASSET_TYPE_FONT: case ASSET_TYPE_MESH: case ASSET_TYPE_SKELETON: case ASSET_TYPE_ANIMATION: case ASSET_TYPE_AUDIO: case ASSET_TYPE_ANIM_GRAPH: case ASSET_TYPE_ANIM_CLIP: case ASSET_TYPE_SCRIPT: return editor_icon_color(EDITOR_ICON_DATA, otherwise);
        case ASSET_TYPE_SCENE: return editor_icon_color(EDITOR_ICON_SCENE, otherwise);
        case ASSET_TYPE_PREFAB: return editor_icon_color(EDITOR_ICON_ENTITY, otherwise);
        default: return otherwise;
    }
}

static void paths_clear(char** paths) {
    for (u32 i = 0; i < darray_length(paths); ++i) string_free(paths[i]);
    darray_clear(paths);
}

static char** paths_add(char** paths, const char* path) {
    char* copy = string_duplicate(path);
    darray_push(paths, copy);
    return paths;
}

// The new path of something that was moved, or is in a folder that was. False if it is elsewhere.
static b8 path_follow(const char* path, const char* from, const char* to, char out_path[VFS_PATH_MAX]) {
    if (!path[0] || !editor_assets_is_inside(path, from)) return false;
    return snprintf(out_path, VFS_PATH_MAX, "%s%s", to, path + strlen(from)) < VFS_PATH_MAX;
}
//END Paths

//START Lifecycle
void editor_assets_init(EDITOR* editor) {
    editor->assets = (EDITOR_ASSETS){.selected = darray_create(char*), .dragged = darray_create(char*)};
}

void editor_assets_destroy(EDITOR* editor) {
    EDITOR_ASSETS* assets = &editor->assets;
    editor_place_models_free(editor);
    if (assets->models) darray_destroy(assets->models);
    if (assets->selected) {
        paths_clear(assets->selected);
        darray_destroy(assets->selected);
    }
    if (assets->dragged) {
        paths_clear(assets->dragged);
        darray_destroy(assets->dragged);
    }
    *assets = (EDITOR_ASSETS){0};
}

void editor_assets_project_opened(EDITOR* editor) {
    EDITOR_ASSETS* assets = &editor->assets;
    editor_assets_select_clear(editor);
    assets->can_import = resource_system_cooker() != 0;
    // A game that runs from a copy of the assets, such as an installed one: what is changed there would be lost.
    char shown[VFS_PATH_MAX], path[VFS_PATH_MAX];
    assets->can_change = asset_system_is_watching() && vfs_resolve("res://any", false, shown, sizeof(shown)) && editor_asset_path(editor, shown, path) && strcmp(path, "res://any") == 0;
    asset_system_look(assets->can_change);
}

void editor_assets_update(EDITOR* editor) {
    EDITOR_ASSETS* assets = &editor->assets;
    assets->has_place = false;
    editor->preview.wanted = (PREVIEW_MATERIAL){.entity = ENTITY_HANDLE_INVALID};
    if (assets->is_dragging && input_is_key_just_pressed(KEY_ESCAPE)) ui_pointer_cancel();
    if (!ui_drag_active() && assets->is_dragging) {
        assets->is_dragging = false;
        editor_place_models_free(editor);
    }
    const b8 has_focus = input_has_focus();
    if (has_focus && !assets->had_focus && editor->has_project) {
        asset_system_look(assets->can_change);
        editor->code_files.is_old = true;
    }
    assets->had_focus = has_focus;
    ASSET_REGISTRY* registry = resource_system_registry();
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    if (revision == assets->revision) return;
    assets->revision = revision;
    if (editor->has_project) editor_scenes_find(editor);
}
//END Lifecycle

//START Selection
void editor_assets_select_clear(EDITOR* editor) {
    paths_clear(editor->assets.selected);
    editor->assets.is_active = false;
}

static i32 selected_index(const EDITOR* editor, const char* path) {
    for (u32 i = 0; i < darray_length(editor->assets.selected); ++i) if (strcmp(editor->assets.selected[i], path) == 0) return (i32)i;
    return -1;
}

b8 editor_assets_is_selected(const EDITOR* editor, const char* path) {
    return selected_index(editor, path) >= 0;
}

u32 editor_assets_selected_count(const EDITOR* editor) {
    return (u32)darray_length(editor->assets.selected);
}

void editor_assets_select_add(EDITOR* editor, const char* path) {
    EDITOR_ASSETS* assets = &editor->assets;
    const i32 index = selected_index(editor, path);
    if (index >= 0) {
        // The last one is the one that counts.
        char* own = 0;
        darray_pop_at(assets->selected, (u64)index, &own);
        darray_push(assets->selected, own);
    } else {
        assets->selected = paths_add(assets->selected, path);
    }
    assets->is_active = true;
}

void editor_assets_select(EDITOR* editor, const char* path) {
    char own[VFS_PATH_MAX];
    snprintf(own, sizeof(own), "%s", path);  // it can be one of those that go
    editor_assets_select_clear(editor);
    editor_assets_select_add(editor, own);
}

void editor_assets_select_toggle(EDITOR* editor, const char* path) {
    const i32 index = selected_index(editor, path);
    if (index < 0) {
        editor_assets_select_add(editor, path);
        return;
    }
    char* own = 0;
    darray_pop_at(editor->assets.selected, (u64)index, &own);
    string_free(own);
    editor->assets.is_active = darray_length(editor->assets.selected) > 0;
}

const char* editor_assets_shown_get(const EDITOR* editor) {
    const EDITOR_ASSETS* assets = &editor->assets;
    const u32 count = assets->selected ? (u32)darray_length(assets->selected) : 0;
    if (!assets->is_active || !count) return 0;
    const char* path = assets->selected[count - 1];
    return asset_file_type(path) ? path : 0;
}
//END Selection

//START Files
static void on_moved(const char* from, const char* to, void* user) {
    EDITOR* editor = user;
    char path[VFS_PATH_MAX];
    editor_scene_files_moved(editor, from, to);
    editor_clipboard_moved(editor, from, to);
    panel_asset_browser_moved(editor, from, to);
    editor_scripts_update(editor);
    if (path_follow(editor->project.entry_scene_path, from, to, path)) snprintf(editor->project.entry_scene_path, sizeof(editor->project.entry_scene_path), "%s", path);
    char** selected = editor->assets.selected;
    for (u32 i = 0; i < darray_length(selected); ++i) {
        if (!path_follow(selected[i], from, to, path)) continue;
        string_free(selected[i]);
        selected[i] = string_duplicate(path);
    }
}

static void on_corrected(const char* path, void* user) {
    editor_scene_file_corrected(user, path);
    editor_materials_file_corrected(user, path);
}

b8 editor_assets_move(EDITOR* editor, const ASSET_MOVE* moves, u32 count) {
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !count) return false;
    editor_edits_finish(editor);
    editor_scene_files_look(editor);
    char reason[ASSET_FILES_REASON_MAX] = {0};
    const ASSET_MOVE_EVENTS events = {.moved = on_moved, .corrected = on_corrected, .user = editor};
    const b8 ok = asset_files_move(registry, moves, count, &events, reason);
    if (!ok) ui_toast(UI_TOAST_ERROR, reason[0] ? reason : "It can't be moved. The console may say why.", 8.0f);
    engine_request_redraw();
    return ok;
}

b8 editor_assets_remove(EDITOR* editor, const char* const* paths, u32 count, b8 to_trash) {
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !count) return false;
    char reason[ASSET_FILES_REASON_MAX] = {0};
    const b8 ok = asset_files_remove(registry, paths, count, to_trash, reason);
    if (!ok) ui_toast(UI_TOAST_ERROR, reason[0] ? reason : "It can't be deleted. The console may say why.", 10.0f);
    editor_assets_select_clear(editor);
    engine_request_redraw();
    return ok;
}

b8 editor_assets_ids_renew(EDITOR* editor, const char* const* paths, u32 count) {
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry || !count) return false;
    editor_scene_files_look(editor);
    b8 ok = true;
    for (u32 i = 0; i < count; ++i) {
        if (!asset_id_renew(paths[i])) {
            ok = false;
            continue;
        }
        editor_scene_file_corrected(editor, paths[i]);
    }
    asset_registry_scan(registry, true, 0);
    ASSET_INFO info;
    // Scenes that are open have their ID in memory too.
    for (u32 i = 0; i < count; ++i) {
        const i32 tab = editor_scene_tab_find(editor, paths[i]);
        const EDITOR_SCENE_OPEN open = tab >= 0 ? editor_scene_tab_get(editor, (u32)tab) : (EDITOR_SCENE_OPEN){0};
        if (open.tree && entity_handle_is_valid(open.root) && asset_registry_find(registry, paths[i], "", &info)) scene_file_id_set(open.tree, open.root, info.id);
    }
    if (!ok) ui_toast(UI_TOAST_ERROR, "Not all of them could get a new ID. The console says why.", 10.0f);
    engine_request_redraw();
    return ok;
}
//END Files

//START Dragging
void editor_assets_drag_source(EDITOR* editor, UI_BOX* box, const char* path) {
    EDITOR_ASSETS* assets = &editor->assets;
    char label[64];
    const u32 count = editor_assets_selected_count(editor);
    const b8 takes_all = count > 1 && editor_assets_is_selected(editor, path);
    if (takes_all) snprintf(label, sizeof(label), "%u assets", count);
    else snprintf(label, sizeof(label), "%s", editor_assets_name(path));
    if (!ui_drag_source(box, EDITOR_DRAG_ASSET, 1, label) || assets->is_dragging) return;
    assets->is_dragging = true;
    editor_preview_close(editor);  // of the last one
    paths_clear(assets->dragged);
    for (u32 i = 0; takes_all && i < count; ++i) assets->dragged = paths_add(assets->dragged, assets->selected[i]);
    if (!takes_all) assets->dragged = paths_add(assets->dragged, path);
    // Its size is known only then.
    for (u32 i = 0; i < darray_length(assets->dragged) && assets->can_import; ++i) {
        ASSET_INFO info;
        Extents3D extents;
        if (editor_assets_type(assets->dragged[i]) != ASSET_TYPE_MODEL || !asset_registry_find(resource_system_registry(), assets->dragged[i], "", &info)) continue;
        if (!editor_place_box_get(editor, info.id, &extents)) asset_system_import(info.id, false);
    }
}

b8 editor_assets_dragged_find(const EDITOR* editor, E_ASSET_TYPE type, ASSET_INFO* out_info) {
    ASSET_REGISTRY* registry = resource_system_registry();
    for (u32 i = 0; registry && i < darray_length(editor->assets.dragged); ++i) {
        if (!asset_registry_find(registry, editor->assets.dragged[i], "", out_info)) continue;
        if (type == ASSET_TYPE_NONE || out_info->type == type) return true;
    }
    return false;
}

b8 editor_assets_is_placed(E_ASSET_TYPE type) {
    return type == ASSET_TYPE_SCENE || type == ASSET_TYPE_PREFAB || type == ASSET_TYPE_MODEL;
}

b8 editor_assets_dragged_fits_scene(const EDITOR* editor) {
    for (u32 i = 0; i < darray_length(editor->assets.dragged); ++i) {
        const E_ASSET_TYPE type = editor_assets_type(editor->assets.dragged[i]);
        if (editor_assets_is_placed(type) || type == ASSET_TYPE_MATERIAL) return true;
    }
    return false;
}

Vector3 editor_assets_place_next(EDITOR* editor, const ASSET_INFO* asset, const EDITOR_PLACE* place, Vector3 sideways, f32* way) {
    Extents3D box = {0};
    const b8 has_box = asset->type == ASSET_TYPE_MODEL && editor_place_box_get(editor, asset->id, &box);
    const f32 half = has_box ? YMAX(box.max.x - box.min.x, box.max.z - box.min.z) * 0.5f : 0.5f;
    if (*way > 0.0f) *way += half;
    const Vector3 position = Vector3_add(has_box ? editor_place_stand(place, &box) : place->position, Vector3_multiply_scalar(sideways, *way));
    *way += half * 1.1f;
    return position;
}

b8 editor_assets_drop(EDITOR* editor, ENTITY_HANDLE parent, ENTITY_HANDLE before, const EDITOR_PLACE* place, Vector3 sideways) {
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = (u32)darray_length(editor->assets.dragged);
    if (!registry || !editor->edit.tree || !editor->edit.undo || !count) return false;
    if (!editor_assets_dragged_fits_scene(editor)) {
        ui_toast(UI_TOAST_INFO, "Scenes, models and materials can be dropped here.", 0.0f);
        return false;
    }
    editor_edits_finish(editor);
    b8 has_any = false;
    f32 way = 0.0f;
    char label[64];
    snprintf(label, sizeof(label), count == 1 ? "Drop %.40s" : "Drop Assets", editor_assets_name(editor->assets.dragged[0]));
    yundo_group_begin(editor->edit.journal, label);
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_find(registry, editor->assets.dragged[i], "", &info)) continue;
        if (info.type == ASSET_TYPE_MATERIAL) {
            const ENTITY_HANDLE entity = place ? place->entity : parent;
            if (!edit_materials_set(&editor->edit, entity, place ? place->slot : YNAME_NONE, info.id)) continue;
            edit_selection_set(&editor->edit, entity);
            has_any = true;
            continue;
        }
        if (!editor_assets_is_placed(info.type)) continue;
        const Vector3 position = place ? editor_assets_place_next(editor, &info, place, sideways, &way) : Vector3_zero();
        char path[VFS_PATH_MAX];
        snprintf(path, sizeof(path), "%s", info.path);
        has_any |= editor_scene_add_at(editor, path, parent, before, place ? &position : 0);
    }
    yundo_group_end(editor->edit.journal);
    engine_request_redraw();
    return has_any;
}
//END Dragging
#endif  // YUI_YWMAA
