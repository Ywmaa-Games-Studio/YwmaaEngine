// Drawn like a cartoon: light comes in steps with hard edges, also at the edge of shadows. Smooth surfaces get a round
// highlight, and the side that turns away from the eye a bright rim where it is lit.

fn light(l: light_input, s: surface) -> vec3f {
    let ndotl = dot(s.normal, l.direction);
    // A little width instead of a step, so that edges don't flicker.
    let lit = 0.55 * toon_step(ndotl, 0.02) + 0.45 * toon_step(ndotl, 0.5);
    let shadow = smoothstep(0.25, 0.75, l.shadow);

    let half_raw = l.view_direction + l.direction;
    let half_direction = select(s.normal, normalize(half_raw), dot(half_raw, half_raw) > 1e-6);
    let shine = (1.0 - s.roughness) * toon_step(dot(s.normal, half_direction), 1.0 - 0.12 * s.roughness * s.roughness - 0.01);
    let rim = 0.25 * toon_step(1.0 - dot(s.normal, l.view_direction), 0.72) * toon_step(ndotl, 0.02);

    let shine_color = mix(vec3f(1.0), s.albedo, s.metallic);
    return (s.albedo * (lit + rim) + shine_color * shine * toon_step(ndotl, 0.02)) * l.color * (shadow * l.fade);
}

// The same on all sides, so that the shade is flat too.
fn ambient(a: ambient_input, s: surface) -> vec3f {
    return s.albedo * a.color;
}

fn toon_step(value: f32, edge: f32) -> f32 {
    return smoothstep(edge - 0.015, edge + 0.015, value);
}
