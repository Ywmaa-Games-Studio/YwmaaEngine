#include "io/vfs_pak.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_archive_hook.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- CRC32 (IEEE 802.3) ----

static u32 crc32_table[256];
static _Atomic b8 crc32_ready = false;

static void crc32_init(void) {
    if (atomic_load_explicit(&crc32_ready, memory_order_acquire)) return;
    for (u32 i = 0; i < 256; ++i) {
        u32 c = i;
        for (u32 b = 0; b < 8; ++b) {
            c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        crc32_table[i] = c;
    }
    atomic_store_explicit(&crc32_ready, true, memory_order_release);
}

u32 ypak_crc32(const void* data, u64 size) {
    crc32_init();
    const u8* bytes = (const u8*)data;
    u32 crc = 0xFFFFFFFFu;
    for (u64 i = 0; i < size; ++i) {
        crc = crc32_table[(crc ^ bytes[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

// ---- Pure-C LZ4 Block Codec ----

#define LZ4_HASH_LOG 12u
#define LZ4_HASH_SIZE (1u << LZ4_HASH_LOG)
#define LZ4_MIN_MATCH 4u
#define LZ4_LAST_LITERALS 5u
#define LZ4_MFLIMIT 12u

static inline u32 lz4_read32(const u8* p) {
    u32 v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline void lz4_write16(u8* p, u16 v) {
    memcpy(p, &v, sizeof(v));
}

static inline u16 lz4_read16(const u8* p) {
    u16 v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline u32 lz4_hash(u32 v) {
    return (v * 2654435761u) >> (32u - LZ4_HASH_LOG);
}

u64 ypak_lz4_compress_bound(u64 src_size) {
    if (src_size == 0) return 0;
    return src_size + (src_size / 255u) + 16u;
}

static b8 lz4_emit_len(u8** dst, const u8* dst_end, u64 len) {
    while (len >= 255u) {
        if (*dst >= dst_end) return false;
        **dst = 255u;
        ++(*dst);
        len -= 255u;
    }
    if (*dst >= dst_end) return false;
    **dst = (u8)len;
    ++(*dst);
    return true;
}

b8 ypak_lz4_compress(const u8* src, u64 src_size, u8* dst, u64 dst_cap, u64* out_size) {
    if (out_size) *out_size = 0;
    if (!src_size) return true;
    if (!src || !dst || !dst_cap) return false;

    u8* op = dst;
    const u8* dst_end = dst + dst_cap;
    const u8* ip = src;
    const u8* anchor = src;
    const u8* src_end = src + src_size;

    if (src_size >= LZ4_MFLIMIT + 1u) {
        u32 hash_table[LZ4_HASH_SIZE];
        memset(hash_table, 0, sizeof(hash_table));
        const u8* match_limit = src_end - LZ4_LAST_LITERALS;
        const u8* mflimit = src_end - LZ4_MFLIMIT;

        // First byte never matched at offset 0.
        hash_table[lz4_hash(lz4_read32(ip))] = 0;
        ++ip;

        while (ip <= mflimit) {
            const u32 seq = lz4_read32(ip);
            const u32 h = lz4_hash(seq);
            const u64 ref_pos = hash_table[h];
            const u64 ip_pos = (u64)(ip - src);
            hash_table[h] = (u32)ip_pos;

            const u8* ref = src + ref_pos;
            const u64 dist = ip_pos - ref_pos;
            if (dist == 0 || dist > 65535u || lz4_read32(ref) != seq) {
                ++ip;
                continue;
            }

            // Encode literals before match.
            const u64 lit_len = (u64)(ip - anchor);
            if (op >= dst_end) return false;
            u8* token = op++;
            const u64 lit_tok = lit_len >= 15u ? 15u : lit_len;
            *token = (u8)(lit_tok << 4);
            if (lit_len >= 15u && !lz4_emit_len(&op, dst_end, lit_len - 15u)) return false;
            if ((u64)(dst_end - op) < lit_len) return false;
            if (lit_len) memcpy(op, anchor, (size_t)lit_len);
            op += lit_len;

            // Encode match offset (little-endian u16).
            if ((u64)(dst_end - op) < 2u) return false;
            lz4_write16(op, (u16)dist);
            op += 2u;

            // Extend match length.
            ip += LZ4_MIN_MATCH;
            ref += LZ4_MIN_MATCH;
            const u8* match_start = ip;
            while (ip < match_limit && *ip == *ref) {
                ++ip;
                ++ref;
            }
            const u64 match_len = (u64)(ip - match_start);
            const u64 match_tok = match_len >= 15u ? 15u : match_len;
            *token |= (u8)match_tok;
            if (match_len >= 15u && !lz4_emit_len(&op, dst_end, match_len - 15u)) return false;

            anchor = ip;
            if (ip > mflimit) break;
            // Populate hash for the position just before next anchor.
            hash_table[lz4_hash(lz4_read32(ip - 2))] = (u32)(ip - 2 - src);
        }
    }

    // Encode trailing literals.
    const u64 last_lit = (u64)(src_end - anchor);
    if (op >= dst_end) return false;
    u8* token = op++;
    const u64 lit_tok = last_lit >= 15u ? 15u : last_lit;
    *token = (u8)(lit_tok << 4);
    if (last_lit >= 15u && !lz4_emit_len(&op, dst_end, last_lit - 15u)) return false;
    if ((u64)(dst_end - op) < last_lit) return false;
    if (last_lit) memcpy(op, anchor, (size_t)last_lit);
    op += last_lit;

    if (out_size) *out_size = (u64)(op - dst);
    return true;
}

b8 ypak_lz4_decompress(const u8* src, u64 src_size, u8* dst, u64 dst_size) {
    if (dst_size == 0) return src_size == 0;
    if (!src || !dst || src_size == 0) return false;

    const u8* ip = src;
    const u8* const src_end = src + src_size;
    u8* op = dst;
    u8* const dst_end = dst + dst_size;

    while (ip < src_end) {
        const u8 token = *ip++;
        u64 lit_len = (u64)(token >> 4);
        if (lit_len == 15u) {
            u8 s;
            do {
                if (ip >= src_end) return false;
                s = *ip++;
                if (lit_len > UINT64_MAX - s) return false;
                lit_len += s;
            } while (s == 255u);
        }
        if (lit_len > (u64)(src_end - ip) || lit_len > (u64)(dst_end - op)) return false;
        if (lit_len) memcpy(op, ip, (size_t)lit_len);
        ip += lit_len;
        op += lit_len;

        if (ip >= src_end) break;

        if ((u64)(src_end - ip) < 2u) return false;
        const u64 offset = (u64)lz4_read16(ip);
        ip += 2u;
        if (offset == 0 || offset > (u64)(op - dst)) return false;

        u64 match_len = (u64)(token & 0x0Fu) + LZ4_MIN_MATCH;
        if ((token & 0x0Fu) == 15u) {
            u8 s;
            do {
                if (ip >= src_end) return false;
                s = *ip++;
                if (match_len > UINT64_MAX - s) return false;
                match_len += s;
            } while (s == 255u);
        }
        if (match_len > (u64)(dst_end - op)) return false;

        const u8* match = op - offset;
        if (offset >= match_len) {
            memcpy(op, match, (size_t)match_len);
            op += match_len;
        } else {
            for (u64 i = 0; i < match_len; ++i) {
                *op++ = match[i];
            }
        }
    }

    return ip == src_end && op == dst_end;
}

// ---- Archive Data & Mount Registry ----

typedef struct VFS_PAK_DATA {
    u32 ref_count;
    b8 is_memory;
    b8 owns_memory;
    const u8* mem_bytes;
    u64 mem_size;
    FILE_HANDLE file;
    YMUTEX read_mutex;
    b8 has_mutex;
    YPAK_HEADER header;
    YPAK_ENTRY* entries;
    YPAK_ID_ENTRY* id_entries;
    YPAK_MANIFEST_RECORD* manifests;
    YPAK_MANIFEST_ASSET* manifest_assets;
    char* strings;
    u64 data_start;
} VFS_PAK_DATA;

struct VFS_PAK {
    b8 is_used;
    char mount_name[VFS_MOUNT_NAME_MAX];
    char prefix[VFS_PATH_MAX];  // "" or ends with '/'
    u64 prefix_len;
    i32 priority;
    u64 sequence;
    VFS_PAK_DATA* data;
    VFS_PAK* child_mounts[2];
    u32 child_count;
};

typedef struct VFS_PAK_FILE {
    VFS_PAK_DATA* data;
    u64 uncompressed_size;
    u64 data_offset;
    u64 stored_size;
    u32 compression;
    u32 crc32;
    u64 cursor;
    u8* decompressed;  // Populated lazily for compressed entries.
} VFS_PAK_FILE;

#ifndef YMEMORY_NO_THREADS
static _Atomic b8 g_mutex_inited = false;
static _Atomic b8 g_mutex_creating = false;
static YMUTEX g_registry_mutex;
#endif
static VFS_PAK g_mounts[YPAK_MOUNT_MAX];
static u64 g_sequence = 0;
static u32 g_active_count = 0;

static void registry_lock(void) {
#ifndef YMEMORY_NO_THREADS
    while (!atomic_load_explicit(&g_mutex_inited, memory_order_acquire)) {
        b8 expected = false;
        if (atomic_compare_exchange_strong(&g_mutex_creating, &expected, true)) {
            ymutex_create(&g_registry_mutex);
            atomic_store_explicit(&g_mutex_inited, true, memory_order_release);
            break;
        }
    }
    ymutex_lock(&g_registry_mutex);
#endif
}

static void registry_unlock(void) {
#ifndef YMEMORY_NO_THREADS
    ymutex_unlock(&g_registry_mutex);
#endif
}

static b8 pak_data_read_raw(VFS_PAK_DATA* data, u64 offset, u64 size, void* out) {
    if (offset > data->header.total_file_size || size > data->header.total_file_size - offset) return false;
    if (size == 0) return true;
    if (data->is_memory) {
        if (offset > data->mem_size || size > data->mem_size - offset) return false;
        memcpy(out, data->mem_bytes + offset, (size_t)size);
        return true;
    }
    ymutex_lock(&data->read_mutex);
    u64 read = 0;
    const b8 ok = filesystem_seek(&data->file, (i64)offset, FILE_SEEK_SET) && filesystem_read(&data->file, size, out, &read);
    ymutex_unlock(&data->read_mutex);
    return ok && read == size;
}

static void pak_data_release(VFS_PAK_DATA* data) {
    if (!data) return;
    if (data->ref_count > 1) {
        --data->ref_count;
        return;
    }
    if (data->is_memory) {
        if (data->owns_memory && data->mem_bytes) yfree((void*)data->mem_bytes);
    } else if (data->file.is_valid) {
        filesystem_close(&data->file);
    }
    if (data->has_mutex) ymutex_destroy(&data->read_mutex);
    yfree(data->entries);
    yfree(data->id_entries);
    yfree(data->manifests);
    yfree(data->manifest_assets);
    yfree(data->strings);
    yfree(data);
}

static void pak_data_release_locked(VFS_PAK_DATA* data) {
    pak_data_release(data);
}

static b8 header_validate(const YPAK_HEADER* h, u64 file_size) {
    if (h->magic != YPAK_MAGIC || h->version != YPAK_VERSION) return false;
    if (h->total_file_size != file_size || file_size < sizeof(YPAK_HEADER)) return false;
    if (h->target >= ASSET_TARGET_COUNT) return false;
    if (h->entry_count) {
        if (h->entries_offset > file_size || (u64)h->entry_count > (file_size - h->entries_offset) / sizeof(YPAK_ENTRY)) return false;
    }
    if (h->id_entry_count) {
        if (h->id_table_offset > file_size || (u64)h->id_entry_count > (file_size - h->id_table_offset) / sizeof(YPAK_ID_ENTRY)) return false;
    }
    if (h->manifest_count) {
        if (h->manifests_offset > file_size || (u64)h->manifest_count > (file_size - h->manifests_offset) / sizeof(YPAK_MANIFEST_RECORD)) return false;
    }
    if (h->manifest_asset_count) {
        if (h->manifest_assets_offset > file_size || (u64)h->manifest_asset_count > (file_size - h->manifest_assets_offset) / sizeof(YPAK_MANIFEST_ASSET)) return false;
    }
    if (!h->strings_size || h->strings_offset > file_size || h->strings_size > file_size - h->strings_offset) return false;
    return true;
}

static b8 pak_data_parse_tables(VFS_PAK_DATA* data, u64 file_size) {
    if (!pak_data_read_raw(data, 0, sizeof(YPAK_HEADER), &data->header)) return false;
    if (!header_validate(&data->header, file_size)) {
        PRINT_ERROR("vfs_pak: invalid or corrupt .ypak header.");
        return false;
    }
    const YPAK_HEADER* h = &data->header;

    if (h->entry_count) {
        const u64 sz = sizeof(YPAK_ENTRY) * (u64)h->entry_count;
        data->entries = yallocate_aligned(sz, 8, MEMORY_TAG_RESOURCE);
        if (!data->entries || !pak_data_read_raw(data, h->entries_offset, sz, data->entries)) return false;
    }
    if (h->id_entry_count) {
        const u64 sz = sizeof(YPAK_ID_ENTRY) * (u64)h->id_entry_count;
        data->id_entries = yallocate_aligned(sz, 8, MEMORY_TAG_RESOURCE);
        if (!data->id_entries || !pak_data_read_raw(data, h->id_table_offset, sz, data->id_entries)) return false;
    }
    if (h->manifest_count) {
        const u64 sz = sizeof(YPAK_MANIFEST_RECORD) * (u64)h->manifest_count;
        data->manifests = yallocate_aligned(sz, 8, MEMORY_TAG_RESOURCE);
        if (!data->manifests || !pak_data_read_raw(data, h->manifests_offset, sz, data->manifests)) return false;
    }
    if (h->manifest_asset_count) {
        const u64 sz = sizeof(YPAK_MANIFEST_ASSET) * (u64)h->manifest_asset_count;
        data->manifest_assets = yallocate_aligned(sz, 8, MEMORY_TAG_RESOURCE);
        if (!data->manifest_assets || !pak_data_read_raw(data, h->manifest_assets_offset, sz, data->manifest_assets)) return false;
    }
    data->strings = yallocate_aligned(h->strings_size, 8, MEMORY_TAG_RESOURCE);
    if (!data->strings || !pak_data_read_raw(data, h->strings_offset, h->strings_size, data->strings)) return false;
    if (data->strings[h->strings_size - 1] != 0) {
        PRINT_ERROR("vfs_pak: string table is not null-terminated.");
        return false;
    }

    // Validate all entry offsets, bounds, compression flags, and sort order.
    for (u32 i = 0; i < h->entry_count; ++i) {
        const YPAK_ENTRY* e = &data->entries[i];
        if (e->path_offset >= h->strings_size) return false;
        if (e->compression != YPAK_COMPRESS_NONE && e->compression != YPAK_COMPRESS_LZ4) return false;
        if (e->compression == YPAK_COMPRESS_NONE && e->stored_size != e->uncompressed_size) return false;
        if (e->data_offset > file_size || e->stored_size > file_size - e->data_offset) return false;
        if (e->data_offset % 16 != 0) return false;
        if (i > 0 && strcmp(data->strings + data->entries[i - 1].path_offset, data->strings + e->path_offset) >= 0) return false;
    }
    for (u32 i = 0; i < h->id_entry_count; ++i) {
        const YPAK_ID_ENTRY* id = &data->id_entries[i];
        if (id->entry_index >= h->entry_count) return false;
        if (id->source_entry_index != YPAK_NONE_INDEX && id->source_entry_index >= h->entry_count) return false;
    }
    for (u32 i = 0; i < h->manifest_count; ++i) {
        const YPAK_MANIFEST_RECORD* m = &data->manifests[i];
        if (m->scene_path_offset >= h->strings_size) return false;
        if ((u64)m->first_asset + (u64)m->asset_count > h->manifest_asset_count) return false;
    }
    return true;
}

static VFS_PAK_DATA* pak_data_open_file(const char* pak_path) {
    if (!pak_path || !pak_path[0]) return 0;
    VFS_PAK_DATA* data = yallocate_aligned(sizeof(VFS_PAK_DATA), 8, MEMORY_TAG_RESOURCE);
    if (!data) return 0;
    yzero_memory(data, sizeof(*data));
    data->ref_count = 1;
    if (!ymutex_create(&data->read_mutex)) {
        yfree(data);
        return 0;
    }
    data->has_mutex = true;
    if (!filesystem_open(pak_path, FILE_MODE_READ, true, &data->file)) {
        pak_data_release(data);
        return 0;
    }
    u64 file_size = 0;
    if (!filesystem_size(&data->file, &file_size)) {
        pak_data_release(data);
        return 0;
    }
    data->header.total_file_size = file_size;
    if (!pak_data_parse_tables(data, file_size)) {
        pak_data_release(data);
        return 0;
    }
    return data;
}

static VFS_PAK_DATA* pak_data_open_memory(const void* bytes, u64 size, b8 copy_bytes) {
    if (!bytes || size < sizeof(YPAK_HEADER)) return 0;
    VFS_PAK_DATA* data = yallocate_aligned(sizeof(VFS_PAK_DATA), 8, MEMORY_TAG_RESOURCE);
    if (!data) return 0;
    yzero_memory(data, sizeof(*data));
    data->ref_count = 1;
    data->is_memory = true;
    data->owns_memory = copy_bytes;
    data->mem_size = size;
    if (copy_bytes) {
        u8* buf = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
        if (!buf) {
            yfree(data);
            return 0;
        }
        memcpy(buf, bytes, (size_t)size);
        data->mem_bytes = buf;
    } else {
        data->mem_bytes = (const u8*)bytes;
    }
    data->header.total_file_size = size;
    if (!pak_data_parse_tables(data, size)) {
        pak_data_release(data);
        return 0;
    }
    return data;
}

static b8 normalize_prefix(const char* prefix, char out[VFS_PATH_MAX], u64* out_len) {
    out[0] = 0;
    *out_len = 0;
    if (!prefix || !prefix[0]) return true;
    const u64 in_len = strlen(prefix);
    u64 pos = 0;
    for (u64 i = 0; i < in_len; ++i) {
        char c = prefix[i] == '\\' ? '/' : prefix[i];
        if (c == '/' && (pos == 0 || out[pos - 1] == '/')) continue;
        if (pos + 2 >= VFS_PATH_MAX) return false;
        out[pos++] = c;
    }
    if (pos > 0 && out[pos - 1] != '/') {
        if (pos + 2 >= VFS_PATH_MAX) return false;
        out[pos++] = '/';
    }
    out[pos] = 0;
    *out_len = pos;
    return true;
}

static const YPAK_ENTRY* entry_find_by_path(const VFS_PAK_DATA* data, const char* rel_path) {
    u32 lo = 0;
    u32 hi = data->header.entry_count;
    while (lo < hi) {
        const u32 mid = lo + (hi - lo) / 2u;
        const char* p = data->strings + data->entries[mid].path_offset;
        const int cmp = strcmp(p, rel_path);
        if (cmp == 0) return &data->entries[mid];
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return 0;
}

static int id_compare(ASSET_ID a, ASSET_ID b) {
    if (a.hi != b.hi) return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo) return a.lo < b.lo ? -1 : 1;
    return 0;
}

static const YPAK_ID_ENTRY* id_entry_find(const VFS_PAK_DATA* data, ASSET_ID id) {
    u32 lo = 0;
    u32 hi = data->header.id_entry_count;
    while (lo < hi) {
        const u32 mid = lo + (hi - lo) / 2u;
        const int cmp = id_compare(data->id_entries[mid].id, id);
        if (cmp == 0) return &data->id_entries[mid];
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return 0;
}

static b8 entry_has_folder_prefix(const VFS_PAK_DATA* data, const char* folder_prefix) {
    const u64 len = strlen(folder_prefix);
    if (!len) return data->header.entry_count > 0;
    u32 lo = 0;
    u32 hi = data->header.entry_count;
    while (lo < hi) {
        const u32 mid = lo + (hi - lo) / 2u;
        const char* p = data->strings + data->entries[mid].path_offset;
        const int cmp = strncmp(p, folder_prefix, len);
        if (cmp == 0) return true;
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return false;
}

static b8 split_vfs_path(const char* path, char out_mount[VFS_MOUNT_NAME_MAX], char out_rel[VFS_PATH_MAX]) {
    char normal[VFS_PATH_MAX];
    if (!vfs_path_normalize(path, normal, sizeof(normal))) return false;
    const char* sep = strstr(normal, "://");
    if (!sep) return false;
    const u64 mlen = (u64)(sep - normal);
    if (mlen < 2 || mlen >= VFS_MOUNT_NAME_MAX) return false;
    memcpy(out_mount, normal, mlen);
    out_mount[mlen] = 0;
    const char* rel = sep + 3;
    const u64 rlen = strlen(rel);
    if (rlen >= VFS_PATH_MAX) return false;
    memcpy(out_rel, rel, rlen + 1);
    return true;
}

// Collect matching mounts sorted by (priority desc, sequence desc). Caller holds registry lock.
static u32 collect_sorted_mounts(const char* mount_name, u32 out_indices[YPAK_MOUNT_MAX]) {
    u32 count = 0;
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        if (g_mounts[i].is_used && strcmp(g_mounts[i].mount_name, mount_name) == 0) {
            out_indices[count++] = i;
        }
    }
    for (u32 i = 1; i < count; ++i) {
        const u32 key = out_indices[i];
        i32 j = (i32)i - 1;
        while (j >= 0) {
            const VFS_PAK* a = &g_mounts[out_indices[j]];
            const VFS_PAK* b = &g_mounts[key];
            const b8 swap = (b->priority > a->priority) || (b->priority == a->priority && b->sequence > a->sequence);
            if (!swap) break;
            out_indices[j + 1] = out_indices[j];
            --j;
        }
        out_indices[j + 1] = key;
    }
    return count;
}

static b8 lookup_entry_locked(const char* vfs_path, VFS_PAK_DATA** out_data, YPAK_ENTRY* out_entry) {
    char mount[VFS_MOUNT_NAME_MAX];
    char rel[VFS_PATH_MAX];
    if (!split_vfs_path(vfs_path, mount, rel)) return false;

    u32 order[YPAK_MOUNT_MAX];
    const u32 count = collect_sorted_mounts(mount, order);
    for (u32 i = 0; i < count; ++i) {
        const VFS_PAK* pak = &g_mounts[order[i]];
        char full[VFS_PATH_MAX];
        if (pak->prefix_len) {
            const i32 n = snprintf(full, sizeof(full), "%s%s", pak->prefix, rel);
            if (n < 0 || n >= (i32)sizeof(full)) continue;
        } else {
            memcpy(full, rel, strlen(rel) + 1);
        }
        const YPAK_ENTRY* e = entry_find_by_path(pak->data, full);
        if (e) {
            *out_data = pak->data;
            *out_entry = *e;
            return true;
        }
    }
    return false;
}

static b8 decompress_entry_to(VFS_PAK_DATA* data, const YPAK_ENTRY* entry, u8* out_buf) {
    if (entry->uncompressed_size == 0) return true;
    if (entry->compression == YPAK_COMPRESS_NONE) {
        if (!pak_data_read_raw(data, entry->data_offset, entry->stored_size, out_buf)) return false;
    } else if (entry->compression == YPAK_COMPRESS_LZ4) {
        if (data->is_memory) {
            if (entry->data_offset > data->mem_size || entry->stored_size > data->mem_size - entry->data_offset) return false;
            if (!ypak_lz4_decompress(data->mem_bytes + entry->data_offset, entry->stored_size, out_buf, entry->uncompressed_size)) return false;
        } else {
            u8* compressed = yallocate_aligned(entry->stored_size, 16, MEMORY_TAG_RESOURCE);
            if (!compressed) return false;
            const b8 read_ok = pak_data_read_raw(data, entry->data_offset, entry->stored_size, compressed);
            const b8 dec_ok = read_ok && ypak_lz4_decompress(compressed, entry->stored_size, out_buf, entry->uncompressed_size);
            yfree(compressed);
            if (!dec_ok) return false;
        }
    } else {
        return false;
    }
    if (entry->crc32 != 0 && ypak_crc32(out_buf, entry->uncompressed_size) != entry->crc32) {
        PRINT_ERROR("vfs_pak: checksum mismatch reading '%s'.", data->strings + entry->path_offset);
        return false;
    }
    return true;
}

// ---- VFS Archive Hook Implementation ----

static b8 hook_has_mount(const char* mount_name) {
    if (!mount_name) return false;
    registry_lock();
    b8 found = false;
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        if (g_mounts[i].is_used && strcmp(g_mounts[i].mount_name, mount_name) == 0) {
            found = true;
            break;
        }
    }
    registry_unlock();
    return found;
}

static b8 hook_mounts_same(const char* name0, const char* name1) {
    if (!name0 || !name1) return false;
    registry_lock();
    u32 order0[YPAK_MOUNT_MAX], order1[YPAK_MOUNT_MAX];
    const u32 c0 = collect_sorted_mounts(name0, order0);
    const u32 c1 = collect_sorted_mounts(name1, order1);
    b8 same = false;
    if (c0 > 0 && c0 == c1) {
        same = true;
        for (u32 i = 0; i < c0; ++i) {
            const VFS_PAK* a = &g_mounts[order0[i]];
            const VFS_PAK* b = &g_mounts[order1[i]];
            if (a->data != b->data || strcmp(a->prefix, b->prefix) != 0) {
                same = false;
                break;
            }
        }
    }
    registry_unlock();
    return same;
}

static b8 hook_exists(const char* path) {
    VFS_PAK_DATA* data = 0;
    YPAK_ENTRY entry;
    registry_lock();
    const b8 found = lookup_entry_locked(path, &data, &entry);
    registry_unlock();
    if (found) return true;

    // Also treat virtual subdirectories as existing (e.g. "cooked://", "res://models").
    char mount[VFS_MOUNT_NAME_MAX];
    char rel[VFS_PATH_MAX];
    if (!split_vfs_path(path, mount, rel)) return false;
    registry_lock();
    u32 order[YPAK_MOUNT_MAX];
    const u32 count = collect_sorted_mounts(mount, order);
    b8 is_dir = false;
    for (u32 i = 0; i < count && !is_dir; ++i) {
        const VFS_PAK* pak = &g_mounts[order[i]];
        char folder[VFS_PATH_MAX];
        if (!rel[0]) {
            is_dir = pak->prefix_len ? entry_has_folder_prefix(pak->data, pak->prefix) : (pak->data->header.entry_count > 0);
        } else {
            const i32 n = snprintf(folder, sizeof(folder), "%s%s/", pak->prefix, rel);
            if (n > 0 && n < (i32)sizeof(folder)) is_dir = entry_has_folder_prefix(pak->data, folder);
        }
    }
    registry_unlock();
    return is_dir;
}

static b8 hook_info(const char* path, u64* out_size, i64* out_modified) {
    VFS_PAK_DATA* data = 0;
    YPAK_ENTRY entry;
    registry_lock();
    const b8 found = lookup_entry_locked(path, &data, &entry);
    registry_unlock();
    if (!found) return false;
    if (out_size) *out_size = entry.uncompressed_size;
    if (out_modified) *out_modified = 0;
    return true;
}

typedef struct VISIT_COLLECT {
    char* name;
    b8 is_folder;
    u64 size;
} VISIT_COLLECT;

static b8 hook_visit(const char* path, PFN_filesystem_visit function, void* user, b8* out_has_mount) {
    if (out_has_mount) *out_has_mount = false;
    char mount[VFS_MOUNT_NAME_MAX];
    char rel[VFS_PATH_MAX];
    if (!split_vfs_path(path, mount, rel)) return false;

    VISIT_COLLECT* items = 0;
    u32 item_count = 0;
    u32 item_cap = 0;
    b8 found_dir = false;

    registry_lock();
    u32 order[YPAK_MOUNT_MAX];
    const u32 count = collect_sorted_mounts(mount, order);
    if (out_has_mount) *out_has_mount = count > 0;

    for (u32 m = 0; m < count; ++m) {
        const VFS_PAK* pak = &g_mounts[order[m]];
        char folder[VFS_PATH_MAX];
        u64 folder_len = 0;
        if (!rel[0]) {
            memcpy(folder, pak->prefix, pak->prefix_len + 1);
            folder_len = pak->prefix_len;
        } else {
            const i32 n = snprintf(folder, sizeof(folder), "%s%s/", pak->prefix, rel);
            if (n < 0 || n >= (i32)sizeof(folder)) continue;
            folder_len = (u64)n;
        }

        const VFS_PAK_DATA* d = pak->data;
        // Binary search to first entry >= folder.
        u32 lo = 0, hi = d->header.entry_count;
        while (lo < hi) {
            const u32 mid = lo + (hi - lo) / 2u;
            if (strcmp(d->strings + d->entries[mid].path_offset, folder) < 0) lo = mid + 1u;
            else hi = mid;
        }
        for (u32 i = lo; i < d->header.entry_count; ++i) {
            const char* p = d->strings + d->entries[i].path_offset;
            if (folder_len && strncmp(p, folder, folder_len) != 0) break;
            found_dir = true;
            const char* rest = p + folder_len;
            if (!rest[0]) continue;
            const char* slash = strchr(rest, '/');
            const b8 is_folder = slash != 0;
            const u64 name_len = slash ? (u64)(slash - rest) : strlen(rest);

            b8 dup = false;
            for (u32 k = 0; k < item_count; ++k) {
                if (strlen(items[k].name) == name_len && memcmp(items[k].name, rest, name_len) == 0) {
                    dup = true;
                    break;
                }
            }
            if (dup) continue;
            if (item_count == item_cap) {
                const u32 new_cap = item_cap ? item_cap * 2u : 32u;
                VISIT_COLLECT* grown = yreallocate(items, sizeof(VISIT_COLLECT) * item_cap, sizeof(VISIT_COLLECT) * new_cap, MEMORY_TAG_RESOURCE);
                if (!grown) break;
                items = grown;
                item_cap = new_cap;
            }
            char* name = yallocate(name_len + 1, MEMORY_TAG_STRING);
            if (!name) break;
            memcpy(name, rest, name_len);
            name[name_len] = 0;
            items[item_count++] = (VISIT_COLLECT){.name = name, .is_folder = is_folder, .size = is_folder ? 0 : d->entries[i].uncompressed_size};
        }
    }
    registry_unlock();

    for (u32 i = 0; i < item_count; ++i) {
        const FILESYSTEM_ENTRY e = {.name = items[i].name, .is_folder = items[i].is_folder, .is_hidden = items[i].name[0] == '.', .size = items[i].size, .modified = 0};
        if (!function(&e, user)) break;
    }
    for (u32 i = 0; i < item_count; ++i) yfree(items[i].name);
    yfree(items);
    return found_dir || (!rel[0] && count > 0);
}

static void* hook_open_read(const char* path) {
    VFS_PAK_DATA* data = 0;
    YPAK_ENTRY entry;
    registry_lock();
    const b8 found = lookup_entry_locked(path, &data, &entry);
    if (found) ++data->ref_count;
    registry_unlock();
    if (!found) return 0;

    VFS_PAK_FILE* vf = yallocate_aligned(sizeof(VFS_PAK_FILE), 8, MEMORY_TAG_RESOURCE);
    if (!vf) {
        registry_lock();
        pak_data_release_locked(data);
        registry_unlock();
        return 0;
    }
    *vf = (VFS_PAK_FILE){
        .data = data,
        .uncompressed_size = entry.uncompressed_size,
        .data_offset = entry.data_offset,
        .stored_size = entry.stored_size,
        .compression = entry.compression,
        .crc32 = entry.crc32,
        .cursor = 0,
        .decompressed = 0,
    };
    return vf;
}

static void hook_close(void* vhandle) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf) return;
    yfree(vf->decompressed);
    registry_lock();
    pak_data_release_locked(vf->data);
    registry_unlock();
    yfree(vf);
}

static b8 hook_size(void* vhandle, u64* out_size) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf || !out_size) return false;
    *out_size = vf->uncompressed_size;
    return true;
}

static b8 hook_seek(void* vhandle, i64 offset, E_FILE_SEEK origin) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf) return false;
    i64 base = 0;
    if (origin == FILE_SEEK_SET) base = 0;
    else if (origin == FILE_SEEK_CUR) base = (i64)vf->cursor;
    else if (origin == FILE_SEEK_END) base = (i64)vf->uncompressed_size;
    else return false;
    const i64 next = base + offset;
    if (next < 0) return false;
    vf->cursor = (u64)next;
    return true;
}

static b8 hook_tell(void* vhandle, u64* out_position) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf || !out_position) return false;
    *out_position = vf->cursor;
    return true;
}

