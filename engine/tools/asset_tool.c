// Works on the assets folder without the engine. `zig build assets` and builds for phones and the web run it.
//   asset_tool <folder> [--target=pc]    Gives files without an ID one, and new parts of models theirs. Then cooks what changed
//                                        into .ywmaa/cache/assets beside the folder
//   asset_tool <folder> --check          Only looks whether something is missing or wrong
//   asset_tool <folder> --no-app         Makes it an assets folder again, after an app was put there: removes asset_index.bin
//   asset_tool <folder> --new-id <file>  Gives a file and its parts new IDs, after it was copied together with them
//   asset_tool <folder> --app <folder> --target=android [--manifest <file>]
//                                        Cooks as above, and writes what an app has besides its assets: cooked/,
//                                        asset_index.bin, the list of all assets in place of the .import files, and
//                                        asset_manifest.txt, which is the given file with these files added. Leaves the
//                                        assets as they are. With --cooked-only for an app without importers, which gets no
//                                        sources: all that it needs is in cooked/ then

#include "assets/asset_cooker.h"
#include "assets/asset_import.h"
#include "assets/asset_pak_writer.h"
#include "assets/asset_registry.h"
#include "core/logger.h"
#define YMEMORY_NO_DEBUG_MACROS
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "core/ythread.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "platform/platform.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef YPLATFORM_WINDOWS
#include <windows.h>
#else
#include <unistd.h>
#endif

