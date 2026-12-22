#version 450
// Keep in step with uibox_shader.wgsl.

layout(location = 0) out vec4 out_color;

layout(set = 1, binding = 0) uniform local_uniform_object {
    vec4 diffuse_color;
} object_ubo;

layout(set = 1, binding = 1) uniform sampler2D diffuse_sampler;

layout(location = 0) in struct dto {
    vec2 tex_coord;
    vec4 color;
    vec4 rect;
    vec4 params;
    vec4 border_color;
} in_dto;

// Signed distance to a rounded rectangle centred on the origin: negative inside.
float rounded_box_distance(vec2 p, vec2 half_size, float radius) {
    vec2 q = abs(p) - half_size + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
    // Sample in uniform control flow, then pick the output by mode.
    vec4 texel = texture(diffuse_sampler, in_dto.tex_coord);
    int mode = int(in_dto.params.z + 0.5);
    if (mode == 1) {
        // Glyph: coverage in the atlas alpha.
        out_color = vec4(in_dto.color.rgb, in_dto.color.a * texel.a);
    } else if (mode == 2) {
        // Image.
        out_color = in_dto.color * texel;
    } else {
        // Box: rounded rectangle, antialiased over one pixel, with an inner border.
        float d = rounded_box_distance(in_dto.rect.xy, in_dto.rect.zw, in_dto.params.x);
        float coverage = clamp(0.5 - d, 0.0, 1.0);
        vec4 fill = in_dto.color;
        float border = in_dto.params.y;
        if (border > 0.0) {
            float inside = clamp(0.5 - (d + border), 0.0, 1.0);
            fill = mix(in_dto.border_color, in_dto.color, inside);
        }
        out_color = vec4(fill.rgb, fill.a * coverage);
    }
}