static b8 ensure_decompressed(VFS_PAK_FILE* vf) {
    if (vf->compression == YPAK_COMPRESS_NONE || vf->decompressed || vf->uncompressed_size == 0) return true;
    u8* buf = yallocate_aligned(vf->uncompressed_size, 16, MEMORY_TAG_RESOURCE);
    if (!buf) return false;
    const YPAK_ENTRY e = {
        .data_offset = vf->data_offset,
        .stored_size = vf->stored_size,
        .uncompressed_size = vf->uncompressed_size,
        .compression = vf->compression,
        .crc32 = vf->crc32,
    };
    if (!decompress_entry_to(vf->data, &e, buf)) {
        yfree(buf);
        return false;
    }
    vf->decompressed = buf;
    return true;
}

static b8 hook_read_some(void* vhandle, u64 max_size, void* out_data, u64* out_bytes_read) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf || !out_data || !out_bytes_read) return false;
    *out_bytes_read = 0;
    if (vf->cursor >= vf->uncompressed_size || max_size == 0) return true;
    const u64 avail = vf->uncompressed_size - vf->cursor;
    const u64 to_read = max_size < avail ? max_size : avail;

    if (vf->compression == YPAK_COMPRESS_NONE) {
        if (!pak_data_read_raw(vf->data, vf->data_offset + vf->cursor, to_read, out_data)) return false;
    } else {
        if (!ensure_decompressed(vf)) return false;
        memcpy(out_data, vf->decompressed + vf->cursor, (size_t)to_read);
    }
    vf->cursor += to_read;
    *out_bytes_read = to_read;
    return true;
}

