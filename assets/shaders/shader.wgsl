// World material: goes through the lights, and works out their shadows and the light of the sky.
// Used by WebGPU, by Vulkan's per-object path (VULKAN) and by Vulkan's bindless multi-draw path (VULKAN MDI).
// How a surface looks, and how light falls on it, comes from its material's own file and from light_*.wgsl. The engine puts
// them in at "@material" (material_shader.h).
// MOVES: the material has a vertex(), which the engine's material_move() calls.
// Variants for some materials only: CUTOUT throws pixels away, DOUBLE_SIDED is also drawn from behind. OUTLINE draws the outline
// instead of the object: the same mesh, larger and seen from inside, so that it only shows around the object.
// MULTIVIEW, here and in other shaders: both XR eyes are drawn at once, and view_index says which one it is.

// Materials can sample in branches. That is only right if all pixels of a draw take the same one, which not every compiler sees.
diagnostic(off, derivative_uniformity);

struct VertexInput {
    @builtin(vertex_index) vertex_index: u32,
    @location(0) position: vec3f,
    @location(1) normal: vec3f,
    @location(2) texcoord: vec2f,
    @location(3) color: vec4f,
    @location(4) tangent: vec3f,
#ifdef MULTIVIEW
    @builtin(view_index) eye: u32,
#endif
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) ambient: vec4f,
    @location(1) tex_coord: vec2f,
    @location(2) normal: vec3f,
    @location(3) view_position: vec3f,
    @location(4) frag_position: vec3f,
    @location(5) color: vec4f,
    @location(6) tangent: vec3f,
    @location(7) view_depth: f32,
#ifdef MDI
    @location(8) @interpolate(flat) material: u32,
#endif
#ifdef OUTLINE
    // Where the vertex is without the outline.
    @location(9) surface_position: vec3f,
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
    light_space_0: mat4x4<f32>,
    light_space_1: mat4x4<f32>,
    light_space_2: mat4x4<f32>,
    light_space_3: mat4x4<f32>,
    cascade_splits: vec4f,
    // Per cascade: offset (xyz) and scale (w) from the drawn shadows, which cover more than needed, to the box needed now.
    shadow_windows: array<vec4f, 4>,
    ambient_color: vec4f,
#ifdef MULTIVIEW
    view_position: array<vec3f, 2>,
#else
    view_position: vec3f,
#endif
    mode: u32,
    // x = ibl_enabled, y = ibl_intensity, z = debug_shadow_cascades
    light_options: vec4f,
    dir_light: directional_light,
    time: f32,
};

// Also in light_grid.h and light_system.h.
const MAX_POINT_LIGHTS = 256;
const LIGHT_GRID_SIZE = vec3i(16, 9, 24);
const LIGHT_GRID_CELL_COUNT = 16 * 9 * 24;
const LIGHT_GRID_MIN_LIGHTS = 5u;
// How much of a light's color a white, matt surface sends back: 2.5 / PI.
const LIGHT_STRENGTH: f32 = 0.79577471546;

struct directional_light {
    color: vec4f,
    direction: vec4f,
};

struct point_light {
    // w: 1 / range². It fades to nothing at the range.
    position: vec4f,
    color: vec4f,
    // How much weaker it gets: x (usually 1) + y * distance + z * distance².
    falloff: vec4f,
};

// The point lights, and which of them reach a cell of what is seen, see light_grid.h.
struct light_grid_data {
    from_world: mat4x4<f32>,
    light_count: u32,
    slice_scale: f32,
    slice_bias: f32,
    unused: u32,
    // Lowest 20 bits: the first of the cell's lights in indices. The others: how many it has.
    cells: array<u32, LIGHT_GRID_CELL_COUNT>,
    lights: array<point_light, MAX_POINT_LIGHTS>,
    // Two per number.
    indices: array<u32>,
};

// Of material_flags. Also in material_shader.h.
const FLAG_BLEND = 0x10000u;

