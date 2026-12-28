#include "assets/asset_memory_analyzer.h"

#include "assets/asset_import.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "scene/builtin_components.h"

#include <stdio.h>
#include <string.h>

static b8 id_list_has(const ASSET_ID* list, ASSET_ID id) {
    const u32 count = list ? (u32)darray_length((void*)list) : 0;
    for (u32 i = 0; i < count; ++i) {
        if (asset_id_equal(list[i], id)) return true;
    }
    return false;
}

static void id_list_add_unique(ASSET_ID** list, ASSET_ID id) {
    if (!asset_id_is_valid(id) || asset_id_equal(id, SCENE_BOX_MESH)) return;
    if (!id_list_has(*list, id)) darray_push(*list, id);
}

static b8 ends_with(const char* text, const char* suffix) {
    if (!text || !suffix) return false;
    const u64 tl = strlen(text);
    const u64 sl = strlen(suffix);
    return tl >= sl && strcmp(text + tl - sl, suffix) == 0;
}

// Resolves a material texture/shader reference string (path, asset://, cooked://, or bare name) into a top-level file ASSET_ID.
static ASSET_ID resolve_material_ref(ASSET_REGISTRY* registry, const char* ref, b8 is_shader) {
    if (!registry || !ref || !ref[0]) return ASSET_ID_NONE;
    ASSET_INFO info;
    if (strncmp(ref, "cooked://", 9) == 0) {
        // Embedded model texture/material: already included in the model's footprint and cooked outputs.
        return ASSET_ID_NONE;
    }
    if (strncmp(ref, "asset://", 8) == 0) {
        ASSET_ID id;
        if (asset_id_from_string(ref + 8, &id) && asset_registry_get(registry, id, &info)) {
            return info.key[0] ? info.file_id : info.id;
        }
        return ASSET_ID_NONE;
    }
    if (vfs_path_is(ref)) {
        if (asset_registry_find(registry, ref, "", &info)) return info.id;
        return ASSET_ID_NONE;
    }
    char path[VFS_PATH_MAX];
    if (is_shader) {
        snprintf(path, sizeof(path), "res://shaders/%s%s", ref, ends_with(ref, ".shadercfg") ? "" : ".shadercfg");
        if (asset_registry_find(registry, path, "", &info)) return info.id;
        snprintf(path, sizeof(path), "engine://shaders/%s%s", ref, ends_with(ref, ".shadercfg") ? "" : ".shadercfg");
        if (asset_registry_find(registry, path, "", &info)) return info.id;
        return ASSET_ID_NONE;
    }
    static const char* const tex_exts[] = {".tga", ".png", ".jpg", ".bmp"};
    for (u32 i = 0; i < 4; ++i) {
        snprintf(path, sizeof(path), "res://textures/%s%s", ref, ends_with(ref, tex_exts[i]) ? "" : tex_exts[i]);
        if (asset_registry_find(registry, path, "", &info)) return info.id;
    }
    for (u32 i = 0; i < 4; ++i) {
        snprintf(path, sizeof(path), "engine://textures/%s%s", ref, ends_with(ref, tex_exts[i]) ? "" : tex_exts[i]);
        if (asset_registry_find(registry, path, "", &info)) return info.id;
    }
    return ASSET_ID_NONE;
}

static void collect_material_ytext_deps(ASSET_REGISTRY* registry, YTEXT* text, ASSET_ID** out_ids) {
    if (!text) return;
    const YTEXT_SECTION* ext = ytext_section(text, "ext_resource");
    for (u32 i = 0; ext && i < ext->values.count; ++i) {
        const YTEXT_VALUE* v = &ext->values.entries[i].value;
        if (v->type != YTEXT_TYPE_TABLE || !v->table) continue;
        ASSET_ID dep = ytext_get_id(v->table, "id");
        if (!asset_id_is_valid(dep)) {
            const char* p = ytext_get_string(v->table, "path", "");
            ASSET_INFO found;
            if (p[0] && asset_registry_find(registry, p, "", &found)) dep = found.id;
        }
        ASSET_INFO info;
        if (asset_id_is_valid(dep) && asset_registry_get(registry, dep, &info)) {
            id_list_add_unique(out_ids, info.key[0] ? info.file_id : info.id);
        }
    }
    static const char* const map_keys[] = {"albedo_map", "metallic_roughness_map", "normal_map", "occlusion_map", "emissive_map"};
    const YTEXT_TABLE* root = ytext_root(text);
    for (u32 i = 0; i < 5; ++i) {
        const char* val = ytext_get_string(root, map_keys[i], "");
        if (val[0]) id_list_add_unique(out_ids, resolve_material_ref(registry, val, false));
    }
    const char* shader = ytext_get_string(root, "shader", "");
    if (shader[0]) id_list_add_unique(out_ids, resolve_material_ref(registry, shader, true));
}

