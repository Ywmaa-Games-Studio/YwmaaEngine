#pragma once
#include "core/content_hash.h"
#include "defines.h"

// Keeps what backends make of shaders in cache://shaders, so that the next start doesn't have to make it again.
//
//     <key>.spv                    the SPIR-V of one entry point
//     <vendor>_<device>.pipelines  what the driver of that GPU has made of all of them
//
// An entry has the hash of everything it was made of. If any of that changes, the entry isn't found, and a new one is made.
// So nothing here is ever out of date, and nobody has to delete anything. A file that is broken counts as not there.
// WebGPU has no such cache: its interface gives programs nothing they could keep. Browsers have one of their own.

/** @brief Raise it when an entry with the same key would have to be different. */
#define SHADER_CACHE_VERSION 1u
#define SHADER_CACHE_FOLDER "cache://shaders"
#define SHADER_CACHE_PATH_MAX 96
/** @brief More SPIR-V files than this, and the oldest go. */
#define SHADER_CACHE_FILES_MAX 1024u

/** @brief What the SPIR-V of a shader depends on. */
typedef struct SHADER_CACHE_SOURCE {
    /** @brief The whole text, with its #ifdefs resolved. */
    const char* text;
    const char* entry_point;
    u32 stage;
    u32 spirv_minor;
    /** @brief Which compiler: another one makes another SPIR-V. */
    const char* compiler;
    /** @brief Where resources go. Any bytes without gaps. */
    const void* bindings;
    u64 bindings_size;
} SHADER_CACHE_SOURCE;

/** @brief What a driver's pipelines depend on, besides their shaders, which the driver compares itself. */
typedef struct SHADER_CACHE_DEVICE {
    u32 vendor;
    u32 device;
    u32 driver_version;
    u8 cache_id[16];  // pipelineCacheUUID
} SHADER_CACHE_DEVICE;

YAPI CONTENT_HASH shader_cache_source_key(const SHADER_CACHE_SOURCE* source);
YAPI CONTENT_HASH shader_cache_device_key(const SHADER_CACHE_DEVICE* device);

YAPI void shader_cache_source_path(CONTENT_HASH key, char out_path[SHADER_CACHE_PATH_MAX]);
/** @brief One for each GPU, so that a new driver replaces the file of the old one. */
YAPI void shader_cache_device_path(const SHADER_CACHE_DEVICE* device, char out_path[SHADER_CACHE_PATH_MAX]);

/**
 * @brief Reads an entry.
 * @return To be freed with yfree(), aligned to 16 bytes. 0 if there is none with this key, or if it is broken: make it again.
 */
YAPI void* shader_cache_read(const char* path, CONTENT_HASH key, u64* out_size);
/** @brief Others see the old file or the new one, never a half. False, with a warning, if it can't be written: go on without. */
YAPI b8 shader_cache_write(const char* path, CONTENT_HASH key, const void* bytes, u64 size);

/**
 * @brief Whether a driver may see these bytes: Vulkan's own header has to be of this device. Drivers should look themselves,
 * but not all of them do.
 */
YAPI b8 shader_cache_pipelines_fit(const void* bytes, u64 size, const SHADER_CACHE_DEVICE* device);

/** @brief Deletes the oldest SPIR-V files until only so many are left. Files of others in the folder stay. */
YAPI void shader_cache_trim(u32 files_max);
/** @brief Deletes all entries. */
YAPI void shader_cache_clear(void);
