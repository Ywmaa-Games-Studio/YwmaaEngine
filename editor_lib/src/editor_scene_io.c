#include "editor_scene_io.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <math/ymath.h>
#include <renderer/render_scene.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Errors
// What the engine writes to the log is the best reason there is.
void editor_error_begin(EDITOR* editor) {
    editor->scene_io.error[0] = 0;
    editor->console.first_error[0] = 0;
}

b8 editor_error_end(EDITOR* editor, const char* what) {
    const char* reason = editor->console.first_error[0] ? editor->console.first_error : "The console may say why.";
    snprintf(editor->scene_io.error, sizeof(editor->scene_io.error), "%s %.380s", what, reason);
    ui_toast(UI_TOAST_ERROR, editor->scene_io.error, 10.0f);
    return false;
}
//END Errors

//START Files
static const char* file_name(const char* path) {
    const char* name = path;
    for (const char* c = path; *c; ++c) if (*c == '/') name = c + 1;
    return name;
}

static u64 file_hash(const char* path) {
    if (!path[0] || !filesystem_exists(path)) return 0;
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return 0;
    u64 hash = 0xCBF29CE484222325ULL;
    for (u64 i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 0x100000001B3ULL;
    yfree(bytes);
    return hash ? hash : 1;
}

static void files_clear(EDITOR_SCENE_IO* io) {
    for (u32 i = 0; i < io->file_count; ++i) {
        file_watch_remove(io->files[i].watch);
        yfree(io->files[i].path);
    }
    io->file_count = 0;
    io->has_file_changes = false;
}

static void file_add(const char* path, void* user) {
    EDITOR_SCENE_IO* io = user;
    for (u32 i = 0; i < io->file_count; ++i) if (strings_equal(io->files[i].path, path)) return;
    if (io->file_count == io->file_capacity) {
        const u32 capacity = io->file_capacity ? io->file_capacity * 2 : 16;
        io->files = yreallocate(io->files, sizeof(EDITOR_SCENE_FILE) * io->file_capacity, sizeof(EDITOR_SCENE_FILE) * capacity, MEMORY_TAG_GAME);
        io->file_capacity = capacity;
    }
    io->files[io->file_count++] = (EDITOR_SCENE_FILE){.path = string_duplicate(path), .watch = file_watch_add(path), .hash = file_hash(path)};
}

// Adds what is new. What isn't used anymore stays until another scene is opened.
void editor_scene_files_update(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (editor->is_embedded) return;
    if (io->path[0]) file_add(io->path, io);
    if (editor->edit.tree) scene_file_used_visit(editor->edit.tree, file_add, io);
}

static void file_accept(EDITOR_SCENE_IO* io, const char* path) {
    for (u32 i = 0; i < io->file_count; ++i) {
        EDITOR_SCENE_FILE* file = &io->files[i];
        if (!strings_equal(file->path, path)) continue;
        file_watch_accept(file->watch);
        file->is_changed = false;
        file->hash = file_hash(path);
    }
}

static void io_look(EDITOR_SCENE_IO* io) {
    io->is_as_known = file_hash(io->path) == io->hash;
    for (u32 i = 0; i < io->file_count; ++i) io->files[i].is_as_known = file_hash(io->files[i].path) == io->files[i].hash;
}

void editor_scene_files_look(EDITOR* editor) {
    for (u32 i = 0; i < editor_scene_tabs_count(editor); ++i) io_look(editor_scene_tab_get(editor, i).io);
}

static void io_moved(EDITOR_SCENE_IO* io, const char* from, const char* to) {
    char path[VFS_PATH_MAX];
    if (io->path[0] && editor_assets_is_inside(io->path, from) && snprintf(path, sizeof(path), "%s%s", to, io->path + strlen(from)) < (int)sizeof(path)) {
        memcpy(io->path, path, sizeof(path));
    }
    for (u32 i = 0; i < io->file_count; ++i) {
        EDITOR_SCENE_FILE* file = &io->files[i];
        if (!editor_assets_is_inside(file->path, from) || snprintf(path, sizeof(path), "%s%s", to, file->path + strlen(from)) >= (int)sizeof(path)) continue;
        file_watch_remove(file->watch);
        yfree(file->path);
        file->path = string_duplicate(path);
        file->watch = file_watch_add(path);
    }
}

void editor_scene_files_moved(EDITOR* editor, const char* from, const char* to) {
    for (u32 i = 0; i < editor_scene_tabs_count(editor); ++i) {
        const EDITOR_SCENE_OPEN open = editor_scene_tab_get(editor, i);
        if (open.tree) scene_file_moved(open.tree, from, to);
        io_moved(open.io, from, to);
    }
}

void editor_scene_file_corrected(EDITOR* editor, const char* path) {
    for (u32 k = 0; k < editor_scene_tabs_count(editor); ++k) {
        EDITOR_SCENE_IO* io = editor_scene_tab_get(editor, k).io;
        if (strings_equal(io->path, path) && io->is_as_known) io->hash = file_hash(path);
        for (u32 i = 0; i < io->file_count; ++i) if (strings_equal(io->files[i].path, path) && io->files[i].is_as_known) file_accept(io, path);
    }
}

static void path_real(const char* path, char out[VFS_PATH_MAX]) {
    char* real = 0;
#ifdef _WIN32
    real = _fullpath(0, path, 0);
#elif !defined(YPLATFORM_WEB)
    real = realpath(path, 0);
#endif
    snprintf(out, VFS_PATH_MAX, "%s", real ? real : path);
    free(real);
    for (char* c = out; *c; ++c) if (*c == '\\') *c = '/';
}

b8 editor_asset_path(const EDITOR* editor, const char* system_path, char out_path[VFS_PATH_MAX]) {
    if (strncmp(system_path, "res://", 6) == 0) return snprintf(out_path, VFS_PATH_MAX, "%s", system_path) < VFS_PATH_MAX;
    char assets[VFS_PATH_MAX], real_assets[VFS_PATH_MAX], folder[VFS_PATH_MAX], real_folder[VFS_PATH_MAX];
    if (!project_path(&editor->project, "assets", assets)) return false;
    path_real(assets, real_assets);
    // The file itself doesn't have to be there.
    snprintf(folder, sizeof(folder), "%s", system_path);
    for (char* c = folder; *c; ++c) if (*c == '\\') *c = '/';
    char name[VFS_PATH_MAX];
    snprintf(name, sizeof(name), "%s", file_name(folder));
    const u64 folder_length = strlen(folder) - strlen(name);
    if (!folder_length || !name[0]) return false;
    folder[folder_length] = 0;
    path_real(folder, real_folder);
    u64 length = strlen(real_folder);
    while (length && real_folder[length - 1] == '/') real_folder[--length] = 0;
    const u64 assets_length = strlen(real_assets);
#ifdef _WIN32
    const b8 is_inside = _strnicmp(real_folder, real_assets, assets_length) == 0;
#else
    const b8 is_inside = strncmp(real_folder, real_assets, assets_length) == 0;
#endif
    const char* rest = real_folder + assets_length;
    if (!is_inside || (*rest && *rest != '/')) return false;
    while (*rest == '/') ++rest;
    return snprintf(out_path, VFS_PATH_MAX, "res://%s%s%s", rest, *rest ? "/" : "", name) < VFS_PATH_MAX;
}

// So that it is in lists, and others can refer to it.
static void registry_update(EDITOR* editor, const char* path) {
    ASSET_REGISTRY* registry = resource_system_registry();
    ASSET_INFO info;
    if (!registry || asset_registry_find(registry, path, "", &info)) return;
    asset_registry_scan(registry, false, 0);
    editor_scenes_find(editor);
}
//END Files

//START State
b8 editor_scene_is_unsaved(const EDITOR* editor) {
    if (editor->is_embedded || !editor->edit.is_document || !editor->edit.journal) return false;
    return editor->scene_io.is_touched || !yundo_is_saved(editor->edit.journal);
}

b8 editor_is_unsaved(const EDITOR* editor) {
    return editor_scene_is_unsaved(editor) || (!editor->is_embedded && editor_materials_are_unsaved(editor));
}

const char* editor_scene_name(const EDITOR* editor) {
    return editor->scene_io.path[0] ? file_name(editor->scene_io.path) : "New Scene";
}

void editor_edits_finish(EDITOR* editor) {
    editor_gizmo_finish(editor);
    if (editor->edit.journal) panel_inspector_edit_finish(&editor->edit, &editor->inspector_panel);
}

char* editor_scene_text(EDITOR* editor, u64* out_length) {
    *out_length = 0;
    return editor->edit.tree && entity_handle_is_valid(editor->edit.root) ? scene_file_write(editor->edit.tree, editor->edit.root, out_length) : 0;
}

b8 editor_scene_can_be_saved(EDITOR* editor) {
    if (!editor->edit.is_document) return true;
    u64 length = 0;
    char* text = editor_scene_text(editor, &length);
    if (text) yfree(text);
    return text != 0;
}

void editor_scene_io_destroy(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    files_clear(io);
    if (io->files) yfree(io->files);
    *io = (EDITOR_SCENE_IO){0};
}
//END State

//START Opening
typedef enum KIND {
    KIND_EMPTY,
    KIND_FILE,
    KIND_INHERITED,
    KIND_TEXT,
} KIND;

typedef struct KEPT_STATE {
    u64* keys;  // the selection, then what is collapsed
    u32 selected, collapsed;
    u64 primary;
    char view[256];
} KEPT_STATE;

static KEPT_STATE state_keep(EDITOR* editor) {
    const PANEL_SCENE_TREE_STATE* panel = &editor->scene_tree_panel;
    KEPT_STATE kept = {.selected = editor->edit.selection.count, .collapsed = panel->collapsed_count};
    kept.keys = yallocate_aligned(sizeof(u64) * (kept.selected + kept.collapsed + 1), 8, MEMORY_TAG_GAME);
    for (u32 i = 0; i < kept.selected; ++i) kept.keys[i] = scene_file_key_get(editor->edit.tree, editor->edit.root, editor->edit.selection.entities[i]);
    for (u32 i = 0; i < kept.collapsed; ++i) kept.keys[kept.selected + i] = scene_file_key_get(editor->edit.tree, editor->edit.root, panel->collapsed[i]);
    kept.primary = scene_file_key_get(editor->edit.tree, editor->edit.root, editor->edit.selection.primary);
    if (editor->viewport.has_view) panel_viewport_view_write(editor, kept.view);
    return kept;
}

static void state_restore(EDITOR* editor, KEPT_STATE* kept) {
    for (u32 i = 0; i < kept->selected; ++i) edit_selection_add(&editor->edit, scene_file_key_find(editor->edit.tree, editor->edit.root, kept->keys[i]));
    const ENTITY_HANDLE primary = scene_file_key_find(editor->edit.tree, editor->edit.root, kept->primary);
    if (entity_handle_is_valid(primary)) editor->edit.selection.primary = primary;
    // It isn't a new selection: folds and scrolling stay.
    if (kept->selected > 0) editor->scene_tree_panel.shown_selection = editor->edit.selection.primary;
    for (u32 i = 0; i < kept->collapsed; ++i) {
        const ENTITY_HANDLE entity = scene_file_key_find(editor->edit.tree, editor->edit.root, kept->keys[kept->selected + i]);
        if (entity_handle_is_valid(entity)) panel_scene_tree_collapse(&editor->scene_tree_panel, entity);
    }
    if (kept->view[0]) panel_viewport_view_read(editor, kept->view);
    yfree(kept->keys);
}

static ENTITY_HANDLE empty_spawn(SCENE_TREE* tree) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    NAME_COMP name = {yname_create("Scene")};
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &name}, {tree->transform, &place}, {tree->world_transform, 0}}, 3);
}

