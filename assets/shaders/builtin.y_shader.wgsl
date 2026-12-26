// The built-in material: the values and textures of glTF. Keys of .y_material files are explained in material_loader.h.

// MATERIAL_CONFIG in resource_types.h.
struct material_values {
    albedo: vec4f,              // @color
    emissive: vec3f,            // @color @default(0)
    emissive_strength: f32,     // @default(1)
    metallic: f32,              // @range(0, 1) @default(0)
    roughness: f32,             // @range(0, 1) @default(1)
    // What black and white in the texture mean.
    roughness_range: vec2f,     // @default(0, 1)
    normal_scale: f32,          // @default(1)
    occlusion: f32,             // @range(0, 1) @default(1)
};
// @texture albedo_map: color
// @texture metallic_roughness_map: metallic_roughness
// @texture normal_map: normal
// @texture occlusion_map: occlusion
// @texture emissive_map: emissive

const FLAG_OCCLUSION_PACKED = 0x1000000u;

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    let albedo = sample_albedo_map(in.uv);
    let metallic_roughness = sample_metallic_roughness_map(in.uv);
    let normal = sample_normal_map(in.uv);
    let uv_dx = branch_dx(in.uv);
    let uv_dy = branch_dy(in.uv);

    // Few materials have these, so the others don't pay for them.
    var occlusion = select(1.0, metallic_roughness.r, (m.material_flags & FLAG_OCCLUSION_PACKED) != 0u);
    if (has_occlusion_map()) {
        occlusion = sample_occlusion_map_in_branch(in.uv, uv_dx, uv_dy).r;
    }
    if (any(m.emissive > vec3f(0.0))) {
        var glow = m.emissive;
        if (has_emissive_map()) {
            glow *= sample_emissive_map_in_branch(in.uv, uv_dx, uv_dy).rgb;
        }
        (*s).emissive = to_linear(glow) * m.emissive_strength;
    }

    (*s).albedo = albedo.rgb * m.albedo.rgb;
    (*s).alpha = albedo.a * m.albedo.a;
    (*s).normal = normal_direction_from_map(in, normal.rgb, m.normal_scale);
    (*s).metallic = m.metallic * metallic_roughness.b;
    (*s).roughness = m.roughness * mix(m.roughness_range.x, m.roughness_range.y, metallic_roughness.g);
    (*s).occlusion = mix(1.0, occlusion, m.occlusion);
}
