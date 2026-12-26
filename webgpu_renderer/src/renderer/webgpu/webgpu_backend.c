#include "webgpu_types.inl"

#include "webgpu_backend.h"
#include <stdint.h>
#include <stdio.h>
#include "platform/webgpu_platform.h"
#include "webgpu_swapchain.h"
#include "webgpu_window.h"
#include "webgpu_device.h"
#include "webgpu_image.h"
#include "webgpu_shader_utils.h"
#include "webgpu_pipeline.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/asserts.h"

#include "renderer/renderer_frontend.h"
#include "renderer/gpu_driven.h"
#include "renderer/light_grid.h"
#include "renderer/shader_source.h"
#include "resources/image_mips.h"
#include "platform/platform.h"

#include "data_structures/darray.h"

#include "systems/shader_system.h"
#include "systems/material_system.h"
#include "systems/texture_system.h"
#include "systems/resource_system.h"
#ifdef YPLATFORM_WEB
#include <emscripten/html5.h>
#endif
void webgpu_bind_layout_set_default(WGPUBindGroupLayoutEntry *bindingLayout);


static WGPUSampler webgpu_sampler_get(WEBGPU_CONTEXT* context, RHI_SAMPLER sampler) {
    if (!context || sampler.id == RHI_HANDLE_INVALID_ID || sampler.id > WEBGPU_MAX_SAMPLERS) {
        return 0;
    }
    return context->samplers[sampler.id - 1];
}

static b8 wgpu_recreate_swapchain(RENDERER_PLUGIN* plugin);

WGPUTextureView get_next_surface_texture_view(WEBGPU_CONTEXT* context);

// The index of the global bind set.
const u32 BIND_GROUP_SET_INDEX_GLOBAL = 0;
// The index of the instance bind set.
const u32 BIND_GROUP_SET_INDEX_INSTANCE = 1;

static void webgpu_pass_state_reset(WEBGPU_CONTEXT* context) {
    //START Reset per-renderpass state cache.
    context->bound_pipeline = 0;
    for (u32 i = 0; i < WEBGPU_SHADER_BIND_GROUPS; ++i) {
        context->bound_bind_groups[i] = 0;
        context->bound_dynamic_offsets[i] = 0;
        context->bound_has_dynamic[i] = false;
    }
    context->bound_vertex_buffer = 0;
    context->bound_vertex_offset = 0;
    context->bound_index_buffer = 0;
    context->bound_index_offset = 0;
    context->bound_scissor_valid = false;
    //END Reset per-renderpass state cache.
}

static void webgpu_pass_set_bind_group(WEBGPU_CONTEXT* context, WGPURenderPassEncoder pass, u32 group_index, WGPUBindGroup group, b8 has_dynamic, u32 dynamic_offset) {
    if (group_index < WEBGPU_SHADER_BIND_GROUPS) {
        if (context->bound_bind_groups[group_index] == group &&
            context->bound_has_dynamic[group_index] == has_dynamic &&
            (!has_dynamic || context->bound_dynamic_offsets[group_index] == dynamic_offset)) {
            return;
        }
        context->bound_bind_groups[group_index] = group;
        context->bound_has_dynamic[group_index] = has_dynamic;
        context->bound_dynamic_offsets[group_index] = has_dynamic ? dynamic_offset : 0;
    }
    if (has_dynamic) {
        wgpuRenderPassEncoderSetBindGroup(pass, group_index, group, 1, &dynamic_offset);
    } else {
        wgpuRenderPassEncoderSetBindGroup(pass, group_index, group, 0, NULL);
    }
}

static void webgpu_shader_global_ring_destroy(RENDERER_PLUGIN* plugin, WEBGPU_SHADER* shader) {
    //START Destroy global uniform ring.
    if (shader->global_bind_group) {
        wgpuBindGroupRelease(shader->global_bind_group);
        shader->global_bind_group = 0;
    }
    if (shader->global_ubo_buffer.internal_data) {
        webgpu_buffer_destroy_internal(plugin, &shader->global_ubo_buffer);
    }
    if (shader->cpu_global_ring) {
        yfree(shader->cpu_global_ring);
        shader->cpu_global_ring = 0;
    }
    shader->global_ring_capacity = 0;
    shader->global_ring_cursor = 0;
    shader->global_ring_needs_grow = false;
    //END Destroy global uniform ring.
}

static WGPUBuffer webgpu_light_grid_buffer_get(WEBGPU_CONTEXT* context) {
    if (!context->light_grid_buffer) {
        // Zeroed, so there are no lights until some are set.
        WGPUBufferDescriptor desc = {0};
        desc.label = (WGPUStringView){"light grid", sizeof("light grid") - 1};
        desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
        desc.size = sizeof(RENDER_LIGHT_GRID);
        context->light_grid_buffer = wgpuDeviceCreateBuffer(context->device, &desc);
    }
    return context->light_grid_buffer;
}

b8 webgpu_renderer_light_grid_set(RENDERER_PLUGIN* plugin, const struct RENDER_LIGHT_GRID* grid) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WGPUBuffer buffer = webgpu_light_grid_buffer_get(context);
    if (!buffer) {
        return false;
    }
    WGPUQueue queue = wgpuDeviceGetQueue(context->device);
    wgpuQueueWriteBuffer(queue, buffer, 0, grid, light_grid_lights_end(grid));
    if (grid->index_count > 0) {
        // Sizes are multiples of 4.
        wgpuQueueWriteBuffer(queue, buffer, offsetof(RENDER_LIGHT_GRID, indices), grid->indices, get_aligned(grid->index_count * sizeof(u16), 4));
    }
    wgpuQueueRelease(queue);
    return true;
}

static b8 webgpu_shader_global_ring_create(RENDERER_PLUGIN* plugin, WEBGPU_SHADER* shader, u32 capacity) {
    //START Create global uniform ring.
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    SHADER* frontend = shader->frontend_shader;
    if (!frontend || frontend->global_ubo_stride == 0 || capacity == 0) {
        return true;
    }

    webgpu_shader_global_ring_destroy(plugin, shader);

    u64 buffer_size = (u64)capacity * frontend->global_ubo_stride;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, buffer_size, false, &shader->global_ubo_buffer)) {
        PRINT_ERROR("Failed to create WebGPU global uniform ring buffer for shader '%s'.", frontend->name);
        return false;
    }

    shader->cpu_global_ring = yallocate_aligned(buffer_size, 16, MEMORY_TAG_RENDERER);
    yzero_memory(shader->cpu_global_ring, buffer_size);
    shader->global_ring_capacity = capacity;
    shader->global_ring_cursor = 0;
    shader->global_ring_needs_grow = false;

    u32 entry_count = shader->config.bind_group_layout_desc[BIND_GROUP_SET_INDEX_GLOBAL].entryCount;
    WGPUBindGroupEntry entries[2] = {0};
    entries[0].binding = 0;
    entries[0].buffer = ((WEBGPU_BUFFER*)shader->global_ubo_buffer.internal_data)->handle;
    entries[0].size = frontend->global_ubo_stride;
    if (entry_count > 1) {
        entries[1].binding = 1;
        entries[1].buffer = webgpu_light_grid_buffer_get(context);
        entries[1].size = sizeof(RENDER_LIGHT_GRID);
    }

    WGPUBindGroupDescriptor bind_group_desc = {0};
    bind_group_desc.nextInChain = NULL;
    bind_group_desc.label = (WGPUStringView){"global bind group", sizeof("global bind group") - 1};
    bind_group_desc.layout = shader->bind_group_layouts[BIND_GROUP_SET_INDEX_GLOBAL];
    bind_group_desc.entryCount = entry_count;
    bind_group_desc.entries = entries;

    shader->global_bind_group = wgpuDeviceCreateBindGroup(context->device, &bind_group_desc);
    if (!shader->global_bind_group) {
        PRINT_ERROR("Failed to create WebGPU global bind group for shader '%s'.", frontend->name);
        webgpu_shader_global_ring_destroy(plugin, shader);
        return false;
    }
    return true;
    //END Create global uniform ring.
}

static void webgpu_shader_instance_ring_destroy(RENDERER_PLUGIN* plugin, WEBGPU_SHADER* shader) {
    //START Destroy instance uniform ring.
    if (shader->instance_bind_group) {
        wgpuBindGroupRelease(shader->instance_bind_group);
        shader->instance_bind_group = 0;
    }
    if (shader->instance_ubo_buffer.internal_data) {
        webgpu_buffer_destroy_internal(plugin, &shader->instance_ubo_buffer);
    }
    if (shader->cpu_instance_ring) {
        yfree(shader->cpu_instance_ring);
        shader->cpu_instance_ring = 0;
    }
    shader->instance_ring_capacity = 0;
    shader->instance_ring_cursor = 0;
    shader->instance_ring_needs_grow = false;
    shader->instance_draw_dirty = false;
    //END Destroy instance uniform ring.
}

static b8 webgpu_shader_instance_ring_create(RENDERER_PLUGIN* plugin, WEBGPU_SHADER* shader, u32 capacity) {
    //START Create instance uniform ring.
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    SHADER* frontend = shader->frontend_shader;
    if (!frontend || frontend->ubo_stride == 0 || capacity == 0) {
        return true;
    }

    webgpu_shader_instance_ring_destroy(plugin, shader);

    u64 buffer_size = (u64)capacity * frontend->ubo_stride;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, buffer_size, false, &shader->instance_ubo_buffer)) {
        PRINT_ERROR("Failed to create WebGPU instance uniform ring buffer for shader '%s'.", frontend->name);
        return false;
    }

    shader->cpu_instance_ring = yallocate_aligned(buffer_size, 16, MEMORY_TAG_RENDERER);
    yzero_memory(shader->cpu_instance_ring, buffer_size);
    shader->instance_ring_capacity = capacity;
    shader->instance_ring_cursor = 0;
    shader->instance_ring_needs_grow = false;
    shader->instance_draw_dirty = false;

    WGPUBindGroupEntry binding_entry = {0};
    binding_entry.nextInChain = NULL;
    binding_entry.binding = 0;
    binding_entry.buffer = ((WEBGPU_BUFFER*)shader->instance_ubo_buffer.internal_data)->handle;
    binding_entry.offset = 0;
    binding_entry.size = frontend->ubo_stride;

    WGPUBindGroupDescriptor bind_group_desc = {0};
    bind_group_desc.nextInChain = NULL;
    bind_group_desc.label = (WGPUStringView){"instance bind group", sizeof("instance bind group") - 1};
    bind_group_desc.layout = shader->bind_group_layouts[BIND_GROUP_SET_INDEX_INSTANCE];
    bind_group_desc.entryCount = 1;
    bind_group_desc.entries = &binding_entry;

    shader->instance_bind_group = wgpuDeviceCreateBindGroup(context->device, &bind_group_desc);
    if (!shader->instance_bind_group) {
        PRINT_ERROR("Failed to create WebGPU instance bind group for shader '%s'.", frontend->name);
        webgpu_shader_instance_ring_destroy(plugin, shader);
        return false;
    }
    return true;
    //END Create instance uniform ring.
}

static void webgpu_shader_commit_instance_ubo(WEBGPU_CONTEXT* context, SHADER* frontend_shader) {
    //START Commit per-draw instance uniform slice.
    if (!frontend_shader || !frontend_shader->internal_data) {
        return;
    }
    WEBGPU_SHADER* internal = (WEBGPU_SHADER*)frontend_shader->internal_data;
    if (internal->instance_uniform_count < 1 || !internal->instance_bind_group || !internal->cpu_instance_shadow || !internal->cpu_instance_ring) {
        return;
    }
    if (!internal->instance_draw_dirty || frontend_shader->ubo_stride == 0) {
        return;
    }
    u32 inst_id = (frontend_shader->bound_instance_id < WEBGPU_MAX_MATERIAL_COUNT) ? frontend_shader->bound_instance_id : 0;

    u32 slot = internal->instance_ring_cursor;
    if (slot >= internal->instance_ring_capacity) {
        if (!internal->instance_ring_needs_grow) {
            PRINT_WARNING("WebGPU instance uniform ring exhausted (%u slots) for shader '%s'; growing next frame.", internal->instance_ring_capacity, frontend_shader->name);
        }
        internal->instance_ring_needs_grow = true;
        slot = internal->instance_ring_capacity - 1;
    } else {
        internal->instance_ring_cursor++;
    }

    u64 stride = frontend_shader->ubo_stride;
    u64 dst_offset = (u64)slot * stride;
    u64 src_offset = (u64)inst_id * stride;
    ycopy_memory(internal->cpu_instance_ring + dst_offset, internal->cpu_instance_shadow + src_offset, stride);

    u32 dynamic_offset = (u32)dst_offset;
    webgpu_pass_set_bind_group(context, context->current_renderpass, BIND_GROUP_SET_INDEX_INSTANCE, internal->instance_bind_group, true, dynamic_offset);
    internal->instance_draw_dirty = false;
    //END Commit per-draw instance uniform slice.
}

b8 webgpu_device_poll(WEBGPU_CONTEXT* context){
#ifndef YPLATFORM_WEB
    return wgpuDevicePoll(context->device, true, NULL);
#else
    return true;
#endif
}

b8 webgpu_renderer_backend_init(RENDERER_PLUGIN* plugin, const  RENDERER_BACKEND_CONFIG* config, u8* out_window_render_target_count) {
    plugin->internal_context_size = sizeof(WEBGPU_CONTEXT);
    plugin->internal_context = yallocate_aligned(plugin->internal_context_size, 8, MEMORY_TAG_RENDERER);
    yzero_memory(plugin->internal_context, plugin->internal_context_size);
    // Cold-cast the context

    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    context->plugin = plugin;
    // Just set some default values for the framebuffer for now.
    // It doesn't really matter what these are because they will be
    // overridden, but are needed for swapchain creation.
    context->framebuffer_width = 1280;
    context->framebuffer_height = 720;
    context->render_flag_changed = false;
    context->flags = config->flags;

    // We create a descriptor
    WGPUInstanceDescriptor desc = {0};
    desc.nextInChain = NULL;

    context->instance = wgpuCreateInstance(&desc);

    // We can check whether there is actually an instance created
    if (!context->instance) {
        PRINT_ERROR("Could not initialize WebGPU!");
        return false;
    }

    // TODO: implement multi-threading.
    context->multithreading_enabled = false;

    //START Surface
    PRINT_DEBUG("Creating WebGPU surface...");
    if (!platform_create_webgpu_surface(context, platform_window_main_get(), &context->surface)) {
        PRINT_ERROR("Failed to create platform surface!");
        return false;
    }
    PRINT_DEBUG("WebGPU surface created.");
    //END

    if (!webgpu_device_create(context)){
        return false;
    }

    // Save off the number of images we have as the number of render targets needed.
    *out_window_render_target_count = 1;

#ifdef YPLATFORM_WEB // early return because webgpu will handle the rest once done
    return true;
#endif
    return webgpu_renderer_backend_post_device_init(context);

}

// Timestamps come in the GPU's own unit, and wgpu-native doesn't say how long that is (1 ns on RTX 3070, about 77 ns on
// Mali-G610). So compare them with the CPU's clock. Returns 0 until enough time has passed to be accurate.
static f64 timestamp_unit_ns_get(WEBGPU_CONTEXT* context, u64 ticks) {
#ifdef YPLATFORM_WEB
    (void)context;
    (void)ticks;
    return 1.0;  // Browsers convert to nanoseconds.
#else
    if (context->timestamp_first_ticks == 0 || ticks <= context->timestamp_first_ticks) {
        context->timestamp_first_ticks = ticks;
        context->timestamp_first_time = context->timestamp_submit_time;
        context->timestamp_unit_ns = 0.0;
        return 0.0;
    }
    f64 seconds = context->timestamp_submit_time - context->timestamp_first_time;
    if (seconds >= 2.0) {
        // Gets more accurate the longer the app runs, up to a point where rounding doesn't matter anymore.
        if (context->timestamp_unit_ns == 0.0 || seconds < 60.0) {
            context->timestamp_unit_ns = seconds * 1e9 / (f64)(ticks - context->timestamp_first_ticks);
        }
    }
    return context->timestamp_unit_ns;
#endif
}

static void on_timestamp_readback_mapped(WGPUMapAsyncStatus status, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    (void)message;
    (void)userdata2;
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)userdata1;
    if (!context) {
        return;
    }
    context->timestamp_readback_pending = false;
    if (status != WGPUMapAsyncStatus_Success) {
        return;
    }
    if (context->shutting_down || !context->timestamp_readback_buffer) {
        if (context->timestamp_readback_buffer) {
            wgpuBufferUnmap(context->timestamp_readback_buffer);
        }
        return;
    }
    u32 pass_count = context->timestamp_readback_pass_count;
    u64 byte_size = (u64)pass_count * 2u * sizeof(u64);
    if (pass_count > 0) {
        const u64* ts = (const u64*)wgpuBufferGetConstMappedRange(context->timestamp_readback_buffer, 0, byte_size);
        f64 unit_ns = ts && pass_count > 0 ? timestamp_unit_ns_get(context, ts[0]) : 0.0;
        if (unit_ns > 0.0) {
            const f64 to_ms = unit_ns * 1e-6;
            RHI_GPU_FRAME_TIMINGS out = {0};
            u64 min_t0 = UINT64_MAX;
            u64 max_t1 = 0;
            f64 sum_ms = 0.0;
            for (u32 i = 0; i < pass_count; ++i) {
                u64 t0 = ts[i * 2 + 0];
                u64 t1 = ts[i * 2 + 1];
                if (t1 >= t0) {
                    f64 dur_ms = (f64)(t1 - t0) * to_ms;
                    sum_ms += dur_ms;
                    if (t0 < min_t0) {
                        min_t0 = t0;
                    }
                    if (t1 > max_t1) {
                        max_t1 = t1;
                    }
                    switch (context->timestamp_readback_scopes[i]) {
                        case RHI_GPU_TIMING_SCOPE_SHADOW: out.shadow_ms += dur_ms; break;
                        case RHI_GPU_TIMING_SCOPE_WORLD:  out.world_ms += dur_ms; break;
                        case RHI_GPU_TIMING_SCOPE_POST:   out.post_ms += dur_ms; break;
                        case RHI_GPU_TIMING_SCOPE_UI:     out.ui_ms += dur_ms; break;
                        default: break;
                    }
                }
            }
            out.frame_ms = (max_t1 >= min_t0 && min_t0 != UINT64_MAX) ? ((f64)(max_t1 - min_t0) * to_ms) : sum_ms;
            out.valid = (pass_count > 0);
            context->last_gpu_timings = out;
        }
    }
    wgpuBufferUnmap(context->timestamp_readback_buffer);
}

static void on_pixel_read_mapped(WGPUMapAsyncStatus status, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    (void)message;
    (void)userdata2;
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)userdata1;
    // Shutting down also ends here, with an error.
    context->pixel_read = WEBGPU_PIXEL_READ_NONE;
    if (status != WGPUMapAsyncStatus_Success || !context->pixel_read_buffer) {
        return;
    }
    const u8* rgba = (const u8*)wgpuBufferGetConstMappedRange(context->pixel_read_buffer, 0, sizeof(context->pixel_read_rgba));
    if (rgba) {
        ycopy_memory(context->pixel_read_rgba, rgba, sizeof(context->pixel_read_rgba));
        context->pixel_read = WEBGPU_PIXEL_READ_READY;
    }
    wgpuBufferUnmap(context->pixel_read_buffer);
}

