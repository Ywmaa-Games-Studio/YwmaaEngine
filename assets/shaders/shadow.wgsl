struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) texcoord: vec2f,
    @location(3) color: vec4f,
    @location(4) tangent: vec3f,
};

#ifdef MDI
// Multi-draw: one model matrix per draw, selected by the first instance of each indirect command.
struct push_constants {
    light_space: mat4x4<f32>,
};
var<immediate> push: push_constants;
@group(0) @binding(0) var<storage, read> models: array<mat4x4<f32>>;

@vertex
fn vs_main(in: VertexInput, @builtin(instance_index) draw_id: u32) -> @builtin(position) vec4f {
    return push.light_space * models[draw_id] * vec4f(in.position, 1.0);
}
#else
struct global_uniform_object {
    light_space: mat4x4<f32>,
};

struct object_uniform_object {
    model: mat4x4<f32>,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
#ifdef VULKAN
var<immediate> object_ubo: object_uniform_object;  // Push constants.
#else
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
#endif

@vertex
fn vs_main(in: VertexInput) -> @builtin(position) vec4f {
    return global_ubo.light_space * object_ubo.model * vec4f(in.position, 1.0);
}
#endif
