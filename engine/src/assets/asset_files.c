#include "asset_files.h"

#include "assets/asset_cooked.h"
#include "assets/asset_import.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/uuid.h"
#include "core/ytext.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "memory/linear_allocator.h"
#include "platform/platform_trash.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define ROOT "res://"
#define TEXTURES_FOLDER "res://textures/"

//START Paths
static b8 reason_set(char* out_reason, const char* format, ...) {
    if (!out_reason) return false;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(out_reason, ASSET_FILES_REASON_MAX, format, arguments);
    va_end(arguments);
    return false;
}

static const char* name_of(const char* path) {
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

// Up to its last '/', which counts too.
static u64 folder_length(const char* path) {
    return (u64)(name_of(path) - path);
}

static b8 same_folder(const char* a, const char* b) {
    const u64 length = folder_length(a);
    return length == folder_length(b) && strncmp(a, b, length) == 0;
}

// Whether a path is this one, or inside of it.
static b8 is_in(const char* path, const char* folder) {
    const u64 length = strlen(folder);
    return strncmp(path, folder, length) == 0 && (!path[length] || path[length] == '/' || folder[length - 1] == '/');
}

static b8 is_in_any(const char* path, const char* const* paths, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        if (is_in(path, paths[i])) return true;
    }
    return false;
}

// Where something is after the moves. False if it stays, or if its new path is too long.
static b8 path_map(const ASSET_MOVE* moves, u32 count, const char* path, char* out_path) {
    for (u32 i = 0; i < count; ++i) {
        if (!is_in(path, moves[i].from)) continue;
        return snprintf(out_path, VFS_PATH_MAX, "%s%s", moves[i].to, path + strlen(moves[i].from)) < VFS_PATH_MAX;
    }
    return false;
}

static const char* text_keep(LINEAR_ALLOCATOR* arena, const char* text) {
    const u64 size = strlen(text) + 1;
    char* copy = linear_allocator_allocate_aligned(arena, size, 1);
    memcpy(copy, text, size);
    return copy;
}

static b8 is_folder(const char* path) {
    u64 size;
    i64 modified;
    return filesystem_exists(path) && !filesystem_file_info(path, &size, &modified);
}
//END Paths

//START What belongs to a model
typedef void (*PFN_source)(const char* path, void* user);

// The files that a cooked model was made of, besides itself.
static void sources_visit(const ASSET_INFO* model, PFN_source function, void* user) {
    COOKED_FILE file;
    if (model->type != ASSET_TYPE_MODEL || !model->cooked_path[0] || !asset_cooked_open(model->cooked_path, true, &file)) return;
    char import_path[VFS_PATH_MAX];
    if (!asset_import_path(model->path, import_path)) import_path[0] = 0;
    for (u32 i = 0; i < file.header->source_count; ++i) {
        const char* path = asset_cooked_text(&file, file.sources[i].path);
        if (file.sources[i].state != COOKED_SOURCE_MISSING && strcmp(path, model->path) != 0 && strcmp(path, import_path) != 0) function(path, user);
    }
    asset_cooked_close(&file);
}

typedef struct SEARCH {
    const char* path;
    b8 is_found;
} SEARCH;

static void source_search(const char* path, void* user) {
    SEARCH* search = user;
    search->is_found = search->is_found || strcmp(path, search->path) == 0;
}

static b8 has_other_model(ASSET_REGISTRY* registry, const char* path, const char* model) {
    const u32 count = asset_registry_count(registry);
    SEARCH search = {.path = path};
    for (u32 i = 0; i < count && !search.is_found; ++i) {
        ASSET_INFO info;
        if (asset_registry_at(registry, i, &info) && !info.key[0] && strcmp(info.path, model) != 0) sources_visit(&info, source_search, &search);
    }
    return search.is_found;
}

typedef struct COMPANIONS {
    ASSET_REGISTRY* registry;
    LINEAR_ALLOCATOR* arena;
    const char* model;
    const char** paths;  // darray
} COMPANIONS;

// Files that aren't assets themselves, such as fox.bin, are only there for the model.
static void companion_add(const char* path, void* user) {
    COMPANIONS* companions = user;
    if (asset_file_type(path) || !same_folder(path, companions->model) || !filesystem_exists(path)) return;
    for (u32 i = 0; i < darray_length(companions->paths); ++i) {
        if (strcmp(companions->paths[i], path) == 0) return;
    }
    if (has_other_model(companions->registry, path, companions->model)) return;
    const char* kept = text_keep(companions->arena, path);
    darray_push(companions->paths, kept);
}

// A darray of what goes along with a file, without its .import file.
static b8 script_graph_sidecar_path(const char* path, char out[VFS_PATH_MAX]) {
    const char* ext = ".yscript";
    const u64 len = strlen(path);
    const u64 elen = 8;
    if (len < elen) return false;
    for (u64 i = 0; i < elen; ++i) {
        char c = path[len - elen + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ext[i]) return false;
    }
    return snprintf(out, VFS_PATH_MAX, "%s.graph", path) < VFS_PATH_MAX;
}

static const char** companions_find(ASSET_REGISTRY* registry, LINEAR_ALLOCATOR* arena, const char* path) {
    COMPANIONS companions = {.registry = registry, .arena = arena, .model = path, .paths = darray_create(const char*)};
    const ASSET_FILE_TYPE* type = asset_file_type(path);
    if (!type || type->type != ASSET_TYPE_MODEL) return companions.paths;
    ASSET_INFO info;
    if (asset_registry_find(registry, path, "", &info)) sources_visit(&info, companion_add, &companions);
    // Also if it was never cooked.
    static const char* const extensions[] = {".bin", ".mtl"};
    for (u32 i = 0; i < 2; ++i) {
        char other[VFS_PATH_MAX];
        const char* dot = strrchr(name_of(path), '.');
        if (snprintf(other, sizeof(other), "%.*s%s", (int)(dot - path), path, extensions[i]) < (int)sizeof(other)) companion_add(other, &companions);
    }
    return companions.paths;
}
//END What belongs to a model

