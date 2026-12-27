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
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#define process_number() ((u32)_getpid())
#else
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#define process_number() ((u32)getpid())
#endif
#ifdef __ELF__
#include <elf.h>
#endif

#if defined(_WIN32)
#define SYSTEM_NAME "windows"
#elif defined(__APPLE__)
#define SYSTEM_NAME "macos"
#else
#define SYSTEM_NAME "linux"
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
#define MACHINE_NAME "aarch64"
#else
#define MACHINE_NAME "x86_64"
#endif

#define COPIES_FOLDER ".ywmaa/cache/game_lib"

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
    static const char* const folders[EDITOR_GAME_LIB_PLACES] = {"zig-out/lib", "zig-out/bin", "bin/" MACHINE_NAME "-" SYSTEM_NAME, "bin"};
    lib->place_count = 0;
    for (u32 i = 0; i < EDITOR_GAME_LIB_PLACES; ++i) {
        char name[256];
        snprintf(name, sizeof(name), "%s/%s%s%s", folders[i], platform_dynamic_library_prefix(), lib->name, platform_dynamic_library_extension());
        // The prefix can have a folder in it.
        char* folder_here = strstr(name, "/./");
        if (folder_here) memmove(folder_here, folder_here + 2, strlen(folder_here + 2) + 1);
        if (!project_path(&editor->project, name, lib->places[lib->place_count])) continue;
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

// Why a file can't be a library for this program. 0: it can. The system doesn't check this, and a file that ends too early
// would end the whole editor.
static const char* file_problem(const u8* bytes, u64 size) {
#ifdef __ELF__
    if (size < sizeof(Elf64_Ehdr) || memcmp(bytes, ELFMAG, SELFMAG) != 0) return "it isn't a library";
    Elf64_Ehdr head;
    memcpy(&head, bytes, sizeof(head));
#if defined(__aarch64__)
    const u32 machine = EM_AARCH64;
#else
    const u32 machine = EM_X86_64;
#endif
    if (head.e_ident[EI_CLASS] != ELFCLASS64 || head.e_machine != machine) return "it was built for another kind of computer";
    if (head.e_type != ET_DYN) return "it isn't a dynamic library";
    if (head.e_phentsize != sizeof(Elf64_Phdr) || head.e_phoff > size || (u64)head.e_phnum * sizeof(Elf64_Phdr) > size - head.e_phoff) return "the file isn't complete";
    for (u32 i = 0; i < head.e_phnum; ++i) {
        Elf64_Phdr part;
        memcpy(&part, bytes + head.e_phoff + i * sizeof(part), sizeof(part));
        if (part.p_offset > size || part.p_filesz > size - part.p_offset) return "the file isn't complete";
    }
    if (head.e_shoff > size || (u64)head.e_shnum * head.e_shentsize > size - head.e_shoff) return "the file isn't complete";
#else
    if (size < 64) return "it isn't a library";
    (void)bytes;
#endif
    return 0;
}

typedef struct COPIES {
    char folder[VFS_PATH_MAX];
    const char* name;
} COPIES;

// Copies of an editor that crashed.
static void copy_clean(const char* name, b8 is_folder, void* user) {
    const COPIES* copies = user;
    const u64 length = strlen(copies->name);
    if (is_folder || strncmp(name, copies->name, length) != 0 || name[length] != '_') return;
    const u32 owner = (u32)strtoul(name + length + 1, 0, 10);
    if (!owner || owner == process_number()) return;
#if !defined(_WIN32) && !defined(YPLATFORM_WEB)
    if (kill((pid_t)owner, 0) == 0 || errno != ESRCH) return;
#endif
    // Windows doesn't let one go that is in use.
    char path[VFS_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/%s", copies->folder, name) < (int)sizeof(path)) filesystem_remove(path);
}
//END Files

//START Loading
typedef struct LOADED {
    DYNAMIC_LIBRARY library;
    GAME_LIB functions;
    char copy_path[VFS_PATH_MAX];
} LOADED;

static void unload(LOADED* loaded) {
    if (loaded->library.internal_data && !platform_dynamic_library_unload(&loaded->library)) PRINT_WARNING("The old game library couldn't be unloaded.");
    if (loaded->copy_path[0]) filesystem_remove(loaded->copy_path);
    *loaded = (LOADED){0};
}

// Tries the types in a world of its own first: there nothing can be lost.
static const char* types_problem(const GAME_LIB* functions) {
    SCENE_TREE* tree = scene_tree_create(0);
    if (!tree) return "there is no memory to try it";
    const u32 count = tree->engine_component_count;
    // A type that is registered again gets new texts.
    const char** names = yallocate_aligned(sizeof(char*) * (count + 1), 8, MEMORY_TAG_GAME);
    for (u32 i = 1; i <= count; ++i) names[i] = yworld_component_desc(tree->world, (COMPONENT_ID)i)->name;
    const char* problem = functions->types_register(tree->world) ? 0 : "it couldn't register its component types. The console may say why";
    for (u32 i = 1; i <= count && !problem; ++i) {
        if (yworld_component_desc(tree->world, (COMPONENT_ID)i)->name != names[i]) problem = "it has a component type with the name of one of the engine's";
    }
    yfree(names);
    scene_tree_destroy(tree);
    return problem;
}

static b8 load(EDITOR* editor, LOADED* out) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    *out = (LOADED){0};
    const char* rest = lib->is_loaded ? " The one that was loaded before stays in use." : "";
    const i32 place = place_choose(lib);
    if (place < 0) {
        message_set(lib, EDITOR_GAME_LIB_MISSING, "The game library '%s' isn't built yet. Its components can't be edited, but they stay in the files. Looked in zig-out/lib, zig-out/bin and bin.%s",
                    lib->name, rest);
        return problem_tell(lib);
    }
    u64 size = 0;
    u8* bytes = filesystem_read_file(lib->places[place], &size);
    const char* problem = bytes ? file_problem(bytes, size) : "it can't be read";
    char reason[384] = {0};
    if (!problem) {
        // Never the file itself: it couldn't be built again. A name that wasn't used, because the system knows libraries by it.
        char name[256];
        snprintf(name, sizeof(name), COPIES_FOLDER "/%s_%u_%u%s", lib->name, process_number(), ++lib->generation, platform_dynamic_library_extension());
        const b8 is_written = project_path(&editor->project, name, out->copy_path) && filesystem_create_parent_folders(out->copy_path) && filesystem_write_file(out->copy_path, bytes, size);
        if (!is_written) problem = "it can't be copied to " COPIES_FOLDER;
        else if (!platform_dynamic_library_open(out->copy_path, &out->library, reason, sizeof(reason))) problem = reason;
    }
    if (bytes) yfree(bytes);
    if (!problem) {
        char name[128];
        snprintf(name, sizeof(name), "%s_create", lib->name);
        // Room for members that a newer library knows.
        union {
            GAME_LIB functions;
            u8 room[1024];
        } made = {0};
        if (!platform_dynamic_library_load_function(name, &out->library)) {
            snprintf(reason, sizeof(reason), "it has no function '%s' (core/game_lib.h)", name);
            problem = reason;
        } else if (!((PFN_game_lib_create)(uintptr_t)out->library.functions[0].pfn)(&made.functions)) {
            problem = "it refused to start";
        } else if (made.functions.api_version < GAME_LIB_API_VERSION_OLDEST || made.functions.api_version > GAME_LIB_API_VERSION) {
            snprintf(reason, sizeof(reason), "it was built for version %u of the engine's interface, and this editor has %u. Build it again", made.functions.api_version, GAME_LIB_API_VERSION);
            problem = reason;
        } else if (!made.functions.types_register) {
            problem = "it has no types_register";
        } else {
            problem = types_problem(&made.functions);
        }
        out->functions = made.functions;
    }
    if (!problem) return true;
    message_set(lib, EDITOR_GAME_LIB_BROKEN, "The game library '%s' can't be used: %s.%s", lib->name, problem, rest);
    unload(out);
    return problem_tell(lib);
}

b8 editor_game_lib_types_register(EDITOR* editor, SCENE_TREE* tree) {
    const EDITOR_GAME_LIB* lib = &editor->game_lib;
    return !lib->is_loaded || lib->functions.types_register(tree->world);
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
    SCENE_TREE* tree = editor->scene_tree;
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
                const u64 key = scene_file_key_get(tree, editor->scene_root, entity);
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

// In the scene that is open. `loaded` can be empty: then the types only stay as data.
static void exchange(EDITOR* editor, LOADED* loaded) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    LOADED old = {lib->library, lib->functions, {0}};
    memcpy(old.copy_path, lib->copy_path, sizeof(old.copy_path));
    const b8 had_library = lib->is_loaded;
    lib->library = loaded->library;
    lib->functions = loaded->functions;
    memcpy(lib->copy_path, loaded->copy_path, sizeof(lib->copy_path));
    lib->is_loaded = loaded->library.internal_data != 0;

    SCENE_TREE* tree = editor->owns_scene ? editor->scene_tree : 0;
    if (tree) {
        YWORLD* world = tree->world;
        editor_edits_finish(editor);
        u64 length = 0, new_length = 0;
        char* text = editor_scene_text(editor, &length);
        UNKNOWNS unknowns = {.world = world};
        scene_file_unknown_visit(tree, ENTITY_HANDLE_INVALID, unknown_add, &unknowns);
        // Everything with functions of the old library goes while they are there.
        editor_preview_close(editor);
        b8 ok = true;
        for (u32 i = tree->engine_component_count + 1; i <= yworld_component_count(world); ++i) ok &= yworld_component_detach(world, (COMPONENT_ID)i);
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
        panel_inspector_on_undo(&editor->inspector_panel);
        editor->inspector_panel.color_open = false;
    }
    if (had_library && old.functions.unload) old.functions.unload();
    unload(&old);
    engine_request_redraw();
}

b8 editor_game_lib_reload(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (editor->is_embedded || !lib->place_count) return false;
    lib->has_changed = false;
    LOADED loaded;
    if (!load(editor, &loaded)) return false;
    const b8 is_again = lib->is_loaded;
    exchange(editor, &loaded);
    u32 count = 0;
    const SCENE_TREE* tree = editor->scene_tree;
    for (u32 i = tree ? tree->engine_component_count + 1 : 1; tree && i <= yworld_component_count(tree->world); ++i) count += !yworld_component_is_detached(tree->world, (COMPONENT_ID)i);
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
        ui_toast(UI_TOAST_WARNING, "There is no Zig, or the project has no build.zig.", 0.0f);
        return;
    }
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
    COPIES copies = {.name = lib->name};
    if (project_path(&editor->project, COPIES_FOLDER, copies.folder) && filesystem_exists(copies.folder)) filesystem_list(copies.folder, copy_clean, &copies);
    places_find(editor);
    editor_game_lib_reload(editor);
}

void editor_game_lib_close(EDITOR* editor) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    platform_process_stop(lib->process);
    if (lib->is_loaded) {
        LOADED none = {0};
        exchange(editor, &none);
    }
    for (u32 i = 0; i < lib->place_count; ++i) file_watch_remove(lib->watches[i]);
    const u32 generation = lib->generation;
    *lib = (EDITOR_GAME_LIB){.generation = generation};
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
        editor_game_lib_close(editor);
        editor_game_lib_open(editor);
        return;
    }
    if (!lib->has_changed) return;
    // Not under the hands of somebody.
    if (editor_gizmo_is_dragging(&editor->gizmo) || editor->inspector_panel.active_edit_box || editor->inspector_panel.text_edit_dirty) {
        engine_request_redraw();
        return;
    }
    // Reported twice, after a build of our own.
    if (places_are_new(lib)) editor_game_lib_reload(editor);
    lib->has_changed = false;
}
//END Lifecycle
#endif  // YUI_YWMAA
