struct CubeDrawUniform {
    view_proj: mat4x4<f32>,
    light_dir: vec4<f32>,
    light_color: vec4<f32>,
    ambient_color: vec4<f32>,
    camera_pos_time: vec4<f32>,
#ifdef MULTIVIEW
    view_proj_right: mat4x4<f32>,
    camera_pos_right: vec4<f32>,
#endif
};

struct GpuCubeInstance {
    pos_scale: vec4<f32>,
    color_phase: vec4<f32>,
};

struct VertexInput {
    @location(0) position: vec3<f32>,
    @location(1) normal: vec3<f32>,
#ifdef MULTIVIEW
    @builtin(view_index) eye: u32,
#endif
};

struct VertexOutput {
    @builtin(position) position: vec4<f32>,
    @location(0) normal: vec3<f32>,
    @location(1) color: vec3<f32>,
    @location(2) dist: f32,
};

@group(0) @binding(0) var<uniform> u_draw: CubeDrawUniform;
@group(0) @binding(1) var<storage, read> instances: array<GpuCubeInstance>;
@group(0) @binding(2) var<storage, read> visible_indices: array<u32>;

@vertex
fn vs_main(in: VertexInput, @builtin(instance_index) instance_idx: u32) -> VertexOutput {
    let cube_idx = visible_indices[instance_idx];
    let inst = instances[cube_idx];
    let world_pos = inst.pos_scale.xyz + in.position * (inst.pos_scale.w * 2.0);
    var out: VertexOutput;
    var view_proj = u_draw.view_proj;
    var camera_pos = u_draw.camera_pos_time.xyz;
#ifdef MULTIVIEW
    if (in.eye == 1u) {
        view_proj = u_draw.view_proj_right;
        camera_pos = u_draw.camera_pos_right.xyz;
    }
#endif
    out.position = view_proj * vec4<f32>(world_pos, 1.0);
    out.normal = in.normal;
    out.color = inst.color_phase.rgb;
    out.dist = length(world_pos - camera_pos);
    return out;
}

@fragment
fn fs_main(in: VertexOutput) -> @location(0) vec4<f32> {
    let n = normalize(in.normal);
    let l = normalize(-u_draw.light_dir.xyz);
    let ndotl = max(dot(n, l), 0.0);
    let hemi = n.y * 0.5 + 0.5;
    let ambient = mix(vec3<f32>(0.08, 0.09, 0.12), vec3<f32>(0.32, 0.36, 0.44), hemi) * u_draw.ambient_color.rgb;
    let lit = in.color * (ambient + u_draw.light_color.rgb * ndotl * 1.15);
    let fog = clamp((in.dist - 120.0) / 520.0, 0.0, 0.72);
    let fog_color = vec3<f32>(0.14, 0.18, 0.24);
    return vec4<f32>(mix(lit, fog_color, fog), 1.0);
}
