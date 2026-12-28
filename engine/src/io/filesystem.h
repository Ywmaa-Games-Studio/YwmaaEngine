#pragma once

#include "defines.h"

// Holds a handle to a file.
typedef struct FILE_HANDLE {
    // Opaque handle to internal file handle.
    void* handle;
    b8 is_valid;
    b8 is_virtual;
} FILE_HANDLE;

typedef enum E_FILE_SEEK {
    FILE_SEEK_SET = 0,
    FILE_SEEK_CUR = 1,
    FILE_SEEK_END = 2
} E_FILE_SEEK;

typedef enum E_FILE_MODES {
    FILE_MODE_READ = 0x1,
    FILE_MODE_WRITE = 0x2
} E_FILE_MODES;

/**
 * @brief If func returns false, closes the provided file handle and logs an error.
 * Also returns false, so the calling function must return a boolean. Calling file
 * must #include "core/logger.h".
 * @param func The function whose result is a boolean.
 * @param handle The file handle to be closed on a false function result.
 * @returns False if the provided function fails.
 */
#define CLOSE_IF_FAILED(func, handle)     \
    if (!func) {                          \
        PRINT_ERROR("File operation failed."); \
        filesystem_close(handle);         \
        return false;                     \
    }

//START Files the user chose
/*
 * On web and Android, a dialog (platform_shell.h) gives no path but an address such as "picked://3/My photo.png", and for a
 * folder "picked://4/Pictures". Everything here takes them, also "picked://4/Pictures/2026/a.png". Other libraries don't,
 * and other names can't be given (filesystem_rename). They are valid until filesystem_release or the program ends.
 *
 *   Reading on web: files that were chosen themselves are in memory, up to FILESYSTEM_PICKED_LOADED_MAX for all of one
 *   dialog. Bigger ones and those in a folder can be opened on any thread but the main one, which a browser doesn't let wait.
 *   filesystem_read_async works everywhere, and never stops a frame.
 *
 *   Writing: it is saved after filesystem_close or filesystem_write_file, and EVENT_CODE_FILE_SAVED tells how it went. What
 *   they return only says that it was taken. Real paths have no such event: there it is saved when they return.
 */
#define FILESYSTEM_PICKED_LOADED_MAX (256ull * 1024 * 1024)

typedef enum E_FILE_SAVE_RESULT {
    FILE_SAVE_DONE = 0,
    /** @brief It is a download now. The browser doesn't tell more, such as whether the user stopped it. */
    FILE_SAVE_HANDED_OVER,
    FILE_SAVE_FAILED
} E_FILE_SAVE_RESULT;

/** @brief During EVENT_CODE_FILE_SAVED: the address of the file. */
YAPI const char* filesystem_saved_path_get(void);
/** @brief Whether this is such an address. Then EVENT_CODE_FILE_SAVED comes after writing. */
YAPI b8 filesystem_is_picked(const char* path);
/** @brief The program is done with what was chosen: gives the memory back. Nothing for real paths and what is in a folder. */
YAPI void filesystem_release(const char* path);
//END Files the user chose

/**
 * @brief Reads a part of a file without waiting: it returns at once, and EVENT_CODE_FILE_READ comes when it is done. Takes
 * every path. Only on the main thread.
 * @param size Fewer bytes come if the file ends before.
 * @param out Has to stay until the event, or filesystem_read_cancel. For a big file, ask for one part after the other.
 * @param out_request What the event gives. May be 0.
 */
YAPI b8 filesystem_read_async(const char* path, u64 offset, u64 size, void* out, u32* out_request);
/** @brief There will be no event, and nothing is written to its memory after this returns. */
YAPI void filesystem_read_cancel(u32 request);

/** @brief The size of a file that isn't open. Never waits for files the user chose. */
YAPI b8 filesystem_file_size(const char* path, u64* out_size);
/**
 * @brief The size of a file, and when it was last changed. Doesn't open it.
 * @param out_modified As exact as the system knows it. Only good for comparing. 0 if unknown.
 * @returns False if there is no such file. Folders aren't files.
 */
YAPI b8 filesystem_file_info(const char* path, u64* out_size, i64* out_modified);
/** @brief Whether a file or folder that exists can be written. Some browsers only let folders be read. */
YAPI b8 filesystem_is_writable(const char* path);

/**
 * Checks if a file with the given path exists.
 * Paths can name a mount, such as "res://textures/logo.png" (see io/vfs.h), here and in filesystem_open.
 * @param path The path of the file to be checked.
 * @returns True if exists; otherwise false.
 */
YAPI b8 filesystem_exists(const char* path);

/**
 * @brief Called for each file and folder in a folder.
 * @param name Without the folder.
 */
typedef void (*PFN_filesystem_entry)(const char* name, b8 is_folder, void* user);

/**
 * @brief Calls a function for everything in a folder, but not for what is in its folders. The order differs between systems.
 * On Android and on the web these are the files that were unpacked when the program started.
 * @param path A folder of the system, or one in a mount: "res://", "res://textures".
 * @returns False if there is no such folder.
 */
YAPI b8 filesystem_list(const char* path, PFN_filesystem_entry function, void* user);

