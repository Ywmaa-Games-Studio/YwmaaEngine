#pragma once
// Capability-based mod loader for `mod.yproj` manifests and priority-stacked `.ypak` overlays.
//
// Mods are staged from `.ypak` files, in-memory `.ypak` buffers, or directories containing
// `mod.yproj` (`ytext` manifest). Dependencies are validated and sorted deterministically via
// Kahn's topological sort with cycle detection. Every mod runs under least-privilege capability
// enforcement: dangerous capabilities (`FS_USER_READ`, `FS_USER_WRITE`, `NET_HTTP`) are never
// granted silently, `.ypak` overlays mount onto `res://` only when `ASSETS_OVERRIDE` is granted,
// and directory mods mount read-only under private mount names. Unloading cleanly destroys the
// mod's script module and unmounts its overlay, restoring lower-priority mods and base assets.

#include "core/uuid.h"
#include "core/version.h"
#include "defines.h"
#include "io/vfs.h"
#include "memory/allocator.h"
#include "scripting/yscript_backend.h"

#define YMOD_MANIFEST_FILENAME     "mod.yproj"
#define YMOD_NAME_MAX              128U
#define YMOD_DESC_MAX              256U
#define YMOD_BACKEND_NAME_MAX      32U
#define YMOD_MAX_DEPS              32U
#define YMOD_MAX_MODS              64U
#define YMOD_ERROR_MSG_MAX         256U
#define YMOD_OVERLAY_PRIORITY_BASE 100

#define YMOD_CAP_DANGEROUS ( \
    YSCRIPT_CAP_FS_USER_READ | \
    YSCRIPT_CAP_FS_USER_WRITE | \
    YSCRIPT_CAP_NET_HTTP)

#define YMOD_CAP_DEFAULT_ALLOWED (YSCRIPT_CAP_SAFE_DEFAULT | YSCRIPT_CAP_ASSETS_OVERRIDE)

#define YMOD_DEFAULT_MAX_MEMORY_CAP (64ULL * 1024ULL * 1024ULL)
#define YMOD_DEFAULT_MAX_TICK_FUEL  5000000ULL

typedef enum E_YMOD_STATUS {
    YMOD_OK = 0,
    YMOD_ERR_INVALID_ARG,
    YMOD_ERR_NOT_FOUND,
    YMOD_ERR_IO_FAILED,
    YMOD_ERR_PARSE_FAILED,
    YMOD_ERR_UNSAFE_PATH,
    YMOD_ERR_DUPLICATE_ID,
    YMOD_ERR_MISSING_DEPENDENCY,
    YMOD_ERR_DEPENDENCY_CYCLE,
    YMOD_ERR_VERSION_MISMATCH,
    YMOD_ERR_SCRIPT_LOAD_FAILED,
    YMOD_ERR_MOUNT_FAILED,
    YMOD_ERR_HAS_DEPENDENTS,
    YMOD_ERR_CAPACITY_FULL,
    YMOD_ERR_NO_MEMORY,
} E_YMOD_STATUS;

YAPI const char* ymod_status_name(E_YMOD_STATUS status);

typedef struct YMOD_DEPENDENCY {
    ASSET_ID id;  // Valid if dependency key was a UUID; ASSET_ID_NONE if named.
    char name[YMOD_NAME_MAX];
    char version_constraint[YVERSION_STRING_MAX];
    b8 optional;
} YMOD_DEPENDENCY;

typedef struct YMOD_MANIFEST {
    ASSET_ID id;
    char name[YMOD_NAME_MAX];
    char author[YMOD_NAME_MAX];
    char description[YMOD_DESC_MAX];
    YSEMVER version;
    char version_string[YVERSION_STRING_MAX];
    char engine_version[YVERSION_STRING_MAX];
    i32 priority;

    char entry_script[VFS_PATH_MAX];
    char entry_backend[YMOD_BACKEND_NAME_MAX];
    ASSET_ID entry_script_asset;

    YMOD_DEPENDENCY dependencies[YMOD_MAX_DEPS];
    u32 dependency_count;

    u64 requested_capabilities;
    u64 memory_mib;
    u64 tick_fuel;
} YMOD_MANIFEST;

typedef enum E_YMOD_SOURCE_KIND {
    YMOD_SOURCE_PAK_FILE = 0,
    YMOD_SOURCE_PAK_MEMORY,
    YMOD_SOURCE_DIRECTORY,
} E_YMOD_SOURCE_KIND;

typedef enum E_YMOD_STATE {
    YMOD_STATE_STAGED = 0,
    YMOD_STATE_LOADED,
    YMOD_STATE_FAILED,
} E_YMOD_STATE;

typedef struct YMOD_INFO {
    YMOD_MANIFEST manifest;
    E_YMOD_SOURCE_KIND source_kind;
    E_YMOD_STATE state;
    char source_path[VFS_PATH_MAX];
    u64 granted_capabilities;
    u64 denied_capabilities;
    u64 effective_memory_cap_bytes;
    u64 effective_tick_fuel;
    i32 load_order_index;
    i32 overlay_priority;
    b8 assets_mounted;
    YSCRIPT_MODULE_HANDLE module_handle;
    E_YMOD_STATUS last_status;
} YMOD_INFO;

