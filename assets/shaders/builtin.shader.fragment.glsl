#version 450

layout(location = 0) out vec4 out_color;

struct directional_light {
    vec4 color;
    vec4 direction;
};

struct point_light {
    vec4 color;
    vec4 position;
    // Usually 1, make sure denominator never gets smaller than 1
    float constant_f;
    // Reduces light intensity linearly
    float linear;
    // Makes the light fall off slower at longer distances.
    float quadratic;
    float padding;
};

const int MAX_POINT_LIGHTS = 10;
const float PI = 3.14159265359;

layout(set = 0, binding = 0) uniform global_uniform_object {
    mat4 projection;
    mat4 view;
    mat4 light_space_0;
    mat4 light_space_1;
    mat4 light_space_2;
    mat4 light_space_3;
    vec4 cascade_splits;
    vec4 ambient_color;
    vec3 view_position;
    int mode;
    // x = pbr_enabled, y = ibl_enabled, z = ibl_intensity, w = debug_shadow_cascades
    vec4 pbr_params;
} global_ubo;

layout(set = 1, binding = 0) uniform local_uniform_object {
    vec4 diffuse_color;
    directional_light dir_light;
    point_light p_lights[MAX_POINT_LIGHTS];
    int num_p_lights;
    float shiness;
} object_ubo;

// Samplers
// Samplers, diffuse, spec
const int SAMP_DIFFUSE = 0;
const int SAMP_SPECULAR = 1;
const int SAMP_NORMAL = 2;
layout(set = 0, binding = 1) uniform sampler2D shadow_map;
layout(set = 0, binding = 2) uniform samplerCube env_cubemap;
layout(set = 1, binding = 1) uniform sampler2D samplers[3];

layout(location = 0) flat in int in_mode;
// Data Transfer Object
layout(location = 1) in struct dto {
    vec4 ambient;
	vec2 tex_coord;
    vec3 normal;
	vec3 view_position;
	vec3 frag_position;
    vec4 color;
	vec3 tangent;
	float view_depth;
} in_dto;

mat3 TBN;

int select_shadow_cascade(float view_depth);
float calculate_shadow(vec3 frag_position, float view_depth, vec3 normal, vec3 light_dir);
vec4 calculate_directional_light(directional_light light, vec3 normal, vec3 view_direction);
vec4 calculate_point_light(point_light light, vec3 normal, vec3 frag_position, vec3 view_direction);

float distribution_ggx(vec3 n, vec3 h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float ndoth = max(dot(n, h), 0.0);
    float ndoth2 = ndoth * ndoth;
    float denom = (ndoth2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;
    return a2 / max(denom, 1e-5);
}

float geometry_schlick_ggx(float ndotv, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return ndotv / max(ndotv * (1.0 - k) + k, 1e-5);
}

float geometry_smith(vec3 n, vec3 v, vec3 l, float roughness) {
    float ndotv = max(dot(n, v), 0.0);
    float ndotl = max(dot(n, l), 0.0);
    return geometry_schlick_ggx(ndotv, roughness) * geometry_schlick_ggx(ndotl, roughness);
}

vec3 fresnel_schlick(float cos_theta, vec3 f0) {
    float c = clamp(1.0 - cos_theta, 0.0, 1.0);
    return f0 + (1.0 - f0) * pow(c, 5.0);
}

vec3 fresnel_schlick_roughness(float cos_theta, vec3 f0, float roughness) {
    float c = clamp(1.0 - cos_theta, 0.0, 1.0);
    return f0 + (max(vec3(1.0 - roughness), f0) - f0) * pow(c, 5.0);
}

vec3 env_brdf_approx(vec3 f0, float roughness, float ndotv) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndotv)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    return max(f0 * ab.x + vec3(ab.y), vec3(0.0));
}

