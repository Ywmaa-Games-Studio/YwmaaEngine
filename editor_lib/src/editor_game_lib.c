#include "editor_game_lib.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yreflect.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <platform/platform_process.h>
#include <scene/scene_file.h>
#include <ui/ui_widgets.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

//START Messages
static void message_set(EDITOR_GAME_LIB* lib, E_EDITOR_GAME_LIB state, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(lib->message, sizeof(lib->message), format, arguments);
    va_end(arguments);
    lib->state = state;
}

static b8 problem_tell(EDITOR_GAME_LIB* lib) {
    PRINT_WARNING("%s", lib->message);
    ui_toast(UI_TOAST_WARNING, lib->message, 12.0f);
    return false;
}
//END Messages

//START Files
static void places_find(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    lib->place_count = 0;
    for (u32 i = 0; i < GAME_LIB_PLACES; ++i) {
        if (!game_lib_place_get(&editor->project, lib->name, i, lib->places[lib->place_count])) continue;
        lib->looks[lib->place_count] = (FILE_LOOK){0};
        lib->watches[lib->place_count] = file_watch_add(lib->places[lib->place_count]);
        ++lib->place_count;
    }
}

// The newest. -1: there is none.
static i32 place_choose(EDITOR_GAME_LIB* lib) {
    i32 chosen = -1;
    for (u32 i = 0; i < lib->place_count; ++i) {
        lib->looks[i] = file_look_get(lib->places[i]);
        if (lib->looks[i].exists && lib->looks[i].size && (chosen < 0 || lib->looks[i].modified > lib->looks[chosen].modified)) chosen = (i32)i;
    }
    return chosen;
}

static b8 places_are_new(const EDITOR_GAME_LIB* lib) {
    for (u32 i = 0; i < lib->place_count; ++i) if (!file_look_is_same(file_look_get(lib->places[i]), lib->looks[i])) return true;
    return false;
}

//END Files

//START Loading
b8 editor_game_lib_types_register(EDITOR* editor, SCENE_TREE* tree) {
    const EDITOR_GAME_LIB* lib = &editor->game_lib;
    return !lib->is_loaded || script_native_module_types_register(lib->script_runtime, lib->module_handle, tree->world);
}

u32 editor_game_lib_component_count(const EDITOR* editor) {
    const EDITOR_GAME_LIB* lib = &editor->game_lib;
    return lib->is_loaded ? script_native_module_component_count(lib->script_runtime, lib->module_handle) : 0U;
}

const SCRIPT_NATIVE_COMPONENT_INFO* editor_game_lib_component_get(const EDITOR* editor, u32 index) {
    const EDITOR_GAME_LIB* lib = &editor->game_lib;
    return lib->is_loaded ? script_native_module_component_get(lib->script_runtime, lib->module_handle, index) : 0;
}
//END Loading

//START What files say that nobody understood
typedef struct UNKNOWN {
    yname component, field;  // the field is YNAME_NONE for all of the component
    u64 table;               // what the type looked like, 0 if there was none
} UNKNOWN;

typedef struct UNKNOWNS {
    YWORLD* world;
    UNKNOWN* items;
    u32 count, capacity;
} UNKNOWNS;

static u64 hash_add(u64 hash, const void* data, u64 size) {
    for (u64 i = 0; i < size; ++i) hash = (hash ^ ((const u8*)data)[i]) * 0x100000001B3ULL;
    return hash;
}

static u64 table_hash(const YSTRUCT_DESC* desc, u64 hash);
static u64 property_hash(const YPROPERTY_DESC* property, u64 hash) {
    if (property->name) hash = hash_add(hash, property->name, strlen(property->name));
    hash = hash_add(hash, &property->type, sizeof(property->type));
    hash = hash_add(hash, &property->size, sizeof(property->size));
    for (u32 i = 0; i < property->value_count; ++i) hash = hash_add(hash, property->values[i].name, strlen(property->values[i].name));
    if (property->type == YPROPERTY_TYPE_STRUCT) hash = table_hash(property->structure, hash);
    if (property->type == YPROPERTY_TYPE_ARRAY || property->type == YPROPERTY_TYPE_LIST) hash = property_hash(property->element, hash);
    return hash;
}
static u64 table_hash(const YSTRUCT_DESC* desc, u64 hash) {
    for (u32 i = 0; i < desc->property_count; ++i) hash = property_hash(&desc->properties[i], hash);
    return hash;
}

