// An author's pass over the whole picture, a .y_picture.wgsl file (renderer/material_shader.h). The engine puts it in below.
// PICTURE_LIGHT: it comes before bloom and tonemapping. PICTURE_DEPTH: it uses picture_depth().

struct VertexInput {
    @location(0) position: vec2f,
    @location(1) texcoord: vec2f,
};

struct VertexOutput {
    @builtin(position) position: vec4f,
    @location(0) texcoord: vec2f,
};

struct global_uniform_object {
    // See AMBIENT_OCCLUSION_VIEW.
    depth_params: vec4f,
    // x: the time in seconds, y to w: not used
    frame: vec4f,
};

struct object_uniform_object {
    // x: 1 = ambient occlusion still has to darken what is read, y to w: not used
    pass_params: vec4f,
    material: material_data,
};

#ifdef MULTIVIEW
// One layer per eye.
alias eye_picture = texture_2d_array<f32>;
#else
alias eye_picture = texture_2d<f32>;
#endif

@group(0) @binding(0) var<uniform> global_ubo: global_uniform_object;
@group(1) @binding(0) var<uniform> object_ubo: object_uniform_object;
@group(2) @binding(0) var source_sampler: sampler;
@group(2) @binding(1) var source_texture: eye_picture;
@group(2) @binding(2) var occlusion_sampler: sampler;
@group(2) @binding(3) var occlusion_texture: eye_picture;
#ifdef PICTURE_DEPTH
@group(2) @binding(4) var world_depth_sampler: sampler;
#ifdef MULTIVIEW
@group(2) @binding(5) var world_depth: texture_depth_2d_array;
#else
@group(2) @binding(5) var world_depth: texture_depth_2d;
#endif
#endif

var<private> picture_eye: u32;

fn eye_sample(picture: eye_picture, picture_sampler: sampler, uv: vec2f) -> vec4f {
#ifdef MULTIVIEW
    return textureSampleLevel(picture, picture_sampler, uv, picture_eye, 0.0);
#else
    return textureSampleLevel(picture, picture_sampler, uv, 0.0);
#endif
}

#ifdef PICTURE_LIGHT
fn picture_at(uv: vec2f) -> vec3f {
    var stored = clamp(eye_sample(source_texture, source_sampler, uv).rgb, vec3f(0.0), vec3f(65000.0));
    if (object_ubo.pass_params.x > 0.5) {
        stored *= eye_sample(occlusion_texture, occlusion_sampler, uv).r;
    }
    return pow(stored, vec3f(2.2));
}

fn stored_color(color: vec3f) -> vec3f {
    return pow(max(color, vec3f(0.0)), vec3f(1.0 / 2.2));
}
#else
#ifdef SRGB_TARGET
// The GPU converts sRGB images, as headsets have, when it reads and writes them. Colors here are as on the screen, so undo both.
fn picture_at(uv: vec2f) -> vec3f {
    let c = eye_sample(source_texture, source_sampler, uv).rgb;
    return select(1.055 * pow(c, vec3f(1.0 / 2.4)) - 0.055, c * 12.92, c <= vec3f(0.0031308));
}

fn stored_color(color: vec3f) -> vec3f {
    let c = clamp(color, vec3f(0.0), vec3f(1.0));
    return select(pow((c + 0.055) / 1.055, vec3f(2.4)), c / 12.92, c <= vec3f(0.04045));
}
#else
fn picture_at(uv: vec2f) -> vec3f {
    return eye_sample(source_texture, source_sampler, uv).rgb;
}

fn stored_color(color: vec3f) -> vec3f {
    return color;
}
#endif
#endif

#ifdef PICTURE_DEPTH
fn picture_depth(uv: vec2f) -> f32 {
    let size = vec2f(textureDimensions(world_depth));
    let pixel = vec2i(clamp(uv * size, vec2f(0.0), size - 1.0));
#ifdef MULTIVIEW
    let depth = textureLoad(world_depth, pixel, picture_eye, 0);
#else
    let depth = textureLoad(world_depth, pixel, 0);
#endif
    let p = global_ubo.depth_params;
    return (p.x * depth + p.y) / (p.z * depth + p.w);
}
#endif

// @material

@vertex
fn vs_main(in: VertexInput) -> VertexOutput {
    var out: VertexOutput;
    out.texcoord = in.texcoord;
    out.position = vec4f(in.position, 0.0, 1.0);
    return out;
}

@fragment
#ifdef MULTIVIEW
fn fs_main(in: VertexOutput, @builtin(view_index) eye: u32) -> @location(0) vec4f {
#else
fn fs_main(in: VertexOutput) -> @location(0) vec4f {
    let eye = 0u;
#endif
    picture_eye = eye;
    let size = vec2f(textureDimensions(source_texture));
    let input = picture_input(in.texcoord, in.texcoord * size, size, picture_at(in.texcoord), global_ubo.frame.x, eye);
    return vec4f(stored_color(picture(input, material_load())), 1.0);
}
