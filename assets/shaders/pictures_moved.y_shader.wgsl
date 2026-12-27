// For the picture tests: drawn far away from where the object is.

struct material_values {
    direction: vec3f, // 1 long. @default(0, 1, 0)
    distance: f32,    // @default(0)
    tint: vec4f,      // @color
};

// @move_max distance
fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {
    (*v).position += m.direction * m.distance;
}

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    (*s).albedo = m.tint.rgb;
}
