#include "gpu_driven.h"

#include "math/ymath.h"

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
//END GPU-driven culling API
