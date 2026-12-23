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

    uint slot = atomicAdd(cmd.instance_count, 1u);
    if (slot < u_cull.cube_count) {
        visible_indices[slot] = idx;
    }
}