// Multi-draw finds the values of all materials in one storage buffer. Draws one by one get those of their material as a
// uniform, because reading them from a storage buffer is slower on the Quest.
#ifdef MDI
struct draw_data {
    model: mat4x4<f32>,
    // Where the material is in material_buffer.
    material: u32,
};
#else
// model is a push constant on Vulkan. WebGPU keeps it in the same buffer as the instance uniforms.
struct object_uniform_object {
#ifdef WEBGPU
    model: mat4x4<f32>,
#endif
    material: material_data,
};
#endif

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(0) @binding(1) var<storage, read> light_grid: light_grid_data;
#ifdef MDI
// The values of all materials, each followed by the numbers of its textures.
@group(0) @binding(2) var<storage, read> material_buffer: array<vec4u>;
@group(0) @binding(6) var<storage, read> draws: array<draw_data>;
@group(1) @binding(0) var bindless_samplers: binding_array<sampler, 2048>;
@group(1) @binding(1) var bindless_textures: binding_array<texture_2d<f32>, 2048>;
#else
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
#ifdef VULKAN
struct push_constants {
    model: mat4x4<f32>,
};
var<immediate> model_ubo: push_constants;  // Push constants.
#endif
#endif
// The material's textures follow, unless multi-draw has them in the arrays above.
@group(2) @binding(0) var shadow_sampler: sampler;
@group(2) @binding(1) var shadow_map: texture_depth_2d_array;
@group(2) @binding(2) var env_sampler: sampler;
@group(2) @binding(3) var env_cubemap: texture_cube<f32>;
@group(2) @binding(4) var irradiance_sampler: sampler;
@group(2) @binding(5) var irradiance_map: texture_cube<f32>;
@group(2) @binding(6) var prefilter_sampler: sampler;
@group(2) @binding(7) var prefilter_map: texture_cube<f32>;
@group(2) @binding(8) var brdf_lut_sampler: sampler;
@group(2) @binding(9) var brdf_lut: texture_2d<f32>;


// @material

fn select_shadow_cascade(view_depth: f32) -> i32 {
    if (view_depth < global_ubo.cascade_splits.x) {
        return 0;
    } else if (view_depth < global_ubo.cascade_splits.y) {
        return 1;
    } else if (view_depth < global_ubo.cascade_splits.z) {
        return 2;
    }
    return 3;
}

struct shadow_position {
    // 4 when no cascade covers the position.
    cascade: i32,
    // In the light space the cascade's shadows were drawn with. x and y go from -1 to 1, z from 0 to 1.
    drawn: vec3f,
    // The same in the box the cascade has to cover now.
    needed: vec3f,
};

fn cascade_light_space_position(cascade_idx: i32, frag_position: vec3f) -> vec3f {
    let position = vec4f(frag_position, 1.0);
    if (cascade_idx == 0) {
        return (global_ubo.light_space_0 * position).xyz;
    } else if (cascade_idx == 1) {
        return (global_ubo.light_space_1 * position).xyz;
    } else if (cascade_idx == 2) {
        return (global_ubo.light_space_2 * position).xyz;
    }
    return (global_ubo.light_space_3 * position).xyz;
}

// The first cascade from cascade_idx on that covers the position. Goes by what each has to cover now, not by what was
// drawn, so the picture doesn't depend on when that was.
fn find_shadow_position(cascade_idx: i32, frag_position: vec3f) -> shadow_position {
    var result: shadow_position;
    for (var c = cascade_idx; c < 4; c++) {
        let window = global_ubo.shadow_windows[c];
        let drawn = cascade_light_space_position(c, frag_position);
        let needed = drawn * window.w + window.xyz;
        if (all(abs(needed.xy) <= vec2f(1.0)) && needed.z > 0.0 && needed.z < 1.0) {
            result.cascade = c;
            result.drawn = drawn;
            result.needed = needed;
            return result;
        }
    }
    result.cascade = 4;
    return result;
}