// Only when the new scene is there, the old one goes.
static b8 scene_replace(EDITOR* editor, KIND kind, const char* path, const char* text, u64 length, b8 keeps_state) {
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = editor->viewport.render_scene});
    YUNDO* journal = tree ? yundo_create(0) : 0;
    SCENE_UNDO* undo = journal ? scene_undo_create(tree, journal) : 0;
    ENTITY_HANDLE root = ENTITY_HANDLE_INVALID;
    if (undo) {
        editor_game_lib_types_register(editor, tree);
        if (kind == KIND_EMPTY) root = empty_spawn(tree);
        else if (kind == KIND_FILE) root = scene_file_load(tree, path, ENTITY_HANDLE_INVALID);
        else if (kind == KIND_INHERITED) root = scene_inherit(tree, path, ENTITY_HANDLE_INVALID);
        else root = scene_file_read(tree, text, length, editor_scene_name(editor), ENTITY_HANDLE_INVALID);
    }
    if (!entity_handle_is_valid(root)) {
        if (tree) scene_tree_destroy(tree);  // with its SCENE_UNDO
        if (journal) yundo_destroy(journal);
        // The library may keep the numbers of its types, and has to know those of the scene that stays.
        if (editor->edit.is_document && editor->edit.tree) editor_game_lib_types_register(editor, editor->edit.tree);
        return false;
    }
    KEPT_STATE kept = {0};
    keeps_state = keeps_state && editor->edit.tree && entity_handle_is_valid(editor->edit.root);
    if (keeps_state) kept = state_keep(editor);
    editor_scene_close(editor);
    editor->edit.tree = tree;
    editor->edit.is_document = true;
    editor->edit.journal = journal;
    editor->edit.undo = undo;
    editor->edit.root = root;
    editor_materials_journal_set(editor);
    // Closing the old one asked for an empty view.
    if (editor->viewport.render_scene) render_scene_world_loaded_set(editor->viewport.render_scene);
    scene_tree_update(tree);
    yundo_saved_set(journal);
    if (keeps_state) state_restore(editor, &kept);
    engine_request_redraw();
    return true;
}

