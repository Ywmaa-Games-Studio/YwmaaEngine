// Lines in the world with a width in pixels. Every line comes as four equal vertices (DEBUG_LINE_VERTEX), which are spread
// here to a rectangle on the screen. After tonemapping, so what is in front of a line is found in the world's depth buffer.

struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) start: vec3f,
    @location(1) color: u32,
    @location(2) end: vec3f,
    @location(3) style: u32,
#ifdef MULTIVIEW
    @builtin(view_index) eye: u32,
#endif
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) color: vec4f,
    @location(1) @interpolate(linear) across: f32,  // pixels from the middle of the line
    @location(2) @interpolate(flat) half_width: f32,
    @location(3) @interpolate(flat) overlay: u32,
#ifdef MULTIVIEW
    @location(4) @interpolate(flat) eye: u32,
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
    screen: vec4f,  // xy: size in pixels
};
@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var world_depth_sampler: sampler;
#ifdef MULTIVIEW
@group(1) @binding(1) var world_depth: texture_depth_2d_array;  // One layer per eye.
#else
@group(1) @binding(1) var world_depth: texture_depth_2d;
#endif

// A little closer to the eye than it is, so that lines on a surface aren't half hidden by it. With a perspective, moving
// towards the eye doesn't change where on the screen a point is.
fn clip_position(position: vec3f, view: mat4x4<f32>, projection: mat4x4<f32>) -> vec4f {
    // A very long lens is far away from everything, so that it would be much.
    let closer = 1.0 - 0.002 * min(1.0, 4.0 / abs(projection[1][1]));
    let seen = (view * vec4f(position, 1.0)).xyz;
    let sideways = select(1.0, closer, projection[2][3] != 0.0);
    return projection * vec4f(seen * vec3f(sideways, sideways, closer), 1.0);
}

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
#ifdef MULTIVIEW
    let view = global_ubo.view[in.eye];
    let projection = global_ubo.projection[in.eye];
#else
    let view = global_ubo.view;
    let projection = global_ubo.projection;
#endif
    var out: VertexOutput;
    let corner = in.vertex_index & 3u;
    let half_width = f32(in.style & 0xFFFFu) / 512.0;
    out.color = unpack4x8unorm(in.color);
    out.half_width = half_width;
    out.overlay = (in.style >> 16u) & 1u;
#ifdef MULTIVIEW
    out.eye = in.eye;
#endif

    var a = clip_position(in.start, view, projection);
    var b = clip_position(in.end, view, projection);
    if (a.z < 0.0 && b.z < 0.0) {
        out.position = vec4f(0.0, 0.0, -1.0, 1.0);  // Behind the camera: all corners in one place draw nothing.
        out.across = 0.0;
        return out;
    }
    // The part behind the camera has no place on the screen.
    if (a.z < 0.0) {
        a = mix(a, b, a.z / (a.z - b.z));
    } else if (b.z < 0.0) {
        b = mix(b, a, b.z / (b.z - a.z));
    }

    let half_screen = global_ubo.screen.xy * 0.5;
    let along = (b.xy / b.w - a.xy / a.w) * half_screen;
    let length_on_screen = length(along);
    let direction = select(vec2f(1.0, 0.0), along / max(length_on_screen, 0.0001), length_on_screen > 0.0001);
    // Corners 0 and 1 are opposite each other, see ui_quad_indices().
    let at_end = corner == 1u || corner == 2u;
    let side = select(-1.0, 1.0, (corner & 1u) == 1u);
    let reach = half_width + 1.0;  // room for the smooth edge
    var position = select(a, b, at_end);
    let offset = vec2f(-direction.y, direction.x) * side * reach / half_screen;
    position = vec4f(position.xy + offset * position.w, position.zw);
    out.position = position;
    out.across = side * reach;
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
#ifdef MULTIVIEW
    let world_z = textureLoad(world_depth, vec2i(in.position.xy), in.eye, 0);
#else
    let world_z = textureLoad(world_depth, vec2i(in.position.xy), 0);
#endif
    if (in.overlay == 0u && in.position.z > world_z) {
        discard;
    }
    let coverage = clamp(in.half_width + 0.5 - abs(in.across), 0.0, 1.0);
    return target_color(vec4f(in.color.rgb, in.color.a * coverage));
}
