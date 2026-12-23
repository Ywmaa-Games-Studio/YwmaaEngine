#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_texcoord;
layout(location = 3) in vec4 in_color;
layout(location = 4) in vec3 in_tangent;

layout(location = 0) out int out_mode;

layout(location = 1) out struct dto {
    vec4 ambient;
    vec2 tex_coord;
    vec3 normal;
    vec3 view_position;
    vec3 frag_position;
    vec4 color;
    vec3 tangent;
    float view_depth;
} out_dto;

layout(location = 9) flat out uint out_draw_id;

struct directional_light {
    vec4 color;
    vec4 direction;
};

struct point_light {
    vec4 color;
    vec4 position;
    vec4 params; // x = constant_f, y = linear, z = quadratic, w = padding
};

const int MAX_POINT_LIGHTS = 10;

layout(set = 0, binding = 0, std140) uniform mdi_global_uniform_object {
    mat4 projection;
    mat4 view;
    mat4 light_space_0;
    mat4 light_space_1;
    mat4 light_space_2;
    mat4 light_space_3;
    vec4 cascade_splits;
    vec4 ambient_color;
    vec3 view_position;
    int mode;
    vec4 pbr_params;
    directional_light dir_light;
    point_light p_lights[MAX_POINT_LIGHTS];
    int num_p_lights;
    float pad0;
    float pad1;
    float pad2;
} global_ubo;

struct mdi_draw_data {
    mat4 model;
    vec4 diffuse_color;
    uint diffuse_tex;
    uint specular_tex;
    uint normal_tex;
    float shininess;
};

layout(set = 0, binding = 6, std430) readonly buffer mdi_draw_buffer {
    mdi_draw_data draws[];
};

void main() {
    uint draw_id = uint(gl_InstanceIndex);
    mdi_draw_data draw = draws[draw_id];

    out_dto.tex_coord = in_texcoord;
    out_dto.color = in_color;
    out_dto.frag_position = vec3(draw.model * vec4(in_position, 1.0));
    mat3 m3_model = mat3(draw.model);
    out_dto.normal = normalize(m3_model * in_normal);
    out_dto.tangent = normalize(m3_model * in_tangent);

    out_dto.ambient = global_ubo.ambient_color;
    out_dto.view_position = global_ubo.view_position;
    out_dto.view_depth = -(global_ubo.view * vec4(out_dto.frag_position, 1.0)).z;
    gl_Position = global_ubo.projection * global_ubo.view * draw.model * vec4(in_position, 1.0);
    out_mode = global_ubo.mode;
    out_draw_id = draw_id;
}