//START Checks
b8 asset_files_name_check(const char* name, char* out_reason) {
    const u64 length = strlen(name);
    if (!length) return reason_set(out_reason, "A name is needed.");
    if (length > 200) return reason_set(out_reason, "The name is too long.");
    if (name[0] == '.') return reason_set(out_reason, "Names that begin with a dot are hidden from the engine.");
    for (const char* c = name; *c; ++c) {
        if ((u8)*c < 32 || strchr("<>:\"/\\|?*", *c)) return reason_set(out_reason, "These can't be in a name: < > : \" / \\ | ? *");
    }
    if (name[length - 1] == '.' || name[length - 1] == ' ' || name[0] == ' ') return reason_set(out_reason, "A name can't begin or end with a space, or end with a dot.");
    // Windows has devices with these names, also with an extension.
    static const char* const devices[] = {"con", "prn", "aux", "nul", "com", "lpt"};
    char stem[8] = "";
    u64 stem_length = strcspn(name, ".");
    for (u64 i = 0; i < stem_length && i < sizeof(stem) - 1; ++i) stem[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    for (u32 i = 0; i < 6; ++i) {
        const b8 has_number = i >= 4;
        if (strncmp(stem, devices[i], 3) != 0 || stem_length != (has_number ? 4 : 3) || (has_number && (stem[3] < '1' || stem[3] > '9'))) continue;
        return reason_set(out_reason, "Windows has no files with the name '%s'.", name);
    }
    return true;
}

static b8 paths_check(const ASSET_MOVE* moves, u32 count, b8 is_copy, char* out_reason) {
    const char* done = is_copy ? "copied" : "moved";
    for (u32 i = 0; i < count; ++i) {
        const char *from = moves[i].from, *to = moves[i].to;
        char normal[VFS_PATH_MAX], folder[VFS_PATH_MAX], import_path[VFS_PATH_MAX];
        if ((!is_copy && strncmp(from, ROOT, sizeof(ROOT) - 1) != 0) || strncmp(to, ROOT, sizeof(ROOT) - 1) != 0) return reason_set(out_reason, "Only files of the project can be %s.", done);
        if (!name_of(from)[0]) return reason_set(out_reason, "The folder of the project itself can't be %s.", done);
        if (!vfs_path_normalize(to, normal, sizeof(normal)) || strcmp(normal, to) != 0) return reason_set(out_reason, "The path '%s' isn't possible.", to);
        if (strlen(to) + sizeof(ASSET_IMPORT_EXTENSION) > VFS_PATH_MAX) return reason_set(out_reason, "The path '%s' is too long.", to);
        if (!asset_files_name_check(name_of(to), out_reason)) return false;
        if (!filesystem_exists(from)) return reason_set(out_reason, "'%s' isn't there any more.", from);
        if (strcmp(from, to) == 0) return reason_set(out_reason, "'%s' is there already.", to);
        const b8 is_a_folder = is_folder(from);
        if (is_a_folder && is_in(to, from)) return reason_set(out_reason, "'%s' can't be %s into itself.", from, done);
        if (filesystem_exists(to)) return reason_set(out_reason, "'%s' exists already.", to);
        snprintf(folder, sizeof(folder), "%.*s", (int)folder_length(to), to);
        if (!filesystem_exists(folder)) return reason_set(out_reason, "There is no folder '%s'.", folder);
        if (!is_a_folder && asset_file_type(from) != asset_file_type(to)) return reason_set(out_reason, "'%s' has to keep the end of its name, which says what it is.", name_of(from));
        const ASSET_FILE_TYPE* type = is_a_folder ? 0 : asset_file_type(from);
        if (type && type->importer && asset_import_path(to, import_path) && filesystem_exists(import_path)) return reason_set(out_reason, "'%s' exists already.", import_path);
        for (u32 other = 0; other < i; ++other) {
            if (strcmp(moves[other].to, to) == 0) return reason_set(out_reason, "Two of them would have the name '%s'.", name_of(to));
        }
    }
    return true;
}

b8 asset_files_move_check(const ASSET_MOVE* moves, u32 count, char* out_reason) {
    return paths_check(moves, count, false, out_reason);
}
//END Checks

//START Moving
typedef struct MOVER {
    ASSET_REGISTRY* registry;
    LINEAR_ALLOCATOR arena;
    ASSET_MOVE* moves;  // darray: those that were asked for, without what is inside of others
    ASSET_MOVE* all;    // darray: with everything that goes along
} MOVER;

static void move_add(MOVER* mover, const char* from, const char* to) {
    const ASSET_MOVE move = {text_keep(&mover->arena, from), text_keep(&mover->arena, to)};
    darray_push(mover->all, move);
}

static void mover_create(MOVER* mover, ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count) {
    *mover = (MOVER){.registry = registry};
    linear_allocator_create_growable(16 * 1024, 16 * 1024, &mover->arena);
    mover->moves = darray_create(ASSET_MOVE);
    mover->all = darray_create(ASSET_MOVE);
    for (u32 i = 0; i < count; ++i) {
        b8 is_inside = false;
        for (u32 other = 0; other < count; ++other) {
            const b8 is_twice = other < i && strcmp(moves[i].from, moves[other].from) == 0;
            is_inside = is_inside || is_twice || (strcmp(moves[i].from, moves[other].from) != 0 && is_in(moves[i].from, moves[other].from));
        }
        if (is_inside) continue;
        darray_push(mover->moves, moves[i]);
        move_add(mover, moves[i].from, moves[i].to);
    }
    for (u32 i = 0, move_count = (u32)darray_length(mover->moves); i < move_count; ++i) {
        const ASSET_MOVE* move = &mover->moves[i];
        const ASSET_FILE_TYPE* type = is_folder(move->from) ? 0 : asset_file_type(move->from);
        char from[VFS_PATH_MAX], to[VFS_PATH_MAX];
        if (type && type->importer && asset_import_path(move->from, from) && asset_import_path(move->to, to) && filesystem_exists(from)) move_add(mover, from, to);
        if (script_graph_sidecar_path(move->from, from) && script_graph_sidecar_path(move->to, to) && filesystem_exists(from)) move_add(mover, from, to);
        // The model names them, so they keep their names.
        if (!type || same_folder(move->from, move->to)) continue;
        const char** companions = companions_find(registry, &mover->arena, move->from);
        for (u32 c = 0; c < darray_length(companions); ++c) {
            const b8 fits = snprintf(to, sizeof(to), "%.*s%s", (int)folder_length(move->to), move->to, name_of(companions[c])) < (int)sizeof(to);
            if (fits && !path_map(mover->all, (u32)darray_length(mover->all), companions[c], from) && !filesystem_exists(to)) move_add(mover, companions[c], to);
        }
        darray_destroy(companions);
    }
}

static void mover_destroy(MOVER* mover) {
    darray_destroy(mover->moves);
    darray_destroy(mover->all);
    linear_allocator_destroy(&mover->arena);
}

static void bytes_push(char** out, const char* bytes, u64 count) {
    for (u64 i = 0; i < count; ++i) darray_push(*out, bytes[i]);
}

// Puts the new paths into a text with ytext's form: texts in quotes that are a path which has moved. Returns whether there were any.
static b8 quoted_correct(const MOVER* mover, const char* bytes, u64 size, char** out) {
    const u32 count = (u32)darray_length(mover->moves);
    b8 is_changed = false;
    u64 written = 0;
    for (u64 i = 0; i < size; ++i) {
        if (bytes[i] == '#') {
            while (i < size && bytes[i] != '\n') ++i;
            continue;
        }
        if (bytes[i] != '"') continue;
        const u64 start = i + 1;
        for (++i; i < size && bytes[i] != '"' && bytes[i] != '\n'; ++i) i += bytes[i] == '\\';
        const u64 length = i < size ? i - start : 0;
        char path[VFS_PATH_MAX], to[VFS_PATH_MAX];
        if (length < sizeof(ROOT) - 1 || length >= sizeof(path) || strncmp(bytes + start, ROOT, sizeof(ROOT) - 1) != 0) continue;
        memcpy(path, bytes + start, length);
        path[length] = 0;
        // New names have nothing that would need a backslash.
        if (!path_map(mover->moves, count, path, to)) continue;
        bytes_push(out, bytes + written, start - written);
        bytes_push(out, to, strlen(to));
        written = i;
        is_changed = true;
    }
    if (is_changed) bytes_push(out, bytes + written, size - written);
    return is_changed;
}

static void text_correct(const MOVER* mover, const char* old_path, const ASSET_MOVE_EVENTS* events) {
    char path[VFS_PATH_MAX];
    if (!path_map(mover->all, (u32)darray_length(mover->all), old_path, path)) snprintf(path, sizeof(path), "%s", old_path);
    u64 size = 0;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    if (!bytes) return;
    char* corrected = darray_reserve(char, size + 256);
    if (ytext_is(bytes, size) && quoted_correct(mover, bytes, size, &corrected)) {
        YTEXT* text = ytext_parse(corrected, darray_length(corrected), path, false);
        if (text && filesystem_write_file(path, corrected, darray_length(corrected))) {
            if (events && events->corrected) events->corrected(path, events->user);
        } else {
            // It still finds the asset by its ID.
            PRINT_WARNING("The paths in '%s' couldn't be corrected.", path);
        }
        ytext_destroy(text);
    }
    darray_destroy(corrected);
    yfree(bytes);
}

typedef struct CONFIG_LIST {
    LINEAR_ALLOCATOR* arena;
    const char* folder;
    const char** paths;  // darray
} CONFIG_LIST;

static b8 has_end(const char* text, const char* end) {
    const u64 length = strlen(text), end_length = strlen(end);
    return length > end_length && strcmp(text + length - end_length, end) == 0;
}

static b8 config_entry(const FILESYSTEM_ENTRY* entry, void* user) {
    CONFIG_LIST* list = user;
    char path[VFS_PATH_MAX];
    if (entry->is_folder || !(has_end(entry->name, ".shadercfg") || has_end(entry->name, ".fontcfg"))) return true;
    if (snprintf(path, sizeof(path), "%s%s%s", list->folder, strcmp(list->folder, ROOT) == 0 ? "" : "/", entry->name) >= (int)sizeof(path)) return true;
    const char* kept = text_keep(list->arena, path);
    darray_push(list->paths, kept);
    return true;
}

// Lines such as "file=fonts/Mono.ttf" and "webgpu_stagefiles=shaders/a.wgsl,shaders/b.wgsl", from res:// on or from the folder of the file on.
static void config_correct(const MOVER* mover, const char* path, const ASSET_MOVE_EVENTS* events) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes) return;
    char old_path[VFS_PATH_MAX];
    // Where it was, if its folder was moved: what it names was beside it there.
    snprintf(old_path, sizeof(old_path), "%s", path);
    for (u32 i = 0; i < darray_length(mover->moves); ++i) {
        const ASSET_MOVE back = {mover->moves[i].to, mover->moves[i].from};
        if (path_map(&back, 1, path, old_path)) break;
    }
    char* corrected = darray_reserve(char, size + 256);
    u64 written = 0;
    b8 is_changed = false, is_comment = false, is_value = false;
    for (u64 i = 0; i < size;) {
        const char c = bytes[i];
        if (c == '\n') is_comment = is_value = false;
        if (c == '#') is_comment = true;
        const b8 is_start = !is_comment && is_value && c != ',' && (bytes[i - 1] == '=' || bytes[i - 1] == ',');
        if (c == '=') is_value = true;
        if (!is_start) {
            ++i;
            continue;
        }
        u64 end = i;
        while (end < size && !strchr(",\r\n", bytes[end])) ++end;
        char whole[VFS_PATH_MAX], beside[VFS_PATH_MAX], to[VFS_PATH_MAX];
        const int length = (int)(end - i);
        const b8 fits = snprintf(whole, sizeof(whole), ROOT "%.*s", length, bytes + i) < (int)sizeof(whole) &&
                        snprintf(beside, sizeof(beside), "%.*s%.*s", (int)folder_length(old_path), old_path, length, bytes + i) < (int)sizeof(beside);
        const u32 count = (u32)darray_length(mover->moves);
        b8 is_moved = fits && asset_file_type(whole) != 0;
        // What is still beside it with the same name went along with it.
        if (is_moved && !path_map(mover->moves, count, whole, to)) {
            is_moved = path_map(mover->moves, count, beside, to) && !(same_folder(to, path) && strcmp(name_of(to), name_of(beside)) == 0);
        }
        if (is_moved) {
            bytes_push(&corrected, bytes + written, i - written);
            bytes_push(&corrected, to + sizeof(ROOT) - 1, strlen(to) - sizeof(ROOT) + 1);
            written = end;
            is_changed = true;
        }
        i = end;
    }
    if (is_changed) {
        bytes_push(&corrected, bytes + written, size - written);
        if (!filesystem_write_file(path, corrected, darray_length(corrected))) {
            PRINT_WARNING("The paths in '%s' couldn't be corrected.", path);
        } else if (events && events->corrected) {
            events->corrected(path, events->user);
        }
    }
    darray_destroy(corrected);
    yfree(bytes);
}

