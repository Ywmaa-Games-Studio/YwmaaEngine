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
    // x = exposure, y = gamma (1.0 disables extra pow), z = mode (0=ACES, 1=Reinhard, 2=passthrough), w = bloom_intensity
    params: vec4f,
};

#ifdef MULTIVIEW
// One layer per eye.
alias picture = texture_2d_array<f32>;
#else
alias picture = texture_2d<f32>;
#endif

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var hdr_sampler: sampler;
@group(1) @binding(1) var hdr_texture: picture;
@group(1) @binding(2) var bloom_sampler: sampler;
@group(1) @binding(3) var bloom_texture: picture;

fn tonemap_aces(x: vec3f) -> vec3f {
    let a = 2.51;
    let b = 0.03;
    let c = 2.43;
    let d = 0.59;
    let e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3f(0.0), vec3f(1.0));
}

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    out.texcoord = in.texcoord;
    out.position = vec4f(in.position, 0.0, 1.0);
    return out;
}

#ifdef SRGB_TARGET
// Colours here are ready for the display (sRGB). The GPU converts what is written to an sRGB image, as headsets have, from
// linear light to that, so undo it before.
fn target_color(color: vec4f) -> vec4f {
    let c = clamp(color.rgb, vec3f(0.0), vec3f(1.0));
    return vec4f(select(pow((c + 0.055) / 1.055, vec3f(2.4)), c / 12.92, c <= vec3f(0.04045)), color.a);
}
#else
fn target_color(color: vec4f) -> vec4f {
    return color;
}
#endif

@fragment
#ifdef MULTIVIEW
fn fs_main(in: VertexOutput, @builtin(view_index) eye: u32) -> @location(0) vec4f {
    let hdr_color = textureSample(hdr_texture, hdr_sampler, in.texcoord, eye);
    let bloom_color = textureSample(bloom_texture, bloom_sampler, in.texcoord, eye);
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let hdr_color = textureSample(hdr_texture, hdr_sampler, in.texcoord);
    let bloom_color = textureSample(bloom_texture, bloom_sampler, in.texcoord);
#endif
    var hdr = clamp(hdr_color.rgb, vec3f(0.0), vec3f(65000.0));
    let bloom = clamp(bloom_color.rgb, vec3f(0.0), vec3f(65000.0));
    hdr += bloom * global_ubo.params.w;
    let exposure = global_ubo.params.x;
    let gamma = global_ubo.params.y;
    let mode = i32(global_ubo.params.z + 0.5);

    var mapped = hdr * exposure;
    if (mode == 0) {
        mapped = tonemap_aces(mapped);
    } else if (mode == 1) {
        mapped = mapped / (mapped + vec3f(1.0));
    } else {
        mapped = clamp(mapped, vec3f(0.0), vec3f(1.0));
    }

    if (gamma > 0.0 && abs(gamma - 1.0) > 0.001) {
        mapped = pow(max(mapped, vec3f(0.0)), vec3f(1.0 / gamma));
    }

    return target_color(vec4f(mapped, 1.0));
}