static void scene_became(EDITOR* editor, const char* path, b8 is_touched) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (path != io->path) snprintf(io->path, sizeof(io->path), "%s", path);
    io->is_touched = is_touched;
    io->is_asking = io->is_asking_disk = io->saves_after_disk = false;
    io->hash = file_hash(io->path);
    files_clear(io);
    editor_scene_files_update(editor);
    editor_title_update(editor);
}

b8 editor_scene_open(EDITOR* editor, const char* path) {
    editor_error_begin(editor);
    char name[VFS_PATH_MAX];
    snprintf(name, sizeof(name), "%s", path);  // it can be scene_io.path
    if (!scene_replace(editor, KIND_FILE, name, 0, 0, false)) {
        char what[VFS_PATH_MAX + 64];
        snprintf(what, sizeof(what), "The scene '%s' couldn't be opened.", file_name(name));
        return editor_error_end(editor, what);
    }
    scene_became(editor, name, false);
    return true;
}

b8 editor_scene_new(EDITOR* editor) {
    editor_error_begin(editor);
    if (!scene_replace(editor, KIND_EMPTY, 0, 0, 0, false)) return editor_error_end(editor, "A new scene couldn't be made.");
    scene_became(editor, "", false);
    return true;
}

b8 editor_scene_inherit(EDITOR* editor, const char* path) {
    editor_error_begin(editor);
    if (!scene_replace(editor, KIND_INHERITED, path, 0, 0, false)) return editor_error_end(editor, "The scene can't be the base of a new one.");
    scene_became(editor, "", true);
    return true;
}

