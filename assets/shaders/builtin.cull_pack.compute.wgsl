// Runs after builtin.cull.compute.wgsl: writes a draw command for every visible object, packed together per list,
// and counts them. A list has the objects that one view draws with the same pipeline. Hidden objects get no command at
// all, because some GPUs spend time even on empty draws.
// Objects keep their order, so surfaces at the same depth don't flicker.

const MAX_VIEWS: u32 = 5u;
const WORDS_PER_LIST: u32 = 128u;
// As in gpu_driven.h.
const MAX_LISTS: u32 = 32u;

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
    // The rest is only for the culling shader.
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
    bits: array<u32, 4096>,  // 128 words per list, one bit per object.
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
@group(0) @binding(3) var<storage, read_write> visibility: Visibility;

// Per list: visible objects before this workgroup's, and in total.
// One longer than draw_counts: naga would give both arrays the same type, and SPIR-V allows its layout only in buffers.
var<workgroup> visible_before: array<u32, 33>;
var<workgroup> visible_total: array<u32, 33>;

// As gpu_cull_view_list() in gpu_driven.h, after the lists of the views before.
fn object_list(view: u32, flags: u32) -> u32 {
    if (view == 0u) {
        return (flags >> 2u) & 15u;
    }
    return cull.camera_list_count + (view - 1u) * cull.shadow_list_count + ((flags >> 6u) & 3u);
}

@compute @workgroup_size(64, 1, 1)
fn main(
    @builtin(global_invocation_id) global_id: vec3<u32>,
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3<u32>
) {
    let view_count = min(cull.view_count, MAX_VIEWS);
    let first_word = group.x * 2u;  // A workgroup handles 64 objects.

    let list_count = min(cull.camera_list_count + (view_count - 1u) * cull.shadow_list_count, MAX_LISTS);
    if (local < list_count && cull.lists[local].count > 0u) {
        let word_count = min((cull.object_count + 31u) / 32u, WORDS_PER_LIST);
        var before = 0u;
        var total = 0u;
        for (var word: u32 = 0u; word < word_count; word = word + 1u) {
            if (word == first_word) {
                before = total;
            }
            total = total + countOneBits(visibility.bits[local * WORDS_PER_LIST + word]);
        }
        visible_before[local] = before;
        visible_total[local] = total;
        if (group.x == 0u) {
            visibility.draw_counts[local] = total;
        }
    }
    workgroupBarrier();

    let idx = global_id.x;
    if (idx >= cull.object_count) {
        return;
    }
    let object = objects[idx];
    let bit = 1u << (local & 31u);
    for (var view: u32 = 0u; view < view_count; view = view + 1u) {
        let list = object_list(view, object.flags);
        let words = list * WORDS_PER_LIST + first_word;
        let word = visibility.bits[words + local / 32u];
        if ((word & bit) != 0u) {
            var slot = visible_before[list] + countOneBits(word & (bit - 1u));
            if (local >= 32u) {
                slot = slot + countOneBits(visibility.bits[words]);
            }
            commands[cull.lists[list].first + slot] = DrawIndexedIndirectCommand(
                object.index_count, 1u, object.first_index, object.vertex_offset, idx
            );
        }
    }
    // For devices that can't read the count from a buffer and run all commands.
    for (var list: u32 = 0u; list < list_count; list = list + 1u) {
        if (idx >= visible_total[list] && idx < cull.lists[list].count) {
            commands[cull.lists[list].first + idx].instance_count = 0u;
        }
    }
}