vec3 sample_env_linear(vec3 dir) {
    vec3 safe_dir = (dot(dir, dir) > 1e-6) ? normalize(dir) : vec3(0.0, 1.0, 0.0);
    vec3 s = clamp(texture(env_cubemap, safe_dir).rgb, vec3(0.0), vec3(16.0));
    return pow(max(s, vec3(0.0)), vec3(2.2));
}

void build_basis(vec3 n, out vec3 tangent, out vec3 bitangent) {
    vec3 up = (abs(n.y) < 0.999) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    tangent = normalize(cross(up, n));
    bitangent = cross(n, tangent);
}

vec3 evaluate_pbr_light(vec3 radiance, vec3 l, vec3 n, vec3 v, vec3 albedo, float metallic, float roughness, vec3 f0) {
    float ndotl = max(dot(n, l), 0.0);
    if (ndotl <= 0.0) {
        return vec3(0.0);
    }
    vec3 h_raw = v + l;
    vec3 h = (dot(h_raw, h_raw) > 1e-6) ? normalize(h_raw) : n;
    float ndf = distribution_ggx(n, h, roughness);
    float g = geometry_smith(n, v, l, roughness);
    vec3 f = fresnel_schlick(max(dot(h, v), 0.0), f0);

    vec3 numerator = ndf * g * f;
    float denom = 4.0 * max(dot(n, v), 0.0) * ndotl + 1e-4;
    vec3 specular = numerator / denom;

    vec3 ks = f;
    vec3 kd = (vec3(1.0) - ks) * (1.0 - metallic);
    return (kd * albedo / PI + specular) * radiance * ndotl;
}