static b8 ytext_has_box_mesh(YTEXT* text) {
    if (!text) return false;
    for (const YTEXT_SECTION* sec = ytext_sections(text); sec; sec = sec->next) {
        if (strcmp(sec->name, "entity") != 0) continue;
        const YTEXT_VALUE* mi = ytext_get(&sec->values, "MeshInstance");
        if (!mi || mi->type != YTEXT_TYPE_TABLE || !mi->table) continue;
        const YTEXT_VALUE* mesh = ytext_get(mi->table, "mesh");
        YTEXT_ASSET asset = {0};
        if (mesh && ytext_value_asset(text, mesh, &asset) && asset_id_equal(asset.id, SCENE_BOX_MESH)) return true;
    }
    return false;
}

b8 asset_dependencies_collect_direct(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, ASSET_ID** out_ids) {
    if (!registry || !out_ids || !*out_ids || !asset_id_is_valid(id)) return false;
    ASSET_INFO info;
    if (!asset_registry_get(registry, id, &info)) return false;
    if (info.key[0] && asset_id_is_valid(info.file_id)) {
        if (!asset_registry_get(registry, info.file_id, &info)) return false;
    }

    // 1. Direct [ext_resource] dependencies recorded by asset_registry.
    for (u32 i = 0; i < info.dependency_count; ++i) {
        const ASSET_ID dep = info.dependencies[i];
        if (asset_id_equal(dep, SCENE_BOX_MESH)) continue;
        ASSET_INFO dep_info;
        if (asset_registry_get(registry, dep, &dep_info)) {
            id_list_add_unique(out_ids, dep_info.key[0] ? dep_info.file_id : dep_info.id);
        }
    }

    // 2. Model: inspect cooked outputs for generated .y_material texture/shader references & .import overrides.
    if (info.type == ASSET_TYPE_MODEL) {
        char cooked_path[VFS_PATH_MAX];
        asset_cooked_path(info.id, ASSET_TYPE_MODEL, target, cooked_path);
        COOKED_FILE cooked;
        if (asset_cooked_open(cooked_path, true, &cooked)) {
            for (u32 i = 0; i < cooked.header->output_count; ++i) {
                const char* output = asset_cooked_text(&cooked, cooked.outputs[i]);
                if (!ends_with(output, ".y_material")) continue;
                YTEXT* mat = ytext_load(output, false);
                if (mat) {
                    collect_material_ytext_deps(registry, mat, out_ids);
                    ytext_destroy(mat);
                }
            }
            asset_cooked_close(&cooked);
        }
        char import_path[VFS_PATH_MAX];
        if (asset_import_path(info.path, import_path) && filesystem_exists(import_path)) {
            YTEXT* imp = ytext_load(import_path, false);
            const YTEXT_SECTION* ov = imp ? ytext_section(imp, "sub_asset_overrides") : 0;
            for (u32 i = 0; ov && i < ov->values.count; ++i) {
                const YTEXT_ENTRY* e = &ov->values.entries[i];
                if (!ends_with(e->key, ".material")) continue;
                if (e->value.type == YTEXT_TYPE_STRING && e->value.string[0]) {
                    id_list_add_unique(out_ids, resolve_material_ref(registry, e->value.string, false));
                    ASSET_INFO mat_info;
                    if (asset_registry_find(registry, e->value.string, "", &mat_info)) id_list_add_unique(out_ids, mat_info.id);
                } else if (e->value.type == YTEXT_TYPE_REFERENCE) {
                    YTEXT_ASSET asset = {0};
                    if (ytext_value_asset(imp, &e->value, &asset) && asset_id_is_valid(asset.id)) {
                        ASSET_INFO dep_info;
                        if (asset_registry_get(registry, asset.id, &dep_info)) {
                            id_list_add_unique(out_ids, dep_info.key[0] ? dep_info.file_id : dep_info.id);
                        }
                    }
                }
            }
            ytext_destroy(imp);
        }
    }

    // 3. Material: also catch bare string texture/shader keys.
    if (info.type == ASSET_TYPE_MATERIAL && info.path[0] && filesystem_exists(info.path)) {
        YTEXT* mat = ytext_load(info.path, false);
        if (mat) {
            collect_material_ytext_deps(registry, mat, out_ids);
            ytext_destroy(mat);
        }
    }

    // 4. Scene: include cobblestone material if SCENE_BOX_MESH is referenced.
    if (info.type == ASSET_TYPE_SCENE && info.path[0] && filesystem_exists(info.path)) {
        YTEXT* scene = ytext_load(info.path, false);
        if (scene) {
            if (ytext_has_box_mesh(scene)) {
                ASSET_INFO cobble;
                if (asset_registry_find(registry, "res://materials/cobblestone.y_material", "", &cobble) ||
                    asset_registry_find(registry, "engine://materials/cobblestone.y_material", "", &cobble)) {
                    id_list_add_unique(out_ids, cobble.id);
                }
            }
            ytext_destroy(scene);
        }
    }

    return true;
}

