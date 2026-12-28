#include "asset_registry.h"

#include "assets/asset_import.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "memory/linear_allocator.h"
#include "resources/resource_types.h"
#include "scene/builtin_components.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define ARENA_CHUNK_SIZE (32 * 1024)
#define INDEX_VERSION 3
#define NO_ENTRY 0xFFFFFFFFu
#define IGNORE_FILE ".yignore"

typedef enum E_STAMP_PROBLEM {
    STAMP_PROBLEM_NONE,
    STAMP_PROBLEM_NO_ID,
    STAMP_PROBLEM_BROKEN,
    STAMP_PROBLEM_NO_FILE,  // A .import file whose file is gone.
} E_STAMP_PROBLEM;

// How a file looked in the scan that read it. If it still looks like that, the next one takes over what is known.
typedef struct STAMP {
    const char* path;
    u64 size, import_size;
    i64 modified, import_modified;
    E_STAMP_PROBLEM problem;
    b8 is_reusable;
    b8 is_ensured;  // The scan could write IDs, and all parts of a model have one.
} STAMP;

typedef struct STAMPS {
    LINEAR_ALLOCATOR arena;
    STAMP* items;  // darray, sorted by path
} STAMPS;

// What a scan or an index gave. Built aside, then put in place of the last one.
typedef struct CONTENT {
    LINEAR_ALLOCATOR arena;  // The texts and dependencies.
    ASSET_INFO* entries;     // darray
    ASSET_MEMORY_FOOTPRINT* footprints;  // darray, one per entry, only of an index
    const char** folders;        // darray, sorted
    ASSET_CONFLICT* conflicts;   // darray
    // Open addressing, with indices into entries. As many slots as capacity, a power of two.
    u32* by_id;
    u32* by_path;
    u32 capacity;
} CONTENT;

// What was replaced. Others may still read its texts.
typedef struct OLD {
    CONTENT content;
    STAMPS* stamps;
    struct OLD* next;
} OLD;

struct ASSET_REGISTRY {
    YMUTEX mutex;
    E_ASSET_TARGET target;
    CONTENT content;
    STAMPS* stamps;  // 0 without a scan
    OLD* old;
    u32 running_scans;
    u64 revision;
    u64 cooked_revision;  // Counts the changes by the cooker.
};

//START Content
static void content_create(CONTENT* content) {
    yzero_memory(content, sizeof(CONTENT));
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &content->arena);
    content->entries = darray_create(ASSET_INFO);
    content->footprints = darray_create(ASSET_MEMORY_FOOTPRINT);
    content->folders = darray_create(const char*);
    content->conflicts = darray_create(ASSET_CONFLICT);
}

static void content_destroy(CONTENT* content) {
    linear_allocator_destroy(&content->arena);
    darray_destroy(content->entries);
    darray_destroy(content->footprints);
    darray_destroy(content->folders);
    darray_destroy(content->conflicts);
    if (content->by_id) yfree(content->by_id);
    if (content->by_path) yfree(content->by_path);
    yzero_memory(content, sizeof(CONTENT));
}

static STAMPS* stamps_create(void) {
    STAMPS* stamps = yallocate_aligned(sizeof(STAMPS), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(stamps, sizeof(STAMPS));
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &stamps->arena);
    stamps->items = darray_create(STAMP);
    return stamps;
}

static void stamps_destroy(STAMPS* stamps) {
    if (!stamps) return;
    linear_allocator_destroy(&stamps->arena);
    darray_destroy(stamps->items);
    yfree(stamps);
}

static const char* text_keep(CONTENT* content, const char* text) {
    const u64 length = strlen(text);
    if (!length) return "";
    char* copy = linear_allocator_allocate_aligned(&content->arena, length + 1, 1);
    memcpy(copy, text, length + 1);
    return copy;
}

// A folder without the '/' at its end, apart from "res://" itself.
static const char* folder_keep(CONTENT* content, const char* path, u64 length) {
    if (length > 3 && path[length - 1] == '/' && path[length - 2] != '/') --length;
    char* copy = linear_allocator_allocate_aligned(&content->arena, length + 1, 1);
    memcpy(copy, path, length);
    copy[length] = 0;
    return copy;
}

static int compare_texts(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static u64 path_hash(const char* path, const char* key) {
    u64 hash = 0xcbf29ce484222325ULL;
    for (const u8* c = (const u8*)path; *c; ++c) hash = (hash ^ *c) * 0x100000001b3ULL;
    hash = (hash ^ 0xFF) * 0x100000001b3ULL;
    for (const u8* c = (const u8*)key; *c; ++c) hash = (hash ^ *c) * 0x100000001b3ULL;
    return hash ^ (hash >> 32);
}

// The slot with this asset, or the empty one where it belongs.
static u32* id_slot(const CONTENT* content, ASSET_ID id) {
    u32 i = (u32)asset_id_hash(id) & (content->capacity - 1);
    while (content->by_id[i] != NO_ENTRY && !asset_id_equal(content->entries[content->by_id[i]].id, id)) i = (i + 1) & (content->capacity - 1);
    return &content->by_id[i];
}

static u32* path_slot(const CONTENT* content, const char* path, const char* key) {
    u32 i = (u32)path_hash(path, key) & (content->capacity - 1);
    while (content->by_path[i] != NO_ENTRY) {
        const ASSET_INFO* entry = &content->entries[content->by_path[i]];
        if (strcmp(entry->path, path) == 0 && strcmp(entry->key, key) == 0) break;
        i = (i + 1) & (content->capacity - 1);
    }
    return &content->by_path[i];
}

static const ASSET_INFO* content_get(const CONTENT* content, ASSET_ID id) {
    if (!content->capacity || !asset_id_is_valid(id)) return 0;
    const u32 index = *id_slot(content, id);
    return index == NO_ENTRY ? 0 : &content->entries[index];
}

static const ASSET_INFO* content_find(const CONTENT* content, const char* path, const char* key) {
    if (!content->capacity) return 0;
    const u32 index = *path_slot(content, path, key);
    return index == NO_ENTRY ? 0 : &content->entries[index];
}

static b8 same_mount(const char* path0, const char* path1) {
    const char* end = strstr(path0, "://");
    return end && strncmp(path0, path1, (u64)(end - path0) + 3) == 0;
}

static b8 conflict_is_known(const CONTENT* content, const ASSET_CONFLICT* conflict) {
    const u32 count = content ? (u32)darray_length(content->conflicts) : 0;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_CONFLICT* known = &content->conflicts[i];
        if (strcmp(known->path, conflict->path) == 0 && strcmp(known->key, conflict->key) == 0 && strcmp(known->other_path, conflict->other_path) == 0) return true;
    }
    return false;
}