static u64 type_hash(const YWORLD* world, COMPONENT_ID component) {
    const COMPONENT_DESC* desc = yworld_component_desc(world, component);
    if (!desc) return 0;
    return desc->properties ? table_hash(desc->properties, 0xCBF29CE484222325ULL) : 1;
}

static void unknown_add(const char* component, const char* field, void* user) {
    UNKNOWNS* unknowns = user;
    const UNKNOWN item = {yname_hash(component), field ? yname_hash(field) : YNAME_NONE, 0};
    for (u32 i = 0; i < unknowns->count; ++i) if (unknowns->items[i].component == item.component && unknowns->items[i].field == item.field) return;
    if (unknowns->count == unknowns->capacity) {
        const u32 capacity = unknowns->capacity ? unknowns->capacity * 2 : 32;
        unknowns->items = yreallocate(unknowns->items, sizeof(UNKNOWN) * unknowns->capacity, sizeof(UNKNOWN) * capacity, MEMORY_TAG_GAME);
        unknowns->capacity = capacity;
    }
    unknowns->items[unknowns->count] = item;
    unknowns->items[unknowns->count++].table = type_hash(unknowns->world, yworld_component_find(unknowns->world, item.component));
}

// Whether reading the files again would understand more.
static b8 unknowns_are_known(const UNKNOWNS* unknowns) {
    for (u32 i = 0; i < unknowns->count; ++i) {
        const UNKNOWN* item = &unknowns->items[i];
        const COMPONENT_ID component = yworld_component_find(unknowns->world, item->component);
        const COMPONENT_DESC* desc = yworld_component_desc(unknowns->world, component);
        if (!desc || type_hash(unknowns->world, component) == item->table) continue;
        if (item->field == YNAME_NONE || (desc->properties && ystruct_property_find(desc->properties, item->field))) return true;
        // Or under the name that it had before.
        for (u32 k = 0; desc->properties && k < desc->properties->property_count; ++k) {
            const char* old_name = desc->properties->properties[k].old_name;
            if (old_name && yname_hash(old_name) == item->field) return true;
        }
    }
    return false;
}
//END What files say that nobody understood

//START Values that the file doesn't say
static b8 has_handle(const YPROPERTY_DESC* property) {
    if (property->type == YPROPERTY_TYPE_ENTITY_HANDLE) return true;
    if (property->type == YPROPERTY_TYPE_ARRAY || property->type == YPROPERTY_TYPE_LIST) return has_handle(property->element);
    if (property->type != YPROPERTY_TYPE_STRUCT) return false;
    for (u32 i = 0; i < property->structure->property_count; ++i) if (has_handle(&property->structure->properties[i])) return true;
    return false;
}

// A file only has what is different from the default. If the new library has another default, everything that didn't say
// otherwise gets it, as if `text` had been opened with the new library. Undo stays.
static void defaults_take(EDITOR* editor, const char* text, u64 length) {
    SCENE_TREE* tree = editor->edit.tree;
    SCENE_TREE* fresh = scene_tree_create(0);
    if (!fresh) return;
    const ENTITY_HANDLE root = editor_game_lib_types_register(editor, fresh) ? scene_file_read(fresh, text, length, editor_scene_name(editor), ENTITY_HANDLE_INVALID) : ENTITY_HANDLE_INVALID;
    for (u32 i = tree->engine_component_count + 1; entity_handle_is_valid(root) && i <= yworld_component_count(tree->world); ++i) {
        const COMPONENT_ID component = (COMPONENT_ID)i;
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
        const COMPONENT_ID other = yworld_component_find(fresh->world, yname_hash(desc->name));
        if (other == COMPONENT_ID_INVALID || !desc->properties || yworld_component_is_detached(tree->world, component)) continue;
        YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {component}});
        while (yquery_next(&query)) {
            for (u32 row = 0; row < query.count; ++row) {
                const ENTITY_HANDLE entity = query.entities[row];
                const u64 key = scene_file_key_get(tree, editor->edit.root, entity);
                const ENTITY_HANDLE same = key ? scene_file_key_find(fresh, root, key) : ENTITY_HANDLE_INVALID;
                const void* now = entity_handle_is_valid(same) ? yworld_get(fresh->world, same, other) : 0;
                const void* before = yworld_get(tree->world, entity, component);
                for (u32 k = 0; now && before && k < desc->properties->property_count; ++k) {
                    const YPROPERTY_DESC* property = &desc->properties->properties[k];
                    if (has_handle(property) || yproperty_equals(property, yproperty_get(property, before), yproperty_get(property, now))) continue;
                    yworld_property_set(tree->world, entity, component, yname_hash(property->name), yproperty_get(property, now));
                }
            }
        }
    }
    scene_tree_destroy(fresh);
}
//END Values that the file doesn't say

