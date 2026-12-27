#include "shader_cache.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FILE_MAGIC 0x43485359u  // "YSHC"
#define SOURCE_ENDING ".spv"
#define DEVICE_ENDING ".pipelines"

typedef struct FILE_HEADER {
    u32 magic;
    u32 version;
    CONTENT_HASH key;
    CONTENT_HASH content;  // Of the bytes behind this.
    u64 size;              // Of them.
} FILE_HEADER;
STATIC_ASSERT(sizeof(FILE_HEADER) == 48, "The header has gaps.");

//START Keys
static CONTENT_HASH text_add(CONTENT_HASH hash, const char* text) {
    return content_hash_add(hash, text, strlen(text));
}

CONTENT_HASH shader_cache_source_key(const SHADER_CACHE_SOURCE* source) {
    const u32 numbers[] = {SHADER_CACHE_VERSION, source->stage, source->spirv_minor};
    CONTENT_HASH key = content_hash_add(content_hash_start(), numbers, sizeof(numbers));
    key = text_add(key, source->compiler);
    key = text_add(key, source->entry_point);
    key = content_hash_add(key, source->bindings, source->bindings_size);
    return text_add(key, source->text);
}

CONTENT_HASH shader_cache_device_key(const SHADER_CACHE_DEVICE* device) {
    // The same driver can be there for programs of 32 and of 64 bits.
    const u32 numbers[] = {SHADER_CACHE_VERSION, device->vendor, device->device, device->driver_version, (u32)sizeof(void*)};
    const CONTENT_HASH key = content_hash_add(content_hash_start(), numbers, sizeof(numbers));
    return content_hash_add(key, device->cache_id, sizeof(device->cache_id));
}

void shader_cache_source_path(CONTENT_HASH key, char out_path[SHADER_CACHE_PATH_MAX]) {
    snprintf(out_path, SHADER_CACHE_PATH_MAX, SHADER_CACHE_FOLDER "/%016llx%016llx" SOURCE_ENDING, (unsigned long long)key.hi, (unsigned long long)key.lo);
}

void shader_cache_device_path(const SHADER_CACHE_DEVICE* device, char out_path[SHADER_CACHE_PATH_MAX]) {
    snprintf(out_path, SHADER_CACHE_PATH_MAX, SHADER_CACHE_FOLDER "/%08x_%08x" DEVICE_ENDING, device->vendor, device->device);
}
//END Keys

//START Files
void* shader_cache_read(const char* path, CONTENT_HASH key, u64* out_size) {
    *out_size = 0;
    u64 size = 0;
    i64 modified = 0;
    // Asked first, because that it isn't there is no error.
    if (!filesystem_file_info(path, &size, &modified) || size <= sizeof(FILE_HEADER)) return 0;
    u8* bytes = filesystem_read_file(path, &size);
    if (!bytes) return 0;
    FILE_HEADER header;
    b8 is_good = size > sizeof(header);
    if (is_good) {
        memcpy(&header, bytes, sizeof(header));
        is_good = header.magic == FILE_MAGIC && header.version == SHADER_CACHE_VERSION && header.size == size - sizeof(header) &&
                  content_hash_same(header.key, key) &&
                  content_hash_same(header.content, content_hash_add(content_hash_start(), bytes + sizeof(header), header.size));
    }
    if (!is_good) {
        yfree(bytes);
        return 0;
    }
    memmove(bytes, bytes + sizeof(header), header.size);
    *out_size = header.size;
    return bytes;
}

b8 shader_cache_write(const char* path, CONTENT_HASH key, const void* bytes, u64 size) {
    const FILE_HEADER header = {
        .magic = FILE_MAGIC, .version = SHADER_CACHE_VERSION, .key = key, .content = content_hash_add(content_hash_start(), bytes, size), .size = size};
    u8* file = yallocate(sizeof(header) + size, MEMORY_TAG_RENDERER);
    memcpy(file, &header, sizeof(header));
    memcpy(file + sizeof(header), bytes, size);
    const b8 is_written = filesystem_write_file(path, file, sizeof(header) + size);
    yfree(file);
    if (!is_written) PRINT_WARNING("Shaders can't be kept in '%s', so the next start makes them again.", path);
    return is_written;
}

b8 shader_cache_pipelines_fit(const void* bytes, u64 size, const SHADER_CACHE_DEVICE* device) {
    // VkPipelineCacheHeaderVersionOne: its size, its version (1), vendor, device and the ID.
    u32 header[4];
    if (size < sizeof(header) + sizeof(device->cache_id)) return false;
    memcpy(header, bytes, sizeof(header));
    return header[0] >= sizeof(header) + sizeof(device->cache_id) && header[0] <= size && header[1] == 1 && header[2] == device->vendor &&
           header[3] == device->device && memcmp((const u8*)bytes + sizeof(header), device->cache_id, sizeof(device->cache_id)) == 0;
}
//END Files

//START Cleaning up
typedef struct ENTRY {
    char path[SHADER_CACHE_PATH_MAX];
    i64 modified;
} ENTRY;

typedef struct SEARCH {
    ENTRY* entries;  // darray
    b8 is_all;       // Pipelines too, and not only SPIR-V.
} SEARCH;

static b8 ends_with(const char* text, const char* ending) {
    const u64 length = strlen(text), ending_length = strlen(ending);
    return length > ending_length && strcmp(text + length - ending_length, ending) == 0;
}

static b8 entry_visit(const FILESYSTEM_ENTRY* file, void* user) {
    SEARCH* search = user;
    if (file->is_folder || !(ends_with(file->name, SOURCE_ENDING) || (search->is_all && ends_with(file->name, DEVICE_ENDING)))) return true;
    ENTRY entry = {.modified = file->modified};
    const i32 length = snprintf(entry.path, sizeof(entry.path), SHADER_CACHE_FOLDER "/%s", file->name);
    if (length > 0 && length < (i32)sizeof(entry.path)) darray_push(search->entries, entry);
    return true;
}

static i32 entry_compare(const void* a, const void* b) {
    const ENTRY *entry_a = a, *entry_b = b;
    if (entry_a->modified != entry_b->modified) return entry_a->modified < entry_b->modified ? -1 : 1;
    return strcmp(entry_a->path, entry_b->path);
}

static void entries_remove(b8 is_all, u32 files_max) {
    SEARCH search = {.entries = darray_create(ENTRY), .is_all = is_all};
    filesystem_visit(SHADER_CACHE_FOLDER, entry_visit, &search);
    const u32 count = (u32)darray_length(search.entries);
    if (count > files_max) {
        qsort(search.entries, count, sizeof(ENTRY), entry_compare);
        for (u32 i = 0; i < count - files_max; ++i) filesystem_remove(search.entries[i].path);
    }
    darray_destroy(search.entries);
}

void shader_cache_trim(u32 files_max) {
    entries_remove(false, files_max);
}

void shader_cache_clear(void) {
    entries_remove(true, 0);
}
//END Cleaning up