// Makes the tables, and takes out assets with an ID that another one has. Returns how many mistakes that were.
// known: what was there before, whose mistakes are in the log already. Can be 0.
static u32 content_finish(CONTENT* content, const CONTENT* known) {
    const u32 count = (u32)darray_length(content->entries);
    content->capacity = 64;
    while (content->capacity < count * 2) content->capacity *= 2;
    const u64 size = sizeof(u32) * content->capacity;
    content->by_id = yallocate_aligned(size, 4, MEMORY_TAG_RESOURCE);
    content->by_path = yallocate_aligned(size, 4, MEMORY_TAG_RESOURCE);
    yset_memory(content->by_id, 0xFF, size);
    yset_memory(content->by_path, 0xFF, size);

    const b8 has_footprints = darray_length(content->footprints) == count;
    u32 error_count = 0, kept = 0;
    b8 is_file_out = false;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO entry = content->entries[i];
        const b8 is_file = !entry.key[0];
        // The parts of a file come right behind it, and go with it.
        if (is_file) is_file_out = false;
        if (is_file_out) continue;
        const u32* slot = id_slot(content, entry.id);
        if (*slot != NO_ENTRY) {
            const ASSET_INFO* other = &content->entries[*slot];
            // A program may have its own version of a file of the engine, with the same ID.
            if (same_mount(other->path, entry.path)) {
                const ASSET_CONFLICT conflict = {.id = entry.id, .path = entry.path, .key = entry.key, .other_path = other->path, .other_key = other->key};
                if (!conflict_is_known(known, &conflict)) {
                    char id[UUID_TEXT_SIZE];
                    asset_id_to_string(entry.id, id);
                    PRINT_ERROR("'%s%s%s' and '%s%s%s' have the same ID (%s), so the second one is left out. If it is a copy, give it its own ID: zig build assets -- --new-id <file>",
                                other->path, other->key[0] ? " " : "", other->key, entry.path, is_file ? "" : " ", entry.key, id);
                }
                ++error_count;
                darray_push(content->conflicts, conflict);
            }
            is_file_out = is_file;
            continue;
        }
        content->entries[kept] = entry;
        if (has_footprints) content->footprints[kept] = content->footprints[i];
        *id_slot(content, entry.id) = kept;
        *path_slot(content, entry.path, entry.key) = kept;
        ++kept;
    }
    darray_length_set(content->entries, kept);
    if (has_footprints) darray_length_set(content->footprints, kept);
    return error_count;
}
//END Content

//START Scan
typedef struct SCAN_FILE {
    const char* path;
    u64 size;
    i64 modified;
} SCAN_FILE;

struct ASSET_SCAN {
    ASSET_REGISTRY* registry;
    // What the registry knew when it began. They stay as long as a scan runs.
    CONTENT known;
    const STAMPS* known_stamps;
    u64 revision, cooked_revision;
    i64 time;
    CONTENT content;
    STAMPS* stamps;
    ASSET_SCAN_RESULT result;
    b8 is_done;
    b8 write_ids;
    // Kept only while scanning.
    LINEAR_ALLOCATOR arena;
    struct SCAN_FILE* files;  // darray, all files of a mount, sorted
    const char** cooked;   // darray, the names of all files in cooked://, sorted
    E_ASSET_TARGET target;
    struct DEPENDENCY_PATH* dependency_paths;  // darray
};

typedef ASSET_SCAN SCAN;

// A dependency without an ID, which is looked up when all assets are known.
typedef struct DEPENDENCY_PATH {
    ASSET_ID* id;
    const char* path;
    b8 is_known;  // Of a file that didn't change.
} DEPENDENCY_PATH;

typedef struct FOLDER {
    LINEAR_ALLOCATOR* arena;
    SCAN_FILE* names;  // darray. Folders end with '/'
    b8 is_ignored;
} FOLDER;

static const char* join(LINEAR_ALLOCATOR* arena, const char* a, const char* b, const char* c) {
    const u64 size = strlen(a) + strlen(b) + strlen(c) + 1;
    char* text = linear_allocator_allocate_aligned(arena, size, 1);
    snprintf(text, size, "%s%s%s", a, b, c);
    return text;
}

static b8 texts_have(const char* const* texts, const char* text) {
    return bsearch(&text, texts, darray_length((void*)texts), sizeof(const char*), compare_texts) != 0;
}

static int compare_files(const void* a, const void* b) {
    return strcmp(((const SCAN_FILE*)a)->path, ((const SCAN_FILE*)b)->path);
}

static const SCAN_FILE* file_find(const SCAN_FILE* files, const char* path) {
    const SCAN_FILE wanted = {.path = path};
    return bsearch(&wanted, files, darray_length((void*)files), sizeof(SCAN_FILE), compare_files);
}

static b8 folder_entry(const FILESYSTEM_ENTRY* entry, void* user) {
    FOLDER* folder = user;
    if (strcmp(entry->name, IGNORE_FILE) == 0) folder->is_ignored = true;
    if (entry->name[0] == '.') return true;
    const SCAN_FILE kept = {join(folder->arena, entry->name, entry->is_folder ? "/" : "", ""), entry->size, entry->modified};
    darray_push(folder->names, kept);
    return true;
}

// path ends with '/'.
static b8 folder_scan(SCAN* scan, const char* path) {
    FOLDER folder = {.arena = &scan->arena, .names = darray_create(SCAN_FILE)};
    const b8 result = filesystem_visit(path, folder_entry, &folder);
    const u32 count = result && !folder.is_ignored ? (u32)darray_length(folder.names) : 0;
    if (result && !folder.is_ignored) {
        const char* kept = folder_keep(&scan->content, path, strlen(path));
        darray_push(scan->content.folders, kept);
    }
    for (u32 i = 0; i < count; ++i) {
        const char* name = folder.names[i].path;
        if (strlen(path) + strlen(name) + sizeof(ASSET_IMPORT_EXTENSION) > VFS_PATH_MAX) {
            PRINT_WARNING("The path '%s%s' is too long, it is left out.", path, name);
            continue;
        }
        const char* child = join(&scan->arena, path, name, "");
        if (child[strlen(child) - 1] == '/') {
            folder_scan(scan, child);
        } else {
            const SCAN_FILE file = {child, folder.names[i].size, folder.names[i].modified};
            darray_push(scan->files, file);
        }
    }
    darray_destroy(folder.names);
    return result;
}

