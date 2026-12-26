#include "gpu_driven.h"

#include "core/ymemory.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"

//START GPU-driven culling API
void gpu_driven_frustum_planes(const Frustum* frustum, Vector4 out_planes[6]) {
    for (u32 i = 0; i < 6; ++i) {
        out_planes[i].x = frustum->sides[i].normal.x;
        out_planes[i].y = frustum->sides[i].normal.y;
        out_planes[i].z = frustum->sides[i].normal.z;
        out_planes[i].w = frustum->sides[i].distance;
    }
}

void gpu_driven_view_planes(const Matrice4* view_projection, Vector4 out_planes[6]) {
    const f32* m = view_projection->data;
    // Row vectors (p' = p * M): each column gives one clip coordinate, and -w <= x, y, z <= w is inside.
    for (u32 i = 0; i < 6; ++i) {
        u32 axis = i / 2;
        f32 sign = (i % 2) == 0 ? 1.0f : -1.0f;
        out_planes[i].x = m[3] + sign * m[axis];
        out_planes[i].y = m[7] + sign * m[4 + axis];
        out_planes[i].z = m[11] + sign * m[8 + axis];
        out_planes[i].w = -(m[15] + sign * m[12 + axis]);
    }
}

void gpu_driven_eyes_planes(const Matrice4* view_projections, u32 count, Vector4 out_planes[6]) {
    count = YMIN(count, RENDER_MAX_EYES);
    if (count < 2) {
        gpu_driven_view_planes(view_projections, out_planes);
        return;
    }

    Vector4 planes[RENDER_MAX_EYES + 1][6];  // the last ones look to between the eyes
    Vector3 corners[RENDER_MAX_EYES * 8];
    for (u32 eye = 0; eye < count; ++eye) {
        gpu_driven_view_planes(&view_projections[eye], planes[eye]);
        Matrice4 to_world = Matrice4_inverse(view_projections[eye]);
        for (u32 i = 0; i < 8; ++i) {
            Vector4 corner = {{{(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f, 1.0f}}};
            corner = Vector4_multiply_Matrice4(corner, to_world);
            corners[eye * 8 + i] = (Vector3){{{corner.x / corner.w, corner.y / corner.w, corner.z / corner.w}}};
        }
    }

    // Each plane faces like that of an eye, or like the average of both, and is where the corners of both are just inside.
    // Take the direction that the eyes' own planes have to move least for.
    for (u32 p = 0; p < 6; ++p) {
        planes[count][p] = (Vector4){0};
        f32 least = 0.0f;
        for (u32 c = 0; c <= count; ++c) {
            Vector4 plane = planes[c][p];
            f32 scale = 1.0f / ysqrt(plane.x * plane.x + plane.y * plane.y + plane.z * plane.z);
            plane = (Vector4){{{plane.x * scale, plane.y * scale, plane.z * scale, 0.0f}}};
            f32 nearest = 0.0f, moved = 0.0f;
            for (u32 eye = 0; eye < count; ++eye) {
                f32 eye_nearest = 0.0f;
                for (u32 i = 0; i < 8; ++i) {
                    const Vector3* corner = &corners[eye * 8 + i];
                    f32 along = plane.x * corner->x + plane.y * corner->y + plane.z * corner->z;
                    eye_nearest = i == 0 ? along : YMIN(eye_nearest, along);
                }
                moved = eye == 0 ? 0.0f : moved + yabs(eye_nearest - nearest);
                nearest = eye == 0 ? eye_nearest : YMIN(nearest, eye_nearest);
            }
            if (c < count) {
                planes[count][p].x += plane.x;
                planes[count][p].y += plane.y;
                planes[count][p].z += plane.z;
            }
            if (c == 0 || moved < least) {
                least = moved;
                out_planes[p] = plane;
                out_planes[p].w = nearest;
            }
        }
    }
}

b8 gpu_driven_aabb_in_planes(const Vector4 planes[6], Vector3 center, Vector3 half_extents) {
    for (u32 i = 0; i < 6; ++i) {
        Vector4 p = planes[i];
        f32 dist = p.x * center.x + p.y * center.y + p.z * center.z - p.w;
        f32 r = half_extents.x * yabs(p.x) +
                half_extents.y * yabs(p.y) +
                half_extents.z * yabs(p.z);
        if (dist < -r) {
            return false;
        }
    }
    return true;
}

void gpu_driven_lists_set(GPU_CULL_UNIFORM* uniform, const u32* camera_counts, u32 camera_list_count, const u32* shadow_counts, u32 shadow_list_count) {
    uniform->camera_list_count = camera_list_count;
    uniform->shadow_list_count = shadow_list_count;
    for (u32 view = 0, list = 0; view < GPU_CULL_MAX_VIEWS; ++view) {
        const u32* counts = view == 0 ? camera_counts : shadow_counts;
        const u32 list_count = view == 0 ? camera_list_count : shadow_list_count;
        u32 first = view * uniform->command_stride;
        for (u32 i = 0; i < list_count; ++i, ++list) {
            uniform->lists[list] = (GPU_CULL_LIST){.first = first, .count = counts[i]};
            first += counts[i];
        }
    }
}

u32 gpu_driven_cull_cpu(const GPU_CULL_UNIFORM* uniform, const GPU_CULL_OBJECT* objects, RHI_DRAW_INDEXED_INDIRECT_COMMAND* out_commands, u32* out_draw_counts) {
    if (!uniform || !objects || !out_commands) {
        return 0;
    }
    u32 total_visible = 0;
    u32 counts[GPU_CULL_MAX_LISTS] = {0};
    const u32 view_count = YMIN(uniform->view_count, GPU_CULL_MAX_VIEWS);
    for (u32 view = 0; view < view_count; ++view) {
        u32 flag = view == 0 ? GPU_CULL_OBJECT_FLAG_CAMERA : GPU_CULL_OBJECT_FLAG_SHADOW;
        for (u32 i = 0; i < uniform->object_count; ++i) {
            b8 visible = (objects[i].flags & flag) != 0 &&
                         gpu_driven_aabb_in_planes(&uniform->planes[view * 6], objects[i].center, objects[i].half_extents);
            const u32 list = gpu_cull_first_list(view, uniform->camera_list_count, uniform->shadow_list_count) + gpu_cull_view_list(view, objects[i].flags);
            if (!uniform->pack_commands) {
                out_commands[view * uniform->command_stride + i].instance_count = visible ? 1u : 0u;
            } else if (visible) {
                out_commands[uniform->lists[list].first + counts[list]] = (RHI_DRAW_INDEXED_INDIRECT_COMMAND){
                    objects[i].index_count, 1u, objects[i].first_index, objects[i].vertex_offset, i};
            }
            counts[list] += visible ? 1u : 0u;
            total_visible += visible ? 1u : 0u;
        }
    }
    const u32 list_count = uniform->pack_commands ? gpu_cull_first_list(view_count, uniform->camera_list_count, uniform->shadow_list_count) : 0;
    for (u32 list = 0; list < list_count; ++list) {
        for (u32 i = counts[list]; i < uniform->lists[list].count; ++i) {
            out_commands[uniform->lists[list].first + i].instance_count = 0;
        }
    }
    if (out_draw_counts) {
        ycopy_memory(out_draw_counts, counts, sizeof(counts));
    }
    return total_visible;
}

#define GPU_DRIVEN_CULL_WORKGROUP_SIZE 64u

b8 gpu_driven_culler_create(GPU_DRIVEN_CULLER* out_culler) {
    if (!out_culler) {
        return false;
    }
    out_culler->pipeline.id = RHI_HANDLE_INVALID_ID;
    out_culler->pack_pipeline.id = RHI_HANDLE_INVALID_ID;
    out_culler->initialized = false;

    RHI_COMPUTE_PIPELINE_DESC desc = {0};
    desc.name = "gpu_driven_cull";
    desc.shader_path_base = "shaders/builtin.cull.compute";
    desc.entry_point = "main";
    desc.binding_count = 5;
    desc.bindings[0].binding = 0;
    desc.bindings[0].type = RHI_COMPUTE_BINDING_UNIFORM_BUFFER;
    desc.bindings[1].binding = 1;
    desc.bindings[1].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    desc.bindings[2].binding = 2;
    desc.bindings[2].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    desc.bindings[3].binding = 3;
    desc.bindings[3].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    desc.bindings[4].binding = 4;
    desc.bindings[4].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;

    out_culler->pipeline = renderer_compute_pipeline_create(&desc);
    if (!RHI_HANDLE_IS_VALID(out_culler->pipeline)) {
        return false;
    }

    desc.name = "gpu_driven_cull_pack";
    desc.shader_path_base = "shaders/builtin.cull_pack.compute";
    desc.binding_count = 4;
    desc.bindings[3].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    out_culler->pack_pipeline = renderer_compute_pipeline_create(&desc);
    if (!RHI_HANDLE_IS_VALID(out_culler->pack_pipeline)) {
        renderer_compute_pipeline_destroy(out_culler->pipeline);
        out_culler->pipeline.id = RHI_HANDLE_INVALID_ID;
        return false;
    }
    out_culler->initialized = true;
    return true;
}

void gpu_driven_culler_destroy(GPU_DRIVEN_CULLER* culler) {
    if (!culler) {
        return;
    }
    if (culler->initialized) {
        renderer_compute_pipeline_destroy(culler->pipeline);
        renderer_compute_pipeline_destroy(culler->pack_pipeline);
    }
    culler->pipeline.id = RHI_HANDLE_INVALID_ID;
    culler->pack_pipeline.id = RHI_HANDLE_INVALID_ID;
    culler->initialized = false;
}

b8 gpu_driven_culler_dispatch(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* uniform_buf,
    u64 uniform_offset,
    RENDER_BUFFER* objects_ssbo,
    u64 objects_offset,
    u64 objects_size,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visibility_buf,
    u64 visibility_offset,
    RENDER_BUFFER* hiz_ssbo,
    u32 object_count,
    b8 pack_commands) {
    if (!culler || !culler->initialized || object_count > GPU_CULL_MAX_OBJECTS) {
        return false;
    }
    if (!uniform_buf || !objects_ssbo || !indirect_buf || !visibility_buf || !hiz_ssbo) {
        return false;
    }
    if (object_count == 0) {
        return true;
    }

    RHI_COMPUTE_BINDING bindings[5] = {
        {0, uniform_buf, uniform_offset, sizeof(GPU_CULL_UNIFORM), 0},
        {1, objects_ssbo, objects_offset, objects_size, 0},
        {2, indirect_buf, indirect_offset, indirect_size, 0},
        {3, hiz_ssbo, 0, 0, 0},
        {4, visibility_buf, visibility_offset, sizeof(GPU_CULL_VISIBILITY), 0},
    };
    u32 groups_x = (object_count + GPU_DRIVEN_CULL_WORKGROUP_SIZE - 1u) / GPU_DRIVEN_CULL_WORKGROUP_SIZE;
    if (!renderer_compute_dispatch(culler->pipeline, bindings, 5, groups_x, 1, 1)) {
        return false;
    }
    if (!pack_commands) {
        return true;
    }
    bindings[3] = bindings[4];
    bindings[3].binding = 3;
    return renderer_compute_dispatch(culler->pack_pipeline, bindings, 4, groups_x, 1, 1);
}

b8 gpu_hiz_builder_create(GPU_HIZ_BUILDER* out_builder) {
    if (!out_builder) {
        return false;
    }
    out_builder->build_pipeline.id = RHI_HANDLE_INVALID_ID;
    out_builder->reduce_pipeline.id = RHI_HANDLE_INVALID_ID;
    out_builder->initialized = false;

    RHI_COMPUTE_PIPELINE_DESC build_desc = {0};
    build_desc.name = "gpu_hiz_build";
    build_desc.shader_path_base = "shaders/builtin.hiz_build.compute";
    build_desc.entry_point = "main";
    build_desc.binding_count = 3;
    build_desc.bindings[0].binding = 0;
    build_desc.bindings[0].type = RHI_COMPUTE_BINDING_UNIFORM_BUFFER;
    build_desc.bindings[1].binding = 1;
    build_desc.bindings[1].type = RHI_COMPUTE_BINDING_SAMPLED_DEPTH_TEXTURE;
    build_desc.bindings[2].binding = 2;
    build_desc.bindings[2].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;

    out_builder->build_pipeline = renderer_compute_pipeline_create(&build_desc);
    if (!RHI_HANDLE_IS_VALID(out_builder->build_pipeline)) {
        return false;
    }

    RHI_COMPUTE_PIPELINE_DESC reduce_desc = {0};
    reduce_desc.name = "gpu_hiz_reduce";
    reduce_desc.shader_path_base = "shaders/builtin.hiz_reduce.compute";
    reduce_desc.entry_point = "main";
    reduce_desc.binding_count = 2;
    reduce_desc.bindings[0].binding = 0;
    reduce_desc.bindings[0].type = RHI_COMPUTE_BINDING_UNIFORM_BUFFER;
    reduce_desc.bindings[1].binding = 1;
    reduce_desc.bindings[1].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;

    out_builder->reduce_pipeline = renderer_compute_pipeline_create(&reduce_desc);
    if (!RHI_HANDLE_IS_VALID(out_builder->reduce_pipeline)) {
        renderer_compute_pipeline_destroy(out_builder->build_pipeline);
        out_builder->build_pipeline.id = RHI_HANDLE_INVALID_ID;
        return false;
    }

    out_builder->initialized = true;
    return true;
}

void gpu_hiz_builder_destroy(GPU_HIZ_BUILDER* builder) {
    if (!builder) {
        return;
    }
    if (RHI_HANDLE_IS_VALID(builder->reduce_pipeline)) {
        renderer_compute_pipeline_destroy(builder->reduce_pipeline);
    }
    if (RHI_HANDLE_IS_VALID(builder->build_pipeline)) {
        renderer_compute_pipeline_destroy(builder->build_pipeline);
    }
    builder->build_pipeline.id = RHI_HANDLE_INVALID_ID;
    builder->reduce_pipeline.id = RHI_HANDLE_INVALID_ID;
    builder->initialized = false;
}

b8 gpu_hiz_builder_dispatch(
    GPU_HIZ_BUILDER* builder,
    RENDER_BUFFER* build_ubo,
    u64 ubo_offset,
    u64 ubo_size,
    TEXTURE* depth_texture,
    u32 eye_count,
    RENDER_BUFFER* hiz_ssbo) {
    if (!builder || !builder->initialized || !build_ubo || !depth_texture || !hiz_ssbo) {
        return false;
    }
    RHI_COMPUTE_BINDING build_bindings[3] = {
        {0, build_ubo, ubo_offset, ubo_size, 0},
        {1, 0, 0, 0, depth_texture},
        {2, hiz_ssbo, 0, 0, 0},
    };
    if (!renderer_compute_dispatch(builder->build_pipeline, build_bindings, 3, 16u, 8u, eye_count)) {
        return false;
    }
    RHI_COMPUTE_BINDING reduce_bindings[2] = {
        {0, build_ubo, ubo_offset, ubo_size, 0},
        {1, hiz_ssbo, 0, 0, 0},
    };
    return renderer_compute_dispatch(builder->reduce_pipeline, reduce_bindings, 2, 1u, 1u, eye_count);
}

b8 gpu_cube_culler_create(GPU_CUBE_CULLER* out_culler) {
    if (!out_culler) {
        return false;
    }
    out_culler->pipeline.id = RHI_HANDLE_INVALID_ID;
    out_culler->initialized = false;

    RHI_COMPUTE_PIPELINE_DESC desc = {0};
    desc.name = "gpu_cube_cull";
    desc.shader_path_base = "shaders/builtin.cube_cull.compute";
    desc.entry_point = "main";
    desc.binding_count = 5;
    desc.bindings[0].binding = 0;
    desc.bindings[0].type = RHI_COMPUTE_BINDING_UNIFORM_BUFFER;
    desc.bindings[1].binding = 1;
    desc.bindings[1].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    desc.bindings[2].binding = 2;
    desc.bindings[2].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    desc.bindings[3].binding = 3;
    desc.bindings[3].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    desc.bindings[4].binding = 4;
    desc.bindings[4].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;

    out_culler->pipeline = renderer_compute_pipeline_create(&desc);
    if (!RHI_HANDLE_IS_VALID(out_culler->pipeline)) {
        return false;
    }
    out_culler->initialized = true;
    return true;
}

void gpu_cube_culler_destroy(GPU_CUBE_CULLER* culler) {
    if (!culler) {
        return;
    }
    if (culler->initialized && RHI_HANDLE_IS_VALID(culler->pipeline)) {
        renderer_compute_pipeline_destroy(culler->pipeline);
    }
    culler->pipeline.id = RHI_HANDLE_INVALID_ID;
    culler->initialized = false;
}

b8 gpu_cube_culler_dispatch_slice(
    GPU_CUBE_CULLER* culler,
    RENDER_BUFFER* cull_ubo,
    u64 cull_offset,
    u64 cull_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* hiz_ssbo,
    u32 cube_count) {
    if (!culler || !culler->initialized || !RHI_HANDLE_IS_VALID(culler->pipeline)) {
        return false;
    }
    if (!cull_ubo || !instances_ssbo || !indirect_buf || !visible_indices_ssbo || !hiz_ssbo) {
        return false;
    }
    if (cube_count == 0) {
        return true;
    }

    RHI_COMPUTE_BINDING bindings[5] = {
        {0, cull_ubo, cull_offset, cull_size, 0},
        {1, instances_ssbo, 0, 0, 0},
        {2, indirect_buf, indirect_offset, indirect_size, 0},
        {3, visible_indices_ssbo, 0, 0, 0},
        {4, hiz_ssbo, 0, 0, 0},
    };
    u32 groups_x = (cube_count + GPU_DRIVEN_CULL_WORKGROUP_SIZE - 1u) / GPU_DRIVEN_CULL_WORKGROUP_SIZE;
    return renderer_compute_dispatch(culler->pipeline, bindings, 5, groups_x, 1, 1);
}

void gpu_cube_unit_mesh_get(
    const f32** out_vertices,
    u32* out_vertex_bytes,
    const u32** out_indices,
    u32* out_index_bytes) {
    static const f32 unit_cube_verts[24 * 6] = {
        // +Z front
        -0.5f, -0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
         0.5f, -0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
        -0.5f,  0.5f,  0.5f,  0.0f,  0.0f,  1.0f,
        // -Z back
         0.5f, -0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        -0.5f, -0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        -0.5f,  0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
         0.5f,  0.5f, -0.5f,  0.0f,  0.0f, -1.0f,
        // +X right
         0.5f, -0.5f,  0.5f,  1.0f,  0.0f,  0.0f,
         0.5f, -0.5f, -0.5f,  1.0f,  0.0f,  0.0f,
         0.5f,  0.5f, -0.5f,  1.0f,  0.0f,  0.0f,
         0.5f,  0.5f,  0.5f,  1.0f,  0.0f,  0.0f,
        // -X left
        -0.5f, -0.5f, -0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f, -0.5f,  0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f,  0.5f,  0.5f, -1.0f,  0.0f,  0.0f,
        -0.5f,  0.5f, -0.5f, -1.0f,  0.0f,  0.0f,
        // +Y top
        -0.5f,  0.5f,  0.5f,  0.0f,  1.0f,  0.0f,
         0.5f,  0.5f,  0.5f,  0.0f,  1.0f,  0.0f,
         0.5f,  0.5f, -0.5f,  0.0f,  1.0f,  0.0f,
        -0.5f,  0.5f, -0.5f,  0.0f,  1.0f,  0.0f,
        // -Y bottom
        -0.5f, -0.5f, -0.5f,  0.0f, -1.0f,  0.0f,
         0.5f, -0.5f, -0.5f,  0.0f, -1.0f,  0.0f,
         0.5f, -0.5f,  0.5f,  0.0f, -1.0f,  0.0f,
        -0.5f, -0.5f,  0.5f,  0.0f, -1.0f,  0.0f,
    };
    static const u32 unit_cube_indices[36] = {
         0,  1,  2,   0,  2,  3,
         4,  5,  6,   4,  6,  7,
         8,  9, 10,   8, 10, 11,
        12, 13, 14,  12, 14, 15,
        16, 17, 18,  16, 18, 19,
        20, 21, 22,  20, 22, 23,
    };
    if (out_vertices) *out_vertices = unit_cube_verts;
    if (out_vertex_bytes) *out_vertex_bytes = (u32)sizeof(unit_cube_verts);
    if (out_indices) *out_indices = unit_cube_indices;
    if (out_index_bytes) *out_index_bytes = (u32)sizeof(unit_cube_indices);
}
//END GPU-driven culling API
