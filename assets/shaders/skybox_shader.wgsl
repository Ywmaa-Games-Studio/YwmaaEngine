struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) texcoord: vec2f,
    @location(3) color: vec4f,
    @location(4) tangent: vec3f,
#ifdef MULTIVIEW
    @builtin(view_index) eye: u32,
#endif
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) tex_coord: vec3f,
};

struct global_uniform_object {
#ifdef MULTIVIEW
    projection: array<mat4x4<f32>, 2>,
    view: array<mat4x4<f32>, 2>,
#else
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
#endif
    options: vec4f,  // x: how bright it is
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var cube_sampler: sampler;
@group(1) @binding(1) var cube_texture: texture_cube<f32>;

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
	var out: VertexOutput; // create the output struct

	out.tex_coord = in.position;
#ifdef MULTIVIEW
	out.position = global_ubo.projection[in.eye] * global_ubo.view[in.eye] * vec4(in.position, 1.0);
#else
	out.position = global_ubo.projection * global_ubo.view * vec4(in.position, 1.0);
#endif

	return out;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let color = textureSample(cube_texture, cube_sampler, in.tex_coord);
    return vec4f(color.rgb * global_ubo.options.x, color.a);
}