// The path without its extension.
static const char* without_extension(LINEAR_ALLOCATOR* arena, const char* path) {
    const char* dot = strrchr(path, '.');
    const char* slash = strrchr(path, '/');
    if (!dot || (slash && dot < slash)) return path;
    const u64 length = (u64)(dot - path);
    char* text = linear_allocator_allocate_aligned(arena, length + 1, 1);
    memcpy(text, path, length);
    text[length] = 0;
    return text;
}

static b8 cooked_is_there(const SCAN* scan, const char* path) {
    // Without a scan, for one model.
    if (!scan) return filesystem_exists(path);
    return texts_have(scan->cooked, path + sizeof(ASSET_COOKED_MOUNT "://") - 1);
}

// The cooked file of an asset. False if there is none.
static b8 cooked_find(const SCAN* scan, const ASSET_INFO* info, E_ASSET_TARGET target, char* out_path) {
    if (info->type != ASSET_TYPE_MODEL && info->type != ASSET_TYPE_TEXTURE && !info->key[0]) return false;
    asset_cooked_path(info->id, info->type, target, out_path);
    if (cooked_is_there(scan, out_path)) return true;
    if (info->type == ASSET_TYPE_MODEL || info->type == ASSET_TYPE_MATERIAL || info->type == ASSET_TYPE_TEXTURE) return false;
    // In the file of the whole model.
    asset_cooked_path(info->file_id, ASSET_TYPE_MODEL, target, out_path);
    return cooked_is_there(scan, out_path);
}

static void cooked_entry(const char* name, b8 is_folder, void* user) {
    SCAN* scan = user;
    if (is_folder) return;
    const char* kept = join(&scan->arena, name, "", "");
    darray_push(scan->cooked, kept);
}

static const STAMP* stamp_find(const STAMPS* stamps, const char* path) {
    const STAMP wanted = {.path = path};
    // The path is the first member of both.
    return stamps ? bsearch(&wanted, stamps->items, darray_length(stamps->items), sizeof(STAMP), compare_texts) : 0;
}

static b8 stamp_is_same(const STAMP* a, const STAMP* b) {
    return a && b && a->is_reusable && a->size == b->size && a->modified == b->modified && a->import_size == b->import_size && a->import_modified == b->import_modified;
}

static void dependency_push(SCAN* scan, ASSET_ID* id, const char* path, b8 is_known) {
    const DEPENDENCY_PATH dependency = {id, path, is_known};
    darray_push(scan->dependency_paths, dependency);
}

// Takes over what the last scan found in a file. Only the cooked files are looked for again.
static b8 entries_take_over(SCAN* scan, const char* path) {
    const ASSET_INFO* file = content_find(&scan->known, path, "");
    if (!file) return false;
    const char* kept_path = text_keep(&scan->content, path);
    const char* file_cooked = "";
    for (const ASSET_INFO *old = file, *end = scan->known.entries + darray_length(scan->known.entries); old < end; ++old) {
        if (old != file && !asset_id_equal(old->file_id, file->id)) break;
        // Not the whole of it, as the cooker may write its cooked_path.
        ASSET_INFO info = {.id = old->id, .file_id = old->file_id, .type = old->type, .path = kept_path, .key = text_keep(&scan->content, old->key), .cooked_path = ""};
        char cooked[VFS_PATH_MAX];
        if (cooked_find(scan, &info, scan->target, cooked)) info.cooked_path = strcmp(cooked, file_cooked) == 0 ? file_cooked : text_keep(&scan->content, cooked);
        if (old == file) file_cooked = info.cooked_path;
        if (old->dependency_count) {
            ASSET_ID* ids = linear_allocator_allocate_aligned(&scan->content.arena, sizeof(ASSET_ID) * old->dependency_count, 8);
            memcpy(ids, old->dependencies, sizeof(ASSET_ID) * old->dependency_count);
            info.dependencies = ids;
            info.dependency_count = old->dependency_count;
            for (u32 i = 0; i < info.dependency_count; ++i) dependency_push(scan, &ids[i], "", true);
        }
        darray_push(scan->content.entries, info);
    }
    return true;
}

// Sets whether the next scan may take over what this one found in the file.
static void dependencies_scan(SCAN* scan, YTEXT* text, ASSET_INFO* info, STAMP* stamp) {
    const YTEXT_SECTION* section = ytext_section(text, "ext_resource");
    if (!section || !section->values.count) return;
    ASSET_ID* ids = linear_allocator_allocate_aligned(&scan->content.arena, sizeof(ASSET_ID) * section->values.count, 8);
    for (u32 i = 0; i < section->values.count; ++i) {
        const YTEXT_VALUE* value = &section->values.entries[i].value;
        const YTEXT_TABLE* asset = value->type == YTEXT_TYPE_TABLE ? value->table : 0;
        ids[i] = ytext_get_id(asset, "id");
        // Another file may be at the path next time.
        if (!asset_id_is_valid(ids[i])) stamp->is_reusable = false;
        dependency_push(scan, &ids[i], join(&scan->arena, ytext_get_string(asset, "path", ""), "", ""), false);
    }
    info->dependencies = ids;
    info->dependency_count = section->values.count;
}