b8 editor_scene_reload(EDITOR* editor, b8 from_file) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!editor->edit.tree || !editor->edit.is_document) return false;
    editor_edits_finish(editor);
    editor_error_begin(editor);
    from_file = from_file && io->path[0];
    // Also gives new entities the IDs that they are found by.
    u64 length = 0;
    char* text = editor_scene_text(editor, &length);
    if (!text) return editor_error_end(editor, "The scene couldn't be loaded again.");
    const b8 is_unsaved = !from_file && editor_scene_is_unsaved(editor);
    const u64 hash = io->hash;
    const b8 ok = scene_replace(editor, from_file ? KIND_FILE : KIND_TEXT, io->path, text, length, true);
    yfree(text);
    if (!ok) return editor_error_end(editor, "The scene couldn't be loaded again.");
    scene_became(editor, io->path, is_unsaved);
    // Whether the file on disk is still the one that this scene is from is another question.
    if (!from_file) io->hash = hash;
    return true;
}
//END Opening

//START Saving
static b8 disk_is_other(const EDITOR_SCENE_IO* io) {
    return io->path[0] && file_hash(io->path) != io->hash;
}

b8 editor_scene_save_as(EDITOR* editor, const char* wanted_path) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (editor->is_embedded || !editor->edit.is_document || !editor->edit.tree) return false;
    editor_edits_finish(editor);
    editor_error_begin(editor);
    char path[VFS_PATH_MAX];
    const u64 length = strlen(wanted_path), ending = sizeof(EDIT_SCENE_ENDING) - 1;
    const b8 has_ending = length > ending && strcmp(wanted_path + length - ending, EDIT_SCENE_ENDING) == 0;
    snprintf(path, sizeof(path), "%s%s", wanted_path, has_ending ? "" : EDIT_SCENE_ENDING);

    SCENE_TREE* tree = editor->edit.tree;
    const b8 is_elsewhere = !strings_equal(path, io->path);
    const ASSET_ID id = scene_file_id_get(tree, editor->edit.root);
    if (is_elsewhere) {
        // Two files can't have the same ID. Who refers to a file that is replaced gets this scene.
        ASSET_INFO info;
        const b8 is_known = resource_system_registry() && asset_registry_find(resource_system_registry(), path, "", &info);
        scene_file_id_set(tree, editor->edit.root, is_known ? info.id : ASSET_ID_NONE);
    }
    if (!scene_file_save(tree, editor->edit.root, path, 0)) {
        if (is_elsewhere) scene_file_id_set(tree, editor->edit.root, id);
        char what[VFS_PATH_MAX + 64];
        snprintf(what, sizeof(what), "'%s' wasn't saved, and the file is as it was.", file_name(path));
        return editor_error_end(editor, what);
    }
    snprintf(io->path, sizeof(io->path), "%s", path);
    io->is_touched = false;
    io->hash = file_hash(path);
    yundo_saved_set(editor->edit.journal);
    registry_update(editor, path);
    editor_scene_files_update(editor);
    file_accept(io, path);
    editor_title_update(editor);
    PRINT_INFO("Saved '%s'.", path);
    return true;
}

