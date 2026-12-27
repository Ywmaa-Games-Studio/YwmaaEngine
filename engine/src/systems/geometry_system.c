#include "geometry_system.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/geometry_utils.h"
#include "systems/material_system.h"
#include "renderer/render_commands.h"
#include "renderer/renderer_frontend.h"
#include "renderer/skinning.h"

typedef struct GEOMETRY_SYSTEM_STATE {
    GEOMETRY_SYSTEM_CONFIG config;

    GEOMETRY default_geometry;
    GEOMETRY default_2d_geometry;
    GEOMETRY box;

    GEOMETRY* geometries;
} GEOMETRY_SYSTEM_STATE;

static GEOMETRY_SYSTEM_STATE* state_ptr = 0;

static b8 create_default_geometries(GEOMETRY_SYSTEM_STATE* state);

b8 geometry_system_init(u64* memory_requirement, void* state, void* config) {
    GEOMETRY_SYSTEM_CONFIG* typed_config = (GEOMETRY_SYSTEM_CONFIG*)config;
    if (typed_config->max_geometry_count == 0) {
        PRINT_ERROR("geometry_system_init - typed_config->max_geometry_count must be > 0.");
        return false;
    }

    // Block of memory will contain state structure, then block for array.
    u64 struct_requirement = sizeof(GEOMETRY_SYSTEM_STATE);
    u64 array_requirement = sizeof(GEOMETRY) * typed_config->max_geometry_count;
    *memory_requirement = struct_requirement + array_requirement;

    if (!state) {
        return true;
    }

    state_ptr = state;
    state_ptr->config = *typed_config;

    // The array block is after the state. Already allocated, so just set the pointer.
    void* array_block = state + struct_requirement;
    state_ptr->geometries = array_block;

    // Invalidate all geometries in the array.
    u32 count = state_ptr->config.max_geometry_count;
    for (u32 i = 0; i < count; ++i) {
        state_ptr->geometries[i] = (GEOMETRY){.id = INVALID_ID, .internal_id = INVALID_ID, .generation = INVALID_ID_U16};
    }

    if (!create_default_geometries(state_ptr)) {
        PRINT_ERROR("Failed to create default geometries. Application cannot continue.");
        return false;
    }

    return true;
}

void geometry_system_shutdown(void* state) {
    (void)state;
    // What is on the GPU goes with the buffers of the renderer.
    state_ptr = 0;
}

b8 geometry_system_is_running(void) {
    return state_ptr != 0;
}

GEOMETRY* geometry_system_create(const GEOMETRY_CONFIG* config) {
    u32 id = 0;
    while (id < state_ptr->config.max_geometry_count && state_ptr->geometries[id].id != INVALID_ID) ++id;
    if (id == state_ptr->config.max_geometry_count) {
        PRINT_ERROR("There is no room for more than %u geometries.", id);
        return 0;
    }
    // What code made didn't go through the mesh loader.
    GEOMETRY_CONFIG analyzed = *config;
    if (!analyzed.analysis.triangle_count) geometry_config_analyze(&analyzed);
    GEOMETRY* g = &state_ptr->geometries[id];
    *g = (GEOMETRY){.id = INVALID_ID, .internal_id = INVALID_ID, .generation = INVALID_ID_U16};
    if (!renderer_geometry_create_later(g, config->vertex_size, config->vertex_count, config->vertices, config->index_size, config->index_count, config->indices)) {
        PRINT_ERROR("Failed to create the geometry '%s'.", config->name);
        return 0;
    }
    g->id = id;
    g->generation = 0;
    g->center = config->center;
    g->extents = (Extents3D){.min = config->min_extents, .max = config->max_extents};
    g->analysis = analyzed.analysis;
    if (config->skin_vertices && config->vertex_size == sizeof(Vertex3D)) skinning_geometry_add(g, config->vertex_count, config->vertices, config->skin_vertices);
    return g;
}