// Files with a .import file.
static void source_scan(SCAN* scan, const char* path, const ASSET_FILE_TYPE* type, STAMP* stamp) {
    const char* import_path = join(&scan->arena, path, ASSET_IMPORT_EXTENSION, "");
    b8 has_import = file_find(scan->files, import_path) != 0;
    // The parts of a model may have changed, so it is read again.
    if (scan->write_ids && (!has_import || type->type == ASSET_TYPE_MODEL)) {
        b8 changed = false;
        if (!asset_id_ensure(path, &changed)) {
            stamp->problem = STAMP_PROBLEM_BROKEN;
            return;
        }
        scan->result.written_count += changed;
        has_import = true;
    }
    stamp->is_ensured = scan->write_ids;
    if (!has_import) {
        PRINT_DEBUG("'%s' has no ID yet.", path);
        stamp->problem = STAMP_PROBLEM_NO_ID;
        return;
    }

    YTEXT* text = ytext_load(import_path, false);
    ASSET_INFO file = {.type = type->type, .path = text_keep(&scan->content, path), .key = "", .cooked_path = ""};
    if (text) file.id = ytext_get_id(ytext_root(text), "id");
    if (!asset_id_is_valid(file.id)) {
        if (text) PRINT_ERROR("'%s' has no valid ID.", import_path);
        stamp->problem = STAMP_PROBLEM_BROKEN;
        ytext_destroy(text);
        return;
    }
    char cooked[VFS_PATH_MAX];
    if (cooked_find(scan, &file, scan->target, cooked)) file.cooked_path = text_keep(&scan->content, cooked);
    dependencies_scan(scan, text, &file, stamp);
    darray_push(scan->content.entries, file);

    const YTEXT_SECTION* parts = ytext_section(text, "sub_assets");
    for (u32 i = 0; parts && i < parts->values.count; ++i) {
        const char* key = parts->values.entries[i].key;
        ASSET_INFO part = {.id = ytext_get_id(&parts->values, key), .file_id = file.id, .type = asset_key_type(key), .path = file.path, .cooked_path = ""};
        if (!asset_id_is_valid(part.id) || part.type == ASSET_TYPE_NONE) {
            PRINT_ERROR("'%s': '%s' has no valid ID or is of an unknown type.", import_path, key);
            ++scan->result.error_count;
            stamp->is_reusable = false;
            continue;
        }
        part.key = text_keep(&scan->content, key);
        if (cooked_find(scan, &part, scan->target, cooked)) part.cooked_path = strcmp(cooked, file.cooked_path) == 0 ? file.cooked_path : text_keep(&scan->content, cooked);
        darray_push(scan->content.entries, part);
    }
    ytext_destroy(text);
}

// Files with their ID inside.
static void text_scan(SCAN* scan, const char* path, const ASSET_FILE_TYPE* type, STAMP* stamp) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes || !ytext_is(bytes, size)) {
        PRINT_WARNING("'%s' has the old format, so it has no ID.", path);
        stamp->problem = STAMP_PROBLEM_NO_ID;
        stamp->is_ensured = scan->write_ids;
        if (bytes) yfree(bytes);
        return;
    }
    YTEXT* text = ytext_parse(bytes, size, path, true);
    yfree(bytes);
    if (text && !ytext_get(ytext_root(text), "id")) {
        ytext_destroy(text);
        b8 changed = false;
        if (!scan->write_ids) {
            PRINT_DEBUG("'%s' has no ID yet.", path);
            stamp->problem = STAMP_PROBLEM_NO_ID;
            return;
        }
        text = asset_id_ensure(path, &changed) ? ytext_load(path, true) : 0;
        scan->result.written_count += changed;
    }
    ASSET_INFO info = {.type = type->type, .key = "", .cooked_path = ""};
    if (text) info.id = ytext_get_id(ytext_root(text), "id");
    if (asset_id_is_valid(info.id)) {
        info.path = text_keep(&scan->content, path);
        dependencies_scan(scan, text, &info, stamp);
        darray_push(scan->content.entries, info);
    } else {
        if (text) PRINT_ERROR("'%s' has no valid ID.", path);
        stamp->problem = STAMP_PROBLEM_BROKEN;
    }
    ytext_destroy(text);
}

static b8 mount_scan(SCAN* scan, const char* root) {
    darray_clear(scan->files);
    if (!folder_scan(scan, root)) return false;
    const u32 count = (u32)darray_length(scan->files);
    if (count) qsort(scan->files, count, sizeof(SCAN_FILE), compare_files);

    for (u32 i = 0; i < count; ++i) {
        const char* path = scan->files[i].path;
        const u64 length = strlen(path), extension_length = sizeof(ASSET_IMPORT_EXTENSION) - 1;
        const b8 is_import = length > extension_length && strcmp(path + length - extension_length, ASSET_IMPORT_EXTENSION) == 0;
        const ASSET_FILE_TYPE* type = is_import ? 0 : asset_file_type(path);
        if (!type && !is_import) continue;
        if (is_import && file_find(scan->files, without_extension(&scan->arena, path))) continue;

        const SCAN_FILE* import = type && type->importer ? file_find(scan->files, join(&scan->arena, path, ASSET_IMPORT_EXTENSION, "")) : 0;
        STAMP stamp = {.path = path, .size = scan->files[i].size, .modified = scan->files[i].modified};
        if (import) {
            stamp.import_size = import->size;
            stamp.import_modified = import->modified;
        }
        // A file that is written twice within a second can look the same after it.
        stamp.is_reusable = stamp.modified && stamp.modified + 2 < scan->time && stamp.import_modified + 2 < scan->time;
        const STAMP* known = stamp_find(scan->known_stamps, path);
        const b8 may_write = scan->write_ids && known && !known->is_ensured && type;
        const b8 needs_ensure = may_write && (type->type == ASSET_TYPE_MODEL || known->problem == STAMP_PROBLEM_NO_ID);
        if (stamp_is_same(known, &stamp) && !needs_ensure && (known->problem || entries_take_over(scan, path))) {
            stamp.problem = known->problem;
            stamp.is_ensured = known->is_ensured;
        } else if (is_import) {
            PRINT_WARNING("'%s' belongs to a file that isn't there. A moved or renamed file has to take it along to keep its ID.", path);
            stamp.problem = STAMP_PROBLEM_NO_FILE;
        } else {
            ++scan->result.read_count;
            if (type->importer) {
                source_scan(scan, path, type, &stamp);
            } else {
                text_scan(scan, path, type, &stamp);
            }
        }
        scan->result.missing_count += stamp.problem == STAMP_PROBLEM_NO_ID;
        scan->result.error_count += stamp.problem == STAMP_PROBLEM_BROKEN;
        stamp.path = join(&scan->stamps->arena, path, "", "");
        darray_push(scan->stamps->items, stamp);
    }
    return true;
}

static int compare_entries(const void* a, const void* b) {
    const ASSET_INFO* entry_a = a;
    const ASSET_INFO* entry_b = b;
    // res:// before engine://, so that the program's files win.
    const b8 is_engine_a = strncmp(entry_a->path, "engine://", 9) == 0, is_engine_b = strncmp(entry_b->path, "engine://", 9) == 0;
    if (is_engine_a != is_engine_b) return is_engine_a ? 1 : -1;
    const i32 order = strcmp(entry_a->path, entry_b->path);
    return order ? order : strcmp(entry_a->key, entry_b->key);
}

