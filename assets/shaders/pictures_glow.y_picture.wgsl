// For the test pictures: a second effect before the bloom, with colors that are brighter than white in a stripe.

// @stage light
struct material_values {
    strength: f32,   // @default(4)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    return in.color * select(1.0, m.strength, in.uv.x > 0.4 && in.uv.x < 0.6);
}