vec3 calculate_pbr(vec3 normal, vec3 view_direction, vec4 diff_samp, vec3 spec_samp) {
    vec3 base_srgb = (in_mode == 0) ? (diff_samp.rgb * object_ubo.diffuse_color.rgb) : vec3(0.8);
    vec3 albedo = pow(max(base_srgb, vec3(0.0)), vec3(2.2));

    float roughness = 0.65;
    float metallic = 0.0;
    float ao = 1.0;

    bool is_packed_orm = (abs(spec_samp.g - spec_samp.b) > 0.02 || abs(spec_samp.r - spec_samp.g) > 0.02);
    if (in_mode == 0) {
        if (is_packed_orm) {
            roughness = clamp(spec_samp.g, 0.05, 1.0);
            metallic = clamp(spec_samp.b, 0.0, 1.0);
            ao = (spec_samp.r > 0.01) ? clamp(spec_samp.r, 0.05, 1.0) : 1.0;
        } else {
            metallic = 0.0;
            ao = 1.0;
            float spec_max = max(spec_samp.r, max(spec_samp.g, spec_samp.b));
            if (spec_max < 0.01) {
                float s = max(object_ubo.shiness, 0.0);
                roughness = (s <= 1.0) ? clamp(1.0 - s, 0.08, 0.95) : clamp(sqrt(2.0 / (s + 2.0)), 0.15, 0.92);
            } else {
                roughness = clamp(1.0 - spec_samp.g * 0.75, 0.12, 0.92);
            }
        }
    }

    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    float shadow = calculate_shadow(in_dto.frag_position, in_dto.view_depth, normal, object_ubo.dir_light.direction.xyz);

    vec3 lo = vec3(0.0);
    // Directional light
    vec3 dir_l_raw = -object_ubo.dir_light.direction.xyz;
    vec3 dir_l = (dot(dir_l_raw, dir_l_raw) > 1e-6) ? normalize(dir_l_raw) : vec3(0.0, 1.0, 0.0);
    vec3 dir_radiance = max(object_ubo.dir_light.color.rgb, vec3(0.0)) * 2.5;
    lo += evaluate_pbr_light(dir_radiance, dir_l, normal, view_direction, albedo, metallic, roughness, f0) * (1.0 - shadow);

    // Point lights
    for (int i = 0; i < object_ubo.num_p_lights; ++i) {
        vec3 light_vec = object_ubo.p_lights[i].position.xyz - in_dto.frag_position;
        float dist = length(light_vec);
        vec3 l = (dist > 1e-4) ? (light_vec / dist) : vec3(0.0, 1.0, 0.0);
        float attenuation = 1.0 / max(
            object_ubo.p_lights[i].constant_f +
            object_ubo.p_lights[i].linear * dist +
            object_ubo.p_lights[i].quadratic * (dist * dist),
            1e-4);
        vec3 radiance = max(object_ubo.p_lights[i].color.rgb, vec3(0.0)) * 2.5 * attenuation;
        lo += evaluate_pbr_light(radiance, l, normal, view_direction, albedo, metallic, roughness, f0);
    }

    // Ambient / skybox-driven IBL
    vec3 ambient = vec3(0.0);
    if (global_ubo.pbr_params.y >= 0.5) {
        float ndotv = max(dot(normal, view_direction), 0.0);
        vec3 f_ibl = fresnel_schlick_roughness(ndotv, f0, roughness);
        vec3 ks_ibl = f_ibl;
        vec3 kd_ibl = (vec3(1.0) - ks_ibl) * (1.0 - metallic);

        // 5-tap hemisphere diffuse irradiance approximation.
        vec3 nt;
        vec3 nb;
        build_basis(normal, nt, nb);
        vec3 irradiance = sample_env_linear(normal) * 0.36;
        irradiance += sample_env_linear(normal + nt * 0.65) * 0.16;
        irradiance += sample_env_linear(normal - nt * 0.65) * 0.16;
        irradiance += sample_env_linear(normal + nb * 0.65) * 0.16;
        irradiance += sample_env_linear(normal - nb * 0.65) * 0.16;
        vec3 diffuse_ibl = irradiance * albedo;

        // 5-tap roughness-cone specular reflection approximation.
        vec3 refl = reflect(-view_direction, normal);
        vec3 rt;
        vec3 rb;
        build_basis(refl, rt, rb);
        float spread = roughness * roughness * 0.55;
        vec3 prefiltered = sample_env_linear(refl) * 0.36;
        prefiltered += sample_env_linear(refl + rt * spread) * 0.16;
        prefiltered += sample_env_linear(refl - rt * spread) * 0.16;
        prefiltered += sample_env_linear(refl + rb * spread) * 0.16;
        prefiltered += sample_env_linear(refl - rb * spread) * 0.16;
        vec3 brdf = env_brdf_approx(f0, roughness, ndotv);
        vec3 specular_ibl = prefiltered * brdf;

        ambient = (kd_ibl * diffuse_ibl + specular_ibl) * global_ubo.pbr_params.z * ao;
    } else {
        ambient = pow(max(in_dto.ambient.rgb, vec3(0.0)), vec3(2.2)) * albedo * ao;
    }

    vec3 linear_hdr = clamp(ambient + lo, vec3(0.0), vec3(65000.0));
    return pow(max(linear_hdr, vec3(0.0)), vec3(1.0 / 2.2));
}

