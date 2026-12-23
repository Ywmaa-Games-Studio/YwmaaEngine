#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_texcoord;
layout(location = 3) in vec4 in_color;
layout(location = 4) in vec3 in_tangent;

layout(location = 0) out int out_mode;

// Data Transfer Object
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

layout(set = 0, binding = 0) uniform global_uniform_object {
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
} global_ubo;

layout(push_constant) uniform push_constants {
	
	// Only guaranteed a total of 128 bytes.
	mat4 model; // 64 bytes
} u_push_constants;

void main() {
	out_dto.tex_coord = in_texcoord;
	out_dto.color = in_color;
	// Fragment position in world space.
	out_dto.frag_position = vec3(u_push_constants.model * vec4(in_position, 1.0));
	// Copy the normal over.
	mat3 m3_model = mat3(u_push_constants.model);
	out_dto.normal = normalize(m3_model * in_normal);
	out_dto.tangent = normalize(m3_model * in_tangent);
	
	out_dto.ambient = global_ubo.ambient_color;
	out_dto.view_position = global_ubo.view_position;
	out_dto.view_depth = -(global_ubo.view * vec4(out_dto.frag_position, 1.0)).z;
	gl_Position = global_ubo.projection * global_ubo.view * u_push_constants.model * vec4(in_position, 1.0);
	out_mode = global_ubo.mode;
}