// Shaders and fonts are named by their paths alone in files that are no assets.
static b8 has_config_users(const MOVER* mover) {
    for (u32 i = 0; i < darray_length(mover->moves); ++i) {
        const ASSET_FILE_TYPE* type = asset_file_type(mover->moves[i].to);
        if (is_folder(mover->moves[i].to) || (type && (type->type == ASSET_TYPE_SHADER || type->type == ASSET_TYPE_FONT))) return true;
    }
    return false;
}

static void users_correct(MOVER* mover, const ASSET_MOVE_EVENTS* events) {
    const u32 count = asset_registry_count(mover->registry);
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(mover->registry, i, &info) || info.key[0] || strncmp(info.path, ROOT, sizeof(ROOT) - 1) != 0) continue;
        char import_path[VFS_PATH_MAX];
        const ASSET_FILE_TYPE* type = asset_file_type(info.path);
        if (type && !type->importer) {
            text_correct(mover, info.path, events);
        } else if (info.type == ASSET_TYPE_MODEL && asset_import_path(info.path, import_path)) {
            // It can name materials that are used in place of its own.
            text_correct(mover, import_path, events);
        }
    }
    if (!has_config_users(mover)) return;
    CONFIG_LIST list = {.arena = &mover->arena, .paths = darray_create(const char*)};
    const u32 folder_count = asset_registry_folder_count(mover->registry);
    for (u32 i = 0; i < folder_count; ++i) {
        const char* folder = asset_registry_folder_at(mover->registry, i);
        char path[VFS_PATH_MAX];
        if (!folder || strncmp(folder, ROOT, sizeof(ROOT) - 1) != 0) continue;
        list.folder = path_map(mover->moves, (u32)darray_length(mover->moves), folder, path) ? path : folder;
        filesystem_visit(list.folder, config_entry, &list);
    }
    for (u32 i = 0; i < darray_length(list.paths); ++i) config_correct(mover, list.paths[i], events);
    darray_destroy(list.paths);
}

