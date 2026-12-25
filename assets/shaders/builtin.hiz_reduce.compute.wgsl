struct HiZBuildUniform {
    src_width: u32,
    src_height: u32,
    slot_offset_floats: u32,
    pad0: u32,
};

@group(0) @binding(0) var<uniform> u_hiz: HiZBuildUniform;
@group(0) @binding(1) var<storage, read_write> hiz_data: array<f32>;

const SLOT_FLOATS: u32 = 43712u;  // As in builtin.hiz_build.compute.wgsl: one pyramid per eye.
const MIP4_OFFSET: u32 = 43520u;
const MIP5_OFFSET: u32 = 43648u;
const MIP6_OFFSET: u32 = 43680u;
const MIP7_OFFSET: u32 = 43688u;
const MIP8_OFFSET: u32 = 43690u;

var<workgroup> shared_d: array<f32, 128>;

@compute @workgroup_size(16, 8, 1)
fn main(@builtin(local_invocation_id) local_id: vec3<u32>, @builtin(workgroup_id) group_id: vec3<u32>) {
    let lx = local_id.x;
    let ly = local_id.y;
    let base = u_hiz.slot_offset_floats + group_id.z * SLOT_FLOATS;

    shared_d[ly * 16u + lx] = hiz_data[base + MIP4_OFFSET + ly * 16u + lx];
    workgroupBarrier();

    // Mip 5: 8x4
    if (lx < 8u && ly < 4u) {
        let m = max(
            max(shared_d[(ly * 2u) * 16u + (lx * 2u)], shared_d[(ly * 2u) * 16u + (lx * 2u + 1u)]),
            max(shared_d[(ly * 2u + 1u) * 16u + (lx * 2u)], shared_d[(ly * 2u + 1u) * 16u + (lx * 2u + 1u)])
        );
        shared_d[ly * 16u + lx] = m;
        hiz_data[base + MIP5_OFFSET + ly * 8u + lx] = m;
    }
    workgroupBarrier();

    // Mip 6: 4x2
    if (lx < 4u && ly < 2u) {
        let m = max(
            max(shared_d[(ly * 2u) * 16u + (lx * 2u)], shared_d[(ly * 2u) * 16u + (lx * 2u + 1u)]),
            max(shared_d[(ly * 2u + 1u) * 16u + (lx * 2u)], shared_d[(ly * 2u + 1u) * 16u + (lx * 2u + 1u)])
        );
        shared_d[ly * 16u + lx] = m;
        hiz_data[base + MIP6_OFFSET + ly * 4u + lx] = m;
    }
    workgroupBarrier();

    // Mip 7: 2x1
    if (lx < 2u && ly == 0u) {
        let m = max(
            max(shared_d[lx * 2u], shared_d[lx * 2u + 1u]),
            max(shared_d[16u + lx * 2u], shared_d[16u + lx * 2u + 1u])
        );
        shared_d[lx] = m;
        hiz_data[base + MIP7_OFFSET + lx] = m;
    }
    workgroupBarrier();

    // Mip 8: 1x1
    if (lx == 0u && ly == 0u) {
        let m = max(shared_d[0], shared_d[1]);
        hiz_data[base + MIP8_OFFSET] = m;
    }
}
