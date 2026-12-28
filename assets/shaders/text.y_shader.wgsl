// Text in the world (engine/src/resources/text_model.h). Its letters are distance fields: how far a place is inside of a letter,
// 0.5 at its edge.
// @light unlit
// @texture letters: data

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
    // While the letters load, there is another picture, with blue. Without this, a text would be a row of blocks.
    let letters = sample_letters(in.uv);
    let inside = letters.a * (1.0 - step(0.5, letters.b));
    // As wide as a pixel, however near or far it is.
    let softness = max(fwidth(inside), 0.001);
    (*s).albedo = in.color.rgb;
    (*s).alpha = in.color.a * clamp((inside - 0.5) / softness + 0.5, 0.0, 1.0);
}