//START Exchanging
static b8 texts_differ(const char* a, u64 a_length, const char* b, u64 b_length) {
    return a && b && (a_length != b_length || memcmp(a, b, a_length) != 0);
}

static void scene_exchange(EDITOR* editor, void* user) {
    (void)user;
    SCENE_TREE* tree = editor->edit.is_document ? editor->edit.tree : 0;
    if (tree) {
        YWORLD* world = tree->world;
        editor_edits_finish(editor);
        u64 length = 0, new_length = 0;
        char* text = editor_scene_text(editor, &length);
        UNKNOWNS unknowns = {.world = world};
        scene_file_unknown_visit(tree, ENTITY_HANDLE_INVALID, unknown_add, &unknowns);
        // Everything with functions of the old library goes while they are there.
        editor_preview_close(editor);
        b8 ok = script_native_world_detach_components(world, tree->engine_component_count);
        ok = ok && editor_game_lib_types_register(editor, tree);
        if (!ok || unknowns_are_known(&unknowns)) {
            // Some types can't change where they are, and what was unknown has to be read again.
            if (editor_scene_reload(editor, !editor_scene_is_unsaved(editor))) {
                ui_toast(UI_TOAST_INFO, "The scene was read again for the new library. What was done before can't be undone anymore.", 0.0f);
            } else {
                // The types that didn't work out stay without functions, so nothing calls the old library.
                PRINT_ERROR("The open scene couldn't get all types of the new game library. Save it, and open it again.");
            }
        }
        if (unknowns.items) yfree(unknowns.items);
        // A field that is gone takes its values along. The file still has them until it is saved.
        char* new_text = editor_scene_text(editor, &new_length);
        if (texts_differ(text, length, new_text, new_length)) {
            defaults_take(editor, text, length);
            yfree(new_text);
            new_text = editor_scene_text(editor, &new_length);
        }
        if (texts_differ(text, length, new_text, new_length) && !editor_scene_is_unsaved(editor)) {
            editor->scene_io.is_touched = true;
            ui_toast(UI_TOAST_WARNING, "Some values don't fit into the new library, see the console. The scene's file still has them until you save.", 12.0f);
        }
        if (text) yfree(text);
        if (new_text) yfree(new_text);
        ++editor->edit.undo_revision;
        panel_inspector_sync(&editor->edit, &editor->inspector_panel);
        editor->inspector_panel.color_open = false;
    }
}

// Called by script_native AFTER the replacement GAME_LIB is installed (or NULL on close)
// and BEFORE old_lib->unload() / game_lib_unload() runs.
static void editor_native_exchange(void* user_data, const GAME_LIB* new_lib, const GAME_LIB* old_lib) {
    (void)old_lib;
    EDITOR* editor = user_data;
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    lib->is_loaded = (new_lib != 0);
    editor_scene_tabs_each(editor, scene_exchange, 0);
    panel_help_project_changed(&editor->help);
    engine_request_redraw();
}

