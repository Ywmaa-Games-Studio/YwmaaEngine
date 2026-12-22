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
    @location(7) light_space_pos: vec4f,
};

struct global_uniform_object {
    projection: mat4x4<f32>,
    view: mat4x4<f32>,
    light_space: mat4x4<f32>,
    ambient_color: vec4f,
    view_position: vec3f,
    mode: u32,
};
//struct model_uniform_object {
//    model: mat4x4<f32>,
//};

const MAX_POINT_LIGHTS = 10;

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

//var<push_constant> push_constants: model_uniform_object;


fn calculate_shadow(light_space_pos: vec4f, normal: vec3f, light_dir: vec3f) -> f32 {
    let proj = light_space_pos.xyz / light_space_pos.w;
    let uv = vec2f(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (proj.z <= 0.0 || proj.z >= 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 0.0;
    }

    let bias = max(0.0025 * (1.0 - max(dot(normal, -light_dir), 0.0)), 0.0008);
    let current_depth = proj.z;
    let dims = vec2i(textureDimensions(shadow_map));
    let base_coord = vec2i(uv * vec2f(dims));
    let max_coord = dims - vec2i(1, 1);

    var shadow: f32 = 0.0;
    for (var x: i32 = -1; x <= 1; x++) {
        for (var y: i32 = -1; y <= 1; y++) {
            let coord = clamp(base_coord + vec2i(x, y), vec2i(0, 0), max_coord);
            let pcf_depth = textureLoad(shadow_map, coord, 0);
            if (current_depth - bias > pcf_depth) {
                shadow += 1.0;
            }
        }
    }
    let xy_edge = 1.0 - smoothstep(0.88, 1.0, max(abs(proj.x), abs(proj.y)));
    let z_edge = smoothstep(0.0, 0.05, proj.z) * (1.0 - smoothstep(0.92, 1.0, proj.z));
    return (shadow / 9.0) * (xy_edge * z_edge);
}

fn calculate_directional_light(light: directional_light, normal: vec3f, ambient_color: vec4f, diff_samp: vec4f, spec_samp: vec4f, view_direction: vec3f, light_space_pos: vec4f) -> vec4f {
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

    let shadow = calculate_shadow(light_space_pos, normal, light.direction.xyz);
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
    out.light_space_pos = global_ubo.light_space * vec4f(out.frag_position, 1.0);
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

        // Directional lighting calculation (preserves clamped diffuse alpha).
        let dir_result = calculate_directional_light(object_ubo.dir_light, normal, in.ambient, diff_samp, spec_samp, view_direction, in.light_space_pos);
        var total_rgb = dir_result.rgb;

        // Point lights add RGB radiance only so HDR alpha stays in [0, 1] for blending.
        for (var i = 0; i < object_ubo.num_p_lights; i++) {
            total_rgb += calculate_point_light(object_ubo.p_lights[i], normal, in.ambient, diff_samp, spec_samp, in.frag_position, view_direction).rgb;
        }

        color = vec4f(max(total_rgb, vec3f(0.0)), clamp(dir_result.a, 0.0, 1.0));
    } else if (global_ubo.mode == 2) {
        color = vec4f(abs(normal), 1.0);
    }
    
    return color;
}
