// The classic look of games before PBR, and the cheapest one with highlights. Metal only colors them.

fn light(l: light_input, s: surface) -> vec3f {
    let ndotl = max(dot(s.normal, l.direction), 0.0);
    let half_raw = l.view_direction + l.direction;
    let half_direction = select(s.normal, normalize(half_raw), dot(half_raw, half_raw) > 1e-6);

    let r2 = s.roughness * s.roughness;
    let sharpness = max(2.0 / (r2 * r2) - 2.0, 1.0);
    let strength = (1.0 - s.roughness) * mix(vec3f(1.0), s.albedo, s.metallic);
    let highlight = strength * pow(max(dot(half_direction, s.normal), 0.0), sharpness);
    return (s.albedo * ndotl + highlight) * l.color * (l.shadow * l.fade);
}

fn ambient(a: ambient_input, s: surface) -> vec3f {
    return s.albedo * a.diffuse;
}
