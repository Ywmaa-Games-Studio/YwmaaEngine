#include "assets/asset_pak_writer.h"

#include "assets/asset_cooked.h"
#include "assets/asset_cooker.h"
#include "assets/asset_memory_analyzer.h"
#include "assets/asset_registry.h"
#include "core/content_hash.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"
#include "platform/platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct PAK_BUILD_ITEM {
    char rel_path[VFS_PATH_MAX];  // Normalized relative path inside archive (no mount prefix).
    char src_path[VFS_PATH_MAX];  // VFS path to read from (res://... or cooked://...), "" for in-memory bytes.
    ASSET_ID id;
    E_ASSET_TYPE type;
    u8* mem_bytes;  // Owned in-memory payload (e.g. synthesized asset_index.bin).
    u64 mem_size;
    b8 is_cooked;
} PAK_BUILD_ITEM;

static b8 ends_with_ci(const char* text, const char* suffix) {
    if (!text || !suffix) return false;
    const u64 tl = strlen(text);
    const u64 sl = strlen(suffix);
    if (tl < sl) return false;
    const char* a = text + tl - sl;
    for (u64 i = 0; i < sl; ++i) {
        char ca = a[i];
        char cb = suffix[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

static b8 is_picture_file(const char* path) {
    return ends_with_ci(path, ".png") || ends_with_ci(path, ".jpg") || ends_with_ci(path, ".webp") || ends_with_ci(path, ".tga") || ends_with_ci(path, ".bmp");
}

static b8 is_raw_model_file(const char* path) {
    return ends_with_ci(path, ".glb") || ends_with_ci(path, ".gltf") || ends_with_ci(path, ".bin") || ends_with_ci(path, ".obj") || ends_with_ci(path, ".mtl");
}

static b8 vfs_rel_from_path(const char* vfs_path, char out_rel[VFS_PATH_MAX]) {
    if (strncmp(vfs_path, "res://", 6) == 0) {
        return snprintf(out_rel, VFS_PATH_MAX, "%s", vfs_path + 6) < VFS_PATH_MAX;
    }
    if (strncmp(vfs_path, "engine://", 9) == 0) {
        return snprintf(out_rel, VFS_PATH_MAX, "%s", vfs_path + 9) < VFS_PATH_MAX;
    }
    if (strncmp(vfs_path, ASSET_COOKED_MOUNT "://", sizeof(ASSET_COOKED_MOUNT "://") - 1) == 0) {
        return snprintf(out_rel, VFS_PATH_MAX, "cooked/%s", vfs_path + sizeof(ASSET_COOKED_MOUNT "://") - 1) < VFS_PATH_MAX;
    }
    return false;
}

static b8 items_has_rel(const PAK_BUILD_ITEM* items, const char* rel_path) {
    const u32 count = (u32)darray_length((void*)items);
    for (u32 i = 0; i < count; ++i) {
        if (strcmp(items[i].rel_path, rel_path) == 0) return true;
    }
    return false;
}

static void items_add_file(PAK_BUILD_ITEM** items, const char* rel_path, const char* src_path, ASSET_ID id, E_ASSET_TYPE type, b8 is_cooked) {
    if (!rel_path[0] || !src_path[0] || items_has_rel(*items, rel_path)) return;
    PAK_BUILD_ITEM item = {.id = id, .type = type, .is_cooked = is_cooked};
    snprintf(item.rel_path, sizeof(item.rel_path), "%s", rel_path);
    snprintf(item.src_path, sizeof(item.src_path), "%s", src_path);
    darray_push(*items, item);
}

static void items_add_vfs(PAK_BUILD_ITEM** items, const char* vfs_path, ASSET_ID id, E_ASSET_TYPE type, b8 is_cooked) {
    char rel[VFS_PATH_MAX];
    if (!vfs_rel_from_path(vfs_path, rel)) return;
    items_add_file(items, rel, vfs_path, id, type, is_cooked);
}

static void items_add_memory(PAK_BUILD_ITEM** items, const char* rel_path, u8* bytes, u64 size) {
    if (!rel_path[0] || !bytes || items_has_rel(*items, rel_path)) {
        yfree(bytes);
        return;
    }
    PAK_BUILD_ITEM item = {.mem_bytes = bytes, .mem_size = size};
    snprintf(item.rel_path, sizeof(item.rel_path), "%s", rel_path);
    darray_push(*items, item);
}

static int compare_build_items(const void* a, const void* b) {
    return strcmp(((const PAK_BUILD_ITEM*)a)->rel_path, ((const PAK_BUILD_ITEM*)b)->rel_path);
}

static int compare_id_entries(const void* a, const void* b) {
    const YPAK_ID_ENTRY* ea = (const YPAK_ID_ENTRY*)a;
    const YPAK_ID_ENTRY* eb = (const YPAK_ID_ENTRY*)b;
    if (ea->id.hi != eb->id.hi) return ea->id.hi < eb->id.hi ? -1 : 1;
    if (ea->id.lo != eb->id.lo) return ea->id.lo < eb->id.lo ? -1 : 1;
    return 0;
}

static u32 string_table_add(char** strings, const char* text) {
    if (!text || !text[0]) return 0;
    const u32 pos = (u32)darray_length(*strings);
    for (const char* c = text;; ++c) {
        darray_push(*strings, *c);
        if (!*c) break;
    }
    return pos;
}

static void bytes_align_16(u8** buf) {
    const u8 zero = 0;
    while (darray_length(*buf) % 16u != 0) darray_push(*buf, zero);
}

static void strip_cooked_timestamps(u8* bytes, u64 size) {
    COOKED_HEADER header;
    if (size < sizeof(header)) return;
    memcpy(&header, bytes, sizeof(header));
    if (header.resource.magic_number != RESOURCE_MAGIC ||
        (header.resource.resource_type != RESOURCE_TYPE_MESH && header.resource.resource_type != RESOURCE_TYPE_IMAGE) ||
        header.resource.version != ASSET_COOKED_VERSION ||
        header.file_size != size) {
        return;
    }
    const u64 max_sources = (size - sizeof(header)) / sizeof(COOKED_SOURCE);
    if (header.source_count > max_sources) return;
    COOKED_SOURCE* sources = (COOKED_SOURCE*)(bytes + sizeof(header));
    for (u32 i = 0; i < header.source_count; ++i) sources[i].modified = 0;
}

static void collect_folder_recursive(const char* vfs_folder, b8 skip_import, PAK_BUILD_ITEM** items, ASSET_REGISTRY* registry, ASSET_ID** extra_tex_ids);

typedef struct FOLDER_WALK_CTX {
    const char* folder;
    b8 skip_import;
    PAK_BUILD_ITEM** items;
    ASSET_REGISTRY* registry;
    ASSET_ID** extra_tex_ids;
} FOLDER_WALK_CTX;

static void id_push_unique(ASSET_ID** list, ASSET_ID id) {
    if (!asset_id_is_valid(id)) return;
    const u32 count = (u32)darray_length(*list);
    for (u32 i = 0; i < count; ++i) {
        if (asset_id_equal((*list)[i], id)) return;
    }
    darray_push(*list, id);
}

static void scan_fnt_textures(const char* fnt_path, ASSET_REGISTRY* registry, ASSET_ID** extra_tex_ids) {
    if (!registry || !extra_tex_ids) return;
    u64 size = 0;
    char* text = filesystem_read_file(fnt_path, &size);
    if (!text) return;
    const char* line = text;
    while (*line) {
        const char* next = strchr(line, '\n');
        const u64 len = next ? (u64)(next - line) : strlen(line);
        if (len > 5 && strncmp(line, "page ", 5) == 0) {
            const char* file_kw = strstr(line, "file=\"");
            if (file_kw && (u64)(file_kw - line) < len) {
                const char* start = file_kw + 6;
                const char* end = strchr(start, '"');
                if (end && end > start && (u64)(end - start) < 256) {
                    char name[256];
                    memcpy(name, start, (u64)(end - start));
                    name[end - start] = 0;
                    char tex_path[VFS_PATH_MAX];
                    snprintf(tex_path, sizeof(tex_path), "res://textures/%s", name);
                    ASSET_INFO info;
                    if (asset_registry_find(registry, tex_path, "", &info)) {
                        id_push_unique(extra_tex_ids, info.id);
                    } else {
                        snprintf(tex_path, sizeof(tex_path), "engine://textures/%s", name);
                        if (asset_registry_find(registry, tex_path, "", &info)) {
                            id_push_unique(extra_tex_ids, info.id);
                        }
                    }
                }
            }
        }
        if (!next) break;
        line = next + 1;
    }
    yfree(text);
}

static b8 folder_walk_cb(const FILESYSTEM_ENTRY* entry, void* user) {
    FOLDER_WALK_CTX* ctx = user;
    if (entry->is_hidden) return true;
    char child[VFS_PATH_MAX];
    const u64 flen = strlen(ctx->folder);
    const char* slash = (flen && ctx->folder[flen - 1] == '/') ? "" : "/";
    if (snprintf(child, sizeof(child), "%s%s%s", ctx->folder, slash, entry->name) >= (i32)sizeof(child)) return true;
    if (entry->is_folder) {
        collect_folder_recursive(child, ctx->skip_import, ctx->items, ctx->registry, ctx->extra_tex_ids);
        return true;
    }
    if (ctx->skip_import && ends_with_ci(entry->name, ".import")) return true;
    if (ends_with_ci(entry->name, ".fnt")) scan_fnt_textures(child, ctx->registry, ctx->extra_tex_ids);
    const ASSET_FILE_TYPE* ft = asset_file_type(child);
    ASSET_INFO info = {0};
    ASSET_ID id = ASSET_ID_NONE;
    if (ctx->registry && asset_registry_find(ctx->registry, child, "", &info)) id = info.id;
    items_add_vfs(ctx->items, child, id, ft ? ft->type : ASSET_TYPE_NONE, false);
    return true;
}

static void collect_folder_recursive(const char* vfs_folder, b8 skip_import, PAK_BUILD_ITEM** items, ASSET_REGISTRY* registry, ASSET_ID** extra_tex_ids) {
    if (!filesystem_exists(vfs_folder)) return;
    FOLDER_WALK_CTX ctx = {.folder = vfs_folder, .skip_import = skip_import, .items = items, .registry = registry, .extra_tex_ids = extra_tex_ids};
    filesystem_visit(vfs_folder, folder_walk_cb, &ctx);
}

static b8 is_yscript_source_file(const char* path) {
    return ends_with_ci(path, ".yscript") || ends_with_ci(path, ".yscript.graph");
}

static void add_asset_files(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, b8 cooked_only, b8 exclude_yscript_sources, PAK_BUILD_ITEM** items) {
    ASSET_INFO info;
    if (!asset_registry_get(registry, id, &info)) return;
    if (info.key[0] && asset_id_is_valid(info.file_id)) {
        if (!asset_registry_get(registry, info.file_id, &info)) return;
    }
    if (exclude_yscript_sources && is_yscript_source_file(info.path)) return;

    if (info.type == ASSET_TYPE_MODEL) {
        char cooked_path[VFS_PATH_MAX];
        asset_cooked_path(info.id, ASSET_TYPE_MODEL, target, cooked_path);
        COOKED_FILE file;
        if (asset_cooked_open(cooked_path, true, &file)) {
            for (u32 i = 0; i < file.header->output_count; ++i) {
                const char* output = asset_cooked_text(&file, file.outputs[i]);
                if (!cooked_only || !is_picture_file(output)) {
                    items_add_vfs(items, output, info.id, ends_with_ci(output, ".y_material") ? ASSET_TYPE_MATERIAL : ASSET_TYPE_TEXTURE, true);
                }
            }
            asset_cooked_close(&file);
            items_add_vfs(items, cooked_path, info.id, ASSET_TYPE_MODEL, true);
        }
        if (!cooked_only) {
            items_add_vfs(items, info.path, info.id, ASSET_TYPE_MODEL, false);
        }
        return;
    }

    if (info.type == ASSET_TYPE_TEXTURE) {
        char cooked_path[VFS_PATH_MAX];
        asset_cooked_path(info.id, ASSET_TYPE_TEXTURE, target, cooked_path);
        COOKED_FILE file;
        if (asset_cooked_open(cooked_path, false, &file)) {
            const u8* dummy = 0;
            const COOKED_TEXTURE* tex = asset_cooked_texture(&file, &dummy);
            const b8 is_shown_by_page = cooked_only && tex && (tex->flags & COOKED_TEXTURE_FILE) && tex->mip_levels == 1;
            asset_cooked_close(&file);
            if (is_shown_by_page) {
                items_add_vfs(items, info.path, info.id, ASSET_TYPE_TEXTURE, false);
            } else {
                items_add_vfs(items, cooked_path, info.id, ASSET_TYPE_TEXTURE, true);
            }
        }
        if (!cooked_only) {
            items_add_vfs(items, info.path, info.id, ASSET_TYPE_TEXTURE, false);
        }
        return;
    }

    if (!cooked_only || (!is_raw_model_file(info.path) && !is_picture_file(info.path))) {
        items_add_vfs(items, info.path, info.id, info.type, false);
    }
}

typedef struct INDEX_FILTER_CTX {
    ASSET_REGISTRY* registry;
    E_ASSET_TARGET target;
    const PAK_BUILD_ITEM* items;
    const ASSET_ID* packed_ids;
} INDEX_FILTER_CTX;

static b8 index_filter_include(const ASSET_INFO* info, void* user) {
    const INDEX_FILTER_CTX* ctx = user;
    const ASSET_ID owner = info->key[0] ? info->file_id : info->id;
    const u32 count = (u32)darray_length((void*)ctx->packed_ids);
    for (u32 i = 0; i < count; ++i) {
        if (asset_id_equal(ctx->packed_ids[i], owner)) return true;
    }
    return false;
}

static b8 index_filter_cooked(const char* cooked_path, void* user) {
    const INDEX_FILTER_CTX* ctx = user;
    if (!cooked_path || !cooked_path[0]) return false;
    char rel[VFS_PATH_MAX];
    if (!vfs_rel_from_path(cooked_path, rel)) return false;
    return items_has_rel(ctx->items, rel);
}

static void index_filter_deps(const ASSET_INFO* info, ASSET_ID** out_deps, void* user) {
    const INDEX_FILTER_CTX* ctx = user;
    if (info->key[0]) return;
    asset_dependencies_collect_direct(ctx->registry, info->id, ctx->target, out_deps);
}

static b8 cook_reachable_pass(ASSET_REGISTRY* registry, ASSET_COOKER* cooker, E_ASSET_TARGET target, const char* const* scene_paths, u32 scene_count, b8 pack_all, const ASSET_ID* baseline_tex, u32 baseline_tex_count) {
    if (!cooker) return true;
    if (pack_all) {
        ASSET_COOK_RESULT res = {0};
        return asset_cook_all(cooker, &res);
    }

    b8 ok = true;
    ASSET_ID* visited = darray_create(ASSET_ID);
    ASSET_ID* direct = darray_create(ASSET_ID);
    ASSET_ID* to_cook_tex = darray_create(ASSET_ID);

    for (u32 i = 0; i < baseline_tex_count; ++i) id_push_unique(&to_cook_tex, baseline_tex[i]);

    for (u32 s = 0; s < scene_count; ++s) {
        ASSET_INFO sinfo;
        if (asset_registry_find(registry, scene_paths[s], "", &sinfo)) id_push_unique(&visited, sinfo.id);
    }

    // Iteratively cook discovered models so generated .y_material texture refs become visible.
    for (u32 idx = 0; idx < darray_length(visited); ++idx) {
        ASSET_INFO info;
        if (!asset_registry_get(registry, visited[idx], &info)) continue;
        if (info.type == ASSET_TYPE_MODEL) {
            ASSET_COOK_RESULT res = {0};
            ok = asset_cook_path(cooker, info.path, &res) && ok;
        } else if (info.type == ASSET_TYPE_TEXTURE) {
            id_push_unique(&to_cook_tex, info.id);
        }
        darray_clear(direct);
        asset_dependencies_collect_direct(registry, info.id, target, &direct);
        const u32 dc = (u32)darray_length(direct);
        for (u32 d = 0; d < dc; ++d) id_push_unique(&visited, direct[d]);
    }

    const u32 tc = (u32)darray_length(to_cook_tex);
    for (u32 i = 0; i < tc; ++i) {
        ASSET_COOK_RESULT res = {0};
        ok = asset_cook(cooker, to_cook_tex[i], &res) && ok;
    }

    darray_destroy(to_cook_tex);
    darray_destroy(direct);
    darray_destroy(visited);
    return ok;
}

static f64 mib(u64 bytes) {
    return (f64)bytes / (1024.0 * 1024.0);
}

b8 asset_pak_write_from_registry(ASSET_REGISTRY* registry, const ASSET_PAK_CONFIG* config, ASSET_PAK_RESULT* out_result) {
    if (out_result) yzero_memory(out_result, sizeof(*out_result));
    if (!registry || !config || !config->output_path || !config->output_path[0]) return false;

    const f64 start_time = platform_get_absolute_time();

    // Determine root scenes.
    const char** owned_scenes = 0;
    const char* const* scene_paths = config->scene_paths;
    u32 scene_count = config->scene_count;
    if (!scene_count) {
        owned_scenes = darray_create(const char*);
        const u32 total = asset_registry_count(registry);
        for (u32 i = 0; i < total; ++i) {
            ASSET_INFO info;
            if (asset_registry_at(registry, i, &info) && !info.key[0] && info.type == ASSET_TYPE_SCENE) {
                darray_push(owned_scenes, info.path);
            }
        }
        scene_paths = owned_scenes;
        scene_count = (u32)darray_length(owned_scenes);
    }

    PAK_BUILD_ITEM* items = darray_create(PAK_BUILD_ITEM);
    ASSET_ID* baseline_ids = darray_create(ASSET_ID);

    if (config->include_engine_baseline) {
        collect_folder_recursive("res://shaders", true, &items, registry, &baseline_ids);
        collect_folder_recursive("res://fonts", true, &items, registry, &baseline_ids);
        collect_folder_recursive("res://languages", true, &items, registry, &baseline_ids);
        static const char* const default_textures[] = {"res://textures/default.png", "res://textures/defaultwhite.jpg"};
        for (u32 i = 0; i < 2; ++i) {
            ASSET_INFO info;
            if (asset_registry_find(registry, default_textures[i], "", &info)) id_push_unique(&baseline_ids, info.id);
        }
        if (vfs_mount_has_folder("engine") && !vfs_mounts_same("res", "engine")) {
            collect_folder_recursive("engine://shaders", true, &items, registry, &baseline_ids);
            collect_folder_recursive("engine://fonts", true, &items, registry, &baseline_ids);
            collect_folder_recursive("engine://languages", true, &items, registry, &baseline_ids);
            static const char* const engine_default_textures[] = {"engine://textures/default.png", "engine://textures/defaultwhite.jpg"};
            for (u32 i = 0; i < 2; ++i) {
                ASSET_INFO info;
                if (asset_registry_find(registry, engine_default_textures[i], "", &info)) id_push_unique(&baseline_ids, info.id);
            }
        }
    }

    if (config->project_file_path && config->project_file_path[0] && filesystem_exists(config->project_file_path)) {
        u64 proj_size = 0;
        u8* proj_bytes = filesystem_read_file(config->project_file_path, &proj_size);
        if (proj_bytes && proj_size) items_add_memory(&items, "project.yproj", proj_bytes, proj_size);
        else yfree(proj_bytes);
    }

    // Cook reachable models & textures for the requested target.
    ASSET_COOKER* cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = registry, .target = config->target});
    const b8 cook_ok = cook_reachable_pass(registry, cooker, config->target, scene_paths, scene_count, config->pack_all_assets, baseline_ids, (u32)darray_length(baseline_ids));
    asset_cooker_destroy(cooker);
    if (!cook_ok) {
        PRINT_WARNING("asset_pak_write: some assets reported cooking errors; continuing pack.");
    }

    // Analyze dependency DAG & build LEVEL_MEMORY_MANIFEST per scene.
    ASSET_LEVEL_ANALYSIS analysis = {0};
    if (!asset_level_analyze(registry, config->target, scene_paths, scene_count, baseline_ids, (u32)darray_length(baseline_ids), &analysis)) {
        darray_destroy(baseline_ids);
        darray_destroy(items);
        if (owned_scenes) darray_destroy(owned_scenes);
        return false;
    }

    // Track packed top-level asset IDs for filtered asset_index.bin.
    ASSET_ID* packed_ids = darray_create(ASSET_ID);
    const u32 baseline_count = (u32)darray_length(baseline_ids);
    for (u32 i = 0; i < baseline_count; ++i) {
        id_push_unique(&packed_ids, baseline_ids[i]);
        add_asset_files(registry, baseline_ids[i], config->target, config->cooked_only, config->exclude_yscript_sources, &items);
    }

    if (config->pack_all_assets) {
        const u32 total = asset_registry_count(registry);
        for (u32 i = 0; i < total; ++i) {
            ASSET_INFO info;
            if (!asset_registry_at(registry, i, &info) || info.key[0]) continue;
            id_push_unique(&packed_ids, info.id);
            add_asset_files(registry, info.id, config->target, config->cooked_only, config->exclude_yscript_sources, &items);
        }
    } else {
        const u32 reach_count = (u32)darray_length(analysis.assets);
        for (u32 i = 0; i < reach_count; ++i) {
            id_push_unique(&packed_ids, analysis.assets[i].id);
            add_asset_files(registry, analysis.assets[i].id, config->target, config->cooked_only, config->exclude_yscript_sources, &items);
        }
    }

    // Also mark any baseline shader/font items that carry an ASSET_ID.
    for (u32 i = 0; i < darray_length(items); ++i) {
        if (asset_id_is_valid(items[i].id)) id_push_unique(&packed_ids, items[i].id);
    }

    // Build trimmed asset_index.bin with augmented dependencies (model -> material -> external texture).
    INDEX_FILTER_CTX filter_ctx = {.registry = registry, .target = config->target, .items = items, .packed_ids = packed_ids};
    u64 index_size = 0;
    u8* index_bytes = asset_registry_index_build(registry, index_filter_include, index_filter_cooked, index_filter_deps, &filter_ctx, &index_size);
    if (!index_bytes) {
        asset_level_analysis_destroy(&analysis);
        darray_destroy(packed_ids);
        darray_destroy(baseline_ids);
        darray_destroy(items);
        if (owned_scenes) darray_destroy(owned_scenes);
        return false;
    }
    items_add_memory(&items, "asset_index.bin", index_bytes, index_size);

    const u32 entry_count = (u32)darray_length(items);
    if (entry_count) qsort(items, entry_count, sizeof(PAK_BUILD_ITEM), compare_build_items);

    // Prepare strings, entries, ID table, and manifest tables.
    char* strings = darray_reserve(char, 4096);
    const char nul = 0;
    darray_push(strings, nul);

    YPAK_ENTRY* entries = yallocate_aligned(sizeof(YPAK_ENTRY) * (entry_count ? entry_count : 1u), 8, MEMORY_TAG_RESOURCE);
    YPAK_ID_ENTRY* id_entries = darray_create(YPAK_ID_ENTRY);
    u8* payloads = darray_reserve(u8, 65536);

    u32 compressed_count = 0;
    u32 stored_count = 0;
    u64 raw_total = 0;
    u64 stored_total = 0;
    b8 ok = true;

    for (u32 i = 0; ok && i < entry_count; ++i) {
        PAK_BUILD_ITEM* item = &items[i];
        u8* raw = 0;
        u64 raw_size = 0;
        if (item->mem_bytes) {
            raw = item->mem_bytes;
            raw_size = item->mem_size;
            item->mem_bytes = 0;
        } else {
            raw = filesystem_read_file(item->src_path, &raw_size);
            if (!raw) {
                PRINT_ERROR("asset_pak_write: failed to read '%s'.", item->src_path);
                ok = false;
                break;
            }
            if (item->is_cooked) strip_cooked_timestamps(raw, raw_size);
        }

        const u32 crc = ypak_crc32(raw, raw_size);
        u32 compression = YPAK_COMPRESS_NONE;
        u8* store_ptr = raw;
        u64 store_size = raw_size;
        u8* comp_buf = 0;

        if (config->compress && raw_size >= 64u) {
            const u64 bound = ypak_lz4_compress_bound(raw_size);
            comp_buf = yallocate_aligned(bound, 16, MEMORY_TAG_RESOURCE);
            u64 comp_size = 0;
            if (comp_buf && ypak_lz4_compress(raw, raw_size, comp_buf, bound, &comp_size) && comp_size < (raw_size * 95u) / 100u) {
                compression = YPAK_COMPRESS_LZ4;
                store_ptr = comp_buf;
                store_size = comp_size;
            }
        }

        bytes_align_16(&payloads);
        const u64 rel_data_offset = (u64)darray_length(payloads);
        if (store_size) {
            const u64 needed = rel_data_offset + store_size;
            if (needed > darray_capacity(payloads)) {
                const u64 new_cap = YMAX(needed, darray_capacity(payloads) * 2u);
                u8* grown = darray_reserve(u8, new_cap);
                memcpy(grown, payloads, rel_data_offset);
                darray_destroy(payloads);
                payloads = grown;
            }
            memcpy(payloads + rel_data_offset, store_ptr, (size_t)store_size);
            darray_length_set(payloads, needed);
        }

        entries[i] = (YPAK_ENTRY){
            .id = item->id,
            .path_offset = string_table_add(&strings, item->rel_path),
            .asset_type = (u32)item->type,
            .data_offset = rel_data_offset,  // Adjusted once header/table size is known.
            .stored_size = store_size,
            .uncompressed_size = raw_size,
            .compression = compression,
            .crc32 = crc,
        };

        if (compression == YPAK_COMPRESS_LZ4) ++compressed_count;
        else ++stored_count;
        raw_total += raw_size;
        stored_total += store_size;

        yfree(comp_buf);
        yfree(raw);
    }

    // Build sorted ID lookup table (preferring cooked entry as primary).
    for (u32 i = 0; ok && i < entry_count; ++i) {
        if (!asset_id_is_valid(entries[i].id)) continue;
        const b8 is_cooked = items[i].is_cooked;
        i32 existing = -1;
        for (u32 k = 0; k < darray_length(id_entries); ++k) {
            if (asset_id_equal(id_entries[k].id, entries[i].id)) {
                existing = (i32)k;
                break;
            }
        }
        if (existing < 0) {
            const YPAK_ID_ENTRY ide = {.id = entries[i].id, .entry_index = i, .source_entry_index = YPAK_NONE_INDEX};
            darray_push(id_entries, ide);
        } else {
            YPAK_ID_ENTRY* ide = &id_entries[existing];
            if (is_cooked && !items[ide->entry_index].is_cooked) {
                ide->source_entry_index = ide->entry_index;
                ide->entry_index = i;
            } else if (!is_cooked && ide->source_entry_index == YPAK_NONE_INDEX) {
                ide->source_entry_index = i;
            }
        }
    }
    const u32 id_entry_count = (u32)darray_length(id_entries);
    if (id_entry_count) qsort(id_entries, id_entry_count, sizeof(YPAK_ID_ENTRY), compare_id_entries);

    // Build manifest records & classified asset entries.
    const u32 manifest_count = (u32)darray_length(analysis.manifests);
    YPAK_MANIFEST_RECORD* m_records = manifest_count ? yallocate_aligned(sizeof(YPAK_MANIFEST_RECORD) * manifest_count, 8, MEMORY_TAG_RESOURCE) : 0;
    YPAK_MANIFEST_ASSET* m_assets = darray_create(YPAK_MANIFEST_ASSET);
    for (u32 s = 0; s < manifest_count; ++s) {
        const LEVEL_MEMORY_MANIFEST* m = &analysis.manifests[s];
        const u32 first_asset = (u32)darray_length(m_assets);
        const u32 src_first = analysis.per_scene_first[s];
        const u32 src_count = analysis.per_scene_count[s];
        for (u32 i = 0; i < src_count; ++i) {
            const ASSET_ID aid = analysis.per_scene_asset_ids[src_first + i];
            E_ASSET_LIFETIME_TIER tier = ASSET_LIFETIME_LEVEL_EXCLUSIVE;
            E_ASSET_TYPE atype = ASSET_TYPE_NONE;
            for (u32 c = 0; c < darray_length(analysis.assets); ++c) {
                if (asset_id_equal(analysis.assets[c].id, aid)) {
                    tier = analysis.assets[c].tier;
                    atype = analysis.assets[c].type;
                    break;
                }
            }
            const YPAK_MANIFEST_ASSET ma = {.id = aid, .lifetime_tier = (u32)tier, .asset_type = (u32)atype};
            darray_push(m_assets, ma);
        }
        m_records[s] = (YPAK_MANIFEST_RECORD){
            .version = m->version,
            .target = m->target,
            .scene_id = m->scene_id,
            .scene_path_offset = string_table_add(&strings, m->scene_path),
            .first_asset = first_asset,
            .asset_count = src_count,
            .level_cpu_bytes = m->level_cpu_bytes,
            .shared_cpu_bytes = m->shared_cpu_bytes,
            .level_scratch_peak_bytes = m->level_scratch_peak_bytes,
            .scene_ecs_bytes = m->scene_ecs_bytes,
            .gpu_vertex_bytes = m->gpu_vertex_bytes,
            .gpu_index_bytes = m->gpu_index_bytes,
            .gpu_skinning_bytes = m->gpu_skinning_bytes,
            .gpu_texture_bytes = m->gpu_texture_bytes,
            .level_vram_bytes = m->level_vram_bytes,
            .unique_asset_count = m->unique_asset_count,
            .exclusive_asset_count = m->exclusive_asset_count,
            .shared_asset_count = m->shared_asset_count,
            .entity_count = m->entity_count,
            .instance_count = m->instance_count,
            .mesh_count = m->mesh_count,
            .geometry_count = m->geometry_count,
            .material_count = m->material_count,
            .texture_count = m->texture_count,
            .skeleton_count = m->skeleton_count,
            .bone_count = m->bone_count,
            .light_count = m->light_count,
        };
    }

    const u32 manifest_asset_count = (u32)darray_length(m_assets);
    const u64 strings_size = (u64)darray_length(strings);
    const u64 entries_size = sizeof(YPAK_ENTRY) * (u64)entry_count;
    const u64 id_table_size = sizeof(YPAK_ID_ENTRY) * (u64)id_entry_count;
    const u64 manifests_size = sizeof(YPAK_MANIFEST_RECORD) * (u64)manifest_count;
    const u64 manifest_assets_size = sizeof(YPAK_MANIFEST_ASSET) * (u64)manifest_asset_count;

    u64 offset = sizeof(YPAK_HEADER);
    const u64 entries_offset = offset; offset += entries_size;
    const u64 id_table_offset = offset; offset += id_table_size;
    const u64 manifests_offset = offset; offset += manifests_size;
    const u64 manifest_assets_offset = offset; offset += manifest_assets_size;
    const u64 strings_offset = offset; offset += strings_size;
    const u64 data_base = (offset + 15ULL) & ~15ULL;
    const u64 payloads_size = (u64)darray_length(payloads);
    const u64 total_file_size = data_base + payloads_size;

    for (u32 i = 0; i < entry_count; ++i) entries[i].data_offset += data_base;

    if (ok) {
        CONTENT_HASH hash = content_hash_start();
        if (entry_count) hash = content_hash_add(hash, entries, entries_size);
        if (payloads_size) hash = content_hash_add(hash, payloads, payloads_size);

        YPAK_HEADER header = {
            .magic = YPAK_MAGIC,
            .version = YPAK_VERSION,
            .target = (u32)config->target,
            .flags = config->cooked_only ? YPAK_FLAG_COOKED_ONLY : 0u,
            .entry_count = entry_count,
            .id_entry_count = id_entry_count,
            .manifest_count = manifest_count,
            .manifest_asset_count = manifest_asset_count,
            .entries_offset = entries_offset,
            .id_table_offset = id_table_offset,
            .manifests_offset = manifests_offset,
            .manifest_assets_offset = manifest_assets_offset,
            .strings_offset = strings_offset,
            .strings_size = strings_size,
            .total_file_size = total_file_size,
            .content_hash = hash,
        };

        u8* out_buf = yallocate_aligned(total_file_size, 16, MEMORY_TAG_RESOURCE);
        if (!out_buf) {
            ok = false;
        } else {
            yzero_memory(out_buf, total_file_size);
            memcpy(out_buf, &header, sizeof(header));
            if (entries_size) memcpy(out_buf + entries_offset, entries, entries_size);
            if (id_table_size) memcpy(out_buf + id_table_offset, id_entries, id_table_size);
            if (manifests_size) memcpy(out_buf + manifests_offset, m_records, manifests_size);
            if (manifest_assets_size) memcpy(out_buf + manifest_assets_offset, m_assets, manifest_assets_size);
            if (strings_size) memcpy(out_buf + strings_offset, strings, strings_size);
            if (payloads_size) memcpy(out_buf + data_base, payloads, payloads_size);

            filesystem_create_parent_folders(config->output_path);
            ok = filesystem_write_file(config->output_path, out_buf, total_file_size);
            yfree(out_buf);
        }
    }

    if (ok) {
        const f64 ratio = raw_total ? (100.0 * (f64)stored_total / (f64)raw_total) : 100.0;
        PRINT_INFO("Packed '%s' (%s): %u entries (%u lz4, %u stored), %.2f MiB -> %.2f MiB (%.1f%%), file %.2f MiB (%.2f s).",
                   config->output_path, asset_target_name(config->target), entry_count, compressed_count, stored_count,
                   mib(raw_total), mib(stored_total), ratio, mib(total_file_size), platform_get_absolute_time() - start_time);
        for (u32 s = 0; s < manifest_count; ++s) {
            const LEVEL_MEMORY_MANIFEST* m = &analysis.manifests[s];
            PRINT_INFO("  Manifest '%s': arena=%.2f MiB (ecs=%.2f MiB), vram=%.2f MiB (tex=%.2f, vb=%.2f, ib=%.2f), assets=%u (excl=%u, shared=%u), geoms=%u, lights=%u.",
                       m->scene_path, mib(m->level_cpu_bytes), mib(m->scene_ecs_bytes), mib(m->level_vram_bytes),
                       mib(m->gpu_texture_bytes), mib(m->gpu_vertex_bytes), mib(m->gpu_index_bytes),
                       m->unique_asset_count, m->exclusive_asset_count, m->shared_asset_count, m->geometry_count, m->light_count);
        }
        if (out_result) {
            *out_result = (ASSET_PAK_RESULT){
                .entry_count = entry_count,
                .scene_count = manifest_count,
                .compressed_count = compressed_count,
                .stored_count = stored_count,
                .raw_bytes = raw_total,
                .stored_bytes = stored_total,
                .total_file_size = total_file_size,
            };
        }
    }

    for (u32 i = 0; i < darray_length(items); ++i) yfree(items[i].mem_bytes);
    darray_destroy(items);
    darray_destroy(baseline_ids);
    darray_destroy(packed_ids);
    darray_destroy(strings);
    darray_destroy(payloads);
    darray_destroy(id_entries);
    darray_destroy(m_assets);
    yfree(m_records);
    yfree(entries);
    asset_level_analysis_destroy(&analysis);
    if (owned_scenes) darray_destroy(owned_scenes);
    return ok;
}

b8 asset_pak_write(const ASSET_PAK_CONFIG* config, ASSET_PAK_RESULT* out_result) {
    if (!config || !config->assets_folder || !config->cooked_folder || !config->output_path) return false;
    if (!vfs_mount("res", config->assets_folder, false) || !vfs_mount(ASSET_COOKED_MOUNT, config->cooked_folder, false)) return false;
    if (config->engine_assets_folder && config->engine_assets_folder[0] && filesystem_exists(config->engine_assets_folder)) {
        vfs_mount("engine", config->engine_assets_folder, true);
    }

    ASSET_REGISTRY* registry = asset_registry_create();
    asset_registry_target_set(registry, config->target);
    ASSET_SCAN_RESULT scan = {0};
    b8 ok = asset_registry_scan(registry, false, &scan);
    if (ok) ok = asset_pak_write_from_registry(registry, config, out_result);
    asset_registry_destroy(registry);
    return ok;
}
