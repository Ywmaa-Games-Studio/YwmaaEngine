// What a material's shader works with. The engine puts this file and the material's own (*.y_shader.wgsl) into shader.wgsl,
// into shadow.wgsl for materials with holes or with a vertex(), and into worldpick_shader.wgsl for those with a vertex(). See
// engine/src/renderer/material_shader.h.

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
    // As on the screen (sRGB), like the colors in textures and .y_material files. White. light() and ambient() get it linear.
    albedo: vec3f,
    // For the materials that are cutout or blend, 1.
    alpha: f32,
    // In the world. It doesn't have to be 1 long. In light() and ambient() it is, and on the side that is seen.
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

// A light that reaches the place. All colors here are linear, and so is what light() returns.
struct light_input {
    // To the light, 1 long.
    direction: vec3f,
    // To the eye, 1 long.
    view_direction: vec3f,
    // What a white, matt surface sends back when it faces the light, without shadow and fade.
    color: vec3f,
    // 1 where the light arrives, 0 in the shadow of something, and between them at the edge. Only the sun has shadows so far.
    shadow: f32,
    // How much is left at this distance. 1 for the sun.
    fade: f32,
    is_sun: bool,
};

// The light from all around, for ambient(). The surface's occlusion is in it already.
struct ambient_input {
    // To the eye, 1 long.
    view_direction: vec3f,
    // The scene's ambient color, the same everywhere.
    color: vec3f,
    // Of the sky, for the direction the surface faces: what a white, matt surface sends back. Without a sky it is the color.
    diffuse: vec3f,
    // Of the sky: what a mirror as rough as the surface shows. Without a sky it is the color.
    reflection: vec3f,
    // How much of it a realistic surface reflects: f0 * x + y, where f0 is what it reflects when seen from the front.
    reflection_amount: vec2f,
};

// One vertex, for vertex(). Everything is in the world, in meters, unless it says otherwise.
struct vertex_input {
    position: vec3f,
    // In the model, for what should move the same wherever it stands.
    object_position: vec3f,
    // Where the object is: the origin of its model.
    object_origin: vec3f,
    // 1 long. The tangent is along the x of the texture, with it or against it.
    normal: vec3f,
    tangent: vec3f,
    uv: vec2f,
    color: vec4f,
    // In seconds. It starts again after an hour, so that it stays exact.
    time: f32,
};

// Where the vertex goes. It starts as it is without vertex(), which changes what it wants to be different. fragment() gets
// all of it. The normal and the tangent don't have to be 1 long. They turn with the surface: normal maps and outlines follow them.
struct vertex_result {
    // Not further away than the material's "@move_max".
    position: vec3f,
    normal: vec3f,
    tangent: vec3f,
    uv: vec2f,
    color: vec4f,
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
