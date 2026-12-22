#version 450

layout(location = 0) in vec2 in_texcoord;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform global_uniform_object {
    // x = exposure, y = gamma (1.0 disables extra pow), z = mode (0=ACES, 1=Reinhard, 2=passthrough), w = bloom_intensity
    vec4 params;
} global_ubo;

layout(set = 1, binding = 0) uniform sampler2D samplers[2];

vec3 tonemap_aces(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 hdr = clamp(texture(samplers[0], in_texcoord).rgb, vec3(0.0), vec3(65000.0));
    vec3 bloom = clamp(texture(samplers[1], in_texcoord).rgb, vec3(0.0), vec3(65000.0));
    hdr += bloom * global_ubo.params.w;
    float exposure = global_ubo.params.x;
    float gamma = global_ubo.params.y;
    int mode = int(global_ubo.params.z + 0.5);

    vec3 mapped = hdr * exposure;
    if (mode == 0) {
        mapped = tonemap_aces(mapped);
    } else if (mode == 1) {
        mapped = mapped / (mapped + vec3(1.0));
    } else {
        mapped = clamp(mapped, 0.0, 1.0);
    }

    if (gamma > 0.0 && abs(gamma - 1.0) > 0.001) {
        mapped = pow(max(mapped, vec3(0.0)), vec3(1.0 / gamma));
    }

    out_color = vec4(mapped, 1.0);
}