fn sample_cascade_shadow(cascade_idx: i32, frag_position: vec3f, normal: vec3f, light_dir: vec3f) -> f32 {
    let position = find_shadow_position(cascade_idx, frag_position);
    if (position.cascade > 3) {
        return 0.0;
    }
    var bias_scale: f32 = 0.55;
    if (position.cascade == 1) {
        bias_scale = 1.0;
    } else if (position.cascade == 2) {
        bias_scale = 1.65;
    } else if (position.cascade == 3) {
        bias_scale = 2.5;
    }
    // The drawn shadows cover a larger range of depths.
    bias_scale /= global_ubo.shadow_windows[position.cascade].w;

    let dims = vec2i(textureDimensions(shadow_map));
    let uv = vec2f(position.drawn.x * 0.5 + 0.5, 0.5 - position.drawn.y * 0.5);
    let base_coord = vec2i(uv * vec2f(dims));

    let bias = max(0.0022 * (1.0 - max(dot(normal, -light_dir), 0.0)), 0.0006) * bias_scale;
    let current_depth = position.drawn.z;

    // The 3x3 texels around the position. Each gather reads the four around a corner of the middle one.
    let texel = 1.0 / vec2f(dims);
    let corner = vec2f(base_coord) * texel;
    let depth = vec4f(current_depth - bias);
    let g00 = vec4f(depth > textureGather(shadow_map, shadow_sampler, corner, position.cascade));
    let g10 = vec4f(depth > textureGather(shadow_map, shadow_sampler, corner + vec2f(texel.x, 0.0), position.cascade));
    let g01 = vec4f(depth > textureGather(shadow_map, shadow_sampler, corner + vec2f(0.0, texel.y), position.cascade));
    let g11 = vec4f(depth > textureGather(shadow_map, shadow_sampler, corner + texel, position.cascade));
    // A gather has the texels at (0, 1), (1, 1), (1, 0) and (0, 0).
    var shadow = (dot(g00, vec4f(1.0)) + g10.y + g10.z + g01.x + g01.y + g11.y) / 9.0;

    if (position.cascade == 3) {
        let needed = position.needed;
        let xy_edge = 1.0 - smoothstep(0.88, 1.0, max(abs(needed.x), abs(needed.y)));
        let z_edge = smoothstep(0.0, 0.05, needed.z) * (1.0 - smoothstep(0.92, 1.0, needed.z));
        shadow = shadow * (xy_edge * z_edge);
    }
    return shadow;
}

fn calculate_shadow(frag_position: vec3f, view_depth: f32, normal: vec3f, light_dir: vec3f) -> f32 {
    if (global_ubo.cascade_splits.w <= 0.0) {
        return 0.0;
    }
    let c = select_shadow_cascade(view_depth);
    let s0 = sample_cascade_shadow(c, frag_position, normal, light_dir);

    if (c < 3) {
        var split_far = global_ubo.cascade_splits.z;
        if (c == 0) {
            split_far = global_ubo.cascade_splits.x;
        } else if (c == 1) {
            split_far = global_ubo.cascade_splits.y;
        }
        let blend_band = max(split_far * 0.12, 0.001);
        if (view_depth > split_far - blend_band) {
            let s1 = sample_cascade_shadow(c + 1, frag_position, normal, light_dir);
            let t = smoothstep(split_far - blend_band, split_far, view_depth);
            return mix(s0, s1, t);
        }
    }
    return s0;
}

// The first of the lights that reach a position, and the end of them.
fn find_lights(position: vec3f) -> vec2u {
    if (light_grid.light_count < LIGHT_GRID_MIN_LIGHTS) {
        return vec2u(0u, light_grid.light_count);
    }
    let at = light_grid.from_world * vec4f(position, 1.0);
    let slice = i32(floor(log2(max(at.z, 1e-6)) * light_grid.slice_scale + light_grid.slice_bias));
    if (slice >= LIGHT_GRID_SIZE.z) {
        return vec2u(0u);
    }
    let tile = clamp(vec2i((at.xy / at.w * 0.5 + 0.5) * vec2f(LIGHT_GRID_SIZE.xy)), vec2i(0), LIGHT_GRID_SIZE.xy - 1);
    let cell = light_grid.cells[(max(slice, 0) * LIGHT_GRID_SIZE.y + tile.y) * LIGHT_GRID_SIZE.x + tile.x];
    let first = cell & 0xfffffu;
    return vec2u(first, first + (cell >> 20u));
}

