#version 450
// Keep in step with uibox_shader.wgsl.

layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_texcoord;
layout(location = 2) in vec4 in_color;
layout(location = 3) in vec4 in_rect;          // xy: position from the box centre, zw: half size
layout(location = 4) in vec4 in_params;        // x: corner radius, y: border width, z: mode
layout(location = 5) in vec4 in_border_color;

layout(set = 0, binding = 0) uniform global_uniform_object {
    mat4 projection;
    mat4 view;
} global_ubo;

layout(push_constant) uniform push_constants {
    mat4 model;  // 64 bytes
} u_push_constants;

layout(location = 0) out struct dto {
    vec2 tex_coord;
    vec4 color;
    vec4 rect;
    vec4 params;
    vec4 border_color;
} out_dto;

void main() {
    out_dto.tex_coord = in_texcoord;
    out_dto.color = in_color;
    out_dto.rect = in_rect;
    out_dto.params = in_params;
    out_dto.border_color = in_border_color;
    gl_Position = global_ubo.projection * global_ubo.view * u_push_constants.model * vec4(in_position, 0.0, 1.0);
}