// Counts files and parts, and looks whether everything that is needed is there.
static void scan_check(SCAN* scan) {
    const u32 count = (u32)darray_length(scan->content.entries);
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO* entry = &scan->content.entries[i];
        if (entry->key[0]) {
            ++scan->result.part_count;
        } else {
            ++scan->result.file_count;
        }
    }
    const u32 dependency_count = (u32)darray_length(scan->dependency_paths);
    for (u32 i = 0; i < dependency_count; ++i) {
        const DEPENDENCY_PATH* dependency = &scan->dependency_paths[i];
        if (content_get(&scan->content, *dependency->id) || asset_id_equal(*dependency->id, SCENE_BOX_MESH)) continue;  // the box has no file
        const ASSET_INFO* found = content_find(&scan->content, dependency->path, "");
        if (found && !asset_id_is_valid(*dependency->id)) {
            *dependency->id = found->id;
        } else {
            const ASSET_INFO* gone = dependency->is_known ? content_get(&scan->known, *dependency->id) : 0;
            char id[UUID_TEXT_SIZE];
            asset_id_to_string(*dependency->id, id);
            // The last scan said it already if it was missing before.
            if (!dependency->is_known || gone) PRINT_WARNING("An asset that another one needs is missing: '%s' (%s).", gone ? gone->path : dependency->path, id);
            ++scan->result.missing_dependency_count;
        }
    }
}

// With the lock held.
static void old_keep(ASSET_REGISTRY* registry, const CONTENT* content, STAMPS* stamps) {
    OLD* old = yallocate_aligned(sizeof(OLD), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(old, sizeof(OLD));
    if (content) old->content = *content;
    old->stamps = stamps;
    old->next = registry->old;
    registry->old = old;
}

static void old_destroy(OLD* old) {
    while (old) {
        OLD* next = old->next;
        if (old->content.entries) content_destroy(&old->content);
        stamps_destroy(old->stamps);
        yfree(old);
        old = next;
    }
}

static void content_replace(ASSET_REGISTRY* registry, CONTENT* content, STAMPS* stamps) {
    ymutex_lock(&registry->mutex);
    old_keep(registry, &registry->content, registry->stamps);
    registry->content = *content;
    registry->stamps = stamps;
    ++registry->revision;
    ymutex_unlock(&registry->mutex);
}

void asset_registry_old_free(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    OLD* old = registry->running_scans ? 0 : registry->old;
    if (old) registry->old = 0;
    ymutex_unlock(&registry->mutex);
    old_destroy(old);
}

u64 asset_registry_revision_get(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    const u64 revision = registry->revision;
    ymutex_unlock(&registry->mutex);
    return revision;
}

ASSET_SCAN* asset_registry_scan_prepare(ASSET_REGISTRY* registry, b8 write_ids) {
    SCAN* scan = yallocate_aligned(sizeof(SCAN), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(scan, sizeof(SCAN));
    scan->registry = registry;
    scan->write_ids = write_ids;
    scan->time = (i64)time(0);
    ymutex_lock(&registry->mutex);
    ++registry->running_scans;
    scan->target = registry->target;
    scan->known = registry->content;
    scan->known_stamps = registry->stamps;
    scan->revision = registry->revision;
    scan->cooked_revision = registry->cooked_revision;
    ymutex_unlock(&registry->mutex);
    content_create(&scan->content);
    scan->stamps = stamps_create();
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &scan->arena);
    scan->files = darray_create(SCAN_FILE);
    scan->cooked = darray_create(const char*);
    scan->dependency_paths = darray_create(DEPENDENCY_PATH);

    if (vfs_mounts_same(ASSET_COOKED_MOUNT, ASSET_COOKED_MOUNT) && filesystem_exists(ASSET_COOKED_MOUNT "://")) filesystem_list(ASSET_COOKED_MOUNT "://", cooked_entry, scan);
    const u32 cooked_count = (u32)darray_length(scan->cooked);
    if (cooked_count) qsort(scan->cooked, cooked_count, sizeof(const char*), compare_texts);
    scan->is_done = mount_scan(scan, "res://");
    // A mount is the same as itself only if it is there.
    if (scan->is_done && vfs_mounts_same("engine", "engine") && !vfs_mounts_same("res", "engine")) {
        scan->write_ids = false;
        scan->is_done = mount_scan(scan, "engine://");
    }
    if (!scan->is_done) {
        PRINT_ERROR("The assets folder can't be read.");
        return scan;
    }
    const u32 count = (u32)darray_length(scan->content.entries);
    if (count) qsort(scan->content.entries, count, sizeof(ASSET_INFO), compare_entries);
    scan->result.error_count += content_finish(&scan->content, &scan->known);
    scan_check(scan);
    const u32 folder_count = (u32)darray_length(scan->content.folders), stamp_count = (u32)darray_length(scan->stamps->items);
    if (folder_count) qsort(scan->content.folders, folder_count, sizeof(const char*), compare_texts);
    if (stamp_count) qsort(scan->stamps->items, stamp_count, sizeof(STAMP), compare_texts);
    // What was left out isn't in the list, so the next scan can't take it over from there.
    const u32 conflict_count = (u32)darray_length(scan->content.conflicts);
    for (u32 i = 0; i < conflict_count; ++i) {
        STAMP* stamp = (STAMP*)stamp_find(scan->stamps, scan->content.conflicts[i].path);
        if (stamp) stamp->is_reusable = false;
    }
    return scan;
}

static b8 content_is_same(const CONTENT* a, const CONTENT* b) {
    const u32 count = (u32)darray_length(a->entries), folder_count = (u32)darray_length(a->folders), conflict_count = (u32)darray_length(a->conflicts);
    if (count != darray_length(b->entries) || folder_count != darray_length(b->folders) || conflict_count != darray_length(b->conflicts)) return false;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO *entry_a = &a->entries[i], *entry_b = &b->entries[i];
        if (!asset_id_equal(entry_a->id, entry_b->id) || entry_a->type != entry_b->type || entry_a->dependency_count != entry_b->dependency_count) return false;
        if (strcmp(entry_a->path, entry_b->path) != 0 || strcmp(entry_a->key, entry_b->key) != 0) return false;
        for (u32 d = 0; d < entry_a->dependency_count; ++d) {
            if (!asset_id_equal(entry_a->dependencies[d], entry_b->dependencies[d])) return false;
        }
    }
    for (u32 i = 0; i < folder_count; ++i) {
        if (strcmp(a->folders[i], b->folders[i]) != 0) return false;
    }
    for (u32 i = 0; i < conflict_count; ++i) {
        if (!conflict_is_known(a, &b->conflicts[i])) return false;
    }
    return true;
}