//START What the shared files need from the engine.
void log_output(E_LOG_LEVEL level, const char* message, ...) {
    if (level > LOG_LEVEL_INFO) return;
    // Written at once, as several threads do it.
    char line[4096];
    va_list arguments;
    va_start(arguments, message);
    vsnprintf(line, sizeof(line), message, arguments);
    va_end(arguments);
    fprintf(stderr, "%s\n", line);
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

b8 ymutex_create(YMUTEX* out_mutex) {
    out_mutex->internal_data = calloc(1, sizeof(pthread_mutex_t));
    return out_mutex->internal_data && pthread_mutex_init(out_mutex->internal_data, 0) == 0;
}
void ymutex_destroy(YMUTEX* mutex) {
    pthread_mutex_destroy(mutex->internal_data);
    free(mutex->internal_data);
}
b8 ymutex_lock(YMUTEX* mutex) { return pthread_mutex_lock(mutex->internal_data) == 0; }
b8 ymutex_unlock(YMUTEX* mutex) { return pthread_mutex_unlock(mutex->internal_data) == 0; }

typedef struct THREAD {
    pthread_t handle;
    PFN_THREAD_START start;
    void* params;
} THREAD;
static void* thread_run(void* user) {
    THREAD* thread = user;
    thread->start(thread->params);
    return 0;
}
b8 ythread_create(PFN_THREAD_START start, void* params, b8 auto_detach, YTHREAD* out_thread) {
    (void)auto_detach;
    THREAD* thread = calloc(1, sizeof(THREAD));
    if (!thread) return false;
    *thread = (THREAD){.start = start, .params = params};
    out_thread->internal_data = thread;
    if (pthread_create(&thread->handle, 0, thread_run, thread) == 0) return true;
    free(thread);
    return false;
}
b8 ythread_join(YTHREAD* thread) {
    THREAD* data = thread->internal_data;
    const b8 result = pthread_join(data->handle, 0) == 0;
    free(data);
    return result;
}
i32 platform_get_processor_count(void) {
#ifdef YPLATFORM_WINDOWS
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return (i32)info.dwNumberOfProcessors;
#else
    return (i32)sysconf(_SC_NPROCESSORS_ONLN);
#endif
}
//END

static int usage(void) {
    fprintf(stderr, "Usage: asset_tool <folder> [--target=pc|android|quest|web|headless] [--check | --no-app | --new-id <file in the folder> | --pack [out.ypak] [--out <file.ypak>] [--scene <res://...>] [--all-assets] [--include-sources] [--no-compress] | --app <folder> [--cooked-only] [--manifest <file>]]\n");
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
    filesystem_list("app://cooked", cooked_name, &list);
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
        snprintf(path, sizeof(path), "app://cooked/%s", list.names[i]);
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

static void app_path(const char* cooked_path, char out_path[VFS_PATH_MAX]) {
    snprintf(out_path, VFS_PATH_MAX, "app://cooked/%s", cooked_path + sizeof("cooked://") - 1);
}

static b8 app_has(const char* cooked_path, void* user) {
    (void)user;
    char path[VFS_PATH_MAX];
    app_path(cooked_path, path);
    return cooked_path[0] && filesystem_exists(path);
}

static b8 app_copy(const char* cooked_path) {
    char path[VFS_PATH_MAX];
    app_path(cooked_path, path);
    return asset_cooked_copy(cooked_path, path);
}

static b8 is_picture_file(const char* path) {
    const char* extension = strrchr(path, '.');
    return extension && (strcmp(extension, ".png") == 0 || strcmp(extension, ".jpg") == 0 || strcmp(extension, ".webp") == 0);
}

// The file itself, at its place.
static b8 source_copy(const char* path) {
    char app[VFS_PATH_MAX];
    snprintf(app, sizeof(app), "app://%s", strstr(path, "://") + 3);
    u64 size = 0;
    u8* bytes = filesystem_read_file(path, &size);
    const b8 result = bytes && filesystem_write_file(app, bytes, size);
    if (bytes) yfree(bytes);
    return result;
}

// A model with its materials and pictures, or a texture. Apps with importers have the sources too, so they get only those
// textures for which that saves time.
static b8 app_asset_copy(const ASSET_INFO* info, b8 is_cooked_only) {
    COOKED_FILE file;
    if (!asset_cooked_open(info->cooked_path, info->type == ASSET_TYPE_MODEL, &file)) return false;
    b8 ok = true;
    if (info->type == ASSET_TYPE_TEXTURE) {
        const u8* bytes;
        const COOKED_TEXTURE* texture = asset_cooked_texture(&file, &bytes);
        const b8 is_needed = is_cooked_only || (texture && (texture->flags & COOKED_TEXTURE_FLIPPED));
        // On the web, the page itself shows pictures of the UI, by their path.
        const b8 is_shown_by_page = is_cooked_only && texture && (texture->flags & COOKED_TEXTURE_FILE) && texture->mip_levels == 1;
        asset_cooked_close(&file);
        if (is_shown_by_page) return source_copy(info->path);
        return !is_needed || app_copy(info->cooked_path);
    }
    for (u32 i = 0; ok && i < file.header->output_count; ++i) {
        const char* output = asset_cooked_text(&file, file.outputs[i]);
        if (!is_cooked_only || !is_picture_file(output)) ok = app_copy(output);
    }
    asset_cooked_close(&file);
    return ok && app_copy(info->cooked_path);
}

static int app_write(const char* folder, E_ASSET_TARGET target, b8 is_cooked_only, const char* manifest) {
    if (!vfs_mount("app", folder, false)) return 1;
    ASSET_REGISTRY* registry = asset_registry_create();
    asset_registry_target_set(registry, target);
    ASSET_COOK_RESULT result = {0};
    if (!asset_registry_scan(registry, false, 0)) return 1;
    ASSET_COOKER* cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = registry, .target = target});
    // An app can still be built with a mistake in the assets, which the log shows.
    asset_cook_all(cooker, &result);
    b8 ok = true;
    const u32 count = asset_registry_count(registry);
    for (u32 i = 0; ok && i < count; ++i) {
        ASSET_INFO info;
        if (asset_registry_at(registry, i, &info) && !info.key[0] && info.cooked_path[0]) ok = app_asset_copy(&info, is_cooked_only);
    }
    if (!ok) fprintf(stderr, "asset_tool: the cooked files can't be copied into the app.\n");
    ok = ok && asset_registry_index_write(registry, "app://asset_index.bin", app_has, 0) && (!manifest || manifest_write(manifest));
    asset_cooker_destroy(cooker);
    asset_registry_destroy(registry);
    return ok ? 0 : 1;
}