static void geometry_unused(const void* data) {
    GEOMETRY* g = *(GEOMETRY* const*)data;
    skinning_geometry_remove(g);
    renderer_geometry_free_unused(g);
    *g = (GEOMETRY){.id = INVALID_ID, .internal_id = INVALID_ID, .generation = INVALID_ID_U16};
}

void geometry_system_destroy(GEOMETRY* geometry) {
    if (geometry) render_retire_add(geometry_unused, &geometry, sizeof(geometry));
}

typedef struct GEOMETRY_CONFIG_MEMORY {
    void* parts[3];
} GEOMETRY_CONFIG_MEMORY;

static void config_memory_free(const void* data) {
    const GEOMETRY_CONFIG_MEMORY* memory = data;
    for (u32 i = 0; i < 3; ++i) {
        if (memory->parts[i]) yfree(memory->parts[i]);
    }
}

void geometry_system_config_dispose_later(GEOMETRY_CONFIG* config) {
    render_command_add(config_memory_free, &(GEOMETRY_CONFIG_MEMORY){{config->vertices, config->indices, config->skin_vertices}}, sizeof(GEOMETRY_CONFIG_MEMORY));
    config->vertices = config->indices = 0;
    config->skin_vertices = 0;
}

void geometry_system_config_dispose(GEOMETRY_CONFIG* config) {
    if (config) {
        if (config->vertices) {
            yfree(config->vertices);
        }
        if (config->indices) {
            yfree(config->indices);
        }
        if (config->skin_vertices) {
            yfree(config->skin_vertices);
        }
        yzero_memory(config, sizeof(GEOMETRY_CONFIG));
    }
}

void geometry_config_analyze(GEOMETRY_CONFIG* config) {
    if (!config) {
        return;
    }
    config->analysis.vertex_count = config->vertex_count;
    config->analysis.triangle_count = config->index_count / 3;
    if (config->vertex_size == sizeof(Vertex3D) && config->index_size == sizeof(u32) && config->vertices && config->indices) {
        geometry_outline_ways_write(config->vertex_count, config->vertices, config->index_count, config->indices);
    }
}

void scene_analysis_add_geometry(SCENE_ANALYSIS* scene, const GEOMETRY_ANALYSIS* geometry) {
    scene->geometry_count++;
    scene->triangle_count += geometry->triangle_count;
    if (geometry->triangle_count > scene->max_geometry_triangles) {
        scene->max_geometry_triangles = geometry->triangle_count;
    }
}

GEOMETRY* geometry_system_get_default(void) {
    if (state_ptr) {
        return &state_ptr->default_geometry;
    }

    PRINT_ERROR("geometry_system_get_default called before system was initialized. Returning nullptr.");
    return 0;
}

GEOMETRY* geometry_system_get_box(void) {
    return state_ptr ? &state_ptr->box : 0;
}

GEOMETRY* geometry_system_get_default_2d(void) {
    if (state_ptr) {
        return &state_ptr->default_2d_geometry;
    }

    PRINT_ERROR("geometry_system_get_default_2d called before system was initialized. Returning nullptr.");
    return 0;
}