b8 asset_files_move(ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count, const ASSET_MOVE_EVENTS* events, char* out_reason) {
    if (!asset_files_move_check(moves, count, out_reason)) return false;
    MOVER mover;
    mover_create(&mover, registry, moves, count);
    const u32 all = (u32)darray_length(mover.all);
    u32 done = 0;
    while (done < all && filesystem_rename(mover.all[done].from, mover.all[done].to)) ++done;
    const b8 result = done == all;
    if (!result) {
        reason_set(out_reason, "'%s' can't be moved. Another program may use it, or it can't be written there.", mover.all[done].from);
        while (done-- > 0) {
            if (!filesystem_rename(mover.all[done].to, mover.all[done].from)) PRINT_ERROR("'%s' couldn't be moved back to '%s'.", mover.all[done].to, mover.all[done].from);
        }
    } else {
        for (u32 i = 0; events && events->moved && i < darray_length(mover.moves); ++i) events->moved(mover.moves[i].from, mover.moves[i].to, events->user);
        users_correct(&mover, events);
        asset_registry_scan(registry, true, 0);
    }
    mover_destroy(&mover);
    return result;
}

typedef struct BREAKS {
    const MOVER* mover;
    b8 is_copy;  // everything is also where it was
    const char* model;
    PFN_asset_files_use function;
    void* user;
    u32 count;
} BREAKS;

// Where a model at another place looks for a file that it names by the way from it.
static b8 way_follow(const char* model, const char* path, const char* new_model, char* out_path) {
    u64 same = 0;
    const u64 model_folder = folder_length(model);
    for (u64 i = 0; i < model_folder && path[i] == model[i]; ++i) {
        if (path[i] == '/') same = i + 1;
    }
    char joined[VFS_PATH_MAX];
    u64 length = (u64)snprintf(joined, sizeof(joined), "%.*s", (int)folder_length(new_model), new_model);
    for (u64 i = same; i < model_folder && length + 3 < sizeof(joined); ++i) {
        if (model[i] == '/') length += (u64)snprintf(joined + length, sizeof(joined) - length, "../");
    }
    if (snprintf(joined + length, sizeof(joined) - length, "%s", path + same) >= (int)(sizeof(joined) - length)) return false;
    return vfs_path_normalize(joined, out_path, VFS_PATH_MAX);
}

