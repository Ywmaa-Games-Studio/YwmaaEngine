// Works on the assets folder without the engine. `zig build assets` and builds for phones and the web run it.
//   asset_tool <folder> [--target=pc]    Gives files without an ID one, and new parts of models theirs. Then cooks what changed
//                                        into .ywmaa/cache/assets beside the folder
//   asset_tool <folder> --check          Only looks whether something is missing or wrong
//   asset_tool <folder> --new-id <file>  Gives a file and its parts new IDs, after it was copied together with them
//   asset_tool <folder> --app <folder> --target=android [--manifest <file>]
//                                        Writes what an app has besides its assets: cooked/, asset_index.bin, the list of all
//                                        assets in place of the .import files, and asset_manifest.txt, which is the given file
//                                        with these files added. Leaves the assets as they are

#include "assets/asset_cooker.h"
#include "assets/asset_import.h"
#include "assets/asset_registry.h"
#include "core/logger.h"
#define YMEMORY_NO_DEBUG_MACROS
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "platform/platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "vendor/stb_image.h"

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

f64 platform_get_absolute_time(void) {
    struct timespec now;
    timespec_get(&now, TIME_UTC);
    return (f64)now.tv_sec + (f64)now.tv_nsec * 1e-9;
}

// There is only one thread.
b8 ymutex_create(YMUTEX* out_mutex) { return out_mutex != 0; }
void ymutex_destroy(YMUTEX* mutex) { (void)mutex; }
b8 ymutex_lock(YMUTEX* mutex) { return mutex != 0; }
b8 ymutex_unlock(YMUTEX* mutex) { return mutex != 0; }
//END

static int usage(void) {
    fprintf(stderr, "Usage: asset_tool <folder> [--target=pc|android|quest|web|headless] [--check | --new-id <file in the folder> | --app <folder> [--manifest <file>]]\n");
    return 1;
}

// "assets/textures/a.png" and "textures/a.png" are both "res://textures/a.png".
static b8 path_in_folder(const char* folder, const char* file, char out_path[VFS_PATH_MAX]) {
    const u64 length = strlen(folder);
    if (strncmp(file, folder, length) == 0 && (file[length] == '/' || file[length] == '\\')) file += length + 1;
    return snprintf(out_path, VFS_PATH_MAX, "%s%s", vfs_path_is(file) ? "" : "res://", file) < VFS_PATH_MAX;
}

static int check(void) {
    ASSET_REGISTRY* registry = asset_registry_create();
    ASSET_SCAN_RESULT result;
    if (!asset_registry_scan(registry, false, &result)) return 1;
    if (result.missing_count) fprintf(stderr, "%u assets have no ID yet: run `zig build assets`, and commit the files it writes.\n", result.missing_count);
    asset_registry_destroy(registry);
    return !result.error_count && !result.missing_count && !result.missing_dependency_count ? 0 : 1;
}

typedef struct COOKED_LIST {
    char* names[4096];
    u32 count;
} COOKED_LIST;

static void cooked_name(const char* name, b8 is_folder, void* user) {
    COOKED_LIST* list = user;
    if (is_folder || list->count == 4096) return;
    list->names[list->count] = yallocate(strlen(name) + 1, MEMORY_TAG_STRING);
    strcpy(list->names[list->count++], name);
}

static int compare_names(const void* a, const void* b) {
    return strcmp(*(char* const*)a, *(char* const*)b);
}

