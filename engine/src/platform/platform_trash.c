#include "platform_trash.h"

#include "core/logger.h"
#include "io/vfs.h"

#if defined(YPLATFORM_WINDOWS)
#include <windows.h>
#include <shellapi.h>
#elif defined(__APPLE__)
// In platform_macos.m, as only Objective-C can ask for it.
b8 macos_trash(const char* path);
#elif !defined(YPLATFORM_ANDROID) && !defined(YPLATFORM_WEB)
#define TRASH_FREEDESKTOP 1
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

#ifdef TRASH_FREEDESKTOP
#define TRASH_PATH_MAX 4096

typedef struct TRASH {
    char folder[TRASH_PATH_MAX];
    char top[TRASH_PATH_MAX];  // Of the drive, whose trash has paths from there. "" for "/".
    b8 is_of_drive;
} TRASH;

static b8 folder_ensure(const char* path) {
    char part[TRASH_PATH_MAX];
    if (snprintf(part, sizeof(part), "%s", path) >= (int)sizeof(part)) return false;
    for (char* c = part + 1; *c; ++c) {
        if (*c != '/') continue;
        *c = 0;
        mkdir(part, 0700);
        *c = '/';
    }
    mkdir(part, 0700);
    struct stat info;
    return stat(part, &info) == 0 && S_ISDIR(info.st_mode);
}

static b8 home_trash(TRASH* out) {
    const char* data = getenv("XDG_DATA_HOME");
    const char* home = getenv("HOME");
    if (data && data[0] == '/') return snprintf(out->folder, sizeof(out->folder), "%s/Trash", data) < (int)sizeof(out->folder);
    return home && home[0] == '/' && snprintf(out->folder, sizeof(out->folder), "%s/.local/share/Trash", home) < (int)sizeof(out->folder);
}

// The one of another drive: a folder for each user, at the top of it.
static b8 drive_trash(const char* path, TRASH* out) {
    struct stat info, above;
    out->is_of_drive = true;
    snprintf(out->top, sizeof(out->top), "%s", path);
    char* slash = strrchr(out->top, '/');
    if (!slash) return false;
    *slash = 0;
    if (stat(out->top[0] ? out->top : "/", &info) != 0) return false;
    while (out->top[0]) {
        char parent[TRASH_PATH_MAX];
        memcpy(parent, out->top, sizeof(parent));
        *strrchr(parent, '/') = 0;
        if (stat(parent[0] ? parent : "/", &above) != 0) return false;
        if (above.st_dev != info.st_dev) break;
        memcpy(out->top, parent, sizeof(parent));
    }
    const unsigned user = (unsigned)getuid();
    // One that an administrator made for all: not a link, and nobody can take away what others put there.
    if (snprintf(out->folder, sizeof(out->folder), "%s/.Trash", out->top) >= (int)sizeof(out->folder)) return false;
    if (lstat(out->folder, &info) == 0 && S_ISDIR(info.st_mode) && (info.st_mode & S_ISVTX)) {
        return snprintf(out->folder, sizeof(out->folder), "%s/.Trash/%u", out->top, user) < (int)sizeof(out->folder) && folder_ensure(out->folder);
    }
    return snprintf(out->folder, sizeof(out->folder), "%s/.Trash-%u", out->top, user) < (int)sizeof(out->folder);
}

static void path_write(FILE* file, const char* path) {
    for (const u8* c = (const u8*)path; *c; ++c) {
        const b8 is_plain = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("-_.!~*'()/", *c);
        if (is_plain) {
            fputc(*c, file);
        } else {
            fprintf(file, "%%%02X", *c);
        }
    }
}

