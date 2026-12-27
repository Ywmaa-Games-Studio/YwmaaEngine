// An example of a vertex(): a flag in the wind, for the example flags. Its pole is where uv.x is 0.

struct material_values {
    colors: array<vec4f, 2>, // Of the stripes. @color
    strength: f32,    // How far the wind moves the loose end, in meters. @range(0, 1) @default(0.35)
    wave_length: f32, // In meters. @range(0.2, 5) @default(1.6)
    speed: f32,       // Of the waves, in meters per second. @range(0, 5) @default(1.5)
    stripes: f32,     // @range(1, 20) @default(5)
    holes: f32,       // How big they are, for a material with alpha = "cutout". @range(0, 1) @default(0)
};

// @move_max strength
fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {
    // How far the waves came from the pole, along the cloth.
    let from_pole = dot(in.position - in.object_origin, in.tangent);
    let way = max(abs(from_pole), 0.001);
    // Away from the pole. A model's tangents can point either way.
    let side = select(-1.0, 1.0, from_pole >= 0.0);
    let along = in.tangent * side;
    let turn = 6.2831853 / m.wave_length;
    // The upper edge is a bit ahead.
    let wave = (way - in.time * m.speed) * turn + in.uv.y;
    let strength = m.strength * in.uv.x;
    // Forwards and back, and less up and down. Together it is never more than strength.
    let forwards = 0.9 * strength;
    (*v).position += in.normal * sin(wave) * forwards + vec3f(0.0, 0.4, 0.0) * cos(wave) * strength;

    // How steep the cloth is there, so that the light fits.
    let slope = cos(wave) * turn * forwards + sin(wave) * forwards / way;
    (*v).normal = in.normal - along * slope;
    (*v).tangent = (along + in.normal * slope) * side;
}

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    (*s).albedo = m.colors[u32(floor(in.uv.y * m.stripes)) % 2u].rgb;
    (*s).roughness = 0.8;
    let hole = fract(in.uv * vec2f(5.0, 3.0)) - 0.5;
    (*s).alpha = select(1.0, 0.0, length(hole) < m.holes * 0.5);
}
