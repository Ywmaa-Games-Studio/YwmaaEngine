#include "filesystem.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/picked.h"
#include "io/vfs.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

//START The system's functions
// Paths are UTF-8 everywhere. Windows' usual functions want another encoding, which doesn't have every letter.
#ifdef _WIN32
#define WIDE_PATH_MAX (VFS_PATH_MAX + 64)

static b8 path_to_wide(const char* path, wchar_t* out) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, WIDE_PATH_MAX) > 0;
}

static b8 system_exists(const char* path) {
    wchar_t wide[WIDE_PATH_MAX];
    return path_to_wide(path, wide) && GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
}

static FILE* system_open(const char* path, const char* mode) {
    wchar_t wide[WIDE_PATH_MAX], wide_mode[8];
    return path_to_wide(path, wide) && path_to_wide(mode, wide_mode) ? _wfopen(wide, wide_mode) : 0;
}

static b8 system_is_writable(const char* path) {
    wchar_t wide[WIDE_PATH_MAX];
    return path_to_wide(path, wide) && _waccess(wide, 2) == 0;
}

static b8 system_folder_create(const char* path) {
    wchar_t wide[WIDE_PATH_MAX];
    return path_to_wide(path, wide) && _wmkdir(wide) == 0;
}

static b8 system_remove(const char* path) {
    wchar_t wide[WIDE_PATH_MAX];
    return path_to_wide(path, wide) && (_wremove(wide) == 0 || RemoveDirectoryW(wide));
}

