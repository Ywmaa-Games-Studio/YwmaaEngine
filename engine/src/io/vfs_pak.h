#pragma once

#include "assets/asset_memory_analyzer.h"
#include "assets/asset_types.h"
#include "core/content_hash.h"
#include "core/uuid.h"
#include "defines.h"
#include "io/vfs.h"

/**
 * Read-only `.ypak` archive format and priority-stacked VFS mounts.
 *
 * All multi-byte fields are little-endian and all entry payloads are aligned to 16 bytes.
 * Entries are stored sorted by normalized relative path (no mount prefix) for O(log N) lookup.
 * An auxiliary ID table is sorted by (id.hi, id.lo) for O(log N) lookup by ASSET_ID.
 *
 * Higher `priority` wins on overlapping paths; ties break in favor of the most recently mounted archive
 * so patch/DLC archives cleanly override base game files.
 */

#define YPAK_MAGIC 0x4B415059u  // "YPAK"
#define YPAK_VERSION 1u
#define YPAK_NONE_INDEX 0xFFFFFFFFu
#define YPAK_MOUNT_MAX 64u

typedef enum E_YPAK_FLAGS {
    YPAK_FLAG_COOKED_ONLY = 1u << 0
} E_YPAK_FLAGS;

typedef enum E_YPAK_COMPRESSION {
    YPAK_COMPRESS_NONE = 0,
    YPAK_COMPRESS_LZ4 = 1
} E_YPAK_COMPRESSION;

typedef struct YPAK_HEADER {
    u32 magic;
    u32 version;
    u32 target;  // E_ASSET_TARGET
    u32 flags;   // E_YPAK_FLAGS
    u32 entry_count;
    u32 id_entry_count;
    u32 manifest_count;
    u32 manifest_asset_count;
    u64 entries_offset;
    u64 id_table_offset;
    u64 manifests_offset;
    u64 manifest_assets_offset;
    u64 strings_offset;
    u64 strings_size;
    u64 total_file_size;
    CONTENT_HASH content_hash;
} YPAK_HEADER;

typedef struct YPAK_ENTRY {
    ASSET_ID id;
    u32 path_offset;  // Into strings table (relative path, e.g. "cooked/<uuid>.pc.y_model").
    u32 asset_type;   // E_ASSET_TYPE
    u64 data_offset;
    u64 stored_size;
    u64 uncompressed_size;
    u32 compression;  // E_YPAK_COMPRESSION
    u32 crc32;        // IEEE 802.3 CRC32 of uncompressed bytes.
} YPAK_ENTRY;

typedef struct YPAK_ID_ENTRY {
    ASSET_ID id;
    u32 entry_index;         // Primary entry (cooked blob if cooked, else source/native).
    u32 source_entry_index;  // Source entry index if also packed, else YPAK_NONE_INDEX.
} YPAK_ID_ENTRY;

typedef struct YPAK_MANIFEST_ASSET {
    ASSET_ID id;
    u32 lifetime_tier;  // E_ASSET_LIFETIME_TIER
    u32 asset_type;     // E_ASSET_TYPE
} YPAK_MANIFEST_ASSET;

typedef struct YPAK_MANIFEST_RECORD {
    u32 version;
    u32 target;
    ASSET_ID scene_id;
    u32 scene_path_offset;  // Into strings table.
    u32 first_asset;
    u32 asset_count;
    u32 reserved;
    u64 level_cpu_bytes;
    u64 shared_cpu_bytes;
    u64 level_scratch_peak_bytes;
    u64 scene_ecs_bytes;
    u64 gpu_vertex_bytes;
    u64 gpu_index_bytes;
    u64 gpu_skinning_bytes;
    u64 gpu_texture_bytes;
    u64 level_vram_bytes;
    u32 unique_asset_count;
    u32 exclusive_asset_count;
    u32 shared_asset_count;
    u32 entity_count;
    u32 instance_count;
    u32 mesh_count;
    u32 geometry_count;
    u32 material_count;
    u32 texture_count;
    u32 skeleton_count;
    u32 bone_count;
    u32 light_count;
} YPAK_MANIFEST_RECORD;

