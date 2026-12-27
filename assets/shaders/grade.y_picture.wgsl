// An example of a pass over the whole picture that only changes colors. Such a one costs very little, because the engine draws
// it together with its own last pass. Put its material into a PictureEffect component.

struct material_values {
    tint: vec3f,       // @color @default(1, 0.95, 0.85)
    saturation: f32,   // 0 is gray, 1 as it was. @range(0, 2) @default(0.5)
    contrast: f32,     // @range(0, 2) @default(1.15)
    vignette: f32,     // How dark the corners are. @range(0, 1) @default(0.4)
};

fn picture(in: picture_input, m: material_values) -> vec3f {
    let gray = dot(in.color, vec3f(0.299, 0.587, 0.114));
    var color = mix(vec3f(gray), in.color, m.saturation) * m.tint;
    color = (color - 0.5) * m.contrast + 0.5;
    let from_middle = in.uv - 0.5;
    color *= 1.0 - m.vignette * smoothstep(0.1, 0.5, dot(from_middle, from_middle));
    return clamp(color, vec3f(0.0), vec3f(1.0));
}
