struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) color: vec3f,
    @location(1) tex_coord: vec2f,
};

struct global_uniform_object {
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
};
// model is a push constant on Vulkan. WebGPU keeps it in the same buffer as the instance uniforms.
struct object_uniform_object {
#ifdef WEBGPU
    model: mat4x4<f32>,
#endif
    diffuse_color: vec4f,
};
@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
#ifdef VULKAN
struct push_constants {
    model: mat4x4<f32>,
};
var<immediate> model_ubo: push_constants;  // Push constants.
#endif
@group(2) @binding(0) var diffuse_sampler: sampler;
@group(2) @binding(1) var diffuse_texture: texture_2d<f32>;

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
	var out: VertexOutput; // create the output struct

    out.color = vec3f(1.0); // forward the color attribute to the fragment shader

	// Transform position to clip space
#ifdef VULKAN
    let model = model_ubo.model;
#else
    let model = object_ubo.model;
#endif
	let pos = global_ubo.projection * global_ubo.view * model * vec4f(in.position, 0.0, 1.0);
	out.position = pos;

    // Flip the Y-Axis Locally
    out.tex_coord = vec2f(in.texcoord.x, 1.0 - in.texcoord.y);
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
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    return target_color(object_ubo.diffuse_color * textureSample(diffuse_texture, diffuse_sampler, in.tex_coord));
}