static void break_look(const char* path, void* user) {
    BREAKS* breaks = user;
    const u32 count = (u32)darray_length(breaks->mover->all);
    char new_path[VFS_PATH_MAX], new_model[VFS_PATH_MAX], wanted[VFS_PATH_MAX];
    const b8 is_moved = path_map(breaks->mover->all, count, path, new_path);
    const b8 is_model_moved = path_map(breaks->mover->all, count, breaks->model, new_model);
    if (!is_moved && !is_model_moved) return;
    if (breaks->is_copy && !is_model_moved) return;
    if (!is_moved) snprintf(new_path, sizeof(new_path), "%s", path);
    if (!is_model_moved) snprintf(new_model, sizeof(new_model), "%s", breaks->model);
    const b8 is_way = way_follow(breaks->model, path, new_model, wanted);
    if (is_way && (strcmp(wanted, new_path) == 0 || (breaks->is_copy && filesystem_exists(wanted)))) return;
    // Pictures are also looked for there, by their names without the extension.
    const char *name = name_of(path), *new_name = name_of(new_path);
    const u64 stem = strcspn(name, ".");
    if (strncmp(new_path, TEXTURES_FOLDER, folder_length(new_path)) == 0 && folder_length(new_path) == sizeof(TEXTURES_FOLDER) - 1 && strncmp(name, new_name, stem) == 0 &&
        stem == strcspn(new_name, ".")) return;
    ++breaks->count;
    if (breaks->function) breaks->function(breaks->model, path, breaks->user);
}

static u32 breaks_find(ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count, b8 is_copy, PFN_asset_files_use function, void* user) {
    MOVER mover;
    mover_create(&mover, registry, moves, count);
    BREAKS breaks = {.mover = &mover, .is_copy = is_copy, .function = function, .user = user};
    const u32 asset_count = asset_registry_count(registry);
    for (u32 i = 0; i < asset_count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(registry, i, &info) || info.key[0]) continue;
        breaks.model = info.path;
        sources_visit(&info, break_look, &breaks);
    }
    mover_destroy(&mover);
    return breaks.count;
}

u32 asset_files_move_breaks(ASSET_REGISTRY* registry, const ASSET_MOVE* moves, u32 count, PFN_asset_files_use function, void* user) {
    return breaks_find(registry, moves, count, false, function, user);
}

u32 asset_files_copy_breaks(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, PFN_asset_files_use function, void* user) {
    return breaks_find(registry, copies, count, true, function, user);
}
//END Moving

//START Deleting
typedef struct USERS {
    const char* const* paths;
    u32 path_count;
    const char* user_path;
    PFN_asset_files_use function;
    void* user;
    b8 is_found;
} USERS;

static void user_look(const char* path, void* user) {
    USERS* users = user;
    if (users->is_found || !is_in_any(path, users->paths, users->path_count)) return;
    users->is_found = true;
    if (users->function) users->function(users->user_path, path, users->user);
}

u32 asset_files_users(ASSET_REGISTRY* registry, const char* const* paths, u32 count, PFN_asset_files_use function, void* user) {
    u32 user_count = 0;
    const u32 asset_count = asset_registry_count(registry);
    for (u32 i = 0; i < asset_count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(registry, i, &info) || info.key[0] || is_in_any(info.path, paths, count)) continue;
        USERS users = {.paths = paths, .path_count = count, .user_path = info.path, .function = function, .user = user};
        for (u32 d = 0; d < info.dependency_count; ++d) {
            ASSET_INFO needed;
            if (asset_registry_get(registry, info.dependencies[d], &needed)) user_look(needed.path, &users);
        }
        sources_visit(&info, user_look, &users);
        user_count += users.is_found;
    }
    return user_count;
}

typedef struct FOLDER_CONTENT {
    LINEAR_ALLOCATOR* arena;
    const char* folder;
    const char** folders;  // darray
    const char** files;    // darray
} FOLDER_CONTENT;

static b8 content_entry(const FILESYSTEM_ENTRY* entry, void* user) {
    FOLDER_CONTENT* content = user;
    char path[VFS_PATH_MAX];
    if (snprintf(path, sizeof(path), "%s/%s", content->folder, entry->name) >= (int)sizeof(path)) return true;
    const char* kept = text_keep(content->arena, path);
    if (entry->is_folder) {
        darray_push(content->folders, kept);
    } else {
        darray_push(content->files, kept);
    }
    return true;
}

static b8 folder_delete(LINEAR_ALLOCATOR* arena, const char* path) {
    FOLDER_CONTENT content = {.arena = arena, .folder = path, .folders = darray_create(const char*), .files = darray_create(const char*)};
    b8 result = filesystem_visit(path, content_entry, &content);
    for (u32 i = 0; result && i < darray_length(content.files); ++i) result = filesystem_remove(content.files[i]);
    for (u32 i = 0; result && i < darray_length(content.folders); ++i) result = folder_delete(arena, content.folders[i]);
    darray_destroy(content.files);
    darray_destroy(content.folders);
    return result && filesystem_remove(path);
}

static b8 path_delete(LINEAR_ALLOCATOR* arena, const char* path, b8 to_trash) {
    if (to_trash) return platform_trash(path);
    // A link to a folder is only the link: a file of its own for the system.
    return filesystem_remove(path) || (is_folder(path) && folder_delete(arena, path));
}