b8 editor_game_lib_reload(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (editor->is_embedded || !lib->place_count || !lib->script_runtime) return false;
    lib->has_changed = false;
    const char* rest = lib->is_loaded ? " The one that was loaded before stays in use." : "";
    const i32 place = place_choose(lib);
    if (place < 0 && editor->new_project.builds_first) {
        message_set(lib, EDITOR_GAME_LIB_MISSING, lib->can_build ? "The game library '%s' is built for the first time." : "The game library '%s' can't be built: there is no Zig on this computer. Get version 0.17 from ziglang.org.", lib->name);
        return lib->can_build ? false : problem_tell(lib);
    }
    if (place < 0) {
        message_set(lib, EDITOR_GAME_LIB_MISSING, "The game library '%s' isn't built yet. Its components can't be edited, but they stay in the files. Looked in zig-out/lib, zig-out/bin and bin.%s",
                    lib->name, rest);
        return problem_tell(lib);
    }

    const b8 is_again = lib->is_loaded;
    char problem[384] = {0};
    E_YSCRIPT_STATUS st = YSCRIPT_OK;
    if (!yscript_module_handle_is_valid(lib->module_handle)) {
        st = script_native_module_load_library(lib->script_runtime, lib->native_backend, &editor->project, lib->name, lib->places[place], &lib->module_handle, problem, sizeof(problem));
        if (st == YSCRIPT_OK) {
            editor_native_exchange(editor, script_native_module_game_lib(lib->script_runtime, lib->module_handle), 0);
        }
    } else {
        st = script_native_module_reload_library(lib->script_runtime, lib->module_handle, &editor->project, lib->name, lib->places[place], problem, sizeof(problem));
    }
    if (st != YSCRIPT_OK) {
        if (!problem[0]) snprintf(problem, sizeof(problem), "%s", yscript_status_name(st));
        message_set(lib, EDITOR_GAME_LIB_BROKEN, "The game library '%s' can't be used: %s.%s", lib->name, problem, rest);
        return problem_tell(lib);
    }

    const u32 count = editor_game_lib_component_count(editor);
    message_set(lib, EDITOR_GAME_LIB_LOADED, is_again ? "Loaded again" : "Loaded");
    PRINT_INFO("The game library '%s' was loaded%s.", lib->name, is_again ? " again" : "");
    if (is_again) {
        char text[128];
        snprintf(text, sizeof(text), "The game library was loaded again (%u component type%s).", count, count == 1 ? "" : "s");
        ui_toast(UI_TOAST_SUCCESS, text, 0.0f);
    }
    return true;
}
//END Exchanging

//START Building
static void build_line(const char* line, void* user) {
    EDITOR_GAME_LIB* lib = &((EDITOR*)user)->game_lib;
    if (!line[0]) return;
    if (strstr(line, "error: ")) {
        if (!lib->build_error[0]) snprintf(lib->build_error, sizeof(lib->build_error), "%s", line);
        PRINT_ERROR("[build] %s", line);
    } else if (strstr(line, "warning: ")) {
        PRINT_WARNING("[build] %s", line);
    } else {
        PRINT_INFO("[build] %s", line);
    }
    engine_request_redraw();
}

static void build_end(i32 code, void* user) {
    EDITOR* editor = user;
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    lib->process = 0;
    engine_request_redraw();
    if (code != 0) {
        char text[384];
        snprintf(text, sizeof(text), "Building failed%s %s", lib->build_error[0] ? ":" : ". The console says why.", lib->build_error);
        PRINT_ERROR("[build] It failed. The library that is loaded stays in use.");
        ui_toast(UI_TOAST_ERROR, text, 12.0f);
        return;
    }
    PRINT_INFO("[build] Done.");
    // Without waiting for the next look at the files.
    if (places_are_new(lib)) lib->has_changed = true;
    else ui_toast(UI_TOAST_INFO, "Nothing had to be built.", 0.0f);
}

static void zig_find(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    char path[VFS_PATH_MAX];
    lib->can_build = false;
    if (!project_path(&editor->project, "build.zig", path) || !filesystem_exists(path)) return;
#ifdef _WIN32
    const char* own = ".ywmaa/toolchain/zig.exe";
#else
    const char* own = ".ywmaa/toolchain/zig";
#endif
    lib->can_build = (editor_zig_load(&editor->project, path) && platform_process_find(path, lib->zig)) ||
                     (project_path(&editor->project, own, path) && platform_process_find(path, lib->zig)) || platform_process_find("zig", lib->zig);
}