b8 webgpu_renderer_backend_post_device_init(struct WEBGPU_CONTEXT* context){
    if (!webgpu_swapchain_create(context, context->framebuffer_width, context->framebuffer_height)){
        return false;
    }

    if (!wgpu_recreate_swapchain(context->plugin)) {
        PRINT_ERROR("Failed to create swapchain.");
        return false;
    }

    //START Optional GPU timestamp query resources.
    if (context->supports_timestamp_queries) {
        WGPUQuerySetDescriptor qs_desc = {0};
        qs_desc.label = (WGPUStringView){"frame_timestamps", sizeof("frame_timestamps") - 1};
        qs_desc.type = WGPUQueryType_Timestamp;
        qs_desc.count = WEBGPU_TIMESTAMP_MAX_QUERIES;
        context->timestamp_query_set = wgpuDeviceCreateQuerySet(context->device, &qs_desc);

        u64 buf_size = (u64)WEBGPU_TIMESTAMP_MAX_QUERIES * sizeof(u64);
        WGPUBufferDescriptor res_desc = {0};
        res_desc.label = (WGPUStringView){"timestamp_resolve", sizeof("timestamp_resolve") - 1};
        res_desc.size = buf_size;
        res_desc.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
        context->timestamp_resolve_buffer = wgpuDeviceCreateBuffer(context->device, &res_desc);

        WGPUBufferDescriptor rb_desc = {0};
        rb_desc.label = (WGPUStringView){"timestamp_readback", sizeof("timestamp_readback") - 1};
        rb_desc.size = buf_size;
        rb_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
        context->timestamp_readback_buffer = wgpuDeviceCreateBuffer(context->device, &rb_desc);

        if (!context->timestamp_query_set || !context->timestamp_resolve_buffer || !context->timestamp_readback_buffer) {
            if (context->timestamp_readback_buffer) { wgpuBufferRelease(context->timestamp_readback_buffer); context->timestamp_readback_buffer = 0; }
            if (context->timestamp_resolve_buffer) { wgpuBufferRelease(context->timestamp_resolve_buffer); context->timestamp_resolve_buffer = 0; }
            if (context->timestamp_query_set) { wgpuQuerySetRelease(context->timestamp_query_set); context->timestamp_query_set = 0; }
            context->supports_timestamp_queries = false;
        }
    }
    //END Optional GPU timestamp query resources.

    PRINT_INFO("WebGPU renderer initialized successfully.");
    return true;
}

void webgpu_renderer_backend_shutdown(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    // Destroy in the opposite order of creation.
    context->shutting_down = true;

    if (context->device) {
        webgpu_device_poll(context);
    }
    if (context->instance) {
        wgpuInstanceProcessEvents(context->instance);
    }

    if (context->timestamp_readback_buffer) {
        wgpuBufferRelease(context->timestamp_readback_buffer);
        context->timestamp_readback_buffer = 0;
    }
    if (context->timestamp_resolve_buffer) {
        wgpuBufferRelease(context->timestamp_resolve_buffer);
        context->timestamp_resolve_buffer = 0;
    }
    if (context->timestamp_query_set) {
        wgpuQuerySetRelease(context->timestamp_query_set);
        context->timestamp_query_set = 0;
    }
    context->timestamp_readback_pending = false;

    if (context->light_grid_buffer) {
        wgpuBufferRelease(context->light_grid_buffer);
        context->light_grid_buffer = 0;
    }
    if (context->pixel_read_buffer) {
        wgpuBufferRelease(context->pixel_read_buffer);
        context->pixel_read_buffer = 0;
    }
    context->pixel_read = WEBGPU_PIXEL_READ_NONE;

    //START Release any remaining compute pipelines.
    for (u32 i = 0; i < WEBGPU_MAX_COMPUTE_PIPELINES; ++i) {
        if (context->compute_pipelines[i].in_use) {
            webgpu_renderer_compute_pipeline_destroy(plugin, (RHI_COMPUTE_PIPELINE){i + 1});
        }
    }
    //END Release any remaining compute pipelines.

    //START Release instanced cubes state.
    if (context->instanced_cubes_state) {
        typedef struct WEBGPU_INSTANCED_CUBES_STATE_HDR {
            WGPURenderPipeline pipeline;
            WGPUPipelineLayout pipeline_layout;
            WGPUBindGroupLayout bind_group_layout;
            RENDER_BUFFER vertex_buffer;
            RENDER_BUFFER index_buffer;
            RENDER_BUFFER draw_ubo;
            b8 initialized;
            b8 failed;
        } WEBGPU_INSTANCED_CUBES_STATE_HDR;
        WEBGPU_INSTANCED_CUBES_STATE_HDR* cs = (WEBGPU_INSTANCED_CUBES_STATE_HDR*)context->instanced_cubes_state;
        if (cs->vertex_buffer.internal_data) {
            renderer_renderbuffer_destroy(&cs->vertex_buffer);
        }
        if (cs->index_buffer.internal_data) {
            renderer_renderbuffer_destroy(&cs->index_buffer);
        }
        if (cs->draw_ubo.internal_data) {
            renderer_renderbuffer_destroy(&cs->draw_ubo);
        }
        if (cs->pipeline) {
            wgpuRenderPipelineRelease(cs->pipeline);
        }
        if (cs->pipeline_layout) {
            wgpuPipelineLayoutRelease(cs->pipeline_layout);
        }
        if (cs->bind_group_layout) {
            wgpuBindGroupLayoutRelease(cs->bind_group_layout);
        }
        yfree(cs);
        context->instanced_cubes_state = 0;
    }
    //END Release instanced cubes state.

    //START Release any remaining pooled samplers.
    for (u32 i = 0; i < WEBGPU_MAX_SAMPLERS; ++i) {
        if (context->samplers[i]) {
            wgpuSamplerRelease(context->samplers[i]);
            context->samplers[i] = 0;
        }
    }
    //END Release any remaining pooled samplers.

    if (context->device) {
        webgpu_device_poll(context);
    }

    webgpu_windows_destroy(context);
    webgpu_swapchain_destroy(context);

    if (context->depth_texture) {
        if (context->depth_texture->internal_data) {
            webgpu_image_destroy((WEBGPU_IMAGE*)context->depth_texture->internal_data, TEXTURE_FORMAT_RGBA8, context->depth_texture->channel_count, context->depth_texture->type);
            yfree(context->depth_texture->internal_data);
            context->depth_texture->internal_data = 0;
        }
        yfree(context->depth_texture);
        context->depth_texture = 0;
    }

    if (context->render_texture) {
        if (context->render_texture->internal_data) {
            yfree(context->render_texture->internal_data);
            context->render_texture->internal_data = 0;
        }
        yfree(context->render_texture);
        context->render_texture = 0;
    }

    webgpu_device_destroy(context);

    PRINT_DEBUG("Destroying WebGPU Surface...");
    wgpuSurfaceRelease(context->surface);

    PRINT_DEBUG("Destroying WebGPU instance...");
    // We clean up the WebGPU instance
    wgpuInstanceRelease(context->instance);

    if (plugin->internal_context) {
        yfree(plugin->internal_context);
        plugin->internal_context = 0;
        plugin->internal_context_size = 0;
    }
}

void webgpu_renderer_wait_idle(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (context && context->device) {
        webgpu_device_poll(context);
    }
}

void webgpu_renderer_capabilities_get(RENDERER_PLUGIN* plugin, RHI_CAPABILITIES* out_caps) {
    if (!out_caps) {
        return;
    }
    yzero_memory(out_caps, sizeof(RHI_CAPABILITIES));
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context) {
        return;
    }
    out_caps->min_uniform_buffer_offset_alignment = context->device_supported_limits.minUniformBufferOffsetAlignment
        ? context->device_supported_limits.minUniformBufferOffsetAlignment
        : 256u;
    out_caps->max_bind_groups = context->device_supported_limits.maxBindGroups
        ? context->device_supported_limits.maxBindGroups
        : 4u;
    out_caps->max_storage_buffer_size = YMIN(context->device_supported_limits.maxStorageBufferBindingSize, context->device_supported_limits.maxBufferSize);
    out_caps->max_sampler_anisotropy = 4.0f;
    out_caps->supports_anisotropy = true;
#ifdef YWEBGPU_USE_PUSH_CONSTANTS
    out_caps->supports_push_constants = true;
    out_caps->max_push_constant_size = 128;
#else
    out_caps->supports_push_constants = false;
    out_caps->max_push_constant_size = 0;
#endif
    out_caps->supports_dynamic_rendering = true;
    out_caps->supports_sync2 = false;
    out_caps->supports_bindless = false;
    out_caps->supports_multi_draw_indirect = false;
    out_caps->prefers_single_draws = false;
    out_caps->supports_timestamp_queries = (context->timestamp_query_set != 0);
    out_caps->supports_bc7 = wgpuDeviceHasFeature(context->device, WGPUFeatureName_TextureCompressionBC) ? true : false;
    out_caps->supports_astc = wgpuDeviceHasFeature(context->device, WGPUFeatureName_TextureCompressionASTC) ? true : false;
    if (context->adapter_name[0]) {
        string_ncopy(out_caps->device_name, context->adapter_name, sizeof(out_caps->device_name) - 1);
    } else {
        string_ncopy(out_caps->device_name, "WebGPU Adapter", sizeof(out_caps->device_name) - 1);
    }
    out_caps->device_name[sizeof(out_caps->device_name) - 1] = '\0';
    out_caps->device_type = context->adapter_type;
    out_caps->hardware_gpu_count = 0;
}

void webgpu_renderer_gpu_timing_scope_begin(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope) {
    if (!plugin || scope >= RHI_GPU_TIMING_SCOPE_COUNT) {
        return;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (context) {
        context->active_timing_scope = scope;
    }
}

void webgpu_renderer_gpu_timing_scope_end(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope) {
    (void)scope;
    if (!plugin) {
        return;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (context) {
        context->active_timing_scope = RHI_GPU_TIMING_SCOPE_FRAME;
    }
}

b8 webgpu_renderer_gpu_timings_get(RENDERER_PLUGIN* plugin, RHI_GPU_FRAME_TIMINGS* out_timings) {
    if (!plugin || !out_timings) {
        return false;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context) {
        yzero_memory(out_timings, sizeof(RHI_GPU_FRAME_TIMINGS));
        return false;
    }
    *out_timings = context->last_gpu_timings;
    return out_timings->valid;
}

void webgpu_renderer_backend_on_resized(RENDERER_PLUGIN* plugin, u16 width, u16 height) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    // Update the "framebuffer size generation", a counter which indicates when the
    // framebuffer size has been updated.
    context->framebuffer_width = width;
    context->framebuffer_height = height;
    context->framebuffer_size_generation++;

    PRINT_INFO("WebGPU renderer backend->resized: w/h/gen: %i/%i/%llu", width, height, context->framebuffer_size_generation);
}

b8 webgpu_renderer_backend_frame_begin(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data, b8 has_main_window) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    wgpuInstanceProcessEvents(context->instance);
    context->has_window_image = false;
    // Check if recreating swap chain and boot out.
    if (has_main_window && context->recreating_swapchain) {
        b8 result = webgpu_device_poll(context);
        if (!result) {
            PRINT_ERROR("webgpu_renderer_backend_frame_begin wgpuDevicePoll failed");
            return false;
        }
        PRINT_INFO("Recreating swapchain, booting.");
        return false;
    }

    // Check if the framebuffer has been resized. If so, a new swapchain must be created.
    // Also include a vsync changed check.
    if (has_main_window && (context->framebuffer_size_generation != context->framebuffer_size_last_generation || context->render_flag_changed)) {
        b8 result = webgpu_device_poll(context);
        if (!result) {
            PRINT_ERROR("webgpu_renderer_backend_frame_begin wgpuDevicePoll failed");
            return false;
        }

        if (context->render_flag_changed) {
            context->render_flag_changed = false;
        }

        // If the swapchain recreation failed (because, for example, the window was minimized),
        // boot out before unsetting the flag.
        if (!wgpu_recreate_swapchain(plugin)) {
            return false;
        }

        PRINT_INFO("Resized, booting.");
        return false;
    }
    // Render Texture View
    if (has_main_window) {
        WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)context->render_texture->internal_data;
        image->handle = NULL;
        image->width = context->framebuffer_width;
        image->height = context->framebuffer_height;
        image->view = get_next_surface_texture_view(context);
        if (!image->view) {
            PRINT_ERROR("Failed to create surface/render texture view.");
            return false;
        }
        context->has_window_image = true;
    }

    //START Prepare dynamic uniform rings for this frame.
    for (u32 i = 0; i < context->registered_shader_count; ++i) {
        WEBGPU_SHADER* shader = context->registered_shaders[i];
        if (!shader) {
            continue;
        }
        if (shader->global_ring_needs_grow) {
            webgpu_device_poll(context);
            u32 new_capacity = shader->global_ring_capacity * 2;
            PRINT_INFO("Growing WebGPU global uniform ring for '%s' to %u slots.", shader->frontend_shader->name, new_capacity);
            webgpu_shader_global_ring_create(plugin, shader, new_capacity);
        }
        if (shader->instance_ring_needs_grow) {
            webgpu_device_poll(context);
            u32 new_capacity = shader->instance_ring_capacity * 2;
            PRINT_INFO("Growing WebGPU instance uniform ring for '%s' to %u slots.", shader->frontend_shader->name, new_capacity);
            webgpu_shader_instance_ring_create(plugin, shader, new_capacity);
        }
        shader->global_ring_cursor = 0;
        shader->instance_ring_cursor = 0;
        shader->instance_draw_dirty = false;
    }
    //END Prepare dynamic uniform rings for this frame.

    context->timestamp_pass_count = 0;
    context->active_timing_scope = RHI_GPU_TIMING_SCOPE_FRAME;

    WGPUCommandEncoderDescriptor encoder_desc = {0};
    encoder_desc.nextInChain = NULL;
    encoder_desc.label = (WGPUStringView){"command encoder", sizeof("command encoder") - 1};
    context->encoder = wgpuDeviceCreateCommandEncoder(context->device, &encoder_desc);

    return true;
}

b8 webgpu_renderer_backend_frame_end(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;

    //START Upload active uniform ring slices before submitting commands.
    for (u32 i = 0; i < context->registered_shader_count; ++i) {
        WEBGPU_SHADER* shader = context->registered_shaders[i];
        if (!shader || !shader->frontend_shader) {
            continue;
        }
        if (shader->global_ring_cursor > 0 && shader->global_ubo_buffer.internal_data && shader->cpu_global_ring) {
            WGPUBuffer handle = ((WEBGPU_BUFFER*)shader->global_ubo_buffer.internal_data)->handle;
            u64 upload_size = (u64)shader->global_ring_cursor * shader->frontend_shader->global_ubo_stride;
            wgpuQueueWriteBuffer(context->queue, handle, 0, shader->cpu_global_ring, upload_size);
        }
        if (shader->instance_ring_cursor > 0 && shader->instance_ubo_buffer.internal_data && shader->cpu_instance_ring) {
            WGPUBuffer handle = ((WEBGPU_BUFFER*)shader->instance_ubo_buffer.internal_data)->handle;
            u64 upload_size = (u64)shader->instance_ring_cursor * shader->frontend_shader->ubo_stride;
            wgpuQueueWriteBuffer(context->queue, handle, 0, shader->cpu_instance_ring, upload_size);
        }
    }
    //END Upload active uniform ring slices before submitting commands.

    b8 kick_ts_map = false;
    u32 ts_pass_count = 0;
    if (context->timestamp_query_set && !context->timestamp_readback_pending && context->timestamp_pass_count > 0) {
        ts_pass_count = context->timestamp_pass_count;
        u32 query_count = ts_pass_count * 2u;
        wgpuCommandEncoderResolveQuerySet(
            context->encoder,
            context->timestamp_query_set,
            0,
            query_count,
            context->timestamp_resolve_buffer,
            0);
        wgpuCommandEncoderCopyBufferToBuffer(
            context->encoder,
            context->timestamp_resolve_buffer,
            0,
            context->timestamp_readback_buffer,
            0,
            (u64)query_count * sizeof(u64));
        context->timestamp_readback_pass_count = ts_pass_count;
        ycopy_memory(context->timestamp_readback_scopes, context->timestamp_pass_scopes, sizeof(E_RHI_GPU_TIMING_SCOPE) * ts_pass_count);
        kick_ts_map = true;
    }

    WGPUCommandBufferDescriptor cmd_buffer_descriptor = {0};
    cmd_buffer_descriptor.nextInChain = NULL;
    cmd_buffer_descriptor.label = (WGPUStringView){"Command buffer", sizeof("Command buffer") - 1};
    WGPUCommandBuffer command = wgpuCommandEncoderFinish(context->encoder, &cmd_buffer_descriptor);

    // Finally submit the command queue
    wgpuQueueSubmit(context->queue, 1, &command);

    if (kick_ts_map) {
        context->timestamp_submit_time = platform_get_absolute_time();
        context->timestamp_readback_pending = true;
        WGPUBufferMapCallbackInfo cb_info = {0};
        cb_info.mode = WGPUCallbackMode_AllowProcessEvents;
        cb_info.callback = on_timestamp_readback_mapped;
        cb_info.userdata1 = context;
        wgpuBufferMapAsync(
            context->timestamp_readback_buffer,
            WGPUMapMode_Read,
            0,
            (u64)ts_pass_count * 2u * sizeof(u64),
            cb_info);
    }

    if (context->pixel_read == WEBGPU_PIXEL_READ_RECORDED) {
        context->pixel_read = WEBGPU_PIXEL_READ_MAPPING;
        WGPUBufferMapCallbackInfo cb_info = {0};
        cb_info.mode = WGPUCallbackMode_AllowProcessEvents;
        cb_info.callback = on_pixel_read_mapped;
        cb_info.userdata1 = context;
        wgpuBufferMapAsync(context->pixel_read_buffer, WGPUMapMode_Read, 0, sizeof(context->pixel_read_rgba), cb_info);
    }

    wgpuCommandEncoderRelease(context->encoder);
    wgpuCommandBufferRelease(command);

#ifndef YPLATFORM_WEB
    //Present Texture
    if (context->has_window_image) {
        platform_window_present_begin(platform_window_main_get());
        if (wgpuSurfacePresent(context->surface) != WGPUStatus_Success) platform_window_present_failed(platform_window_main_get());
    }
#else
    //emscripten_request_animation_frame(frame, NULL);
#endif

    webgpu_windows_present(context);
    if (!context->has_window_image) return true;
    context->has_window_image = false;

    // Render Texture View
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)context->render_texture->internal_data;
    wgpuTextureViewRelease(image->view);

    // release the surface texture
    if (context->current_surface_texture.texture) {
        wgpuTextureRelease(context->current_surface_texture.texture);
        context->current_surface_texture.texture = NULL;
    }

    return true;
}

void webgpu_renderer_viewport_set(RENDERER_PLUGIN* plugin, Vector4 rect) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context->current_renderpass) {
        PRINT_WARNING("webgpu_renderer_viewport_set called outside of a render pass, ignoring.");
        return;
    }
    f32 x = rect.x;
    f32 y = rect.y;
    f32 w = rect.z;
    f32 h = rect.w;
    if (h < 0.0f) {
        y += h;
        h = -h;
    }
    f32 max_w = (f32)context->current_target_width;
    f32 max_h = (f32)context->current_target_height;
    f32 x0 = YCLAMP(x, 0.0f, max_w);
    f32 y0 = YCLAMP(y, 0.0f, max_h);
    f32 x1 = YCLAMP(x + w, x0, max_w);
    f32 y1 = YCLAMP(y + h, y0, max_h);
    wgpuRenderPassEncoderSetViewport(context->current_renderpass, x0, y0, x1 - x0, y1 - y0, 0.0f, 1.0f);
}

void webgpu_renderer_viewport_reset(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context->current_renderpass) {
        return;
    }
    wgpuRenderPassEncoderSetViewport(context->current_renderpass, 0.0f, 0.0f, (f32)context->current_target_width, (f32)context->current_target_height, 0.0f, 1.0f);
}