b8 asset_files_remove(ASSET_REGISTRY* registry, const char* const* paths, u32 count, b8 to_trash, char* out_reason) {
    for (u32 i = 0; i < count; ++i) {
        if (strncmp(paths[i], ROOT, sizeof(ROOT) - 1) != 0 || !paths[i][sizeof(ROOT) - 1]) return reason_set(out_reason, "'%s' can't be deleted.", paths[i]);
    }
    LINEAR_ALLOCATOR arena;
    linear_allocator_create_growable(16 * 1024, 16 * 1024, &arena);
    const char** all = darray_create(const char*);
    for (u32 i = 0; i < count; ++i) {
        b8 is_inside = false;
        for (u32 other = 0; other < count; ++other) is_inside = is_inside || (strcmp(paths[i], paths[other]) != 0 && is_in(paths[i], paths[other]));
        if (is_inside) continue;
        darray_push(all, paths[i]);
        const ASSET_FILE_TYPE* type = is_folder(paths[i]) ? 0 : asset_file_type(paths[i]);
        char import_path[VFS_PATH_MAX];
        if (script_graph_sidecar_path(paths[i], import_path) && filesystem_exists(import_path)) {
            const char* kept = text_keep(&arena, import_path);
            darray_push(all, kept);
        }
        if (!type || !type->importer || !asset_import_path(paths[i], import_path)) continue;
        if (filesystem_exists(import_path)) {
            const char* kept = text_keep(&arena, import_path);
            darray_push(all, kept);
        }
        const char** companions = companions_find(registry, &arena, paths[i]);
        for (u32 c = 0; c < darray_length(companions); ++c) darray_push(all, companions[c]);
        darray_destroy(companions);
    }
    b8 result = true;
    for (u32 i = 0; result && i < darray_length(all); ++i) {
        // It may have gone along with another one.
        if (!filesystem_exists(all[i])) continue;
        result = path_delete(&arena, all[i], to_trash);
        if (!result) reason_set(out_reason, to_trash ? "'%s' can't be moved into the trash." : "'%s' can't be deleted.", all[i]);
    }
    darray_destroy(all);
    linear_allocator_destroy(&arena);
    asset_registry_scan(registry, true, 0);
    return result;
}
//END Deleting

//START Copying
static b8 file_copy(const char* from, const char* to) {
    u64 size = 0;
    void* bytes = filesystem_read_file(from, &size);
    const b8 result = bytes && filesystem_write_file(to, bytes, size);
    if (bytes) yfree(bytes);
    return result;
}

// Adds the copied files to `out_files`, a darray.
static b8 path_copy(LINEAR_ALLOCATOR* arena, const char* from, const char* to, const char*** out_files) {
    if (!is_folder(from)) {
        const char* kept = text_keep(arena, to);
        darray_push(*out_files, kept);
        return file_copy(from, to);
    }
    FOLDER_CONTENT content = {.arena = arena, .folder = from, .folders = darray_create(const char*), .files = darray_create(const char*)};
    b8 result = filesystem_visit(from, content_entry, &content) && filesystem_folder_create(to);
    for (u32 kind = 0; kind < 2; ++kind) {
        const char** entries = kind ? content.folders : content.files;
        for (u32 i = 0; result && i < darray_length(entries); ++i) {
            char inner[VFS_PATH_MAX];
            result = snprintf(inner, sizeof(inner), "%s/%s", to, name_of(entries[i])) < (int)sizeof(inner) && path_copy(arena, entries[i], inner, out_files);
        }
    }
    darray_destroy(content.files);
    darray_destroy(content.folders);
    return result;
}

static b8 files_are_same(const char* a, const char* b) {
    u64 size_a = 0, size_b = 0;
    if (!filesystem_exists(a) || !filesystem_exists(b)) return false;
    void* bytes_a = filesystem_read_file(a, &size_a);
    void* bytes_b = filesystem_read_file(b, &size_b);
    const b8 result = bytes_a && bytes_b && size_a == size_b && memcmp(bytes_a, bytes_b, size_a) == 0;
    if (bytes_a) yfree(bytes_a);
    if (bytes_b) yfree(bytes_b);
    return result;
}

//START Licenses
#define LICENSE_END "_license.txt"

typedef struct LICENSES {
    MOVER* mover;
    ASSET_MOVE move;  // the file that is copied
} LICENSES;

