#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_texcoord;
layout(location = 3) in vec4 in_color;
layout(location = 4) in vec3 in_tangent;

layout(set = 0, binding = 0, std430) readonly buffer shadow_model_buffer {
    mat4 models[];
};

layout(push_constant) uniform push_constants {
    mat4 light_space;
} u_push;

void main() {
    gl_Position = u_push.light_space * models[uint(gl_InstanceIndex)] * vec4(in_position, 1.0);
}
