// Moves the vertices of skinned meshes to where their joints are, once per frame. The result goes where the mesh's
// vertices always were in the shared vertex buffer, so everything that draws it (also shadows, picking and
// multi-draw) needs to know nothing about skeletons. The layouts match renderer/skinning.h.

// source_first, vertex_first, vertex_count, joint_first. A workgroup handles one chunk of up to 64 vertices.
@group(0) @binding(0) var<storage, read> chunks: array<vec4<u32>>;
// SKIN_SOURCE_VERTEX: position, normal, tangent (floats), 4 joints (16 bits each), 4 weights (16 bits each).
@group(0) @binding(1) var<storage, read> source: array<u32>;
// Three rows per joint: the first gives x, and so on.
@group(0) @binding(2) var<storage, read> joints: array<vec4<f32>>;
// Vertex3D: position, normal, texcoord, color, tangent.
@group(0) @binding(3) var<storage, read_write> vertices: array<f32>;

const SOURCE_STRIDE: u32 = 13u;
const VERTEX_STRIDE: u32 = 15u;
const VERTEX_NORMAL: u32 = 3u;
const VERTEX_TANGENT: u32 = 12u;

fn source_vec3(at: u32) -> vec3<f32> {
    return vec3<f32>(bitcast<f32>(source[at]), bitcast<f32>(source[at + 1u]), bitcast<f32>(source[at + 2u]));
}

fn vertex_vec3_set(at: u32, value: vec3<f32>) {
    vertices[at] = value.x;
    vertices[at + 1u] = value.y;
    vertices[at + 2u] = value.z;
}

// Their lengths say which way outlines go, see geometry_outline_ways_write(). A mesh without tangents or normals has zeros.
fn as_long_as(v: vec3<f32>, source: vec3<f32>) -> vec3<f32> {
    let squared = dot(v, v);
    if (squared <= 1e-20) {
        return vec3<f32>(0.0);
    }
    return v * sqrt(dot(source, source) / squared);
}

@compute @workgroup_size(64, 1, 1)
fn main(@builtin(workgroup_id) group: vec3<u32>, @builtin(local_invocation_index) local: u32) {
    let chunk = chunks[group.x];
    if (local >= chunk.z) {
        return;
    }
    let from_at = (chunk.x + local) * SOURCE_STRIDE;
    let to_at = (chunk.y + local) * VERTEX_STRIDE;

    let joints_01 = source[from_at + 9u];
    let joints_23 = source[from_at + 10u];
    let joint = (vec4<u32>(joints_01 & 0xffffu, joints_01 >> 16u, joints_23 & 0xffffu, joints_23 >> 16u) + chunk.w) * 3u;
    let weight = vec4<f32>(unpack2x16unorm(source[from_at + 11u]), unpack2x16unorm(source[from_at + 12u]));

    var row_x = joints[joint.x] * weight.x;
    var row_y = joints[joint.x + 1u] * weight.x;
    var row_z = joints[joint.x + 2u] * weight.x;
    row_x += joints[joint.y] * weight.y;
    row_y += joints[joint.y + 1u] * weight.y;
    row_z += joints[joint.y + 2u] * weight.y;
    row_x += joints[joint.z] * weight.z;
    row_y += joints[joint.z + 1u] * weight.z;
    row_z += joints[joint.z + 2u] * weight.z;
    row_x += joints[joint.w] * weight.w;
    row_y += joints[joint.w + 1u] * weight.w;
    row_z += joints[joint.w + 2u] * weight.w;

    let position = vec4<f32>(source_vec3(from_at), 1.0);
    let normal = source_vec3(from_at + 3u);
    let tangent = source_vec3(from_at + 6u);
    vertex_vec3_set(to_at, vec3<f32>(dot(row_x, position), dot(row_y, position), dot(row_z, position)));
    vertex_vec3_set(to_at + VERTEX_NORMAL, as_long_as(vec3<f32>(dot(row_x.xyz, normal), dot(row_y.xyz, normal), dot(row_z.xyz, normal)), normal));
    vertex_vec3_set(to_at + VERTEX_TANGENT, as_long_as(vec3<f32>(dot(row_x.xyz, tangent), dot(row_y.xyz, tangent), dot(row_z.xyz, tangent)), tangent));
}
