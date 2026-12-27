struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) texcoord: vec2f,
};

struct global_uniform_object {
    // x = exposure, y = gamma (1.0 disables extra pow), z = mode (0=ACES, 1=Reinhard, 2=passthrough), w = bloom_intensity
    params: vec4f,
    // x = anti-aliasing (0 = off, 1 = FXAA), y = 1 with ambient occlusion, z = the time in seconds
    options: vec4f,
};

#ifdef MULTIVIEW
// One layer per eye.
alias eye_picture = texture_2d_array<f32>;
#else
alias eye_picture = texture_2d<f32>;
#endif

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
#ifdef PICTURE
// Tonemapping together with an author's picture(), a .y_picture.wgsl file that only needs the color of the same place.
struct object_uniform_object {
    material: material_data,
};
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var hdr_sampler: sampler;
@group(2) @binding(1) var hdr_texture: eye_picture;
@group(2) @binding(2) var bloom_sampler: sampler;
@group(2) @binding(3) var bloom_texture: eye_picture;
@group(2) @binding(4) var occlusion_sampler: sampler;
@group(2) @binding(5) var occlusion_texture: eye_picture;
#else
@group(1) @binding(0) var hdr_sampler: sampler;
@group(1) @binding(1) var hdr_texture: eye_picture;
@group(1) @binding(2) var bloom_sampler: sampler;
@group(1) @binding(3) var bloom_texture: eye_picture;
@group(1) @binding(4) var occlusion_sampler: sampler;
@group(1) @binding(5) var occlusion_texture: eye_picture;
#endif

fn tonemap_aces(x: vec4f) -> vec4f {
    let a = 2.51;
    let b = 0.03;
    let c = 2.43;
    let d = 0.59;
    let e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec4f(0.0), vec4f(1.0));
}

// What the display shows for light, at the chosen exposure.
fn displayed4(light: vec4f) -> vec4f {
    let mode = i32(global_ubo.params.z + 0.5);
    let gamma = global_ubo.params.y;
    var mapped = light * global_ubo.params.x;
    if (mode == 0) {
        mapped = tonemap_aces(mapped);
    } else if (mode == 1) {
        mapped = mapped / (mapped + vec4f(1.0));
    } else {
        mapped = clamp(mapped, vec4f(0.0), vec4f(1.0));
    }

    if (gamma > 0.0 && abs(gamma - 1.0) > 0.001) {
        mapped = pow(max(mapped, vec4f(0.0)), vec4f(1.0 / gamma));
    }
    return mapped;
}

fn displayed(light: vec3f) -> vec3f {
    return displayed4(vec4f(light, 0.0)).rgb;
}

//START Anti-aliasing (FXAA, after Timothy Lottes' version 3.11)
// It works on colours as they are displayed. Tonemapping the pixels it looks at, instead of the whole picture before, saves a pass.
// Phones need it to read little: it compares only green, which eyes see best, and four pixels come with one read.
const FXAA_MIN_CONTRAST: f32 = 0.0625;       // darker or
const FXAA_RELATIVE_CONTRAST: f32 = 0.166;   // relatively weaker edges aren't visible
const FXAA_SUBPIXEL: f32 = 0.5;              // how much single pixels that stand out are softened, 0 to 1
const FXAA_STEPS: i32 = 5;

// How much light ambient occlusion leaves this pixel. It changes slowly, so the pixels around it get the same.
var<private> occlusion: f32 = 1.0;

#ifdef MULTIVIEW
fn green4(at: vec2f, eye: u32) -> vec4f {
    return textureGather(1, hdr_texture, hdr_sampler, at, eye) * occlusion;
}
fn hdr_at(at: vec2f, eye: u32) -> vec3f {
    return textureSampleLevel(hdr_texture, hdr_sampler, at, eye, 0.0).rgb * occlusion;
}
#else
fn green4(at: vec2f, eye: u32) -> vec4f {
    return textureGather(1, hdr_texture, hdr_sampler, at) * occlusion;
}
fn hdr_at(at: vec2f, eye: u32) -> vec3f {
    return textureSampleLevel(hdr_texture, hdr_sampler, at, 0.0).rgb * occlusion;
}
#endif