static b8 hook_read_line(void* vhandle, u64 max_length, char* line_buf, u64* out_line_length) {
    VFS_PAK_FILE* vf = (VFS_PAK_FILE*)vhandle;
    if (!vf || !line_buf || !out_line_length || max_length == 0) return false;
    *out_line_length = 0;
    if (vf->cursor >= vf->uncompressed_size) return false;
    const u64 cap = max_length - 1u;
    if (cap == 0) {
        line_buf[0] = 0;
        return true;
    }
    u64 avail = vf->uncompressed_size - vf->cursor;
    u64 want = cap < avail ? cap : avail;
    u64 got = 0;
    const u64 start = vf->cursor;
    if (!hook_read_some(vhandle, want, line_buf, &got) || got == 0) return false;
    u64 len = got;
    for (u64 i = 0; i < got; ++i) {
        if (line_buf[i] == '\n') {
            len = i + 1u;
            vf->cursor = start + len;
            break;
        }
    }
    line_buf[len] = 0;
    *out_line_length = len;
    return true;
}

static void* hook_read_file(const char* path, u64* out_size) {
    *out_size = 0;
    VFS_PAK_DATA* data = 0;
    YPAK_ENTRY entry;
    registry_lock();
    const b8 found = lookup_entry_locked(path, &data, &entry);
    if (found) ++data->ref_count;
    registry_unlock();
    if (!found) return 0;

    u8* buf = yallocate_aligned(entry.uncompressed_size + 1u, 16, MEMORY_TAG_RESOURCE);
    b8 ok = buf && decompress_entry_to(data, &entry, buf);
    registry_lock();
    pak_data_release_locked(data);
    registry_unlock();
    if (!ok) {
        yfree(buf);
        return 0;
    }
    buf[entry.uncompressed_size] = 0;
    *out_size = entry.uncompressed_size;
    return buf;
}

