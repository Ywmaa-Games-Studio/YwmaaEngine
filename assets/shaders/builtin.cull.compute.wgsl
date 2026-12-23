const GPU_INSTANCE_FLAG_ACTIVE: u32 = 1u;
const GPU_INSTANCE_FLAG_VISIBLE: u32 = 2u;

struct FrustumUniform {
    planes: array<vec4<f32>, 6>,
    instance_count: u32,
    bucket_count: u32,
    pad0: u32,
    pad1: u32,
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

    let bucket = buckets[inst.bucket_index];
    let local_slot = atomicAdd(&commands[inst.bucket_index].instance_count, 1u);
    if (local_slot < bucket.max_instances) {
        visible_indices[bucket.first_instance + local_slot] = idx;
    }
}