fn light_index(at: u32) -> u32 {
    if (light_grid.light_count < LIGHT_GRID_MIN_LIGHTS) {
        return at;
    }
    return (light_grid.indices[at >> 1u] >> ((at & 1u) * 16u)) & 0xffffu;
}

// distance_part: distance² / range².
fn point_light_attenuation(falloff: vec3f, distance: f32, distance_part: f32) -> f32 {
    let window = saturate(1.0 - distance_part * distance_part);
    return window * window / max(falloff.x + (falloff.y + falloff.z * distance) * distance, 1e-4);
}

fn sample_cube_linear(cube_tex: texture_cube<f32>, cube_samp: sampler, dir: vec3f) -> vec3f {
    let safe_dir = select(vec3f(0.0, 1.0, 0.0), normalize(dir), dot(dir, dir) > 1e-6);
    let s = clamp(textureSampleLevel(cube_tex, cube_samp, safe_dir, 0.0).rgb, vec3f(0.0), vec3f(16.0));
    return pow(max(s, vec3f(0.0)), vec3f(2.2));
}

// The light from all around for ambient(): of the baked sky, or the ambient color.
fn find_ambient(material: surface, view_direction: vec3f, ambient_color: vec3f) -> ambient_input {
    let color = to_linear(ambient_color) * material.occlusion;
    if (global_ubo.light_options.x < 0.5) {
        return ambient_input(view_direction, color, color, color, vec2f(1.0, 0.0));
    }
    let strength = global_ubo.light_options.y * material.occlusion;
    let roughness = material.roughness;
    let irradiance = sample_cube_linear(irradiance_map, irradiance_sampler, material.normal);

    let refl = reflect(-view_direction, material.normal);
    // Branch instead of select(): select() evaluates both sides, so it would always sample all three cubemaps.
    var prefiltered: vec3f;
    let mid_s = sample_cube_linear(prefilter_map, prefilter_sampler, refl);
    if (roughness < 0.45) {
        prefiltered = mix(sample_cube_linear(env_cubemap, env_sampler, refl), mid_s, roughness / 0.45);
    } else {
        prefiltered = mix(mid_s, sample_cube_linear(irradiance_map, irradiance_sampler, refl), (roughness - 0.45) / 0.55);
    }
    let ndotv = max(dot(material.normal, view_direction), 0.0);
    let lut_uv = vec2f(clamp(ndotv, 0.01, 0.99), clamp(roughness, 0.01, 0.99));
    let amount = textureSampleLevel(brdf_lut, brdf_lut_sampler, lut_uv, 0.0).rg;
    return ambient_input(view_direction, color, irradiance * strength, prefiltered * strength, amount);
}

// What comes back to the eye, linear. The engine writes MATERIAL_HAS_LIGHT, material_light() and material_ambient(), which call
// those of the material.
fn shade(material: surface, values: material_values, view_direction: vec3f, ambient_color: vec3f, frag_position: vec3f, view_depth: f32) -> vec3f {
    var total = vec3f(0.0);
    if (MATERIAL_HAS_LIGHT) {
        let to_sun_raw = -global_ubo.dir_light.direction.xyz;
        let to_sun = select(vec3f(0.0, 1.0, 0.0), normalize(to_sun_raw), dot(to_sun_raw, to_sun_raw) > 1e-6);
        let sun_color = max(global_ubo.dir_light.color.rgb, vec3f(0.0)) * LIGHT_STRENGTH;
        let shadow = calculate_shadow(frag_position, view_depth, material.normal, global_ubo.dir_light.direction.xyz);
        total += material_light(light_input(to_sun, view_direction, sun_color, 1.0 - shadow, 1.0, true), material, values);

        let near_lights = find_lights(frag_position);
        for (var i = near_lights.x; i < near_lights.y; i++) {
            let index = light_index(i);
            let position = light_grid.lights[index].position;
            let light_vec = position.xyz - frag_position;
            let distance_part = dot(light_vec, light_vec) * position.w;
            if (distance_part >= 1.0) {
                continue;
            }
            let distance = length(light_vec);
            let direction = select(vec3f(0.0, 1.0, 0.0), light_vec / distance, distance > 1e-4);
            let fade = point_light_attenuation(light_grid.lights[index].falloff.xyz, distance, distance_part);
            let color = max(light_grid.lights[index].color.rgb, vec3f(0.0)) * LIGHT_STRENGTH;
            total += material_light(light_input(direction, view_direction, color, 1.0, fade, false), material, values);
        }
    }
    total += material_ambient(find_ambient(material, view_direction, ambient_color), material, values);
    return clamp(total + material.emissive, vec3f(0.0), vec3f(65000.0));
}