static b8 system_rename(const char* path, const char* new_path) {
    wchar_t wide[WIDE_PATH_MAX], new_wide[WIDE_PATH_MAX];
    return path_to_wide(path, wide) && path_to_wide(new_path, new_wide) && MoveFileExW(wide, new_wide, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
}
#else
static b8 system_exists(const char* path) {
    struct stat info;
    return stat(path, &info) == 0;
}
static FILE* system_open(const char* path, const char* mode) { return fopen(path, mode); }
static b8 system_is_writable(const char* path) { return access(path, W_OK) == 0; }
static b8 system_folder_create(const char* path) { return mkdir(path, 0755) == 0; }
static b8 system_remove(const char* path) { return remove(path) == 0; }
static b8 system_rename(const char* path, const char* new_path) { return rename(path, new_path) == 0; }
#endif
//END The system's functions

static const PICKED_FILES* picked_files;  // 0 before the first dialog

void filesystem_picked_set(const PICKED_FILES* files) {
    picked_files = files;
}

static b8 is_picked(const char* path) {
    return picked_files && filesystem_is_picked(path);
}

b8 filesystem_exists(const char* path) {
    if (is_picked(path)) return picked_files->info(path, 0);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    return system_exists(path);
}

b8 filesystem_visit(const char* path, PFN_filesystem_visit function, void* user) {
    if (is_picked(path)) return picked_files->visit(path, function, user);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    const u64 length = strlen(path);
    const char* slash = length && path[length - 1] == '/' ? "" : "/";
#ifdef _WIN32
    char pattern[VFS_PATH_MAX + 4];
    if (snprintf(pattern, sizeof(pattern), "%s%s*", path, slash) >= (i32)sizeof(pattern)) return false;
    wchar_t wide[WIDE_PATH_MAX];
    WIN32_FIND_DATAW entry;
    HANDLE search = path_to_wide(pattern, wide) ? FindFirstFileW(wide, &entry) : INVALID_HANDLE_VALUE;
    if (search == INVALID_HANDLE_VALUE) return false;
    do {
        char name[MAX_PATH * 3 + 1];
        if (!WideCharToMultiByte(CP_UTF8, 0, entry.cFileName, -1, name, sizeof(name), 0, 0)) continue;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
        const u64 time = (u64)entry.ftLastWriteTime.dwHighDateTime << 32 | entry.ftLastWriteTime.dwLowDateTime;  // 100 ns since 1601
        const FILESYSTEM_ENTRY found = {
            .name = name, .is_folder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
            .is_hidden = name[0] == '.' || (entry.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0,
            .size = (u64)entry.nFileSizeHigh << 32 | entry.nFileSizeLow, .modified = (i64)(time / 10000000) - 11644473600ll};
        if (!function(&found, user)) break;
    } while (FindNextFileW(search, &entry));
    FindClose(search);
#else
    DIR* folder = opendir(path);
    if (!folder) return false;
    for (struct dirent* entry = readdir(folder); entry; entry = readdir(folder)) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        // Not d_type, which some file systems leave out and which is of the link itself for links.
        char entry_path[VFS_PATH_MAX + 256];
        struct stat info;
        if (snprintf(entry_path, sizeof(entry_path), "%s%s%s", path, slash, entry->d_name) >= (i32)sizeof(entry_path)) continue;
        if (stat(entry_path, &info) != 0) continue;
        const b8 is_folder = S_ISDIR(info.st_mode);
        const FILESYSTEM_ENTRY found = {.name = entry->d_name, .is_folder = is_folder, .is_hidden = entry->d_name[0] == '.',
                                        .size = is_folder ? 0 : (u64)info.st_size, .modified = (i64)info.st_mtime};
        if (!function(&found, user)) break;
    }
    closedir(folder);
#endif
    return true;
}

typedef struct LISTENER {
    PFN_filesystem_entry function;
    void* user;
} LISTENER;

static b8 entry_tell(const FILESYSTEM_ENTRY* entry, void* user) {
    const LISTENER* listener = user;
    listener->function(entry->name, entry->is_folder, listener->user);
    return true;
}

b8 filesystem_list(const char* path, PFN_filesystem_entry function, void* user) {
    return filesystem_visit(path, entry_tell, &(LISTENER){function, user});
}

b8 filesystem_folder_create(const char* path) {
    if (is_picked(path)) return picked_files->folder_create(path);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    return system_folder_create(path);
}

b8 filesystem_create_parent_folders(const char* file_path) {
    if (is_picked(file_path)) return true;  // opening the file makes them
    char path[VFS_PATH_MAX];
    if (vfs_path_is(file_path)) {
        if (!vfs_resolve(file_path, true, path, sizeof(path))) return false;
    } else {
        if (strlen(file_path) >= sizeof(path)) return false;
        strcpy(path, file_path);
    }
    for (char* c = path + 1; *c; ++c) {
        if (*c != '/') {
            continue;
        }
        *c = 0;
        if (!filesystem_exists(path)) {
            system_folder_create(path);
            // Another thread may have made it in the meantime, so only the result counts.
            if (!filesystem_exists(path)) {
                PRINT_ERROR("Failed to create folder '%s'.", path);
                return false;
            }
        }
        *c = '/';
    }
    return true;
}

b8 filesystem_is_writable(const char* path) {
    if (is_picked(path)) return picked_files->is_writable(path);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    return system_is_writable(path);
}

b8 filesystem_file_size(const char* path, u64* out_size) {
    *out_size = 0;
    if (is_picked(path)) {
        FILESYSTEM_ENTRY entry;
        if (!picked_files->info(path, &entry) || entry.is_folder) return false;
        *out_size = entry.size;
        return true;
    }
    FILE_HANDLE file;
    if (!filesystem_exists(path) || !filesystem_open(path, FILE_MODE_READ, true, &file)) return false;
    const b8 is_known = filesystem_size(&file, out_size);
    filesystem_close(&file);
    return is_known;
}

b8 filesystem_file_info(const char* path, u64* out_size, i64* out_modified) {
    *out_size = 0;
    *out_modified = 0;
    if (is_picked(path)) return filesystem_file_size(path, out_size);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
#ifdef _WIN32
    wchar_t wide[WIDE_PATH_MAX];
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!path_to_wide(path, wide) || !GetFileAttributesExW(wide, GetFileExInfoStandard, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    *out_size = (u64)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    *out_modified = (i64)((u64)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime);
#else
    struct stat info;
    if (stat(path, &info) != 0 || S_ISDIR(info.st_mode)) return false;
    *out_size = (u64)info.st_size;
#ifdef __APPLE__
    *out_modified = (i64)info.st_mtimespec.tv_sec * 1000000000 + info.st_mtimespec.tv_nsec;
#else
    *out_modified = (i64)info.st_mtim.tv_sec * 1000000000 + info.st_mtim.tv_nsec;
#endif
#endif
    return true;
}

b8 filesystem_is_picked(const char* path) {
    return path && strncmp(path, PICKED_PREFIX, sizeof(PICKED_PREFIX) - 1) == 0;
}

void filesystem_release(const char* path) {
    if (is_picked(path)) picked_files->release(path);
}

b8 filesystem_remove(const char* path) {
    if (is_picked(path)) return picked_files->remove(path);
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    return system_remove(path);
}

b8 filesystem_rename(const char* path, const char* new_path) {
    if (is_picked(path) || is_picked(new_path)) {
        PRINT_ERROR("'%s' can't get another name: the user chose it.", path);
        return false;
    }
    char system_path[VFS_PATH_MAX], new_system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    if (vfs_path_is(new_path)) {
        if (!vfs_resolve(new_path, true, new_system_path, sizeof(new_system_path))) return false;
        new_path = new_system_path;
    }
    return system_rename(path, new_path);
}

b8 filesystem_open(const char* path, E_FILE_MODES mode, b8 binary, FILE_HANDLE* out_handle) {
    out_handle->is_valid = false;
    out_handle->handle = 0;
    const char* mode_str;

    if ((mode & FILE_MODE_READ) != 0 && (mode & FILE_MODE_WRITE) != 0) {
        mode_str = binary ? "w+b" : "w+";
    } else if ((mode & FILE_MODE_READ) != 0 && (mode & FILE_MODE_WRITE) == 0) {
        mode_str = binary ? "rb" : "r";
    } else if ((mode & FILE_MODE_READ) == 0 && (mode & FILE_MODE_WRITE) != 0) {
        mode_str = binary ? "wb" : "w";
    } else {
        PRINT_ERROR("Invalid mode passed while trying to open file: '%s'", path);
        return false;
    }

    // Attempt to open the file.
    const b8 is_writing = (mode & FILE_MODE_WRITE) != 0;
    if (is_picked(path)) {
        const b8 is_both = is_writing && (mode & FILE_MODE_READ) != 0;
        out_handle->handle = is_both ? 0 : picked_files->open(path, is_writing);
        out_handle->is_valid = out_handle->handle != 0;
        if (!out_handle->is_valid) PRINT_ERROR(is_both ? "'%s' can't be read and written at once." : "Error opening file: '%s'", path);
        return out_handle->is_valid;
    }
    char system_path[VFS_PATH_MAX];
    const b8 is_mounted = vfs_path_is(path);
    if (is_mounted && !vfs_resolve(path, is_writing, system_path, sizeof(system_path))) return false;

    FILE* file = system_open(is_mounted ? system_path : path, mode_str);
    if (!file && is_mounted && is_writing && filesystem_create_parent_folders(system_path)) {
        file = system_open(system_path, mode_str);
    }
    if (!file) {
        const char* reason = strerror(errno);
        PRINT_ERROR("Error opening file: '%s' (%s)", path, reason);
        return false;
    }

    out_handle->handle = file;
    out_handle->is_valid = true;

    return true;
}

void filesystem_close(FILE_HANDLE* handle) {
    if (handle->handle) {
        fclose((FILE*)handle->handle);
        handle->handle = 0;
        handle->is_valid = false;
    }
}

b8 filesystem_size(FILE_HANDLE* handle, u64* out_size) {
    if (handle->handle) {
        // long has only 32 bits on Windows and the web.
#ifdef _WIN32
        _fseeki64((FILE*)handle->handle, 0, SEEK_END);
        *out_size = (u64)_ftelli64((FILE*)handle->handle);
#else
        fseeko((FILE*)handle->handle, 0, SEEK_END);
        *out_size = (u64)ftello((FILE*)handle->handle);
#endif
        rewind((FILE*)handle->handle);
        return true;
    }
    return false;
}

b8 filesystem_read_line(FILE_HANDLE* handle, u64 max_length, char** line_buf, u64* out_line_length) {
    if (handle->handle && line_buf && out_line_length && max_length > 0) {
        char* buf = *line_buf;
        if (fgets(buf, max_length, (FILE*)handle->handle) != 0) {
            *out_line_length = strlen(*line_buf);
            return true;
        }
    }
    return false;
}


b8 filesystem_write_line(FILE_HANDLE* handle, const char* text) {
    if (handle->handle) {
        i32 result = fputs(text, (FILE*)handle->handle);
        if (result != EOF) {
            result = fputc('\n', (FILE*)handle->handle);
        }

        // Make sure to flush the stream so it is written to the file immediately.
        // This prevents data loss in the event of a crash.
        fflush((FILE*)handle->handle);
        return result != EOF;
    }
    return false;
}

b8 filesystem_read(FILE_HANDLE* handle, u64 data_size, void* out_data, u64* out_bytes_read) {
    if (handle->handle && out_data) {
        *out_bytes_read = fread(out_data, 1, data_size, (FILE*)handle->handle);
        if (*out_bytes_read != data_size) {
            return false;
        }
        return true;
    }
    return false;
}

b8 filesystem_read_all_bytes(FILE_HANDLE* handle, u8* out_bytes, u64* out_bytes_read) {
    if (handle->handle && out_bytes && out_bytes_read) {
        // File size
        u64 size = 0;
        if(!filesystem_size(handle, &size)) {
            return false;
        }

        *out_bytes_read = fread(out_bytes, 1, size, (FILE*)handle->handle);
        return *out_bytes_read == size;
    }
    return false;
}

b8 filesystem_read_all_text(FILE_HANDLE* handle, char* out_text, u64* out_bytes_read) {
    if (handle->handle && out_text && out_bytes_read) {
        // File size
        u64 size = 0;
        if (!filesystem_size(handle, &size)) {
            return false;
        }

        *out_bytes_read = fread(out_text, 1, size, (FILE*)handle->handle);
        return true; //*out_bytes_read == size;
    }
    return false;
}

b8 filesystem_write(FILE_HANDLE* handle, u64 data_size, const void* data, u64* out_bytes_written) {
    if (handle->handle) {
        *out_bytes_written = fwrite(data, 1, data_size, (FILE*)handle->handle);
        if (*out_bytes_written != data_size) {
            return false;
        }
        fflush((FILE*)handle->handle);
        return true;
    }
    return false;
}

b8 filesystem_write_file(const char* path, const void* bytes, u64 size) {
    if (is_picked(path)) {
        // Nobody sees a half there anyway: the system gets it when it is closed.
        FILE_HANDLE file;
        if (!filesystem_open(path, FILE_MODE_WRITE, true, &file)) return false;
        u64 written = 0;
        const b8 is_written = filesystem_write(&file, size, bytes, &written);
        filesystem_close(&file);
        return is_written;
    }
    // Under another name first. The address differs between the threads and, almost always, between programs.
    char temp_path[VFS_PATH_MAX];
    const i32 length = snprintf(temp_path, sizeof(temp_path), "%s.%llx.tmp", path, (unsigned long long)(u64)bytes);
    FILE_HANDLE file;
    if (length < 0 || length >= (i32)sizeof(temp_path) || !filesystem_open(temp_path, FILE_MODE_WRITE, true, &file)) {
        PRINT_ERROR("Unable to write '%s'.", path);
        return false;
    }
    u64 written = 0;
    b8 result = filesystem_write(&file, size, bytes, &written);
    filesystem_close(&file);
    result = result && filesystem_rename(temp_path, path);
    if (!result) {
        filesystem_remove(temp_path);
        PRINT_ERROR("Unable to write '%s'.", path);
    }
    return result;
}

void* filesystem_read_file(const char* path, u64* out_size) {
    *out_size = 0;
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_READ, true, &file)) return 0;
    u64 size = 0, bytes_read = 0;
    u8* bytes = 0;
    if (filesystem_size(&file, &size)) {
        bytes = yallocate_aligned(size + 1, 16, MEMORY_TAG_RESOURCE);
        if (bytes && size && !filesystem_read(&file, size, bytes, &bytes_read)) {
            yfree(bytes);
            bytes = 0;
        }
    }
    filesystem_close(&file);
    if (!bytes) {
        PRINT_ERROR("Unable to read '%s'.", path);
        return 0;
    }
    bytes[size] = 0;
    *out_size = size;
    return bytes;
}
