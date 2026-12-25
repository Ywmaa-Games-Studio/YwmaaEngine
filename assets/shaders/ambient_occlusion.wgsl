// How much light from all around reaches each point, from the depth buffer: ground truth ambient occlusion, after
// "Practical Realtime Strategies for Accurate Indirect Occlusion" (Jimenez et al. 2016).
// Positions here are relative to the eye: x to the right, y up, z away from it.

struct VertexInput {
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) texcoord: vec2f,
};

// See AMBIENT_OCCLUSION_VIEW.
struct global_uniform_object {
#ifdef MULTIVIEW
    eye_params: array<vec4f, 2>,
#else
    eye_params: vec4f,
#endif
    depth_params: vec4f,
    // x: radius in world units, y: power, z: widest search as a share of the picture's height, w: 1 = perspective
    settings: vec4f,
    // x: 1 = the edge of the view is drawn with less detail (foveation in VR), y to w: not used
    detail: vec4f,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var world_depth_sampler: sampler;
#ifdef MULTIVIEW
@group(1) @binding(1) var world_depth: texture_depth_2d_array;  // One layer per eye.
#else
@group(1) @binding(1) var world_depth: texture_depth_2d;
#endif

const pi: f32 = 3.14159265;
const slice_count: i32 = 2;
const step_count: i32 = 4;  // to each side

fn depth_load(pixel: vec2i, eye: u32) -> f32 {
#ifdef MULTIVIEW
    return textureLoad(world_depth, pixel, eye, 0);
#else
    return textureLoad(world_depth, pixel, 0);
#endif
}

fn distance_at(depth: f32) -> f32 {
    let p = global_ubo.depth_params;
    return (p.x * depth + p.y) / (p.z * depth + p.w);
}

fn eye_params(eye: u32) -> vec4f {
#ifdef MULTIVIEW
    return global_ubo.eye_params[eye];
#else
    return global_ubo.eye_params;
#endif
}

// With foveation, the GPU draws the edge of the view in blocks of pixels with the same depth. As pixels, a slope would look like
// steps that darken each other, so everything is measured from the middle of one block to the middle of another. 1, 2, 4 or 8 pixels.
var<private> block: vec2i = vec2i(1);

fn block_find(pixel: vec2i, eye: u32) -> vec2i {
    var found = vec2i(1);
    for (var size = 2; size <= 8; size *= 2) {
        let corner = pixel & vec2i(-size);
        let depth = depth_load(corner, eye);
        let same_x = found.x * 2 == size && depth == depth_load(corner + vec2i(size - 1, 0), eye);
        let same_y = found.y * 2 == size && depth == depth_load(corner + vec2i(0, size - 1), eye);
        if (!same_x && !same_y) {
            break;
        }
        found = select(found, vec2i(size), vec2<bool>(same_x, same_y));
    }
    return found;
}

fn position_at(wanted: vec2i, texel: vec2f, params: vec4f, eye: u32) -> vec3f {
    let corner = clamp(wanted, vec2i(0), vec2i(textureDimensions(world_depth)) - vec2i(1)) & -block;
    let distance = distance_at(depth_load(corner, eye));
    let uv = (vec2f(corner) + 0.5 * vec2f(block)) * texel;
    let screen = vec2f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return vec3f((screen + params.zw) * params.xy * mix(1.0, distance, global_ubo.settings.w), distance);
}

// Of two neighbours, the closer one in depth is more likely on the same surface. At the border of the picture, one of them is the
// center itself. Rounding can make that a tiny step instead of none, so it is compared with the other one.
fn slope(center: vec3f, before: vec3f, after: vec3f) -> vec3f {
    let a = center - before;
    let b = after - center;
    let a_size = dot(a.xy, a.xy);
    let b_size = dot(b.xy, b.xy);
    let has_a = a_size > b_size * 0.000001;
    let has_b = b_size > a_size * 0.000001;
    return select(b, a, !has_b || (has_a && abs(a.z) < abs(b.z)));
}

// Within 0.01 of the real one.
fn fast_acos(value: f32) -> f32 {
    let x = min(abs(value), 1.0);
    let result = (pi * 0.5 - 0.156583 * x) * sqrt(1.0 - x);
    return select(pi - result, result, value >= 0.0);
}

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    out.texcoord = in.texcoord;
    out.position = vec4f(in.position, 0.0, 1.0);
    return out;
}

