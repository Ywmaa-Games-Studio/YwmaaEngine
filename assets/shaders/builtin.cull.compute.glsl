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
    mat4 prev_view_proj;
    uint hiz_enabled;
    uint hiz_slot_offset_floats;
    uint hiz_width;
    uint hiz_height;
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

layout(set = 0, binding = 5, std430) readonly buffer hiz_pyramid_buffer {
    float hiz_data[];
};

const uint HIZ_MIP_OFFSETS[9] = uint[9](
    0u, 32768u, 40960u, 43008u, 43520u, 43648u, 43680u, 43688u, 43690u
);

bool aabb_visible_hiz(vec3 center, vec3 half_extents) {
    if (frustum.hiz_enabled == 0u) {
        return true;
    }
    vec2 min_uv = vec2(1e9);
    vec2 max_uv = vec2(-1e9);
    float min_z = 1.0;

    for (int i = 0; i < 8; ++i) {
        vec3 s = vec3(
            (i & 1) != 0 ? 1.0 : -1.0,
            (i & 2) != 0 ? 1.0 : -1.0,
            (i & 4) != 0 ? 1.0 : -1.0
        );
        vec4 clip = frustum.prev_view_proj * vec4(center + s * half_extents, 1.0);
        if (clip.w <= 0.001 || clip.z < 0.0) {
            return true;
        }
        vec3 ndc = clip.xyz / clip.w;
        vec2 uv = vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        min_uv = min(min_uv, uv);
        max_uv = max(max_uv, uv);
        min_z = min(min_z, ndc.z);
    }

    if (min_uv.x < 0.0 || min_uv.y < 0.0 || max_uv.x > 1.0 || max_uv.y > 1.0) {
        return true;
    }

    float rect_w = (max_uv.x - min_uv.x) * float(frustum.hiz_width);
    float rect_h = (max_uv.y - min_uv.y) * float(frustum.hiz_height);
    int mip = clamp(int(ceil(log2(max(max(rect_w, rect_h), 1.0)))), 0, 8);
    uint mw = max(frustum.hiz_width >> uint(mip), 1u);
    uint mh = max(frustum.hiz_height >> uint(mip), 1u);
    uint mip_base = frustum.hiz_slot_offset_floats + HIZ_MIP_OFFSETS[mip];

    uint x0 = min(uint(max(floor(min_uv.x * float(mw)), 0.0)), mw - 1u);
    uint y0 = min(uint(max(floor(min_uv.y * float(mh)), 0.0)), mh - 1u);
    uint x1 = min(uint(max(floor(max_uv.x * float(mw)), 0.0)), mw - 1u);
    uint y1 = min(uint(max(floor(max_uv.y * float(mh)), 0.0)), mh - 1u);

    float max_hi_z = max(
        max(hiz_data[mip_base + y0 * mw + x0], hiz_data[mip_base + y0 * mw + x1]),
        max(hiz_data[mip_base + y1 * mw + x0], hiz_data[mip_base + y1 * mw + x1])
    );
    return !(min_z > max_hi_z + 0.0005);
}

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
    if (!aabb_visible_hiz(center, half_extents)) {
        return;
    }

    gpu_draw_bucket bucket = buckets[inst.bucket_index];
    uint local_slot = atomicAdd(commands[inst.bucket_index].instance_count, 1u);
    if (local_slot < bucket.max_instances) {
        visible_indices[bucket.first_instance + local_slot] = idx;
    }
}
