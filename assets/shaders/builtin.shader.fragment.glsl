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
	vec4 light_space_pos;
} in_dto;

mat3 TBN;

float calculate_shadow(vec4 light_space_pos, vec3 normal, vec3 light_dir);
vec4 calculate_directional_light(directional_light light, vec3 normal, vec3 view_direction);
vec4 calculate_point_light(point_light light, vec3 normal, vec3 frag_position, vec3 view_direction);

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

        // Directional lighting calculation (preserves clamped diffuse alpha).
        vec4 dir_result = calculate_directional_light(object_ubo.dir_light, normal, view_direction);
        vec3 total_rgb = dir_result.rgb;

        // Point lights add RGB radiance only so HDR alpha stays in [0, 1] for blending.
        for(int i = 0; i < object_ubo.num_p_lights; ++i) {
            total_rgb += calculate_point_light(object_ubo.p_lights[i], normal, in_dto.frag_position, view_direction).rgb;
        }

        out_color = vec4(max(total_rgb, vec3(0.0)), clamp(dir_result.a, 0.0, 1.0));
    } else if(in_mode == 2) { // normal maps debugging view
        out_color = vec4(abs(normal), 1.0);
    }
}

float calculate_shadow(vec4 light_space_pos, vec3 normal, vec3 light_dir) {
    vec3 proj = light_space_pos.xyz / light_space_pos.w;
    vec2 uv = vec2(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (proj.z <= 0.0 || proj.z >= 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 0.0;
    }

    float bias = max(0.0025 * (1.0 - max(dot(normal, -light_dir), 0.0)), 0.0008);
    float current_depth = proj.z;
    vec2 texel_size = 1.0 / vec2(textureSize(shadow_map, 0));
    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            float pcf_depth = texture(shadow_map, uv + vec2(x, y) * texel_size).r;
            shadow += (current_depth - bias > pcf_depth) ? 1.0 : 0.0;
        }
    }
    float xy_edge = 1.0 - smoothstep(0.88, 1.0, max(abs(proj.x), abs(proj.y)));
    float z_edge = smoothstep(0.0, 0.05, proj.z) * (1.0 - smoothstep(0.92, 1.0, proj.z));
    return (shadow / 9.0) * (xy_edge * z_edge);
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

    float shadow = calculate_shadow(in_dto.light_space_pos, normal, light.direction.xyz);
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