struct CubeCullUniform {
    planes: array<vec4<f32>, 6>,
    cube_count: u32,
    pad0: u32,
    pad1: u32,
    pad2: u32,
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

    let slot = atomicAdd(&cmd.instance_count, 1u);
    if (slot < u_cull.cube_count) {
        visible_indices[slot] = idx;
    }
}
