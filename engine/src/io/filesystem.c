#include "filesystem.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/vfs.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

b8 filesystem_exists(const char* path) {
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, false, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
#ifdef _MSC_VER
    struct _stat buffer;
    return _stat(path, &buffer) == 0;
#else
    struct stat buffer;
    return stat(path, &buffer) == 0;
#endif
}

b8 filesystem_create_parent_folders(const char* file_path) {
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
#ifdef _WIN32
            _mkdir(path);
#else
            mkdir(path, 0755);
#endif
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

b8 filesystem_remove(const char* path) {
    char system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    return remove(path) == 0;
}

b8 filesystem_rename(const char* path, const char* new_path) {
    char system_path[VFS_PATH_MAX], new_system_path[VFS_PATH_MAX];
    if (vfs_path_is(path)) {
        if (!vfs_resolve(path, true, system_path, sizeof(system_path))) return false;
        path = system_path;
    }
    if (vfs_path_is(new_path)) {
        if (!vfs_resolve(new_path, true, new_system_path, sizeof(new_system_path))) return false;
        new_path = new_system_path;
    }
#ifdef _WIN32
    remove(new_path);  // Windows doesn't replace files here.
#endif
    return rename(path, new_path) == 0;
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
    char system_path[VFS_PATH_MAX];
    const b8 is_mounted = vfs_path_is(path);
    if (is_mounted && !vfs_resolve(path, is_writing, system_path, sizeof(system_path))) return false;

    FILE* file = fopen(is_mounted ? system_path : path, mode_str);
    if (!file && is_mounted && is_writing && filesystem_create_parent_folders(system_path)) {
        file = fopen(system_path, mode_str);
    }
    if (!file) {
        PRINT_ERROR("Error opening file: '%s'", path);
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
        fseek((FILE*)handle->handle, 0, SEEK_END);
        *out_size = ftell((FILE*)handle->handle);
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