static b8 create_default_geometries(GEOMETRY_SYSTEM_STATE* state) {
    Vertex3D verts[4];
    yzero_memory(verts, sizeof(Vertex3D) * 4);

    const f32 f = 10.0f;

    verts[0].position.x = -0.5 * f;
    verts[0].position.y = -0.5 * f;
    verts[0].texcoord.x = 0.0;
    verts[0].texcoord.y = 0.0;

    verts[1].position.x = 0.5 * f;
    verts[1].position.y = 0.5 * f;
    verts[1].texcoord.x = 1.0;
    verts[1].texcoord.y = 1.0;

    verts[2].position.x = -0.5 * f;
    verts[2].position.y = 0.5 * f;
    verts[2].texcoord.x = 0.0;
    verts[2].texcoord.y = 1.0;

    verts[3].position.x = 0.5 * f;
    verts[3].position.y = -0.5 * f;
    verts[3].texcoord.x = 1.0;
    verts[3].texcoord.y = 0.0;

    u32 indices[6] = {0, 1, 2, 0, 3, 1};

    state->default_geometry.internal_id = INVALID_ID;
    // Send the geometry off to the renderer to be uploaded to the GPU.
    if (!renderer_geometry_create(&state->default_geometry, sizeof(Vertex3D), 4, verts, sizeof(u32), 6, indices)) {
        PRINT_ERROR("Failed to create default geometry. Application cannot continue.");
        return false;
    }

    // Create default 2d geometry.
    Vertex2D verts2d[4];
    yzero_memory(verts2d, sizeof(Vertex2D) * 4);
    verts2d[0].position.x = -0.5 * f;  // 0    3
    verts2d[0].position.y = -0.5 * f;  //
    verts2d[0].texcoord.x = 0.0f;      //
    verts2d[0].texcoord.y = 0.0f;      // 2    1

    verts2d[1].position.y = 0.5 * f;
    verts2d[1].position.x = 0.5 * f;
    verts2d[1].texcoord.x = 1.0f;
    verts2d[1].texcoord.y = 1.0f;

    verts2d[2].position.x = -0.5 * f;
    verts2d[2].position.y = 0.5 * f;
    verts2d[2].texcoord.x = 0.0f;
    verts2d[2].texcoord.y = 1.0f;

    verts2d[3].position.x = 0.5 * f;
    verts2d[3].position.y = -0.5 * f;
    verts2d[3].texcoord.x = 1.0f;
    verts2d[3].texcoord.y = 0.0f;

    // Indices (NOTE: counter-clockwise)
    u32 indices2d[6] = {2, 1, 0, 3, 0, 1};

    // Send the geometry off to the renderer to be uploaded to the GPU.
    if (!renderer_geometry_create(&state->default_2d_geometry, sizeof(Vertex2D), 4, verts2d, sizeof(u32), 6, indices2d)) {
        PRINT_ERROR("Failed to create default 2d geometry. Application cannot continue.");
        return false;
    }

    GEOMETRY_CONFIG box = geometry_system_generate_cube_config(1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0, 0);
    geometry_config_analyze(&box);
    state->box = (GEOMETRY){.id = INVALID_ID, .internal_id = INVALID_ID, .generation = INVALID_ID_U16, .extents = {.min = box.min_extents, .max = box.max_extents}};
    const b8 has_box = renderer_geometry_create(&state->box, box.vertex_size, box.vertex_count, box.vertices, box.index_size, box.index_count, box.indices);
    state->box.analysis = box.analysis;
    geometry_system_config_dispose(&box);
    if (!has_box) return false;

    return true;
}

