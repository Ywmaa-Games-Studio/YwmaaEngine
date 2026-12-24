// Runs after builtin.cull.compute.wgsl: writes a draw command for every visible object, packed together per view,
// and counts them. Hidden objects get no command at all, because some GPUs spend time even on empty draws.
// Objects keep their order, so surfaces at the same depth don't flicker.

const MAX_VIEWS: u32 = 5u;
const WORDS_PER_VIEW: u32 = 128u;

struct CullUniform {
    object_count: u32,
    view_count: u32,
    command_stride: u32,  // Commands from one view's range to the next.
    pack_commands: u32,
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
    draw_counts: array<u32, 8>,
    bits: array<u32, 640>,  // 128 words per view, one bit per object.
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

// Per view: visible objects before this workgroup's, and in total.
var<workgroup> visible_before: array<u32, 5>;
var<workgroup> visible_total: array<u32, 5>;

@compute @workgroup_size(64, 1, 1)
fn main(
    @builtin(global_invocation_id) global_id: vec3<u32>,
    @builtin(local_invocation_index) local: u32,
    @builtin(workgroup_id) group: vec3<u32>
) {
    let view_count = min(cull.view_count, MAX_VIEWS);
    let first_word = group.x * 2u;  // A workgroup handles 64 objects.

    if (local < view_count) {
        let word_count = min((cull.object_count + 31u) / 32u, WORDS_PER_VIEW);
        var before = 0u;
        var total = 0u;
        for (var word: u32 = 0u; word < word_count; word = word + 1u) {
            if (word == first_word) {
                before = total;
            }
            total = total + countOneBits(visibility.bits[local * WORDS_PER_VIEW + word]);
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
        let range = view * cull.command_stride;
        let words = view * WORDS_PER_VIEW + first_word;
        let word = visibility.bits[words + local / 32u];
        if ((word & bit) != 0u) {
            var slot = visible_before[view] + countOneBits(word & (bit - 1u));
            if (local >= 32u) {
                slot = slot + countOneBits(visibility.bits[words]);
            }
            commands[range + slot] = DrawIndexedIndirectCommand(
                object.index_count, 1u, object.first_index, object.vertex_offset, idx
            );
        }
        // For devices that can't read the count from a buffer and run all commands.
        if (idx >= visible_total[view]) {
            commands[range + idx].instance_count = 0u;
        }
    }
}