// Also those without an ID, which are loaded by their paths.
static b8 files_are_same(const STAMPS* a, const STAMPS* b) {
    if (!a || darray_length(a->items) != darray_length(b->items)) return false;
    for (u32 i = 0, count = (u32)darray_length(a->items); i < count; ++i) {
        if (strcmp(a->items[i].path, b->items[i].path) != 0) return false;
    }
    return true;
}

// is_forced: also if another scan was faster.
static b8 scan_apply(SCAN* scan, b8 is_forced, ASSET_SCAN_RESULT* out_result) {
    ASSET_REGISTRY* registry = scan->registry;
    if (out_result) *out_result = scan->result;
    ymutex_lock(&registry->mutex);
    --registry->running_scans;
    const b8 is_used = scan->is_done && (is_forced || scan->revision == registry->revision);
    if (is_used) {
        // What was cooked meanwhile isn't in the list of cooked files that the scan made.
        const b8 was_cooked = scan->cooked_revision != registry->cooked_revision;
        const u32 count = (u32)darray_length(scan->content.entries);
        for (u32 i = 0; was_cooked && i < count; ++i) {
            ASSET_INFO* info = &scan->content.entries[i];
            const ASSET_INFO* known = content_get(&registry->content, info->id);
            if (known && strcmp(known->cooked_path, info->cooked_path) != 0) info->cooked_path = text_keep(&scan->content, known->cooked_path);
        }
        if (files_are_same(registry->stamps, scan->stamps) && content_is_same(&registry->content, &scan->content)) {
            // The entries stay where they are, for all who have their texts.
            for (u32 i = 0; i < count; ++i) {
                ASSET_INFO* known = &registry->content.entries[i];
                const char* cooked_path = scan->content.entries[i].cooked_path;
                if (strcmp(known->cooked_path, cooked_path) != 0) known->cooked_path = text_keep(&registry->content, cooked_path);
            }
            if (registry->stamps) old_keep(registry, 0, registry->stamps);
            content_destroy(&scan->content);
        } else {
            old_keep(registry, &registry->content, registry->stamps);
            registry->content = scan->content;
            ++registry->revision;
        }
        registry->stamps = scan->stamps;
    } else {
        content_destroy(&scan->content);
        stamps_destroy(scan->stamps);
    }
    ymutex_unlock(&registry->mutex);
    linear_allocator_destroy(&scan->arena);
    darray_destroy(scan->files);
    darray_destroy(scan->cooked);
    darray_destroy(scan->dependency_paths);
    yfree(scan);
    return is_used;
}

b8 asset_registry_scan_apply(ASSET_SCAN* scan, ASSET_SCAN_RESULT* out_result) {
    return scan_apply(scan, false, out_result);
}

b8 asset_registry_scan(ASSET_REGISTRY* registry, b8 write_ids, ASSET_SCAN_RESULT* out_result) {
    return scan_apply(asset_registry_scan_prepare(registry, write_ids), true, out_result);
}
//END Scan

//START Index
typedef struct INDEX_HEADER {
    RESOURCE_HEADER resource;
    u32 entry_count;
    u32 dependency_count;
    u32 text_size;
    u32 reserved;
} INDEX_HEADER;

// The texts are positions in the block of texts at the end, which begins with an empty one.
typedef struct INDEX_ENTRY {
    ASSET_ID id;
    ASSET_ID file_id;
    ASSET_MEMORY_FOOTPRINT footprint;
    u32 type;
    u32 path;
    u32 key;
    u32 cooked_path;
    u32 first_dependency;
    u32 dependency_count;
} INDEX_ENTRY;

static u32 index_text_add(char** texts, const char* text, u32* previous) {
    if (!text[0]) return 0;
    // The parts of a model all have its path.
    if (previous && *previous && strcmp(*texts + *previous, text) == 0) return *previous;
    const u32 position = (u32)darray_length(*texts);
    for (const char* c = text;; ++c) {
        darray_push(*texts, *c);
        if (!*c) break;
    }
    if (previous) *previous = position;
    return position;
}

// What a cooked file says about an asset in it.
static ASSET_MEMORY_FOOTPRINT footprint_read(const ASSET_INFO* info) {
    ASSET_MEMORY_FOOTPRINT footprint = {0};
    // Materials are text, and all take the same.
    if (info->type == ASSET_TYPE_MATERIAL) return (ASSET_MEMORY_FOOTPRINT){.material_count = 1};
    COOKED_FILE file;
    if (!info->cooked_path[0] || !asset_cooked_open(info->cooked_path, true, &file)) return footprint;
    if (!info->key[0] || info->type == ASSET_TYPE_TEXTURE) footprint = file.header->footprint;
    for (u32 i = 0; info->key[0] && i < file.header->chunk_count; ++i) {
        if (asset_id_equal(file.chunks[i].id, info->id)) footprint = file.chunks[i].footprint;
    }
    asset_cooked_close(&file);
    return footprint;
}