fn fxaa(at: vec2f, middle: vec3f, glow: vec3f, eye: u32) -> vec3f {
    let pixel = 1.0 / vec2f(textureDimensions(hdr_texture));
    // A read at the corner of four pixels: x is the lower left one, then on against the clock.
    let after = green4(at + 0.5 * pixel, eye);
    let before = green4(at - 0.5 * pixel, eye);
    let nswe = displayed4(clamp(vec4f(before.z, after.x, before.x, after.z), vec4f(0.0), vec4f(65000.0)) + glow.g);
    let m = middle.g;
    let highest = max(m, max(max(nswe.x, nswe.y), max(nswe.z, nswe.w)));
    let contrast = highest - min(m, min(min(nswe.x, nswe.y), min(nswe.z, nswe.w)));
    if (contrast < max(FXAA_MIN_CONTRAST, highest * FXAA_RELATIVE_CONTRAST)) {
        return middle;
    }

    let corners_light = vec4f(before.w, hdr_at(at + vec2f(1.0, -1.0) * pixel, eye).g, hdr_at(at + vec2f(-1.0, 1.0) * pixel, eye).g, after.y);
    let corners = displayed4(clamp(corners_light, vec4f(0.0), vec4f(65000.0)) + glow.g);  // nw, ne, sw, se
    let across_rows = abs(corners.x + corners.z - 2.0 * nswe.z) + 2.0 * abs(nswe.x + nswe.y - 2.0 * m) + abs(corners.y + corners.w - 2.0 * nswe.w);
    let across_columns = abs(corners.x + corners.y - 2.0 * nswe.x) + 2.0 * abs(nswe.z + nswe.w - 2.0 * m) + abs(corners.z + corners.w - 2.0 * nswe.y);
    let is_horizontal = across_rows >= across_columns;

    // The edge lies between this pixel and the neighbour that differs most.
    let sides = select(nswe.zw, nswe.xy, is_horizontal);
    let is_first = abs(sides.x - m) >= abs(sides.y - m);
    let threshold = 0.25 * abs(select(sides.y, sides.x, is_first) - m);
    let to_other = select(vec2f(pixel.x, 0.0), vec2f(0.0, pixel.y), is_horizontal) * select(1.0, -1.0, is_first);
    let along = select(vec2f(0.0, pixel.y), vec2f(pixel.x, 0.0), is_horizontal);

    // Follow it both ways to where it ends. Reads between the two rows give the average of both.
    let start = at + 0.5 * to_other;
    let average = displayed4(vec4f(clamp(hdr_at(start, eye).g, 0.0, 65000.0) + glow.g)).x;
    var offsets = array<f32, FXAA_STEPS>(1.0, 2.5, 4.5, 7.5, 12.5);
    var ends = vec2f(0.0);
    var distances = vec2f(0.0);
    var is_searching = vec2<bool>(true, true);
    for (var i = 0; i < FXAA_STEPS && any(is_searching); i++) {
        let offset = offsets[i];
        let light = vec2f(hdr_at(start - along * offset, eye).g, hdr_at(start + along * offset, eye).g);
        let differences = displayed4(vec4f(clamp(light, vec2f(0.0), vec2f(65000.0)) + glow.g, 0.0, 0.0)).xy - average;
        ends = select(ends, differences, is_searching);
        distances = select(distances, vec2f(offset), is_searching);
        is_searching = is_searching & (abs(differences) < vec2f(threshold));
    }
    let is_nearest_first = distances.x < distances.y;
    // Only on the side of the step where this pixel is the one that sticks out.
    let sticks_out = (select(ends.y, ends.x, is_nearest_first) < 0.0) != (m < average);
    let edge_amount = select(0.0, 0.5 - min(distances.x, distances.y) / (distances.x + distances.y), sticks_out);

    let around = (2.0 * dot(nswe, vec4f(1.0)) + dot(corners, vec4f(1.0))) / 12.0;
    let alone = smoothstep(0.0, 1.0, clamp(abs(around - m) / contrast, 0.0, 1.0));
    let amount = max(edge_amount, alone * alone * FXAA_SUBPIXEL);
    let other = displayed(clamp(hdr_at(at + to_other, eye), vec3f(0.0), vec3f(65000.0)) + glow);
    return mix(middle, other, amount);
}
//END

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    out.texcoord = in.texcoord;
    out.position = vec4f(in.position, 0.0, 1.0);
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

// @material

@fragment
#ifdef MULTIVIEW
fn fs_main(in: VertexOutput, @builtin(view_index) eye: u32) -> @location(0) vec4f {
    let hdr_color = textureSample(hdr_texture, hdr_sampler, in.texcoord, eye);
    let bloom_color = textureSample(bloom_texture, bloom_sampler, in.texcoord, eye);
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let eye = 0u;
    let hdr_color = textureSample(hdr_texture, hdr_sampler, in.texcoord);
    let bloom_color = textureSample(bloom_texture, bloom_sampler, in.texcoord);
#endif
    if (global_ubo.options.y > 0.5) {
#ifdef MULTIVIEW
        occlusion = textureSampleLevel(occlusion_texture, occlusion_sampler, in.texcoord, eye, 0.0).r;
#else
        occlusion = textureSampleLevel(occlusion_texture, occlusion_sampler, in.texcoord, 0.0).r;
#endif
    }
    let hdr = clamp(hdr_color.rgb, vec3f(0.0), vec3f(65000.0)) * occlusion;
    let glow = clamp(bloom_color.rgb, vec3f(0.0), vec3f(65000.0)) * global_ubo.params.w;
    var color = displayed(hdr + glow);
    if (global_ubo.options.x > 0.5) {
        color = fxaa(in.texcoord, color, glow, eye);
    }
#ifdef PICTURE
    let size = vec2f(textureDimensions(hdr_texture));
    color = picture(picture_input(in.texcoord, in.texcoord * size, size, color, global_ubo.options.z, eye), material_load());
#endif
    return target_color(vec4f(color, 1.0));
}