void webgpu_renderer_scissor_set(RENDERER_PLUGIN* plugin, Vector4 rect) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context->current_renderpass) {
        PRINT_WARNING("webgpu_renderer_scissor_set called outside of a render pass, ignoring.");
        return;
    }
    // Same convention as Vulkan: x, y = top-left corner in pixels, z, w = width, height.
    // WebGPU rejects rects outside the attachment, so clamp to it.
    f32 max_w = (f32)context->current_target_width;
    f32 max_h = (f32)context->current_target_height;
    f32 x0 = YCLAMP(rect.x, 0.0f, max_w);
    f32 y0 = YCLAMP(rect.y, 0.0f, max_h);
    f32 x1 = YCLAMP(rect.x + rect.z, x0, max_w);
    f32 y1 = YCLAMP(rect.y + rect.w, y0, max_h);
    u32 sx = (u32)x0;
    u32 sy = (u32)y0;
    u32 sw = (u32)(x1 - x0);
    u32 sh = (u32)(y1 - y0);
    if (context->bound_scissor_valid &&
        context->bound_scissor[0] == sx &&
        context->bound_scissor[1] == sy &&
        context->bound_scissor[2] == sw &&
        context->bound_scissor[3] == sh) {
        return;
    }
    context->bound_scissor[0] = sx;
    context->bound_scissor[1] = sy;
    context->bound_scissor[2] = sw;
    context->bound_scissor[3] = sh;
    context->bound_scissor_valid = true;
    wgpuRenderPassEncoderSetScissorRect(context->current_renderpass, sx, sy, sw, sh);
}

void webgpu_renderer_scissor_reset(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context->current_renderpass) {
        return;
    }
    u32 sx = 0, sy = 0;
    u32 sw = context->current_target_width;
    u32 sh = context->current_target_height;
    if (context->bound_scissor_valid &&
        context->bound_scissor[0] == sx &&
        context->bound_scissor[1] == sy &&
        context->bound_scissor[2] == sw &&
        context->bound_scissor[3] == sh) {
        return;
    }
    context->bound_scissor[0] = sx;
    context->bound_scissor[1] = sy;
    context->bound_scissor[2] = sw;
    context->bound_scissor[3] = sh;
    context->bound_scissor_valid = true;
    wgpuRenderPassEncoderSetScissorRect(context->current_renderpass, sx, sy, sw, sh);
}

b8 webgpu_renderer_renderpass_begin(RENDERER_PLUGIN* plugin, RENDERPASS* pass, RENDER_TARGET* target) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    //START Render Pass

    WEBGPU_RENDERPASS* internal_data = (WEBGPU_RENDERPASS*)pass->internal_data;

    // Max number of attachments
    WGPUTextureView attachment_views[32];
    for (u32 i = 0; i < target->attachment_count; ++i) {
        const RENDER_TARGET_ATTACHMENT* attachment = &target->attachments[i];
        const WEBGPU_IMAGE* image = (const WEBGPU_IMAGE*)attachment->texture->internal_data;
        attachment_views[i] = attachment->texture->type == TEXTURE_TYPE_2D_ARRAY ? image->layer_views[attachment->layer] : image->view;
    }

    u32 color_idx = 0;
    for (u32 i = 0; i < target->attachment_count; ++i) {
        if (target->attachments[i].type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
            WGPURenderPassColorAttachment* color_attachment = (WGPURenderPassColorAttachment*)(internal_data->descriptor.colorAttachments);
            color_attachment[color_idx].clearValue = (WGPUColor){pass->clear_color.r, pass->clear_color.g, pass->clear_color.b, pass->clear_color.a};
            color_attachment[color_idx++].view = attachment_views[i];
        }
    }

    if (internal_data->descriptor.depthStencilAttachment != NULL) {
        WGPURenderPassDepthStencilAttachment* depth_stencil_attachment = (WGPURenderPassDepthStencilAttachment*)(internal_data->descriptor.depthStencilAttachment);
        for (u32 i = 0; i < target->attachment_count; ++i) {
            if (target->attachments[i].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
                depth_stencil_attachment->view = attachment_views[i];
                depth_stencil_attachment->depthStoreOp = target->attachments[i].store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
                // depth attachment is only one anyway, so we can break.
                break;
            }
        }
    }

#ifdef YPLATFORM_WEB
    WGPUPassTimestampWrites ts_writes = {0};
#else
    WGPURenderPassTimestampWrites ts_writes = {0};
#endif
    if (context->timestamp_query_set && !context->timestamp_readback_pending && context->timestamp_pass_count < WEBGPU_TIMESTAMP_MAX_PASSES) {
        u32 slot = context->timestamp_pass_count++;
        context->timestamp_pass_scopes[slot] = context->active_timing_scope;
        ts_writes.querySet = context->timestamp_query_set;
        ts_writes.beginningOfPassWriteIndex = slot * 2u;
        ts_writes.endOfPassWriteIndex = slot * 2u + 1u;
        internal_data->descriptor.timestampWrites = &ts_writes;
    } else {
        internal_data->descriptor.timestampWrites = NULL;
    }
    internal_data->handle = wgpuCommandEncoderBeginRenderPass(context->encoder, &internal_data->descriptor);
    // Clear stack pointer immediately so the cached descriptor never retains a dangling address.
    internal_data->descriptor.timestampWrites = NULL;

    // A new pass starts with a full-target scissor; remember the size for clamping.
    context->current_renderpass = internal_data->handle;
    context->current_target_width = context->framebuffer_width;
    context->current_target_height = context->framebuffer_height;
    if (target->attachment_count > 0) {
        WEBGPU_IMAGE* first = (WEBGPU_IMAGE*)target->attachments[0].texture->internal_data;
        context->current_target_width = first->width;
        context->current_target_height = first->height;
    }
    webgpu_pass_state_reset(context);

    return true;
}

void webgpu_renderer_renderpass_continue(RENDERER_PLUGIN* plugin, RENDERPASS* open_pass, RENDERPASS* pass, RENDER_TARGET* target) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_RENDERPASS* open_data = (WEBGPU_RENDERPASS*)open_pass->internal_data;
    ((WEBGPU_RENDERPASS*)pass->internal_data)->handle = open_data->handle;
    open_data->handle = 0;
    webgpu_pass_state_reset(context);
}

b8 webgpu_renderer_renderpass_end(RENDERER_PLUGIN* plugin, RENDERPASS* pass) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_RENDERPASS* internal_data = (WEBGPU_RENDERPASS*)pass->internal_data;
    webgpu_pass_state_reset(context);
    context->current_renderpass = 0;
    wgpuRenderPassEncoderEnd(internal_data->handle);
    wgpuRenderPassEncoderRelease(internal_data->handle);
    internal_data->handle = 0;

    return true;
}

// The index of the texturex bind set.
// it will take the last bind group index.
//const u32 BIND_GROUP_SET_INDEX_TEXTURES = 2;

//START BINDINGS Of Local
const u32 BINDING_INDEX_OBJECT_MATRIX = 0;
//END BINDINGS Of Local

b8 webgpu_renderer_shader_create(RENDERER_PLUGIN* plugin, struct SHADER *shader, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char **stage_filenames, E_SHADER_STAGE *stages)
{
    shader->internal_data = yallocate_aligned(sizeof(WEBGPU_SHADER), 8, MEMORY_TAG_RENDERER);

    PRINT_DEBUG("webgpu_renderer_shader_create: Creating shader with %d stages.", stage_count);
    // Translate stages
    WGPUShaderStage webgpu_stages[WEBGPU_SHADER_MAX_STAGES];
    for (u8 i = 0; i < stage_count; ++i) {
        switch (stages[i]) {
            case SHADER_STAGE_FRAGMENT:
                webgpu_stages[i] = WGPUShaderStage_Fragment;
                break;
            case SHADER_STAGE_VERTEX:
                webgpu_stages[i] = WGPUShaderStage_Vertex;
                break;
            case SHADER_STAGE_COMPUTE:
                PRINT_WARNING("webgpu_renderer_shader_create: SHADER_STAGE_COMPUTE is set but not yet supported.");
                webgpu_stages[i] = WGPUShaderStage_Compute;
                break;
            default:
                PRINT_ERROR("Unsupported stage type: %d", stages[i]);
                break;
        }
    }

    // TODO: configurable max descriptor allocate count.

    u32 max_bind_allocate_count = 1024;

    // Take a copy of the pointer to the context
    WEBGPU_SHADER* internal_shader = (WEBGPU_SHADER*)shader->internal_data;
    internal_shader->renderpass = (WEBGPU_RENDERPASS*)pass->internal_data;

    // Build out the configuration.
    internal_shader->config.max_bind_group_count = max_bind_allocate_count;

    // Shader stages. Parse out the flags.
    yzero_memory(internal_shader->config.stages, sizeof(WEBGPU_SHADER_STAGE_CONFIG) * WEBGPU_SHADER_MAX_STAGES);
    internal_shader->config.stage_count = 0;
    // Iterate provided stages.
    for (u32 i = 0; i < stage_count; i++) {
        // Make sure there is room enough to add the stage.
        if (internal_shader->config.stage_count + 1 > WEBGPU_SHADER_MAX_STAGES) {
            PRINT_ERROR("WebGPU Shaders may have a maximum of %d stages", WEBGPU_SHADER_MAX_STAGES);
            return false;
        }

        // Make sure the stage is a supported one.
        WGPUShaderStage stage_flag;
        switch (stages[i]) {
            case SHADER_STAGE_VERTEX:
                stage_flag = WGPUShaderStage_Vertex;
                break;
            case SHADER_STAGE_FRAGMENT:
                stage_flag = WGPUShaderStage_Fragment;
                break;
            default:
                // Go to the next type.
                PRINT_ERROR("webgpu_shader_create: Unsupported shader stage flagged: %d. Stage ignored.", stages[i]);
                continue;
        }

        // Set the stage and bump the counter.
        internal_shader->config.stages[internal_shader->config.stage_count].stage = stage_flag;
        string_ncopy(internal_shader->config.stages[internal_shader->config.stage_count].file_name, stage_filenames[i], 255);
        internal_shader->config.stage_count++;
    }

    // Get the uniform counts.
    internal_shader->global_uniform_count = 0;
    internal_shader->global_uniform_sampler_count = 0;
    internal_shader->instance_uniform_count = 0;
    internal_shader->instance_uniform_sampler_count = 0;
    internal_shader->local_uniform_count = 0;
    u32 total_count = darray_length(config->uniforms);
    for (u32 i = 0; i < total_count; ++i) {
        switch (config->uniforms[i].scope) {
            case SHADER_SCOPE_GLOBAL:
                if (shader_uniform_type_is_sampler(config->uniforms[i].type)) {
                    internal_shader->global_uniform_sampler_count++;
                } else {
                    internal_shader->global_uniform_count++;
                }
                break;
            case SHADER_SCOPE_INSTANCE:
                if (shader_uniform_type_is_sampler(config->uniforms[i].type)) {
                    internal_shader->instance_uniform_sampler_count++;
                } else {
                    internal_shader->instance_uniform_count++;
                }
                break;
            case SHADER_SCOPE_LOCAL:
            #ifdef YWEBGPU_USE_PUSH_CONSTANTS
                internal_shader->local_uniform_count++;
            #else
                internal_shader->instance_uniform_count++;
            #endif
                break;
        }
    }



    if (internal_shader->global_uniform_count > 0) {
        // Global descriptor set config.
        WGPUBindGroupLayoutDescriptor global_bind_group_layout_desc = {0};
        global_bind_group_layout_desc.nextInChain = NULL;
        global_bind_group_layout_desc.label = (WGPUStringView){"Global object shader bind group descriptor", sizeof("Global object shader bind group descriptor") - 1};
        global_bind_group_layout_desc.entryCount = 0;
        // Define binding layout
        WGPUBindGroupLayoutEntry* binding_layout = &internal_shader->config.global_bind_group_entries[0];
        // The binding index as used in the @binding attribute in the shader
        webgpu_bind_layout_set_default(binding_layout);
        // Global UBO binding is first, if present.
        u8 binding_index = global_bind_group_layout_desc.entryCount;
        binding_layout->nextInChain = NULL;
        binding_layout->binding = binding_index;
        binding_layout->buffer.type = WGPUBufferBindingType_Uniform;
        binding_layout->buffer.minBindingSize = 0;
        binding_layout->buffer.hasDynamicOffset = true;
        binding_layout->visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;

        global_bind_group_layout_desc.entries = internal_shader->config.global_bind_group_entries;
        global_bind_group_layout_desc.entryCount += 1;
        if (config->light_grid) {
            WGPUBindGroupLayoutEntry* lights = &internal_shader->config.global_bind_group_entries[1];
            webgpu_bind_layout_set_default(lights);
            lights->binding = 1;
            lights->buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
            lights->visibility = WGPUShaderStage_Fragment;
            global_bind_group_layout_desc.entryCount += 1;
        }
        // Increment the set counter.
        internal_shader->config.bind_group_layout_desc[BIND_GROUP_SET_INDEX_GLOBAL] = global_bind_group_layout_desc;
        internal_shader->config.bind_group_count++;
    }

    // If using instance uniforms, add a UBO descriptor set.
    if (internal_shader->instance_uniform_count > 0) {
        // If using instances, add a second descriptor set.
        WGPUBindGroupLayoutDescriptor instance_bind_group_layout_desc = {0};
        instance_bind_group_layout_desc.nextInChain = NULL;
        instance_bind_group_layout_desc.label = (WGPUStringView){"Instance object shader bind group descriptor", sizeof("Instance object shader bind group descriptor") - 1};
        instance_bind_group_layout_desc.entryCount = 0;
        instance_bind_group_layout_desc.entries = NULL;
        // Add a UBO to it, as instances should always have one available.
        // NOTE: Might be a good idea to only add this if it is going to be used...

        u8 binding_index = instance_bind_group_layout_desc.entryCount;
        webgpu_bind_layout_set_default(&internal_shader->config.instance_bind_group_entries[binding_index]);
        internal_shader->config.instance_bind_group_entries[binding_index].nextInChain = NULL;
        internal_shader->config.instance_bind_group_entries[binding_index].binding = binding_index;
        internal_shader->config.instance_bind_group_entries[binding_index].buffer.type = WGPUBufferBindingType_Uniform;
        internal_shader->config.instance_bind_group_entries[binding_index].buffer.minBindingSize = 0;
        internal_shader->config.instance_bind_group_entries[binding_index].buffer.hasDynamicOffset = true;
        internal_shader->config.instance_bind_group_entries[binding_index].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;

        instance_bind_group_layout_desc.entries = internal_shader->config.instance_bind_group_entries;
        instance_bind_group_layout_desc.entryCount += 1;

        internal_shader->config.bind_group_layout_desc[BIND_GROUP_SET_INDEX_INSTANCE] = instance_bind_group_layout_desc;
        internal_shader->config.bind_group_count++;
    }

    // Add a binding for Samplers if used.
    if (internal_shader->global_uniform_sampler_count > 0 || internal_shader->instance_uniform_sampler_count > 0) {
        WGPUBindGroupLayoutDescriptor textures_bind_group_layout_desc = {0};
        textures_bind_group_layout_desc.nextInChain = NULL;
        textures_bind_group_layout_desc.label = (WGPUStringView){"Textures object shader bind group descriptor", sizeof("Textures object shader bind group descriptor") - 1};

        textures_bind_group_layout_desc.entries = internal_shader->config.textures_bind_group_entries;
        textures_bind_group_layout_desc.entryCount = 0;

        internal_shader->config.bind_group_count++;
        internal_shader->config.bind_group_layout_desc[internal_shader->config.bind_group_count-1] = textures_bind_group_layout_desc;
    }
    // Invalidate all instance states.
    // TODO: dynamic
    for (u32 i = 0; i < 1024; ++i) {
        internal_shader->instance_states[i].id = INVALID_ID;
    }

    // Keep a copy of the cull mode.
    internal_shader->config.cull_mode = config->cull_mode;
    internal_shader->is_async = config->is_async;
    string_ncopy(internal_shader->config.defines, config->defines, sizeof(internal_shader->config.defines));

    return true;
}

void webgpu_renderer_shader_destroy(RENDERER_PLUGIN* plugin, struct SHADER *s)
{
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (s && s->internal_data) {
        WEBGPU_SHADER* shader = s->internal_data;
        if (!shader) {
            PRINT_ERROR("webgpu_renderer_shader_destroy requires a valid pointer to a shader.");
            return;
        }

        //START Unregister shader from context.
        for (u32 i = 0; i < context->registered_shader_count; ++i) {
            if (context->registered_shaders[i] == shader) {
                context->registered_shaders[i] = context->registered_shaders[context->registered_shader_count - 1];
                context->registered_shaders[context->registered_shader_count - 1] = 0;
                context->registered_shader_count--;
                break;
            }
        }
        //END Unregister shader from context.

        //START Release instance bind groups and texture map arrays.
        for (u32 i = 0; i < WEBGPU_MAX_MATERIAL_COUNT; ++i) {
            WEBGPU_SHADER_INSTANCE_STATE* instance_state = &shader->instance_states[i];
            if (instance_state->instance_bind_state.textures_bind_group) {
                wgpuBindGroupRelease(instance_state->instance_bind_state.textures_bind_group);
                instance_state->instance_bind_state.textures_bind_group = 0;
            }
            if (instance_state->instance_texture_maps) {
                yfree(instance_state->instance_texture_maps);
                instance_state->instance_texture_maps = 0;
            }
        }
        //END Release instance bind groups and texture map arrays.

        // Uniform rings and CPU shadows.
        webgpu_shader_global_ring_destroy(plugin, shader);
        webgpu_shader_instance_ring_destroy(plugin, shader);
        if (shader->cpu_global_shadow) {
            yfree(shader->cpu_global_shadow);
            shader->cpu_global_shadow = 0;
        }
        if (shader->cpu_instance_shadow) {
            yfree(shader->cpu_instance_shadow);
            shader->cpu_instance_shadow = 0;
        }

        // bind groups layouts.
        for (u32 i = 0; i < shader->config.bind_group_count; ++i) {
            if (shader->bind_group_layouts[i]) {
                wgpuBindGroupLayoutRelease(shader->bind_group_layouts[i]);
                shader->bind_group_layouts[i] = 0;
            }
        }

        // Pipelines
        webgpu_pipeline_destroy(context, &shader->pipeline);
        for (u32 i = 0; i < SHADER_VARIANT_COUNT; ++i) {
            webgpu_pipeline_destroy(context, &shader->variants[i]);
            if (shader->requests[i]) shader->requests[i]->shader = 0;
        }

        // Shader modules
        for (u32 i = 0; i < shader->config.stage_count; ++i) {
            if (shader->shader_module[i]) wgpuShaderModuleRelease(shader->shader_module[i]);
        }

        // Destroy the configuration.
        yzero_memory(&shader->config, sizeof(WEBGPU_SHADER_CONFIG));

        // Free the internal data memory.
        yfree(s->internal_data);
        s->internal_data = 0;
    }

}

#ifdef YPLATFORM_WEB
static void on_compilation_info(WGPUCompilationInfoRequestStatus status, const WGPUCompilationInfo* info, void* source_name, void* unused) {
    (void)status;
    (void)unused;
    for (u64 i = 0; info && i < info->messageCount; ++i) {
        const WGPUCompilationMessage* message = &info->messages[i];
        if (message->type != WGPUCompilationMessageType_Error) continue;
        char text[1024];
        snprintf(text, sizeof(text), ":%u:%u error: %.*s", (u32)message->lineNum, (u32)message->linePos, WGPU_SV_ARGS(message->message));
        shader_source_error_print(source_name, text);
    }
    yfree(source_name);
}

static void on_module_error(WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView message, void* unused_1, void* unused_2) {
    // on_compilation_info() has the same with lines.
    (void)status;
    (void)type;
    (void)message;
    (void)unused_1;
    (void)unused_2;
}

