// Shadow casters, only their depth. Most need nothing of their material, and have no pixel shader, because that is a lot
// faster. The others have it put in at "@material", as in shader.wgsl:
// MATERIAL: the shader needs the material's values and textures.
// CUTOUT, with MATERIAL: a pixel shader leaves the holes of cutout materials open.
// MOVES, with MATERIAL: the material has a vertex(), which the engine's material_move() calls.

diagnostic(off, derivative_uniformity);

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
    @location(1) world_position: vec3f,
    @location(2) normal: vec3f,
    @location(3) tangent: vec3f,
    @location(4) color: vec4f,
#ifdef MDI
    @location(5) @interpolate(flat) material: u32,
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
#ifdef MATERIAL
    view_position: vec3f,
    time: f32,
#endif
};
var<immediate> push: push_constants;
@group(0) @binding(0) var<storage, read> draws: array<draw_data>;
#ifdef MATERIAL
@group(0) @binding(1) var<storage, read> material_buffer: array<vec4u>;
@group(1) @binding(0) var bindless_samplers: binding_array<sampler, 2048>;
@group(1) @binding(1) var bindless_textures: binding_array<texture_2d<f32>, 2048>;
#endif

@vertex
fn vs_main(in: VertexInput, @builtin(instance_index) draw_id: u32) -> VertexOutput {
    var out: VertexOutput;
#ifdef MOVES
    let moved = material_move(in, draws[draw_id].model, material_load(draws[draw_id].material), push.time);
    out.position = push.light_space * vec4f(moved.position, 1.0);
#else
    out.position = push.light_space * draws[draw_id].model * vec4f(in.position, 1.0);
#endif
#ifdef CUTOUT
#ifdef MOVES
    out = surface_moved(out, moved);
#else
    out = surface_place(out, in, draws[draw_id].model);
#endif
    out.material = draws[draw_id].material;
#endif
    return out;
}
#else
struct global_uniform_object {
    light_space: mat4x4<f32>,
#ifdef MATERIAL
    view_position: vec3f,
    time: f32,
#endif
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
#ifdef VULKAN
struct push_constants {
    // From the object to the light, or from the world with MOVES.
    model: mat4x4<f32>,
#ifdef MATERIAL
    // From the object to the world.
    world: mat4x4<f32>,
#endif
};
var<immediate> model_ubo: push_constants;  // Push constants.
#endif

#ifdef MATERIAL
struct object_uniform_object {
#ifdef WEBGPU
    model: mat4x4<f32>,
    world: mat4x4<f32>,
#endif
    material: material_data,
};
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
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
#ifdef MOVES
#ifdef VULKAN
    let moved = material_move(in, model_ubo.world, material_load(), global_ubo.time);
#else
    let moved = material_move(in, object_ubo.world, material_load(), global_ubo.time);
#endif
    out.position = global_ubo.light_space * model * vec4f(moved.position, 1.0);
#ifdef CUTOUT
    out = surface_moved(out, moved);
#endif
#else
    out.position = global_ubo.light_space * model * vec4f(in.position, 1.0);
#ifdef CUTOUT
#ifdef VULKAN
    out = surface_place(out, in, model_ubo.world);
#else
    out = surface_place(out, in, object_ubo.world);
#endif
#endif
#endif
    return out;
}
#endif

#ifdef MATERIAL

// @material

#ifdef CUTOUT
#ifdef MOVES
fn surface_moved(out: VertexOutput, moved: vertex_result) -> VertexOutput {
    var result = out;
    result.tex_coord = moved.uv;
    result.world_position = moved.position;
    result.normal = normal_or_up(moved.normal);
    result.tangent = normal_or(moved.tangent, vec3f(1.0, 0.0, 0.0));
    result.color = moved.color;
    return result;
}
#endif

fn surface_place(out: VertexOutput, in: VertexInput, model: mat4x4<f32>) -> VertexOutput {
    var result = out;
    let turned = mat3x3<f32>(model[0].xyz, model[1].xyz, model[2].xyz);
    result.tex_coord = in.texcoord;
    result.world_position = (model * vec4f(in.position, 1.0)).xyz;
    result.normal = normalize(turned * in.normal);
    result.tangent = normalize(turned * in.tangent);
    result.color = in.color;
    return result;
}

@fragment
fn fs_main(in: VertexOutput, @builtin(front_facing) is_front: bool) {
#ifdef MDI
    let values = material_load(in.material);
    let view_position = push.view_position;
    let time = push.time;
#else
    let values = material_load();
    let view_position = global_ubo.view_position;
    let time = global_ubo.time;
#endif
    let view_direction = normal_or_up(view_position - in.world_position);
    let input = surface_input(in.tex_coord, in.world_position, in.normal, in.tangent, in.color, view_direction, is_front, time);
    var material = surface(vec3f(1.0), 1.0, normal_or_up(in.normal), 0.0, 1.0, vec3f(0.0), 1.0);
    fragment(input, values, &material);
    if (material.alpha < values.material_alpha_cutoff) {
        discard;
    }
}
#endif
#endif
