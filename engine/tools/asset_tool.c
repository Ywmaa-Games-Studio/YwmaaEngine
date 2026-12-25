// Works on the assets folder without the engine. `zig build assets` and builds for phones and the web run it.
//   asset_tool <folder>                  Gives files without an ID one, and new parts of models theirs
//   asset_tool <folder> --check          Only looks whether something is missing or wrong
//   asset_tool <folder> --index <file>   Writes the list of all assets that apps have in place of the .import files
//   asset_tool <folder> --new-id <file>  Gives a file and its parts new IDs, after it was copied together with them
// Step 3 of docs/roadmap-assets.md adds the cooking.

#include "assets/asset_import.h"
#include "assets/asset_registry.h"
#include "core/logger.h"
#define YMEMORY_NO_DEBUG_MACROS
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "io/vfs.h"
#include "platform/platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START What the shared files need from the engine.
void log_output(E_LOG_LEVEL level, const char* message, ...) {
    if (level > LOG_LEVEL_INFO) return;
    va_list arguments;
    va_start(arguments, message);
    vfprintf(stderr, message, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}
void* yzero_memory(void* block, u64 size) { return memset(block, 0, size); }
void* ycopy_memory(void* dest, const void* source, u64 size) { return memcpy(dest, source, size); }
void* yset_memory(void* dest, i32 value, u64 size) { return memset(dest, value, size); }

// Each block begins with 16 bytes for its size, which keeps it aligned to 16.
void* yallocate(u64 size, E_MEMORY_TAG tag) {
    (void)tag;
    u8* block = calloc(1, size + 16);
    if (!block) {
        fprintf(stderr, "asset_tool: not enough memory.\n");
        exit(1);
    }
    return block + 16;
}
void* yallocate_aligned(u64 size, u16 alignment, E_MEMORY_TAG tag) {
    (void)alignment;
    return yallocate(size, tag);
}
void yfree(void* block) {
    if (block) free((u8*)block - 16);
}
void* yreallocate(void* block, u64 old_size, u64 new_size, E_MEMORY_TAG tag) {
    void* new_block = yallocate(new_size, tag);
    if (block) memcpy(new_block, block, old_size < new_size ? old_size : new_size);
    yfree(block);
    return new_block;
}
void* yreallocate_aligned(void* block, u64 old_size, u64 new_size, u16 alignment, E_MEMORY_TAG tag) {
    (void)alignment;
    return yreallocate(block, old_size, new_size, tag);
}

void* yallocate_aligned_debug(u64 size, u16 alignment, E_MEMORY_TAG tag, const char* file, u32 line) {
    (void)file;
    (void)line;
    return yallocate_aligned(size, alignment, tag);
}
void yallocate_report(u64 size, E_MEMORY_TAG tag) { (void)size, (void)tag; }
void yfree_report(u64 size, E_MEMORY_TAG tag) { (void)size, (void)tag; }
void* platform_allocate(u64 size, b8 aligned) {
    (void)aligned;
    return yallocate(size, MEMORY_TAG_UNKNOWN);
}
void platform_free(void* block, b8 aligned) {
    (void)aligned;
    yfree(block);
}

// There is only one thread.
b8 ymutex_create(YMUTEX* out_mutex) { return out_mutex != 0; }
void ymutex_destroy(YMUTEX* mutex) { (void)mutex; }
b8 ymutex_lock(YMUTEX* mutex) { return mutex != 0; }
b8 ymutex_unlock(YMUTEX* mutex) { return mutex != 0; }
//END

static int usage(void) {
    fprintf(stderr, "Usage: asset_tool <folder> [--check | --index <file> | --new-id <file in the folder>]\n");
    return 1;
}

// "assets/textures/a.png" and "textures/a.png" are both "res://textures/a.png".
static b8 path_in_folder(const char* folder, const char* file, char out_path[VFS_PATH_MAX]) {
    const u64 length = strlen(folder);
    if (strncmp(file, folder, length) == 0 && (file[length] == '/' || file[length] == '\\')) file += length + 1;
    return snprintf(out_path, VFS_PATH_MAX, "%s%s", vfs_path_is(file) ? "" : "res://", file) < VFS_PATH_MAX;
}

int main(int argument_count, char** arguments) {
    const char* option = argument_count > 2 ? arguments[2] : "";
    const b8 is_check = strcmp(option, "--check") == 0, is_index = strcmp(option, "--index") == 0, is_new_id = strcmp(option, "--new-id") == 0;
    if (argument_count < 2 || (option[0] && !is_check && !is_index && !is_new_id) || argument_count != (is_index || is_new_id ? 4 : option[0] ? 3 : 2)) return usage();
    if (!vfs_mount("res", arguments[1], is_check || is_index)) return 1;

    if (is_new_id) {
        char path[VFS_PATH_MAX];
        if (!path_in_folder(arguments[1], arguments[3], path) || !asset_id_renew(path)) return 1;
        fprintf(stderr, "'%s' has new IDs.\n", path);
        return 0;
    }

    ASSET_REGISTRY* registry = asset_registry_create();
    ASSET_SCAN_RESULT result;
    if (!asset_registry_scan(registry, !is_check && !is_index, &result)) return 1;
    b8 ok = !result.error_count;
    if (is_check) {
        if (result.missing_count) fprintf(stderr, "%u assets have no ID yet: run `zig build assets`, and commit the files it writes.\n", result.missing_count);
        ok = ok && !result.missing_count && !result.missing_dependency_count;
    } else if (is_index) {
        // An app can still be built with a mistake in the assets, which the log shows.
        ok = asset_registry_index_write(registry, arguments[3]);
    } else {
        fprintf(stderr, "Assets: %u files with %u parts. %u files written.\n", result.file_count, result.part_count, result.written_count);
    }
    asset_registry_destroy(registry);
    return ok ? 0 : 1;
}
