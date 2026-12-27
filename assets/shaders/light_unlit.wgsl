// Only the surface's own color, whatever shines on it. Without light(), lights and shadows aren't even looked at.

fn ambient(a: ambient_input, s: surface) -> vec3f {
    return s.albedo;
}
