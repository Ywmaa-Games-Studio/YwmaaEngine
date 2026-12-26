#include "file_watch.h"

#include "core/engine.h"
#include "core/event.h"
#include "core/ymemory.h"
#include "io/vfs.h"
#include "platform/platform.h"

#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#define SECONDS_BETWEEN_LOOKS 0.25

typedef struct WATCHED {
    u32 id;  // 0: free
    char* path;
    FILE_LOOK known;
    FILE_LOOK last;
} WATCHED;

static WATCHED* watched;
static u32 watched_count, watched_capacity;
static u32 last_id;
static f64 last_time;

FILE_LOOK file_look_get(const char* path) {
    FILE_LOOK look = {0};
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return look;
        path = system_path;
    }
#ifdef _WIN32
    wchar_t wide[VFS_PATH_MAX + 64];
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, VFS_PATH_MAX + 64)) return look;
    if (!GetFileAttributesExW(wide, GetFileExInfoStandard, &info)) return look;
    look.exists = true;
    look.size = (u64)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    look.modified = (u64)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime;
#else
    struct stat info;
    if (stat(path, &info) != 0) return look;
    look.exists = true;
    look.size = (u64)info.st_size;
#ifdef __APPLE__
    look.modified = (u64)info.st_mtimespec.tv_sec * 1000000000ULL + (u64)info.st_mtimespec.tv_nsec;
#else
    look.modified = (u64)info.st_mtim.tv_sec * 1000000000ULL + (u64)info.st_mtim.tv_nsec;
#endif
#endif
    return look;
}

b8 file_look_is_same(FILE_LOOK a, FILE_LOOK b) {
    return a.exists == b.exists && a.size == b.size && a.modified == b.modified;
}

u32 file_watch_add(const char* path) {
    u32 index = 0;
    while (index < watched_count && watched[index].id) ++index;
    if (index == watched_capacity) {
        const u32 capacity = watched_capacity ? watched_capacity * 2 : 16;
        watched = yreallocate(watched, sizeof(WATCHED) * watched_capacity, sizeof(WATCHED) * capacity, MEMORY_TAG_ARRAY);
        watched_capacity = capacity;
    }
    if (index == watched_count) ++watched_count;
    const u64 size = strlen(path) + 1;
    WATCHED* added = &watched[index];
    *added = (WATCHED){.id = ++last_id ? last_id : ++last_id, .path = yallocate(size, MEMORY_TAG_STRING)};
    memcpy(added->path, path, size);
    added->known = added->last = file_look_get(path);
    return added->id;
}

static WATCHED* find(u32 watch) {
    for (u32 i = 0; i < watched_count && watch; ++i) {
        if (watched[i].id == watch) return &watched[i];
    }
    return 0;
}

void file_watch_remove(u32 watch) {
    WATCHED* gone = find(watch);
    if (!gone) return;
    yfree(gone->path);
    *gone = (WATCHED){0};
    while (watched_count && !watched[watched_count - 1].id) --watched_count;
}

void file_watch_accept(u32 watch) {
    WATCHED* file = find(watch);
    if (file) file->known = file->last = file_look_get(file->path);
}

void file_watch_update(void) {
    if (!watched_count) return;
    const f64 now = platform_get_absolute_time();
    if (now - last_time < SECONDS_BETWEEN_LOOKS) return;
    last_time = now;
    // The listeners can add and remove some.
    for (u32 i = 0; i < watched_count; ++i) {
        if (!watched[i].id) continue;
        const FILE_LOOK look = file_look_get(watched[i].path);
        const b8 is_settled = file_look_is_same(look, watched[i].last);
        watched[i].last = look;
        if (!is_settled || file_look_is_same(look, watched[i].known)) continue;
        watched[i].known = look;
        EVENT_CONTEXT context = {0};
        context.data.u32[0] = watched[i].id;
        event_fire(EVENT_CODE_FILE_CHANGED, 0, context);
        engine_request_redraw();
    }
}

void file_watch_stop(void) {
    for (u32 i = 0; i < watched_count; ++i) {
        if (watched[i].id) yfree(watched[i].path);
    }
    if (watched) yfree(watched);
    watched = 0;
    watched_count = watched_capacity = 0;
}
