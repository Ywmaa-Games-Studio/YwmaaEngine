#pragma once

#include "assets/asset_cooked.h"
#include "assets/asset_registry.h"
#include "assets/asset_types.h"
#include "core/uuid.h"
#include "defines.h"
#include "io/vfs.h"

#define LEVEL_MEMORY_MANIFEST_VERSION 1u
#define LEVEL_MAX_GEOMETRIES_DEFAULT 4096u
#define LEVEL_MAX_LIGHTS_DEFAULT 256u

/** @brief Lifetime tier assigned across a set of scenes when packing/analyzing. */
typedef enum E_ASSET_LIFETIME_TIER {
    ASSET_LIFETIME_PERSISTENT = 0,
    ASSET_LIFETIME_SHARED = 1,
    ASSET_LIFETIME_LEVEL_EXCLUSIVE = 2
} E_ASSET_LIFETIME_TIER;

/** @brief Cook-time memory & slot manifest for a single scene/level (stored in .ypak). */
typedef struct LEVEL_MEMORY_MANIFEST {
    u32 version;
    u32 target;  // E_ASSET_TARGET
    ASSET_ID scene_id;
    char scene_path[VFS_PATH_MAX];
    /** @brief Exact single-block LINEAR_ALLOCATOR size for SCENE_TREE/YWORLD/SCENE_SOURCES + level-exclusive CPU persistent bytes + margin. */
    u64 level_cpu_bytes;
    /** @brief CPU persistent bytes of shared assets reachable by this scene. */
    u64 shared_cpu_bytes;
    /** @brief Peak transient CPU load scratch across assets reachable by this scene. */
    u64 level_scratch_peak_bytes;
    /** @brief Estimated SCENE_TREE + YWORLD + SCENE_SOURCES portion of level_cpu_bytes. */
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
} LEVEL_MEMORY_MANIFEST;

/** @brief Runtime or synthetic memory/slot budgets for pre-flight verification. Zero means unlimited (unless noted). */
typedef struct LEVEL_MEMORY_BUDGETS {
    u64 scene_cpu_budget_bytes;
    u64 scratch_budget_bytes;
    u64 vram_available_bytes;
    b8 has_vram_budget;
    u32 max_geometries;  // 0 => LEVEL_MAX_GEOMETRIES_DEFAULT
    u32 max_lights;      // 0 => LEVEL_MAX_LIGHTS_DEFAULT
} LEVEL_MEMORY_BUDGETS;

typedef struct LEVEL_PREFLIGHT_RESULT {
    b8 ok;
    b8 cpu_ok;
    b8 vram_ok;
    b8 slots_ok;
    char message[256];
} LEVEL_PREFLIGHT_RESULT;

typedef struct ASSET_CLASSIFIED_ENTRY {
    ASSET_ID id;
    E_ASSET_TYPE type;
    E_ASSET_LIFETIME_TIER tier;
    u32 scene_ref_count;
} ASSET_CLASSIFIED_ENTRY;

typedef struct ASSET_LEVEL_ANALYSIS {
    /** @brief darray of LEVEL_MEMORY_MANIFEST (one per input scene). */
    LEVEL_MEMORY_MANIFEST* manifests;
    /** @brief darray of ASSET_CLASSIFIED_ENTRY (all unique reachable assets across all analyzed scenes). */
    ASSET_CLASSIFIED_ENTRY* assets;
    /** @brief darray of ASSET_ID: flattened reachable asset lists per scene (for embedding in .ypak). */
    ASSET_ID* per_scene_asset_ids;
    /** @brief darray of u32: starting index into per_scene_asset_ids for each scene. */
    u32* per_scene_first;
    /** @brief darray of u32: asset count in per_scene_asset_ids for each scene. */
    u32* per_scene_count;
} ASSET_LEVEL_ANALYSIS;

/**
 * @brief Collects all direct ASSET_ID dependencies of an asset, including cooked model -> material -> texture edges.
 * @param out_ids Must be an initialized darray (ASSET_ID*); new unique valid IDs are appended.
 */
YAPI b8 asset_dependencies_collect_direct(ASSET_REGISTRY* registry, ASSET_ID id, E_ASSET_TARGET target, ASSET_ID** out_ids);

/**
 * @brief Walks the deduplicated dependency DAG for one or more scenes, classifies lifetime tiers,
 *        and produces a LEVEL_MEMORY_MANIFEST per scene.
 * @param baseline_ids Optional IDs forced to ASSET_LIFETIME_PERSISTENT.
 */
YAPI b8 asset_level_analyze(
    ASSET_REGISTRY* registry,
    E_ASSET_TARGET target,
    const char* const* scene_paths,
    u32 scene_count,
    const ASSET_ID* baseline_ids,
    u32 baseline_count,
    ASSET_LEVEL_ANALYSIS* out_analysis);

YAPI void asset_level_analysis_destroy(ASSET_LEVEL_ANALYSIS* analysis);

/** @brief Pure-data pre-flight check against CPU, scratch, VRAM, and slot budgets (no renderer dependency). */
YAPI b8 asset_level_preflight_check(
    const LEVEL_MEMORY_MANIFEST* manifest,
    const LEVEL_MEMORY_BUDGETS* budgets,
    LEVEL_PREFLIGHT_RESULT* out_result);

/** @brief Queries active runtime tag budgets and renderer VRAM budget (implemented in engine runtime, not asset_tool). */
YAPI void asset_level_budgets_query(LEVEL_MEMORY_BUDGETS* out_budgets);
