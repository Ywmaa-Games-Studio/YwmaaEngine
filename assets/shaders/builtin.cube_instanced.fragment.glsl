#version 450

layout(location = 0) in vec3 in_normal;
layout(location = 1) in vec3 in_color;
layout(location = 2) in float in_dist;

layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0, std140) uniform cube_draw_uniform_block {
    mat4 view_proj;
    vec4 light_dir;
    vec4 light_color;
    vec4 ambient_color;
    vec4 camera_pos_time;
} u_draw;

void main() {
    vec3 n = normalize(in_normal);
    vec3 l = normalize(-u_draw.light_dir.xyz);
    float ndotl = max(dot(n, l), 0.0);
    float hemi = n.y * 0.5 + 0.5;
    vec3 ambient = mix(vec3(0.08, 0.09, 0.12), vec3(0.32, 0.36, 0.44), hemi) * u_draw.ambient_color.rgb;
    vec3 lit = in_color * (ambient + u_draw.light_color.rgb * ndotl * 1.15);
    float fog = clamp((in_dist - 120.0) / 520.0, 0.0, 0.72);
    vec3 fog_color = vec3(0.14, 0.18, 0.24);
    out_color = vec4(mix(lit, fog_color, fog), 1.0);
}