#ifdef OUTLINE
//START Outlines
// The inside of a larger mesh isn't seen where the surface can be seen through or ends. There all of it is drawn, behind the
// object.
#ifdef CUTOUT
const OUTLINE_IS_BEHIND = true;
#else
#ifdef DOUBLE_SIDED
const OUTLINE_IS_BEHIND = true;
#else
const OUTLINE_IS_BEHIND = false;
#endif
#endif

// The rotation, without what a scale does to it.
fn unit_columns(m: mat4x4<f32>) -> mat3x3<f32> {
    return mat3x3<f32>(m[0].xyz / max(length(m[0].xyz), 1e-10), m[1].xyz / max(length(m[1].xyz), 1e-10), m[2].xyz / max(length(m[2].xyz), 1e-10));
}

// Tangent, bitangent and normal, at right angles.
fn surface_axes(normal: vec3f, tangent: vec3f) -> mat3x3<f32> {
    let along = tangent - normal * dot(tangent, normal);
    let unit = select(vec3f(0.0), along / max(length(along), 1e-10), dot(along, along) > 1e-12);
    return mat3x3<f32>(unit, cross(normal, unit), normal);
}

// Which way the outline goes from a vertex, 1 to 2 long, in the vertex's axes: geometry_outline_ways_write() says how the lengths
// of the normal and the tangent tell it.
fn outline_way(normal: vec3f, tangent: vec3f) -> vec3f {
    let lengths = vec2f(length(normal), length(tangent));
    if (min(lengths.x, lengths.y) < 0.4) {
        return vec3f(0.0, 0.0, 1.0);
    }
    let steps = floor(log2(lengths * 2.0) * 0.5 + 0.1);
    let at = (lengths * exp2(-2.0 * steps) - 1.0) * 2.0;
    var way = vec3f(at, 1.0 - abs(at.x) - abs(at.y));
    if (way.z < 0.0) {
        way = vec3f((1.0 - abs(at.yx)) * select(vec2f(-1.0), vec2f(1.0), at >= vec2f(0.0)), way.z);
    }
    return normalize(way) * (1.0 + (steps.x + 4.0 * steps.y) / 15.0);
}

// Where all of it is drawn, it goes to the side of the surface that is away from the eye. So it can't cover the object, however
// steep that is, and still goes past the ends of the surface.
fn outline_way_behind(way: vec3f, normal: vec3f, to_eye: vec3f) -> vec3f {
    let part = dot(way, normal);
    return way - normal * (part + select(-1.0, 1.0, dot(normal, to_eye) > 0.0) * abs(part));
}

#ifdef CUTOUT
fn alpha_at(in: surface_input, values: material_values, uv: vec2f) -> f32 {
    var place = in;
    place.uv = uv;
    var material = surface(vec3f(1.0), 1.0, normal_or_up(in.normal), 0.0, 1.0, vec3f(0.0), 1.0);
    fragment(place, values, &material);
    return material.alpha;
}