static const VFS_ARCHIVE_FILES g_archive_hooks = {
    .has_mount = hook_has_mount,
    .mounts_same = hook_mounts_same,
    .exists = hook_exists,
    .info = hook_info,
    .visit = hook_visit,
    .open_read = hook_open_read,
    .close = hook_close,
    .size = hook_size,
    .seek = hook_seek,
    .tell = hook_tell,
    .read_some = hook_read_some,
    .read_line = hook_read_line,
    .read_file = hook_read_file,
};

// ---- Public Mount API ----

static VFS_PAK* mount_slot_add(const char* mount_name, VFS_PAK_DATA* data, const char* internal_prefix, i32 priority) {
    if (!mount_name || !mount_name[0] || strlen(mount_name) >= VFS_MOUNT_NAME_MAX) return 0;
    char prefix[VFS_PATH_MAX];
    u64 prefix_len = 0;
    if (!normalize_prefix(internal_prefix, prefix, &prefix_len)) return 0;

    registry_lock();
    VFS_PAK* slot = 0;
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        if (!g_mounts[i].is_used) {
            slot = &g_mounts[i];
            break;
        }
    }
    if (!slot) {
        registry_unlock();
        PRINT_ERROR("vfs_pak: no free mount slots (max %u).", YPAK_MOUNT_MAX);
        return 0;
    }
    yzero_memory(slot, sizeof(*slot));
    slot->is_used = true;
    memcpy(slot->mount_name, mount_name, strlen(mount_name) + 1);
    memcpy(slot->prefix, prefix, prefix_len + 1);
    slot->prefix_len = prefix_len;
    slot->priority = priority;
    slot->sequence = ++g_sequence;
    slot->data = data;
    ++data->ref_count;
    ++g_active_count;
    filesystem_archive_set(&g_archive_hooks);
    registry_unlock();
    return slot;
}

