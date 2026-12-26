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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_CHUNK_SIZE (32 * 1024)
#define INDEX_VERSION 3
#define NO_ENTRY 0xFFFFFFFFu
#define IGNORE_FILE ".yignore"

// What a scan or an index gave. Built aside, then put in place of the last one.
typedef struct CONTENT {
    LINEAR_ALLOCATOR arena;  // The texts and dependencies.
    ASSET_INFO* entries;     // darray
    ASSET_MEMORY_FOOTPRINT* footprints;  // darray, one per entry, only of an index
    // Open addressing, with indices into entries. As many slots as capacity, a power of two.
    u32* by_id;
    u32* by_path;
    u32 capacity;
} CONTENT;

struct ASSET_REGISTRY {
    YMUTEX mutex;
    E_ASSET_TARGET target;
    CONTENT content;
    u64 revision;
};

//START Content
static void content_create(CONTENT* content) {
    yzero_memory(content, sizeof(CONTENT));
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &content->arena);
    content->entries = darray_create(ASSET_INFO);
    content->footprints = darray_create(ASSET_MEMORY_FOOTPRINT);
}

static void content_destroy(CONTENT* content) {
    linear_allocator_destroy(&content->arena);
    darray_destroy(content->entries);
    darray_destroy(content->footprints);
    if (content->by_id) yfree(content->by_id);
    if (content->by_path) yfree(content->by_path);
    yzero_memory(content, sizeof(CONTENT));
}