// Whether the surface has something solid at most as far away as the outline is wide. surface_position is the place on the
// surface that has this uv, but in the larger mesh it is somewhere else.
fn is_near_solid(in: surface_input, values: material_values, surface_position: vec3f, width: f32) -> bool {
    let a = dpdx(surface_position);
    let b = dpdy(surface_position);
    let uv_a = dpdx(in.uv);
    let uv_b = dpdy(in.uv);
    let square = vec3f(dot(a, a), dot(a, b), dot(b, b));
    let area = square.x * square.z - square.y * square.y;
    let inverse = select(vec3f(0.0), vec3f(square.z, -square.y, square.x) / max(area, 1e-30), area > 1e-6 * square.x * square.z);
    // From here along the view to the surface.
    let normal = cross(a, b);
    let away = in.world_position - surface_position;
    let slope = dot(in.view_direction, normal);
    let along = select(0.0, dot(away, normal) / slope, abs(slope) > 0.05 * length(normal));
    let shift = away - in.view_direction * along;
    let first = normal_or_up(a);
    let second = normal_or_up(b - first * dot(first, b));

    var most = 0.0;
    for (var i = 0; i < 9; i++) {
        let angle = f32(i) * 0.78539816;
        let way = shift + select((first * cos(angle) + second * sin(angle)) * width, vec3f(0.0), i == 8);
        let parts = vec2f(dot(way, a), dot(way, b));
        let uv = in.uv + uv_a * dot(inverse.xy, parts) + uv_b * dot(inverse.yz, parts);
        most = max(most, alpha_at(in, values, uv));
    }
    return most >= values.material_alpha_cutoff;
}
#endif
//END Outlines
#endif