// The first line says which build it is: the app unpacks its files again if it is another one. What the cooker makes can
// change without the sources, so it goes into that line.
static b8 manifest_write(const char* base_path) {
    static COOKED_LIST list;
    filesystem_list("cooked://", cooked_name, &list);
    if (list.count) qsort(list.names, list.count, sizeof(char*), compare_names);
    if (list.count == 4096) {
        fprintf(stderr, "asset_tool: there are too many cooked files.\n");
        return false;
    }
    u64 base_size = 0;
    char* base = filesystem_read_file(base_path, &base_size);
    const char* line_end = base ? strchr(base, '\n') : 0;
    FILE_HANDLE file;
    if (!line_end || !filesystem_open("app://asset_manifest.txt", FILE_MODE_WRITE, true, &file)) return false;
    u64 hash = 0xcbf29ce484222325ULL, written = 0;
    for (u32 i = 0; i < list.count; ++i) {
        char path[VFS_PATH_MAX];
        snprintf(path, sizeof(path), "cooked://%s", list.names[i]);
        u64 size = 0;
        u8* bytes = filesystem_read_file(path, &size);
        for (u64 b = 0; bytes && b < size; ++b) hash = (hash ^ bytes[b]) * 0x100000001b3ULL;
        if (bytes) yfree(bytes);
    }
    char text[VFS_PATH_MAX];
    snprintf(text, sizeof(text), " %016llx", (unsigned long long)hash);
    b8 ok = filesystem_write(&file, (u64)(line_end - base), base, &written) && filesystem_write(&file, strlen(text), text, &written) &&
            filesystem_write(&file, strlen(line_end), line_end, &written) && filesystem_write_line(&file, "asset_index.bin");
    for (u32 i = 0; ok && i < list.count; ++i) {
        snprintf(text, sizeof(text), "cooked/%s", list.names[i]);
        ok = filesystem_write_line(&file, text);
        yfree(list.names[i]);
    }
    filesystem_close(&file);
    yfree(base);
    return ok;
}

static int app_write(const char* folder, E_ASSET_TARGET target, const char* manifest) {
    char cooked[VFS_PATH_MAX];
    if (snprintf(cooked, sizeof(cooked), "%s/cooked", folder) >= (i32)sizeof(cooked) || !vfs_mount("app", folder, false) || !vfs_mount("cooked", cooked, false)) return 1;
    ASSET_REGISTRY* registry = asset_registry_create();
    asset_registry_target_set(registry, target);
    ASSET_COOK_RESULT result = {0};
    if (!asset_registry_scan(registry, false, 0)) return 1;
    ASSET_COOKER* cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = registry, .target = target, .is_for_app = true});
    // An app can still be built with a mistake in the assets, which the log shows.
    asset_cook_all(cooker, &result);
    const b8 ok = asset_registry_index_write(registry, "app://asset_index.bin") && (!manifest || manifest_write(manifest));
    asset_cooker_destroy(cooker);
    asset_registry_destroy(registry);
    return ok ? 0 : 1;
}

int main(int argument_count, char** arguments) {
    if (argument_count < 2 || arguments[1][0] == '-') return usage();
    const char* folder = arguments[1];
    const char *new_id = 0, *app = 0, *manifest = 0;
    b8 is_check = false;
    E_ASSET_TARGET target = ASSET_TARGET_PC;
    for (int i = 2; i < argument_count; ++i) {
        const char* option = arguments[i];
        const char* value = i + 1 < argument_count ? arguments[i + 1] : 0;
        if (strcmp(option, "--check") == 0) {
            is_check = true;
        } else if (strncmp(option, "--target=", 9) == 0) {
            if (!asset_target_from_name(option + 9, &target)) return usage();
        } else if (strcmp(option, "--new-id") == 0 && value) {
            new_id = value, ++i;
        } else if (strcmp(option, "--app") == 0 && value) {
            app = value, ++i;
        } else if (strcmp(option, "--manifest") == 0 && value) {
            manifest = value, ++i;
        } else {
            return usage();
        }
    }
    if (is_check + (new_id != 0) + (app != 0) > 1 || (manifest && !app)) return usage();
    if (!is_check && !new_id && !app) {
        // As in a project: the cache is beside the assets.
        char cooked[VFS_PATH_MAX];
        const char* slash = strrchr(folder, '/');
        if (snprintf(cooked, sizeof(cooked), "%.*s.ywmaa/cache/assets", slash ? (i32)(slash - folder) + 1 : 0, folder) >= (i32)sizeof(cooked)) return 1;
        return asset_cook_folder(folder, cooked, target) ? 0 : 1;
    }

    if (!vfs_mount("res", folder, new_id == 0)) return 1;
    if (is_check) return check();
    if (app) return app_write(app, target, manifest);
    char path[VFS_PATH_MAX];
    if (!path_in_folder(folder, new_id, path) || !asset_id_renew(path)) return 1;
    fprintf(stderr, "'%s' has new IDs.\n", path);
    return 0;
}