b8 editor_scene_save(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!io->path[0]) return false;
    // Not even another order of the lines, if somebody wrote it by hand.
    if (!editor_scene_is_unsaved(editor) && filesystem_exists(io->path)) return true;
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s", io->path);
    return editor_scene_save_as(editor, path);
}

b8 editor_scene_add(EDITOR* editor, const char* path, ENTITY_HANDLE parent) {
    return editor_scene_add_at(editor, path, parent, ENTITY_HANDLE_INVALID, 0);
}

b8 editor_scene_add_at(EDITOR* editor, const char* path, ENTITY_HANDLE parent, ENTITY_HANDLE before, const Vector3* position) {
    if (!editor->edit.tree || !editor->edit.undo) return false;
    editor_edits_finish(editor);
    editor_error_begin(editor);
    SCENE_TREE* tree = editor->edit.tree;
    if (!yworld_is_alive(tree->world, parent)) parent = editor->edit.root;
    const ENTITY_HANDLE added = scene_file_load(tree, path, parent);
    if (!entity_handle_is_valid(added)) return editor_error_end(editor, "The scene couldn't be added.");
    if (!editor_scene_can_be_saved(editor)) {
        yworld_despawn(tree->world, added);
        return editor_error_end(editor, "The scene couldn't be added.");
    }
    TRANSFORM_COMP* transform = position ? yworld_get(tree->world, added, tree->transform) : 0;
    if (transform) {
        const WORLD_TRANSFORM_COMP* world = yworld_is_alive(tree->world, parent) ? yworld_get(tree->world, parent, tree->world_transform) : 0;
        transform->position = world ? Vector3_transform(*position, Matrice4_inverse(world->matrix)) : *position;
    }
    char label[64];
    snprintf(label, sizeof(label), "Add %.50s", file_name(path));
    yundo_group_begin(editor->edit.journal, label);
    scene_undo_spawned(editor->edit.undo, added);
    if (yworld_is_alive(tree->world, before) && yworld_is_alive(tree->world, parent)) scene_undo_parent_set_before(editor->edit.undo, added, parent, before);
    yundo_group_end(editor->edit.journal);
    edit_selection_set(&editor->edit, added);
    editor_scene_files_update(editor);
    return true;
}

b8 editor_scene_branch_save(EDITOR* editor, ENTITY_HANDLE entity, const char* wanted_path) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    SCENE_TREE* tree = editor->edit.tree;
    if (!tree || editor->is_embedded || !yworld_is_alive(tree->world, entity) || entity_handle_equals(entity, editor->edit.root)) return false;
    editor_edits_finish(editor);
    editor_error_begin(editor);
    char path[VFS_PATH_MAX];
    const u64 length = strlen(wanted_path), ending = sizeof(EDIT_SCENE_ENDING) - 1;
    const b8 has_ending = length > ending && strcmp(wanted_path + length - ending, EDIT_SCENE_ENDING) == 0;
    snprintf(path, sizeof(path), "%s%s", wanted_path, has_ending ? "" : EDIT_SCENE_ENDING);
    if (strings_equal(path, io->path)) {
        PRINT_ERROR("'%s' is the scene that is open.", path);
        return editor_error_end(editor, "The entity wasn't saved.");
    }
    if (asset_id_is_valid(scene_file_id_get(tree, entity))) {
        PRINT_ERROR("The entity comes from a scene of its own already. Open that one to save it under another name.");
        return editor_error_end(editor, "The entity wasn't saved.");
    }
    ASSET_INFO info;
    if (resource_system_registry() && asset_registry_find(resource_system_registry(), path, "", &info)) scene_file_id_set(tree, entity, info.id);
    // The scene begins in the middle and straight, and this one says where it stands. Its size belongs to how it looks.
    TRANSFORM_COMP* transform = yworld_get(tree->world, entity, tree->transform);
    const TRANSFORM_COMP place = transform ? *transform : (TRANSFORM_COMP){0};
    if (transform) {
        transform->position = Vector3_zero();
        transform->rotation = Quaternion_identity();
    }
    const b8 is_saved = scene_file_save(tree, entity, path, 0);
    transform = yworld_get(tree->world, entity, tree->transform);
    if (transform) *transform = place;
    if (!is_saved) return editor_error_end(editor, "The entity wasn't saved.");
    // The other scene stays a file, whatever is undone.
    io->is_touched = true;
    registry_update(editor, path);
    editor_scene_files_update(editor);
    ui_toast(UI_TOAST_SUCCESS, "The entity is a scene now. Save this one too, so that it refers to it.", 0.0f);
    return true;
}
//END Saving

