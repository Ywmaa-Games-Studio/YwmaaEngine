#version 450

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

struct gpu_cube_instance {
    vec4 pos_scale;
    vec4 color_phase;
};

struct draw_indexed_indirect_command {
    uint index_count;
    uint instance_count;
    uint first_index;
    int vertex_offset;
    uint first_instance;
};

layout(set = 0, binding = 0, std140) uniform cube_cull_uniform_block {
    vec4 planes[6];
    uint cube_count;
    uint pad0;
    uint pad1;
    uint pad2;
    mat4 prev_view_proj;
    uint hiz_enabled;
    uint hiz_slot_offset_floats;
    uint hiz_width;
    uint hiz_height;
} u_cull;

layout(set = 0, binding = 1, std430) readonly buffer cube_instance_buffer {
    gpu_cube_instance instances[];
};

layout(set = 0, binding = 2, std430) buffer cube_indirect_buffer {
    draw_indexed_indirect_command cmd;
};

layout(set = 0, binding = 3, std430) buffer cube_visible_index_buffer {
    uint visible_indices[];
};

layout(set = 0, binding = 4, std430) readonly buffer hiz_pyramid_buffer {
    float hiz_data[];
};

const uint HIZ_MIP_OFFSETS[9] = uint[9](
    0u, 32768u, 40960u, 43008u, 43520u, 43648u, 43680u, 43688u, 43690u
);

bool aabb_visible_hiz(vec3 center, vec3 half_extents) {
    if (u_cull.hiz_enabled == 0u) {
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
        vec4 clip = u_cull.prev_view_proj * vec4(center + s * half_extents, 1.0);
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

    float rect_w = (max_uv.x - min_uv.x) * float(u_cull.hiz_width);
    float rect_h = (max_uv.y - min_uv.y) * float(u_cull.hiz_height);
    int mip = clamp(int(ceil(log2(max(max(rect_w, rect_h), 1.0)))), 0, 8);
    uint mw = max(u_cull.hiz_width >> uint(mip), 1u);
    uint mh = max(u_cull.hiz_height >> uint(mip), 1u);
    uint mip_base = u_cull.hiz_slot_offset_floats + HIZ_MIP_OFFSETS[mip];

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

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_cull.cube_count) {
        return;
    }

    vec4 ps = instances[idx].pos_scale;
    vec3 center = ps.xyz;
    vec3 half_ext = vec3(ps.w);
    for (int i = 0; i < 6; ++i) {
        vec4 p = u_cull.planes[i];
        float dist = dot(p.xyz, center) - p.w;
        float r = dot(abs(p.xyz), half_ext);
        if (dist < -r) {
            return;
        }
    }

    if (!aabb_visible_hiz(center, half_ext)) {
        return;
    }

    uint slot = atomicAdd(cmd.instance_count, 1u);
    if (slot < u_cull.cube_count) {
        visible_indices[slot] = idx;
    }
}