// ---- Recursive Scene Stats & Graph Walk ----

typedef struct SCENE_STATS {
    u64 scene_file_bytes;
    u32 entity_count;
    u32 instance_count;
    u32 light_count;
} SCENE_STATS;

static ASSET_ID ext_ref_id(ASSET_REGISTRY* registry, YTEXT* text, const YTEXT_VALUE* val) {
    if (!val) return ASSET_ID_NONE;
    if (val->type == YTEXT_TYPE_REFERENCE) {
        YTEXT_ASSET asset = {0};
        if (!ytext_value_asset(text, val, &asset)) return ASSET_ID_NONE;
        if (asset_id_is_valid(asset.id)) return asset.id;
        if (asset.path && asset.path[0]) {
            ASSET_INFO found;
            if (asset_registry_find(registry, asset.path, "", &found)) return found.id;
        }
        return ASSET_ID_NONE;
    }
    if (val->type == YTEXT_TYPE_STRING && val->string[0]) {
        const YTEXT_SECTION* ext = ytext_section(text, "ext_resource");
        if (ext) {
            const YTEXT_VALUE* entry = ytext_get(&ext->values, val->string);
            if (entry && entry->type == YTEXT_TYPE_TABLE && entry->table) {
                return ytext_get_id(entry->table, "id");
            }
        }
        ASSET_INFO found;
        if (asset_registry_find(registry, val->string, "", &found)) return found.id;
    }
    return ASSET_ID_NONE;
}

static void scene_stats_walk(ASSET_REGISTRY* registry, const char* scene_path, ASSET_ID** visited_scenes, SCENE_STATS* stats) {
    ASSET_INFO info;
    if (!asset_registry_find(registry, scene_path, "", &info)) return;
    if (id_list_has(*visited_scenes, info.id)) return;
    darray_push(*visited_scenes, info.id);

    u64 file_size = 0;
    char* text_bytes = filesystem_read_file(scene_path, &file_size);
    if (!text_bytes) return;
    stats->scene_file_bytes += file_size;
    YTEXT* text = ytext_parse(text_bytes, file_size, scene_path, false);
    yfree(text_bytes);
    if (!text) return;

    for (const YTEXT_SECTION* sec = ytext_sections(text); sec; sec = sec->next) {
        if (strcmp(sec->name, "entity") != 0) continue;
        // Skip pure override entries ("id" containing '/').
        const char* eid = ytext_get_string(&sec->attributes, "id", "");
        if (strchr(eid, '/') != 0) continue;
        ++stats->entity_count;

        if (ytext_get(&sec->values, "MeshInstance")) ++stats->instance_count;
        if (ytext_get(&sec->values, "PointLight")) ++stats->light_count;

        const YTEXT_VALUE* inst = ytext_get(&sec->attributes, "instance");
        if (inst) {
            const ASSET_ID sub_id = ext_ref_id(registry, text, inst);
            ASSET_INFO sub_info;
            if (asset_id_is_valid(sub_id) && asset_registry_get(registry, sub_id, &sub_info) && sub_info.type == ASSET_TYPE_SCENE) {
                scene_stats_walk(registry, sub_info.path, visited_scenes, stats);
            }
        }
    }
    ytext_destroy(text);
}

