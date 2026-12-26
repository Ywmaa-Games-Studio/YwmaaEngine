// World material: PBR and Blinn-Phong lighting, cascaded shadows and image based lighting.
// Used by WebGPU, by Vulkan's per-object path (VULKAN) and by Vulkan's bindless multi-draw path (VULKAN MDI).
// Variants for some materials only: CUTOUT throws pixels away, DOUBLE_SIDED is also drawn from behind.
// MULTIVIEW, here and in other shaders: both XR eyes are drawn at once, and view_index says which one it is.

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
    // x = pbr_enabled, y = ibl_enabled, z = ibl_intensity, w = debug_shadow_cascades
    pbr_params: vec4f,
    dir_light: directional_light,
};

// Also in light_grid.h and light_system.h.
const MAX_POINT_LIGHTS = 256;
const LIGHT_GRID_SIZE = vec3i(16, 9, 24);
const LIGHT_GRID_CELL_COUNT = 16 * 9 * 24;
const LIGHT_GRID_MIN_LIGHTS = 5u;
const PI: f32 = 3.14159265359;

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

// MATERIAL_BUILTIN_VALUES in material_system.c, which explains the flags.
struct material_values {
    albedo: vec4f,
    emissive: vec3f,
    emissive_strength: f32,
    metallic: f32,
    roughness: f32,
    // What black and white in the texture mean.
    roughness_range: vec2f,
    normal_scale: f32,
    occlusion: f32,
    alpha_cutoff: f32,
    flags: u32,
};
const FLAG_EMISSIVE_MAP = 1u;
const FLAG_OCCLUSION_MAP = 2u;
const FLAG_OCCLUSION_PACKED = 4u;
const FLAG_BLEND = 8u;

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
    material: material_values,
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
@group(2) @binding(0) var albedo_sampler: sampler;
@group(2) @binding(1) var albedo_texture: texture_2d<f32>;
@group(2) @binding(2) var metallic_roughness_sampler: sampler;
@group(2) @binding(3) var metallic_roughness_texture: texture_2d<f32>;
@group(2) @binding(4) var normal_sampler: sampler;
@group(2) @binding(5) var normal_texture: texture_2d<f32>;
@group(2) @binding(6) var occlusion_sampler: sampler;
@group(2) @binding(7) var occlusion_texture: texture_2d<f32>;
@group(2) @binding(8) var emissive_sampler: sampler;
@group(2) @binding(9) var emissive_texture: texture_2d<f32>;
#endif
@group(2) @binding(10) var shadow_sampler: sampler;
@group(2) @binding(11) var shadow_map: texture_depth_2d_array;
@group(2) @binding(12) var env_sampler: sampler;
@group(2) @binding(13) var env_cubemap: texture_cube<f32>;
@group(2) @binding(14) var irradiance_sampler: sampler;
@group(2) @binding(15) var irradiance_map: texture_cube<f32>;
@group(2) @binding(16) var prefilter_sampler: sampler;
@group(2) @binding(17) var prefilter_map: texture_cube<f32>;
@group(2) @binding(18) var brdf_lut_sampler: sampler;
@group(2) @binding(19) var brdf_lut: texture_2d<f32>;


#ifdef MDI
fn read_material_values(place: u32) -> material_values {
    let emissive = bitcast<vec4f>(material_buffer[place + 1u]);
    let surface = bitcast<vec4f>(material_buffer[place + 2u]);
    let last = material_buffer[place + 3u];
    let rest = bitcast<vec3f>(last.xyz);
    return material_values(
        bitcast<vec4f>(material_buffer[place]), emissive.xyz, emissive.w,
        surface.x, surface.y, surface.zw, rest.x, rest.y, rest.z, last.w);
}
#endif

// What the textures and values of the material say about one place of it.
struct surface {
    // As on the screen (sRGB).
    color: vec3f,
    metallic: f32,
    roughness: f32,
    occlusion: f32,
    // Linear.
    emissive: vec3f,
};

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

// How strong and how sharp highlights are without PBR.
fn blinn_specular(material: surface) -> vec4f {
    let r2 = material.roughness * material.roughness;
    let strength = (1.0 - material.roughness) * mix(vec3f(1.0), material.color, material.metallic);
    return vec4f(strength, max(2.0 / (r2 * r2) - 2.0, 1.0));
}

