#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;

layout(location = 0) out vec3 out_normal;
layout(location = 1) out vec3 out_color;
layout(location = 2) out float out_dist;

struct gpu_cube_instance {
    vec4 pos_scale;
    vec4 color_phase;
};

layout(set = 0, binding = 0, std140) uniform cube_draw_uniform_block {
    mat4 view_proj;
    vec4 light_dir;
    vec4 light_color;
    vec4 ambient_color;
    vec4 camera_pos_time;
} u_draw;

layout(set = 0, binding = 1, std430) readonly buffer cube_instance_buffer {
    gpu_cube_instance instances[];
};

layout(set = 0, binding = 2, std430) readonly buffer cube_visible_index_buffer {
    uint visible_indices[];
};

void main() {
    uint cube_idx = visible_indices[uint(gl_InstanceIndex)];
    gpu_cube_instance inst = instances[cube_idx];
    vec3 world_pos = inst.pos_scale.xyz + in_position * (inst.pos_scale.w * 2.0);
    gl_Position = u_draw.view_proj * vec4(world_pos, 1.0);
    out_normal = in_normal;
    out_color = inst.color_phase.rgb;
    out_dist = length(world_pos - u_draw.camera_pos_time.xyz);
}