u8* asset_registry_index_build(
    ASSET_REGISTRY* registry,
    PFN_asset_index_filter include,
    PFN_asset_index_cooked is_there,
    PFN_asset_index_deps extra_deps,
    void* user,
    u64* out_size) {
    if (out_size) *out_size = 0;
    if (!registry) return 0;
    INDEX_ENTRY* entries = darray_create(INDEX_ENTRY);
    ASSET_ID* dependencies = darray_create(ASSET_ID);
    ASSET_ID* augmented = extra_deps ? darray_create(ASSET_ID) : 0;
    char* texts = darray_create(char);
    const char end = 0;
    darray_push(texts, end);

    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.entries);
    const b8 has_footprints = darray_length(registry->content.footprints) == count;
    u32 previous_path = 0;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO* info = &registry->content.entries[i];
        if (include && !include(info, user)) continue;
        INDEX_ENTRY entry = {.id = info->id, .file_id = info->file_id, .type = (u32)info->type};
        entry.footprint = has_footprints ? registry->content.footprints[i] : footprint_read(info);
        entry.path = index_text_add(&texts, info->path, &previous_path);
        entry.key = index_text_add(&texts, info->key, 0);
        entry.cooked_path = index_text_add(&texts, !is_there || is_there(info->cooked_path, user) ? info->cooked_path : "", 0);
        entry.first_dependency = (u32)darray_length(dependencies);
        if (extra_deps) {
            darray_clear(augmented);
            for (u32 d = 0; d < info->dependency_count; ++d) darray_push(augmented, info->dependencies[d]);
            ymutex_unlock(&registry->mutex);
            extra_deps(info, &augmented, user);
            ymutex_lock(&registry->mutex);
            const u32 dep_count = (u32)darray_length(augmented);
            entry.dependency_count = dep_count;
            for (u32 d = 0; d < dep_count; ++d) darray_push(dependencies, augmented[d]);
        } else {
            entry.dependency_count = info->dependency_count;
            for (u32 d = 0; d < info->dependency_count; ++d) darray_push(dependencies, info->dependencies[d]);
        }
        darray_push(entries, entry);
    }
    ymutex_unlock(&registry->mutex);

    const u32 entry_count = (u32)darray_length(entries);
    INDEX_HEADER header = {0};
    header.resource.magic_number = RESOURCE_MAGIC;
    header.resource.resource_type = RESOURCE_TYPE_CUSTOM;
    header.resource.version = INDEX_VERSION;
    header.entry_count = entry_count;
    header.dependency_count = (u32)darray_length(dependencies);
    header.text_size = (u32)darray_length(texts);
    const u64 entries_size = sizeof(INDEX_ENTRY) * entry_count, dependencies_size = sizeof(ASSET_ID) * header.dependency_count;
    const u64 size = sizeof(header) + entries_size + dependencies_size + header.text_size;
    u8* bytes = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
    if (bytes) {
        memcpy(bytes, &header, sizeof(header));
        if (entry_count) memcpy(bytes + sizeof(header), entries, entries_size);
        if (dependencies_size) memcpy(bytes + sizeof(header) + entries_size, dependencies, dependencies_size);
        memcpy(bytes + sizeof(header) + entries_size + dependencies_size, texts, header.text_size);
        if (out_size) *out_size = size;
    }
    darray_destroy(entries);
    darray_destroy(dependencies);
    if (augmented) darray_destroy(augmented);
    darray_destroy(texts);
    return bytes;
}

b8 asset_registry_index_write(ASSET_REGISTRY* registry, const char* path, b8 (*is_there)(const char* cooked_path, void* user), void* user) {
    u64 size = 0;
    u8* bytes = asset_registry_index_build(registry, 0, is_there, 0, user, &size);
    if (!bytes) return false;
    const b8 result = filesystem_write_file(path, bytes, size);
    yfree(bytes);
    return result;
}

// An index has no folders, so those of its files are the ones there are.
static void folders_from_paths(CONTENT* content) {
    const u32 count = (u32)darray_length(content->entries);
    const char* previous = "";
    u64 previous_length = 0;
    for (u32 i = 0; i < count; ++i) {
        const char* path = content->entries[i].path;
        const char* slash = strrchr(path, '/');
        u64 length = slash ? (u64)(slash - path) + 1 : 0;
        if (length == previous_length && strncmp(path, previous, length) == 0) continue;
        previous = path;
        previous_length = length;
        while (length) {
            const char* folder = folder_keep(content, path, length);
            darray_push(content->folders, folder);
            if (folder[strlen(folder) - 1] == '/') break;
            for (length = strlen(folder); length && path[length - 1] != '/'; --length) {}
        }
    }
    const u32 all = (u32)darray_length(content->folders);
    if (all) qsort(content->folders, all, sizeof(const char*), compare_texts);
    u32 kept = 0;
    for (u32 i = 0; i < all; ++i) {
        if (!kept || strcmp(content->folders[kept - 1], content->folders[i]) != 0) content->folders[kept++] = content->folders[i];
    }
    darray_length_set(content->folders, kept);
}

b8 asset_registry_index_read(ASSET_REGISTRY* registry, const char* path) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return false;
    INDEX_HEADER header = {0};
    if (size >= sizeof(header)) memcpy(&header, bytes, sizeof(header));
    const u64 entries_size = sizeof(INDEX_ENTRY) * (u64)header.entry_count, dependencies_size = sizeof(ASSET_ID) * (u64)header.dependency_count;
    if (header.resource.magic_number != RESOURCE_MAGIC || header.resource.resource_type != RESOURCE_TYPE_CUSTOM || header.resource.version != INDEX_VERSION ||
        !header.text_size || size != sizeof(header) + entries_size + dependencies_size + header.text_size || bytes[size - 1] != 0) {
        PRINT_ERROR("'%s' isn't a list of assets, or belongs to another version of the engine.", path);
        yfree(bytes);
        return false;
    }

    CONTENT content;
    content_create(&content);
    char* texts = linear_allocator_allocate_aligned(&content.arena, header.text_size, 1);
    memcpy(texts, bytes + sizeof(header) + entries_size + dependencies_size, header.text_size);
    ASSET_ID* dependencies = dependencies_size ? linear_allocator_allocate_aligned(&content.arena, dependencies_size, 8) : 0;
    if (dependencies) memcpy(dependencies, bytes + sizeof(header) + entries_size, dependencies_size);
    b8 result = true;
    for (u32 i = 0; result && i < header.entry_count; ++i) {
        INDEX_ENTRY entry;
        memcpy(&entry, bytes + sizeof(header) + sizeof(entry) * i, sizeof(entry));
        result = entry.type < ASSET_TYPE_COUNT && entry.path < header.text_size && entry.key < header.text_size && entry.cooked_path < header.text_size &&
                 (u64)entry.first_dependency + entry.dependency_count <= header.dependency_count;
        if (!result) break;
        const ASSET_INFO info = {
            .id = entry.id,
            .file_id = entry.file_id,
            .type = (E_ASSET_TYPE)entry.type,
            .path = texts + entry.path,
            .key = texts + entry.key,
            .cooked_path = texts + entry.cooked_path,
            .dependencies = entry.dependency_count ? dependencies + entry.first_dependency : 0,
            .dependency_count = entry.dependency_count,
        };
        darray_push(content.entries, info);
        darray_push(content.footprints, entry.footprint);
    }
    yfree(bytes);
    if (!result) {
        PRINT_ERROR("'%s' is damaged.", path);
        content_destroy(&content);
        return false;
    }
    content_finish(&content, 0);
    folders_from_paths(&content);
    content_replace(registry, &content, 0);
    return true;
}
//END Index