void editor_game_lib_build(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (editor->is_embedded || !editor->has_project || lib->process) return;
    zig_find(editor);  // it can have been installed since
    if (!lib->can_build) {
        ui_toast(UI_TOAST_WARNING, editor_code_exists(&editor->project) ? "There is no Zig on this computer. Get version 0.17 from ziglang.org." : "The project has no code. It can be added in the pane Project.", 8.0f);
        return;
    }
    editor_engine_tell(&editor->project, editor->play.program);
    lib->build_error[0] = 0;
    PRINT_INFO("[build] %s build, in %s", lib->zig, editor->project.folder);
    const char* const arguments[] = {lib->zig, "build", 0};
    const PLATFORM_PROCESS_CONFIG config = {.arguments = arguments, .folder = editor->project.folder, .on_line = build_line, .on_end = build_end, .user = editor};
    if (platform_process_start(&config, &lib->process) != PLATFORM_ERROR_SUCCESS) ui_toast(UI_TOAST_ERROR, "Zig couldn't be started.", 0.0f);
}
//END Building

//START Lifecycle
void editor_game_lib_open(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (editor->is_embedded) return;
    snprintf(lib->name, sizeof(lib->name), "%s", editor->project.game_lib);
    zig_find(editor);
    if (!lib->name[0]) return;
    if (strpbrk(lib->name, "/\\")) {
        message_set(lib, EDITOR_GAME_LIB_BROKEN, "The game library '%s' has to be a name, without a folder.", lib->name);
        problem_tell(lib);
        return;
    }
    lib->script_runtime = yscript_runtime_create(0);
    if (lib->script_runtime) {
        const SCRIPT_NATIVE_CONFIG cfg = {.on_exchange = editor_native_exchange, .exchange_user_data = editor};
        if (script_native_backend_register(lib->script_runtime, &cfg, &lib->native_backend) != YSCRIPT_OK) {
            yscript_runtime_destroy(lib->script_runtime);
            lib->script_runtime = 0;
        }
    }
    game_lib_copies_clean(&editor->project, lib->name);
    places_find(editor);
    editor_game_lib_reload(editor);
}

void editor_game_lib_close(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    platform_process_stop(lib->process);
    if (lib->script_runtime) {
        if (yscript_module_handle_is_valid(lib->module_handle)) {
            (void)yscript_module_unload(lib->script_runtime, lib->module_handle);
            lib->module_handle = YSCRIPT_MODULE_HANDLE_INVALID;
        }
        yscript_runtime_destroy(lib->script_runtime);
        lib->script_runtime = 0;
    }
    for (u32 i = 0; i < lib->place_count; ++i) file_watch_remove(lib->watches[i]);
    *lib = (EDITOR_GAME_LIB){0};
}

void editor_game_lib_file_changed(EDITOR* editor, u32 watch) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    for (u32 i = 0; i < lib->place_count; ++i) if (lib->watches[i] == watch) lib->has_changed = true;
}

void editor_game_lib_update(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (editor->is_embedded || !editor->has_project) return;
    // The field in the Project pane is saved when it is left.
    if (!strings_equal(editor->project_saved.game_lib, lib->name)) {
        // A build is of the whole project and goes on: Ctrl+B right after typing the name comes before it is saved.
        const u32 process = lib->process;
        lib->process = 0;
        editor_game_lib_close(editor);
        editor_game_lib_open(editor);
        lib->process = process;
        return;
    }
    if (!lib->has_changed) return;
    // Not under the hands of somebody.
    if (editor_gizmo_is_dragging(&editor->gizmo) || editor->edit.drag_box || editor->inspector_panel.text_edit_dirty) {
        engine_request_redraw();
        return;
    }
    // Reported twice, after a build of our own.
    if (places_are_new(lib)) editor_game_lib_reload(editor);
    lib->has_changed = false;
}
//END Lifecycle
#endif  // YUI_YWMAA
