// The realistic look, which materials have if nothing else is said: metal and roughness as in glTF.
// GGX for how highlights spread, Smith with Schlick's approximation for bumps that hide each other, and Schlick's for how
// much more is reflected at the edge. l.color already has the 1 / PI of a matt surface, so highlights are PI times brighter.

fn light(l: light_input, s: surface) -> vec3f {
    let ndotl = max(dot(s.normal, l.direction), 0.0);
    if (ndotl <= 0.0) {
        return vec3f(0.0);
    }
    let f0 = mix(vec3f(0.04), s.albedo, s.metallic);
    let half_raw = l.view_direction + l.direction;
    let half_direction = select(s.normal, normalize(half_raw), dot(half_raw, half_raw) > 1e-6);
    let ndotv = max(dot(s.normal, l.view_direction), 0.0);
    let spread = pbr_distribution(max(dot(s.normal, half_direction), 0.0), s.roughness);
    let visible = pbr_geometry(ndotv, s.roughness) * pbr_geometry(ndotl, s.roughness);
    let fresnel = f0 + (vec3f(1.0) - f0) * pow(1.0 - clamp(dot(half_direction, l.view_direction), 0.0, 1.0), 5.0);

    let specular = spread * visible * fresnel / (4.0 * ndotv * ndotl + 1e-4);
    let matt = (vec3f(1.0) - fresnel) * (1.0 - s.metallic);
    return (matt * s.albedo + specular) * l.color * (ndotl * l.shadow * l.fade);
}

fn ambient(a: ambient_input, s: surface) -> vec3f {
    let f0 = mix(vec3f(0.04), s.albedo, s.metallic);
    let edge = pow(1.0 - clamp(dot(s.normal, a.view_direction), 0.0, 1.0), 5.0);
    let fresnel = f0 + (max(vec3f(1.0 - s.roughness), f0) - f0) * edge;
    let matt = (vec3f(1.0) - fresnel) * (1.0 - s.metallic);
    return matt * a.diffuse * s.albedo + a.reflection * max(f0 * a.reflection_amount.x + a.reflection_amount.y, vec3f(0.0));
}

// Times PI.
fn pbr_distribution(ndoth: f32, roughness: f32) -> f32 {
    let a = roughness * roughness;
    let a2 = a * a;
    let denominator = ndoth * ndoth * (a2 - 1.0) + 1.0;
    return a2 / max(denominator * denominator, 3e-6);
}

fn pbr_geometry(cosine: f32, roughness: f32) -> f32 {
    let r = roughness + 1.0;
    let k = r * r / 8.0;
    return cosine / max(cosine * (1.0 - k) + k, 1e-5);
}
