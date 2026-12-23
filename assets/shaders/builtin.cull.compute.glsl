#version 450

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

const uint GPU_INSTANCE_FLAG_ACTIVE = 1u;
const uint GPU_INSTANCE_FLAG_VISIBLE = 2u;

struct gpu_instance_data {
    mat4 model;
    vec4 bounds_center_radius;
    vec4 bounds_extents_pad;
    uint bucket_index;
    uint unique_id;
    uint flags;
    uint pad;
};

struct gpu_draw_bucket {
    uint index_count;
    uint first_index;
    int vertex_offset;
    uint first_instance;
    uint max_instances;
};

struct draw_indexed_indirect_command {
    uint index_count;
    uint instance_count;
    uint first_index;
    int vertex_offset;
    uint first_instance;
};

layout(set = 0, binding = 0, std140) uniform frustum_uniform_block {
    vec4 planes[6];
    uint instance_count;
    uint bucket_count;
    uint pad0;
    uint pad1;
} frustum;

layout(set = 0, binding = 1, std430) readonly buffer instance_buffer {
    gpu_instance_data instances[];
};

layout(set = 0, binding = 2, std430) readonly buffer bucket_buffer {
    gpu_draw_bucket buckets[];
};

layout(set = 0, binding = 3, std430) buffer indirect_buffer {
    draw_indexed_indirect_command commands[];
};

layout(set = 0, binding = 4, std430) buffer visible_index_buffer {
    uint visible_indices[];
};

bool aabb_in_frustum(vec3 center, vec3 half_extents) {
    for (int i = 0; i < 6; ++i) {
        vec4 p = frustum.planes[i];
        float dist = dot(p.xyz, center) - p.w;
        float r = dot(abs(p.xyz), half_extents);
        if (dist < -r) {
            return false;
        }
    }
    return true;
}

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= frustum.instance_count) {
        return;
    }

    gpu_instance_data inst = instances[idx];
    uint required_flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
    if ((inst.flags & required_flags) != required_flags) {
        return;
    }
    if (inst.bucket_index >= frustum.bucket_count) {
        return;
    }

    vec3 center = inst.bounds_center_radius.xyz;
    vec3 half_extents = inst.bounds_extents_pad.xyz;
    if (!aabb_in_frustum(center, half_extents)) {
        return;
    }

    gpu_draw_bucket bucket = buckets[inst.bucket_index];
    uint local_slot = atomicAdd(commands[inst.bucket_index].instance_count, 1u);
    if (local_slot < bucket.max_instances) {
        visible_indices[bucket.first_instance + local_slot] = idx;
    }
}
