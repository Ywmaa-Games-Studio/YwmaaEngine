#include "gpu_driven.h"

#include "math/ymath.h"
#include "renderer/renderer_frontend.h"

//START GPU-driven culling API
void gpu_driven_frustum_pack(
    const Frustum* frustum,
    u32 instance_count,
    u32 bucket_count,
    GPU_FRUSTUM_UNIFORM* out_uniform) {
    if (!frustum || !out_uniform) {
        return;
    }
    for (u32 i = 0; i < 6; ++i) {
        out_uniform->planes[i].x = frustum->sides[i].normal.x;
        out_uniform->planes[i].y = frustum->sides[i].normal.y;
        out_uniform->planes[i].z = frustum->sides[i].normal.z;
        out_uniform->planes[i].w = frustum->sides[i].distance;
    }
    out_uniform->instance_count = instance_count;
    out_uniform->bucket_count = bucket_count;
    out_uniform->pad0 = 0;
    out_uniform->pad1 = 0;
}

b8 gpu_driven_aabb_in_frustum(
    const GPU_FRUSTUM_UNIFORM* frustum,
    Vector3 center,
    Vector3 half_extents) {
    if (!frustum) {
        return false;
    }
    for (u32 i = 0; i < 6; ++i) {
        Vector4 p = frustum->planes[i];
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

u32 gpu_driven_cull_cpu(
    const GPU_FRUSTUM_UNIFORM* frustum,
    const GPU_INSTANCE_DATA* instances,
    u32 instance_count,
    const GPU_DRAW_BUCKET* buckets,
    u32 bucket_count,
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* out_commands,
    u32* out_visible_indices,
    u32 max_visible_indices) {
    if (!frustum || !buckets || !out_commands) {
        return 0;
    }

    for (u32 b = 0; b < bucket_count; ++b) {
        out_commands[b].index_count = buckets[b].index_count;
        out_commands[b].instance_count = 0;
        out_commands[b].first_index = buckets[b].first_index;
        out_commands[b].vertex_offset = buckets[b].vertex_offset;
        out_commands[b].first_instance = buckets[b].first_instance;
    }

    if (!instances || instance_count == 0) {
        return 0;
    }

    u32 total_visible = 0;
    for (u32 i = 0; i < instance_count; ++i) {
        const GPU_INSTANCE_DATA* inst = &instances[i];
        const u32 required_flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
        if ((inst->flags & required_flags) != required_flags) {
            continue;
        }
        if (inst->bucket_index >= bucket_count) {
            continue;
        }

        Vector3 center = {{{
            inst->bounds_center_radius.x,
            inst->bounds_center_radius.y,
            inst->bounds_center_radius.z}}};
        Vector3 half_extents = {{{
            inst->bounds_extents_pad.x,
            inst->bounds_extents_pad.y,
            inst->bounds_extents_pad.z}}};

        if (!gpu_driven_aabb_in_frustum(frustum, center, half_extents)) {
            continue;
        }

        const GPU_DRAW_BUCKET* bucket = &buckets[inst->bucket_index];
        RHI_DRAW_INDEXED_INDIRECT_COMMAND* cmd = &out_commands[inst->bucket_index];
        if (cmd->instance_count >= bucket->max_instances) {
            continue;
        }
        u32 write_idx = bucket->first_instance + cmd->instance_count;
        if (out_visible_indices && write_idx < max_visible_indices) {
            out_visible_indices[write_idx] = i;
        }
        cmd->instance_count++;
        total_visible++;
    }

    return total_visible;
}

#define GPU_DRIVEN_CULL_WORKGROUP_SIZE 64u

b8 gpu_driven_culler_create(GPU_DRIVEN_CULLER* out_culler) {
    if (!out_culler) {
        return false;
    }
    out_culler->pipeline.id = RHI_HANDLE_INVALID_ID;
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
    desc.bindings[2].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    desc.bindings[3].binding = 3;
    desc.bindings[3].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    desc.bindings[4].binding = 4;
    desc.bindings[4].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;

    out_culler->pipeline = renderer_compute_pipeline_create(&desc);
    if (!RHI_HANDLE_IS_VALID(out_culler->pipeline)) {
        return false;
    }
    out_culler->initialized = true;
    return true;
}

void gpu_driven_culler_destroy(GPU_DRIVEN_CULLER* culler) {
    if (!culler) {
        return;
    }
    if (culler->initialized && RHI_HANDLE_IS_VALID(culler->pipeline)) {
        renderer_compute_pipeline_destroy(culler->pipeline);
    }
    culler->pipeline.id = RHI_HANDLE_INVALID_ID;
    culler->initialized = false;
}

b8 gpu_driven_culler_dispatch_slice(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* frustum_ubo,
    u64 frustum_offset,
    u64 frustum_size,
    RENDER_BUFFER* instances_ssbo,
    u64 instances_offset,
    u64 instances_size,
    RENDER_BUFFER* buckets_ssbo,
    u64 buckets_offset,
    u64 buckets_size,
    RENDER_BUFFER* indirect_buf,
    u64 indirect_offset,
    u64 indirect_size,
    RENDER_BUFFER* visible_indices_ssbo,
    u64 visible_offset,
    u64 visible_size,
    u32 instance_count) {
    if (!culler || !culler->initialized || !RHI_HANDLE_IS_VALID(culler->pipeline)) {
        return false;
    }
    if (!frustum_ubo || !instances_ssbo || !buckets_ssbo || !indirect_buf || !visible_indices_ssbo) {
        return false;
    }
    if (instance_count == 0) {
        return true;
    }

    RHI_COMPUTE_BINDING bindings[5] = {
        {0, frustum_ubo, frustum_offset, frustum_size},
        {1, instances_ssbo, instances_offset, instances_size},
        {2, buckets_ssbo, buckets_offset, buckets_size},
        {3, indirect_buf, indirect_offset, indirect_size},
        {4, visible_indices_ssbo, visible_offset, visible_size},
    };
    u32 groups_x = (instance_count + GPU_DRIVEN_CULL_WORKGROUP_SIZE - 1u) / GPU_DRIVEN_CULL_WORKGROUP_SIZE;
    return renderer_compute_dispatch(culler->pipeline, bindings, 5, groups_x, 1, 1);
}

b8 gpu_driven_culler_dispatch(
    GPU_DRIVEN_CULLER* culler,
    RENDER_BUFFER* frustum_ubo,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* buckets_ssbo,
    RENDER_BUFFER* indirect_buf,
    RENDER_BUFFER* visible_indices_ssbo,
    u32 instance_count) {
    return gpu_driven_culler_dispatch_slice(
        culler,
        frustum_ubo, 0, 0,
        instances_ssbo, 0, 0,
        buckets_ssbo, 0, 0,
        indirect_buf, 0, 0,
        visible_indices_ssbo, 0, 0,
        instance_count);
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
    desc.binding_count = 4;
    desc.bindings[0].binding = 0;
    desc.bindings[0].type = RHI_COMPUTE_BINDING_UNIFORM_BUFFER;
    desc.bindings[1].binding = 1;
    desc.bindings[1].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    desc.bindings[2].binding = 2;
    desc.bindings[2].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;
    desc.bindings[3].binding = 3;
    desc.bindings[3].type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE;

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
    u32 cube_count) {
    if (!culler || !culler->initialized || !RHI_HANDLE_IS_VALID(culler->pipeline)) {
        return false;
    }
    if (!cull_ubo || !instances_ssbo || !indirect_buf || !visible_indices_ssbo) {
        return false;
    }
    if (cube_count == 0) {
        return true;
    }

    RHI_COMPUTE_BINDING bindings[4] = {
        {0, cull_ubo, cull_offset, cull_size},
        {1, instances_ssbo, 0, 0},
        {2, indirect_buf, indirect_offset, indirect_size},
        {3, visible_indices_ssbo, 0, 0},
    };
    u32 groups_x = (cube_count + GPU_DRIVEN_CULL_WORKGROUP_SIZE - 1u) / GPU_DRIVEN_CULL_WORKGROUP_SIZE;
    return renderer_compute_dispatch(culler->pipeline, bindings, 4, groups_x, 1, 1);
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
