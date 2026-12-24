// UI boxes, glyphs and images.

struct VertexInput {
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
    @location(2) color: vec4f,
    @location(3) rect: vec4f,          // xy: position from the box centre, zw: half size
    @location(4) params: vec4f,        // x: corner radius, y: border width, z: mode
    @location(5) border_color: vec4f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) tex_coord: vec2f,
    @location(1) color: vec4f,
    @location(2) rect: vec4f,
    @location(3) params: vec4f,
    @location(4) border_color: vec4f,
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
    var out: VertexOutput;
#ifdef VULKAN
    let model = model_ubo.model;
#else
    let model = object_ubo.model;
#endif
    out.position = global_ubo.projection * global_ubo.view * model * vec4f(in.position, 0.0, 1.0);
    out.tex_coord = in.texcoord;
    out.color = in.color;
    out.rect = in.rect;
    out.params = in.params;
    out.border_color = in.border_color;
    return out;
}

// 255 / (SDF_EDGE / SDF_RANGE) in ui_font.c: how many texels lie between alpha 0 and 1.
const sdf_range: f32 = 15.9375;

// Signed distance to a rounded rectangle centred on the origin: negative inside.
fn rounded_box_distance(p: vec2f, half_size: vec2f, radius: f32) -> f32 {
    let q = abs(p) - half_size + vec2f(radius);
    return length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - radius;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    // Sample in uniform control flow, then pick the output by mode.
    let texel = textureSample(diffuse_texture, diffuse_sampler, in.tex_coord);
    let texture_size = vec2f(textureDimensions(diffuse_texture));
    let uv_step = fwidth(in.tex_coord) * texture_size;
    let mode = i32(in.params.z + 0.5);
    if (mode == 1) {
        // Glyph: coverage in the atlas alpha.
        return vec4f(in.color.rgb, in.color.a * texel.a);
    }
    if (mode == 3) {
        // Glyph from a distance field: the outline is at 0.5, and the field covers sdf_range texels.
        let texels_per_pixel = max(length(uv_step) * 0.70710678, 0.0001);
        return vec4f(in.color.rgb, in.color.a * clamp((texel.a - 0.50196) * sdf_range / texels_per_pixel + 0.5, 0.0, 1.0));
    }
    if (mode == 2) {
        // Image.
        return in.color * texel;
    }
    // Box: rounded rectangle, antialiased over one pixel, with an inner border.
    let d = rounded_box_distance(in.rect.xy, in.rect.zw, in.params.x);
    let coverage = clamp(0.5 - d, 0.0, 1.0);
    var fill = in.color;
    let border = in.params.y;
    if (border > 0.0) {
        let inside = clamp(0.5 - (d + border), 0.0, 1.0);
        fill = mix(in.border_color, in.color, inside);
    }
    return vec4f(fill.rgb, fill.a * coverage);
}