void main() {
    vec3 normal = in_dto.normal;
    vec3 tangent = in_dto.tangent;
    tangent = (tangent - dot(tangent, normal) *  normal);
    vec3 bitangent = cross(in_dto.normal, in_dto.tangent);
    TBN = mat3(tangent, bitangent, normal);

    // Update the normal to use a sample from the normal map.
    vec3 local_normal = 2.0 * texture(samplers[SAMP_NORMAL], in_dto.tex_coord).rgb - 1.0;
    vec3 mapped_normal = TBN * local_normal;
    if (dot(mapped_normal, mapped_normal) > 1e-6) {
        normal = normalize(mapped_normal);
    } else if (dot(in_dto.normal, in_dto.normal) > 1e-6) {
        normal = normalize(in_dto.normal);
    } else {
        normal = vec3(0.0, 1.0, 0.0);
    }
    if(in_mode == 0 || in_mode == 1) { // lighting mode
        vec3 view_dir_raw = in_dto.view_position - in_dto.frag_position;
        vec3 view_direction = (dot(view_dir_raw, view_dir_raw) > 1e-6) ? normalize(view_dir_raw) : vec3(0.0, 0.0, 1.0);

        if (global_ubo.pbr_params.x >= 0.5) {
            vec4 diff_samp = texture(samplers[SAMP_DIFFUSE], in_dto.tex_coord);
            vec3 spec_samp = texture(samplers[SAMP_SPECULAR], in_dto.tex_coord).rgb;
            vec3 pbr_rgb = calculate_pbr(normal, view_direction, diff_samp, spec_samp);
            out_color = vec4(clamp(pbr_rgb, vec3(0.0), vec3(65000.0)), clamp(diff_samp.a, 0.0, 1.0));
        } else {
            // Directional lighting calculation (preserves clamped diffuse alpha).
            vec4 dir_result = calculate_directional_light(object_ubo.dir_light, normal, view_direction);
            vec3 total_rgb = dir_result.rgb;

            // Point lights add RGB radiance only so HDR alpha stays in [0, 1] for blending.
            for(int i = 0; i < object_ubo.num_p_lights; ++i) {
                total_rgb += calculate_point_light(object_ubo.p_lights[i], normal, in_dto.frag_position, view_direction).rgb;
            }

            out_color = vec4(max(total_rgb, vec3(0.0)), clamp(dir_result.a, 0.0, 1.0));
        }

        if (global_ubo.pbr_params.w >= 0.5) {
            int dbg_c = select_shadow_cascade(in_dto.view_depth);
            vec3 tint = vec3(1.0, 0.25, 0.25);
            if (dbg_c == 0) {
                tint = vec3(0.2, 1.0, 0.35);
            } else if (dbg_c == 1) {
                tint = vec3(0.2, 0.75, 1.0);
            } else if (dbg_c == 2) {
                tint = vec3(1.0, 0.9, 0.2);
            }
            out_color.rgb = mix(out_color.rgb, tint, 0.28);
        }
    } else if(in_mode == 2) { // normal maps debugging view
        out_color = vec4(abs(normal), 1.0);
    }
}

int select_shadow_cascade(float view_depth) {
    if (view_depth < global_ubo.cascade_splits.x) {
        return 0;
    } else if (view_depth < global_ubo.cascade_splits.y) {
        return 1;
    } else if (view_depth < global_ubo.cascade_splits.z) {
        return 2;
    }
    return 3;
}

float sample_cascade_shadow(int cascade_idx, vec3 frag_position, vec3 normal, vec3 light_dir) {
    mat4 ls = global_ubo.light_space_0;
    float bias_scale = 0.55;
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

    vec4 light_space_pos = ls * vec4(frag_position, 1.0);
    vec3 proj = light_space_pos.xyz / light_space_pos.w;
    vec2 local_uv = vec2(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (proj.z <= 0.0 || proj.z >= 1.0 || local_uv.x < 0.0 || local_uv.x > 1.0 || local_uv.y < 0.0 || local_uv.y > 1.0) {
        return 0.0;
    }

    vec2 texel_size = 1.0 / vec2(textureSize(shadow_map, 0));
    float col = float(cascade_idx % 2);
    float row = float(cascade_idx / 2);
    vec2 tile_min = vec2(col, row) * 0.5;
    vec2 tile_max = tile_min + vec2(0.5);
    vec2 atlas_uv = tile_min + local_uv * 0.5;

    float bias = max(0.0022 * (1.0 - max(dot(normal, -light_dir), 0.0)), 0.0006) * bias_scale;
    float current_depth = proj.z;
    vec2 clamp_min = tile_min + texel_size;
    vec2 clamp_max = tile_max - texel_size;

    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 sample_uv = clamp(atlas_uv + vec2(x, y) * texel_size, clamp_min, clamp_max);
            float pcf_depth = texture(shadow_map, sample_uv).r;
            shadow += (current_depth - bias > pcf_depth) ? 1.0 : 0.0;
        }
    }
    shadow /= 9.0;

    if (cascade_idx == 3) {
        float xy_edge = 1.0 - smoothstep(0.88, 1.0, max(abs(proj.x), abs(proj.y)));
        float z_edge = smoothstep(0.0, 0.05, proj.z) * (1.0 - smoothstep(0.92, 1.0, proj.z));
        shadow *= (xy_edge * z_edge);
    }
    return shadow;
}