GEOMETRY_CONFIG geometry_system_generate_plane_config(f32 width, f32 height, u32 x_segment_count, u32 y_segment_count, f32 tile_x, f32 tile_y, const char* name, const char* material_name) {
    if (width == 0) {
        PRINT_WARNING("Width must be nonzero. Defaulting to one.");
        width = 1.0f;
    }
    if (height == 0) {
        PRINT_WARNING("Height must be nonzero. Defaulting to one.");
        height = 1.0f;
    }
    if (x_segment_count < 1) {
        PRINT_WARNING("x_segment_count must be a positive number. Defaulting to one.");
        x_segment_count = 1;
    }
    if (y_segment_count < 1) {
        PRINT_WARNING("y_segment_count must be a positive number. Defaulting to one.");
        y_segment_count = 1;
    }

    if (tile_x == 0) {
        PRINT_WARNING("tile_x must be nonzero. Defaulting to one.");
        tile_x = 1.0f;
    }
    if (tile_y == 0) {
        PRINT_WARNING("tile_y must be nonzero. Defaulting to one.");
        tile_y = 1.0f;
    }

    GEOMETRY_CONFIG config = {0};
    config.vertex_size = sizeof(Vertex3D);
    config.vertex_count = x_segment_count * y_segment_count * 4;  // 4 verts per segment
    config.vertices = yallocate(sizeof(Vertex3D) * config.vertex_count, MEMORY_TAG_ARRAY);
    config.index_size = sizeof(u32);
    config.index_count = x_segment_count * y_segment_count * 6;  // 6 indices per segment
    config.indices = yallocate(sizeof(u32) * config.index_count, MEMORY_TAG_ARRAY);

    // TODO: This generates extra vertices, but we can always deduplicate them later.
    f32 seg_width = width / x_segment_count;
    f32 seg_height = height / y_segment_count;
    f32 half_width = width * 0.5f;
    f32 half_height = height * 0.5f;
    for (u32 y = 0; y < y_segment_count; ++y) {
        for (u32 x = 0; x < x_segment_count; ++x) {
            // Generate vertices
            f32 min_x = (x * seg_width) - half_width;
            f32 min_y = (y * seg_height) - half_height;
            f32 max_x = min_x + seg_width;
            f32 max_y = min_y + seg_height;
            f32 min_uvx = (x / (f32)x_segment_count) * tile_x;
            f32 min_uvy = (y / (f32)y_segment_count) * tile_y;
            f32 max_uvx = ((x + 1) / (f32)x_segment_count) * tile_x;
            f32 max_uvy = ((y + 1) / (f32)y_segment_count) * tile_y;

            u32 v_offset = ((y * x_segment_count) + x) * 4;
            Vertex3D* v0 = &((Vertex3D*)config.vertices)[v_offset + 0];
            Vertex3D* v1 = &((Vertex3D*)config.vertices)[v_offset + 1];
            Vertex3D* v2 = &((Vertex3D*)config.vertices)[v_offset + 2];
            Vertex3D* v3 = &((Vertex3D*)config.vertices)[v_offset + 3];

            v0->position.x = min_x;
            v0->position.y = min_y;
            v0->texcoord.x = min_uvx;
            v0->texcoord.y = min_uvy;

            v1->position.x = max_x;
            v1->position.y = max_y;
            v1->texcoord.x = max_uvx;
            v1->texcoord.y = max_uvy;

            v2->position.x = min_x;
            v2->position.y = max_y;
            v2->texcoord.x = min_uvx;
            v2->texcoord.y = max_uvy;

            v3->position.x = max_x;
            v3->position.y = min_y;
            v3->texcoord.x = max_uvx;
            v3->texcoord.y = min_uvy;

            // Generate indices
            u32 i_offset = ((y * x_segment_count) + x) * 6;
            ((u32*)config.indices)[i_offset + 0] = v_offset + 0;
            ((u32*)config.indices)[i_offset + 1] = v_offset + 1;
            ((u32*)config.indices)[i_offset + 2] = v_offset + 2;
            ((u32*)config.indices)[i_offset + 3] = v_offset + 0;
            ((u32*)config.indices)[i_offset + 4] = v_offset + 3;
            ((u32*)config.indices)[i_offset + 5] = v_offset + 1;
        }
    }

    if (name && string_length(name) > 0) {
        string_ncopy(config.name, name, GEOMETRY_NAME_MAX_LENGTH);
    } else {
        string_ncopy(config.name, DEFAULT_GEOMETRY_NAME, GEOMETRY_NAME_MAX_LENGTH);
    }

    if (material_name && string_length(material_name) > 0) {
        string_ncopy(config.material_name, material_name, MATERIAL_NAME_MAX_LENGTH);
    } else {
        string_ncopy(config.material_name, DEFAULT_MATERIAL_NAME, MATERIAL_NAME_MAX_LENGTH);
    }

    return config;
}

