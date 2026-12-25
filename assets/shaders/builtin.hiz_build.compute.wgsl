struct HiZBuildUniform {
    src_width: u32,
    src_height: u32,
    slot_offset_floats: u32,
    pad0: u32,
};

@group(0) @binding(0) var<uniform> u_hiz: HiZBuildUniform;
#ifdef MULTIVIEW
@group(0) @binding(1) var u_depth: texture_depth_2d_array;  // One layer per eye.
#else
@group(0) @binding(1) var u_depth: texture_depth_2d;
#endif
@group(0) @binding(2) var<storage, read_write> hiz_data: array<f32>;

// One pyramid per eye, one after the other: the dispatch has as many groups in z as there are eyes.
const SLOT_FLOATS: u32 = 43712u;
const MIP0_OFFSET: u32 = 0u;
const MIP1_OFFSET: u32 = 32768u;
const MIP2_OFFSET: u32 = 40960u;
const MIP3_OFFSET: u32 = 43008u;
const MIP4_OFFSET: u32 = 43520u;

var<workgroup> shared_d: array<f32, 256>;

fn depth_load(pixel: vec2<i32>, eye: u32) -> f32 {
#ifdef MULTIVIEW
    return textureLoad(u_depth, pixel, eye, 0);
#else
    return textureLoad(u_depth, pixel, 0);
#endif
}

@compute @workgroup_size(16, 16, 1)
fn main(
    @builtin(local_invocation_id) local_id: vec3<u32>,
    @builtin(global_invocation_id) global_id: vec3<u32>,
    @builtin(workgroup_id) group_id: vec3<u32>
) {
    let lx = local_id.x;
    let ly = local_id.y;
    let gx = global_id.x;
    let gy = global_id.y;

    var max_d: f32 = 0.0;
    if (u_hiz.src_width > 0u && u_hiz.src_height > 0u) {
        let max_sx = i32(u_hiz.src_width) - 1;
        let max_sy = i32(u_hiz.src_height) - 1;
        let x0 = i32((gx * u_hiz.src_width) / 256u);
        let y0 = i32((gy * u_hiz.src_height) / 128u);
        let x1 = max(i32(((gx + 1u) * u_hiz.src_width + 255u) / 256u), x0 + 1);
        let y1 = max(i32(((gy + 1u) * u_hiz.src_height + 127u) / 128u), y0 + 1);

        let step_x = max((x1 - x0 + 7) / 8, 1);
        let step_y = max((y1 - y0 + 7) / 8, 1);
        var sy = y0;
        loop {
            if (sy >= y1) { break; }
            let cy = min(sy, max_sy);
            var sx = x0;
            loop {
                if (sx >= x1) { break; }
                let cx = min(sx, max_sx);
                let d = depth_load(vec2<i32>(cx, cy), group_id.z);
                max_d = max(max_d, d);
                sx = sx + step_x;
            }
            sy = sy + step_y;
        }
        let cx_last = min(x1 - 1, max_sx);
        let cy_last = min(y1 - 1, max_sy);
        max_d = max(max_d, depth_load(vec2<i32>(cx_last, cy_last), group_id.z));
    }

    let base = u_hiz.slot_offset_floats + group_id.z * SLOT_FLOATS;
    hiz_data[base + MIP0_OFFSET + gy * 256u + gx] = max_d;
    shared_d[ly * 16u + lx] = max_d;
    workgroupBarrier();

    // Mip 1: 128x64
    if (lx < 8u && ly < 8u) {
        let m = max(
            max(shared_d[(ly * 2u) * 16u + (lx * 2u)], shared_d[(ly * 2u) * 16u + (lx * 2u + 1u)]),
            max(shared_d[(ly * 2u + 1u) * 16u + (lx * 2u)], shared_d[(ly * 2u + 1u) * 16u + (lx * 2u + 1u)])
        );
        shared_d[ly * 16u + lx] = m;
        let ox = group_id.x * 8u + lx;
        let oy = group_id.y * 8u + ly;
        hiz_data[base + MIP1_OFFSET + oy * 128u + ox] = m;
    }
    workgroupBarrier();

    // Mip 2: 64x32
    if (lx < 4u && ly < 4u) {
        let m = max(
            max(shared_d[(ly * 2u) * 16u + (lx * 2u)], shared_d[(ly * 2u) * 16u + (lx * 2u + 1u)]),
            max(shared_d[(ly * 2u + 1u) * 16u + (lx * 2u)], shared_d[(ly * 2u + 1u) * 16u + (lx * 2u + 1u)])
        );
        shared_d[ly * 16u + lx] = m;
        let ox = group_id.x * 4u + lx;
        let oy = group_id.y * 4u + ly;
        hiz_data[base + MIP2_OFFSET + oy * 64u + ox] = m;
    }
    workgroupBarrier();

    // Mip 3: 32x16
    if (lx < 2u && ly < 2u) {
        let m = max(
            max(shared_d[(ly * 2u) * 16u + (lx * 2u)], shared_d[(ly * 2u) * 16u + (lx * 2u + 1u)]),
            max(shared_d[(ly * 2u + 1u) * 16u + (lx * 2u)], shared_d[(ly * 2u + 1u) * 16u + (lx * 2u + 1u)])
        );
        shared_d[ly * 16u + lx] = m;
        let ox = group_id.x * 2u + lx;
        let oy = group_id.y * 2u + ly;
        hiz_data[base + MIP3_OFFSET + oy * 32u + ox] = m;
    }
    workgroupBarrier();

    // Mip 4: 16x8
    if (lx == 0u && ly == 0u) {
        let m = max(max(shared_d[0], shared_d[1]), max(shared_d[16], shared_d[17]));
        let ox = group_id.x;
        let oy = group_id.y;
        hiz_data[base + MIP4_OFFSET + oy * 16u + ox] = m;
    }
}