static void on_pipeline_created(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline handle, WGPUStringView message, void* user, void* unused) {
    (void)unused;
    WEBGPU_PIPELINE_REQUEST* request = user;
    WEBGPU_SHADER* shader = request->shader;
    if (!shader) {
        if (handle) wgpuRenderPipelineRelease(handle);
        yfree(request);
        return;
    }
    shader->requests[request->variant] = 0;
    WEBGPU_PIPELINE* pipeline = request->variant ? &shader->variants[request->variant] : &shader->pipeline;
    if (status == WGPUCreatePipelineAsyncStatus_Success && handle) {
        pipeline->handle = handle;
    } else {
        if (handle) wgpuRenderPipelineRelease(handle);
        shader->variant_failed[request->variant] = true;
        PRINT_ERROR("A pipeline for '%s' could not be made: %.*s", request->source_name, WGPU_SV_ARGS(message));
    }
    yfree(request);
}
#else
typedef struct WEBGPU_SCOPE_RESULT {
    const char* source_name;
    b8 failed;
} WEBGPU_SCOPE_RESULT;

// Before wgpuDevicePopErrorScope() returns.
static void on_scope_popped(WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView message, void* user, void* unused) {
    (void)unused;
    WEBGPU_SCOPE_RESULT* result = user;
    if (status != WGPUPopErrorScopeStatus_Success || type == WGPUErrorType_NoError) return;
    result->failed = true;
    char* text = yallocate(message.length + 1, MEMORY_TAG_STRING);
    ycopy_memory(text, message.data, message.length);
    text[message.length] = 0;
    shader_source_error_print(result->source_name, text);
    yfree(text);
}
#endif

// variant: E_SHADER_VARIANT bits. The modules are the caller's to release.
// request: 0, or for the web to not wait. Then on_pipeline_created() gets the pipeline.
static b8 pipeline_create_unchecked(
    WEBGPU_CONTEXT* context, struct SHADER* shader, u32 variant, WGPUShaderModule out_modules[WEBGPU_SHADER_MAX_STAGES], WEBGPU_PIPELINE* out_pipeline,
    WEBGPU_PIPELINE_REQUEST* request) {
    WEBGPU_SHADER* shader_internal_data = (WEBGPU_SHADER*)shader->internal_data;
    char defined_names[128];
    snprintf(defined_names, sizeof(defined_names), "WEBGPU%s%s %s", (variant & SHADER_VARIANT_CUTOUT) ? " CUTOUT" : "",
             (variant & SHADER_VARIANT_DOUBLE_SIDED) ? " DOUBLE_SIDED" : "", shader_internal_data->config.defines);

    // Create a module for each stage.
    yzero_memory(out_modules, sizeof(WGPUShaderModule) * WEBGPU_SHADER_MAX_STAGES);
    for (u32 i = 0; i < shader_internal_data->config.stage_count; ++i) {
        if (i > 0 && strings_equal(shader_internal_data->config.stages[i].file_name, shader_internal_data->config.stages[0].file_name)) {
            wgpuShaderModuleAddRef(out_modules[0]);
            out_modules[i] = out_modules[0];
            continue;
        }
        if (!webgpu_create_shader_module(context, &out_modules[i], shader_internal_data->config.stages[i].file_name, defined_names)) {
            PRINT_ERROR("Unable to create %s shader module for '%s'. Shader will be destroyed.", shader_internal_data->config.stages[i].file_name, shader->name);
            return false;
        }
    }

    WGPUVertexBufferLayout vertex_buffer_layout = {0};
    vertex_buffer_layout.attributeCount = darray_length(shader->attributes);
    vertex_buffer_layout.attributes = shader_internal_data->config.attributes;
    vertex_buffer_layout.arrayStride = shader->attribute_stride;
    vertex_buffer_layout.stepMode = WGPUVertexStepMode_Vertex;

    WGPUVertexState vertex_stage_desc = {0};
    WGPUFragmentState fragment_stage_desc = {0};
    for (u32 i = 0; i < shader_internal_data->config.stage_count; ++i) {
        WGPUShaderStage stage = shader_internal_data->config.stages[i].stage;
        switch (stage)
        {
        case WGPUShaderStage_Vertex:
            vertex_stage_desc.module = out_modules[i];
            break;
        case WGPUShaderStage_Fragment:
            fragment_stage_desc.module = out_modules[i];
            break;

        default:
            PRINT_ERROR("webgpu_renderer_shader_init stage not supported");
            break;
        }

    }
    if (!vertex_stage_desc.module){
        PRINT_ERROR("webgpu_renderer_shader_init cannot init without vertex stage in graphics pipeline");
        return false;
    }

    //START Vertex stage setup
    vertex_stage_desc.bufferCount = 1;
    vertex_stage_desc.buffers = &vertex_buffer_layout;
    vertex_stage_desc.entryPoint = (WGPUStringView){ "vs_main", 7 };
    vertex_stage_desc.constantCount = 0;
    vertex_stage_desc.constants = 0;
    //END Vertex stage setup

    //START Fragment stage setup
    b8 has_fragment_stage = fragment_stage_desc.module != 0;
    WGPUBlendState blend_state = {0};
    WGPUColorTargetState color_target = {0};
    if (has_fragment_stage) {
        fragment_stage_desc.entryPoint = (WGPUStringView){ "fs_main", 7 };
        fragment_stage_desc.constantCount = 0;
        fragment_stage_desc.constants = 0;
        // Configure color blending equation
        blend_state.color.srcFactor = WGPUBlendFactor_SrcAlpha;
        blend_state.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend_state.color.operation = WGPUBlendOperation_Add;
        // Configure alpha blending equation
        // So that what is drawn into a transparent picture keeps its opacity, for drawing that somewhere else.
        blend_state.alpha.srcFactor = WGPUBlendFactor_One;
        blend_state.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
        blend_state.alpha.operation = WGPUBlendOperation_Add;
        color_target.format = shader_internal_data->renderpass->color_format;
        color_target.blend = &blend_state;
        color_target.writeMask = WGPUColorWriteMask_All; // We could write to only some of the color channels.

        // One target, or none in a pass that only has depth.
        fragment_stage_desc.targetCount = color_target.format != WGPUTextureFormat_Undefined ? 1 : 0;
        fragment_stage_desc.targets = &color_target;
    }
    //END Fragment stage setup

    WEBGPU_PIPELINE_CONFIG pipeline_config = {0};
    pipeline_config.bind_group_layout_count = shader_internal_data->config.bind_group_count;
    pipeline_config.bind_group_layouts = shader_internal_data->bind_group_layouts;
    pipeline_config.vertex_stage = &vertex_stage_desc;
    pipeline_config.fragment_stage = has_fragment_stage ? &fragment_stage_desc : NULL;
    pipeline_config.cull_mode = (variant & SHADER_VARIANT_DOUBLE_SIDED) ? FACE_CULL_MODE_NONE : shader_internal_data->config.cull_mode;
    pipeline_config.is_wireframe = false;
    pipeline_config.shader_flags = shader->flags;
    pipeline_config.pass_has_depth = shader_internal_data->renderpass->descriptor.depthStencilAttachment != NULL;
    pipeline_config.push_constant_range_count = shader->push_constant_range_count;
    pipeline_config.push_constant_ranges = shader->push_constant_ranges;

#ifdef YPLATFORM_WEB
    const WGPUCreateRenderPipelineAsyncCallbackInfo callback = {.mode = WGPUCallbackMode_AllowProcessEvents, .callback = on_pipeline_created, .userdata1 = request};
    if (request) {
        pipeline_config.async_callback = &callback;
        return webgpu_pipeline_create(context, &pipeline_config, out_pipeline);
    }
#endif
    return webgpu_pipeline_create(context, &pipeline_config, out_pipeline) && out_pipeline->handle;
}

// Waits for it. With an error in the shader, the browser only says so later.
static b8 shader_pipeline_create(WEBGPU_CONTEXT* context, struct SHADER* shader, u32 variant, WGPUShaderModule out_modules[WEBGPU_SHADER_MAX_STAGES], WEBGPU_PIPELINE* out_pipeline) {
#ifdef YPLATFORM_WEB
    return pipeline_create_unchecked(context, shader, variant, out_modules, out_pipeline, 0);
#else
    WEBGPU_SCOPE_RESULT result = {((WEBGPU_SHADER*)shader->internal_data)->config.stages[0].file_name, false};
    wgpuDevicePushErrorScope(context->device, WGPUErrorFilter_Validation);
    const b8 created = pipeline_create_unchecked(context, shader, variant, out_modules, out_pipeline, 0);
    wgpuDevicePopErrorScope(context->device, (WGPUPopErrorScopeCallbackInfo){.mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_scope_popped, .userdata1 = &result});
    if (result.failed) webgpu_pipeline_destroy(context, out_pipeline);
    return created && !result.failed;
#endif
}

// Starts making a variant that isn't there yet.
static void variant_create(WEBGPU_CONTEXT* context, struct SHADER* shader, u32 variant) {
    WEBGPU_SHADER* internal = shader->internal_data;
    WEBGPU_PIPELINE* pipeline = variant ? &internal->variants[variant] : &internal->pipeline;
    WGPUShaderModule modules[WEBGPU_SHADER_MAX_STAGES] = {0};
    b8 created = false;
#ifdef YPLATFORM_WEB
    // The engine's own shaders are needed at once, but not their variants.
    if (internal->is_async || variant != 0) {
        WEBGPU_PIPELINE_REQUEST* request = yallocate_aligned(sizeof(WEBGPU_PIPELINE_REQUEST), 8, MEMORY_TAG_RENDERER);
        request->shader = internal;
        request->variant = variant;
        string_ncopy(request->source_name, internal->config.stages[0].file_name, sizeof(request->source_name));
        wgpuDevicePushErrorScope(context->device, WGPUErrorFilter_Validation);
        created = pipeline_create_unchecked(context, shader, variant, modules, pipeline, request);
        wgpuDevicePopErrorScope(context->device, (WGPUPopErrorScopeCallbackInfo){.mode = WGPUCallbackMode_AllowProcessEvents, .callback = on_module_error});
        if (modules[0]) {
            wgpuShaderModuleGetCompilationInfo(modules[0], (WGPUCompilationInfoCallbackInfo){
                .mode = WGPUCallbackMode_AllowProcessEvents, .callback = on_compilation_info, .userdata1 = string_duplicate(request->source_name)});
        }
        if (created) {
            internal->requests[variant] = request;
        } else {
            yfree(request);
        }
    } else
#endif
    {
        created = shader_pipeline_create(context, shader, variant, modules, pipeline);
    }
    for (u32 i = 0; i < WEBGPU_SHADER_MAX_STAGES; ++i) {
        if (modules[i]) wgpuShaderModuleRelease(modules[i]);
    }
    internal->variant_failed[variant] = !created;
    if (!created) PRINT_ERROR("Variant %u of shader '%s' could not be made.", variant, shader->name);
}

E_RHI_SHADER_STATUS webgpu_renderer_shader_variant_prepare(RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant) {
    WEBGPU_SHADER* internal = shader->internal_data;
    const WEBGPU_PIPELINE* pipeline = variant ? &internal->variants[variant] : &internal->pipeline;
    if (!pipeline->handle && !internal->variant_failed[variant] && !internal->requests[variant]) {
        variant_create((WEBGPU_CONTEXT*)plugin->internal_context, shader, variant);
    }
    if (pipeline->handle) return RHI_SHADER_READY;
    return internal->variant_failed[variant] ? RHI_SHADER_FAILED : RHI_SHADER_PENDING;
}

b8 webgpu_renderer_shader_init(RENDERER_PLUGIN* plugin, struct SHADER *shader)
{
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;

    WEBGPU_SHADER* shader_internal_data = (WEBGPU_SHADER*)shader->internal_data;

    // Static lookup table for our types->WebGPU ones.
    static WGPUVertexFormat* types = 0;
    static WGPUVertexFormat t[11];
    if (!types) {
        t[SHADER_ATTRIB_TYPE_FLOAT32] = WGPUVertexFormat_Float32;
        t[SHADER_ATTRIB_TYPE_FLOAT32_2] = WGPUVertexFormat_Float32x2;
        t[SHADER_ATTRIB_TYPE_FLOAT32_3] = WGPUVertexFormat_Float32x3;
        t[SHADER_ATTRIB_TYPE_FLOAT32_4] = WGPUVertexFormat_Float32x4;
        t[SHADER_ATTRIB_TYPE_INT8] = WGPUVertexFormat_Sint8;
        t[SHADER_ATTRIB_TYPE_UINT8] = WGPUVertexFormat_Uint8;
        t[SHADER_ATTRIB_TYPE_INT16] = WGPUVertexFormat_Sint16;
        t[SHADER_ATTRIB_TYPE_UINT16] = WGPUVertexFormat_Uint16;
        t[SHADER_ATTRIB_TYPE_INT32] = WGPUVertexFormat_Sint32;
        t[SHADER_ATTRIB_TYPE_UINT32] = WGPUVertexFormat_Uint32;
        types = t;
    }

    // Process attributes
    u32 attribute_count = darray_length(shader->attributes);
    u32 offset = 0;
    for (u32 i = 0; i < attribute_count; ++i) {
        // Setup the new attribute.
        WGPUVertexAttribute attribute = {0};
        attribute.shaderLocation = i;
        attribute.offset = offset;
        attribute.format = types[shader->attributes[i].type];

        // Push into the config's attribute collection and add to the stride.
        shader_internal_data->config.attributes[i] = attribute;

        offset += shader->attributes[i].size;
    }

    // Process uniforms.
    u32 uniform_count = darray_length(shader->uniforms);
    u32 sampler_position = 0;
    shader_internal_data->total_sampler_count = 0;
    for (u32 i = 0; i < uniform_count; ++i) {
        // For samplers, the descriptor bindings need to be updated. Other types of uniforms don't need anything to be done here.
        if (shader_uniform_type_is_sampler(shader->uniforms[i].type)) {
            const u32 set_index = shader_internal_data->config.bind_group_count - 1;
            WGPUBindGroupLayoutDescriptor* bind_config = &shader_internal_data->config.bind_group_layout_desc[set_index];
            u32 slot = sampler_position / 2;
            shader_internal_data->sampler_is_global[slot] = (shader->uniforms[i].scope == SHADER_SCOPE_GLOBAL);
            shader_internal_data->sampler_scope_index[slot] = (u8)shader->uniforms[i].location;
            shader_internal_data->total_sampler_count = (u8)(slot + 1);

            bind_config->entryCount += 2;
            b8 is_depth = shader_uniform_type_is_depth_sampler(shader->uniforms[i].type);

            webgpu_bind_layout_set_default(&shader_internal_data->config.textures_bind_group_entries[sampler_position]);
            shader_internal_data->config.textures_bind_group_entries[sampler_position].nextInChain = NULL;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].binding = sampler_position;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].sampler.type = is_depth
                ? WGPUSamplerBindingType_NonFiltering
                : WGPUSamplerBindingType_Filtering;

            sampler_position++;

            webgpu_bind_layout_set_default(&shader_internal_data->config.textures_bind_group_entries[sampler_position]);
            shader_internal_data->config.textures_bind_group_entries[sampler_position].nextInChain = NULL;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].binding = sampler_position;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].texture.sampleType = is_depth
                ? WGPUTextureSampleType_Depth
                : WGPUTextureSampleType_Float;
            shader_internal_data->config.textures_bind_group_entries[sampler_position].texture.viewDimension =
                shader->uniforms[i].type == SHADER_UNIFORM_TYPE_CUBE_SAMPLER          ? WGPUTextureViewDimension_Cube
                : shader->uniforms[i].type == SHADER_UNIFORM_TYPE_DEPTH_ARRAY_SAMPLER ? WGPUTextureViewDimension_2DArray
                                                                                      : WGPUTextureViewDimension_2D;

            sampler_position++;
        }
    }

    // Create descriptor set layouts.
    yzero_memory(shader_internal_data->bind_group_layouts, sizeof(WGPUBindGroupLayout) * WEBGPU_SHADER_BIND_GROUPS);
    for (u32 i = 0; i < shader_internal_data->config.bind_group_count; ++i) {
        shader_internal_data->bind_group_layouts[i] = wgpuDeviceCreateBindGroupLayout(context->device, &shader_internal_data->config.bind_group_layout_desc[i]);
        if (!shader_internal_data->bind_group_layouts[i]) {
            PRINT_ERROR("webgpu_shader_init failed creating bind_group_layout");
            return false;
        }
    }

    if (!shader_internal_data->is_async && !shader_pipeline_create(context, shader, 0, shader_internal_data->shader_module, &shader_internal_data->pipeline)) {
        PRINT_ERROR("Failed to load graphics pipeline for object shader.");
        return false;
    }

    // Grab the UBO alignment requirement from the device.
    shader->required_ubo_alignment = context->device_supported_limits.minUniformBufferOffsetAlignment;

    // Make sure the UBO is aligned according to device requirements.
    shader->global_ubo_stride = get_aligned(shader->global_ubo_size, shader->required_ubo_alignment);
    shader->ubo_stride = get_aligned(shader->ubo_size, shader->required_ubo_alignment);
    shader->global_ubo_offset = 0;

    shader_internal_data->frontend_shader = shader;

    //START Create CPU shadow buffers and dynamic uniform rings.
    if (shader_internal_data->global_uniform_count > 0 && shader->global_ubo_stride > 0) {
        shader_internal_data->cpu_global_shadow = yallocate_aligned(shader->global_ubo_stride, 16, MEMORY_TAG_RENDERER);
        yzero_memory(shader_internal_data->cpu_global_shadow, shader->global_ubo_stride);
        if (!webgpu_shader_global_ring_create(plugin, shader_internal_data, WEBGPU_INITIAL_GLOBAL_RING_CAPACITY)) {
            return false;
        }
    }

    if (shader_internal_data->instance_uniform_count > 0 && shader->ubo_stride > 0) {
        u64 shadow_size = (u64)WEBGPU_MAX_MATERIAL_COUNT * shader->ubo_stride;
        shader_internal_data->cpu_instance_shadow = yallocate_aligned(shadow_size, 16, MEMORY_TAG_RENDERER);
        yzero_memory(shader_internal_data->cpu_instance_shadow, shadow_size);
        if (!webgpu_shader_instance_ring_create(plugin, shader_internal_data, WEBGPU_INITIAL_INSTANCE_RING_CAPACITY)) {
            return false;
        }
    }

    if (context->registered_shader_count < WEBGPU_MAX_SHADERS) {
        context->registered_shaders[context->registered_shader_count++] = shader_internal_data;
    } else {
        PRINT_ERROR("WebGPU shader registration limit (%u) exceeded; uniforms for '%s' will not be uploaded.", WEBGPU_MAX_SHADERS, shader->name);
        return false;
    }
    //END Create CPU shadow buffers and dynamic uniform rings.

    return true;
}

b8 webgpu_renderer_shader_use(RENDERER_PLUGIN* plugin, struct SHADER *shader)
{
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    context->current_shader = shader;
    WEBGPU_SHADER* internal_shader = shader->internal_data;
    // An async shader may only have other variants, and shader_variant_use() is called for the one that is needed.
    if (!internal_shader->pipeline.handle) {
        internal_shader->instance_draw_dirty = true;
    } else if (context->bound_pipeline != internal_shader->pipeline.handle) {
        wgpuRenderPassEncoderSetPipeline(context->current_renderpass, internal_shader->pipeline.handle);
        context->bound_pipeline = internal_shader->pipeline.handle;
        internal_shader->instance_draw_dirty = true;
    }
    return true;
}

b8 webgpu_renderer_shader_variant_use(RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant)
{
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_SHADER* internal = shader->internal_data;
    WEBGPU_PIPELINE* pipeline = variant ? &internal->variants[variant] : &internal->pipeline;
    if (!pipeline->handle && webgpu_renderer_shader_variant_prepare(plugin, shader, variant) != RHI_SHADER_READY) {
        return false;
    }
    // The layouts of all variants are the same, so bind groups stay bound.
    if (context->bound_pipeline != pipeline->handle) {
        wgpuRenderPassEncoderSetPipeline(context->current_renderpass, pipeline->handle);
        context->bound_pipeline = pipeline->handle;
    }
    return true;
}