int main(int argument_count, char** arguments) {
    if (argument_count < 2 || arguments[1][0] == '-') return usage();
    const char* folder = arguments[1];
    const char *new_id = 0, *app = 0, *manifest = 0, *pak_out = 0;
    const char* scenes[64];
    u32 scene_count = 0;
    b8 is_check = false, is_cooked_only = false, is_no_app = false, is_pack = false;
    b8 include_sources = false, compress = true, pack_all = false;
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
        } else if (strcmp(option, "--no-app") == 0) {
            is_no_app = true;
        } else if (strcmp(option, "--cooked-only") == 0) {
            is_cooked_only = true;
        } else if (strcmp(option, "--manifest") == 0 && value) {
            manifest = value, ++i;
        } else if (strcmp(option, "--pack") == 0) {
            is_pack = true;
            if (value && value[0] != '-') pak_out = value, ++i;
        } else if (strcmp(option, "--out") == 0 && value) {
            pak_out = value, ++i;
        } else if (strcmp(option, "--scene") == 0 && value) {
            if (scene_count < 64) scenes[scene_count++] = value;
            ++i;
        } else if (strcmp(option, "--all-assets") == 0) {
            pack_all = true;
        } else if (strcmp(option, "--include-sources") == 0) {
            include_sources = true;
        } else if (strcmp(option, "--no-compress") == 0) {
            compress = false;
        } else {
            return usage();
        }
    }
    if (is_check + is_no_app + (new_id != 0) + (app != 0) + is_pack > 1 || ((manifest || is_cooked_only) && !app)) return usage();
    // As in a project: the cache is beside the assets.
    char cooked[VFS_PATH_MAX];
    const char* slash = strrchr(folder, '/');
    if (snprintf(cooked, sizeof(cooked), "%.*s.ywmaa/cache/assets", slash ? (i32)(slash - folder) + 1 : 0, folder) >= (i32)sizeof(cooked)) return 1;
    if (is_pack) {
        char default_out[VFS_PATH_MAX];
        if (!pak_out) {
            snprintf(default_out, sizeof(default_out), "%.*s.ywmaa/export/game.%s.ypak", slash ? (i32)(slash - folder) + 1 : 0, folder, asset_target_name(target));
            pak_out = default_out;
        }
        const ASSET_PAK_CONFIG cfg = {
            .assets_folder = folder,
            .cooked_folder = cooked,
            .output_path = pak_out,
            .target = target,
            .scene_paths = scene_count ? scenes : 0,
            .scene_count = scene_count,
            .cooked_only = !include_sources,
            .compress = compress,
            .include_engine_baseline = true,
            .pack_all_assets = pack_all,
        };
        return asset_pak_write(&cfg, 0) ? 0 : 1;
    }
    if (!is_check && !new_id && !app && !is_no_app) return asset_cook_folder(folder, cooked, target) ? 0 : 1;

    if (!vfs_mount("res", folder, !new_id && !is_no_app)) return 1;
    if (is_check) return check();
    if (is_no_app) return !filesystem_exists(ASSET_INDEX_PATH) || filesystem_remove(ASSET_INDEX_PATH) ? 0 : 1;
    if (app) return vfs_mount("cooked", cooked, false) ? app_write(app, target, is_cooked_only, manifest) : 1;
    char path[VFS_PATH_MAX];
    if (!path_in_folder(folder, new_id, path) || !asset_id_renew(path)) return 1;
    fprintf(stderr, "'%s' has new IDs.\n", path);
    return 0;
}
