// The picture of a UI panel on a rectangle in the world, and the beam of a controller that points at it.

struct VertexInput {
    @location(0) position: vec2f,  // -0.5..0.5
#ifdef MULTIVIEW
    @builtin(view_index) eye: u32,
#endif
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) uv: vec2f,  // of the picture, from its top left
#ifdef MULTIVIEW
    @location(1) @interpolate(flat) eye: u32,
#endif
};

struct global_uniform_object {
#ifdef MULTIVIEW
    projection: array<mat4x4<f32>, 2>,
    view: array<mat4x4<f32>, 2>,
#else
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
#endif
};
struct panel_object {
    model: mat4x4<f32>,
    size: vec4f,       // of the picture in pixels, z: 1 for a beam
    pointer_a: vec4f,  // on the picture in pixels, z: radius (0: none), w: 1 when pressed
    pointer_b: vec4f,
    color: vec4f,      // of a beam and the pointers
};
@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
#ifdef VULKAN
var<immediate> panel: panel_object;  // Push constants.
#else
@group(1) @binding(0) var<uniform> panel: panel_object;
#endif
@group(2) @binding(0) var picture_sampler: sampler;
@group(2) @binding(1) var picture: texture_2d<f32>;
@group(2) @binding(2) var world_depth_sampler: sampler;
#ifdef MULTIVIEW
@group(2) @binding(3) var world_depth: texture_depth_2d_array;  // One layer per eye.
#else
@group(2) @binding(3) var world_depth: texture_depth_2d;
#endif

// The rectangle is a little larger than the picture, to smooth its edges.
const margin: f32 = 0.03;

#ifdef MULTIVIEW
// 0 for a panel that the eye sees from behind, so nothing of it is drawn: the CPU only knows that one of the eyes sees it.
// A beam is turned towards the middle between the eyes, which is close enough for both. Turning it here for each eye made it
// vanish for the right one on an NVIDIA driver (RTX 3070), though the same values gave the right result on the CPU.
fn shown_to_eye(view: mat4x4<f32>) -> f32 {
    let view_rotation = mat3x3<f32>(view[0].xyz, view[1].xyz, view[2].xyz);
    let to_eye = -(view[3].xyz * view_rotation) - panel.model[3].xyz;
    return select(0.0, 1.0, panel.size.z > 0.5 || dot(panel.model[2].xyz, to_eye) > 0.0);
}
#endif

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    let position = in.position * (1.0 + 2.0 * margin);
#ifdef MULTIVIEW
    let view = global_ubo.view[in.eye];
    out.position = global_ubo.projection[in.eye] * view * panel.model * vec4f(position * shown_to_eye(view), 0.0, 1.0);
    out.eye = in.eye;
#else
    out.position = global_ubo.projection * global_ubo.view * panel.model * vec4f(position, 0.0, 1.0);
#endif
    out.uv = vec2f(0.5 + position.x, 0.5 - position.y);
    return out;
}

// Adds a dot with a dark rim to the colour, which has its alpha multiplied in.
fn pointer_add(color: vec4f, pointer: vec4f, pixel: vec2f, pixel_size: f32) -> vec4f {
    if (pointer.z <= 0.0) {
        return color;
    }
    let distance = length(pixel - pointer.xy);
    let radius = max(pointer.z * mix(1.0, 0.7, pointer.w), pixel_size * 1.5);
    let rim = radius * 1.35;
    let dot = clamp((radius - distance) / pixel_size + 0.5, 0.0, 1.0);
    let dark = clamp((rim - distance) / pixel_size + 0.5, 0.0, 1.0) * 0.6;
    let inside = mix(vec3f(1.0), panel.color.rgb, pointer.w);
    let rimmed = mix(color, vec4f(0.0, 0.0, 0.0, 1.0), dark);
    return mix(rimmed, vec4f(inside, 1.0), dot);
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

fn display_color(in: VertexOutput) -> vec4f {
    let uv_dx = dpdx(in.uv);
    let uv_dy = dpdy(in.uv);
    let uv_step = max(abs(uv_dx) + abs(uv_dy), vec2f(0.000001));
#ifdef MULTIVIEW
    let world_z = textureLoad(world_depth, vec2i(in.position.xy), in.eye, 0);
#else
    let world_z = textureLoad(world_depth, vec2i(in.position.xy), 0);
#endif
    if (in.position.z > world_z) {
        discard;
    }
    let edge = min(in.uv, vec2f(1.0) - in.uv) / uv_step;
    if (panel.size.z > 0.5) {
        // Beam: brightest in the middle, fading in from the controller at the bottom.
        let across = 1.0 - abs(in.uv.x * 2.0 - 1.0);
        let along = clamp((1.0 - in.uv.y) * 2.0, 0.0, 1.0) * clamp(edge.y + 0.5, 0.0, 1.0);
        return vec4f(panel.color.rgb, panel.color.a * 0.7 * clamp(across, 0.0, 1.0) * along);
    }

    // The picture has no mipmaps: from further away, a screen pixel covers several of its pixels, which would
    // flicker when only one of them was read.
    let texels = max(length(uv_dx * panel.size.xy), length(uv_dy * panel.size.xy));
    var taps = 1;
    if (texels > 1.1) {
        taps = 2;
    }
    if (texels > 3.0) {
        taps = 4;
    }
    var color = vec4f(0.0);
    for (var y = 0; y < taps; y++) {
        for (var x = 0; x < taps; x++) {
            let offset = (vec2f(f32(x), f32(y)) + 0.5) / f32(taps) - 0.5;
            color += textureSampleLevel(picture, picture_sampler, in.uv + uv_dx * offset.x + uv_dy * offset.y, 0.0);
        }
    }
    color /= f32(taps * taps);

    let pixel = in.uv * panel.size.xy;
    color = pointer_add(color, panel.pointer_a, pixel, max(texels, 0.0001));
    color = pointer_add(color, panel.pointer_b, pixel, max(texels, 0.0001));
    // Blending multiplies the alpha in again.
    let coverage = clamp(edge.x + 0.5, 0.0, 1.0) * clamp(edge.y + 0.5, 0.0, 1.0);
    return vec4f(color.rgb / max(color.a, 0.001), color.a * coverage);
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    return target_color(display_color(in));
}
