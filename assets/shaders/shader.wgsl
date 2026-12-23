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
    @location(0) ambient: vec4f,
    @location(1) tex_coord: vec2f,
    @location(2) normal: vec3f,
    @location(3) view_position: vec3f,
    @location(4) frag_position: vec3f,
    @location(5) color: vec4f,
    @location(6) tangent: vec3f,
    @location(7) view_depth: f32,
};

struct global_uniform_object {
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
    light_space_0: mat4x4<f32>,
    light_space_1: mat4x4<f32>,
    light_space_2: mat4x4<f32>,
    light_space_3: mat4x4<f32>,
    cascade_splits: vec4f,
    ambient_color: vec4f,
    view_position: vec3f,
    mode: u32,
    // x = pbr_enabled, y = ibl_enabled, z = ibl_intensity, w = debug_shadow_cascades
    pbr_params: vec4f,
};
//struct model_uniform_object {
//    model: mat4x4<f32>,
//};

const MAX_POINT_LIGHTS = 10;
const PI: f32 = 3.14159265359;

struct directional_light {
    color: vec4f,
    direction: vec4f,
};

struct point_light {
    color: vec4f,
    position: vec4f,
    // Usually 1, make sure denominator never gets smaller than 1
    constant: f32,
    // Reduces light intensity linearly
    linear: f32,
    // Makes the light fall off slower at longer distances.
    quadratic: f32,
    padding: f32,
};

struct object_uniform_object {
    model: mat4x4<f32>,
    diffuse_color: vec4f,
    dir_light: directional_light,
    p_lights: array<point_light, MAX_POINT_LIGHTS>,
    num_p_lights: i32,
    shiness: f32,
};

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var diffuse_sampler: sampler;
@group(2) @binding(1) var diffuse_texture: texture_2d<f32>;
@group(2) @binding(2) var specular_sampler: sampler;
@group(2) @binding(3) var specular_texture: texture_2d<f32>;
@group(2) @binding(4) var normal_sampler: sampler;
@group(2) @binding(5) var normal_texture: texture_2d<f32>;
@group(2) @binding(6) var shadow_sampler: sampler;
@group(2) @binding(7) var shadow_map: texture_depth_2d;
@group(2) @binding(8) var env_sampler: sampler;
@group(2) @binding(9) var env_cubemap: texture_cube<f32>;

//var<push_constant> push_constants: model_uniform_object;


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