//START Requests
static b8 request_loses(E_EDITOR_REQUEST request) {
    return request >= EDITOR_REQUEST_SCENE_CLOSE;
}

// Whether something comes after saving.
static b8 request_goes_on(E_EDITOR_REQUEST request) {
    return request >= EDITOR_REQUEST_SAVE_ALL;
}

static b8 request_only_opens(E_EDITOR_REQUEST request) {
    return request >= EDITOR_REQUEST_SCENE_NEW && request <= EDITOR_REQUEST_SCENE_OPEN;
}

static void request_clear(EDITOR_SCENE_IO* io) {
    io->request = EDITOR_REQUEST_NONE;
    io->request_path[0] = 0;
    io->request_wait = 0;
    io->is_asking = io->waits_for_dialog = false;
}

// Nothing comes of it: cancelled, failed, or done without anything after it.
static void request_stop(EDITOR* editor) {
    request_clear(&editor->scene_io);
    editor->scene_tabs.back_to = editor->scene_tabs.kept = -1;
    for (u32 i = 0; i < editor_scene_tabs_count(editor); ++i) editor->scene_tabs.items[i].is_discarded = false;
}

void editor_request(EDITOR* editor, E_EDITOR_REQUEST request, const char* path) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (editor->is_embedded || io->is_asking || io->is_asking_disk || io->waits_for_dialog) return;
    io->request = request;
    snprintf(io->request_path, sizeof(io->request_path), "%s", path ? path : "");
    io->request_wait = 0;
    if (editor_is_typing()) {
        // What was typed counts too. The field gives it when it isn't in use anymore.
        ui_focus_set(UI_ID_NONE);
        io->request_wait = 2;
    }
    engine_request_redraw();
}

static void request_do(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    const E_EDITOR_REQUEST request = io->request;
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s", io->request_path);
    request_clear(io);
    switch (request) {
        case EDITOR_REQUEST_PLAY: editor_play_start(editor, false); break;
        case EDITOR_REQUEST_PLAY_SCENE: editor_play_start(editor, true); break;
        case EDITOR_REQUEST_SCENE_NEW: editor_scene_tab_new(editor); break;
        case EDITOR_REQUEST_SCENE_INHERIT: editor_scene_tab_inherit(editor, path); break;
        case EDITOR_REQUEST_SCENE_OPEN: editor_scene_tab_open(editor, path); break;
        case EDITOR_REQUEST_SCENE_CLOSE: editor_scene_tab_close(editor); break;
        case EDITOR_REQUEST_PROJECT_OPEN: editor_project_open(editor, path); break;
        case EDITOR_REQUEST_PROJECT_NEW: editor_project_create(editor, path); break;
        case EDITOR_REQUEST_QUIT: event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0}); break;
        default: break;
    }
    if (editor->has_project && editor->message[0]) {
        ui_toast(UI_TOAST_ERROR, editor->message, 0.0f);
        editor->message[0] = 0;
    }
    // "Close Others" goes on with the next one.
    const i32 kept = editor->scene_tabs.kept;
    request_stop(editor);
    if (request == EDITOR_REQUEST_SCENE_CLOSE) editor->scene_tabs.kept = kept;
}

static void request_move(EDITOR* editor, u32 tab) {
    const E_EDITOR_REQUEST request = editor->scene_io.request;
    char path[VFS_PATH_MAX];
    memcpy(path, editor->scene_io.request_path, sizeof(path));
    request_clear(&editor->scene_io);
    if (!editor_scene_tab_show(editor, tab)) return;
    editor->scene_io.request = request;
    memcpy(editor->scene_io.request_path, path, sizeof(path));
    engine_request_redraw();
}

