// What picture() of a .y_picture.wgsl file gets, see renderer/material_shader.h. In VR it is called for each eye.
struct picture_input {
    // (0, 0) is the upper left corner of the picture, (1, 1) the lower right one.
    uv: vec2f,
    // The same in pixels. The middle of the first pixel is (0.5, 0.5).
    pixel: vec2f,
    // How many pixels the picture has.
    size: vec2f,
    // The picture here. With "@stage light" linear light, with "@stage display" as on the screen, 0 to 1.
    color: vec3f,
    // In seconds, for things that move. It starts again every hour.
    time: f32,
    // 0, or 1 for the right eye in VR.
    eye: u32,
};
