#include "vfs.h"

#include "core/logger.h"
#include "io/vfs_archive_hook.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct VFS_MOUNT {
    char name[VFS_MOUNT_NAME_MAX];
    char folder[VFS_PATH_MAX];
    b8 is_read_only;
    // Set last, so that a thread that sees it also sees the rest.
    _Atomic b8 is_used;
} VFS_MOUNT;

static VFS_MOUNT mounts[VFS_MOUNT_COUNT_MAX];

static b8 is_slash(char c) {
    return c == '/' || c == '\\';
}

static b8 is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// The length of the mount name at the start of text, 0 if there is none. One letter would be a drive on Windows.
static u64 mount_name_length(const char* text) {
    if (!is_letter(text[0])) return 0;
    u64 length = 1;
    while (is_letter(text[length]) || (text[length] >= '0' && text[length] <= '9') || text[length] == '-' || text[length] == '_') ++length;
    return length >= 2 && length < VFS_MOUNT_NAME_MAX ? length : 0;
}

// The length of "name://" at the start of a path, 0 if there is none.
static u64 mount_prefix_length(const char* path) {
    if (!path) return 0;
    const u64 length = mount_name_length(path);
    return length && strncmp(path + length, "://", 3) == 0 ? length + 3 : 0;
}

static VFS_MOUNT* mount_find(const char* name, u64 length) {
    for (u32 i = 0; i < VFS_MOUNT_COUNT_MAX; ++i) {
        VFS_MOUNT* mount = &mounts[i];
        if (!atomic_load_explicit(&mount->is_used, memory_order_acquire)) continue;
        if (strncmp(mount->name, name, length) == 0 && mount->name[length] == 0) return mount;
    }
    return 0;
}

b8 vfs_path_is(const char* path) {
    return mount_prefix_length(path) != 0;
}

b8 vfs_path_normalize(const char* path, char* out_path, u64 size) {
    const u64 prefix = mount_prefix_length(path);
    if (!prefix || !out_path || prefix >= size) return false;
    memcpy(out_path, path, prefix);

    u64 length = prefix;
    const char* part = path + prefix;
    while (*part) {
        if (is_slash(*part)) {
            ++part;
            continue;
        }
        u64 part_length = 0;
        while (part[part_length] && !is_slash(part[part_length])) ++part_length;

        if (part_length == 2 && part[0] == '.' && part[1] == '.') {
            if (length == prefix) return false;  // It would leave the mount.
            while (length > prefix && out_path[length - 1] != '/') --length;
            if (length > prefix) --length;  // The slash before the removed part.
        } else if (part_length != 1 || part[0] != '.') {
            const u64 slash = length > prefix ? 1 : 0;
            if (length + slash + part_length >= size) return false;
            if (slash) out_path[length++] = '/';
            memcpy(out_path + length, part, part_length);
            length += part_length;
        }
        part += part_length;
    }
    out_path[length] = 0;
    return true;
}

b8 vfs_mount(const char* name, const char* folder, b8 is_read_only) {
    const u64 name_length = name ? mount_name_length(name) : 0;
    if (!name_length || name[name_length] != 0) {
        PRINT_ERROR("vfs_mount: '%s' can't be the name of a mount.", name ? name : "");
        return false;
    }
    u64 folder_length = folder ? strlen(folder) : 0;
    if (!folder_length || folder_length + 1 >= VFS_PATH_MAX) {
        PRINT_ERROR("vfs_mount: the folder of '%s://' is empty or too long.", name);
        return false;
    }

    VFS_MOUNT* mount = mount_find(name, name_length);
    for (u32 i = 0; !mount && i < VFS_MOUNT_COUNT_MAX; ++i) {
        if (!atomic_load_explicit(&mounts[i].is_used, memory_order_acquire)) mount = &mounts[i];
    }
    if (!mount) {
        PRINT_ERROR("vfs_mount: no room for '%s://', there are %u mounts already.", name, VFS_MOUNT_COUNT_MAX);
        return false;
    }

    atomic_store_explicit(&mount->is_used, false, memory_order_release);
    memcpy(mount->name, name, name_length + 1);
    // Kept with one slash at the end, so that "/" works like any other folder.
    while (folder_length > 1 && is_slash(folder[folder_length - 1])) --folder_length;
    for (u64 i = 0; i < folder_length; ++i) mount->folder[i] = folder[i] == '\\' ? '/' : folder[i];
    if (mount->folder[folder_length - 1] != '/') mount->folder[folder_length++] = '/';
    mount->folder[folder_length] = 0;
    mount->is_read_only = is_read_only;
    atomic_store_explicit(&mount->is_used, true, memory_order_release);
    return true;
}