@fragment
#ifdef MULTIVIEW
fn fs_main(in: VertexOutput, @builtin(view_index) eye: u32) -> @location(0) vec4f {
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let eye = 0u;
#endif
    let half_pixel = vec2i(in.position.xy);
    let pixel = half_pixel * 2;
    let depth = depth_load(pixel, eye);
    if (depth >= 1.0) {
        return vec4f(1.0, 60000.0, 0.0, 1.0);  // sky
    }
    if (global_ubo.detail.x > 0.5) {
        block = block_find(pixel, eye);
    }
    let size = vec2f(textureDimensions(world_depth));
    let texel = 1.0 / size;
    let params = eye_params(eye);
    let center = position_at(pixel, texel, params, eye);
    let across = slope(center, position_at(pixel - vec2i(block.x, 0), texel, params, eye), position_at(pixel + vec2i(block.x, 0), texel, params, eye));
    let down = slope(center, position_at(pixel - vec2i(0, block.y), texel, params, eye), position_at(pixel + vec2i(0, block.y), texel, params, eye));
    let to_eye = normalize(mix(vec3f(0.0, 0.0, -1.0), -center, global_ubo.settings.w));
    var normal = normalize(cross(across, down));
    normal = select(-normal, normal, dot(normal, to_eye) > 0.0);

    let radius = global_ubo.settings.x;
    // Of the radius on the screen, in pixels of the depth buffer.
    let wanted = radius * 0.5 * size.y / (params.y * mix(1.0, center.z, global_ubo.settings.w));
    let search = min(wanted, global_ubo.settings.z * size.y);
    if (search < 2.0) {
        return vec4f(1.0, center.z, 0.0, 1.0);
    }

    // Turns and shifts the search in a pattern that repeats every 4x4 pixels, which is what the second pass averages.
    let turn = f32((((half_pixel.x + half_pixel.y) & 3) << 2u) + (half_pixel.x & 3)) / 16.0;
    let shift = f32((half_pixel.y - half_pixel.x) & 3) / 4.0 + 0.125;

    var light = 0.0;
    for (var slice = 0; slice < slice_count; slice++) {
        let angle = pi / f32(slice_count) * (f32(slice) + turn);
        let direction = vec2f(cos(angle), sin(angle));
        // The part of the normal in the plane through the eye and the direction.
        let along = vec3f(direction, 0.0);
        let along_flat = along - to_eye * dot(along, to_eye);
        let axis = normalize(cross(along, to_eye));
        let flat_normal = normal - axis * dot(normal, axis);
        let flat_length = max(length(flat_normal), 0.0001);
        let cos_n = clamp(dot(flat_normal, to_eye) / flat_length, -1.0, 1.0);
        let n = select(-1.0, 1.0, dot(along_flat, flat_normal) >= 0.0) * fast_acos(cos_n);
        let sin_n = sin(n);

        // The highest thing to each side of the point. It starts at the surface itself.
        let lowest = vec2f(sin_n, -sin_n);  // cos(n - 90°), cos(n + 90°)
        var highest = lowest;
        for (var i = 0; i < step_count; i++) {
            let part = (f32(i) + shift) / f32(step_count);
            let offset = direction * max(part * part * search, (1.5 + f32(i)) * f32(max(block.x, block.y)));
            let pixels = vec2i(round(vec2f(offset.x, -offset.y)));
            let to_a = position_at(pixel - pixels, texel, params, eye) - center;
            let to_b = position_at(pixel + pixels, texel, params, eye) - center;
            let lengths = vec2f(length(to_a), length(to_b)) + 0.00001;
            let cosines = vec2f(dot(to_a, to_eye), dot(to_b, to_eye)) / lengths;
            // Fades out over the outer 60 % of the radius.
            var weights = clamp((vec2f(radius) - lengths) / (0.6 * radius), vec2f(0.0), vec2f(1.0));
            weights = select(weights, vec2f(0.0), lengths < vec2f(0.0001));  // the border of the picture
            highest = max(highest, mix(lowest, cosines, weights));
        }
        let h = vec2f(-fast_acos(highest.x), fast_acos(highest.y));
        let arcs = (vec2f(cos_n) + 2.0 * h * sin_n - cos(2.0 * h - vec2f(n))) * 0.25;
        light += flat_length * (arcs.x + arcs.y);
    }
    light = pow(clamp(light / f32(slice_count), 0.0, 1.0), global_ubo.settings.y);
    // Fades out where the search gets too small to find anything.
    light = mix(1.0, light, clamp((search - 2.0) / 4.0, 0.0, 1.0));
    return vec4f(light, center.z, 0.0, 1.0);
}
