// Averages 4x4 pixels of the ambient occlusion, which has a pattern of that size, but not across edges of objects.

struct VertexInput {
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) texcoord: vec2f,
};

struct global_uniform_object {
    // x: how much further away, as a share of the distance, something can be and still count as the same surface
    settings: vec4f,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var source_sampler: sampler;
#ifdef MULTIVIEW
@group(1) @binding(1) var source_texture: texture_2d_array<f32>;  // One layer per eye.
#else
@group(1) @binding(1) var source_texture: texture_2d<f32>;
#endif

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
#endif
    let texel = 1.0 / vec2f(textureDimensions(source_texture));
    let corner = floor(in.position.xy) * texel;
#ifdef MULTIVIEW
    let center = textureLoad(source_texture, vec2i(in.position.xy), eye, 0).xy;
#else
    let center = textureLoad(source_texture, vec2i(in.position.xy), 0).xy;
#endif
    var light = center.x * 0.01;
    var total = 0.01;
    for (var i = 0; i < 4; i++) {
        // Four pixels at once, around the corner between them.
        let uv = corner + vec2f(f32(i & 1) * 2.0 - 1.0, f32(i >> 1u) * 2.0 - 1.0) * texel;
#ifdef MULTIVIEW
        let lights = textureGather(0, source_texture, source_sampler, uv, eye);
        let distances = textureGather(1, source_texture, source_sampler, uv, eye);
#else
        let lights = textureGather(0, source_texture, source_sampler, uv);
        let distances = textureGather(1, source_texture, source_sampler, uv);
#endif
        let weights = clamp(vec4f(1.0) - abs(distances - vec4f(center.y)) / (global_ubo.settings.x * center.y), vec4f(0.0), vec4f(1.0));
        light += dot(lights, weights);
        total += dot(weights, vec4f(1.0));
    }
    return vec4f(light / total, center.y, 0.0, 1.0);
}