void vfs_unmount(const char* name) {
    VFS_MOUNT* mount = name ? mount_find(name, strlen(name)) : 0;
    if (mount) atomic_store_explicit(&mount->is_used, false, memory_order_release);
}

b8 vfs_mount_has_folder(const char* name) {
    return name && mount_find(name, strlen(name)) != 0;
}

b8 vfs_mounts_same(const char* name0, const char* name1) {
    if (!name0 || !name1) return false;
    const VFS_MOUNT* mount0 = mount_find(name0, strlen(name0));
    const VFS_MOUNT* mount1 = mount_find(name1, strlen(name1));
    if (mount0 && mount1) return strcmp(mount0->folder, mount1->folder) == 0;
    if (!mount0 && !mount1) {
        const VFS_ARCHIVE_FILES* archive = filesystem_archive_get();
        return archive && archive->mounts_same && archive->mounts_same(name0, name1);
    }
    return false;
}

b8 vfs_mount_defaults(const char* application_name) {
    // The name becomes that of a folder.
    char name[128];
    u32 length = 0;
    for (const char* c = application_name ? application_name : ""; *c && length < sizeof(name) - 1; ++c) {
        name[length++] = (u8)*c < 32 || strchr("/\\:*?\"<>|", *c) ? '_' : *c;
    }
    while (length && (name[length - 1] == '.' || name[length - 1] == ' ')) --length;  // Windows drops them.
    name[length] = 0;
    if (!length) memcpy(name, "ywmaa", sizeof("ywmaa"));

    char folder[VFS_PATH_MAX] = "";
    i32 written = 0;
#if YPLATFORM_WINDOWS
    const char* base = getenv("APPDATA");
    if (base && base[0]) written = snprintf(folder, sizeof(folder), "%s/%s", base, name);
#elif YPLATFORM_APPLE
    const char* home = getenv("HOME");
    if (home && home[0] == '/') written = snprintf(folder, sizeof(folder), "%s/Library/Application Support/%s", home, name);
#elif YPLATFORM_LINUX && !YPLATFORM_ANDROID && !YPLATFORM_WEB
    const char* base = getenv("XDG_DATA_HOME");
    const char* home = getenv("HOME");
    if (base && base[0] == '/') {
        written = snprintf(folder, sizeof(folder), "%s/%s", base, name);
    } else if (home && home[0] == '/') {
        written = snprintf(folder, sizeof(folder), "%s/.local/share/%s", home, name);
    }
#endif
    // On phones the working directory is the program's own storage already.
    if (written <= 0 || written >= (i32)sizeof(folder)) snprintf(folder, sizeof(folder), "user");

    return vfs_mount("cache", ".ywmaa/cache", false) && vfs_mount("user", folder, false);
}

b8 vfs_resolve(const char* path, b8 for_writing, char* out_path, u64 size) {
    char normal[VFS_PATH_MAX];
    if (!vfs_path_normalize(path, normal, sizeof(normal))) {
        PRINT_ERROR("'%s' leaves its mount, is too long or has none.", path ? path : "");
        return false;
    }
    const u64 prefix = mount_prefix_length(normal);
    const VFS_MOUNT* mount = mount_find(normal, prefix - 3);
    if (!mount) {
        PRINT_ERROR("Nothing is mounted for '%s'.", path);
        return false;
    }
    if (for_writing && mount->is_read_only) {
        PRINT_ERROR("Can't write '%s': its mount is read only.", path);
        return false;
    }
    const u64 folder_length = strlen(mount->folder), rest_length = strlen(normal + prefix);
    if (!out_path || folder_length + rest_length >= size) {
        PRINT_ERROR("The path of '%s' is too long.", path);
        return false;
    }
    memcpy(out_path, mount->folder, folder_length);
    memcpy(out_path + folder_length, normal + prefix, rest_length + 1);
    return true;
}
