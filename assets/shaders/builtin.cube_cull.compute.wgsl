struct CubeCullUniform {
    planes: array<vec4<f32>, 6>,
    cube_count: u32,
    pad0: u32,
    pad1: u32,
    pad2: u32,
    prev_view_proj: mat4x4<f32>,
    hiz_enabled: u32,
    hiz_slot_offset_floats: u32,
    hiz_width: u32,
    hiz_height: u32,
#ifdef MULTIVIEW
    prev_view_proj_right: mat4x4<f32>,
#endif
};

struct GpuCubeInstance {
    pos_scale: vec4<f32>,
    color_phase: vec4<f32>,
};

struct DrawIndexedIndirectCommand {
    index_count: u32,
    instance_count: atomic<u32>,
    first_index: u32,
    vertex_offset: i32,
    first_instance: u32,
};

@group(0) @binding(0) var<uniform> u_cull: CubeCullUniform;
@group(0) @binding(1) var<storage, read> instances: array<GpuCubeInstance>;
@group(0) @binding(2) var<storage, read_write> cmd: DrawIndexedIndirectCommand;
@group(0) @binding(3) var<storage, read_write> visible_indices: array<u32>;
@group(0) @binding(4) var<storage, read> hiz_data: array<f32>;

const HIZ_MIP_OFFSETS = array<u32, 9>(
    0u, 32768u, 40960u, 43008u, 43520u, 43648u, 43680u, 43688u, 43690u
);

#ifdef MULTIVIEW
const HIZ_SLOT_FLOATS: u32 = 43712u;  // From the left eye's pyramid to the right one's.
#endif

fn aabb_visible_hiz(center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    if (u_cull.hiz_enabled == 0u) {
        return true;
    }
#ifdef MULTIVIEW
    if (aabb_visible_in_pyramid(u_cull.prev_view_proj_right, u_cull.hiz_slot_offset_floats + HIZ_SLOT_FLOATS, center, half_extents)) {
        return true;
    }
#endif
    return aabb_visible_in_pyramid(u_cull.prev_view_proj, u_cull.hiz_slot_offset_floats, center, half_extents);
}

fn aabb_visible_in_pyramid(view_proj: mat4x4<f32>, pyramid: u32, center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    var min_uv = vec2<f32>(1e9, 1e9);
    var max_uv = vec2<f32>(-1e9, -1e9);
    var min_z: f32 = 1.0;

    for (var i: u32 = 0u; i < 8u; i = i + 1u) {
        let s = vec3<f32>(
            select(-1.0, 1.0, (i & 1u) != 0u),
            select(-1.0, 1.0, (i & 2u) != 0u),
            select(-1.0, 1.0, (i & 4u) != 0u)
        );
        let clip = view_proj * vec4<f32>(center + s * half_extents, 1.0);
        if (clip.w <= 0.001 || clip.z < 0.0) {
            return true;
        }
        let ndc = clip.xyz / clip.w;
        let uv = vec2<f32>(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
        min_uv = min(min_uv, uv);
        max_uv = max(max_uv, uv);
        min_z = min(min_z, ndc.z);
    }

    if (min_uv.x < 0.0 || min_uv.y < 0.0 || max_uv.x > 1.0 || max_uv.y > 1.0) {
        return true;
    }

    let rect_w = (max_uv.x - min_uv.x) * f32(u_cull.hiz_width);
    let rect_h = (max_uv.y - min_uv.y) * f32(u_cull.hiz_height);
    let mip = u32(clamp(i32(ceil(log2(max(max(rect_w, rect_h), 1.0)))), 0, 8));
    let mw = max(u_cull.hiz_width >> mip, 1u);
    let mh = max(u_cull.hiz_height >> mip, 1u);
    let mip_base = pyramid + HIZ_MIP_OFFSETS[mip];

    let x0 = min(u32(max(floor(min_uv.x * f32(mw)), 0.0)), mw - 1u);
    let y0 = min(u32(max(floor(min_uv.y * f32(mh)), 0.0)), mh - 1u);
    let x1 = min(u32(max(floor(max_uv.x * f32(mw)), 0.0)), mw - 1u);
    let y1 = min(u32(max(floor(max_uv.y * f32(mh)), 0.0)), mh - 1u);

    let max_hi_z = max(
        max(hiz_data[mip_base + y0 * mw + x0], hiz_data[mip_base + y0 * mw + x1]),
        max(hiz_data[mip_base + y1 * mw + x0], hiz_data[mip_base + y1 * mw + x1])
    );
    return !(min_z > max_hi_z + 0.0005);
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) global_id: vec3<u32>) {
    let idx = global_id.x;
    if (idx >= u_cull.cube_count) {
        return;
    }

    let ps = instances[idx].pos_scale;
    let center = ps.xyz;
    let half_ext = vec3<f32>(ps.w);
    for (var i: u32 = 0u; i < 6u; i = i + 1u) {
        let p = u_cull.planes[i];
        let dist = dot(p.xyz, center) - p.w;
        let r = dot(abs(p.xyz), half_ext);
        if (dist < -r) {
            return;
        }
    }

    if (!aabb_visible_hiz(center, half_ext)) {
        return;
    }

    let slot = atomicAdd(&cmd.instance_count, 1u);
    if (slot < u_cull.cube_count) {
        visible_indices[slot] = idx;
    }
}