// "fox_license.txt" is for fox.glb, fox 2.glb and fox_fur.png, but not for foxes.glb.
static b8 license_is_for(const char* license, const char* name) {
    const u64 length = strlen(license) - (sizeof(LICENSE_END) - 1);
    const u8 next = strlen(name) > length ? (u8)name[length] : 'x';
    const b8 is_word = (next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z') || (next >= '0' && next <= '9') || next >= 128;
    return strncmp(name, license, length) == 0 && !is_word;
}

static b8 license_entry(const FILESYSTEM_ENTRY* entry, void* user) {
    LICENSES* licenses = user;
    const ASSET_MOVE* move = &licenses->move;
    if (entry->is_folder || !has_end(entry->name, LICENSE_END) || !license_is_for(entry->name, name_of(move->from))) return true;
    if (same_folder(move->from, move->to) && license_is_for(entry->name, name_of(move->to))) return true;
    char from[VFS_PATH_MAX], to[VFS_PATH_MAX], known[VFS_PATH_MAX];
    if (snprintf(from, sizeof(from), "%.*s%s", (int)folder_length(move->from), move->from, entry->name) >= (int)sizeof(from)) return true;
    MOVER* mover = licenses->mover;
    if (path_map(mover->all, (u32)darray_length(mover->all), from, known)) return true;
    const char* name = name_of(move->to);
    for (u32 way = license_is_for(entry->name, name) ? 0 : 1; way < 2; ++way) {
        // With the name of the copy if that is another one, or if the license of something else is there.
        const int length = way ? (int)strcspn(name, ".") : 0;
        const int written = snprintf(to, sizeof(to), "%.*s%.*s%s", (int)folder_length(move->to), move->to, length, name, way ? LICENSE_END : entry->name);
        if (written >= (int)sizeof(to)) return true;
        if (files_are_same(from, to)) return true;
        if (filesystem_exists(to)) continue;
        for (u32 i = 0; i < darray_length(mover->all); ++i) if (strcmp(mover->all[i].to, to) == 0) return true;
        move_add(mover, from, to);
        return true;
    }
    PRINT_WARNING("The license '%s' didn't come along, as there is another one at '%s'.", from, to);
    return true;
}

static void licenses_add(MOVER* mover) {
    for (u32 i = 0, count = (u32)darray_length(mover->moves); i < count; ++i) {
        LICENSES licenses = {mover, mover->moves[i]};
        if (is_folder(licenses.move.from)) continue;  // it has them in it
        char folder[VFS_PATH_MAX];
        snprintf(folder, sizeof(folder), "%.*s", (int)folder_length(licenses.move.from), licenses.move.from);
        // Without the last '/', except in "engine://".
        const u64 length = strlen(folder);
        if (length > 1 && folder[length - 2] != '/') folder[length - 1] = 0;
        filesystem_visit(folder, license_entry, &licenses);
    }
}
//END Licenses

//START Copies that refer to copies
// The text in quotes from `at` on, if there is one before `end`.
static b8 quotes_find(const char* bytes, u64 at, u64 end, u64* out_start, u64* out_length) {
    while (at < end && bytes[at] != '"') ++at;
    const u64 start = ++at;
    while (at < end && bytes[at] != '"') ++at;
    *out_start = start;
    *out_length = at - start;
    return at < end;
}

// Gives the entry of an asset in [ext_resource], such as { id = "...", path = "..." }, another ID and path.
static b8 reference_write(char** bytes, u64* size, ASSET_ID old_id, ASSET_ID new_id, const char* new_path) {
    char old_text[UUID_TEXT_SIZE], new_text[UUID_TEXT_SIZE];
    asset_id_to_string(old_id, old_text);
    asset_id_to_string(new_id, new_text);
    const u64 id_length = strlen(old_text);
    b8 is_changed = false;
    for (u64 i = 1; i + id_length < *size; ++i) {
        char* text = *bytes;
        if (text[i - 1] != '"' || text[i + id_length] != '"' || strncmp(text + i, old_text, id_length) != 0) continue;
        u64 start = i, end = i;
        while (start > 0 && text[start] != '{' && text[start] != '\n') --start;
        while (end < *size && text[end] != '}' && text[end] != '\n') ++end;
        if (text[start] != '{' || end == *size || text[end] != '}') continue;  // one of the file's own IDs
        memcpy(text + i, new_text, id_length);
        is_changed = true;
        for (u64 k = start + 1; k + 4 < end; ++k) {
            if (strncmp(text + k, "path", 4) != 0 || !strchr(" {,", text[k - 1])) continue;
            u64 at, length;
            if (!quotes_find(text, k, end, &at, &length)) break;
            const u64 new_length = strlen(new_path);
            char* longer = yallocate(*size + new_length, MEMORY_TAG_STRING);
            memcpy(longer, text, at);
            memcpy(longer + at, new_path, new_length);
            memcpy(longer + at + new_length, text + at + length, *size - at - length);
            *size += new_length - length;
            yfree(text);
            *bytes = longer;
            break;
        }
    }
    return is_changed;
}

// Everything that was copied, and has a dependency with a copy, gets that one.
static b8 references_link(const MOVER* mover, const ASSET_MOVE* links, u32 link_count) {
    ASSET_REGISTRY* registry = mover->registry;
    const u32 all = (u32)darray_length(mover->all), count = asset_registry_count(registry);
    b8 result = true;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        char path[VFS_PATH_MAX], file[VFS_PATH_MAX];
        if (!asset_registry_at(registry, i, &info) || info.key[0] || !info.dependency_count || !path_map(mover->all, all, info.path, path)) continue;
        const ASSET_FILE_TYPE* type = asset_file_type(info.path);
        if (!type) continue;
        if (!type->importer) snprintf(file, sizeof(file), "%s", path);
        else if (!asset_import_path(path, file)) continue;
        u64 size = 0;
        char* bytes = filesystem_exists(file) ? filesystem_read_file(file, &size) : 0;
        b8 is_changed = false;
        for (u32 d = 0; bytes && ytext_is(bytes, size) && d < info.dependency_count; ++d) {
            ASSET_INFO needed, copied;
            char to[VFS_PATH_MAX];
            if (!asset_registry_get(registry, info.dependencies[d], &needed)) continue;
            if (!path_map(mover->all, all, needed.path, to) && !path_map(links, link_count, needed.path, to)) continue;
            if (asset_registry_find(registry, to, needed.key, &copied)) is_changed |= reference_write(&bytes, &size, needed.id, copied.id, to);
        }
        if (is_changed && !filesystem_write_file(file, bytes, size)) result = false;
        if (bytes) yfree(bytes);
    }
    return result;
}

typedef struct NEEDS {
    ASSET_REGISTRY* registry;
    LINEAR_ALLOCATOR arena;
    ASSET_MOVE* files;  // darray: what is copied, and then what it needs
    const char* user_path;
    const char* user_to;
    u32 count;
    PFN_asset_copy_need function;
    void* user;
} NEEDS;

