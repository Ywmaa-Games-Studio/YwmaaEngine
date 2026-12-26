// For the picture tests: stripes that wind around a box, with gaps between them, also in the shadow. It uses a bit of
// everything that an author can.

struct material_values {
    // Of each stripe in turn.
    colors: array<vec4f, 3>,
    glow: vec3f,        // @color @default(0)
    stripe_height: f32, // In the world. @range(0.5, 20) @default(6)
    speed: f32,         // @default(1)
    gap: f32,           // Part of a stripe that is missing. @range(0, 1) @default(0.4)
    tiling: vec2f,      // @default(1)
    color_count: u32,   // @range(1, 3) @default(3)
};
// @texture bumps: normal
// @texture pattern: data

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    // Shapes that come from the world, the object and the time all have to be the same in shadows.
    let height = in.world_position.y + in.world_position.x * 0.3 + in.uv.x * 2.0 + in.time * m.speed;
    let stripe = height / m.stripe_height;
    let number = u32(max(floor(stripe) + 1000.0, 0.0)) % max(m.color_count, 1u);
    let pattern = sample_pattern(in.uv * m.tiling);

    (*s).albedo = m.colors[number].rgb * mix(0.4, 1.0, pattern.r);
    (*s).alpha = select(1.0, 0.0, fract(stripe) < m.gap);
    (*s).normal = normal_from_map(in, sample_bumps(in.uv * m.tiling).rgb);
    (*s).roughness = 0.35;
    // The inside shines, for telling it from the outside.
    if (!in.is_front) {
        (*s).emissive = to_linear(m.glow);
    }
}
