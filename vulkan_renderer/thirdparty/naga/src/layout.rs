//! naga gives every struct and array an explicit memory layout (Offset, ArrayStride, ...), but Vulkan only
//! allows one on types in buffers and push constants, not on function or workgroup variables
//! (VUID-StandaloneSpirv-None-10684). This removes the layout from types no buffer uses.

use std::collections::{HashMap, HashSet};

const HEADER_WORDS: usize = 5;

const OP_TYPE_ARRAY: u32 = 28;
const OP_TYPE_RUNTIME_ARRAY: u32 = 29;
const OP_TYPE_STRUCT: u32 = 30;
const OP_TYPE_POINTER: u32 = 32;
const OP_DECORATE: u32 = 71;
const OP_MEMBER_DECORATE: u32 = 72;

fn needs_layout(storage_class: u32) -> bool {
    // Uniform, PushConstant, StorageBuffer, ShaderRecordBuffer, PhysicalStorageBuffer
    matches!(storage_class, 2 | 9 | 12 | 5343 | 5349)
}

fn is_layout(decoration: u32) -> bool {
    // RowMajor, ColMajor, ArrayStride, MatrixStride, Offset
    matches!(decoration, 4 | 5 | 6 | 7 | 35)
}

fn instructions(words: &[u32]) -> impl Iterator<Item = &[u32]> {
    let mut rest = &words[HEADER_WORDS.min(words.len())..];
    std::iter::from_fn(move || {
        let length = (*rest.first()? >> 16) as usize;
        if length == 0 || length > rest.len() {
            return None;
        }
        let (instruction, tail) = rest.split_at(length);
        rest = tail;
        Some(instruction)
    })
}

pub fn strip_unused_layouts(words: Vec<u32>) -> Vec<u32> {
    let mut members: HashMap<u32, &[u32]> = HashMap::new();
    let mut pending: Vec<u32> = Vec::new();
    for i in instructions(&words) {
        match i[0] & 0xffff {
            OP_TYPE_ARRAY | OP_TYPE_RUNTIME_ARRAY => drop(members.insert(i[1], &i[2..3])),
            OP_TYPE_STRUCT => drop(members.insert(i[1], &i[2..])),
            OP_TYPE_POINTER if needs_layout(i[2]) => pending.push(i[3]),
            _ => {}
        }
    }
    let mut in_buffer: HashSet<u32> = HashSet::new();
    while let Some(id) = pending.pop() {
        if in_buffer.insert(id) {
            pending.extend(members.get(&id).into_iter().flat_map(|m| m.iter().copied()));
        }
    }

    let mut out = words[..HEADER_WORDS.min(words.len())].to_vec();
    for i in instructions(&words) {
        let decoration = match i[0] & 0xffff {
            OP_DECORATE => i[2],
            OP_MEMBER_DECORATE => i[3],
            _ => u32::MAX,
        };
        if !(is_layout(decoration) && !in_buffer.contains(&i[1])) {
            out.extend_from_slice(i);
        }
    }
    out
}