VFS_PAK* vfs_pak_mount_prefix(const char* mount_name, const char* pak_path, const char* internal_prefix, i32 priority) {
    VFS_PAK_DATA* data = pak_data_open_file(pak_path);
    if (!data) return 0;
    VFS_PAK* pak = mount_slot_add(mount_name, data, internal_prefix, priority);
    registry_lock();
    pak_data_release_locked(data);
    registry_unlock();
    return pak;
}

VFS_PAK* vfs_pak_mount(const char* mount_name, const char* pak_path, i32 priority) {
    return vfs_pak_mount_prefix(mount_name, pak_path, "", priority);
}

VFS_PAK* vfs_pak_mount_memory(const char* mount_name, const void* bytes, u64 size, b8 copy_bytes, i32 priority) {
    VFS_PAK_DATA* data = pak_data_open_memory(bytes, size, copy_bytes);
    if (!data) return 0;
    VFS_PAK* pak = mount_slot_add(mount_name, data, "", priority);
    registry_lock();
    pak_data_release_locked(data);
    registry_unlock();
    return pak;
}

b8 vfs_pak_mount_submount(VFS_PAK* base_pak, const char* mount_name, const char* internal_prefix, i32 priority) {
    if (!base_pak || !base_pak->is_used || !base_pak->data) return false;
    return mount_slot_add(mount_name, base_pak->data, internal_prefix, priority) != 0;
}