static void need_add(NEEDS* needs, const char* path, b8 is_by_place) {
    char to[VFS_PATH_MAX], way[VFS_PATH_MAX];
    const char* start = strstr(path, "://");
    if (!start || strncmp(path, ROOT, sizeof(ROOT) - 1) == 0 || !asset_file_type(path) || !filesystem_exists(path)) return;
    if (path_map(needs->files, (u32)darray_length(needs->files), path, to)) return;
    if (snprintf(to, sizeof(to), ROOT "%s", start + 3) >= (int)sizeof(to)) return;
    // Those in res://textures are found from everywhere.
    if (is_by_place && strncmp(to, TEXTURES_FOLDER, sizeof(TEXTURES_FOLDER) - 1) != 0 && way_follow(needs->user_path, path, needs->user_to, way) && strncmp(way, ROOT, sizeof(ROOT) - 1) == 0) memcpy(to, way, sizeof(to));
    const b8 is_there = files_are_same(path, to);
    if (!is_there && is_by_place && filesystem_exists(to)) return;  // the model finds that one
    const u64 stem = strlen(to) - strlen(strrchr(name_of(to), '.'));
    char place[VFS_PATH_MAX];
    snprintf(place, sizeof(place), "%s", to);
    for (u32 number = 2; !is_there && filesystem_exists(place) && number < 1000; ++number) {
        if (snprintf(place, sizeof(place), "%.*s %u%s", (int)stem, to, number, to + stem) >= (int)sizeof(place)) return;
        if (files_are_same(path, place)) break;
    }
    const ASSET_MOVE file = {text_keep(&needs->arena, path), text_keep(&needs->arena, place)};
    darray_push(needs->files, file);
    ++needs->count;
    const ASSET_COPY_NEED need = {needs->user_path, file.from, file.to, filesystem_exists(file.to)};
    if (needs->function) needs->function(&need, needs->user);
}

static void source_need(const char* path, void* user) {
    need_add(user, path, true);
}

static void needs_look(NEEDS* needs, const ASSET_INFO* info, const char* to) {
    needs->user_path = info->path;
    needs->user_to = to;
    for (u32 d = 0; d < info->dependency_count; ++d) {
        ASSET_INFO needed;
        if (asset_registry_get(needs->registry, info->dependencies[d], &needed)) need_add(needs, needed.path, false);
    }
    sources_visit(info, source_need, needs);
}

u32 asset_files_copy_needs(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, PFN_asset_copy_need function, void* user) {
    NEEDS needs = {.registry = registry, .files = darray_create(ASSET_MOVE), .function = function, .user = user};
    linear_allocator_create_growable(16 * 1024, 16 * 1024, &needs.arena);
    for (u32 i = 0; i < count; ++i) darray_push(needs.files, copies[i]);
    ASSET_INFO info;
    char to[VFS_PATH_MAX];
    for (u32 i = 0, asset_count = asset_registry_count(registry); i < asset_count; ++i) {
        if (asset_registry_at(registry, i, &info) && !info.key[0] && path_map(copies, count, info.path, to)) needs_look(&needs, &info, to);
    }
    for (u32 i = count; i < darray_length(needs.files); ++i) {
        const ASSET_MOVE file = needs.files[i];
        if (asset_registry_find(registry, file.from, "", &info)) needs_look(&needs, &info, file.to);
    }
    darray_destroy(needs.files);
    linear_allocator_destroy(&needs.arena);
    return needs.count;
}
//END Copies that refer to copies

static b8 files_copy(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, b8 is_linked, const ASSET_MOVE* links, u32 link_count, char* out_reason) {
    if (!paths_check(copies, count, true, out_reason)) return false;
    MOVER mover;
    mover_create(&mover, registry, copies, count);
    licenses_add(&mover);
    const char** files = darray_create(const char*);
    const u32 all = (u32)darray_length(mover.all);
    b8 result = true;
    u32 done = 0;
    for (; result && done < all; ++done) {
        result = path_copy(&mover.arena, mover.all[done].from, mover.all[done].to, &files);
        if (!result) reason_set(out_reason, "'%s' can't be copied. Perhaps it can't be written there, or there is no room.", mover.all[done].from);
    }
    for (u32 i = 0; result && i < darray_length(files); ++i) {
        const ASSET_FILE_TYPE* type = asset_file_type(files[i]);
        char import_path[VFS_PATH_MAX];
        // Without an .import file, it gets a new one with its ID when the registry looks.
        if (!type || (type->importer && (!asset_import_path(files[i], import_path) || !filesystem_exists(import_path)))) continue;
        result = asset_id_renew(files[i]);
        if (!result) reason_set(out_reason, "'%s' has an ID that can't be read, so it can't be copied.", files[i]);
    }
    // Not half of them, and none with the ID of another one.
    while (!result && done-- > 0) {
        if (filesystem_exists(mover.all[done].to)) path_delete(&mover.arena, mover.all[done].to, false);
    }
    darray_destroy(files);
    asset_registry_scan(registry, true, 0);
    if (result && is_linked) {
        // The copies had to be known first.
        if (!references_link(&mover, links, link_count)) PRINT_WARNING("Some copies still refer to the files that they are copies of, as they can't be written.");
        asset_registry_scan(registry, true, 0);
    }
    mover_destroy(&mover);
    return result;
}

b8 asset_files_copy(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, char* out_reason) {
    return files_copy(registry, copies, count, false, 0, 0, out_reason);
}

b8 asset_files_copy_linked(ASSET_REGISTRY* registry, const ASSET_MOVE* copies, u32 count, const ASSET_MOVE* links, u32 link_count, char* out_reason) {
    for (u32 i = 0; i < count; ++i) {
        if (strncmp(copies[i].to, ROOT, sizeof(ROOT) - 1) == 0) filesystem_create_parent_folders(copies[i].to);
    }
    return files_copy(registry, copies, count, true, links, link_count, out_reason);
}
//END Copying

b8 asset_files_folder_create(ASSET_REGISTRY* registry, const char* path, char* out_reason) {
    char normal[VFS_PATH_MAX];
    if (strncmp(path, ROOT, sizeof(ROOT) - 1) != 0 || !vfs_path_normalize(path, normal, sizeof(normal)) || strcmp(path, normal) != 0) return reason_set(out_reason, "The path '%s' isn't possible.", path);
    if (!asset_files_name_check(name_of(path), out_reason)) return false;
    if (filesystem_exists(path)) return reason_set(out_reason, "'%s' exists already.", path);
    if (!filesystem_folder_create(path)) return reason_set(out_reason, "The folder '%s' can't be made.", path);
    asset_registry_scan(registry, true, 0);
    return true;
}
