#pragma once

#include "core/yname.h"
#include "renderer/renderer_types.inl"

typedef struct GEOMETRY_SYSTEM_CONFIG {
    // Max number of geometries that can be loaded at once.
    // NOTE: Should be significantly greater than the number of static meshes because
    // the there can and will be more than one of these per mesh.
    // Take other systems into account as well
    u32 max_geometry_count;
} GEOMETRY_SYSTEM_CONFIG;

typedef struct GEOMETRY_CONFIG {
    u32 vertex_size;
    u32 vertex_count;
    void* vertices;
    u32 index_size;
    u32 index_count;
    void* indices;
    /** @brief One per vertex for geometry moved by a skeleton, otherwise 0. */
    SKIN_VERTEX* skin_vertices;
    Vector3 center;
    Vector3 min_extents;
    Vector3 max_extents;
    char name[GEOMETRY_NAME_MAX_LENGTH];
    char material_name[MATERIAL_NAME_MAX_LENGTH];
    /** @brief What the model that it is from calls its material, "mat:Fur", or YNAME_NONE. */
    yname material_slot;
    /** @brief Filled by the mesh loader, or by the geometry system for geometry made in code. */
    GEOMETRY_ANALYSIS analysis;
    /** @brief Rigid part attached to a skeleton joint index (+1, so 0 = none / unattached). */
    u32 attached_joint_plus1;
} GEOMETRY_CONFIG;

#define DEFAULT_GEOMETRY_NAME "default"

b8 geometry_system_init(u64* memory_requirement, void* state, void* config);
void geometry_system_shutdown(void* state);
/** @brief False without a renderer: then there is nothing to put geometries on. */
YAPI b8 geometry_system_is_running(void);

/**
 * @brief Puts a geometry on the GPU, before the next picture. Whoever asked for it destroys it.
 *
 * @param config Its vertices and indices have to stay as long as geometry_system_config_dispose_later() keeps them, or longer.
 * @return 0 if there is no room.
 */
YAPI GEOMETRY* geometry_system_create(const GEOMETRY_CONFIG* config);
/** @brief Frees it once no picture uses it any more. */
YAPI void geometry_system_destroy(GEOMETRY* geometry);

/**
 * @brief Frees resources held by the provided configuration.
 *
 * @param config A pointer to the configuration to be disposed.
 */
YAPI void geometry_system_config_dispose(GEOMETRY_CONFIG* config);
/** @brief The same once the geometries that were made before are on the GPU. */
YAPI void geometry_system_config_dispose_later(GEOMETRY_CONFIG* config);

/**
 * @brief Fills config->analysis from its vertices and indices, and gives the vertices what outlines need, see
 * geometry_outline_ways_write(). geometry_system_create() does it for geometries that weren't analyzed. Safe to call from a
 * job thread.
 */
YAPI void geometry_config_analyze(GEOMETRY_CONFIG* config);

/**
 * @brief Adds one visible geometry to a scene's totals.
 */
YAPI void scene_analysis_add_geometry(SCENE_ANALYSIS* scene, const GEOMETRY_ANALYSIS* geometry);

/**
 * @brief Obtains a pointer to the default geometry.
 * 
 * @return A pointer to the default geometry. 
 */
YAPI GEOMETRY* geometry_system_get_default(void);

/**
 * @brief Obtains a pointer to the default geometry.
 * 
 * @return A pointer to the default geometry. 
 */
YAPI GEOMETRY* geometry_system_get_default_2d(void);

/** @brief A box with sides of length 1 around the origin. */
YAPI GEOMETRY* geometry_system_get_box(void);


/**
 * @brief Generates configuration for plane geometries given the provided parameters.
 * NOTE: vertex and index arrays are dynamically allocated and should be freed upon object disposal.
 * Thus, this should not be considered production code.
 * 
 * @param width The overall width of the plane. Must be non-zero.
 * @param height The overall height of the plane. Must be non-zero.
 * @param x_segment_count The number of segments along the x-axis in the plane. Must be non-zero.
 * @param y_segment_count The number of segments along the y-axis in the plane. Must be non-zero.
 * @param tile_x The number of times the texture should tile across the plane on the x-axis. Must be non-zero.
 * @param tile_y The number of times the texture should tile across the plane on the y-axis. Must be non-zero.
 * @param name The name of the generated geometry.
 * @param material_name The name of the material to be used.
 * @return A geometry configuration which can then be fed into geometry_system_create().
 */
YAPI GEOMETRY_CONFIG geometry_system_generate_plane_config(f32 width, f32 height, u32 x_segment_count, u32 y_segment_count, f32 tile_x, f32 tile_y, const char* name, const char* material_name);

/**
 * @brief 
 * 
 * @param width 
 * @param height 
 * @param depth 
 * @param tile_x 
 * @param tile_y 
 * @param name 
 * @param material_name 
 * @return geometry_config 
 */
YAPI GEOMETRY_CONFIG geometry_system_generate_cube_config(f32 width, f32 height, f32 depth, f32 tile_x, f32 tile_y, const char* name, const char* material_name);