typedef struct VFS_PAK VFS_PAK;

//START Checksum & LZ4 block codec
YAPI u32 ypak_crc32(const void* data, u64 size);
YAPI u64 ypak_lz4_compress_bound(u64 src_size);
YAPI b8 ypak_lz4_compress(const u8* src, u64 src_size, u8* dst, u64 dst_cap, u64* out_size);
YAPI b8 ypak_lz4_decompress(const u8* src, u64 src_size, u8* dst, u64 dst_size);
//END Checksum & LZ4 block codec

//START Mounts
YAPI VFS_PAK* vfs_pak_mount(const char* mount_name, const char* pak_path, i32 priority);
YAPI VFS_PAK* vfs_pak_mount_prefix(const char* mount_name, const char* pak_path, const char* internal_prefix, i32 priority);
/** @brief Mounts an archive already in memory. If copy_bytes is false, `bytes` must outlive the mount. */
YAPI VFS_PAK* vfs_pak_mount_memory(const char* mount_name, const void* bytes, u64 size, b8 copy_bytes, i32 priority);
/** @brief Shares an already-open pak's file handle/tables under another mount name and optional prefix (refcounted). */
YAPI b8 vfs_pak_mount_submount(VFS_PAK* base_pak, const char* mount_name, const char* internal_prefix, i32 priority);
/** @brief Mirrors the highest-priority pak on src_mount onto dst_mount with sub_prefix (e.g. "res" -> "cooked", "cooked/"). */
YAPI b8 vfs_pak_mirror_submount(const char* src_mount, const char* dst_mount, const char* sub_prefix);
/**
 * @brief Mounts a single game archive for "res" (""), "engine" (""), and "cooked" ("cooked/").
 *        Unmounting `*out_pak` unmounts all three together.
 */
YAPI b8 vfs_pak_mount_game(const char* pak_path, i32 priority, VFS_PAK** out_pak);

YAPI void vfs_pak_unmount(VFS_PAK* pak);
YAPI void vfs_pak_unmount_mount(const char* mount_name);
YAPI void vfs_pak_unmount_all(void);

YAPI b8 vfs_pak_has_mount(const char* mount_name);
YAPI b8 vfs_pak_find_by_id(const char* mount_name, ASSET_ID id, char out_vfs_path[VFS_PATH_MAX]);
YAPI u32 vfs_pak_entry_count(const VFS_PAK* pak);
//END Mounts

//START Level Memory Manifests
YAPI b8 vfs_pak_manifest_find(ASSET_ID scene_id, LEVEL_MEMORY_MANIFEST* out_manifest);
YAPI b8 vfs_pak_manifest_find_path(const char* scene_path, LEVEL_MEMORY_MANIFEST* out_manifest);
YAPI u32 vfs_pak_manifest_count(const VFS_PAK* pak);
YAPI b8 vfs_pak_manifest_at(const VFS_PAK* pak, u32 index, LEVEL_MEMORY_MANIFEST* out_manifest);

/**
 * @brief Reads a manifest directly from a `.ypak` file using plain stdio/malloc (zero ymemory calls),
 *        safe to call before memory_system_init() to size initial heap/arenas.
 * @param scene_path Normalized scene path (e.g. "res://scenes/tests/test_scene.y_scene"), or NULL/"" for the first manifest.
 */
YAPI b8 vfs_pak_peek_manifest_file(const char* pak_path, const char* scene_path, LEVEL_MEMORY_MANIFEST* out_manifest);
/**
 * @brief Reads a single entry directly from a `.ypak` file using plain stdio/malloc (zero ymemory calls),
 *        safe to call before memory_system_init() (e.g. to load embedded project.yproj).
 *        The returned buffer has a trailing NUL byte (`*out_size + 1` allocated). Free with `free()`.
 */
YAPI b8 vfs_pak_peek_file(const char* pak_path, const char* rel_path, void** out_bytes, u64* out_size);
//END Level Memory Manifests
