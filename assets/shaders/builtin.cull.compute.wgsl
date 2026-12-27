// Culls every world object for all views in one dispatch: view 0 is the camera, the others are shadow cascades.
// With pack_commands it stores one bit per object and list, and builtin.cull_pack.compute.wgsl turns those into draw
// commands. Otherwise there is one draw command per object already, and this switches each one on or off.

const MAX_VIEWS: u32 = 5u;
const OBJECT_FLAG_CAMERA: u32 = 1u;
const OBJECT_FLAG_SHADOW: u32 = 2u;
// As in gpu_driven.h: objects that need the same pipeline are in one list.
const MAX_LISTS: u32 = 48u;

struct CullList {
    first: u32,  // Command.
    count: u32,  // Objects in it, visible or not.
    unused: vec2<u32>,
};

struct CullUniform {
    object_count: u32,
    view_count: u32,
    command_stride: u32,  // Commands from one view's range to the next.
    pack_commands: u32,
    hiz_enabled: u32,
    hiz_slot_offset_floats: u32,
    hiz_width: u32,
    hiz_height: u32,
    camera_list_count: u32,
    shadow_list_count: u32,  // Of each cascade.
    unused: vec2<u32>,
    lists: array<CullList, MAX_LISTS>,
    prev_view_proj: mat4x4<f32>,
    planes: array<vec4<f32>, 30>,  // Six per view, pointing inwards.
#ifdef MULTIVIEW
    prev_view_proj_right: mat4x4<f32>,
#endif
};

struct CullObject {
    center: vec3<f32>,
    flags: u32,
    half_extents: vec3<f32>,
    index_count: u32,
    first_index: u32,
    vertex_offset: i32,
    pad0: u32,
    pad1: u32,
};

// Matches GPU_CULL_VISIBILITY.
struct Visibility {
    draw_counts: array<u32, MAX_LISTS>,
    bits: array<u32, 6144>,  // 128 words per list, one bit per object.
};

struct DrawIndexedIndirectCommand {
    index_count: u32,
    instance_count: u32,
    first_index: u32,
    vertex_offset: i32,
    first_instance: u32,
};

@group(0) @binding(0) var<uniform> cull: CullUniform;
@group(0) @binding(1) var<storage, read> objects: array<CullObject>;
@group(0) @binding(2) var<storage, read_write> commands: array<DrawIndexedIndirectCommand>;
@group(0) @binding(3) var<storage, read> hiz_data: array<f32>;
@group(0) @binding(4) var<storage, read_write> visibility: Visibility;

// A workgroup handles 64 objects, so two words per list.
var<workgroup> group_bits: array<atomic<u32>, 96>;

const HIZ_MIP_OFFSETS = array<u32, 9>(
    0u, 32768u, 40960u, 43008u, 43520u, 43648u, 43680u, 43688u, 43690u
);

#ifdef MULTIVIEW
const HIZ_SLOT_FLOATS: u32 = 43712u;  // From the left eye's pyramid to the right one's.
#endif

fn aabb_visible_hiz(center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    if (cull.hiz_enabled == 0u) {
        return true;
    }
#ifdef MULTIVIEW
    if (aabb_visible_in_pyramid(cull.prev_view_proj_right, cull.hiz_slot_offset_floats + HIZ_SLOT_FLOATS, center, half_extents)) {
        return true;
    }
#endif
    return aabb_visible_in_pyramid(cull.prev_view_proj, cull.hiz_slot_offset_floats, center, half_extents);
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

    let rect_w = (max_uv.x - min_uv.x) * f32(cull.hiz_width);
    let rect_h = (max_uv.y - min_uv.y) * f32(cull.hiz_height);
    let mip = u32(clamp(i32(ceil(log2(max(max(rect_w, rect_h), 1.0)))), 0, 8));
    let mw = max(cull.hiz_width >> mip, 1u);
    let mh = max(cull.hiz_height >> mip, 1u);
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

fn aabb_in_view(view: u32, center: vec3<f32>, half_extents: vec3<f32>) -> bool {
    for (var i: u32 = 0u; i < 6u; i = i + 1u) {
        let p = cull.planes[view * 6u + i];
        let dist = dot(p.xyz, center) - p.w;
        let r = dot(abs(p.xyz), half_extents);
        if (dist < -r) {
            return false;
        }
    }
    return true;
}

@compute @workgroup_size(64, 1, 1)
fn main(
    @builtin(global_invocation_id) global_id: vec3<u32>,
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3<u32>
) {
    let idx = global_id.x;
    let view_count = min(cull.view_count, MAX_VIEWS);
    // Vulkan doesn't clear workgroup memory.
    atomicStore(&group_bits[local], 0u);
    if (local < 32u) {
        atomicStore(&group_bits[local + 64u], 0u);
    }
    workgroupBarrier();
    if (idx < cull.object_count) {
        cull_object(idx, local, view_count);
    }
    workgroupBarrier();
    if (cull.pack_commands != 0u) {
        // There can be more words than invocations.
        let word_count = (cull.camera_list_count + (view_count - 1u) * cull.shadow_list_count) * 2u;
        for (var word = local; word < word_count; word = word + 64u) {
            visibility.bits[(word / 2u) * 128u + group.x * 2u + (word & 1u)] = atomicLoad(&group_bits[word]);
        }
    }
}

// As gpu_cull_view_list() in gpu_driven.h, after the lists of the views before.
fn object_list(view: u32, flags: u32) -> u32 {
    if (view == 0u) {
        return (flags >> 2u) & 15u;
    }
    return cull.camera_list_count + (view - 1u) * cull.shadow_list_count + ((flags >> 6u) & 7u);
}

fn cull_object(idx: u32, local: u32, view_count: u32) {
    let object = objects[idx];
    for (var view: u32 = 0u; view < view_count; view = view + 1u) {
        let flag = select(OBJECT_FLAG_SHADOW, OBJECT_FLAG_CAMERA, view == 0u);
        var visible = (object.flags & flag) != 0u && aabb_in_view(view, object.center, object.half_extents);
        if (visible && view == 0u) {
            visible = aabb_visible_hiz(object.center, object.half_extents);
        }
        if (cull.pack_commands == 0u) {
            commands[view * cull.command_stride + idx].instance_count = select(0u, 1u, visible);
        } else if (visible) {
            let list = object_list(view, object.flags);
            atomicOr(&group_bits[list * 2u + local / 32u], 1u << (local & 31u));
        }
    }
}
