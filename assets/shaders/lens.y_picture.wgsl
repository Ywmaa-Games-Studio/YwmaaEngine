// An example of a pass over the whole picture that reads it in other places too: a cheap lens, whose colors drift apart
// towards the edge. Put its material into a PictureEffect component.

struct material_values {
    strength: f32,   // In percent of the picture's size. @range(0, 5) @default(0.8)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    let from_middle = in.uv - 0.5;
    let shift = from_middle * dot(from_middle, from_middle) * m.strength * 0.04;
    return vec3f(picture_at(in.uv - shift).r, in.color.g, picture_at(in.uv + shift).b);
}
