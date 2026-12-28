#pragma once

#include "defines.h"
#include "io/filesystem.h"

/**
 * Internal hook table allowing archive mounts (e.g. io/vfs_pak.c) to plug into filesystem.c and vfs.c
 * without forcing standalone tools/libraries that only need OS files to link archive code.
 */
typedef struct VFS_ARCHIVE_FILES {
    b8 (*has_mount)(const char* mount_name);
    b8 (*mounts_same)(const char* name0, const char* name1);
    b8 (*exists)(const char* path);
    b8 (*info)(const char* path, u64* out_size, i64* out_modified);
    b8 (*visit)(const char* path, PFN_filesystem_visit function, void* user, b8* out_has_mount);
    void* (*open_read)(const char* path);
    void (*close)(void* vhandle);
    b8 (*size)(void* vhandle, u64* out_size);
    b8 (*seek)(void* vhandle, i64 offset, E_FILE_SEEK origin);
    b8 (*tell)(void* vhandle, u64* out_position);
    b8 (*read_some)(void* vhandle, u64 max_size, void* out_data, u64* out_bytes_read);
    b8 (*read_line)(void* vhandle, u64 max_length, char* line_buf, u64* out_line_length);
    /** @brief Allocates (size + 1) 16-byte aligned bytes via yallocate_aligned(MEMORY_TAG_RESOURCE), null-terminated. */
    void* (*read_file)(const char* path, u64* out_size);
} VFS_ARCHIVE_FILES;

YAPI void filesystem_archive_set(const VFS_ARCHIVE_FILES* hooks);
YAPI const VFS_ARCHIVE_FILES* filesystem_archive_get(void);