GEOMETRY_CONFIG geometry_system_generate_cube_config(f32 width, f32 height, f32 depth, f32 tile_x, f32 tile_y, const char* name, const char* material_name) {
    if (width == 0) {
        PRINT_WARNING("Width must be nonzero. Defaulting to one.");
        width = 1.0f;
    }
    if (height == 0) {
        PRINT_WARNING("Height must be nonzero. Defaulting to one.");
        height = 1.0f;
    }
    if (depth == 0) {
        PRINT_WARNING("Depth must be nonzero. Defaulting to one.");
        depth = 1;
    }
    if (tile_x == 0) {
        PRINT_WARNING("tile_x must be nonzero. Defaulting to one.");
        tile_x = 1.0f;
    }
    if (tile_y == 0) {
        PRINT_WARNING("tile_y must be nonzero. Defaulting to one.");
        tile_y = 1.0f;
    }

    GEOMETRY_CONFIG config = {0};
    config.vertex_size = sizeof(Vertex3D);
    config.vertex_count = 4 * 6;  // 4 verts per side, 6 sides
    config.vertices = yallocate(sizeof(Vertex3D) * config.vertex_count, MEMORY_TAG_ARRAY);
    config.index_size = sizeof(u32);
    config.index_count = 6 * 6;  // 6 indices per side, 6 sides
    config.indices = yallocate(sizeof(u32) * config.index_count, MEMORY_TAG_ARRAY);

    f32 half_width = width * 0.5f;
    f32 half_height = height * 0.5f;
    f32 half_depth = depth * 0.5f;
    f32 min_x = -half_width;
    f32 min_y = -half_height;
    f32 min_z = -half_depth;
    f32 max_x = half_width;
    f32 max_y = half_height;
    f32 max_z = half_depth;
    f32 min_uvx = 0.0f;
    f32 min_uvy = 0.0f;
    f32 max_uvx = tile_x;
    f32 max_uvy = tile_y;

    config.min_extents.x = min_x;
    config.min_extents.y = min_y;
    config.min_extents.z = min_z;
    config.max_extents.x = max_x;
    config.max_extents.y = max_y;
    config.max_extents.z = max_z;
    // Always 0 since min/max of each axis are -/+ half of the size.
    config.center.x = 0;
    config.center.y = 0;
    config.center.z = 0;

    Vertex3D verts[24];
    // Front face
    verts[(0 * 4) + 0].position = (Vector3){min_x, min_y, max_z};
    verts[(0 * 4) + 1].position = (Vector3){max_x, max_y, max_z};
    verts[(0 * 4) + 2].position = (Vector3){min_x, max_y, max_z};
    verts[(0 * 4) + 3].position = (Vector3){max_x, min_y, max_z};
    verts[(0 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(0 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(0 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(0 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(0 * 4) + 0].normal = (Vector3){0, 0, 1.0f};
    verts[(0 * 4) + 1].normal = (Vector3){0, 0, 1.0f};
    verts[(0 * 4) + 2].normal = (Vector3){0, 0, 1.0f};
    verts[(0 * 4) + 3].normal = (Vector3){0, 0, 1.0f};

    // Back face
    verts[(1 * 4) + 0].position = (Vector3){max_x, min_y, min_z};
    verts[(1 * 4) + 1].position = (Vector3){min_x, max_y, min_z};
    verts[(1 * 4) + 2].position = (Vector3){max_x, max_y, min_z};
    verts[(1 * 4) + 3].position = (Vector3){min_x, min_y, min_z};
    verts[(1 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(1 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(1 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(1 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(1 * 4) + 0].normal = (Vector3){0, 0, -1.0f};
    verts[(1 * 4) + 1].normal = (Vector3){0, 0, -1.0f};
    verts[(1 * 4) + 2].normal = (Vector3){0, 0, -1.0f};
    verts[(1 * 4) + 3].normal = (Vector3){0, 0, -1.0f};

    // Left
    verts[(2 * 4) + 0].position = (Vector3){min_x, min_y, min_z};
    verts[(2 * 4) + 1].position = (Vector3){min_x, max_y, max_z};
    verts[(2 * 4) + 2].position = (Vector3){min_x, max_y, min_z};
    verts[(2 * 4) + 3].position = (Vector3){min_x, min_y, max_z};
    verts[(2 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(2 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(2 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(2 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(2 * 4) + 0].normal = (Vector3){-1, 0, 0};
    verts[(2 * 4) + 1].normal = (Vector3){-1, 0, 0};
    verts[(2 * 4) + 2].normal = (Vector3){-1, 0, 0};
    verts[(2 * 4) + 3].normal = (Vector3){-1, 0, 0};

    // Right face
    verts[(3 * 4) + 0].position = (Vector3){max_x, min_y, max_z};
    verts[(3 * 4) + 1].position = (Vector3){max_x, max_y, min_z};
    verts[(3 * 4) + 2].position = (Vector3){max_x, max_y, max_z};
    verts[(3 * 4) + 3].position = (Vector3){max_x, min_y, min_z};
    verts[(3 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(3 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(3 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(3 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(3 * 4) + 0].normal = (Vector3){1, 0, 0};
    verts[(3 * 4) + 1].normal = (Vector3){1, 0, 0};
    verts[(3 * 4) + 2].normal = (Vector3){1, 0, 0};
    verts[(3 * 4) + 3].normal = (Vector3){1, 0, 0};

    // Bottom face
    verts[(4 * 4) + 0].position = (Vector3){max_x, min_y, max_z};
    verts[(4 * 4) + 1].position = (Vector3){min_x, min_y, min_z};
    verts[(4 * 4) + 2].position = (Vector3){max_x, min_y, min_z};
    verts[(4 * 4) + 3].position = (Vector3){min_x, min_y, max_z};
    verts[(4 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(4 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(4 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(4 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(4 * 4) + 0].normal = (Vector3){0, -1, 0};
    verts[(4 * 4) + 1].normal = (Vector3){0, -1, 0};
    verts[(4 * 4) + 2].normal = (Vector3){0, -1, 0};
    verts[(4 * 4) + 3].normal = (Vector3){0, -1, 0};

    // Top face
    verts[(5 * 4) + 0].position = (Vector3){min_x, max_y, max_z};
    verts[(5 * 4) + 1].position = (Vector3){max_x, max_y, min_z};
    verts[(5 * 4) + 2].position = (Vector3){min_x, max_y, min_z};
    verts[(5 * 4) + 3].position = (Vector3){max_x, max_y, max_z};
    verts[(5 * 4) + 0].texcoord = (Vector2){min_uvx, min_uvy};
    verts[(5 * 4) + 1].texcoord = (Vector2){max_uvx, max_uvy};
    verts[(5 * 4) + 2].texcoord = (Vector2){min_uvx, max_uvy};
    verts[(5 * 4) + 3].texcoord = (Vector2){max_uvx, min_uvy};
    verts[(5 * 4) + 0].normal = (Vector3){0, 1, 0};
    verts[(5 * 4) + 1].normal = (Vector3){0, 1, 0};
    verts[(5 * 4) + 2].normal = (Vector3){0, 1, 0};
    verts[(5 * 4) + 3].normal = (Vector3){0, 1, 0};

    ycopy_memory(config.vertices, verts, config.vertex_size * config.vertex_count);

    for (u32 i = 0; i < 6; ++i) {
        u32 v_offset = i * 4;
        u32 i_offset = i * 6;
        ((u32*)config.indices)[i_offset + 0] = v_offset + 0;
        ((u32*)config.indices)[i_offset + 1] = v_offset + 1;
        ((u32*)config.indices)[i_offset + 2] = v_offset + 2;
        ((u32*)config.indices)[i_offset + 3] = v_offset + 0;
        ((u32*)config.indices)[i_offset + 4] = v_offset + 3;
        ((u32*)config.indices)[i_offset + 5] = v_offset + 1;
    }

    if (name && string_length(name) > 0) {
        string_ncopy(config.name, name, GEOMETRY_NAME_MAX_LENGTH);
    } else {
        string_ncopy(config.name, DEFAULT_GEOMETRY_NAME, GEOMETRY_NAME_MAX_LENGTH);
    }

    if (material_name && string_length(material_name) > 0) {
        string_ncopy(config.material_name, material_name, MATERIAL_NAME_MAX_LENGTH);
    } else {
        string_ncopy(config.material_name, DEFAULT_MATERIAL_NAME, MATERIAL_NAME_MAX_LENGTH);
    }

    geometry_generate_tangents(config.vertex_count, config.vertices, config.index_count, config.indices);

    return config;
}