float calculate_shadow(vec3 frag_position, float view_depth, vec3 normal, vec3 light_dir) {
    if (global_ubo.cascade_splits.w <= 0.0) {
        return 0.0;
    }
    int c = select_shadow_cascade(view_depth);
    float s0 = sample_cascade_shadow(c, frag_position, normal, light_dir);

    if (c < 3) {
        float split_far = (c == 0) ? global_ubo.cascade_splits.x : ((c == 1) ? global_ubo.cascade_splits.y : global_ubo.cascade_splits.z);
        float blend_band = max(split_far * 0.12, 0.001);
        if (view_depth > split_far - blend_band) {
            float s1 = sample_cascade_shadow(c + 1, frag_position, normal, light_dir);
            float t = smoothstep(split_far - blend_band, split_far, view_depth);
            return mix(s0, s1, t);
        }
    }
    return s0;
}

vec4 calculate_directional_light(directional_light light, vec3 normal, vec3 view_direction) {
    float diffuse_factor = max(dot(normal, -light.direction.xyz), 0.0);

    vec3 half_raw = view_direction - light.direction.xyz;
    vec3 half_direction = (dot(half_raw, half_raw) > 1e-6) ? normalize(half_raw) : normal;
    float shiness = max(object_ubo.shiness, 1.0);
    float specular_factor = pow(max(dot(half_direction, normal), 0.0), shiness);

    vec4 diff_samp = texture(samplers[SAMP_DIFFUSE], in_dto.tex_coord);
    vec3 ambient = (in_dto.ambient * object_ubo.diffuse_color).rgb;
    vec3 diffuse = light.color.rgb * diffuse_factor;
    vec3 specular = light.color.rgb * specular_factor;
    
    if(in_mode == 0) {
        diffuse *= diff_samp.rgb;
        ambient *= diff_samp.rgb;
        specular *= texture(samplers[SAMP_SPECULAR], in_dto.tex_coord).rgb;
    }

    float shadow = calculate_shadow(in_dto.frag_position, in_dto.view_depth, normal, light.direction.xyz);
    return vec4(max(ambient + (diffuse + specular) * (1.0 - shadow), vec3(0.0)), clamp(diff_samp.a, 0.0, 1.0));
}

vec4 calculate_point_light(point_light light, vec3 normal, vec3 frag_position, vec3 view_direction) {
    vec3 light_vec = light.position.xyz - frag_position;
    float distance = length(light_vec);
    vec3 light_direction = (distance > 1e-4) ? (light_vec / distance) : vec3(0.0, 1.0, 0.0);
    float diff = max(dot(normal, light_direction), 0.0);

    vec3 reflect_direction = reflect(-light_direction, normal);
    float shiness = max(object_ubo.shiness, 1.0);
    float spec = pow(max(dot(view_direction, reflect_direction), 0.0), shiness);

    // Calculate attenuation, or light falloff over distance.
    float attenuation = 1.0 / max(light.constant_f + light.linear * distance + light.quadratic * (distance * distance), 1e-4);

    vec3 ambient = in_dto.ambient.rgb;
    vec3 diffuse = light.color.rgb * diff;
    vec3 specular = light.color.rgb * spec;
    
    if(in_mode == 0) {
        vec3 diff_samp = texture(samplers[SAMP_DIFFUSE], in_dto.tex_coord).rgb;
        diffuse *= diff_samp;
        ambient *= diff_samp;
        specular *= texture(samplers[SAMP_SPECULAR], in_dto.tex_coord).rgb;
    }

    return vec4(max((ambient + diffuse + specular) * attenuation, vec3(0.0)), 0.0);
}