// is_other_drive: the trash is there, but a file can't be moved to it without copying.
static b8 trash_into(const TRASH* trash, const char* path, b8* is_other_drive) {
    char folder[TRASH_PATH_MAX + 16], info_path[TRASH_PATH_MAX + 512], target[TRASH_PATH_MAX + 512];
    snprintf(folder, sizeof(folder), "%s/files", trash->folder);
    if (!folder_ensure(folder)) return false;
    snprintf(folder, sizeof(folder), "%s/info", trash->folder);
    if (!folder_ensure(folder)) return false;

    const char* name = strrchr(path, '/') + 1;
    const char* dot = strrchr(name, '.');
    const int stem = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
    int file = -1;
    // Making the information first reserves the name, also for other programs.
    for (u32 i = 1; file < 0 && i < 10000; ++i) {
        char number[16] = "";
        if (i > 1) snprintf(number, sizeof(number), ".%u", i);
        const int length0 = snprintf(info_path, sizeof(info_path), "%s/info/%.*s%s%s.trashinfo", trash->folder, stem, name, number, name + stem);
        const int length1 = snprintf(target, sizeof(target), "%s/files/%.*s%s%s", trash->folder, stem, name, number, name + stem);
        if (length0 >= (int)sizeof(info_path) || length1 >= (int)sizeof(target)) return false;
        struct stat there;
        if (lstat(target, &there) == 0) continue;
        file = open(info_path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (file < 0 && errno != EEXIST) return false;
    }
    FILE* stream = file >= 0 ? fdopen(file, "w") : 0;
    if (!stream) {
        if (file >= 0) close(file);
        return false;
    }
    char date[32] = "";
    const time_t now = time(0);
    struct tm local;
    if (localtime_r(&now, &local)) strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &local);
    fputs("[Trash Info]\nPath=", stream);
    path_write(stream, trash->is_of_drive ? path + strlen(trash->top) + 1 : path);
    fprintf(stream, "\nDeletionDate=%s\n", date);
    const b8 is_written = !ferror(stream);
    const b8 is_closed = fclose(stream) == 0;
    if (is_written && is_closed && rename(path, target) == 0) return true;
    *is_other_drive = errno == EXDEV;
    unlink(info_path);
    return false;
}

static b8 system_trash(const char* path) {
    char whole[PATH_MAX], folder[PATH_MAX];
    // The folder is followed through links, but a link itself goes into the trash as a link.
    const char* slash = strrchr(path, '/');
    snprintf(folder, sizeof(folder), "%.*s", slash ? (int)(slash - path) + 1 : 2, slash ? path : "./");
    if (!realpath(folder, whole)) return false;
    const u64 length = strlen(whole);
    if (snprintf(whole + length, sizeof(whole) - length, "%s%s", length > 1 ? "/" : "", slash ? slash + 1 : path) >= (int)(sizeof(whole) - length)) return false;
    TRASH trash = {0};
    b8 is_other_drive = false;
    if (home_trash(&trash) && trash_into(&trash, whole, &is_other_drive)) return true;
    if (!is_other_drive) return false;
    is_other_drive = false;
    return drive_trash(whole, &trash) && trash_into(&trash, whole, &is_other_drive);
}
#elif defined(YPLATFORM_WINDOWS)
static b8 system_trash(const char* path) {
    // A list of paths, with another zero at its end. It takes no '/'.
    wchar_t wide[VFS_PATH_MAX + 2] = {0}, whole[4096 + 2] = {0};
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, VFS_PATH_MAX)) return false;
    const DWORD length = GetFullPathNameW(wide, 4096, whole, 0);
    if (!length || length >= 4096) return false;
    whole[length + 1] = 0;
    SHFILEOPSTRUCTW operation = {0};
    operation.wFunc = FO_DELETE;
    operation.pFrom = whole;
    // It asks if something is too large for the trash, instead of deleting it for good.
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
}
#elif defined(__APPLE__)
static b8 system_trash(const char* path) {
    return macos_trash(path);
}
#endif

b8 platform_trash_is_supported(void) {
#if defined(TRASH_FREEDESKTOP) || defined(YPLATFORM_WINDOWS) || defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

b8 platform_trash(const char* path) {
#if defined(TRASH_FREEDESKTOP) || defined(YPLATFORM_WINDOWS) || defined(__APPLE__)
    char resolved[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, resolved, sizeof(resolved))) return false;
        path = resolved;
    }
    if (system_trash(path)) return true;
    PRINT_WARNING("'%s' can't be moved into the trash.", path);
    return false;
#else
    PRINT_WARNING("'%s' can't be moved into the trash, as this system has none.", path);
    return false;
#endif
}