fn sample_cascade_shadow(cascade_idx: i32, frag_position: vec3f, normal: vec3f, light_dir: vec3f) -> f32 {
    var ls = global_ubo.light_space_0;
    var bias_scale: f32 = 0.55;
    if (cascade_idx == 1) {
        ls = global_ubo.light_space_1;
        bias_scale = 1.0;
    } else if (cascade_idx == 2) {
        ls = global_ubo.light_space_2;
        bias_scale = 1.65;
    } else if (cascade_idx == 3) {
        ls = global_ubo.light_space_3;
        bias_scale = 2.5;
    }

    let light_space_pos = ls * vec4f(frag_position, 1.0);
    let proj = light_space_pos.xyz / light_space_pos.w;
    let local_uv = vec2f(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (proj.z <= 0.0 || proj.z >= 1.0 || local_uv.x < 0.0 || local_uv.x > 1.0 || local_uv.y < 0.0 || local_uv.y > 1.0) {
        return 0.0;
    }

    let dims = vec2i(textureDimensions(shadow_map));
    let tile_dims = dims / vec2i(2, 2);
    let col = cascade_idx % 2;
    let row = cascade_idx / 2;
    let tile_min_px = vec2i(col, row) * tile_dims;
    let tile_max_px = tile_min_px + tile_dims - vec2i(1, 1);
    let base_coord = tile_min_px + vec2i(local_uv * vec2f(tile_dims));

    let bias = max(0.0022 * (1.0 - max(dot(normal, -light_dir), 0.0)), 0.0006) * bias_scale;
    let current_depth = proj.z;

    var shadow: f32 = 0.0;
    for (var x: i32 = -1; x <= 1; x++) {
        for (var y: i32 = -1; y <= 1; y++) {
            let coord = clamp(base_coord + vec2i(x, y), tile_min_px, tile_max_px);
            let pcf_depth = textureLoad(shadow_map, coord, 0);
            if (current_depth - bias > pcf_depth) {
                shadow += 1.0;
            }
        }
    }
    shadow = shadow / 9.0;

    if (cascade_idx == 3) {
        let xy_edge = 1.0 - smoothstep(0.88, 1.0, max(abs(proj.x), abs(proj.y)));
        let z_edge = smoothstep(0.0, 0.05, proj.z) * (1.0 - smoothstep(0.92, 1.0, proj.z));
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

fn calculate_directional_light(light: directional_light, normal: vec3f, ambient_color: vec4f, diff_samp: vec4f, spec_samp: vec4f, view_direction: vec3f, frag_position: vec3f, view_depth: f32) -> vec4f {
    let diffuse_factor: f32 = max(dot(normal, -light.direction.xyz), 0.0);

    let half_raw: vec3f = view_direction - light.direction.xyz;
    let half_direction: vec3f = select(normal, normalize(half_raw), dot(half_raw, half_raw) > 1e-6);
    let shiness: f32 = max(object_ubo.shiness, 1.0);
    let specular_factor: f32 = pow(max(dot(half_direction, normal), 0.0), shiness);

    var ambient: vec3f = ambient_color.rgb * object_ubo.diffuse_color.rgb;
    var diffuse: vec3f = light.color.rgb * diffuse_factor;
    var specular: vec3f = light.color.rgb * specular_factor;
    
    if (global_ubo.mode == 0) {
        diffuse *= diff_samp.rgb;
        ambient *= diff_samp.rgb;
        specular *= spec_samp.rgb;
    }

    let shadow = calculate_shadow(frag_position, view_depth, normal, light.direction.xyz);
    return vec4f(max(ambient + (diffuse + specular) * (1.0 - shadow), vec3f(0.0)), clamp(diff_samp.a, 0.0, 1.0));
}

fn calculate_point_light(light: point_light, normal: vec3f, ambient_color: vec4f, diff_samp: vec4f, spec_samp: vec4f, frag_position: vec3f, view_direction: vec3f) -> vec4f {
    let light_vec: vec3f = light.position.xyz - frag_position;
    let distance: f32 = length(light_vec);
    let light_direction: vec3f = select(vec3f(0.0, 1.0, 0.0), light_vec / distance, distance > 1e-4);
    let diff: f32 = max(dot(normal, light_direction), 0.0);

    let reflect_direction: vec3f = reflect(-light_direction, normal);
    let shiness: f32 = max(object_ubo.shiness, 1.0);
    let spec: f32 = pow(max(dot(view_direction, reflect_direction), 0.0), shiness);

    // Calculate attenuation, or light falloff over distance.
    let attenuation: f32 = 1.0 / max(light.constant + light.linear * distance + light.quadratic * (distance * distance), 1e-4);

    var ambient: vec3f = ambient_color.rgb;
    var diffuse: vec3f = light.color.rgb * diff;
    var specular: vec3f = light.color.rgb * spec;
    
    if (global_ubo.mode == 0) {
        diffuse *= diff_samp.rgb;
        ambient *= diff_samp.rgb;
        specular *= spec_samp.rgb;
    }

    return vec4f(max((ambient + diffuse + specular) * attenuation, vec3f(0.0)), 0.0);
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

fn env_brdf_approx(f0: vec3f, roughness: f32, ndotv: f32) -> vec3f {
    let c0 = vec4f(-1.0, -0.0275, -0.572, 0.022);
    let c1 = vec4f(1.0, 0.0425, 1.04, -0.04);
    let r = roughness * c0 + c1;
    let a004 = min(r.x * r.x, exp2(-9.28 * ndotv)) * r.x + r.y;
    let ab = vec2f(-1.04, 1.04) * a004 + r.zw;
    return max(f0 * ab.x + vec3f(ab.y), vec3f(0.0));
}

fn sample_env_linear(dir: vec3f) -> vec3f {
    let safe_dir = select(vec3f(0.0, 1.0, 0.0), normalize(dir), dot(dir, dir) > 1e-6);
    let s = clamp(textureSampleLevel(env_cubemap, env_sampler, safe_dir, 0.0).rgb, vec3f(0.0), vec3f(16.0));
    return pow(max(s, vec3f(0.0)), vec3f(2.2));
}

struct Basis {
    tangent: vec3f,
    bitangent: vec3f,
};

fn build_basis(n: vec3f) -> Basis {
    let up = select(vec3f(1.0, 0.0, 0.0), vec3f(0.0, 1.0, 0.0), abs(n.y) < 0.999);
    let t = normalize(cross(up, n));
    let b = cross(n, t);
    return Basis(t, b);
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

fn calculate_pbr(normal: vec3f, view_direction: vec3f, ambient_color: vec4f, diff_samp: vec4f, spec_samp: vec3f, frag_position: vec3f, view_depth: f32) -> vec3f {
    let base_srgb = select(vec3f(0.8), diff_samp.rgb * object_ubo.diffuse_color.rgb, global_ubo.mode == 0);
    let albedo = pow(max(base_srgb, vec3f(0.0)), vec3f(2.2));

    var roughness: f32 = 0.65;
    var metallic: f32 = 0.0;
    var ao: f32 = 1.0;

    let is_packed_orm = (abs(spec_samp.g - spec_samp.b) > 0.02 || abs(spec_samp.r - spec_samp.g) > 0.02);
    if (global_ubo.mode == 0) {
        if (is_packed_orm) {
            roughness = clamp(spec_samp.g, 0.05, 1.0);
            metallic = clamp(spec_samp.b, 0.0, 1.0);
            ao = select(1.0, clamp(spec_samp.r, 0.05, 1.0), spec_samp.r > 0.01);
        } else {
            metallic = 0.0;
            ao = 1.0;
            let spec_max = max(spec_samp.r, max(spec_samp.g, spec_samp.b));
            if (spec_max < 0.01) {
                let s = max(object_ubo.shiness, 0.0);
                roughness = select(clamp(sqrt(2.0 / (s + 2.0)), 0.15, 0.92), clamp(1.0 - s, 0.08, 0.95), s <= 1.0);
            } else {
                roughness = clamp(1.0 - spec_samp.g * 0.75, 0.12, 0.92);
            }
        }
    }

    let f0 = mix(vec3f(0.04), albedo, metallic);
    let shadow = calculate_shadow(frag_position, view_depth, normal, object_ubo.dir_light.direction.xyz);

    var lo = vec3f(0.0);
    // Directional light
    let dir_l_raw = -object_ubo.dir_light.direction.xyz;
    let dir_l = select(vec3f(0.0, 1.0, 0.0), normalize(dir_l_raw), dot(dir_l_raw, dir_l_raw) > 1e-6);
    let dir_radiance = max(object_ubo.dir_light.color.rgb, vec3f(0.0)) * 2.5;
    lo += evaluate_pbr_light(dir_radiance, dir_l, normal, view_direction, albedo, metallic, roughness, f0) * (1.0 - shadow);

    // Point lights
    for (var i = 0; i < object_ubo.num_p_lights; i++) {
        let light_vec = object_ubo.p_lights[i].position.xyz - frag_position;
        let dist = length(light_vec);
        let l = select(vec3f(0.0, 1.0, 0.0), light_vec / dist, dist > 1e-4);
        let attenuation = 1.0 / max(
            object_ubo.p_lights[i].constant +
            object_ubo.p_lights[i].linear * dist +
            object_ubo.p_lights[i].quadratic * (dist * dist),
            1e-4);
        let radiance = max(object_ubo.p_lights[i].color.rgb, vec3f(0.0)) * 2.5 * attenuation;
        lo += evaluate_pbr_light(radiance, l, normal, view_direction, albedo, metallic, roughness, f0);
    }

    // Ambient / skybox-driven IBL
    var ambient = vec3f(0.0);
    if (global_ubo.pbr_params.y >= 0.5) {
        let ndotv = max(dot(normal, view_direction), 0.0);
        let f_ibl = fresnel_schlick_roughness(ndotv, f0, roughness);
        let ks_ibl = f_ibl;
        let kd_ibl = (vec3f(1.0) - ks_ibl) * (1.0 - metallic);

        // 5-tap hemisphere diffuse irradiance approximation.
        let nb_basis = build_basis(normal);
        var irradiance = sample_env_linear(normal) * 0.36;
        irradiance += sample_env_linear(normal + nb_basis.tangent * 0.65) * 0.16;
        irradiance += sample_env_linear(normal - nb_basis.tangent * 0.65) * 0.16;
        irradiance += sample_env_linear(normal + nb_basis.bitangent * 0.65) * 0.16;
        irradiance += sample_env_linear(normal - nb_basis.bitangent * 0.65) * 0.16;
        let diffuse_ibl = irradiance * albedo;

        // 5-tap roughness-cone specular reflection approximation.
        let refl = reflect(-view_direction, normal);
        let rb_basis = build_basis(refl);
        let spread = roughness * roughness * 0.55;
        var prefiltered = sample_env_linear(refl) * 0.36;
        prefiltered += sample_env_linear(refl + rb_basis.tangent * spread) * 0.16;
        prefiltered += sample_env_linear(refl - rb_basis.tangent * spread) * 0.16;
        prefiltered += sample_env_linear(refl + rb_basis.bitangent * spread) * 0.16;
        prefiltered += sample_env_linear(refl - rb_basis.bitangent * spread) * 0.16;
        let brdf = env_brdf_approx(f0, roughness, ndotv);
        let specular_ibl = prefiltered * brdf;

        ambient = (kd_ibl * diffuse_ibl + specular_ibl) * global_ubo.pbr_params.z * ao;
    } else {
        ambient = pow(max(ambient_color.rgb, vec3f(0.0)), vec3f(2.2)) * albedo * ao;
    }

    let linear_hdr = clamp(ambient + lo, vec3f(0.0), vec3f(65000.0));
    return pow(max(linear_hdr, vec3f(0.0)), vec3f(1.0 / 2.2));
}

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
	var out: VertexOutput; // create the output struct

	out.position = global_ubo.projection * global_ubo.view * object_ubo.model * vec4f(in.position, 1.0); // same as what we used to directly return

    out.tex_coord = in.texcoord;
    out.color = in.color;

	// Fragment position in world space.
	out.frag_position = (object_ubo.model * vec4f(in.position, 1.0)).rgb;
	// Copy the normal over.
    let m3_model = mat3x3<f32>(
        object_ubo.model[0].xyz,
        object_ubo.model[1].xyz,
        object_ubo.model[2].xyz,
    );
    out.normal = normalize(m3_model * in.normal);
	out.tangent = normalize(m3_model * in.tangent);

	out.ambient = global_ubo.ambient_color;
    out.view_position = global_ubo.view_position;
    out.view_depth = -(global_ubo.view * vec4f(out.frag_position, 1.0)).z;
	return out;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    var TBN : mat3x3<f32>;

    var normal : vec3f = in.normal;
    var tangent : vec3f = in.tangent;
    tangent = (tangent - dot(tangent, normal) *  normal);
    var bitangent : vec3f = cross(in.normal, in.tangent);
    TBN = mat3x3<f32>(tangent, bitangent, normal);

    // Sample maps once in uniform control flow before lighting calculations.
    var local_normal : vec3f = 2.0 * textureSample(normal_texture, normal_sampler, in.tex_coord).rgb - 1.0;
    var diff_samp : vec4f = textureSample(diffuse_texture, diffuse_sampler, in.tex_coord);
    var spec_samp : vec4f = textureSample(specular_texture, specular_sampler, in.tex_coord);
    let mapped_normal : vec3f = TBN * local_normal;
    if (dot(mapped_normal, mapped_normal) > 1e-6) {
        normal = normalize(mapped_normal);
    } else if (dot(in.normal, in.normal) > 1e-6) {
        normal = normalize(in.normal);
    } else {
        normal = vec3f(0.0, 1.0, 0.0);
    }

    var color = vec4f(1.0);
    if (global_ubo.mode == 0 || global_ubo.mode == 1) {
        let view_dir_raw: vec3f = in.view_position - in.frag_position;
        let view_direction: vec3f = select(vec3f(0.0, 0.0, 1.0), normalize(view_dir_raw), dot(view_dir_raw, view_dir_raw) > 1e-6);

        if (global_ubo.pbr_params.x >= 0.5) {
            let pbr_rgb = calculate_pbr(normal, view_direction, in.ambient, diff_samp, spec_samp.rgb, in.frag_position, in.view_depth);
            color = vec4f(clamp(pbr_rgb, vec3f(0.0), vec3f(65000.0)), clamp(diff_samp.a, 0.0, 1.0));
        } else {
            // Directional lighting calculation (preserves clamped diffuse alpha).
            let dir_result = calculate_directional_light(object_ubo.dir_light, normal, in.ambient, diff_samp, spec_samp, view_direction, in.frag_position, in.view_depth);
            var total_rgb = dir_result.rgb;

            // Point lights add RGB radiance only so HDR alpha stays in [0, 1] for blending.
            for (var i = 0; i < object_ubo.num_p_lights; i++) {
                total_rgb += calculate_point_light(object_ubo.p_lights[i], normal, in.ambient, diff_samp, spec_samp, in.frag_position, view_direction).rgb;
            }

            color = vec4f(max(total_rgb, vec3f(0.0)), clamp(dir_result.a, 0.0, 1.0));
        }

        if (global_ubo.pbr_params.w >= 0.5) {
            let dbg_c = select_shadow_cascade(in.view_depth);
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