static u64 align_up_u64(u64 value, u64 alignment) {
    const u64 rem = value % alignment;
    return rem ? value + (alignment - rem) : value;
}

static ASSET_CLASSIFIED_ENTRY* classified_find(ASSET_CLASSIFIED_ENTRY* list, ASSET_ID id) {
    const u32 count = (u32)darray_length(list);
    for (u32 i = 0; i < count; ++i) {
        if (asset_id_equal(list[i].id, id)) return &list[i];
    }
    return 0;
}

static b8 asset_footprint_for_exact(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, ASSET_MEMORY_FOOTPRINT* out_fp) {
    *out_fp = (ASSET_MEMORY_FOOTPRINT){0};
    ASSET_INFO info;
    if (!asset_registry_get(registry, id, &info)) return false;
    if (info.type == ASSET_TYPE_MATERIAL) {
        out_fp->material_count = 1;
        return true;
    }
    if (info.type == ASSET_TYPE_MODEL || info.type == ASSET_TYPE_TEXTURE) {
        char cooked_path[VFS_PATH_MAX];
        asset_cooked_path(info.id, info.type, target, cooked_path);
        COOKED_FILE file;
        if (asset_cooked_open(cooked_path, true, &file)) {
            *out_fp = file.header->footprint;
            asset_cooked_close(&file);
            return true;
        }
        return asset_registry_footprint_for(registry, id, target, out_fp);
    }
    return false;
}