b8 vfs_pak_mirror_submount(const char* src_mount, const char* dst_mount, const char* sub_prefix) {
    if (!src_mount || !dst_mount) return false;
    registry_lock();
    u32 order[YPAK_MOUNT_MAX];
    const u32 count = collect_sorted_mounts(src_mount, order);
    VFS_PAK_DATA* data = count ? g_mounts[order[0]].data : 0;
    const i32 prio = count ? g_mounts[order[0]].priority : 0;
    char combined[VFS_PATH_MAX];
    if (count) {
        const char* base = g_mounts[order[0]].prefix;
        snprintf(combined, sizeof(combined), "%s%s", base, sub_prefix ? sub_prefix : "");
    }
    if (data) ++data->ref_count;
    registry_unlock();
    if (!data) return false;
    VFS_PAK* slot = mount_slot_add(dst_mount, data, combined, prio);
    registry_lock();
    pak_data_release_locked(data);
    registry_unlock();
    return slot != 0;
}

b8 vfs_pak_mount_game(const char* pak_path, i32 priority, VFS_PAK** out_pak) {
    if (out_pak) *out_pak = 0;
    VFS_PAK* res = vfs_pak_mount_prefix("res", pak_path, "", priority);
    if (!res) return false;
    VFS_PAK* engine = mount_slot_add("engine", res->data, "", priority);
    VFS_PAK* cooked = mount_slot_add(ASSET_COOKED_MOUNT, res->data, "cooked/", priority);
    if (!engine || !cooked) {
        if (engine) vfs_pak_unmount(engine);
        if (cooked) vfs_pak_unmount(cooked);
        vfs_pak_unmount(res);
        return false;
    }
    res->child_mounts[0] = engine;
    res->child_mounts[1] = cooked;
    res->child_count = 2;
    if (out_pak) *out_pak = res;
    return true;
}

