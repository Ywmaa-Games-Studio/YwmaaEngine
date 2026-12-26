// What a material's shader works with. The engine puts this file and the material's own (*.y_shader.wgsl) into shader.wgsl,
// and into shadow.wgsl for materials with holes, see engine/src/renderer/material_shader.h.

// One place of a surface.
struct surface_input {
    uv: vec2f,
    world_position: vec3f,
    // These two come from the vertices and aren't exactly 1 long. The surface starts with a normal that is.
    normal: vec3f,
    tangent: vec3f,
    // Of the vertex.
    color: vec4f,
    // To the eye, 1 long.
    view_direction: vec3f,
    // False for the back of a double-sided material. The normal is of the front, and is turned around afterwards.
    is_front: bool,
    // In seconds. It starts again after an hour, so that it stays exact.
    time: f32,
};

// How that place looks. fragment() changes what it wants to be different.
struct surface {
    // As on the screen (sRGB), like the colors in textures and .y_material files. White.
    albedo: vec3f,
    // For the materials that are cutout or blend, 1.
    alpha: f32,
    // In the world. It doesn't have to be 1 long.
    normal: vec3f,
    // 0.
    metallic: f32,
    // 1.
    roughness: f32,
    // Light it gives off, not as on the screen but linear: twice the number is twice the light, also above 1. Black.
    emissive: vec3f,
    // How much light from all around reaches it, 1.
    occlusion: f32,
};

// The same as normal_from_map_scaled(), but not 1 long. That is enough for the surface's normal, and faster.
fn normal_direction_from_map(in: surface_input, color: vec3f, scale: f32) -> vec3f {
    let tangent: vec3f = in.tangent - dot(in.tangent, in.normal) * in.normal;
    let bitangent: vec3f = cross(in.normal, in.tangent);
    var local_normal = 2.0 * color - 1.0;
    local_normal = vec3f(local_normal.xy * scale, local_normal.z);
    return mat3x3<f32>(tangent, bitangent, in.normal) * local_normal;
}

// The normal in the world from a color of a normal map. With a scale of 0 the surface is flat.
fn normal_from_map_scaled(in: surface_input, color: vec3f, scale: f32) -> vec3f {
    return normal_or(normal_direction_from_map(in, color, scale), in.normal);
}

fn normal_from_map(in: surface_input, color: vec3f) -> vec3f {
    return normal_from_map_scaled(in, color, 1.0);
}

// 1 long, and another one if there is no normal.
fn normal_or(normal: vec3f, other: vec3f) -> vec3f {
    if (dot(normal, normal) > 1e-6) {
        return normalize(normal);
    }
    return normal_or_up(other);
}

fn normal_or_up(normal: vec3f) -> vec3f {
    if (dot(normal, normal) > 1e-6) {
        return normalize(normal);
    }
    return vec3f(0.0, 1.0, 0.0);
}

// From a color as on the screen (sRGB) to light, for emissive.
fn to_linear(color: vec3f) -> vec3f {
    return pow(max(color, vec3f(0.0)), vec3f(2.2));
}