typedef struct FILESYSTEM_ENTRY {
    const char* name;  // without the folder
    b8 is_folder;
    b8 is_hidden;
    u64 size;      // bytes, 0 for folders
    i64 modified;  // seconds since 1970, UTC
} FILESYSTEM_ENTRY;
/** @brief False: stop here. */
typedef b8 (*PFN_filesystem_visit)(const FILESYSTEM_ENTRY* entry, void* user);
/** @brief As filesystem_list, with more about each. */
YAPI b8 filesystem_visit(const char* path, PFN_filesystem_visit function, void* user);

/** @brief Makes one folder. False if it exists already, or can't be made. */
YAPI b8 filesystem_folder_create(const char* path);

/** @brief Makes the folders that a file will be in, as far as they are missing. */
YAPI b8 filesystem_create_parent_folders(const char* file_path);

/** @brief Gives a file or a folder another name, also in another folder of the same drive. Replaces a file that has it already. */
YAPI b8 filesystem_rename(const char* path, const char* new_path);

/**
 * @brief Writes a whole file in one step: others see the old file or the new one, never a half, also after a crash.
 * Creates the folders it needs in paths with a mount.
 */
YAPI b8 filesystem_write_file(const char* path, const void* bytes, u64 size);

/** @brief Reads a whole file, with a zero byte behind its end. Free it with yfree. 0, with an error in the log, if it fails. */
YAPI void* filesystem_read_file(const char* path, u64* out_size);

/** @brief Deletes a file, or a folder with nothing in it. */
YAPI b8 filesystem_remove(const char* path);

/** 
 * Attempt to open file located at path. Writing to a path with a mount creates the folders it needs.
 * @param path The path of the file to be opened.
 * @param mode Mode flags for the file when opened (read/write). See file_modes enum in filesystem.h.
 * @param binary Indicates if the file should be opened in binary mode.
 * @param out_handle A pointer to a file_handle structure which holds the handle information.
 * @returns True if opened successfully; otherwise false.
 */
YAPI b8 filesystem_open(const char* path, E_FILE_MODES mode, b8 binary, FILE_HANDLE* out_handle);

/** 
 * Closes the provided handle to a file.
 * @param handle A pointer to a file_handle structure which holds the handle to be closed.
 */
YAPI void filesystem_close(FILE_HANDLE* handle);

/**
 * @brief Attempts to read the size of the file to which handle is attached.
 *
 * @param handle The file handle.
 * @param out_size A pointer to hold the file size.
 * @return
 */
YAPI b8 filesystem_size(FILE_HANDLE* handle, u64* out_size);

/** @brief Moves the read cursor inside an open file (OS or virtual archive). */
YAPI b8 filesystem_seek(FILE_HANDLE* handle, i64 offset, E_FILE_SEEK origin);

/** @brief Reports the current read cursor inside an open file (OS or virtual archive). */
YAPI b8 filesystem_tell(FILE_HANDLE* handle, u64* out_position);

/** @brief Reads up to max_size bytes. Returns true on partial reads and clean EOF (out_bytes_read < max_size); false on error. */
YAPI b8 filesystem_read_some(FILE_HANDLE* handle, u64 max_size, void* out_data, u64* out_bytes_read);

/** 
 * Reads up to a newline or EOF.
 * @param handle A pointer to a file_handle structure.
 * @param max_length The maximum length to be read from the line.
 * @param line_buf A pointer to a character array populated by this method. Must already be allocated.
 * @param out_line_length A pointer to hold the line length read from the file.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_read_line(FILE_HANDLE* handle, u64 max_length, char** line_buf, u64* out_line_length);

/** 
 * Writes text to the provided file, appending a '\n' afterward.
 * @param handle A pointer to a file_handle structure.
 * @param text The text to be written.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_write_line(FILE_HANDLE* handle, const char* text);

/** 
 * Reads up to data_size bytes of data into out_bytes_read. 
 * Allocates *out_data, which must be freed by the caller.
 * @param handle A pointer to a file_handle structure.
 * @param data_size The number of bytes to read.
 * @param out_data A pointer to a block of memory to be populated by this method.
 * @param out_bytes_read A pointer to a number which will be populated with the number of bytes actually read from the file.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_read(FILE_HANDLE* handle, u64 data_size, void* out_data, u64* out_bytes_read);

/** 
 * Reads up to data_size bytes of data into out_bytes_read. 
 * Allocates *out_bytes, which must be freed by the caller.
 * @param handle A pointer to a file_handle structure.
 * @param out_bytes A pointer to a byte array which will be allocated and populated by this method.
 * @param out_bytes_read A pointer to a number which will be populated with the number of bytes actually read from the file.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_read_all_bytes(FILE_HANDLE* handle, u8* out_bytes, u64* out_bytes_read);

/**
 * @brief Reads all characters of data into out_text.
 * @param handle A pointer to a file_handle structure.
 * @param out_text A character array which will be populated by this method.
 * @param out_bytes_read A pointer to a number which will be populated with the number of bytes actually read from the file.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_read_all_text(FILE_HANDLE* handle, char* out_text, u64* out_bytes_read);

/** 
 * Writes provided data to the file.
 * @param handle A pointer to a file_handle structure.
 * @param data_size The size of the data in bytes.
 * @param data The data to be written.
 * @param out_bytes_written A pointer to a number which will be populated with the number of bytes actually written to the file.
 * @returns True if successful; otherwise false.
 */
YAPI b8 filesystem_write(FILE_HANDLE* handle, u64 data_size, const void* data, u64* out_bytes_written);
