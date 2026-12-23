const GPU_INSTANCE_FLAG_ACTIVE: u32 = 1u;
const GPU_INSTANCE_FLAG_VISIBLE: u32 = 2u;

struct FrustumUniform {
    planes: array<vec4<f32>, 6>,
    instance_count: u32,
    bucket_count: u32,
    pad0: u32,
    pad1: u32,
    prev_view_proj: mat4x4<f32>,
    hiz_enabled: u32,
    hiz_slot_offset_floats: u32,
    hiz_width: u32,
    hiz_height: u32,
};

struct GpuInstanceData {
    model: mat4x4<f32>,
    bounds_center_radius: vec4<f32>,
    bounds_extents_pad: vec4<f32>,
    bucket_index: u32,
    unique_id: u32,
    flags: u32,
    pad: u32,
};

struct GpuDrawBucket {
    index_count: u32,
    first_index: u32,
    vertex_offset: i32,
    first_instance: u32,
    max_instances: u32,
};

struct DrawIndexedIndirectCommand {
    index_count: u32,
    instance_count: atomic<u32>,
    first_index: u32,
    vertex_offset: i32,
    first_instance: u32,
};

@group(0) @binding(0) var<uniform> frustum: FrustumUniform;
@group(0) @binding(1) var<storage, read> instances: array<GpuInstanceData>;
@group(0) @binding(2) var<storage, read> buckets: array<GpuDrawBucket>;
@group(0) @binding(3) var<storage, read_write> commands: array<DrawIndexedIndirectCommand>;
@group(0) @binding(4) var<storage, read_write> visible_indices: array<u32>;
@group(0) @binding(5) var<storage, read> hiz_data: array<f32>;

const HIZ_MIP_OFFSETS = array<u32, 9>(
    0u, 32768u, 40960u, 43008u, 43520u, 43648u, 43680u, 43688u, 43690u
);

fn aabb_visible_hiz(center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    if (frustum.hiz_enabled == 0u) {
        return true;
    }
    var min_uv = vec2<f32>(1e9, 1e9);
    var max_uv = vec2<f32>(-1e9, -1e9);
    var min_z: f32 = 1.0;

    for (var i: u32 = 0u; i < 8u; i = i + 1u) {
        let s = vec3<f32>(
            select(-1.0, 1.0, (i & 1u) != 0u),
            select(-1.0, 1.0, (i & 2u) != 0u),
            select(-1.0, 1.0, (i & 4u) != 0u)
        );
        let clip = frustum.prev_view_proj * vec4<f32>(center + s * half_extents, 1.0);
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

    let rect_w = (max_uv.x - min_uv.x) * f32(frustum.hiz_width);
    let rect_h = (max_uv.y - min_uv.y) * f32(frustum.hiz_height);
    let mip = u32(clamp(i32(ceil(log2(max(max(rect_w, rect_h), 1.0)))), 0, 8));
    let mw = max(frustum.hiz_width >> mip, 1u);
    let mh = max(frustum.hiz_height >> mip, 1u);
    let mip_base = frustum.hiz_slot_offset_floats + HIZ_MIP_OFFSETS[mip];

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

fn aabb_in_frustum(center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    for (var i: u32 = 0u; i < 6u; i = i + 1u) {
        let p = frustum.planes[i];
        let dist = dot(p.xyz, center) - p.w;
        let r = dot(abs(p.xyz), half_extents);
        if (dist < -r) {
            return false;
        }
    }
    return true;
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(global_invocation_id) global_id: vec3<u32>) {
    let idx = global_id.x;
    if (idx >= frustum.instance_count) {
        return;
    }

    let inst = instances[idx];
    let required_flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
    if ((inst.flags & required_flags) != required_flags) {
        return;
    }
    if (inst.bucket_index >= frustum.bucket_count) {
        return;
    }

    let center = inst.bounds_center_radius.xyz;
    let half_extents = inst.bounds_extents_pad.xyz;
    if (!aabb_in_frustum(center, half_extents)) {
        return;
    }
    if (!aabb_visible_hiz(center, half_extents)) {
        return;
    }

    let bucket = buckets[inst.bucket_index];
    let local_slot = atomicAdd(&commands[inst.bucket_index].instance_count, 1u);
    if (local_slot < bucket.max_instances) {
        visible_indices[bucket.first_instance + local_slot] = idx;
    }
}