static void unmount_single(VFS_PAK* pak) {
    if (!pak) return;
    registry_lock();
    if (pak->is_used) {
        VFS_PAK_DATA* data = pak->data;
        yzero_memory(pak, sizeof(*pak));
        if (g_active_count > 0) --g_active_count;
        if (g_active_count == 0) filesystem_archive_set(0);
        pak_data_release_locked(data);
    }
    registry_unlock();
}

void vfs_pak_unmount(VFS_PAK* pak) {
    if (!pak) return;
    VFS_PAK* children[2] = {0, 0};
    u32 child_count = 0;
    registry_lock();
    if (pak->is_used) {
        child_count = pak->child_count;
        for (u32 i = 0; i < child_count; ++i) children[i] = pak->child_mounts[i];
        pak->child_count = 0;
    }
    registry_unlock();
    for (u32 i = 0; i < child_count; ++i) unmount_single(children[i]);
    unmount_single(pak);
}

void vfs_pak_unmount_mount(const char* mount_name) {
    if (!mount_name) return;
    VFS_PAK* to_remove[YPAK_MOUNT_MAX];
    u32 count = 0;
    registry_lock();
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        if (g_mounts[i].is_used && strcmp(g_mounts[i].mount_name, mount_name) == 0) {
            to_remove[count++] = &g_mounts[i];
        }
    }
    registry_unlock();
    for (u32 i = 0; i < count; ++i) vfs_pak_unmount(to_remove[i]);
}

void vfs_pak_unmount_all(void) {
    VFS_PAK* to_remove[YPAK_MOUNT_MAX];
    u32 count = 0;
    registry_lock();
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        if (g_mounts[i].is_used) to_remove[count++] = &g_mounts[i];
    }
    registry_unlock();
    for (u32 i = 0; i < count; ++i) unmount_single(to_remove[i]);
}

b8 vfs_pak_has_mount(const char* mount_name) {
    return hook_has_mount(mount_name);
}

b8 vfs_pak_find_by_id(const char* mount_name, ASSET_ID id, char out_vfs_path[VFS_PATH_MAX]) {
    if (!mount_name || !out_vfs_path || !asset_id_is_valid(id)) return false;
    registry_lock();
    u32 order[YPAK_MOUNT_MAX];
    const u32 count = collect_sorted_mounts(mount_name, order);
    b8 found = false;
    for (u32 i = 0; i < count; ++i) {
        const VFS_PAK* pak = &g_mounts[order[i]];
        const YPAK_ID_ENTRY* id_e = id_entry_find(pak->data, id);
        if (!id_e) continue;
        const char* rel = pak->data->strings + pak->data->entries[id_e->entry_index].path_offset;
        if (pak->prefix_len) {
            if (strncmp(rel, pak->prefix, pak->prefix_len) != 0) continue;
            rel += pak->prefix_len;
        }
        const i32 n = snprintf(out_vfs_path, VFS_PATH_MAX, "%s://%s", mount_name, rel);
        if (n > 0 && n < VFS_PATH_MAX) {
            found = true;
            break;
        }
    }
    registry_unlock();
    return found;
}

u32 vfs_pak_entry_count(const VFS_PAK* pak) {
    return pak && pak->is_used && pak->data ? pak->data->header.entry_count : 0;
}

// ---- Manifest Helpers ----

static void manifest_unpack(const VFS_PAK_DATA* data, const YPAK_MANIFEST_RECORD* r, LEVEL_MEMORY_MANIFEST* out) {
    yzero_memory(out, sizeof(*out));
    out->version = r->version;
    out->target = r->target;
    out->scene_id = r->scene_id;
    snprintf(out->scene_path, sizeof(out->scene_path), "%s", data->strings + r->scene_path_offset);
    out->level_cpu_bytes = r->level_cpu_bytes;
    out->shared_cpu_bytes = r->shared_cpu_bytes;
    out->level_scratch_peak_bytes = r->level_scratch_peak_bytes;
    out->scene_ecs_bytes = r->scene_ecs_bytes;
    out->gpu_vertex_bytes = r->gpu_vertex_bytes;
    out->gpu_index_bytes = r->gpu_index_bytes;
    out->gpu_skinning_bytes = r->gpu_skinning_bytes;
    out->gpu_texture_bytes = r->gpu_texture_bytes;
    out->level_vram_bytes = r->level_vram_bytes;
    out->unique_asset_count = r->unique_asset_count;
    out->exclusive_asset_count = r->exclusive_asset_count;
    out->shared_asset_count = r->shared_asset_count;
    out->entity_count = r->entity_count;
    out->instance_count = r->instance_count;
    out->mesh_count = r->mesh_count;
    out->geometry_count = r->geometry_count;
    out->material_count = r->material_count;
    out->texture_count = r->texture_count;
    out->skeleton_count = r->skeleton_count;
    out->bone_count = r->bone_count;
    out->light_count = r->light_count;
}

b8 vfs_pak_manifest_find(ASSET_ID scene_id, LEVEL_MEMORY_MANIFEST* out_manifest) {
    if (!out_manifest || !asset_id_is_valid(scene_id)) return false;
    registry_lock();
    b8 found = false;
    i32 best_prio = 0;
    u64 best_seq = 0;
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        const VFS_PAK* pak = &g_mounts[i];
        if (!pak->is_used || !pak->data) continue;
        for (u32 m = 0; m < pak->data->header.manifest_count; ++m) {
            const YPAK_MANIFEST_RECORD* r = &pak->data->manifests[m];
            if (!asset_id_equal(r->scene_id, scene_id)) continue;
            if (!found || pak->priority > best_prio || (pak->priority == best_prio && pak->sequence > best_seq)) {
                manifest_unpack(pak->data, r, out_manifest);
                found = true;
                best_prio = pak->priority;
                best_seq = pak->sequence;
            }
        }
    }
    registry_unlock();
    return found;
}

b8 vfs_pak_manifest_find_path(const char* scene_path, LEVEL_MEMORY_MANIFEST* out_manifest) {
    if (!out_manifest || !scene_path || !scene_path[0]) return false;
    char normal[VFS_PATH_MAX];
    const char* wanted = vfs_path_normalize(scene_path, normal, sizeof(normal)) ? normal : scene_path;
    registry_lock();
    b8 found = false;
    i32 best_prio = 0;
    u64 best_seq = 0;
    for (u32 i = 0; i < YPAK_MOUNT_MAX; ++i) {
        const VFS_PAK* pak = &g_mounts[i];
        if (!pak->is_used || !pak->data) continue;
        for (u32 m = 0; m < pak->data->header.manifest_count; ++m) {
            const YPAK_MANIFEST_RECORD* r = &pak->data->manifests[m];
            const char* mp = pak->data->strings + r->scene_path_offset;
            if (strcmp(mp, wanted) != 0) continue;
            if (!found || pak->priority > best_prio || (pak->priority == best_prio && pak->sequence > best_seq)) {
                manifest_unpack(pak->data, r, out_manifest);
                found = true;
                best_prio = pak->priority;
                best_seq = pak->sequence;
            }
        }
    }
    registry_unlock();
    return found;
}