// The scene that is shown is ready for it. If it needs the others too, they come first, one after the other.
static void request_continue(EDITOR* editor) {
    EDITOR_SCENE_TABS* tabs = &editor->scene_tabs;
    const E_EDITOR_REQUEST request = editor->scene_io.request;
    const b8 loses = request_loses(request);
    for (u32 i = 0; !request_only_opens(request) && request != EDITOR_REQUEST_SCENE_CLOSE && i < editor_scene_tabs_count(editor); ++i) {
        // Without a file it can't be in the game, and "Save All" doesn't ask for names.
        if (i == tabs->shown || !editor_scene_tab_is_unsaved(editor, i) || (loses ? tabs->items[i].is_discarded : !editor_scene_tab_get(editor, i).io->path[0])) continue;
        if (tabs->back_to < 0) tabs->back_to = (i32)tabs->shown;
        request_move(editor, i);
        return;
    }
    if (tabs->back_to >= 0 && request != EDITOR_REQUEST_SCENE_CLOSE) {
        const u32 back = (u32)tabs->back_to;
        tabs->back_to = -1;
        if (back != tabs->shown) request_move(editor, back);
    }
    request_do(editor);
}

// Saves, or asks for what is missing for that. True when it is done.
static b8 save_or_ask(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!editor_materials_save(editor)) {
        request_stop(editor);
        return false;
    }
    // A new scene that nobody has touched needs no file.
    if (!editor->edit.is_document || (!io->path[0] && request_goes_on(io->request) && !editor_scene_is_unsaved(editor))) return true;
    if (!io->path[0] && io->request == EDITOR_REQUEST_SAVE_ALL) return true;
    if (!io->path[0]) {
        io->waits_for_dialog = editor_dialog_open(editor, EDITOR_DIALOG_SCENE_SAVE);
        if (!io->waits_for_dialog) request_stop(editor);
        return false;
    }
    if (editor_scene_is_unsaved(editor) && disk_is_other(io)) {
        io->is_asking_disk = io->saves_after_disk = true;
        return false;
    }
    if (editor_scene_save(editor)) return true;
    request_stop(editor);
    return false;
}

void editor_scene_save_answer(EDITOR* editor, const char* path) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    io->waits_for_dialog = false;
    if (!path || !editor_scene_save_as(editor, path)) {
        request_stop(editor);
    } else if (request_goes_on(io->request)) {
        request_continue(editor);
    } else {
        request_stop(editor);
    }
}

static void request_update(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!io->request || io->is_asking || io->is_asking_disk || io->waits_for_dialog) return;
    if (io->request_wait) {
        --io->request_wait;
        engine_request_redraw();
        return;
    }
    if (request_only_opens(io->request)) {
        request_do(editor);
    } else if (request_loses(io->request)) {
        editor_edits_finish(editor);
        const b8 is_unsaved = io->request == EDITOR_REQUEST_SCENE_CLOSE ? editor_scene_is_unsaved(editor) : editor_is_unsaved(editor);
        if (is_unsaved && !editor->scene_tabs.items[editor->scene_tabs.shown].is_discarded) io->is_asking = true;
        else request_continue(editor);
    } else if (!editor->edit.is_document) {
        editor_materials_save(editor);
        request_stop(editor);
    } else if (io->request == EDITOR_REQUEST_PLAY && !io->path[0]) {
        if (editor_materials_save(editor)) request_continue(editor);  // no other scene can refer to one without a file, so the game wouldn't show it
    } else if (request_goes_on(io->request)) {
        if (save_or_ask(editor)) request_continue(editor);
    } else if (io->request == EDITOR_REQUEST_SAVE_AS) {
        io->waits_for_dialog = editor_dialog_open(editor, EDITOR_DIALOG_SCENE_SAVE);
        if (!io->waits_for_dialog) request_stop(editor);
    } else if (save_or_ask(editor)) {
        request_stop(editor);
    }
}
//END Requests

//START Files that others change
void editor_scene_file_changed(EDITOR* editor, u32 watch) {
    // Another tab looks at it when it is shown.
    for (u32 k = 0; k < editor_scene_tabs_count(editor); ++k) {
        EDITOR_SCENE_IO* io = editor_scene_tab_get(editor, k).io;
        for (u32 i = 0; i < io->file_count; ++i) if (io->files[i].watch == watch) io->files[i].is_changed = io->has_file_changes = true;
    }
}

static void bases_reload(EDITOR* editor) {
    const b8 is_unsaved = editor_scene_is_unsaved(editor);
    if (editor_scene_reload(editor, !is_unsaved)) {
        ui_toast(UI_TOAST_INFO, is_unsaved ? "A scene that this one refers to has changed. Your changes are on top of it now. What was done before can't be undone anymore."
                                           : "A scene that this one refers to has changed, and was loaded again.", 0.0f);
    }
}

