#version 450

layout(local_size_x = 16, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0, std140) uniform hiz_build_uniform_block {
    uint src_width;
    uint src_height;
    uint slot_offset_floats;
    uint pad0;
} u_hiz;

layout(set = 0, binding = 1, std430) buffer hiz_pyramid_buffer {
    float hiz_data[];
};

const uint MIP4_OFFSET = 43520u;
const uint MIP5_OFFSET = 43648u;
const uint MIP6_OFFSET = 43680u;
const uint MIP7_OFFSET = 43688u;
const uint MIP8_OFFSET = 43690u;

shared float shared_d[8][16];

void main() {
    uint lx = gl_LocalInvocationID.x;
    uint ly = gl_LocalInvocationID.y;
    uint base = u_hiz.slot_offset_floats;

    shared_d[ly][lx] = hiz_data[base + MIP4_OFFSET + ly * 16u + lx];
    barrier();

    // Mip 5: 8x4
    if (lx < 8u && ly < 4u) {
        float m = max(max(shared_d[ly * 2u][lx * 2u], shared_d[ly * 2u][lx * 2u + 1u]),
                      max(shared_d[ly * 2u + 1u][lx * 2u], shared_d[ly * 2u + 1u][lx * 2u + 1u]));
        shared_d[ly][lx] = m;
        hiz_data[base + MIP5_OFFSET + ly * 8u + lx] = m;
    }
    barrier();

    // Mip 6: 4x2
    if (lx < 4u && ly < 2u) {
        float m = max(max(shared_d[ly * 2u][lx * 2u], shared_d[ly * 2u][lx * 2u + 1u]),
                      max(shared_d[ly * 2u + 1u][lx * 2u], shared_d[ly * 2u + 1u][lx * 2u + 1u]));
        shared_d[ly][lx] = m;
        hiz_data[base + MIP6_OFFSET + ly * 4u + lx] = m;
    }
    barrier();

    // Mip 7: 2x1
    if (lx < 2u && ly == 0u) {
        float m = max(max(shared_d[0][lx * 2u], shared_d[0][lx * 2u + 1u]),
                      max(shared_d[1][lx * 2u], shared_d[1][lx * 2u + 1u]));
        shared_d[0][lx] = m;
        hiz_data[base + MIP7_OFFSET + lx] = m;
    }
    barrier();

    // Mip 8: 1x1
    if (lx == 0u && ly == 0u) {
        float m = max(shared_d[0][0], shared_d[0][1]);
        hiz_data[base + MIP8_OFFSET] = m;
    }
}