//START Registry
ASSET_REGISTRY* asset_registry_create(void) {
    ASSET_REGISTRY* registry = yallocate_aligned(sizeof(ASSET_REGISTRY), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(registry, sizeof(ASSET_REGISTRY));
    if (!ymutex_create(&registry->mutex)) {
        yfree(registry);
        return 0;
    }
    registry->target = asset_target_current();
    content_create(&registry->content);
    return registry;
}

void asset_registry_target_set(ASSET_REGISTRY* registry, E_ASSET_TARGET target) {
    ymutex_lock(&registry->mutex);
    registry->target = target;
    ymutex_unlock(&registry->mutex);
}

void asset_registry_cooked_update(ASSET_REGISTRY* registry, ASSET_ID model, E_ASSET_TARGET target) {
    ymutex_lock(&registry->mutex);
    CONTENT* content = &registry->content;
    // The parts are behind their file.
    const ASSET_INFO* file = content_get(content, model);
    const u32 count = (u32)darray_length(content->entries);
    for (u32 i = file ? (u32)(file - content->entries) : count; i < count; ++i) {
        ASSET_INFO* info = &content->entries[i];
        if (info != file && !asset_id_equal(info->file_id, model)) break;
        char path[VFS_PATH_MAX];
        if (!cooked_find(0, info, target, path)) path[0] = 0;
        if (strcmp(path, info->cooked_path) == 0) continue;
        ++registry->cooked_revision;
        info->cooked_path = info != file && strcmp(path, file->cooked_path) == 0 ? file->cooked_path : text_keep(content, path);
    }
    ymutex_unlock(&registry->mutex);
}

void asset_registry_destroy(ASSET_REGISTRY* registry) {
    if (!registry) return;
    content_destroy(&registry->content);
    stamps_destroy(registry->stamps);
    old_destroy(registry->old);
    ymutex_destroy(&registry->mutex);
    yfree(registry);
}

u32 asset_registry_count(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.entries);
    ymutex_unlock(&registry->mutex);
    return count;
}

// With the lock held, which it gives back.
static b8 info_return(ASSET_REGISTRY* registry, const ASSET_INFO* info, ASSET_INFO* out_info) {
    *out_info = info ? *info : (ASSET_INFO){.path = "", .key = "", .cooked_path = ""};
    ymutex_unlock(&registry->mutex);
    return info != 0;
}

b8 asset_registry_at(ASSET_REGISTRY* registry, u32 index, ASSET_INFO* out_info) {
    ymutex_lock(&registry->mutex);
    return info_return(registry, index < darray_length(registry->content.entries) ? &registry->content.entries[index] : 0, out_info);
}

b8 asset_registry_get(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_INFO* out_info) {
    ymutex_lock(&registry->mutex);
    return info_return(registry, content_get(&registry->content, id), out_info);
}

b8 asset_registry_find(ASSET_REGISTRY* registry, const char* path, const char* key, ASSET_INFO* out_info) {
    ymutex_lock(&registry->mutex);
    return info_return(registry, content_find(&registry->content, path, key), out_info);
}

u32 asset_registry_folder_count(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.folders);
    ymutex_unlock(&registry->mutex);
    return count;
}

const char* asset_registry_folder_at(ASSET_REGISTRY* registry, u32 index) {
    ymutex_lock(&registry->mutex);
    const char* path = index < darray_length(registry->content.folders) ? registry->content.folders[index] : 0;
    ymutex_unlock(&registry->mutex);
    return path;
}

u32 asset_registry_conflict_count(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.conflicts);
    ymutex_unlock(&registry->mutex);
    return count;
}

b8 asset_registry_conflict_at(ASSET_REGISTRY* registry, u32 index, ASSET_CONFLICT* out_conflict) {
    ymutex_lock(&registry->mutex);
    const b8 result = index < darray_length(registry->content.conflicts);
    *out_conflict = result ? registry->content.conflicts[index] : (ASSET_CONFLICT){.path = "", .key = "", .other_path = "", .other_key = ""};
    ymutex_unlock(&registry->mutex);
    return result;
}

b8 asset_registry_footprint(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_MEMORY_FOOTPRINT* out_footprint) {
    *out_footprint = (ASSET_MEMORY_FOOTPRINT){0};
    ymutex_lock(&registry->mutex);
    const ASSET_INFO* info = content_get(&registry->content, id);
    const b8 has_index = darray_length(registry->content.footprints) != 0;
    if (info) *out_footprint = has_index ? registry->content.footprints[info - registry->content.entries] : footprint_read(info);
    const b8 result = info && (has_index || info->cooked_path[0]);
    ymutex_unlock(&registry->mutex);
    return result;
}

b8 asset_registry_footprint_for(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, ASSET_MEMORY_FOOTPRINT* out_footprint) {
    *out_footprint = (ASSET_MEMORY_FOOTPRINT){0};
    ASSET_INFO info;
    if (!asset_registry_get(registry, id, &info)) return false;
    char path[VFS_PATH_MAX];
    if (cooked_find(0, &info, target, path)) {
        info.cooked_path = path;
        *out_footprint = footprint_read(&info);
        return true;
    }
    // A block of ASTC is as large as one of BC7, and all else is the same for them.
    const b8 is_known = target == ASSET_TARGET_PC || target == ASSET_TARGET_ANDROID || target == ASSET_TARGET_QUEST;
    const b8 has_same = registry->target == ASSET_TARGET_PC || registry->target == ASSET_TARGET_ANDROID || registry->target == ASSET_TARGET_QUEST;
    return is_known && has_same && asset_registry_footprint(registry, id, out_footprint);
}

u32 asset_registry_users(ASSET_REGISTRY* registry, ASSET_ID id, ASSET_ID* out_ids, u32 max_count) {
    u32 user_count = 0;
    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.entries);
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO* info = &registry->content.entries[i];
        for (u32 d = 0; d < info->dependency_count; ++d) {
            if (!asset_id_equal(info->dependencies[d], id)) continue;
            if (user_count < max_count) out_ids[user_count] = info->id;
            ++user_count;
            break;
        }
    }
    ymutex_unlock(&registry->mutex);
    return user_count;
}

b8 asset_registry_resolve(ASSET_REGISTRY* registry, YTEXT_ASSET asset, char* out_path) {
    const char* path = asset.path ? asset.path : "";
    if (registry) ymutex_lock(&registry->mutex);
    const ASSET_INFO* info = registry ? content_get(&registry->content, asset.id) : 0;
    char texture_name[VFS_PATH_MAX];
    if (info) path = info->key[0] ? info->cooked_path : info->path;
    if (info && info->key[0] && info->type == ASSET_TYPE_TEXTURE && path[0]) {
        asset_cooked_texture_name(info->id, texture_name);
        path = texture_name;
    }
    const b8 result = path[0] && strlen(path) < VFS_PATH_MAX;
    if (result) memcpy(out_path, path, strlen(path) + 1);
    if (registry) ymutex_unlock(&registry->mutex);
    return result;
}
//END Registry
