#version 450

layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;

layout(set = 0, binding = 0, std140) uniform hiz_build_uniform_block {
    uint src_width;
    uint src_height;
    uint slot_offset_floats;
    uint pad0;
} u_hiz;

layout(set = 0, binding = 1) uniform sampler2D u_depth;

layout(set = 0, binding = 2, std430) buffer hiz_pyramid_buffer {
    float hiz_data[];
};

const uint MIP0_OFFSET = 0u;
const uint MIP1_OFFSET = 32768u;
const uint MIP2_OFFSET = 40960u;
const uint MIP3_OFFSET = 43008u;
const uint MIP4_OFFSET = 43520u;

shared float shared_d[16][16];

void main() {
    uint lx = gl_LocalInvocationID.x;
    uint ly = gl_LocalInvocationID.y;
    uint gx = gl_GlobalInvocationID.x;
    uint gy = gl_GlobalInvocationID.y;

    float max_d = 0.0;
    if (u_hiz.src_width > 0u && u_hiz.src_height > 0u) {
        int max_sx = int(u_hiz.src_width) - 1;
        int max_sy = int(u_hiz.src_height) - 1;
        int x0 = int((gx * u_hiz.src_width) / 256u);
        int y0 = int((gy * u_hiz.src_height) / 128u);
        int x1 = int(((gx + 1u) * u_hiz.src_width + 255u) / 256u);
        int y1 = int(((gy + 1u) * u_hiz.src_height + 127u) / 128u);
        x1 = max(x1, x0 + 1);
        y1 = max(y1, y0 + 1);

        // Cap samples per texel on very high-res screens while staying conservative.
        int step_x = max((x1 - x0 + 7) / 8, 1);
        int step_y = max((y1 - y0 + 7) / 8, 1);
        for (int sy = y0; sy < y1; sy += step_y) {
            int cy = min(sy, max_sy);
            for (int sx = x0; sx < x1; sx += step_x) {
                int cx = min(sx, max_sx);
                float d = texelFetch(u_depth, ivec2(cx, cy), 0).r;
                max_d = max(max_d, d);
            }
        }
        int cx_last = min(x1 - 1, max_sx);
        int cy_last = min(y1 - 1, max_sy);
        max_d = max(max_d, texelFetch(u_depth, ivec2(cx_last, cy_last), 0).r);
    }

    uint base = u_hiz.slot_offset_floats;
    hiz_data[base + MIP0_OFFSET + gy * 256u + gx] = max_d;
    shared_d[ly][lx] = max_d;
    barrier();

    // Mip 1: 128x64 (group 8x8)
    if (lx < 8u && ly < 8u) {
        float m = max(max(shared_d[ly * 2u][lx * 2u], shared_d[ly * 2u][lx * 2u + 1u]),
                      max(shared_d[ly * 2u + 1u][lx * 2u], shared_d[ly * 2u + 1u][lx * 2u + 1u]));
        shared_d[ly][lx] = m;
        uint ox = gl_WorkGroupID.x * 8u + lx;
        uint oy = gl_WorkGroupID.y * 8u + ly;
        hiz_data[base + MIP1_OFFSET + oy * 128u + ox] = m;
    }
    barrier();

    // Mip 2: 64x32 (group 4x4)
    if (lx < 4u && ly < 4u) {
        float m = max(max(shared_d[ly * 2u][lx * 2u], shared_d[ly * 2u][lx * 2u + 1u]),
                      max(shared_d[ly * 2u + 1u][lx * 2u], shared_d[ly * 2u + 1u][lx * 2u + 1u]));
        shared_d[ly][lx] = m;
        uint ox = gl_WorkGroupID.x * 4u + lx;
        uint oy = gl_WorkGroupID.y * 4u + ly;
        hiz_data[base + MIP2_OFFSET + oy * 64u + ox] = m;
    }
    barrier();

    // Mip 3: 32x16 (group 2x2)
    if (lx < 2u && ly < 2u) {
        float m = max(max(shared_d[ly * 2u][lx * 2u], shared_d[ly * 2u][lx * 2u + 1u]),
                      max(shared_d[ly * 2u + 1u][lx * 2u], shared_d[ly * 2u + 1u][lx * 2u + 1u]));
        shared_d[ly][lx] = m;
        uint ox = gl_WorkGroupID.x * 2u + lx;
        uint oy = gl_WorkGroupID.y * 2u + ly;
        hiz_data[base + MIP3_OFFSET + oy * 32u + ox] = m;
    }
    barrier();

    // Mip 4: 16x8 (group 1x1)
    if (lx == 0u && ly == 0u) {
        float m = max(max(shared_d[0][0], shared_d[0][1]),
                      max(shared_d[1][0], shared_d[1][1]));
        uint ox = gl_WorkGroupID.x;
        uint oy = gl_WorkGroupID.y;
        hiz_data[base + MIP4_OFFSET + oy * 16u + ox] = m;
    }
}
