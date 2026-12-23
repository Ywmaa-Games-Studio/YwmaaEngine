//! C API around naga, see ../include/ynaga.h

mod layout;

use naga::{
    back::spv,
    proc::{BoundsCheckPolicies, BoundsCheckPolicy::Unchecked},
    valid::{Capabilities, ValidationFlags, Validator},
    ResourceBinding, ShaderStage,
};
use std::{
    ffi::{c_char, CStr, CString},
    panic::{catch_unwind, AssertUnwindSafe},
    ptr,
};

#[repr(C)]
pub struct YnagaBinding {
    group: u32,
    binding: u32,
    set: u32,
    vulkan_binding: u32,
}

#[repr(C)]
pub struct YnagaResult {
    words: *mut u32,
    word_count: usize,
    error: *mut c_char,
}

fn compile(source: &str, entry: &str, stage: u32, spirv_minor: u32, bindings: &[YnagaBinding]) -> Result<Vec<u32>, String> {
    let shader_stage = match stage {
        0 => ShaderStage::Vertex,
        1 => ShaderStage::Fragment,
        2 => ShaderStage::Compute,
        _ => return Err(format!("unknown shader stage {stage}")),
    };
    let module = naga::front::wgsl::parse_str(source).map_err(|e| e.emit_to_string(source))?;
    let info = Validator::new(ValidationFlags::all(), Capabilities::all())
        .validate(&module)
        .map_err(|e| e.emit_to_string(source))?;
    if !module.entry_points.iter().any(|e| e.name == entry && e.stage == shader_stage) {
        return Err(format!("no {shader_stage:?} entry point named '{entry}'"));
    }

    let mut options = spv::Options {
        lang_version: (1, spirv_minor as u8),
        // No ADJUST_COORDINATE_SPACE: the engine already handles Vulkan's Y direction.
        flags: spv::WriterFlags::empty(),
        // Same behavior as GLSL: no hidden checks or zero fills.
        bounds_check_policies: BoundsCheckPolicies {
            index: Unchecked,
            buffer: Unchecked,
            image_load: Unchecked,
            binding_array: Unchecked,
        },
        zero_initialize_workgroup_memory: spv::ZeroInitializeWorkgroupMemoryMode::None,
        force_loop_bounding: false,
        ..Default::default()
    };
    // naga wants every resource listed once the map is used.
    for (_, variable) in module.global_variables.iter() {
        if let Some(b) = variable.binding {
            options.binding_map.insert(b, spv::BindingInfo { descriptor_set: b.group, binding: b.binding, binding_array_size: None });
        }
    }
    for b in bindings {
        options.binding_map.insert(
            ResourceBinding { group: b.group, binding: b.binding },
            spv::BindingInfo { descriptor_set: b.set, binding: b.vulkan_binding, binding_array_size: None },
        );
    }

    let pipeline = spv::PipelineOptions { shader_stage, entry_point: entry.into() };
    spv::write_vec(&module, &info, &options, Some(&pipeline))
        .map(layout::strip_unused_layouts)
        .map_err(|e| e.to_string())
}

/// # Safety
/// See ynaga.h: `source` and `entry_point` are null terminated, `bindings` has `binding_count` items.
#[no_mangle]
pub unsafe extern "C" fn ynaga_wgsl_to_spirv(
    source: *const c_char,
    entry_point: *const c_char,
    stage: u32,
    spirv_minor: u32,
    bindings: *const YnagaBinding,
    binding_count: usize,
) -> YnagaResult {
    let result = catch_unwind(AssertUnwindSafe(|| {
        if source.is_null() || entry_point.is_null() {
            return Err("missing source or entry point".to_string());
        }
        let source = CStr::from_ptr(source).to_str().map_err(|e| e.to_string())?;
        let entry = CStr::from_ptr(entry_point).to_str().map_err(|e| e.to_string())?;
        let bindings = if bindings.is_null() { &[] } else { std::slice::from_raw_parts(bindings, binding_count) };
        compile(source, entry, stage, spirv_minor, bindings)
    }))
    .unwrap_or_else(|_| Err("naga crashed on this shader (unsupported feature?)".to_string()));

    match result {
        Ok(words) => {
            let words = words.into_boxed_slice();
            let word_count = words.len();
            YnagaResult { words: Box::into_raw(words) as *mut u32, word_count, error: ptr::null_mut() }
        }
        Err(message) => {
            let message = CString::new(message.replace('\0', " ")).unwrap_or_default();
            YnagaResult { words: ptr::null_mut(), word_count: 0, error: message.into_raw() }
        }
    }
}

/// # Safety
/// `result` comes from `ynaga_wgsl_to_spirv` and is freed once.
#[no_mangle]
pub unsafe extern "C" fn ynaga_result_free(result: *mut YnagaResult) {
    if result.is_null() {
        return;
    }
    let r = &mut *result;
    if !r.words.is_null() {
        drop(Box::from_raw(ptr::slice_from_raw_parts_mut(r.words, r.word_count)));
    }
    if !r.error.is_null() {
        drop(CString::from_raw(r.error));
    }
    *r = YnagaResult { words: ptr::null_mut(), word_count: 0, error: ptr::null_mut() };
}