u32 vfs_pak_manifest_count(const VFS_PAK* pak) {
    return pak && pak->is_used && pak->data ? pak->data->header.manifest_count : 0;
}

b8 vfs_pak_manifest_at(const VFS_PAK* pak, u32 index, LEVEL_MEMORY_MANIFEST* out_manifest) {
    if (!pak || !pak->is_used || !pak->data || !out_manifest || index >= pak->data->header.manifest_count) return false;
    manifest_unpack(pak->data, &pak->data->manifests[index], out_manifest);
    return true;
}

static b8 stdio_seek(FILE* f, u64 offset) {
#ifdef _WIN32
    return _fseeki64(f, (i64)offset, SEEK_SET) == 0;
#else
    return fseeko(f, (off_t)offset, SEEK_SET) == 0;
#endif
}

static u64 stdio_file_size(FILE* f) {
#ifdef _WIN32
    if (_fseeki64(f, 0, SEEK_END) != 0) return 0;
    const i64 s = _ftelli64(f);
#else
    if (fseeko(f, 0, SEEK_END) != 0) return 0;
    const off_t s = ftello(f);
#endif
    return s > 0 ? (u64)s : 0;
}

b8 vfs_pak_peek_manifest_file(const char* pak_path, const char* scene_path, LEVEL_MEMORY_MANIFEST* out_manifest) {
    if (!pak_path || !pak_path[0] || !out_manifest) return false;
    yzero_memory(out_manifest, sizeof(*out_manifest));
    FILE* f = fopen(pak_path, "rb");
    if (!f) return false;
    const u64 file_size = stdio_file_size(f);
    YPAK_HEADER h;
    b8 ok = file_size >= sizeof(h) && stdio_seek(f, 0) && fread(&h, 1, sizeof(h), f) == sizeof(h) && header_validate(&h, file_size) && h.manifest_count > 0;
    YPAK_MANIFEST_RECORD* records = 0;
    char* strings = 0;
    if (ok) {
        records = malloc(sizeof(YPAK_MANIFEST_RECORD) * h.manifest_count);
        strings = malloc(h.strings_size);
        ok = records && strings &&
             stdio_seek(f, h.manifests_offset) && fread(records, sizeof(YPAK_MANIFEST_RECORD), h.manifest_count, f) == h.manifest_count &&
             stdio_seek(f, h.strings_offset) && fread(strings, 1, h.strings_size, f) == h.strings_size &&
             strings[h.strings_size - 1] == 0;
    }
    fclose(f);

    b8 found = false;
    if (ok) {
        u32 chosen = 0;
        if (scene_path && scene_path[0]) {
            ok = false;
            for (u32 i = 0; i < h.manifest_count; ++i) {
                if (records[i].scene_path_offset < h.strings_size && strcmp(strings + records[i].scene_path_offset, scene_path) == 0) {
                    chosen = i;
                    ok = true;
                    break;
                }
            }
        }
        if (ok && records[chosen].scene_path_offset < h.strings_size) {
            VFS_PAK_DATA temp = {.strings = strings};
            manifest_unpack(&temp, &records[chosen], out_manifest);
            found = true;
        }
    }
    free(records);
    free(strings);
    return found;
}

b8 vfs_pak_peek_file(const char* pak_path, const char* rel_path, void** out_bytes, u64* out_size) {
    if (out_bytes) *out_bytes = 0;
    if (out_size) *out_size = 0;
    if (!pak_path || !pak_path[0] || !rel_path || !rel_path[0] || !out_bytes) return false;
    FILE* f = fopen(pak_path, "rb");
    if (!f) return false;
    const u64 file_size = stdio_file_size(f);
    YPAK_HEADER h;
    b8 ok = file_size >= sizeof(h) && stdio_seek(f, 0) && fread(&h, 1, sizeof(h), f) == sizeof(h) && header_validate(&h, file_size) && h.entry_count > 0;
    YPAK_ENTRY* entries = 0;
    char* strings = 0;
    if (ok) {
        entries = malloc(sizeof(YPAK_ENTRY) * h.entry_count);
        strings = malloc(h.strings_size);
        ok = entries && strings &&
             stdio_seek(f, h.entries_offset) && fread(entries, sizeof(YPAK_ENTRY), h.entry_count, f) == h.entry_count &&
             stdio_seek(f, h.strings_offset) && fread(strings, 1, h.strings_size, f) == h.strings_size &&
             strings[h.strings_size - 1] == 0;
    }

    const YPAK_ENTRY* found = 0;
    if (ok) {
        u32 lo = 0;
        u32 hi = h.entry_count;
        while (lo < hi) {
            const u32 mid = lo + (hi - lo) / 2u;
            if (entries[mid].path_offset >= h.strings_size) {
                ok = false;
                break;
            }
            const int cmp = strcmp(strings + entries[mid].path_offset, rel_path);
            if (cmp == 0) {
                found = &entries[mid];
                break;
            }
            if (cmp < 0) lo = mid + 1u;
            else hi = mid;
        }
    }

    u8* out_buf = 0;
    u64 uncompressed_size = 0;
    if (ok && found) {
        uncompressed_size = found->uncompressed_size;
        if (found->data_offset > file_size || found->stored_size > file_size - found->data_offset) {
            ok = false;
        } else {
            out_buf = malloc((size_t)(uncompressed_size + 1u));
            if (!out_buf) {
                ok = false;
            } else if (found->compression == YPAK_COMPRESS_NONE) {
                ok = (found->stored_size == uncompressed_size) &&
                     stdio_seek(f, found->data_offset) &&
                     (uncompressed_size == 0 || fread(out_buf, 1, (size_t)uncompressed_size, f) == uncompressed_size);
            } else if (found->compression == YPAK_COMPRESS_LZ4) {
                u8* comp = found->stored_size ? malloc((size_t)found->stored_size) : 0;
                ok = (!found->stored_size || comp != 0) &&
                     stdio_seek(f, found->data_offset) &&
                     (found->stored_size == 0 || fread(comp, 1, (size_t)found->stored_size, f) == found->stored_size) &&
                     ypak_lz4_decompress(comp, found->stored_size, out_buf, uncompressed_size);
                free(comp);
            } else {
                ok = false;
            }
            if (ok && found->crc32 != 0 && ypak_crc32(out_buf, uncompressed_size) != found->crc32) {
                ok = false;
            }
            if (ok) out_buf[uncompressed_size] = 0;
        }
    } else {
        ok = false;
    }

    fclose(f);
    free(entries);
    free(strings);
    if (!ok) {
        free(out_buf);
        return false;
    }
    *out_bytes = out_buf;
    if (out_size) *out_size = uncompressed_size;
    return true;
}