b8 webgpu_renderer_shader_bind_globals(RENDERER_PLUGIN* plugin, struct SHADER *s)
{
    if (!s) {
        return false;
    }

    s->bound_ubo_offset = 0;
    return true;
}

b8 webgpu_renderer_shader_bind_instance(RENDERER_PLUGIN* plugin, struct SHADER *s, u32 instance_id)
{
    if (!s) {
        PRINT_ERROR("webgpu_shader_bind_instance requires a valid pointer to a shader.");
        return false;
    }
    WEBGPU_SHADER* internal = s->internal_data;

    s->bound_instance_id = instance_id;
    s->bound_ubo_offset = (u32)((u64)instance_id * s->ubo_stride);
    internal->instance_draw_dirty = true;
    return true;
}

b8 webgpu_renderer_shader_apply_globals(RENDERER_PLUGIN* plugin, struct SHADER *s)
{
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_SHADER* internal = s->internal_data;

    // Global samplers are bound in group 2 alongside instance textures in WebGPU.
    if (internal->global_uniform_count > 0 && internal->global_bind_group && internal->cpu_global_shadow && internal->cpu_global_ring) {
        u32 slot = internal->global_ring_cursor;
        // Shaders that take turns in a pass apply the same values again and again.
        const b8 is_same = slot > 0 && memcmp(internal->cpu_global_ring + (u64)(slot - 1) * s->global_ubo_stride, internal->cpu_global_shadow, s->global_ubo_stride) == 0;
        if (is_same) {
            slot--;
        } else if (slot >= internal->global_ring_capacity) {
            if (!internal->global_ring_needs_grow) {
                PRINT_WARNING("WebGPU global uniform ring exhausted (%u slots) for shader '%s'; growing next frame.", internal->global_ring_capacity, s->name);
            }
            internal->global_ring_needs_grow = true;
            slot = internal->global_ring_capacity - 1;
        } else {
            internal->global_ring_cursor++;
        }

        u64 dst_offset = (u64)slot * s->global_ubo_stride;
        ycopy_memory(internal->cpu_global_ring + dst_offset, internal->cpu_global_shadow, s->global_ubo_stride);

        u32 dynamic_offset = (u32)dst_offset;
        webgpu_pass_set_bind_group(context, context->current_renderpass, BIND_GROUP_SET_INDEX_GLOBAL, internal->global_bind_group, true, dynamic_offset);
    }

    return true;
}

b8 webgpu_renderer_shader_apply_instance(RENDERER_PLUGIN* plugin, struct SHADER *s, b8 needs_update)
{
    (void)needs_update;
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_SHADER* internal = s->internal_data;
    if (internal->instance_uniform_count < 1 && internal->instance_uniform_sampler_count < 1) {
        PRINT_ERROR("This shader does not use instances.");
        return false;
    }

    // Obtain instance data.
    WEBGPU_SHADER_INSTANCE_STATE* object_state = &internal->instance_states[s->bound_instance_id];

    // Defer group 1 dynamic-offset binding until draw so local uniforms (model) set after apply_instance are included.
    if (internal->instance_uniform_count > 0) {
        internal->instance_draw_dirty = true;
    }

    if (internal->global_uniform_sampler_count > 0 || internal->instance_uniform_sampler_count > 0) {
        const u32 BIND_GROUP_SET_INDEX_TEXTURES = internal->config.bind_group_count - 1;
        u32 textures_total_bind_count = internal->config.bind_group_layout_desc[BIND_GROUP_SET_INDEX_TEXTURES].entryCount;

        //START Check whether the textures bind group must be built or rebuilt.
        b8 rebuild_textures = (object_state->instance_bind_state.textures_bind_group == 0);
        WGPUBindGroupEntry binding[WEBGPU_SHADER_MAX_INSTANCE_TEXTURES];
        yzero_memory(binding, sizeof(binding));
        u32 resolved_ids[WEBGPU_SHADER_MAX_BINDINGS];
        u8 resolved_gens[WEBGPU_SHADER_MAX_BINDINGS];
        u32 texture_count = 0;

        if (textures_total_bind_count > 1) {
            u32 sampler_count = 0;
            for (u32 i = 0; i < textures_total_bind_count; ++i) {
                if (internal->config.bind_group_layout_desc[BIND_GROUP_SET_INDEX_TEXTURES].entries[i].sampler.type != WGPUSamplerBindingType_BindingNotUsed) {
                    sampler_count++;
                }
            }

            texture_count = sampler_count;
            for (u32 i = 0; i < (sampler_count * 2); i += 2) {
                u32 texture_index = i / 2;
                TEXTURE_MAP* map = internal->sampler_is_global[texture_index]
                    ? s->global_texture_maps[internal->sampler_scope_index[texture_index]]
                    : object_state->instance_texture_maps[internal->sampler_scope_index[texture_index]];
                if (!map || !map->internal_data) {
                    PRINT_ERROR("webgpu_renderer_shader_apply_instance: texture map %u (or its sampler) is NULL for shader '%s'.", texture_index, s->name);
                    return false;
                }
                TEXTURE* t = map->texture;

                // Ensure the texture is valid.
                if (t->generation == INVALID_ID) {
                    t = texture_system_get_default_for_use(map->use);
                }

                if (!t || !t->internal_data) {
                    PRINT_ERROR("webgpu_renderer_shader_apply_instance: texture %u (or its internal data) is NULL for shader '%s'.", texture_index, s->name);
                    return false;
                }

                u32 tex_id = t->id;
                u8 tex_gen = (u8)t->generation;
                resolved_ids[texture_index] = tex_id;
                resolved_gens[texture_index] = tex_gen;

                WEBGPU_BIND_GROUP_STATE* tex_state = &object_state->instance_bind_state.bind_group_states[texture_index];
                if (tex_state->ids != tex_id || tex_state->generations != tex_gen) {
                    rebuild_textures = true;
                }

                WGPUSampler sampler = webgpu_sampler_get(context, (RHI_SAMPLER){(u32)(uintptr_t)map->internal_data});
                if (!sampler) {
                    PRINT_ERROR("webgpu_renderer_shader_apply_instance: sampler handle %u is invalid for shader '%s'.", (u32)(uintptr_t)map->internal_data, s->name);
                    return false;
                }
                WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)t->internal_data;
                binding[i].binding = i;
                binding[i].sampler = sampler;
                binding[i].textureView = NULL;
                binding[i].buffer = NULL;
                binding[i].nextInChain = NULL;
                binding[i + 1].binding = i + 1;
                binding[i + 1].textureView = image->view;
                binding[i + 1].sampler = NULL;
                binding[i + 1].buffer = NULL;
                binding[i + 1].nextInChain = NULL;
            }
        }

        if (rebuild_textures) {
            if (object_state->instance_bind_state.textures_bind_group) {
                wgpuBindGroupRelease(object_state->instance_bind_state.textures_bind_group);
                object_state->instance_bind_state.textures_bind_group = 0;
            }

            WGPUBindGroupDescriptor instance_textures_bind_group_desc = {0};
            instance_textures_bind_group_desc.nextInChain = NULL;
            instance_textures_bind_group_desc.label = (WGPUStringView){"instance textures bind group", sizeof("instance textures bind group") - 1};
            instance_textures_bind_group_desc.layout = internal->bind_group_layouts[BIND_GROUP_SET_INDEX_TEXTURES];
            instance_textures_bind_group_desc.entryCount = textures_total_bind_count;
            instance_textures_bind_group_desc.entries = binding;

            object_state->instance_bind_state.textures_bind_group = wgpuDeviceCreateBindGroup(context->device, &instance_textures_bind_group_desc);
            for (u32 i = 0; i < texture_count; ++i) {
                object_state->instance_bind_state.bind_group_states[i].ids = resolved_ids[i];
                object_state->instance_bind_state.bind_group_states[i].generations = resolved_gens[i];
            }
        }
        //END Check whether the textures bind group must be built or rebuilt.

        webgpu_pass_set_bind_group(context, context->current_renderpass, BIND_GROUP_SET_INDEX_TEXTURES, object_state->instance_bind_state.textures_bind_group, false, 0);
    }

    return true;
}

b8 webgpu_renderer_shader_instance_resources_acquire(RENDERER_PLUGIN* plugin, struct SHADER *s, TEXTURE_MAP** maps, u32 *out_instance_id)
{
    WEBGPU_SHADER* internal = s->internal_data;
    // TODO: dynamic
    *out_instance_id = INVALID_ID;
    for (u32 i = 0; i < WEBGPU_MAX_MATERIAL_COUNT; ++i) {
        if (internal->instance_states[i].id == INVALID_ID) {
            internal->instance_states[i].id = i;
            *out_instance_id = i;
            break;
        }
    }
    if (*out_instance_id == INVALID_ID) {
        PRINT_ERROR("webgpu_shader_instance_resources_acquire failed to acquire new id");
        return false;
    }

    WEBGPU_SHADER_INSTANCE_STATE* instance_state = &internal->instance_states[*out_instance_id];

    // Only setup if the shader actually requires it.
    if (s->instance_texture_count > 0) {
        // Wipe out the memory for the entire array, even if it isn't all used.
        instance_state->instance_texture_maps = yallocate_aligned(sizeof(TEXTURE_MAP*) * s->instance_texture_count, 8, MEMORY_TAG_ARRAY);
        TEXTURE* default_texture = texture_system_get_default_texture();
        ycopy_memory(instance_state->instance_texture_maps, maps, sizeof(TEXTURE_MAP*) * s->instance_texture_count);
        // Set unassigned texture pointers to default until assigned.
        for (u32 i = 0; i < s->instance_texture_count; ++i) {
            if (!maps[i]->texture) {
                instance_state->instance_texture_maps[i]->texture = default_texture;
            }
        }
    }

    // Reserve this instance's slot inside the CPU instance shadow buffer.
    instance_state->offset = (u64)(*out_instance_id) * s->ubo_stride;
    if (s->ubo_stride > 0 && internal->cpu_instance_shadow) {
        yzero_memory(internal->cpu_instance_shadow + instance_state->offset, s->ubo_stride);
    }

    WEBGPU_SHADER_BIND_GROUP_SET_STATE* set_state = &instance_state->instance_bind_state;
    set_state->textures_bind_group = 0;
    yzero_memory(set_state->bind_group_states, sizeof(WEBGPU_BIND_GROUP_STATE) * WEBGPU_SHADER_MAX_BINDINGS);
    for (u32 i = 0; i < WEBGPU_SHADER_MAX_BINDINGS; ++i) {
        set_state->bind_group_states[i].generations = INVALID_ID_U8;
        set_state->bind_group_states[i].ids = INVALID_ID;
    }

    return true;
}

b8 webgpu_renderer_shader_instance_resources_release(RENDERER_PLUGIN* plugin, struct SHADER *s, u32 instance_id)
{
    WEBGPU_SHADER* internal = s->internal_data;
    WEBGPU_SHADER_INSTANCE_STATE* instance_state = &internal->instance_states[instance_id];

    if (instance_state->instance_bind_state.textures_bind_group) {
        wgpuBindGroupRelease(instance_state->instance_bind_state.textures_bind_group);
        instance_state->instance_bind_state.textures_bind_group = 0;
    }

    if (instance_state->instance_texture_maps) {
        yfree(instance_state->instance_texture_maps);
        instance_state->instance_texture_maps = 0;
    }

    instance_state->offset = INVALID_ID;
    instance_state->id = INVALID_ID;

    return true;
}

b8 webgpu_renderer_uniform_set(RENDERER_PLUGIN* plugin, struct SHADER *frontend_shader, struct SHADER_UNIFORM *uniform, const void *value)
{
    WEBGPU_SHADER* internal = frontend_shader->internal_data;
    if (shader_uniform_type_is_sampler(uniform->type)) {
        if (uniform->scope == SHADER_SCOPE_GLOBAL) {
            frontend_shader->global_texture_maps[uniform->location] = (TEXTURE_MAP*)value;
        } else {
            internal->instance_states[frontend_shader->bound_instance_id].instance_texture_maps[uniform->location] = (TEXTURE_MAP*)value;
        }
    } else {
#ifdef YWEBGPU_USE_PUSH_CONSTANTS
        if (uniform->scope == SHADER_SCOPE_LOCAL) {
            // Is local, using push constants. Do this immediately.
            wgpuRenderPassEncoderSetPushConstants(
                context->current_renderpass,
                WGPUShaderStage_Vertex | WGPUShaderStage_Fragment,
                uniform->offset,
                uniform->size,
                value
            );
            return true;
        }
#endif
        if (uniform->scope == SHADER_SCOPE_GLOBAL) {
            if (internal->cpu_global_shadow) {
                ycopy_memory(internal->cpu_global_shadow + uniform->offset, value, uniform->size);
            }
        } else {
            u32 inst_id = (frontend_shader->bound_instance_id < WEBGPU_MAX_MATERIAL_COUNT) ? frontend_shader->bound_instance_id : 0;
            if (internal->cpu_instance_shadow) {
                u64 offset = (u64)inst_id * frontend_shader->ubo_stride + uniform->offset;
                ycopy_memory(internal->cpu_instance_shadow + offset, value, uniform->size);
                internal->instance_draw_dirty = true;
            }
        }
    }
    return true;
}

b8 webgpu_shader_after_renderpass(RENDERER_PLUGIN* plugin, struct SHADER *shader) {
    (void)plugin;
    (void)shader;
    return true;
}

b8 webgpu_renderpass_create(RENDERER_PLUGIN* plugin, const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    out_renderpass->internal_data = yallocate_aligned(sizeof(WEBGPU_RENDERPASS), 8, MEMORY_TAG_RENDERER);
    WEBGPU_RENDERPASS* internal_data = (WEBGPU_RENDERPASS*)out_renderpass->internal_data;

    internal_data->color_format = WGPUTextureFormat_Undefined;
    internal_data->depth = config->depth;
    internal_data->stencil = config->stencil;

    // Describe Render Pass
    WGPURenderPassDescriptor render_pass_desc = {0};
    render_pass_desc.nextInChain = NULL;
    render_pass_desc.timestampWrites = NULL;
    //render_pass_desc.label = "";

    // Attachments.
    WGPURenderPassColorAttachment* color_attachment_descs = darray_create(WGPURenderPassColorAttachment);
    WGPURenderPassDepthStencilAttachment* depth_attachment_descs = darray_create(WGPURenderPassDepthStencilAttachment);

    // Can always just look at the first target since they are all the same (one per frame).
    // render_target* target = &out_renderpass->targets[0];
    for (u32 i = 0; i < config->target.attachment_count; ++i) {
        RENDER_TARGET_ATTACHMENT_CONFIG* attachment_config = &config->target.attachments[i];

        if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
            if (internal_data->color_format == WGPUTextureFormat_Undefined) {
                internal_data->color_format = attachment_config->is_hdr
                    ? WGPUTextureFormat_RGBA16Float
                    : ((attachment_config->source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT)
                        ? context->swapchain_format
                        : WGPUTextureFormat_RGBA8Unorm);
            }
            // Color attachment
            b8 do_clear_color = (out_renderpass->clear_flags & RENDERPASS_CLEAR_COLOR_BUFFER_FLAG) != 0;

            WGPURenderPassColorAttachment render_pass_color_attachment = {0};
            render_pass_color_attachment.nextInChain = NULL;
            //render_pass_color_attachment->view = context->target_view;
            render_pass_color_attachment.resolveTarget = NULL;
            #ifdef YPLATFORM_WEB
            render_pass_color_attachment.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
            #endif

            // Determine which load operation to use.
            if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE) {
                // If we don't care, the only other thing that needs checking is if the attachment is being cleared.
                render_pass_color_attachment.loadOp = do_clear_color ? WGPULoadOp_Clear : WGPULoadOp_Undefined;
            } else {
                // If we are loading, check if we are also clearing. This combination doesn't make sense, and should be warned about.
                if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD) {
                    if (do_clear_color) {
                        PRINT_WARNING("color attachment load operation set to load, but is also set to clear. This combination is invalid, and will err toward clearing. Verify attachment configuration.");
                        render_pass_color_attachment.loadOp = WGPULoadOp_Clear;
                    } else {
                        render_pass_color_attachment.loadOp = WGPULoadOp_Load;
                    }
                } else {
                    PRINT_ERROR("Invalid and unsupported combination of load operation (0x%x) and clear flags (0x%x) for color attachment.", render_pass_color_attachment.loadOp, out_renderpass->clear_flags);
                    return false;
                }
            }

            // Determine which store operation to use.
            if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE) {
                render_pass_color_attachment.storeOp = WGPUStoreOp_Discard;
            } else if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE) {
                render_pass_color_attachment.storeOp = WGPUStoreOp_Store;
            } else {
                PRINT_ERROR("Invalid store operation (0x%x) set for depth attachment. Check configuration.", attachment_config->store_operation);
                return false;
            }

            // Push to color attachments array.
            darray_push(color_attachment_descs, render_pass_color_attachment);
        } else if (attachment_config->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
            WGPURenderPassDepthStencilAttachment depth_stencil_attachment = {0};
            // Depth attachment, if there is one
            b8 do_clear_depth = (out_renderpass->clear_flags & RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG) != 0;
            // We now add a depth/stencil attachment:

            // Setup depth/stencil attachment

            // We do the depth buffer in the beginning of the render pass instead of here.
            // The view of the depth texture
            //depth_stencil_attachment->view = depth_image->view;

            // The initial value of the depth buffer, meaning "far"
            depth_stencil_attachment.depthClearValue = 1.0f;
            // we could turn off writing to the depth buffer globally here
            depth_stencil_attachment.depthReadOnly = false;
            // Depth stencil data.

            // Determine which load operation to use.
            if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE) {
                // If we don't care, the only other thing that needs checking is if the attachment is being cleared.
                depth_stencil_attachment.depthLoadOp = do_clear_depth ? WGPULoadOp_Clear : WGPULoadOp_Undefined;
            } else {
                // If we are loading, check if we are also clearing. This combination doesn't make sense, and should be warned about.
                if (attachment_config->load_operation == RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD) {
                    if (do_clear_depth) {
                        PRINT_WARNING("Depth attachment load operation set to load, but is also set to clear. This combination is invalid, and will err toward clearing. Verify attachment configuration.");
                        depth_stencil_attachment.depthLoadOp = WGPULoadOp_Clear;
                    } else {
                        depth_stencil_attachment.depthLoadOp = WGPULoadOp_Load;
                    }
                } else {
                    PRINT_ERROR("Invalid and unsupported combination of load operation (0x%x) and clear flags (0x%x) for depth attachment.", depth_stencil_attachment.depthLoadOp, out_renderpass->clear_flags);
                    return false;
                }
            }

            // Determine which store operation to use.
            if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE) {
                depth_stencil_attachment.depthStoreOp = WGPUStoreOp_Discard;
            } else if (attachment_config->store_operation == RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE) {
                depth_stencil_attachment.depthStoreOp = WGPUStoreOp_Store;
            } else {
                PRINT_ERROR("Invalid store operation (0x%x) set for depth attachment. Check configuration.", attachment_config->store_operation);
                return false;
            }

            // TODO: Configurability for stencil attachments.
            depth_stencil_attachment.stencilLoadOp = WGPULoadOp_Undefined;
            depth_stencil_attachment.stencilStoreOp = WGPUStoreOp_Undefined;
            depth_stencil_attachment.stencilClearValue = 0;
            depth_stencil_attachment.stencilReadOnly = true;

            // Push to color attachments array.
            darray_push(depth_attachment_descs, depth_stencil_attachment);
        }
    }

    // color attachment
    u32 color_attachment_count = darray_length(color_attachment_descs);
    if (color_attachment_count > 0) {
        render_pass_desc.colorAttachments = color_attachment_descs;
        render_pass_desc.colorAttachmentCount = color_attachment_count;
    } else {
        render_pass_desc.colorAttachments = NULL;
        render_pass_desc.colorAttachmentCount = 0;
    }

    // Depth attachment reference.
    u32 depth_attachment_count = darray_length(depth_attachment_descs);
    if (depth_attachment_count > 0) {
        YASSERT_MSG(depth_attachment_count == 1, "Multiple depth attachments not supported.");
        // Depth stencil data.
        render_pass_desc.depthStencilAttachment = depth_attachment_descs;
    } else {

        render_pass_desc.depthStencilAttachment = NULL;
    }

    internal_data->descriptor = render_pass_desc;

    // WE NEED IT ALLOCATED HERE, BECAUSE IT IS USED IN THE RENDERPASS.