@vertex
#ifdef MDI
fn vs_main(in: VertexInput, @builtin(instance_index) draw_id: u32) -> VertexOutput {
    let model = draws[draw_id].model;
#else
fn vs_main(in: VertexInput) -> VertexOutput {
#ifdef VULKAN
    let model = model_ubo.model;
#else
    let model = object_ubo.model;
#endif
#endif
    var out: VertexOutput;
#ifdef MDI
    out.material = draws[draw_id].material;
#endif

#ifdef MULTIVIEW
    let projection = global_ubo.projection[in.eye];
    let view = global_ubo.view[in.eye];
    let view_position = global_ubo.view_position[in.eye];
#else
    let projection = global_ubo.projection;
    let view = global_ubo.view;
    let view_position = global_ubo.view_position;
#endif
#ifdef MOVES
#ifdef MDI
    let moved = material_move(in, model, material_load(out.material), global_ubo.time);
#else
    let moved = material_move(in, model, material_load(), global_ubo.time);
#endif
    out.position = projection * view * vec4f(moved.position, 1.0);
    out.tex_coord = moved.uv;
    out.color = moved.color;
    out.frag_position = moved.position;
    out.normal = normal_or_up(moved.normal);
    out.tangent = normal_or(moved.tangent, vec3f(1.0, 0.0, 0.0));
#else
	out.position = projection * view * model * vec4f(in.position, 1.0);

    out.tex_coord = in.texcoord;
    out.color = in.color;

	// Fragment position in world space.
	out.frag_position = (model * vec4f(in.position, 1.0)).rgb;
	// Copy the normal over.
    let m3_model = mat3x3<f32>(
        model[0].xyz,
        model[1].xyz,
        model[2].xyz,
    );
    out.normal = normalize(m3_model * in.normal);
	out.tangent = normalize(m3_model * in.tangent);
#endif

#ifdef OUTLINE
#ifdef MDI
    let outline_values = material_load(out.material);
#else
    let outline_values = material_load();
#endif
    let width = material_outline().w;
    let turned = unit_columns(model);
    var way = turned * (surface_axes(normal_or_up(in.normal), normal_or(in.tangent, vec3f(1.0, 0.0, 0.0))) * outline_way(in.normal, in.tangent));
#ifdef MOVES
    // It turns with the normal that vertex() gave.
    let still = surface_axes(normal_or_up(turned * in.normal), normal_or(turned * in.tangent, vec3f(1.0, 0.0, 0.0)));
    way = surface_axes(out.normal, out.tangent) * (way * still);
#endif
    out.surface_position = out.frag_position;
    if (OUTLINE_IS_BEHIND) {
        way = outline_way_behind(way, normal_or_up(out.normal), view_position - out.frag_position);
    }
    out.frag_position += way * width;
    out.position = projection * view * vec4f(out.frag_position, 1.0);
#endif

	out.ambient = global_ubo.ambient_color;
    out.view_position = view_position;
    out.view_depth = -(view * vec4f(out.frag_position, 1.0)).z;
	return out;
}

@fragment
#ifdef DOUBLE_SIDED
fn fs_main(in: VertexOutput, @builtin(front_facing) is_front: bool) -> @location(0) vec4f {
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
#endif
#ifdef MDI
    let values = material_load(in.material);
#else
    let values = material_load();
#endif
    let view_dir_raw: vec3f = in.view_position - in.frag_position;
    let view_direction: vec3f = select(vec3f(0.0, 0.0, 1.0), normalize(view_dir_raw), dot(view_dir_raw, view_dir_raw) > 1e-6);
#ifdef DOUBLE_SIDED
    let is_front_side = is_front;
#else
    let is_front_side = true;
#endif
    let input = surface_input(in.tex_coord, in.frag_position, in.normal, in.tangent, in.color, view_direction, is_front_side, global_ubo.time);
#ifdef OUTLINE
#ifdef CUTOUT
    if (!is_near_solid(input, values, in.surface_position, material_outline().w)) {
        discard;
    }
#endif
    // As on the screen, which is also how the picture is kept.
    return vec4f(clamp(material_outline_color(input, values), vec3f(0.0), vec3f(65000.0)), 1.0);
#else
    var material = surface(vec3f(1.0), 1.0, normal_or_up(in.normal), 0.0, 1.0, vec3f(0.0), 1.0);
    fragment(input, values, &material);

#ifdef CUTOUT
    if (material.alpha < values.material_alpha_cutoff) {
        discard;
    }
#endif
    // Whatever isn't see-through covers all of what is behind it, whatever its texture says.
    let alpha = select(1.0, clamp(material.alpha, 0.0, 1.0), (values.material_flags & FLAG_BLEND) != 0u);
    material.metallic = clamp(material.metallic, 0.0, 1.0);
    material.roughness = clamp(material.roughness, 0.05, 1.0);
    material.normal = normal_or(material.normal, in.normal);
#ifdef DOUBLE_SIDED
    material.normal = select(-material.normal, material.normal, is_front);
#endif

    var color = vec4f(1.0);
    if (global_ubo.mode == 0 || global_ubo.mode == 1) {
        if (global_ubo.mode == 1) {
            // Only the light, on a plain grey.
            material.albedo = vec3f(0.8);
            material.metallic = 0.0;
            material.roughness = 0.65;
            material.occlusion = 1.0;
            material.emissive = vec3f(0.0);
        }
        material.albedo = to_linear(material.albedo);
        let seen = shade(material, values, view_direction, in.ambient.rgb, in.frag_position, in.view_depth);
        color = vec4f(pow(seen, vec3f(1.0 / 2.2)), alpha);

        if (global_ubo.light_options.z >= 0.5) {
            let dbg_c = find_shadow_position(select_shadow_cascade(in.view_depth), in.frag_position).cascade;
            var tint = vec3f(1.0, 0.25, 0.25);
            if (dbg_c == 0) {
                tint = vec3f(0.2, 1.0, 0.35);
            } else if (dbg_c == 1) {
                tint = vec3f(0.2, 0.75, 1.0);
            } else if (dbg_c == 2) {
                tint = vec3f(1.0, 0.9, 0.2);
            }
            color = vec4f(mix(color.rgb, tint, 0.28), color.a);
        }
    } else if (global_ubo.mode == 2) {
        color = vec4f(abs(material.normal), 1.0);
    }

    return color;
#endif
}