/**
 * @brief Optional policy hook called before loading each mod to approve capabilities.
 * @returns Bitmask of capabilities approved for this mod (intersected with requested).
 */
typedef u64 (*PFN_YMOD_CAPABILITY_APPROVE)(
    void* user_data,
    const YMOD_MANIFEST* manifest,
    u64 requested_capabilities,
    u64 default_allowed_capabilities);

typedef struct YMOD_LOADER_CONFIG {
    ALLOCATOR allocator;            // Zero: engine heap with MEMORY_TAG_GAME.
    u64 allowed_capabilities;       // 0: YMOD_CAP_DEFAULT_ALLOWED (excludes dangerous caps).
    u64 max_memory_cap_bytes;       // 0: YMOD_DEFAULT_MAX_MEMORY_CAP (64 MiB).
    u64 max_tick_fuel;              // 0: YMOD_DEFAULT_MAX_TICK_FUEL (5,000,000).
    PFN_YMOD_CAPABILITY_APPROVE approve_fn;
    void* approve_user_data;
} YMOD_LOADER_CONFIG;

typedef struct YMOD_LOADER YMOD_LOADER;

// ---- Helpers & manifest parsing ----

/**
 * @brief Validates a relative path inside a mod archive or folder.
 *        Rejects empty paths, leading/trailing slashes, `//`, `\\`, `:`, control chars, `.`, and `..`.
 */
YAPI b8 ymod_rel_path_is_safe(const char* rel_path);

/**
 * @brief Checks if `version` satisfies `constraint` ("", "*", ">=X.Y.Z", ">X.Y.Z", "<=X.Y.Z",
 *        "<X.Y.Z", "=X.Y.Z", "==X.Y.Z", "X.Y.Z", or "^X.Y.Z").
 */
YAPI b8 ymod_version_satisfies(const YSEMVER* version, const char* constraint);

/** @brief Formats a YSCRIPT_CAPABILITIES bitmask as a comma-separated list (returns "none" if 0). */
YAPI u32 ymod_capabilities_format(u64 capabilities, char* out_buf, u32 buf_size);

YAPI E_YMOD_STATUS ymod_manifest_parse_text(const char* text, u64 length, const char* source_name, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap);
YAPI E_YMOD_STATUS ymod_manifest_parse_file(const char* path, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap);
YAPI E_YMOD_STATUS ymod_manifest_parse_pak_file(const char* pak_path, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap);
YAPI E_YMOD_STATUS ymod_manifest_parse_pak_memory(const void* pak_bytes, u64 pak_size, YMOD_MANIFEST* out_manifest, char* out_error, u32 error_cap);

// ---- Loader lifecycle ----

YAPI YMOD_LOADER* ymod_loader_create(YSCRIPT_RUNTIME* runtime, const YMOD_LOADER_CONFIG* config);
YAPI void ymod_loader_destroy(YMOD_LOADER* loader);
YAPI const char* ymod_loader_last_error(const YMOD_LOADER* loader);

// ---- Staging & discovery ----

YAPI E_YMOD_STATUS ymod_loader_stage_pak_file(YMOD_LOADER* loader, const char* pak_path, ASSET_ID* out_id);
/** @brief Copies `pak_bytes` into loader-owned memory so the caller may free its buffer immediately. */
YAPI E_YMOD_STATUS ymod_loader_stage_pak_memory(YMOD_LOADER* loader, const char* label, const void* pak_bytes, u64 pak_size, ASSET_ID* out_id);
YAPI E_YMOD_STATUS ymod_loader_stage_directory(YMOD_LOADER* loader, const char* dir_path, ASSET_ID* out_id);
/** @brief Scans `mods_dir` for `*.ypak` archives and subdirectories containing `mod.yproj`. */
YAPI E_YMOD_STATUS ymod_loader_scan_directory(YMOD_LOADER* loader, const char* mods_dir, u32* out_staged_count);

// ---- Dependency resolution, loading & unloading ----

YAPI E_YMOD_STATUS ymod_loader_resolve_order(YMOD_LOADER* loader);
YAPI E_YMOD_STATUS ymod_loader_load_all(YMOD_LOADER* loader);
YAPI E_YMOD_STATUS ymod_loader_load(YMOD_LOADER* loader, ASSET_ID mod_id);
YAPI E_YMOD_STATUS ymod_loader_unload(YMOD_LOADER* loader, ASSET_ID mod_id, b8 cascade);
YAPI void ymod_loader_unload_all(YMOD_LOADER* loader);

// ---- Inspection ----

YAPI u32 ymod_loader_count(const YMOD_LOADER* loader);
YAPI b8 ymod_loader_info_at(const YMOD_LOADER* loader, u32 index, YMOD_INFO* out_info);
YAPI b8 ymod_loader_find(const YMOD_LOADER* loader, ASSET_ID mod_id, YMOD_INFO* out_info);
YAPI u32 ymod_loader_get_order(const YMOD_LOADER* loader, ASSET_ID* out_ids, u32 max_count);
