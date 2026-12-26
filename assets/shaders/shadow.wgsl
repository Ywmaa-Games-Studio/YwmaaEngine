// Shadow casters, only their depth. CUTOUT: with a pixel shader that leaves the holes of cutout materials open. Other
// casters don't have one, because that is a lot faster.

struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) texcoord: vec2f,
    @location(3) color: vec4f,
    @location(4) tangent: vec3f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
#ifdef CUTOUT
    @location(0) tex_coord: vec2f,
#ifdef MDI
    @location(1) @interpolate(flat) material: u32,
#endif
#endif
};

#ifdef MDI
// Multi-draw: the first instance of each indirect command selects the object. Same buffer as draw_data in shader.wgsl.
struct draw_data {
    model: mat4x4<f32>,
    material: u32,
};
struct push_constants {
    light_space: mat4x4<f32>,
};
var<immediate> push: push_constants;
@group(0) @binding(0) var<storage, read> draws: array<draw_data>;
#ifdef CUTOUT
@group(0) @binding(1) var<storage, read> material_buffer: array<vec4u>;
@group(1) @binding(0) var bindless_samplers: binding_array<sampler, 2048>;
@group(1) @binding(1) var bindless_textures: binding_array<texture_2d<f32>, 2048>;
#endif

@vertex
fn vs_main(in: VertexInput, @builtin(instance_index) draw_id: u32) -> VertexOutput {
    var out: VertexOutput;
    out.position = push.light_space * draws[draw_id].model * vec4f(in.position, 1.0);
#ifdef CUTOUT
    out.tex_coord = in.texcoord;
    out.material = draws[draw_id].material;
#endif
    return out;
}
#else
struct global_uniform_object {
    light_space: mat4x4<f32>,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
#ifdef VULKAN
struct push_constants {
    model: mat4x4<f32>,
};
var<immediate> model_ubo: push_constants;  // Push constants.
#endif

#ifdef CUTOUT
// MATERIAL_BUILTIN_VALUES in material_system.c.
struct material_values {
    albedo: vec4f,
    unused: array<vec4f, 2>,
    unused_too: vec2f,
    alpha_cutoff: f32,
    flags: u32,
};
struct object_uniform_object {
#ifdef WEBGPU
    model: mat4x4<f32>,
#endif
    material: material_values,
};
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var albedo_sampler: sampler;
@group(2) @binding(1) var albedo_texture: texture_2d<f32>;
#else
#ifdef WEBGPU
struct object_uniform_object {
    model: mat4x4<f32>,
};
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
#endif
#endif

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
#ifdef VULKAN
    let model = model_ubo.model;
#else
    let model = object_ubo.model;
#endif
    out.position = global_ubo.light_space * model * vec4f(in.position, 1.0);
#ifdef CUTOUT
    out.tex_coord = in.texcoord;
#endif
    return out;
}
#endif

#ifdef CUTOUT
@fragment
fn fs_main(in: VertexOutput) {
#ifdef MDI
    let texture = material_buffer[in.material + 4u].x;
    let albedo_alpha = bitcast<f32>(material_buffer[in.material].w);
    let cutoff = bitcast<f32>(material_buffer[in.material + 3u].z);
    let alpha = albedo_alpha * textureSample(bindless_textures[texture], bindless_samplers[texture], in.tex_coord).a;
#else
    let cutoff = object_ubo.material.alpha_cutoff;
    let alpha = object_ubo.material.albedo.a * textureSample(albedo_texture, albedo_sampler, in.tex_coord).a;
#endif
    if (alpha < cutoff) {
        discard;
    }
}
#endif
