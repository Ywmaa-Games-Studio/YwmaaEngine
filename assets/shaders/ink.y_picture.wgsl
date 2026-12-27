// An example of a pass over the whole picture that draws dark lines where something is much closer than what is beside it.
// They are around everything, and as wide as the author wants in pixels; for single objects, see "outline" in a material.
// Put its material into a PictureEffect component.

struct material_values {
    ink: vec3f,       // @color @default(0.05, 0.05, 0.1)
    width: f32,       // In pixels. @range(1, 5) @default(1.5)
    threshold: f32,   // How much further away something has to be, in percent. @range(1, 100) @default(10)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    let step = m.width / in.size;
    let here = picture_depth(in.uv);
    // On a slope one side is as much closer as the other one is further away, so this is 0 there.
    let across = picture_depth(in.uv - vec2f(step.x, 0.0)) + picture_depth(in.uv + vec2f(step.x, 0.0)) - 2.0 * here;
    let down = picture_depth(in.uv - vec2f(0.0, step.y)) + picture_depth(in.uv + vec2f(0.0, step.y)) - 2.0 * here;
    let line = smoothstep(0.5, 1.0, max(across, down) / (here * m.threshold * 0.01));
    return mix(in.color, m.ink, line);
}
