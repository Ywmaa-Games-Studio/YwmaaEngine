// Draws each object in a color that is its number, to find out what is under the pointer.
// MATERIAL and MOVES: for materials with a vertex(), which the engine puts in at "@material", as in shader.wgsl.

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
};

struct global_uniform_object {
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
#ifdef MATERIAL
    time: f32,
#endif
};
// model is a push constant on Vulkan. WebGPU keeps it in the same buffer as the instance uniforms. With MATERIAL that is one
// per material and not one per object, so the color is where model is.
struct object_uniform_object {
#ifdef WEBGPU
    model: mat4x4<f32>,
#endif
#ifdef MATERIAL
#ifdef WEBGPU
    id_color: vec4f,
#endif
    material: material_data,
#else
    id_color: vec3f,
#endif
};
@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
#ifdef VULKAN
struct push_constants {
    model: mat4x4<f32>,
#ifdef MATERIAL
    id_color: vec4f,
#endif
};
var<immediate> model_ubo: push_constants;  // Push constants.
#endif

#ifdef MATERIAL

// @material

#endif

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
#ifdef VULKAN
    let model = model_ubo.model;
#else
    let model = object_ubo.model;
#endif
#ifdef MOVES
    let position = vec4f(material_move(in, model, material_load(), global_ubo.time).position, 1.0);
#else
    let position = model * vec4f(in.position, 1.0);
#endif
    out.position = global_ubo.projection * global_ubo.view * position;
    return out;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
#ifdef MATERIAL
#ifdef VULKAN
    return vec4f(model_ubo.id_color.rgb, 1.0);
#else
    return vec4f(object_ubo.id_color.rgb, 1.0);
#endif
#else
    return vec4f(object_ubo.id_color, 1.0);
#endif
}