b8 asset_level_analyze(
    ASSET_REGISTRY* registry,
    E_ASSET_TARGET target,
    const char* const* scene_paths,
    u32 scene_count,
    const ASSET_ID* baseline_ids,
    u32 baseline_count,
    ASSET_LEVEL_ANALYSIS* out_analysis) {
    if (!registry || !out_analysis) return false;
    yzero_memory(out_analysis, sizeof(*out_analysis));
    out_analysis->manifests = darray_create(LEVEL_MEMORY_MANIFEST);
    out_analysis->assets = darray_create(ASSET_CLASSIFIED_ENTRY);
    out_analysis->per_scene_asset_ids = darray_create(ASSET_ID);
    out_analysis->per_scene_first = darray_create(u32);
    out_analysis->per_scene_count = darray_create(u32);

    // Seed baseline assets as persistent.
    for (u32 i = 0; i < baseline_count; ++i) {
        ASSET_INFO info;
        if (!asset_id_is_valid(baseline_ids[i]) || !asset_registry_get(registry, baseline_ids[i], &info)) continue;
        if (!classified_find(out_analysis->assets, info.id)) {
            const ASSET_CLASSIFIED_ENTRY entry = {.id = info.id, .type = info.type, .tier = ASSET_LIFETIME_PERSISTENT, .scene_ref_count = 0};
            darray_push(out_analysis->assets, entry);
        }
    }

    // Pass 1: BFS reachable asset closure per scene & accumulate scene_ref_count.
    for (u32 s = 0; s < scene_count; ++s) {
        const char* scene_path = scene_paths[s];
        ASSET_INFO scene_info = {0};
        if (!asset_registry_find(registry, scene_path, "", &scene_info)) {
            PRINT_ERROR("asset_level_analyze: scene '%s' not found in registry.", scene_path);
            asset_level_analysis_destroy(out_analysis);
            return false;
        }
        ASSET_ID* queue = darray_create(ASSET_ID);
        ASSET_ID* direct = darray_create(ASSET_ID);
        id_list_add_unique(&queue, scene_info.id);

        for (u32 q = 0; q < darray_length(queue); ++q) {
            darray_clear(direct);
            asset_dependencies_collect_direct(registry, queue[q], target, &direct);
            const u32 dc = (u32)darray_length(direct);
            for (u32 d = 0; d < dc; ++d) id_list_add_unique(&queue, direct[d]);
        }

        const u32 first = (u32)darray_length(out_analysis->per_scene_asset_ids);
        const u32 reach_count = (u32)darray_length(queue);
        for (u32 i = 0; i < reach_count; ++i) {
            ASSET_INFO ainfo;
            if (!asset_registry_get(registry, queue[i], &ainfo)) continue;
            darray_push(out_analysis->per_scene_asset_ids, ainfo.id);
            ASSET_CLASSIFIED_ENTRY* cls = classified_find(out_analysis->assets, ainfo.id);
            if (cls) {
                ++cls->scene_ref_count;
            } else {
                const ASSET_CLASSIFIED_ENTRY entry = {.id = ainfo.id, .type = ainfo.type, .tier = ASSET_LIFETIME_LEVEL_EXCLUSIVE, .scene_ref_count = 1};
                darray_push(out_analysis->assets, entry);
            }
        }
        darray_push(out_analysis->per_scene_first, first);
        darray_push(out_analysis->per_scene_count, reach_count);
        darray_destroy(direct);
        darray_destroy(queue);
    }

    // Pass 2: Classify lifetime tiers across all analyzed scenes.
    const u32 total_assets = (u32)darray_length(out_analysis->assets);
    for (u32 i = 0; i < total_assets; ++i) {
        ASSET_CLASSIFIED_ENTRY* e = &out_analysis->assets[i];
        if (e->tier == ASSET_LIFETIME_PERSISTENT) continue;
        e->tier = (e->scene_ref_count >= 2u) ? ASSET_LIFETIME_SHARED : ASSET_LIFETIME_LEVEL_EXCLUSIVE;
    }

    // Pass 3: Build LEVEL_MEMORY_MANIFEST per scene.
    for (u32 s = 0; s < scene_count; ++s) {
        const char* scene_path = scene_paths[s];
        ASSET_INFO scene_info = {0};
        asset_registry_find(registry, scene_path, "", &scene_info);

        LEVEL_MEMORY_MANIFEST m;
        yzero_memory(&m, sizeof(m));
        m.version = LEVEL_MEMORY_MANIFEST_VERSION;
        m.target = (u32)target;
        m.scene_id = scene_info.id;
        snprintf(m.scene_path, sizeof(m.scene_path), "%s", scene_path);

        ASSET_ID* visited_scenes = darray_create(ASSET_ID);
        SCENE_STATS stats = {0};
        scene_stats_walk(registry, scene_path, &visited_scenes, &stats);
        darray_destroy(visited_scenes);

        m.entity_count = stats.entity_count;
        m.instance_count = stats.instance_count;
        m.light_count = stats.light_count;

        const u32 first = out_analysis->per_scene_first[s];
        const u32 count = out_analysis->per_scene_count[s];
        ASSET_MEMORY_FOOTPRINT total_fp = {0};
        u64 exclusive_cpu = 0;
        u64 shared_cpu = 0;

        for (u32 i = 0; i < count; ++i) {
            const ASSET_ID id = out_analysis->per_scene_asset_ids[first + i];
            const ASSET_CLASSIFIED_ENTRY* cls = classified_find(out_analysis->assets, id);
            if (!cls) continue;
            ++m.unique_asset_count;
            if (cls->tier == ASSET_LIFETIME_SHARED) ++m.shared_asset_count;
            else if (cls->tier == ASSET_LIFETIME_LEVEL_EXCLUSIVE) ++m.exclusive_asset_count;
            if (cls->type == ASSET_TYPE_MODEL) ++m.mesh_count;

            ASSET_MEMORY_FOOTPRINT fp;
            if (asset_footprint_for_exact(registry, id, target, &fp)) {
                asset_footprint_add(&total_fp, &fp);
                if (cls->tier == ASSET_LIFETIME_SHARED) shared_cpu += fp.cpu_persistent_bytes;
                else if (cls->tier == ASSET_LIFETIME_LEVEL_EXCLUSIVE) exclusive_cpu += fp.cpu_persistent_bytes;
            }
        }

        // Conservative single-block LINEAR_ALLOCATOR size for SCENE_TREE + YWORLD + SCENE_SOURCES.
        const u64 base_ecs = KIBIBYTES(256);
        const u64 entity_bytes = (u64)m.entity_count * 512ULL;
        const u64 est_archetypes = (u64)YMAX(8u, YMIN(m.entity_count + 4u, 64u));
        const u64 archetype_bytes = est_archetypes * 18432ULL;
        const u64 sources_bytes = stats.scene_file_bytes * 6ULL + KIBIBYTES(64);
        m.scene_ecs_bytes = base_ecs + entity_bytes + archetype_bytes + sources_bytes;

        const u64 raw_level_cpu = m.scene_ecs_bytes + exclusive_cpu;
        m.level_cpu_bytes = align_up_u64(raw_level_cpu + raw_level_cpu / 4u, KIBIBYTES(64));
        m.shared_cpu_bytes = shared_cpu;
        m.level_scratch_peak_bytes = total_fp.cpu_load_scratch_bytes;

        m.gpu_vertex_bytes = total_fp.gpu_vertex_bytes;
        m.gpu_index_bytes = total_fp.gpu_index_bytes;
        m.gpu_skinning_bytes = total_fp.gpu_skinning_bytes;
        m.gpu_texture_bytes = total_fp.gpu_texture_bytes;
        m.level_vram_bytes = m.gpu_vertex_bytes + m.gpu_index_bytes + m.gpu_skinning_bytes + m.gpu_texture_bytes;

        m.geometry_count = total_fp.geometry_count;
        m.material_count = total_fp.material_count;
        m.texture_count = total_fp.texture_count;
        m.skeleton_count = total_fp.skeleton_count;
        m.bone_count = total_fp.bone_count;

        darray_push(out_analysis->manifests, m);
    }

    return true;
}

