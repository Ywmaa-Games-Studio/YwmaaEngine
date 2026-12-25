// UI boxes, shadows, glyphs and images. UI_VERTEX in ui/ui_plugin.h says what the attributes hold.

struct VertexInput {
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
    @location(2) color: vec4f,
    @location(3) rect: vec4f,          // xy: position from the box centre, zw: half size
    @location(4) params: vec4f,        // x: corner radius, y: border width, z: mode, w: color is premultiplied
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

fn erf(x: vec2f) -> vec2f {
    let a = abs(x);
    let r = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    let r2 = r * r;
    return sign(x) - sign(x) / (r2 * r2);
}

// How much of a rounded rectangle blurred with a Gaussian covers p: exact along x, summed up along y.
fn rounded_box_blurred(p: vec2f, half_size: vec2f, radius: f32, sigma: f32) -> f32 {
    let low = clamp(-3.0 * sigma, p.y - half_size.y, p.y + half_size.y);
    let high = clamp(3.0 * sigma, p.y - half_size.y, p.y + half_size.y);
    let step_size = (high - low) / 6.0;
    var sum = 0.0;
    for (var i = 0; i < 6; i++) {
        let y = low + step_size * (f32(i) + 0.5);
        let into_corner = min(half_size.y - radius - abs(p.y - y), 0.0);
        let half_width = half_size.x - radius + sqrt(max(radius * radius - into_corner * into_corner, 0.0));
        let edges = erf((p.x + vec2f(-half_width, half_width)) * (0.70710678 / sigma));
        sum += (edges.y - edges.x) * 0.5 * exp(-y * y / (2.0 * sigma * sigma));
    }
    return clamp(sum * step_size * 0.39894228 / sigma, 0.0, 1.0);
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
    if (mode == 4) {
        // Shadow: only outside of the box, as in CSS.
        let box_distance = rounded_box_distance(in.rect.xy + in.border_color.xy, in.rect.zw - vec2f(in.border_color.z), in.border_color.w);
        let outside = clamp(0.5 + box_distance, 0.0, 1.0);
        if (outside <= 0.0) {
            return vec4f(0.0);
        }
        var shadow = 0.0;
        if (in.params.y < 0.25) {
            shadow = clamp(0.5 - rounded_box_distance(in.rect.xy, in.rect.zw, in.params.x), 0.0, 1.0);
        } else {
            shadow = rounded_box_blurred(in.rect.xy, in.rect.zw, in.params.x, in.params.y);
        }
        return vec4f(in.color.rgb, in.color.a * shadow * outside);
    }
    // Box: rounded rectangle, antialiased over one pixel, with an inner border. Alpha is multiplied in until the end.
    let d = rounded_box_distance(in.rect.xy, in.rect.zw, in.params.x);
    let coverage = clamp(0.5 - d, 0.0, 1.0);
    var fill = in.color;
    if (in.params.w < 0.5) {
        fill = vec4f(fill.rgb * fill.a, fill.a);
    }
    let border = in.params.y;
    if (border > 0.0) {
        // Over the background, which shows through a translucent border.
        let border_alpha = in.border_color.a * clamp(0.5 + d + border, 0.0, 1.0);
        fill = vec4f(in.border_color.rgb * border_alpha, border_alpha) + fill * (1.0 - border_alpha);
    }
    return vec4f(fill.rgb / max(fill.a, 0.0001), fill.a * coverage);
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    return target_color(display_color(in));
}
