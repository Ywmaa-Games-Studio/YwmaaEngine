// An example of an outline with a color of its own, for the example outlines: it glows, and a stripe runs around it.

struct material_values {
    tint: vec4f,      // @color
    glow: vec3f,      // Of the outline. @color @default(0.1, 0.8, 1)
    thickness: f32,   // Of the outline, in centimeters. @range(0, 20) @default(4)
};

// @outline thickness * 0.01
fn outline(in: surface_input, m: material_values) -> vec3f {
    let stripe = 0.5 + 0.5 * sin((in.world_position.x + in.world_position.y + in.world_position.z) * 5.0 - in.time * 4.0);
    // Above 1 is brighter than white, for the bloom.
    return m.glow * (0.4 + 1.2 * stripe);
}

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    (*s).albedo = m.tint.rgb;
    (*s).roughness = 0.6;
}
