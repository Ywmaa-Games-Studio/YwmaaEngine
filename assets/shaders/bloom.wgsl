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
    // x = mode (0 = bright-pass + downsample, 1 = blur)
    // y, z = distance of the four samples from the center
    pass_params: vec4f,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var source_sampler: sampler;
#ifdef MULTIVIEW
@group(2) @binding(1) var source_texture: texture_2d_array<f32>;  // One layer per eye.
#else
@group(2) @binding(1) var source_texture: texture_2d<f32>;
#endif

fn sample_hdr(uv: vec2f, eye: u32) -> vec3f {
#ifdef MULTIVIEW
    let color = textureSample(source_texture, source_sampler, uv, eye);
#else
    let color = textureSample(source_texture, source_sampler, uv);
#endif
    return clamp(color.rgb, vec3f(0.0), vec3f(65000.0));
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
#ifdef MULTIVIEW
fn fs_main(in: VertexOutput, @builtin(view_index) eye: u32) -> @location(0) vec4f {
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let eye = 0u;
#endif
    let bright_only = object_ubo.pass_params.x < 0.5;
    let step_uv = object_ubo.pass_params.yz;
    var offsets = array<vec2f, 4>(vec2f(-1.0, -1.0), vec2f(1.0, -1.0), vec2f(-1.0, 1.0), vec2f(1.0, 1.0));

    var result = vec3f(0.0);
    for (var i = 0; i < 4; i++) {
        var color = sample_hdr(in.texcoord + offsets[i] * step_uv, eye);
        if (bright_only) {
            color = bright_pass_soft(color, global_ubo.bloom_settings.x, global_ubo.bloom_settings.y);
        }
        result += 0.25 * color;
    }

    return vec4f(clamp(result, vec3f(0.0), vec3f(65000.0)), 1.0);
}