static const char* text_keep(CONTENT* content, const char* text) {
    const u64 length = strlen(text);
    if (!length) return "";
    char* copy = linear_allocator_allocate_aligned(&content->arena, length + 1, 1);
    memcpy(copy, text, length + 1);
    return copy;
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

// Makes the tables, and takes out assets with an ID that another one has. Returns how many mistakes that were.
static u32 content_finish(CONTENT* content) {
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
        const u32* known = id_slot(content, entry.id);
        if (*known != NO_ENTRY) {
            const ASSET_INFO* other = &content->entries[*known];
            // A program may have its own version of a file of the engine, with the same ID.
            if (same_mount(other->path, entry.path)) {
                char id[UUID_TEXT_SIZE];
                asset_id_to_string(entry.id, id);
                PRINT_ERROR("'%s%s%s' and '%s%s%s' have the same ID (%s), so the second one is left out. If it is a copy, give it its own ID: zig build assets -- --new-id <file>",
                            other->path, other->key[0] ? " " : "", other->key, entry.path, is_file ? "" : " ", entry.key, id);
                ++error_count;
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
typedef struct SCAN {
    CONTENT content;
    ASSET_SCAN_RESULT result;
    b8 write_ids;
    // Kept only while scanning.
    LINEAR_ALLOCATOR arena;
    const char** files;    // darray, all files of a mount, sorted
    const char** cooked;   // darray, the names of all files in cooked://, sorted
    E_ASSET_TARGET target;
    struct DEPENDENCY_PATH* dependency_paths;  // darray
} SCAN;

// A dependency without an ID, which is looked up when all assets are known.
typedef struct DEPENDENCY_PATH {
    ASSET_ID* id;
    const char* path;
} DEPENDENCY_PATH;

typedef struct FOLDER {
    LINEAR_ALLOCATOR* arena;
    const char** names;  // darray. Folders end with '/'
    b8 is_ignored;
} FOLDER;

static const char* join(LINEAR_ALLOCATOR* arena, const char* a, const char* b, const char* c) {
    const u64 size = strlen(a) + strlen(b) + strlen(c) + 1;
    char* text = linear_allocator_allocate_aligned(arena, size, 1);
    snprintf(text, size, "%s%s%s", a, b, c);
    return text;
}

static int compare_texts(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static b8 texts_have(const char* const* texts, const char* text) {
    return bsearch(&text, texts, darray_length((void*)texts), sizeof(const char*), compare_texts) != 0;
}

static void folder_entry(const char* name, b8 is_folder, void* user) {
    FOLDER* folder = user;
    if (strcmp(name, IGNORE_FILE) == 0) folder->is_ignored = true;
    if (name[0] == '.') return;
    const char* kept = join(folder->arena, name, is_folder ? "/" : "", "");
    darray_push(folder->names, kept);
}

// path ends with '/'.
static b8 folder_scan(SCAN* scan, const char* path) {
    FOLDER folder = {.arena = &scan->arena, .names = darray_create(const char*)};
    const b8 result = filesystem_list(path, folder_entry, &folder);
    const u32 count = result && !folder.is_ignored ? (u32)darray_length(folder.names) : 0;
    for (u32 i = 0; i < count; ++i) {
        const char* name = folder.names[i];
        if (strlen(path) + strlen(name) + sizeof(ASSET_IMPORT_EXTENSION) > VFS_PATH_MAX) {
            PRINT_WARNING("The path '%s%s' is too long, it is left out.", path, name);
            continue;
        }
        const char* child = join(&scan->arena, path, name, "");
        if (child[strlen(child) - 1] == '/') {
            folder_scan(scan, child);
        } else {
            darray_push(scan->files, child);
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

// Files with a .import file.
static void source_scan(SCAN* scan, const char* path, const ASSET_FILE_TYPE* type) {
    const char* import_path = join(&scan->arena, path, ASSET_IMPORT_EXTENSION, "");
    b8 has_import = texts_have(scan->files, import_path);
    // The parts of a model may have changed, so it is read again.
    if (scan->write_ids && (!has_import || type->type == ASSET_TYPE_MODEL)) {
        b8 changed = false;
        if (!asset_id_ensure(path, &changed)) {
            ++scan->result.error_count;
            return;
        }
        scan->result.written_count += changed;
        has_import = true;
    }
    if (!has_import) {
        PRINT_DEBUG("'%s' has no ID yet.", path);
        ++scan->result.missing_count;
        return;
    }

    YTEXT* text = ytext_load(import_path, false);
    ASSET_INFO file = {.type = type->type, .path = text_keep(&scan->content, path), .key = "", .cooked_path = ""};
    if (text) file.id = ytext_get_id(ytext_root(text), "id");
    if (!asset_id_is_valid(file.id)) {
        if (text) PRINT_ERROR("'%s' has no valid ID.", import_path);
        ++scan->result.error_count;
        ytext_destroy(text);
        return;
    }
    char cooked[VFS_PATH_MAX];
    if (cooked_find(scan, &file, scan->target, cooked)) file.cooked_path = text_keep(&scan->content, cooked);
    darray_push(scan->content.entries, file);

    const YTEXT_SECTION* parts = ytext_section(text, "sub_assets");
    for (u32 i = 0; parts && i < parts->values.count; ++i) {
        const char* key = parts->values.entries[i].key;
        ASSET_INFO part = {.id = ytext_get_id(&parts->values, key), .file_id = file.id, .type = asset_key_type(key), .path = file.path, .cooked_path = ""};
        if (!asset_id_is_valid(part.id) || part.type == ASSET_TYPE_NONE) {
            PRINT_ERROR("'%s': '%s' has no valid ID or is of an unknown type.", import_path, key);
            ++scan->result.error_count;
            continue;
        }
        part.key = text_keep(&scan->content, key);
        if (cooked_find(scan, &part, scan->target, cooked)) part.cooked_path = strcmp(cooked, file.cooked_path) == 0 ? file.cooked_path : text_keep(&scan->content, cooked);
        darray_push(scan->content.entries, part);
    }
    ytext_destroy(text);
}

static void dependencies_scan(SCAN* scan, YTEXT* text, ASSET_INFO* info) {
    const YTEXT_SECTION* section = ytext_section(text, "ext_resource");
    if (!section || !section->values.count) return;
    ASSET_ID* ids = linear_allocator_allocate_aligned(&scan->content.arena, sizeof(ASSET_ID) * section->values.count, 8);
    for (u32 i = 0; i < section->values.count; ++i) {
        const YTEXT_VALUE* value = &section->values.entries[i].value;
        const YTEXT_TABLE* asset = value->type == YTEXT_TYPE_TABLE ? value->table : 0;
        ids[i] = ytext_get_id(asset, "id");
        const DEPENDENCY_PATH dependency = {&ids[i], join(&scan->arena, ytext_get_string(asset, "path", ""), "", "")};
        darray_push(scan->dependency_paths, dependency);
    }
    info->dependencies = ids;
    info->dependency_count = section->values.count;
}

// Files with their ID inside.
static void text_scan(SCAN* scan, const char* path, const ASSET_FILE_TYPE* type) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    if (!bytes || !ytext_is(bytes, size)) {
        PRINT_WARNING("'%s' has the old format, so it has no ID.", path);
        ++scan->result.missing_count;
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
            ++scan->result.missing_count;
            return;
        }
        text = asset_id_ensure(path, &changed) ? ytext_load(path, true) : 0;
        scan->result.written_count += changed;
    }
    ASSET_INFO info = {.type = type->type, .key = "", .cooked_path = ""};
    if (text) info.id = ytext_get_id(ytext_root(text), "id");
    if (asset_id_is_valid(info.id)) {
        info.path = text_keep(&scan->content, path);
        dependencies_scan(scan, text, &info);
        darray_push(scan->content.entries, info);
    } else {
        if (text) PRINT_ERROR("'%s' has no valid ID.", path);
        ++scan->result.error_count;
    }
    ytext_destroy(text);
}

static b8 mount_scan(SCAN* scan, const char* root) {
    darray_clear(scan->files);
    if (!folder_scan(scan, root)) return false;
    const u32 count = (u32)darray_length(scan->files);
    if (count) qsort(scan->files, count, sizeof(const char*), compare_texts);

    for (u32 i = 0; i < count; ++i) {
        const char* path = scan->files[i];
        const ASSET_FILE_TYPE* type = asset_file_type(path);
        if (!type) continue;
        if (type->importer) {
            source_scan(scan, path, type);
        } else {
            text_scan(scan, path, type);
        }
    }

    for (u32 i = 0; i < count; ++i) {
        const char* path = scan->files[i];
        const u64 length = strlen(path), extension_length = sizeof(ASSET_IMPORT_EXTENSION) - 1;
        if (length <= extension_length || strcmp(path + length - extension_length, ASSET_IMPORT_EXTENSION) != 0) continue;
        if (!texts_have(scan->files, without_extension(&scan->arena, path))) {
            PRINT_WARNING("'%s' belongs to a file that isn't there. A moved or renamed file has to take it along to keep its ID.", path);
        }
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
        if (content_get(&scan->content, *dependency->id)) continue;
        const ASSET_INFO* found = content_find(&scan->content, dependency->path, "");
        if (found && !asset_id_is_valid(*dependency->id)) {
            *dependency->id = found->id;
        } else {
            char id[UUID_TEXT_SIZE];
            asset_id_to_string(*dependency->id, id);
            PRINT_WARNING("An asset that another one needs is missing: '%s' (%s).", dependency->path, id);
            ++scan->result.missing_dependency_count;
        }
    }
}

static void content_replace(ASSET_REGISTRY* registry, CONTENT* content) {
    ymutex_lock(&registry->mutex);
    CONTENT old = registry->content;
    registry->content = *content;
    ++registry->revision;
    ymutex_unlock(&registry->mutex);
    content_destroy(&old);
}

u64 asset_registry_revision_get(ASSET_REGISTRY* registry) {
    ymutex_lock(&registry->mutex);
    const u64 revision = registry->revision;
    ymutex_unlock(&registry->mutex);
    return revision;
}

b8 asset_registry_scan(ASSET_REGISTRY* registry, b8 write_ids, ASSET_SCAN_RESULT* out_result) {
    SCAN scan = {.write_ids = write_ids, .target = registry->target};
    content_create(&scan.content);
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &scan.arena);
    scan.files = darray_create(const char*);
    scan.cooked = darray_create(const char*);
    scan.dependency_paths = darray_create(DEPENDENCY_PATH);

    if (vfs_mounts_same(ASSET_COOKED_MOUNT, ASSET_COOKED_MOUNT) && filesystem_exists(ASSET_COOKED_MOUNT "://")) filesystem_list(ASSET_COOKED_MOUNT "://", cooked_entry, &scan);
    const u32 cooked_count = (u32)darray_length(scan.cooked);
    if (cooked_count) qsort(scan.cooked, cooked_count, sizeof(const char*), compare_texts);
    b8 result = mount_scan(&scan, "res://");
    // A mount is the same as itself only if it is there.
    if (result && vfs_mounts_same("engine", "engine") && !vfs_mounts_same("res", "engine")) {
        scan.write_ids = false;
        result = mount_scan(&scan, "engine://");
    }
    if (result) {
        const u32 count = (u32)darray_length(scan.content.entries);
        if (count) qsort(scan.content.entries, count, sizeof(ASSET_INFO), compare_entries);
        scan.result.error_count += content_finish(&scan.content);
        scan_check(&scan);
        content_replace(registry, &scan.content);
    } else {
        PRINT_ERROR("The assets folder can't be read.");
        content_destroy(&scan.content);
    }
    linear_allocator_destroy(&scan.arena);
    darray_destroy(scan.files);
    darray_destroy(scan.cooked);
    darray_destroy(scan.dependency_paths);
    if (out_result) *out_result = scan.result;
    return result;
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

b8 asset_registry_index_write(ASSET_REGISTRY* registry, const char* path, b8 (*is_there)(const char* cooked_path, void* user), void* user) {
    INDEX_ENTRY* entries = darray_create(INDEX_ENTRY);
    ASSET_ID* dependencies = darray_create(ASSET_ID);
    char* texts = darray_create(char);
    const char end = 0;
    darray_push(texts, end);

    ymutex_lock(&registry->mutex);
    const u32 count = (u32)darray_length(registry->content.entries);
    u32 previous_path = 0;
    for (u32 i = 0; i < count; ++i) {
        const ASSET_INFO* info = &registry->content.entries[i];
        INDEX_ENTRY entry = {.id = info->id, .file_id = info->file_id, .type = (u32)info->type};
        entry.footprint = darray_length(registry->content.footprints) ? registry->content.footprints[i] : footprint_read(info);
        entry.path = index_text_add(&texts, info->path, &previous_path);
        entry.key = index_text_add(&texts, info->key, 0);
        entry.cooked_path = index_text_add(&texts, !is_there || is_there(info->cooked_path, user) ? info->cooked_path : "", 0);
        entry.first_dependency = (u32)darray_length(dependencies);
        entry.dependency_count = info->dependency_count;
        for (u32 d = 0; d < info->dependency_count; ++d) darray_push(dependencies, info->dependencies[d]);
        darray_push(entries, entry);
    }
    ymutex_unlock(&registry->mutex);

    INDEX_HEADER header = {0};
    header.resource.magic_number = RESOURCE_MAGIC;
    header.resource.resource_type = RESOURCE_TYPE_CUSTOM;
    header.resource.version = INDEX_VERSION;
    header.entry_count = count;
    header.dependency_count = (u32)darray_length(dependencies);
    header.text_size = (u32)darray_length(texts);
    const u64 entries_size = sizeof(INDEX_ENTRY) * count, dependencies_size = sizeof(ASSET_ID) * header.dependency_count;
    const u64 size = sizeof(header) + entries_size + dependencies_size + header.text_size;
    u8* bytes = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
    memcpy(bytes, &header, sizeof(header));
    if (count) memcpy(bytes + sizeof(header), entries, entries_size);
    if (dependencies_size) memcpy(bytes + sizeof(header) + entries_size, dependencies, dependencies_size);
    memcpy(bytes + sizeof(header) + entries_size + dependencies_size, texts, header.text_size);
    const b8 result = filesystem_write_file(path, bytes, size);
    yfree(bytes);
    darray_destroy(entries);
    darray_destroy(dependencies);
    darray_destroy(texts);
    return result;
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
    content_finish(&content);
    content_replace(registry, &content);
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
        info->cooked_path = info != file && strcmp(path, file->cooked_path) == 0 ? file->cooked_path : text_keep(content, path);
    }
    ymutex_unlock(&registry->mutex);
}

void asset_registry_destroy(ASSET_REGISTRY* registry) {
    if (!registry) return;
    content_destroy(&registry->content);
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
