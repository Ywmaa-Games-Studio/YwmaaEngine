// An example of a look of one's own: bands with a color for the shade, which the material chooses, and holes. It is one of
// the objects of --look-demo.

struct material_values {
    tint: vec4f,        // @color
    shade: vec4f,       // Of the places that the sun doesn't reach. @color @default(0.2, 0.1, 0.5, 1)
    bands: f32,         // @range(1, 8) @default(4)
    gap: f32,           // How much of each stripe is missing. @range(0, 1) @default(0.3)
    stripe_height: f32, // @default(0.25)
};

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    (*s).albedo = m.tint.rgb;
    (*s).alpha = select(1.0, 0.0, fract(in.uv.y / m.stripe_height) < m.gap);
}

fn light(l: light_input, s: surface, m: material_values) -> vec3f {
    let lit = ceil(max(dot(s.normal, l.direction), 0.0) * l.shadow * m.bands) / m.bands;
    if (l.is_sun) {
        return l.color * mix(to_linear(m.shade.rgb), s.albedo, lit);
    }
    return s.albedo * l.color * lit * l.fade;
}

// The same as toon, and more of it.
fn ambient(a: ambient_input, s: surface) -> vec3f {
    return ambient_toon(a, s) * 1.5;
}