/*     if (color_attachment_descs) {
        darray_destroy(color_attachment_descs);
    }

    if (depth_attachment_descs) {
        darray_destroy(depth_attachment_descs);
    } */
   return true;
}

void webgpu_renderpass_destroy(RENDERER_PLUGIN* plugin, RENDERPASS* pass) {
    if (pass && pass->internal_data) {
        WEBGPU_RENDERPASS* internal_data = pass->internal_data;
        WGPURenderPassColorAttachment* color_attachment = (WGPURenderPassColorAttachment*)(internal_data->descriptor.colorAttachments);
        if (color_attachment) {
            darray_destroy(color_attachment);
        }
        WGPURenderPassDepthStencilAttachment* depth_stencil_attachment = (WGPURenderPassDepthStencilAttachment*)(internal_data->descriptor.depthStencilAttachment);
        if (depth_stencil_attachment){
            darray_destroy(depth_stencil_attachment);
        }
        if (internal_data->handle) {
            wgpuRenderPassEncoderRelease(internal_data->handle);
            internal_data->handle = 0;
        }
        yfree(internal_data);
        pass->internal_data = 0;
    }
}

b8 webgpu_renderer_render_target_create(RENDERER_PLUGIN* plugin, u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target) {
    ycopy_memory(out_target->attachments, attachments, sizeof(RENDER_TARGET_ATTACHMENT) * attachment_count);

    // no need for an internal framebuffer as these are handled by webgpu.
    out_target->internal_framebuffer = 0;
    return true;
}
void webgpu_renderer_render_target_destroy(RENDERER_PLUGIN* plugin, RENDER_TARGET* target, b8 free_internal_memory) {
    (void)plugin;
    if (target) {
        target->internal_framebuffer = 0;
        if (free_internal_memory) {
            if (target->attachments) {
                yfree(target->attachments);
                target->attachments = 0;
            }
            target->attachment_count = 0;
        }
    }
}

void webgpu_renderer_render_target_retire(RENDERER_PLUGIN* plugin, RENDER_TARGET* target) {
    webgpu_renderer_render_target_destroy(plugin, target, false);
}

TEXTURE* webgpu_renderer_window_attachment_get(RENDERER_PLUGIN* plugin, u8 index) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
/*      if (index >= context->swapchain.image_count) {
        PRINT_ERROR("Attempting to get attachment index out of range: %d. Attachment count: %d", index, context->swapchain.image_count);
        return 0;
    } */
    // we only have one attachment.
    return context->render_texture;
}
b8 webgpu_renderer_window_picture_copy(RENDERER_PLUGIN* plugin, u8 index, u8 eye, struct RENDER_BUFFER* buffer, b8* out_is_bgra) {
    (void)index;
    (void)eye;
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WGPUTexture texture = context->current_surface_texture.texture;
    if (!context->can_copy_pictures || !texture) {
        PRINT_ERROR("The window's pictures can't be copied.");
        return false;
    }
    u32 width = wgpuTextureGetWidth(texture);
    u32 height = wgpuTextureGetHeight(texture);
    *out_is_bgra = context->swapchain_format == WGPUTextureFormat_BGRA8Unorm || context->swapchain_format == WGPUTextureFormat_BGRA8UnormSrgb;

    WGPUTexelCopyTextureInfo source = {.texture = texture, .aspect = WGPUTextureAspect_All};
    WGPUTexelCopyBufferInfo destination = {
        .layout = {.bytesPerRow = renderer_picture_row_size(width), .rowsPerImage = height},
        .buffer = ((WEBGPU_BUFFER*)buffer->internal_data)->handle};
    WGPUExtent3D size = {width, height, 1};
    wgpuCommandEncoderCopyTextureToBuffer(context->encoder, &source, &destination, &size);
    return true;
}

TEXTURE* webgpu_renderer_depth_attachment_get(RENDERER_PLUGIN* plugin, u8 index) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    return context->depth_texture;
}
u8 webgpu_renderer_window_attachment_index_get(RENDERER_PLUGIN* plugin) {
    // we only have one attachment.
    return 0;
}

u8 webgpu_renderer_window_attachment_count_get(RENDERER_PLUGIN* plugin) {
    // we only have one attachment.
    return 1;
}

b8 webgpu_renderer_is_multithreaded(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    return context->multithreading_enabled;
}

b8 webgpu_renderer_flag_enabled_get(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    return (context->flags & flag);
}

void webgpu_renderer_flag_enabled_set(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag, b8 enabled) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    context->flags = (enabled ? (context->flags | flag) : (context->flags & ~flag));
    context->render_flag_changed = true;
}

// NOTE: Begin webgpu buffer.

// Indicates if the provided buffer has host-visible memory.
static b8 webgpu_buffer_is_host_visible(RENDERER_PLUGIN* plugin, WEBGPU_BUFFER* buffer) {
    WGPUBufferUsage usage = wgpuBufferGetUsage(buffer->handle);
    return (usage & (WGPUBufferUsage_MapRead | WGPUBufferUsage_MapWrite));
}

b8 webgpu_buffer_create_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!buffer) {
        PRINT_ERROR("webgpu_buffer_create_internal requires a valid pointer to a buffer.");
        return false;
    }

    WEBGPU_BUFFER internal_buffer = {0};
    WGPUBufferDescriptor buffer_desc = {0};
    buffer_desc.nextInChain = NULL;
    buffer_desc.usage = 0;
    buffer_desc.size = buffer->total_size;
    buffer_desc.mappedAtCreation = false;
    switch (buffer->type) {
        case RENDERBUFFER_TYPE_VERTEX:
        case RENDERBUFFER_TYPE_VERTEX_DYNAMIC:  // loads already go through wgpuQueueWriteBuffer
            // Compute shaders write the vertices of skinned meshes.
            buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc | WGPUBufferUsage_Vertex | WGPUBufferUsage_Storage;
            break;
        case RENDERBUFFER_TYPE_INDEX:
        case RENDERBUFFER_TYPE_INDEX_DYNAMIC:
            buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc | WGPUBufferUsage_Index;
            break;
        case RENDERBUFFER_TYPE_UNIFORM: {
            buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc | WGPUBufferUsage_Uniform;
        } break;
        case RENDERBUFFER_TYPE_STAGING:
            buffer_desc.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_MapWrite;
            break;
        case RENDERBUFFER_TYPE_READ:
            buffer_desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
            break;
        case RENDERBUFFER_TYPE_STORAGE:
            buffer_desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
            break;
        case RENDERBUFFER_TYPE_INDIRECT:
            buffer_desc.usage = WGPUBufferUsage_Indirect | WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
            break;
        default:
            PRINT_ERROR("Unsupported buffer type: %i", buffer->type);
            return false;
    }
    char buffer_label[128];
    yzero_memory(buffer_label, sizeof(buffer_label));
    string_format(buffer_label, "Buffer size: %llu, type: %i", buffer->total_size, buffer->type);
    buffer_desc.label = (WGPUStringView){buffer_label, string_length(buffer_label)};
    internal_buffer.handle = wgpuDeviceCreateBuffer(context->device, &buffer_desc);
    // Report memory as in-use.
    yallocate_report(wgpuBufferGetSize(internal_buffer.handle), MEMORY_TAG_GPU_LOCAL);
    // Allocate the internal state block of memory at the end once we are sure everything was created successfully.
    buffer->internal_data = yallocate_aligned(sizeof(WEBGPU_BUFFER), 8, MEMORY_TAG_WEBGPU);
    *((WEBGPU_BUFFER*)buffer->internal_data) = internal_buffer;

    return true;
}

void webgpu_buffer_destroy_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    if (buffer) {
        WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;
        if (internal_buffer) {
            if (internal_buffer->handle) {
                yfree_report(wgpuBufferGetSize(internal_buffer->handle), MEMORY_TAG_GPU_LOCAL);
                wgpuBufferDestroy(internal_buffer->handle);
                wgpuBufferRelease(internal_buffer->handle);
                internal_buffer->handle = 0;
            }

            internal_buffer->mapped_buffer_block = 0;

            // Free up the internal buffer.
            yfree(buffer->internal_data);
            buffer->internal_data = 0;
        }
    }
}

b8 webgpu_buffer_resize(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 new_size) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data) {
        return false;
    }

    WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;

    // Create new buffer.
    WGPUBufferDescriptor buffer_desc = {0};
    buffer_desc.nextInChain = NULL;
    buffer_desc.label = (WGPUStringView){"Buffer", sizeof("Buffer")-1};
    buffer_desc.usage = wgpuBufferGetUsage(internal_buffer->handle);
    buffer_desc.size = new_size;
    buffer_desc.mappedAtCreation = false;

    WGPUBuffer new_buffer;
    new_buffer = wgpuDeviceCreateBuffer(context->device, &buffer_desc);

    if (!new_buffer) return false;

    // Copy over the data, after all that was written to the old buffer so far.
    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(context->device, NULL);
    wgpuCommandEncoderCopyBufferToBuffer(encoder, internal_buffer->handle, 0, new_buffer, 0, buffer->total_size);
    WGPUCommandBuffer cmd_buffer = wgpuCommandEncoderFinish(encoder, NULL);
    wgpuQueueSubmit(context->queue, 1, &cmd_buffer);
    wgpuCommandBufferRelease(cmd_buffer);
    wgpuCommandEncoderRelease(encoder);

    // Report free of the old, allocate of the new.
    yfree_report(buffer->total_size, MEMORY_TAG_GPU_LOCAL);
    yallocate_report(new_size, MEMORY_TAG_GPU_LOCAL);

    // It goes away once nothing uses it any more.
    wgpuBufferRelease(internal_buffer->handle);

    // Set new properties
    internal_buffer->handle = new_buffer;
    buffer->total_size = new_size;

    return true;
}

b8 webgpu_buffer_bind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("webgpu_buffer_bind requires valid pointer to a buffer.");
        return false;
    }

    // NOTE: Does nothing, for now.
    return true;
}

b8 webgpu_buffer_unbind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("webgpu_buffer_unbind requires valid pointer to a buffer.");
        return false;
    }

    // NOTE: Does nothing, for now.
    return true;
}

void on_buffer_map_callback(WGPUMapAsyncStatus status, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    WEBGPU_BUFFER* internal_buffer = userdata1;
    if (status != WGPUMapAsyncStatus_Success){
        PRINT_ERROR("Failed to map buffer, error: %.*s", WGPU_SV_ARGS(message));
        internal_buffer->map_state = WGPUBufferMapState_Unmapped;
        return;
    }
    internal_buffer->mapped_buffer_block = wgpuBufferGetMappedRange(internal_buffer->handle, 0, wgpuBufferGetSize(internal_buffer->handle));
    internal_buffer->map_state = WGPUBufferMapState_Mapped;
}

void* webgpu_buffer_map_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("webgpu_buffer_map_memory requires a valid pointer to a buffer.");
        return 0;
    }
    WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;
    if (internal_buffer->map_state != WGPUBufferMapState_Unmapped) {
        return 0;
    }
    WGPUBufferMapCallbackInfo info = {0};
    info.mode = WGPUCallbackMode_AllowProcessEvents;
    info.callback = on_buffer_map_callback;
    info.userdata1 = internal_buffer;
    internal_buffer->map_state = WGPUBufferMapState_Pending;
    wgpuBufferMapAsync(internal_buffer->handle, WGPUMapMode_Write, offset, wgpuBufferGetSize(internal_buffer->handle), info);
    return internal_buffer->mapped_buffer_block;
}

void webgpu_buffer_unmap_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("webgpu_buffer_unmap_memory requires a valid pointer to a buffer.");
        return;
    }
    WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;
    if (internal_buffer->map_state != WGPUBufferMapState_Mapped) {
        return;
    }

    internal_buffer->map_state = WGPUBufferMapState_Pending;
    wgpuBufferUnmap(internal_buffer->handle);
    internal_buffer->map_state = WGPUBufferMapState_Unmapped;
    internal_buffer->mapped_buffer_block = 0; // Clear the pointer
}

b8 webgpu_buffer_flush(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size) {
    if (!buffer || !buffer->internal_data) {
        PRINT_ERROR("webgpu_buffer_flush requires a valid pointer to a buffer.");
        return false;
    }

    // NOTE: Does nothing, for now.
    return true;
}

b8 webgpu_buffer_read(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory) {
    //WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data || !out_memory) {
        PRINT_ERROR("webgpu_buffer_read requires a valid pointer to a buffer and out_memory, and the size must be nonzero.");
        return false;
    }

    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;

    WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;
    if (!webgpu_buffer_is_host_visible(plugin, internal_buffer)) {
        // NOTE: If a read buffer is needed (i.e.) the target buffer's memory is not host visible but is device-local,
        // create the read buffer, copy data to it, then read from that buffer.

        // Create a host-visible staging buffer to copy to. Mark it as the destination of the transfer.
        RENDER_BUFFER read;
        if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, size, false, &read)) {
            PRINT_ERROR("webgpu_buffer_read() - Failed to create read buffer.");
            return false;
        }
        WEBGPU_BUFFER* read_internal = (WEBGPU_BUFFER*)read.internal_data;

        // Perform the copy from device local to the read buffer.
        webgpu_buffer_copy_range(plugin, buffer, offset, &read, 0, size);

        // Map/copy/unmap
        WGPUBufferMapCallbackInfo info = {0};
        info.mode = WGPUCallbackMode_AllowProcessEvents;
        info.callback = on_buffer_map_callback;
        info.userdata1 = read_internal;
        wgpuBufferMapAsync(read_internal->handle, WGPUMapMode_Read, offset, wgpuBufferGetSize(read_internal->handle), info);
        webgpu_device_poll(context);
        ycopy_memory(*out_memory, read_internal->mapped_buffer_block, size);
        webgpu_buffer_unmap_memory(plugin, &read, 0, 0);

        // Clean up the read buffer.
        renderer_renderbuffer_destroy(&read);
    } else {
        // If no staging buffer is needed, map/copy/unmap.
        WGPUBufferMapCallbackInfo info = {0};
        info.mode = WGPUCallbackMode_AllowProcessEvents;
        info.callback = on_buffer_map_callback;
        info.userdata1 = internal_buffer;
        wgpuBufferMapAsync(internal_buffer->handle, WGPUMapMode_Read, offset, wgpuBufferGetSize(internal_buffer->handle), info);
        webgpu_device_poll(context);
        ycopy_memory(*out_memory, internal_buffer->mapped_buffer_block, size);
        webgpu_buffer_unmap_memory(plugin, buffer, 0, 0);
    }

    return true;
}

b8 webgpu_buffer_load_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!buffer || !buffer->internal_data || !size || !data) {
        PRINT_ERROR("webgpu_buffer_load_range requires a valid pointer to a buffer, a nonzero size and a valid pointer to data.");
        return false;
    }

    WEBGPU_BUFFER* internal_buffer = (WEBGPU_BUFFER*)buffer->internal_data;
    wgpuQueueWriteBuffer(context->queue, internal_buffer->handle, offset, data, size);

    return true;
}

b8 webgpu_buffer_copy_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!source || !source->internal_data || !dest || !dest->internal_data || !size) {
        PRINT_ERROR("webgpu_buffer_copy_range requires a valid pointers to source and destination buffers as well as a nonzero size.");
        return false;
    }

    wgpuCommandEncoderCopyBufferToBuffer(context->encoder,
        ((WEBGPU_BUFFER*)source->internal_data)->handle,
        source_offset,
        ((WEBGPU_BUFFER*)dest->internal_data)->handle,
        dest_offset,
        size);
    return true;
}

b8 webgpu_buffer_draw(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
   WEBGPU_BUFFER* webgpu_buffer = ((WEBGPU_BUFFER*)buffer->internal_data);
   WGPUBuffer buffer_handle = webgpu_buffer->handle;
    if (buffer->type == RENDERBUFFER_TYPE_VERTEX || buffer->type == RENDERBUFFER_TYPE_VERTEX_DYNAMIC) {
        // Bind vertex buffer at offset (skip if already bound at the exact offset).
        if (context->bound_vertex_buffer != buffer_handle || context->bound_vertex_offset != offset) {
            wgpuRenderPassEncoderSetVertexBuffer(context->current_renderpass, 0, buffer_handle, offset, WGPU_WHOLE_SIZE);
            context->bound_vertex_buffer = buffer_handle;
            context->bound_vertex_offset = offset;
        }
        if (!bind_only) {
            webgpu_shader_commit_instance_ubo(context, context->current_shader);
            wgpuRenderPassEncoderDraw(context->current_renderpass, element_count, 1, 0, 0);
        }
        return true;
    } else if (buffer->type == RENDERBUFFER_TYPE_INDEX || buffer->type == RENDERBUFFER_TYPE_INDEX_DYNAMIC) {
        // Bind index buffer at offset using WGPU_WHOLE_SIZE so cached bindings remain valid for any index count.
        if (context->bound_index_buffer != buffer_handle || context->bound_index_offset != offset) {
            wgpuRenderPassEncoderSetIndexBuffer(context->current_renderpass, buffer_handle, WGPUIndexFormat_Uint32, offset, WGPU_WHOLE_SIZE);
            context->bound_index_buffer = buffer_handle;
            context->bound_index_offset = offset;
        }
        if (!bind_only) {
            webgpu_shader_commit_instance_ubo(context, context->current_shader);
            wgpuRenderPassEncoderDrawIndexed(context->current_renderpass, element_count, 1, 0, 0, 0);
        }
        return true;
    } else {
        PRINT_ERROR("Cannot draw buffer of type: %i", buffer->type);
        return false;
    }
}

