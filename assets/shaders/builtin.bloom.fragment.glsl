#version 450

layout(location = 0) in vec2 in_texcoord;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform global_uniform_object {
    // x = threshold, y = knee
    vec4 bloom_settings;
} global_ubo;

layout(set = 1, binding = 0) uniform local_uniform_object {
    // x = mode (0 = bright-pass + downsample, 1 = 9-tap separable Gaussian blur)
    // y = dir_x (source texel offset X), z = dir_y (source texel offset Y)
    vec4 pass_params;
} object_ubo;

layout(set = 1, binding = 1) uniform sampler2D source_texture;

vec3 sample_hdr(vec2 uv) {
    return clamp(texture(source_texture, uv).rgb, vec3(0.0), vec3(65000.0));
}

vec3 bright_pass_soft(vec3 color, float threshold, float knee) {
    float brightness = max(color.r, max(color.g, color.b));
    float safe_knee = max(knee, 1e-4);
    float soft = clamp(brightness - threshold + safe_knee, 0.0, 2.0 * safe_knee);
    soft = (soft * soft) / (4.0 * safe_knee);
    float contribution = max(soft, brightness - threshold) / max(brightness, 1e-5);
    return max(color * contribution, vec3(0.0));
}

void main() {
    int mode = int(object_ubo.pass_params.x + 0.5);
    vec2 step_uv = object_ubo.pass_params.yz;

    vec3 result = vec3(0.0);
    if (mode == 0) {
        // 4-tap box downsample around texcoord followed by soft-knee bright extract.
        vec3 s0 = sample_hdr(in_texcoord + vec2(-step_uv.x, -step_uv.y));
        vec3 s1 = sample_hdr(in_texcoord + vec2( step_uv.x, -step_uv.y));
        vec3 s2 = sample_hdr(in_texcoord + vec2(-step_uv.x,  step_uv.y));
        vec3 s3 = sample_hdr(in_texcoord + vec2( step_uv.x,  step_uv.y));
        vec3 avg = 0.25 * (s0 + s1 + s2 + s3);
        result = bright_pass_soft(avg, global_ubo.bloom_settings.x, global_ubo.bloom_settings.y);
    } else {
        // 9-tap separable Gaussian blur.
        const float w0 = 0.2270270;
        const float w1 = 0.1945946;
        const float w2 = 0.1216216;
        const float w3 = 0.0540540;
        const float w4 = 0.0162160;
        result += sample_hdr(in_texcoord) * w0;
        result += (sample_hdr(in_texcoord + step_uv * 1.0) + sample_hdr(in_texcoord - step_uv * 1.0)) * w1;
        result += (sample_hdr(in_texcoord + step_uv * 2.0) + sample_hdr(in_texcoord - step_uv * 2.0)) * w2;
        result += (sample_hdr(in_texcoord + step_uv * 3.0) + sample_hdr(in_texcoord - step_uv * 3.0)) * w3;
        result += (sample_hdr(in_texcoord + step_uv * 4.0) + sample_hdr(in_texcoord - step_uv * 4.0)) * w4;
    }

    out_color = vec4(clamp(result, vec3(0.0), vec3(65000.0)), 1.0);
}
