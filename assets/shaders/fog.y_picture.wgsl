// An example of a pass over the whole picture that knows how far away things are: fog. It comes before the bloom, so that lamps
// still glow in it. Put its material into a PictureEffect component.

// @stage light
struct material_values {
    color: vec3f,     // @color @default(0.25, 0.3, 0.36)
    distance: f32,    // In meters: where about two thirds are hidden. @range(1, 1000) @default(120)
    most: f32,        // How much of the sky it hides. @range(0, 1) @default(0.6)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    let hidden = 1.0 - exp(-picture_depth(in.uv) / max(m.distance, 0.01));
    return mix(in.color, m.color, hidden * m.most);
}