b8 webgpu_renderer_draw_indexed_indirect(RENDERER_PLUGIN* plugin, RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride) {
    if (!plugin || !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    if (draw_count == 0) {
        return true;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || !context->current_renderpass) {
        PRINT_ERROR("webgpu_renderer_draw_indexed_indirect requires an active renderpass.");
        return false;
    }
    WGPUBuffer handle = ((WEBGPU_BUFFER*)indirect_buffer->internal_data)->handle;
    webgpu_shader_commit_instance_ubo(context, context->current_shader);
    for (u32 i = 0; i < draw_count; ++i) {
        wgpuRenderPassEncoderDrawIndexedIndirect(context->current_renderpass, handle, offset + (u64)i * stride);
    }
    return true;
}

//START Compute pipeline & dispatch
static WGPUBufferBindingType webgpu_compute_binding_type(E_RHI_COMPUTE_BINDING_TYPE type) {
    switch (type) {
        case RHI_COMPUTE_BINDING_UNIFORM_BUFFER:
            return WGPUBufferBindingType_Uniform;
        case RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ:
            return WGPUBufferBindingType_ReadOnlyStorage;
        case RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE:
            return WGPUBufferBindingType_Storage;
        default:
            return WGPUBufferBindingType_Storage;
    }
}

RHI_COMPUTE_PIPELINE webgpu_renderer_compute_pipeline_create(RENDERER_PLUGIN* plugin, const RHI_COMPUTE_PIPELINE_DESC* desc) {
    RHI_COMPUTE_PIPELINE invalid = {RHI_HANDLE_INVALID_ID};
    if (!plugin || !desc || !desc->shader_path_base || desc->binding_count > RHI_COMPUTE_MAX_BINDINGS) {
        return invalid;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || !context->device) {
        return invalid;
    }

    u32 slot_index = WEBGPU_MAX_COMPUTE_PIPELINES;
    for (u32 i = 0; i < WEBGPU_MAX_COMPUTE_PIPELINES; ++i) {
        if (!context->compute_pipelines[i].in_use) {
            slot_index = i;
            break;
        }
    }
    if (slot_index == WEBGPU_MAX_COMPUTE_PIPELINES) {
        PRINT_ERROR("WebGPU compute pipeline pool exhausted (%u entries).", WEBGPU_MAX_COMPUTE_PIPELINES);
        return invalid;
    }

    char file_name[512];
    yzero_memory(file_name, sizeof(file_name));
    string_format(file_name, "%s.wgsl", desc->shader_path_base);

    WGPUShaderModule shader_module = 0;
    if (!webgpu_create_shader_module(context, &shader_module, file_name, "WEBGPU") || !shader_module) {
        PRINT_ERROR("Failed to create WebGPU compute shader module: %s.", file_name);
        return invalid;
    }

    WEBGPU_COMPUTE_PIPELINE* slot = &context->compute_pipelines[slot_index];
    yzero_memory(slot, sizeof(WEBGPU_COMPUTE_PIPELINE));
    slot->binding_count = desc->binding_count;

    WGPUBindGroupLayoutEntry layout_entries[RHI_COMPUTE_MAX_BINDINGS];
    for (u32 i = 0; i < desc->binding_count; ++i) {
        slot->bindings[i] = desc->bindings[i];
        yzero_memory(&layout_entries[i], sizeof(WGPUBindGroupLayoutEntry));
        layout_entries[i].binding = desc->bindings[i].binding;
        layout_entries[i].visibility = WGPUShaderStage_Compute;
        if (desc->bindings[i].type == RHI_COMPUTE_BINDING_SAMPLED_DEPTH_TEXTURE) {
            layout_entries[i].texture.sampleType = WGPUTextureSampleType_Depth;
            layout_entries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
            layout_entries[i].texture.multisampled = false;
        } else {
            layout_entries[i].buffer.type = webgpu_compute_binding_type(desc->bindings[i].type);
            layout_entries[i].buffer.hasDynamicOffset = false;
            layout_entries[i].buffer.minBindingSize = 0;
        }
    }

    const char* label = (desc->name && desc->name[0]) ? desc->name : file_name;
    size_t label_len = string_length(label);

    WGPUBindGroupLayoutDescriptor bgl_desc = {0};
    bgl_desc.label = (WGPUStringView){label, label_len};
    bgl_desc.entryCount = desc->binding_count;
    bgl_desc.entries = desc->binding_count > 0 ? layout_entries : 0;
    slot->bind_group_layout = wgpuDeviceCreateBindGroupLayout(context->device, &bgl_desc);
    if (!slot->bind_group_layout) {
        PRINT_ERROR("Failed to create WebGPU compute bind group layout: %s.", label);
        wgpuShaderModuleRelease(shader_module);
        yzero_memory(slot, sizeof(WEBGPU_COMPUTE_PIPELINE));
        return invalid;
    }

    WGPUPipelineLayoutDescriptor pl_desc = {0};
    pl_desc.label = (WGPUStringView){label, label_len};
    pl_desc.bindGroupLayoutCount = 1;
    pl_desc.bindGroupLayouts = &slot->bind_group_layout;
    slot->pipeline_layout = wgpuDeviceCreatePipelineLayout(context->device, &pl_desc);
    if (!slot->pipeline_layout) {
        PRINT_ERROR("Failed to create WebGPU compute pipeline layout: %s.", label);
        wgpuBindGroupLayoutRelease(slot->bind_group_layout);
        wgpuShaderModuleRelease(shader_module);
        yzero_memory(slot, sizeof(WEBGPU_COMPUTE_PIPELINE));
        return invalid;
    }

    const char* entry = (desc->entry_point && desc->entry_point[0]) ? desc->entry_point : "main";
    WGPUComputePipelineDescriptor cp_desc = {0};
    cp_desc.label = (WGPUStringView){label, label_len};
    cp_desc.layout = slot->pipeline_layout;
    cp_desc.compute.module = shader_module;
    cp_desc.compute.entryPoint = (WGPUStringView){entry, string_length(entry)};

    slot->pipeline = wgpuDeviceCreateComputePipeline(context->device, &cp_desc);
    wgpuShaderModuleRelease(shader_module);
    if (!slot->pipeline) {
        PRINT_ERROR("Failed to create WebGPU compute pipeline: %s.", label);
        wgpuPipelineLayoutRelease(slot->pipeline_layout);
        wgpuBindGroupLayoutRelease(slot->bind_group_layout);
        yzero_memory(slot, sizeof(WEBGPU_COMPUTE_PIPELINE));
        return invalid;
    }

    slot->in_use = true;
    return (RHI_COMPUTE_PIPELINE){slot_index + 1};
}

void webgpu_renderer_compute_pipeline_destroy(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline) {
    if (!plugin || pipeline.id == RHI_HANDLE_INVALID_ID || pipeline.id > WEBGPU_MAX_COMPUTE_PIPELINES) {
        return;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context) {
        return;
    }
    WEBGPU_COMPUTE_PIPELINE* slot = &context->compute_pipelines[pipeline.id - 1];
    if (!slot->in_use) {
        return;
    }
    if (slot->pipeline) {
        wgpuComputePipelineRelease(slot->pipeline);
    }
    if (slot->pipeline_layout) {
        wgpuPipelineLayoutRelease(slot->pipeline_layout);
    }
    if (slot->bind_group_layout) {
        wgpuBindGroupLayoutRelease(slot->bind_group_layout);
    }
    yzero_memory(slot, sizeof(WEBGPU_COMPUTE_PIPELINE));
}

b8 webgpu_renderer_compute_dispatch(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z) {
    if (!plugin || pipeline.id == RHI_HANDLE_INVALID_ID || pipeline.id > WEBGPU_MAX_COMPUTE_PIPELINES) {
        return false;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || !context->device) {
        return false;
    }
    WEBGPU_COMPUTE_PIPELINE* slot = &context->compute_pipelines[pipeline.id - 1];
    if (!slot->in_use) {
        return false;
    }
    if (!context->encoder || context->current_renderpass) {
        PRINT_ERROR("webgpu_renderer_compute_dispatch must be called with an active encoder outside any renderpass.");
        return false;
    }

    WGPUBindGroup bind_group = 0;
    if (binding_count > 0) {
        WGPUBindGroupEntry entries[RHI_COMPUTE_MAX_BINDINGS];
        for (u32 i = 0; i < binding_count; ++i) {
            const RHI_COMPUTE_BINDING* b = &bindings[i];
            E_RHI_COMPUTE_BINDING_TYPE binding_type = RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
            b8 found_layout = false;
            for (u32 j = 0; j < slot->binding_count; ++j) {
                if (slot->bindings[j].binding == b->binding) {
                    binding_type = slot->bindings[j].type;
                    found_layout = true;
                    break;
                }
            }
            if (!found_layout) {
                PRINT_ERROR("webgpu_renderer_compute_dispatch: binding %u not declared in pipeline layout.", b->binding);
                return false;
            }
            yzero_memory(&entries[i], sizeof(WGPUBindGroupEntry));
            entries[i].binding = b->binding;
            if (binding_type == RHI_COMPUTE_BINDING_SAMPLED_DEPTH_TEXTURE) {
                if (!b->texture || !b->texture->internal_data) {
                    PRINT_ERROR("webgpu_renderer_compute_dispatch: binding %u has invalid texture.", b->binding);
                    return false;
                }
                entries[i].textureView = ((WEBGPU_IMAGE*)b->texture->internal_data)->view;
            } else {
                if (!b->buffer || !b->buffer->internal_data) {
                    PRINT_ERROR("webgpu_renderer_compute_dispatch: binding %u has invalid buffer.", b->binding);
                    return false;
                }
                WEBGPU_BUFFER* wgpu_buf = (WEBGPU_BUFFER*)b->buffer->internal_data;
                entries[i].buffer = wgpu_buf->handle;
                entries[i].offset = b->offset;
                entries[i].size = (b->size == 0) ? (b->buffer->total_size - b->offset) : b->size;
            }
        }
        WGPUBindGroupDescriptor bg_desc = {0};
        bg_desc.label = (WGPUStringView){"Compute dispatch bind group", sizeof("Compute dispatch bind group") - 1};
        bg_desc.layout = slot->bind_group_layout;
        bg_desc.entryCount = binding_count;
        bg_desc.entries = entries;
        bind_group = wgpuDeviceCreateBindGroup(context->device, &bg_desc);
        if (!bind_group) {
            PRINT_ERROR("webgpu_renderer_compute_dispatch: failed to create bind group.");
            return false;
        }
    }

    WGPUComputePassDescriptor pass_desc = {0};
    pass_desc.label = (WGPUStringView){"Compute pass", sizeof("Compute pass") - 1};
#ifdef YPLATFORM_WEB
    WGPUPassTimestampWrites ts_writes = {0};
#else
    WGPUComputePassTimestampWrites ts_writes = {0};
#endif
    if (context->timestamp_query_set && !context->timestamp_readback_pending && context->timestamp_pass_count < WEBGPU_TIMESTAMP_MAX_PASSES) {
        u32 slot = context->timestamp_pass_count++;
        context->timestamp_pass_scopes[slot] = context->active_timing_scope;
        ts_writes.querySet = context->timestamp_query_set;
        ts_writes.beginningOfPassWriteIndex = slot * 2u;
        ts_writes.endOfPassWriteIndex = slot * 2u + 1u;
        pass_desc.timestampWrites = &ts_writes;
    }
    WGPUComputePassEncoder compute_pass = wgpuCommandEncoderBeginComputePass(context->encoder, &pass_desc);
    if (!compute_pass) {
        if (bind_group) {
            wgpuBindGroupRelease(bind_group);
        }
        PRINT_ERROR("webgpu_renderer_compute_dispatch: failed to begin compute pass.");
        return false;
    }

    wgpuComputePassEncoderSetPipeline(compute_pass, slot->pipeline);
    if (bind_group) {
        wgpuComputePassEncoderSetBindGroup(compute_pass, 0, bind_group, 0, 0);
    }
    wgpuComputePassEncoderDispatchWorkgroups(compute_pass, group_count_x, group_count_y, group_count_z);
    wgpuComputePassEncoderEnd(compute_pass);
    wgpuComputePassEncoderRelease(compute_pass);
    if (bind_group) {
        wgpuBindGroupRelease(bind_group);
    }
    return true;
}
//END Compute pipeline & dispatch

//START Instanced cube stress draw
typedef struct WEBGPU_INSTANCED_CUBES_STATE {
    WGPURenderPipeline pipeline;
    WGPUPipelineLayout pipeline_layout;
    WGPUBindGroupLayout bind_group_layout;
    RENDER_BUFFER vertex_buffer;
    RENDER_BUFFER index_buffer;
    RENDER_BUFFER draw_ubo;
    b8 initialized;
    b8 failed;
} WEBGPU_INSTANCED_CUBES_STATE;

static b8 webgpu_instanced_cubes_init(WEBGPU_CONTEXT* context, WEBGPU_RENDERPASS* wgpu_pass) {
    if (!context->instanced_cubes_state) {
        context->instanced_cubes_state = yallocate_aligned(sizeof(WEBGPU_INSTANCED_CUBES_STATE), 8, MEMORY_TAG_WEBGPU);
        yzero_memory(context->instanced_cubes_state, sizeof(WEBGPU_INSTANCED_CUBES_STATE));
    }
    WEBGPU_INSTANCED_CUBES_STATE* cs = (WEBGPU_INSTANCED_CUBES_STATE*)context->instanced_cubes_state;
    if (cs->initialized) {
        return true;
    }
    if (cs->failed) {
        return false;
    }

    WGPUShaderModule module = 0;
    if (!webgpu_create_shader_module(context, &module, "shaders/builtin.cube_instanced.wgsl", "WEBGPU") || !module) {
        PRINT_ERROR("webgpu_cubes: failed to create shader module.");
        goto fail;
    }

    WGPUBindGroupLayoutEntry layout_entries[3];
    yzero_memory(layout_entries, sizeof(layout_entries));
    layout_entries[0].binding = 0;
    layout_entries[0].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    layout_entries[0].buffer.type = WGPUBufferBindingType_Uniform;
    layout_entries[1].binding = 1;
    layout_entries[1].visibility = WGPUShaderStage_Vertex;
    layout_entries[1].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
    layout_entries[2].binding = 2;
    layout_entries[2].visibility = WGPUShaderStage_Vertex;
    layout_entries[2].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;

    WGPUBindGroupLayoutDescriptor bgl_desc = {0};
    bgl_desc.label = (WGPUStringView){"cube_bgl", sizeof("cube_bgl") - 1};
    bgl_desc.entryCount = 3;
    bgl_desc.entries = layout_entries;
    cs->bind_group_layout = wgpuDeviceCreateBindGroupLayout(context->device, &bgl_desc);
    if (!cs->bind_group_layout) {
        wgpuShaderModuleRelease(module);
        goto fail;
    }

    WGPUPipelineLayoutDescriptor pl_desc = {0};
    pl_desc.label = (WGPUStringView){"cube_pl", sizeof("cube_pl") - 1};
    pl_desc.bindGroupLayoutCount = 1;
    pl_desc.bindGroupLayouts = &cs->bind_group_layout;
    cs->pipeline_layout = wgpuDeviceCreatePipelineLayout(context->device, &pl_desc);
    if (!cs->pipeline_layout) {
        wgpuShaderModuleRelease(module);
        goto fail;
    }

    WGPUVertexAttribute attrs[2] = {0};
    attrs[0].format = WGPUVertexFormat_Float32x3;
    attrs[0].offset = 0;
    attrs[0].shaderLocation = 0;
    attrs[1].format = WGPUVertexFormat_Float32x3;
    attrs[1].offset = sizeof(f32) * 3;
    attrs[1].shaderLocation = 1;

    WGPUVertexBufferLayout vb_layout = {0};
    vb_layout.arrayStride = sizeof(f32) * 6;
    vb_layout.stepMode = WGPUVertexStepMode_Vertex;
    vb_layout.attributeCount = 2;
    vb_layout.attributes = attrs;

    WGPUColorTargetState color_target = {0};
    color_target.format = (wgpu_pass && wgpu_pass->color_format != WGPUTextureFormat_Undefined)
        ? wgpu_pass->color_format
        : context->swapchain_format;
    color_target.blend = 0;
    color_target.writeMask = WGPUColorWriteMask_All;

    WGPUFragmentState frag = {0};
    frag.module = module;
    frag.entryPoint = (WGPUStringView){"fs_main", sizeof("fs_main") - 1};
    frag.targetCount = 1;
    frag.targets = &color_target;

    WGPUDepthStencilState depth = {0};
    depth.format = context->depth_format;
    depth.depthWriteEnabled = true;
    depth.depthCompare = WGPUCompareFunction_Less;
    depth.stencilFront.compare = WGPUCompareFunction_Always;
    depth.stencilFront.failOp = WGPUStencilOperation_Keep;
    depth.stencilFront.depthFailOp = WGPUStencilOperation_Keep;
    depth.stencilFront.passOp = WGPUStencilOperation_Keep;
    depth.stencilBack = depth.stencilFront;

    WGPURenderPipelineDescriptor pipe_desc = {0};
    pipe_desc.label = (WGPUStringView){"cube_pipeline", sizeof("cube_pipeline") - 1};
    pipe_desc.layout = cs->pipeline_layout;
    pipe_desc.vertex.module = module;
    pipe_desc.vertex.entryPoint = (WGPUStringView){"vs_main", sizeof("vs_main") - 1};
    pipe_desc.vertex.bufferCount = 1;
    pipe_desc.vertex.buffers = &vb_layout;
    pipe_desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
    pipe_desc.primitive.frontFace = WGPUFrontFace_CCW;
    pipe_desc.primitive.cullMode = WGPUCullMode_Back;
    pipe_desc.depthStencil = &depth;
    pipe_desc.multisample.count = 1;
    pipe_desc.multisample.mask = 0xFFFFFFFF;
    pipe_desc.fragment = &frag;

    cs->pipeline = wgpuDeviceCreateRenderPipeline(context->device, &pipe_desc);
    wgpuShaderModuleRelease(module);
    if (!cs->pipeline) {
        PRINT_ERROR("webgpu_cubes: failed to create render pipeline.");
        goto fail;
    }

    const f32* verts = 0;
    u32 vert_bytes = 0;
    const u32* indices = 0;
    u32 idx_bytes = 0;
    gpu_cube_unit_mesh_get(&verts, &vert_bytes, &indices, &idx_bytes);

    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, 256u, false, &cs->draw_ubo) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, vert_bytes, false, &cs->vertex_buffer) ||
        !renderer_renderbuffer_load_range(&cs->vertex_buffer, 0, vert_bytes, verts) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, idx_bytes, false, &cs->index_buffer) ||
        !renderer_renderbuffer_load_range(&cs->index_buffer, 0, idx_bytes, indices)) {
        PRINT_ERROR("webgpu_cubes: failed to create cube buffers.");
        goto fail;
    }

    cs->initialized = true;
    PRINT_INFO("WebGPU instanced cube stress pipeline ready.");
    return true;

fail:
    cs->failed = true;
    return false;
}