fn calculate_directional_light(material: surface, light: directional_light, normal: vec3f, ambient_color: vec4f, view_direction: vec3f, frag_position: vec3f, view_depth: f32) -> vec3f {
    let diffuse_factor: f32 = max(dot(normal, -light.direction.xyz), 0.0);

    let half_raw: vec3f = view_direction - light.direction.xyz;
    let half_direction: vec3f = select(normal, normalize(half_raw), dot(half_raw, half_raw) > 1e-6);
    let highlight = blinn_specular(material);
    let specular_factor: f32 = pow(max(dot(half_direction, normal), 0.0), highlight.w);

    let ambient = ambient_color.rgb * material.color * material.occlusion;
    let diffuse = light.color.rgb * diffuse_factor * material.color;
    let specular = light.color.rgb * specular_factor * highlight.rgb;

    let shadow = calculate_shadow(frag_position, view_depth, normal, light.direction.xyz);
    return max(ambient + (diffuse + specular) * (1.0 - shadow), vec3f(0.0));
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

fn calculate_point_light(material: surface, light: point_light, normal: vec3f, ambient_color: vec4f, frag_position: vec3f, view_direction: vec3f) -> vec3f {
    let light_vec: vec3f = light.position.xyz - frag_position;
    let distance: f32 = length(light_vec);
    let light_direction: vec3f = select(vec3f(0.0, 1.0, 0.0), light_vec / distance, distance > 1e-4);
    let diff: f32 = max(dot(normal, light_direction), 0.0);

    let reflect_direction: vec3f = reflect(-light_direction, normal);
    let highlight = blinn_specular(material);
    let spec: f32 = pow(max(dot(view_direction, reflect_direction), 0.0), highlight.w);

    let attenuation = point_light_attenuation(light.falloff.xyz, distance, dot(light_vec, light_vec) * light.position.w);

    let ambient = ambient_color.rgb * material.color * material.occlusion;
    let diffuse = light.color.rgb * diff * material.color;
    let specular = light.color.rgb * spec * highlight.rgb;
    return max((ambient + diffuse + specular) * attenuation, vec3f(0.0));
}

fn distribution_ggx(n: vec3f, h: vec3f, roughness: f32) -> f32 {
    let a = roughness * roughness;
    let a2 = a * a;
    let ndoth = max(dot(n, h), 0.0);
    let ndoth2 = ndoth * ndoth;
    var denom = (ndoth2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;
    return a2 / max(denom, 1e-5);
}

fn geometry_schlick_ggx(ndotv: f32, roughness: f32) -> f32 {
    let r = roughness + 1.0;
    let k = (r * r) / 8.0;
    return ndotv / max(ndotv * (1.0 - k) + k, 1e-5);
}

fn geometry_smith(n: vec3f, v: vec3f, l: vec3f, roughness: f32) -> f32 {
    let ndotv = max(dot(n, v), 0.0);
    let ndotl = max(dot(n, l), 0.0);
    return geometry_schlick_ggx(ndotv, roughness) * geometry_schlick_ggx(ndotl, roughness);
}

fn fresnel_schlick(cos_theta: f32, f0: vec3f) -> vec3f {
    let c = clamp(1.0 - cos_theta, 0.0, 1.0);
    return f0 + (vec3f(1.0) - f0) * pow(c, 5.0);
}

fn fresnel_schlick_roughness(cos_theta: f32, f0: vec3f, roughness: f32) -> vec3f {
    let c = clamp(1.0 - cos_theta, 0.0, 1.0);
    return f0 + (max(vec3f(1.0 - roughness), f0) - f0) * pow(c, 5.0);
}

fn sample_cube_linear(cube_tex: texture_cube<f32>, cube_samp: sampler, dir: vec3f) -> vec3f {
    let safe_dir = select(vec3f(0.0, 1.0, 0.0), normalize(dir), dot(dir, dir) > 1e-6);
    let s = clamp(textureSampleLevel(cube_tex, cube_samp, safe_dir, 0.0).rgb, vec3f(0.0), vec3f(16.0));
    return pow(max(s, vec3f(0.0)), vec3f(2.2));
}

fn evaluate_pbr_light(radiance: vec3f, l: vec3f, n: vec3f, v: vec3f, albedo: vec3f, metallic: f32, roughness: f32, f0: vec3f) -> vec3f {
    let ndotl = max(dot(n, l), 0.0);
    if (ndotl <= 0.0) {
        return vec3f(0.0);
    }
    let h_raw = v + l;
    let h = select(n, normalize(h_raw), dot(h_raw, h_raw) > 1e-6);
    let ndf = distribution_ggx(n, h, roughness);
    let g = geometry_smith(n, v, l, roughness);
    let f = fresnel_schlick(max(dot(h, v), 0.0), f0);

    let numerator = ndf * g * f;
    let denom = 4.0 * max(dot(n, v), 0.0) * ndotl + 1e-4;
    let specular = numerator / denom;

    let ks = f;
    let kd = (vec3f(1.0) - ks) * (1.0 - metallic);
    return (kd * albedo / PI + specular) * radiance * ndotl;
}

fn calculate_pbr(material: surface, normal: vec3f, view_direction: vec3f, ambient_color: vec4f, frag_position: vec3f, view_depth: f32) -> vec3f {
    let albedo = pow(max(material.color, vec3f(0.0)), vec3f(2.2));
    let roughness = material.roughness;
    let metallic = material.metallic;
    let ao = material.occlusion;

    let f0 = mix(vec3f(0.04), albedo, metallic);
    let shadow = calculate_shadow(frag_position, view_depth, normal, global_ubo.dir_light.direction.xyz);

    var lo = vec3f(0.0);
    // Directional light
    let dir_l_raw = -global_ubo.dir_light.direction.xyz;
    let dir_l = select(vec3f(0.0, 1.0, 0.0), normalize(dir_l_raw), dot(dir_l_raw, dir_l_raw) > 1e-6);
    let dir_radiance = max(global_ubo.dir_light.color.rgb, vec3f(0.0)) * 2.5;
    lo += evaluate_pbr_light(dir_radiance, dir_l, normal, view_direction, albedo, metallic, roughness, f0) * (1.0 - shadow);

    // Point lights
    let near_lights = find_lights(frag_position);
    for (var i = near_lights.x; i < near_lights.y; i++) {
        let index = light_index(i);
        let position = light_grid.lights[index].position;
        let light_vec = position.xyz - frag_position;
        let distance_part = dot(light_vec, light_vec) * position.w;
        if (distance_part >= 1.0) {
            continue;
        }
        let dist = length(light_vec);
        let l = select(vec3f(0.0, 1.0, 0.0), light_vec / dist, dist > 1e-4);
        let attenuation = point_light_attenuation(light_grid.lights[index].falloff.xyz, dist, distance_part);
        let radiance = max(light_grid.lights[index].color.rgb, vec3f(0.0)) * 2.5 * attenuation;
        lo += evaluate_pbr_light(radiance, l, normal, view_direction, albedo, metallic, roughness, f0);
    }

    // Ambient / precomputed split-sum IBL (irradiance cubemap + prefiltered specular + 2D BRDF LUT).
    var ambient = vec3f(0.0);
    if (global_ubo.pbr_params.y >= 0.5) {
        let ndotv = max(dot(normal, view_direction), 0.0);
        let f_ibl = fresnel_schlick_roughness(ndotv, f0, roughness);
        let ks_ibl = f_ibl;
        let kd_ibl = (vec3f(1.0) - ks_ibl) * (1.0 - metallic);

        let irradiance = sample_cube_linear(irradiance_map, irradiance_sampler, normal);
        let diffuse_ibl = irradiance * albedo;

        let refl = reflect(-view_direction, normal);
        // Branch instead of select(): select() evaluates both sides, so it would always sample all three cubemaps.
        var prefiltered: vec3f;
        let mid_s = sample_cube_linear(prefilter_map, prefilter_sampler, refl);
        if (roughness < 0.45) {
            prefiltered = mix(sample_cube_linear(env_cubemap, env_sampler, refl), mid_s, roughness / 0.45);
        } else {
            prefiltered = mix(mid_s, sample_cube_linear(irradiance_map, irradiance_sampler, refl), (roughness - 0.45) / 0.55);
        }
        let lut_uv = vec2f(clamp(ndotv, 0.01, 0.99), clamp(roughness, 0.01, 0.99));
        let env_brdf = textureSampleLevel(brdf_lut, brdf_lut_sampler, lut_uv, 0.0).rg;
        let specular_ibl = prefiltered * max(f0 * env_brdf.x + vec3f(env_brdf.y), vec3f(0.0));

        ambient = (kd_ibl * diffuse_ibl + specular_ibl) * global_ubo.pbr_params.z * ao;
    } else {
        ambient = pow(max(ambient_color.rgb, vec3f(0.0)), vec3f(2.2)) * albedo * ao;
    }

    let linear_hdr = clamp(ambient + lo + material.emissive, vec3f(0.0), vec3f(65000.0));
    return pow(max(linear_hdr, vec3f(0.0)), vec3f(1.0 / 2.2));
}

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
    // Sample maps once in uniform control flow before lighting calculations.
#ifdef MDI
    let values = read_material_values(in.material);
    // Albedo, metallic and roughness, normal, occlusion. Emissive is the first of the next four.
    let textures = material_buffer[in.material + 4u];
    let albedo_samp = textureSample(bindless_textures[textures.x], bindless_samplers[textures.x], in.tex_coord);
    let surface_samp = textureSample(bindless_textures[textures.y], bindless_samplers[textures.y], in.tex_coord);
    let normal_samp = textureSample(bindless_textures[textures.z], bindless_samplers[textures.z], in.tex_coord);
#else
    let values = object_ubo.material;
    let albedo_samp = textureSample(albedo_texture, albedo_sampler, in.tex_coord);
    let surface_samp = textureSample(metallic_roughness_texture, metallic_roughness_sampler, in.tex_coord);
    let normal_samp = textureSample(normal_texture, normal_sampler, in.tex_coord);
#endif

    // Few materials have these, so the others don't pay for them.
#ifdef MDI
    // What a pixel needs to pick the level of a texture is worked out before the branches, because neighbors can go
    // another way. Without multi-draw, a draw has only one material, so they all go the same way.
    let uv_dx = dpdx(in.tex_coord);
    let uv_dy = dpdy(in.tex_coord);
#endif
    var occlusion_samp = select(1.0, surface_samp.r, (values.flags & FLAG_OCCLUSION_PACKED) != 0u);
    if ((values.flags & FLAG_OCCLUSION_MAP) != 0u) {
#ifdef MDI
        occlusion_samp = textureSampleGrad(bindless_textures[textures.w], bindless_samplers[textures.w], in.tex_coord, uv_dx, uv_dy).r;
#else
        occlusion_samp = textureSample(occlusion_texture, occlusion_sampler, in.tex_coord).r;
#endif
    }
    var emissive = vec3f(0.0);  // Linear.
    if (any(values.emissive > vec3f(0.0))) {
        var glow = values.emissive;
        if ((values.flags & FLAG_EMISSIVE_MAP) != 0u) {
#ifdef MDI
            let number = material_buffer[in.material + 5u].x;
            glow *= textureSampleGrad(bindless_textures[number], bindless_samplers[number], in.tex_coord, uv_dx, uv_dy).rgb;
#else
            glow *= textureSample(emissive_texture, emissive_sampler, in.tex_coord).rgb;
#endif
        }
        emissive = pow(max(glow, vec3f(0.0)), vec3f(2.2)) * values.emissive_strength;
    }

    var alpha = albedo_samp.a * values.albedo.a;
#ifdef CUTOUT
    if (alpha < values.alpha_cutoff) {
        discard;
    }
#endif
    // Whatever isn't see-through covers all of what is behind it, whatever its texture says.
    alpha = select(1.0, clamp(alpha, 0.0, 1.0), (values.flags & FLAG_BLEND) != 0u);

    var normal: vec3f = in.normal;
    let tangent: vec3f = in.tangent - dot(in.tangent, normal) * normal;
    let bitangent: vec3f = cross(in.normal, in.tangent);
    var local_normal = 2.0 * normal_samp.rgb - 1.0;
    local_normal = vec3f(local_normal.xy * values.normal_scale, local_normal.z);
    let mapped_normal: vec3f = mat3x3<f32>(tangent, bitangent, normal) * local_normal;
    if (dot(mapped_normal, mapped_normal) > 1e-6) {
        normal = normalize(mapped_normal);
    } else if (dot(in.normal, in.normal) > 1e-6) {
        normal = normalize(in.normal);
    } else {
        normal = vec3f(0.0, 1.0, 0.0);
    }
#ifdef DOUBLE_SIDED
    normal = select(-normal, normal, is_front);
#endif

    var color = vec4f(1.0);
    if (global_ubo.mode == 0 || global_ubo.mode == 1) {
        let view_dir_raw: vec3f = in.view_position - in.frag_position;
        let view_direction: vec3f = select(vec3f(0.0, 0.0, 1.0), normalize(view_dir_raw), dot(view_dir_raw, view_dir_raw) > 1e-6);

        // Mode 1 shows only the light, on a plain grey.
        var material = surface(vec3f(0.8), 0.0, 0.65, 1.0, vec3f(0.0));
        if (global_ubo.mode == 0) {
            material.color = albedo_samp.rgb * values.albedo.rgb;
            material.metallic = clamp(values.metallic * surface_samp.b, 0.0, 1.0);
            material.roughness = clamp(values.roughness * mix(values.roughness_range.x, values.roughness_range.y, surface_samp.g), 0.05, 1.0);
            material.occlusion = mix(1.0, occlusion_samp, values.occlusion);
            material.emissive = emissive;
        }

        if (global_ubo.pbr_params.x >= 0.5) {
            color = vec4f(calculate_pbr(material, normal, view_direction, in.ambient, in.frag_position, in.view_depth), alpha);
        } else {
            var total_rgb = calculate_directional_light(material, global_ubo.dir_light, normal, in.ambient, view_direction, in.frag_position, in.view_depth);
            let near_lights = find_lights(in.frag_position);
            for (var i = near_lights.x; i < near_lights.y; i++) {
                total_rgb += calculate_point_light(material, light_grid.lights[light_index(i)], normal, in.ambient, in.frag_position, view_direction);
            }
            color = vec4f(total_rgb + pow(material.emissive, vec3f(1.0 / 2.2)), alpha);
        }

        if (global_ubo.pbr_params.w >= 0.5) {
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
        color = vec4f(abs(normal), 1.0);
    }

    return color;
}