static void file_changes_take(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    if (!io->has_file_changes || io->is_asking || io->is_asking_disk || io->waits_for_dialog || io->request) return;
    // Not under the hands of somebody.
    if (editor_gizmo_is_dragging(&editor->gizmo) || editor->edit.drag_box || editor->inspector_panel.text_edit_dirty) {
        engine_request_redraw();
        return;
    }
    io->has_file_changes = false;
    b8 is_own = false, is_base = false;
    for (u32 i = 0; i < io->file_count; ++i) {
        EDITOR_SCENE_FILE* file = &io->files[i];
        if (!file->is_changed) continue;
        file->is_changed = false;
        const u64 hash = file_hash(file->path);
        if (hash == file->hash) continue;  // only its time is another one
        file->hash = hash;
        if (!strings_equal(file->path, io->path)) is_base = true;
        else is_own = hash != io->hash;
    }
    if (is_own && !filesystem_exists(io->path)) {
        io->is_touched = true;
        io->hash = 0;
        ui_toast(UI_TOAST_WARNING, "The scene's file is gone. It is still open here: saving writes it again.", 10.0f);
        is_own = false;
    }
    if (is_own && editor_scene_is_unsaved(editor)) {
        // With "Keep Mine", what it refers to is still new.
        if (is_base) bases_reload(editor);
        io->is_asking_disk = true;
        return;
    }
    if (is_own) {
        if (editor_scene_reload(editor, true)) {
            ui_toast(UI_TOAST_INFO, "The scene was changed by another program, and was loaded again.", 0.0f);
        } else {
            io->hash = file_hash(io->path);
            io->is_touched = true;  // what is open isn't what is in the file
        }
    } else if (is_base) {
        bases_reload(editor);
    }
}
//END Files that others change

//START Questions
static void unsaved_build(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    b8 is_open = true;
    if (!ui_modal_begin_key("##unsaved", "Save the changes?", &is_open)) return;
    char text[VFS_PATH_MAX + 64];
    // Materials stay open when only the scene closes.
    const b8 only_closes = io->request == EDITOR_REQUEST_SCENE_CLOSE;
    const char* what = only_closes || !editor_materials_are_unsaved(editor) ? "'%s' has changes that aren't saved. Without saving they are lost."
                       : editor_scene_is_unsaved(editor)     ? "'%s' and its materials have changes that aren't saved. Without saving they are lost."
                                                             : "Materials have changes that aren't saved. Without saving they are lost.";
    snprintf(text, sizeof(text), what, editor_scene_name(editor));
    ui_paragraph(text);
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel");
    const b8 loses = ui_button("Don't Save");
    const b8 saves = ui_button(UI_ICON_SAVE " Save");
    ui_row_end();
    if ((cancels || loses || saves) && is_open) ui_popup_close();
    ui_modal_end();
    if (saves) {
        io->is_asking = false;
        if (save_or_ask(editor)) request_continue(editor);
    } else if (loses) {
        if (!only_closes) editor_materials_forget_changes(editor);
        editor->scene_tabs.items[editor->scene_tabs.shown].is_discarded = true;
        request_continue(editor);
    } else if (cancels || !is_open) {
        request_stop(editor);
    }
}

static void disk_build(EDITOR* editor) {
    EDITOR_SCENE_IO* io = &editor->scene_io;
    b8 is_open = true;
    if (!ui_modal_begin_key("##changed_on_disk", "The file was changed", &is_open)) return;
    char text[VFS_PATH_MAX + 128];
    snprintf(text, sizeof(text), "Another program changed '%s', and it also has changes here that aren't saved. Which ones should stay?", editor_scene_name(editor));
    ui_paragraph(text);
    editor_choices_begin();
    const b8 loads = ui_button("Load From Disk");
    const b8 keeps = ui_button(io->saves_after_disk ? "Save Mine" : "Keep Mine");
    ui_row_end();
    if ((loads || keeps) && is_open) ui_popup_close();
    ui_modal_end();
    if (!loads && !keeps && is_open) return;
    const b8 saves = io->saves_after_disk && keeps;
    io->is_asking_disk = io->saves_after_disk = false;
    if (loads) {
        request_stop(editor);
        editor_scene_reload(editor, true);
        return;
    }
    if (!keeps && io->request) {
        request_stop(editor);  // closed without an answer: nothing is saved or left
        return;
    }
    io->hash = file_hash(io->path);
    io->is_touched = true;
    if (!saves) return;
    if (!editor_scene_save(editor)) request_stop(editor);
    else if (request_goes_on(io->request)) request_continue(editor);
    else request_stop(editor);
}

void editor_scene_io_build(EDITOR* editor) {
    if (editor->is_embedded) return;
    request_update(editor);
    file_changes_take(editor);
    if (editor->scene_io.is_asking) unsaved_build(editor);
    else if (editor->scene_io.is_asking_disk) disk_build(editor);
}
//END Questions
#endif  // YUI_YWMAA