void asset_level_analysis_destroy(ASSET_LEVEL_ANALYSIS* analysis) {
    if (!analysis) return;
    if (analysis->manifests) darray_destroy(analysis->manifests);
    if (analysis->assets) darray_destroy(analysis->assets);
    if (analysis->per_scene_asset_ids) darray_destroy(analysis->per_scene_asset_ids);
    if (analysis->per_scene_first) darray_destroy(analysis->per_scene_first);
    if (analysis->per_scene_count) darray_destroy(analysis->per_scene_count);
    yzero_memory(analysis, sizeof(*analysis));
}

b8 asset_level_preflight_check(
    const LEVEL_MEMORY_MANIFEST* manifest,
    const LEVEL_MEMORY_BUDGETS* budgets,
    LEVEL_PREFLIGHT_RESULT* out_result) {
    LEVEL_PREFLIGHT_RESULT res = {.ok = true, .cpu_ok = true, .vram_ok = true, .slots_ok = true};
    if (!manifest || !budgets) {
        if (out_result) *out_result = res;
        return true;
    }

    const u32 max_geoms = budgets->max_geometries ? budgets->max_geometries : LEVEL_MAX_GEOMETRIES_DEFAULT;
    const u32 max_lights = budgets->max_lights ? budgets->max_lights : LEVEL_MAX_LIGHTS_DEFAULT;

    if (budgets->scene_cpu_budget_bytes && manifest->level_cpu_bytes > budgets->scene_cpu_budget_bytes) {
        res.cpu_ok = false;
        snprintf(res.message, sizeof(res.message), "Level CPU arena %llu B exceeds budget %llu B",
                 (unsigned long long)manifest->level_cpu_bytes, (unsigned long long)budgets->scene_cpu_budget_bytes);
    } else if (budgets->scratch_budget_bytes && manifest->level_scratch_peak_bytes > budgets->scratch_budget_bytes) {
        res.cpu_ok = false;
        snprintf(res.message, sizeof(res.message), "Level scratch peak %llu B exceeds budget %llu B",
                 (unsigned long long)manifest->level_scratch_peak_bytes, (unsigned long long)budgets->scratch_budget_bytes);
    }
    if (budgets->has_vram_budget && manifest->level_vram_bytes > budgets->vram_available_bytes) {
        res.vram_ok = false;
        if (!res.message[0]) {
            snprintf(res.message, sizeof(res.message), "Level VRAM %llu B exceeds available %llu B",
                     (unsigned long long)manifest->level_vram_bytes, (unsigned long long)budgets->vram_available_bytes);
        }
    }
    if (manifest->geometry_count > max_geoms || manifest->light_count > max_lights) {
        res.slots_ok = false;
        if (!res.message[0]) {
            snprintf(res.message, sizeof(res.message), "Level slots exceed caps (geoms %u/%u, lights %u/%u)",
                     manifest->geometry_count, max_geoms, manifest->light_count, max_lights);
        }
    }
    res.ok = res.cpu_ok && res.vram_ok && res.slots_ok;
    if (res.ok) snprintf(res.message, sizeof(res.message), "OK");
    if (out_result) *out_result = res;
    return res.ok;
}