b8 webgpu_renderer_instanced_cubes_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset) {
    if (!plugin || !pass || !draw_ubo_data || draw_ubo_size == 0 || draw_ubo_size > 256u ||
        !instances_ssbo || !instances_ssbo->internal_data ||
        !visible_indices_ssbo || !visible_indices_ssbo->internal_data ||
        !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || !context->current_renderpass) {
        return false;
    }
    if (!webgpu_instanced_cubes_init(context, (WEBGPU_RENDERPASS*)pass->internal_data)) {
        return false;
    }
    WEBGPU_INSTANCED_CUBES_STATE* cs = (WEBGPU_INSTANCED_CUBES_STATE*)context->instanced_cubes_state;

    WGPUBuffer ubo_handle = ((WEBGPU_BUFFER*)cs->draw_ubo.internal_data)->handle;
    wgpuQueueWriteBuffer(context->queue, ubo_handle, 0, draw_ubo_data, draw_ubo_size);

    WGPUBindGroupEntry entries[3];
    yzero_memory(entries, sizeof(entries));
    entries[0].binding = 0;
    entries[0].buffer = ubo_handle;
    entries[0].offset = 0;
    entries[0].size = draw_ubo_size;
    entries[1].binding = 1;
    entries[1].buffer = ((WEBGPU_BUFFER*)instances_ssbo->internal_data)->handle;
    entries[1].offset = 0;
    entries[1].size = instances_ssbo->total_size;
    entries[2].binding = 2;
    entries[2].buffer = ((WEBGPU_BUFFER*)visible_indices_ssbo->internal_data)->handle;
    entries[2].offset = 0;
    entries[2].size = visible_indices_ssbo->total_size;

    WGPUBindGroupDescriptor bg_desc = {0};
    bg_desc.label = (WGPUStringView){"cube_bg", sizeof("cube_bg") - 1};
    bg_desc.layout = cs->bind_group_layout;
    bg_desc.entryCount = 3;
    bg_desc.entries = entries;
    WGPUBindGroup bind_group = wgpuDeviceCreateBindGroup(context->device, &bg_desc);
    if (!bind_group) {
        return false;
    }

    WGPUBuffer vb_handle = ((WEBGPU_BUFFER*)cs->vertex_buffer.internal_data)->handle;
    WGPUBuffer ib_handle = ((WEBGPU_BUFFER*)cs->index_buffer.internal_data)->handle;
    WGPUBuffer indirect_handle = ((WEBGPU_BUFFER*)indirect_buffer->internal_data)->handle;

    wgpuRenderPassEncoderSetPipeline(context->current_renderpass, cs->pipeline);
    wgpuRenderPassEncoderSetBindGroup(context->current_renderpass, 0, bind_group, 0, 0);
    wgpuRenderPassEncoderSetVertexBuffer(context->current_renderpass, 0, vb_handle, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(context->current_renderpass, ib_handle, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexedIndirect(context->current_renderpass, indirect_handle, indirect_offset);
    wgpuBindGroupRelease(bind_group);

    context->bound_pipeline = 0;
    for (u32 i = 0; i < WEBGPU_SHADER_BIND_GROUPS; ++i) {
        context->bound_bind_groups[i] = 0;
        context->bound_has_dynamic[i] = false;
    }
    context->bound_vertex_buffer = 0;
    context->bound_vertex_offset = 0;
    context->bound_index_buffer = 0;
    context->bound_index_offset = 0;
    return true;
}
//END Instanced cube stress draw

static WGPUAddressMode webgpu_convert_repeat_type(const char* axis, E_TEXTURE_REPEAT repeat) {
    switch (repeat) {
        case TEXTURE_REPEAT_REPEAT:
            return WGPUAddressMode_Repeat;
        case TEXTURE_REPEAT_MIRRORED_REPEAT:
            return WGPUAddressMode_MirrorRepeat;
        case TEXTURE_REPEAT_CLAMP_TO_EDGE:
            return WGPUAddressMode_ClampToEdge;
        default:
            PRINT_WARNING("webgpu_convert_repeat_type(axis='%s') Type '%x' not supported, defaulting to repeat.", axis, repeat);
            return WGPUAddressMode_Repeat;
    }
}

static WGPUFilterMode webgpu_convert_filter_type(const char* op, E_TEXTURE_FILTER filter) {
    switch (filter) {
        case TEXTURE_FILTER_MODE_NEAREST:
            return WGPUFilterMode_Nearest;
        case TEXTURE_FILTER_MODE_LINEAR:
            return WGPUFilterMode_Linear;
        default:
            PRINT_WARNING("webgpu_convert_filter_type(op='%s'): Unsupported filter type '%x', defaulting to linear.", op, filter);
            return WGPUFilterMode_Linear;
    }
}

RHI_SAMPLER webgpu_renderer_sampler_create(RENDERER_PLUGIN* plugin, const RHI_SAMPLER_DESC* desc) {
    RHI_SAMPLER invalid = {RHI_HANDLE_INVALID_ID};
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || !desc) {
        return invalid;
    }

    u32 slot = WEBGPU_MAX_SAMPLERS;
    for (u32 i = 0; i < WEBGPU_MAX_SAMPLERS; ++i) {
        if (!context->samplers[i]) {
            slot = i;
            break;
        }
    }
    if (slot == WEBGPU_MAX_SAMPLERS) {
        PRINT_ERROR("WebGPU sampler pool exhausted (%u entries).", WEBGPU_MAX_SAMPLERS);
        return invalid;
    }

    WGPUFilterMode mag_filter = webgpu_convert_filter_type("mag", desc->mag_filter);
    WGPUFilterMode min_filter = webgpu_convert_filter_type("min", desc->min_filter);
    WGPUAddressMode repeat_u = webgpu_convert_repeat_type("U", desc->repeat_u);
    WGPUAddressMode repeat_v = webgpu_convert_repeat_type("V", desc->repeat_v);
    WGPUAddressMode repeat_w = webgpu_convert_repeat_type("W", desc->repeat_w);
    // WebGPU requires linear filtering when maxAnisotropy > 1.
    u16 max_anisotropy = 1;
    if (min_filter == WGPUFilterMode_Linear && mag_filter == WGPUFilterMode_Linear && desc->max_anisotropy >= 1.0f) {
        max_anisotropy = (u16)desc->max_anisotropy;
    }

    WGPUSamplerDescriptor sampler_desc = {0};
    sampler_desc.nextInChain = NULL;
    sampler_desc.label = (WGPUStringView){"Texture sampler", sizeof("Texture sampler") - 1};
    sampler_desc.magFilter = mag_filter;
    sampler_desc.minFilter = min_filter;
    sampler_desc.addressModeU = repeat_u;
    sampler_desc.addressModeV = repeat_v;
    sampler_desc.addressModeW = repeat_w;
    sampler_desc.mipmapFilter = (min_filter == WGPUFilterMode_Linear) ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
    sampler_desc.lodMinClamp = 0.0f;
    sampler_desc.lodMaxClamp = 32.0f;
    sampler_desc.compare = WGPUCompareFunction_Undefined;
    sampler_desc.maxAnisotropy = max_anisotropy;

    WGPUSampler sampler = wgpuDeviceCreateSampler(context->device, &sampler_desc);
    if (!sampler) {
        PRINT_ERROR("Failed to create WebGPU sampler.");
        return invalid;
    }

    context->samplers[slot] = sampler;
    return (RHI_SAMPLER){slot + 1};
}

void webgpu_renderer_sampler_destroy(RENDERER_PLUGIN* plugin, RHI_SAMPLER sampler) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (!context || sampler.id == RHI_HANDLE_INVALID_ID || sampler.id > WEBGPU_MAX_SAMPLERS) {
        return;
    }
    if (context->samplers[sampler.id - 1]) {
        wgpuSamplerRelease(context->samplers[sampler.id - 1]);
        context->samplers[sampler.id - 1] = 0;
    }
}


static b8 wgpu_recreate_swapchain(RENDERER_PLUGIN* plugin) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    // If already being recreated, do not try again.
    if (context->recreating_swapchain) {
        PRINT_DEBUG("recreate_swapchain called when already recreating. Booting.");
        return false;
    }

    // Detect if the window is worldtoo small to be drawn to
    if (context->framebuffer_width == 0 || context->framebuffer_height == 0) {
        PRINT_DEBUG("recreate_swapchain called when window is < 1 in a dimension. Booting.");
        return false;
    }

    // Mark as recreating if the dimensions are valid.
    context->recreating_swapchain = true;

    webgpu_device_poll(context);
    webgpu_recreate_swapchain(context, plugin, context->framebuffer_width, context->framebuffer_height);

    // Image
    if (!context->render_texture) {
        context->render_texture = yallocate_aligned(sizeof(TEXTURE), 8, MEMORY_TAG_RENDERER);
        yzero_memory(context->render_texture, sizeof(TEXTURE));
        void* internal_data = yallocate_aligned(sizeof(WEBGPU_IMAGE), 8, MEMORY_TAG_TEXTURE);
        yzero_memory(internal_data, sizeof(WEBGPU_IMAGE));

        texture_system_wrap_internal(
            "__ywmaaengine_default_render_texture__",
            context->framebuffer_width,
            context->framebuffer_height,
            4,
            false,
            true,
            false,
            internal_data,
            context->render_texture);
        if (!context->render_texture) {
            PRINT_ERROR("Failed to generate new swapchain image texture!");
            return false;
        }
    } else {
        // Just update the dimensions.
        texture_system_resize(context->render_texture, context->framebuffer_width, context->framebuffer_height, false);
    }

    // Depth resources
    if (!webgpu_device_detect_depth_format(context, false)) {
        context->depth_format = WGPUTextureFormat_Undefined;
        PRINT_ERROR("Failed to find a supported format!");
    }

    if (!context->depth_texture) {
        context->depth_texture = yallocate_aligned(sizeof(TEXTURE), 8, MEMORY_TAG_RENDERER);
        yzero_memory(context->depth_texture, sizeof(TEXTURE));
        context->depth_texture->internal_data = yallocate_aligned(sizeof(WEBGPU_IMAGE), 8, MEMORY_TAG_TEXTURE);
        yzero_memory(context->depth_texture->internal_data, sizeof(WEBGPU_IMAGE));
    } else {
        webgpu_image_destroy((WEBGPU_IMAGE*)context->depth_texture->internal_data, TEXTURE_FORMAT_RGBA8, context->depth_texture->channel_count, context->depth_texture->type);
    }
    WEBGPU_IMAGE* depth_image = (WEBGPU_IMAGE*)context->depth_texture->internal_data;
    webgpu_image_create(
        context,
        "__ywmaaengine_default_depth_texture__",
        TEXTURE_TYPE_2D,
        context->framebuffer_width,
        context->framebuffer_height,
        1,
        1,
        context->depth_format,
        WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        true,
        WGPUTextureAspect_DepthOnly,
        depth_image);

    // Wrap it in a texture.
    texture_system_wrap_internal(
        "__ywmaaengine_default_depth_texture__",
        context->framebuffer_width,
        context->framebuffer_height,
        context->depth_channel_count,
        false,
        true,
        false,
        depth_image,
        context->depth_texture);
    context->depth_texture->flags |= TEXTURE_FLAG_DEPTH;
    context->depth_texture->generation = ++context->depth_texture_generation;

    if (!context->depth_texture) {
        PRINT_ERROR("Failed to create depth texture view.");
        return false;
    }

    // Update framebuffer size generation.
    context->framebuffer_size_last_generation = context->framebuffer_size_generation;

    // Indicate to listeners that a render target refresh is required.
    EVENT_CONTEXT event_context = {0};
    event_fire(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, 0, event_context);

    // Clear the recreating flag.
    context->recreating_swapchain = false;

    return true;
}


WGPUTextureView get_next_surface_texture_view(WEBGPU_CONTEXT* context) {
    //Get the next surface texture
    wgpuSurfaceGetCurrentTexture(context->surface, &context->current_surface_texture);

    if (context->current_surface_texture.status > WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
        return NULL;
    }

    //Create surface texture view
    WGPUTextureViewDescriptor view_descriptor = {0};
    view_descriptor.nextInChain = NULL;
    view_descriptor.label = (WGPUStringView){"Surface texture view", sizeof("Surface texture view") - 1};
    view_descriptor.format = wgpuTextureGetFormat(context->current_surface_texture.texture);
    view_descriptor.dimension = WGPUTextureViewDimension_2D;
    view_descriptor.baseMipLevel = 0;
    view_descriptor.mipLevelCount = 1;
    view_descriptor.baseArrayLayer = 0;
    view_descriptor.arrayLayerCount = 1;
    view_descriptor.aspect = WGPUTextureAspect_All;
    view_descriptor.usage = WGPUTextureUsage_RenderAttachment;
    WGPUTextureView target_view = wgpuTextureCreateView(context->current_surface_texture.texture, &view_descriptor);
    return target_view;
}



static WGPUTextureFormat webgpu_texture_format(E_TEXTURE_FORMAT format) {
    switch (format) {
        case TEXTURE_FORMAT_BC7:
            return WGPUTextureFormat_BC7RGBAUnorm;
        case TEXTURE_FORMAT_ASTC_4X4:
            return WGPUTextureFormat_ASTC4x4Unorm;
        default:
            return WGPUTextureFormat_RGBA8Unorm;
    }
}

static WGPUTextureFormat webgpu_channel_count_to_format(u8 channel_count, WGPUTextureFormat default_format) {
    switch (channel_count) {
        case 1:
            return WGPUTextureFormat_R8Unorm;
        case 2:
            return WGPUTextureFormat_RG8Unorm;
        case 3:
            return WGPUTextureFormat_RGBA8Unorm;
        case 4:
            return WGPUTextureFormat_RGBA8Unorm;
        default:
            return default_format;
    }
}

void webgpu_renderer_texture_create(RENDERER_PLUGIN* plugin, const u8* pixels, TEXTURE* texture){
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    // Internal data creation.
    // TODO: Use an allocator for this.
    texture->internal_data = (WEBGPU_IMAGE*)yallocate_aligned(sizeof(WEBGPU_IMAGE), 8, MEMORY_TAG_TEXTURE);
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)texture->internal_data;
    yzero_memory(image, sizeof(WEBGPU_IMAGE));
    u32 mip_levels = YMAX(texture->mip_levels, 1);
    u32 size = (u32)texture_format_chain_size(texture->format, texture->width, texture->height, mip_levels) * (texture->type == TEXTURE_TYPE_CUBE ? 6 : 1);
    // Compressed textures can only be read.
    WGPUTextureUsage usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
    if (texture->format == TEXTURE_FORMAT_RGBA8) {
        usage |= WGPUTextureUsage_RenderAttachment;
    }

    // NOTE: Lots of assumptions here, different texture types will require
    // different options here.
    webgpu_image_create(
        context,
        texture->name,
        texture->type,
        texture->width,
        texture->height,
        mip_levels,
        1,
        webgpu_texture_format(texture->format),
        usage,
        true,
        WGPUTextureAspect_All,
        image);

    // Load the data.
    webgpu_renderer_texture_write_data(plugin, texture, 0, size, pixels);

    texture->generation++;
}

void webgpu_renderer_texture_write_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, const u8* pixels) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)t->internal_data;

    // Copy the data from the buffer.
    webgpu_image_copy_from_buffer(context, t->type, t->format, image, pixels, t->channel_count);

    t->generation++;
}

void webgpu_renderer_texture_resize(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 new_width, u32 new_height) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (t && t->internal_data) {
        // Resizing is really just destroying the old image and creating a new one.
        // Data is not preserved because there's no reliable way to map the old data to the new
        // since the amount of data differs.
        WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)t->internal_data;
        webgpu_image_destroy(image, t->format, t->channel_count, t->type);

        WGPUTextureFormat image_format = webgpu_channel_count_to_format(t->channel_count, WGPUTextureFormat_RGBA8Unorm);

        // NOTE: Lots of assumptions here, different texture types will require
        // different options here.
        webgpu_image_create(
            context,
            t->name,
            t->type,
            new_width,
            new_height,
            1,
            1,
            image_format,
            WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc | WGPUTextureUsage_RenderAttachment,
            true,
            WGPUTextureAspect_All,
            image);

        t->mip_levels = 1;
        t->format = TEXTURE_FORMAT_RGBA8;
        t->generation++;
    }
}

void webgpu_renderer_texture_create_writeable(RENDERER_PLUGIN* plugin, TEXTURE* t) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    // Internal data creation.
    t->internal_data = (WEBGPU_IMAGE*)yallocate_aligned(sizeof(WEBGPU_IMAGE), 8, MEMORY_TAG_TEXTURE);
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)t->internal_data;
    yzero_memory(image, sizeof(WEBGPU_IMAGE));

    WGPUTextureUsage image_usage;
    WGPUTextureAspect image_aspect;
    WGPUTextureFormat image_format;
    if (t->flags & TEXTURE_FLAG_DEPTH) {
        image_usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
        image_aspect = WGPUTextureAspect_DepthOnly;
        image_format = context->depth_format;
    } else if (t->flags & TEXTURE_FLAG_HDR) {
        image_usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc | WGPUTextureUsage_RenderAttachment;
        image_aspect = WGPUTextureAspect_All;
        image_format = WGPUTextureFormat_RGBA16Float;
    } else {
        image_usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc | WGPUTextureUsage_RenderAttachment;
        image_aspect = WGPUTextureAspect_All;
        image_format = t->flags & TEXTURE_FLAG_WINDOW_FORMAT ? context->swapchain_format
                                                             : webgpu_channel_count_to_format(t->channel_count, WGPUTextureFormat_RGBA8Unorm);
    }
    // NOTE: Lots of assumptions here, different texture types will require
    // different options here.
    webgpu_image_create(
        context,
        t->name,
        t->type,
        t->width,
        t->height,
        1,
        t->layer_count,
        image_format,
        image_usage,
        true,
        image_aspect,
        image);

    t->generation++;
}

void webgpu_renderer_texture_read_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, void** out_memory) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)t->internal_data;

    //WGPUTextureFormat image_format = webgpu_channel_count_to_format(t->channel_count, WGPUTextureFormat_RGBA8Unorm);

    // Create a staging buffer and load data into it.
    RENDER_BUFFER staging;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_READ, size, false, &staging)) {
        PRINT_ERROR("Failed to create staging buffer for texture read.");
        return;
    }

    // Copy the data to the buffer.
    webgpu_image_copy_to_buffer(t->type, image, t->channel_count, ((WEBGPU_BUFFER*)staging.internal_data)->handle, &context->encoder);

    if (!webgpu_buffer_read(plugin, &staging, offset, size, out_memory)) {
        PRINT_ERROR("webgpu_buffer_read failed.");
    }

    renderer_renderbuffer_destroy(&staging);
}

b8 webgpu_renderer_texture_read_pixel_begin(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 x, u32 y) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (context->pixel_read != WEBGPU_PIXEL_READ_NONE || !t || !t->internal_data) {
        return false;
    }
    if (!context->pixel_read_buffer) {
        WGPUBufferDescriptor desc = {0};
        desc.label = (WGPUStringView){"pixel_read", sizeof("pixel_read") - 1};
        desc.size = 256;  // a row of a copy has to have this many bytes
        desc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
        context->pixel_read_buffer = wgpuDeviceCreateBuffer(context->device, &desc);
        if (!context->pixel_read_buffer) {
            PRINT_ERROR("Failed to create the buffer for texture pixel read.");
            return false;
        }
    }
    webgpu_image_copy_pixel_to_buffer(t->type, (WEBGPU_IMAGE*)t->internal_data, t->channel_count, context->pixel_read_buffer, x, y, &context->encoder);
    context->pixel_read = WEBGPU_PIXEL_READ_RECORDED;
    return true;
}

E_RHI_PIXEL_READ webgpu_renderer_texture_read_pixel_poll(RENDERER_PLUGIN* plugin, u8* out_rgba) {
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    if (context->pixel_read == WEBGPU_PIXEL_READ_NONE) {
        return RHI_PIXEL_READ_NONE;
    }
    if (context->pixel_read != WEBGPU_PIXEL_READ_READY) {
        return RHI_PIXEL_READ_WAITING;
    }
    context->pixel_read = WEBGPU_PIXEL_READ_NONE;
    ycopy_memory(out_rgba, context->pixel_read_rgba, sizeof(context->pixel_read_rgba));
    return RHI_PIXEL_READ_READY;
}

void webgpu_renderer_texture_destroy(RENDERER_PLUGIN* plugin, TEXTURE* texture){
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)plugin->internal_context;
    webgpu_device_poll(context);
    webgpu_renderer_texture_retire(plugin, texture);
}

// WebGPU itself keeps what submitted frames use.
void webgpu_renderer_texture_retire(RENDERER_PLUGIN* plugin, TEXTURE* texture) {
    (void)plugin;
    WEBGPU_IMAGE* image = (WEBGPU_IMAGE*)texture->internal_data;

    if (image) {
        webgpu_image_destroy(image, texture->format, texture->channel_count, texture->type);
        yzero_memory(image, sizeof(WEBGPU_IMAGE));

        yfree(texture->internal_data);
    }


    yzero_memory(texture, sizeof(struct TEXTURE));

}

void webgpu_renderer_texture_transition(RENDERER_PLUGIN* plugin, TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state) {
    (void)plugin;
    (void)texture;
    (void)old_state;
    (void)new_state;
}

void webgpu_bind_layout_set_default(WGPUBindGroupLayoutEntry *bindingLayout) {
    bindingLayout->buffer.nextInChain = NULL;
    bindingLayout->buffer.type = WGPUBufferBindingType_BindingNotUsed;
    bindingLayout->buffer.hasDynamicOffset = false;
    bindingLayout->buffer.minBindingSize = 0;

    bindingLayout->sampler.nextInChain = NULL;
    bindingLayout->sampler.type = WGPUSamplerBindingType_BindingNotUsed;

    bindingLayout->storageTexture.nextInChain = NULL;
    bindingLayout->storageTexture.access = WGPUStorageTextureAccess_BindingNotUsed;
    bindingLayout->storageTexture.format = WGPUTextureFormat_Undefined;
    bindingLayout->storageTexture.viewDimension = WGPUTextureViewDimension_Undefined;

    bindingLayout->texture.nextInChain = NULL;
    bindingLayout->texture.multisampled = false;
    bindingLayout->texture.sampleType = WGPUTextureSampleType_BindingNotUsed;
    bindingLayout->texture.viewDimension = WGPUTextureViewDimension_Undefined;
}
