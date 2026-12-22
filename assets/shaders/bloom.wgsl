struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) texcoord: vec2f,
};

struct global_uniform_object {
    // x = threshold, y = knee
    bloom_settings: vec4f,
};

struct object_uniform_object {
    // x = mode (0 = bright-pass + downsample, 1 = 9-tap separable Gaussian blur)
    // y = dir_x (source texel offset X), z = dir_y (source texel offset Y)
    pass_params: vec4f,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var source_sampler: sampler;
@group(2) @binding(1) var source_texture: texture_2d<f32>;

fn sample_hdr(uv: vec2f) -> vec3f {
    return clamp(textureSample(source_texture, source_sampler, uv).rgb, vec3f(0.0), vec3f(65000.0));
}

fn bright_pass_soft(color: vec3f, threshold: f32, knee: f32) -> vec3f {
    let brightness = max(color.r, max(color.g, color.b));
    let safe_knee = max(knee, 1e-4);
    var soft = clamp(brightness - threshold + safe_knee, 0.0, 2.0 * safe_knee);
    soft = (soft * soft) / (4.0 * safe_knee);
    let contribution = max(soft, brightness - threshold) / max(brightness, 1e-5);
    return max(color * contribution, vec3f(0.0));
}

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    out.texcoord = in.texcoord;
    out.position = vec4f(in.position, 0.0, 1.0);
    return out;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let mode = i32(object_ubo.pass_params.x + 0.5);
    let step_uv = object_ubo.pass_params.yz;

    var result = vec3f(0.0);
    if (mode == 0) {
        let s0 = sample_hdr(in.texcoord + vec2f(-step_uv.x, -step_uv.y));
        let s1 = sample_hdr(in.texcoord + vec2f( step_uv.x, -step_uv.y));
        let s2 = sample_hdr(in.texcoord + vec2f(-step_uv.x,  step_uv.y));
        let s3 = sample_hdr(in.texcoord + vec2f( step_uv.x,  step_uv.y));
        let avg = 0.25 * (s0 + s1 + s2 + s3);
        result = bright_pass_soft(avg, global_ubo.bloom_settings.x, global_ubo.bloom_settings.y);
    } else {
        let w0: f32 = 0.2270270;
        let w1: f32 = 0.1945946;
        let w2: f32 = 0.1216216;
        let w3: f32 = 0.0540540;
        let w4: f32 = 0.0162160;
        result += sample_hdr(in.texcoord) * w0;
        result += (sample_hdr(in.texcoord + step_uv * 1.0) + sample_hdr(in.texcoord - step_uv * 1.0)) * w1;
        result += (sample_hdr(in.texcoord + step_uv * 2.0) + sample_hdr(in.texcoord - step_uv * 2.0)) * w2;
        result += (sample_hdr(in.texcoord + step_uv * 3.0) + sample_hdr(in.texcoord - step_uv * 3.0)) * w3;
        result += (sample_hdr(in.texcoord + step_uv * 4.0) + sample_hdr(in.texcoord - step_uv * 4.0)) * w4;
    }

    return vec4f(clamp(result, vec3f(0.0), vec3f(65000.0)), 1.0);
}
