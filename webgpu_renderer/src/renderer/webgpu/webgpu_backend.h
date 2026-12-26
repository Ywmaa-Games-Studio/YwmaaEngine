#pragma once

#include "webgpu_renderer_plugin_main.h"
#include "resources/resource_types.h"
#include "webgpu_types.inl"

struct SHADER;
struct SHADER_UNIFORM;
struct FRAME_DATA;

b8 webgpu_renderer_backend_init(RENDERER_PLUGIN* plugin, const RENDERER_BACKEND_CONFIG* config, u8* out_window_render_target_count);
b8 webgpu_renderer_backend_post_device_init(WEBGPU_CONTEXT* context);
void webgpu_renderer_backend_shutdown(RENDERER_PLUGIN* plugin);
/** @brief Waits until the GPU is done. */
b8 webgpu_device_poll(WEBGPU_CONTEXT* context);
void webgpu_renderer_wait_idle(RENDERER_PLUGIN* plugin);
void webgpu_renderer_capabilities_get(RENDERER_PLUGIN* plugin, RHI_CAPABILITIES* out_caps);

void webgpu_renderer_backend_on_resized(RENDERER_PLUGIN* plugin, u16 width, u16 height);

b8 webgpu_renderer_backend_frame_begin(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data, b8 has_main_window);
b8 webgpu_renderer_backend_frame_end(RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data);
void webgpu_renderer_viewport_set(RENDERER_PLUGIN* plugin, Vector4 rect);
void webgpu_renderer_viewport_reset(RENDERER_PLUGIN* plugin);
void webgpu_renderer_scissor_set(RENDERER_PLUGIN* plugin, Vector4 rect);
void webgpu_renderer_scissor_reset(RENDERER_PLUGIN* plugin);
b8 webgpu_renderer_renderpass_begin(RENDERER_PLUGIN* plugin, RENDERPASS* pass, RENDER_TARGET* target);
b8 webgpu_renderer_renderpass_end(RENDERER_PLUGIN* plugin, RENDERPASS* pass);
void webgpu_renderer_renderpass_continue(RENDERER_PLUGIN* plugin, RENDERPASS* open_pass, RENDERPASS* pass, RENDER_TARGET* target);
RENDERPASS* webgpu_renderer_renderpass_get(RENDERER_PLUGIN* plugin, const char* name);

void webgpu_renderer_texture_create(RENDERER_PLUGIN* plugin, const u8* pixels, TEXTURE* texture);
void webgpu_renderer_texture_destroy(RENDERER_PLUGIN* plugin, TEXTURE* texture);
void webgpu_renderer_texture_retire(RENDERER_PLUGIN* plugin, TEXTURE* texture);
void webgpu_renderer_texture_create_writeable(RENDERER_PLUGIN* plugin, TEXTURE* t);
void webgpu_renderer_texture_resize(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 new_width, u32 new_height);
void webgpu_renderer_texture_write_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, const u8* pixels);
void webgpu_renderer_texture_read_data(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, void** out_memory);
b8 webgpu_renderer_texture_read_pixel_begin(RENDERER_PLUGIN* plugin, TEXTURE* t, u32 x, u32 y);
E_RHI_PIXEL_READ webgpu_renderer_texture_read_pixel_poll(RENDERER_PLUGIN* plugin, u8* out_rgba);
void webgpu_renderer_texture_transition(RENDERER_PLUGIN* plugin, TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state);

b8 webgpu_renderer_shader_create(RENDERER_PLUGIN* plugin, struct SHADER* shader, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char** stage_filenames, E_SHADER_STAGE* stages);
void webgpu_renderer_shader_destroy(RENDERER_PLUGIN* plugin, struct SHADER* s);

b8 webgpu_renderer_shader_init(RENDERER_PLUGIN* plugin, struct SHADER* shader);
b8 webgpu_renderer_shader_use(RENDERER_PLUGIN* plugin, struct SHADER* shader);
b8 webgpu_renderer_shader_variant_use(RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant);
E_RHI_SHADER_STATUS webgpu_renderer_shader_variant_prepare(RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant);
b8 webgpu_renderer_shader_bind_globals(RENDERER_PLUGIN* plugin, struct SHADER* s);
b8 webgpu_renderer_shader_bind_instance(RENDERER_PLUGIN* plugin, struct SHADER* s, u32 instance_id);
b8 webgpu_renderer_shader_apply_globals(RENDERER_PLUGIN* plugin, struct SHADER* s);
b8 webgpu_renderer_shader_apply_instance(RENDERER_PLUGIN* plugin, struct SHADER* s, b8 needs_update);
b8 webgpu_renderer_shader_instance_resources_acquire(RENDERER_PLUGIN* plugin, struct SHADER* s, TEXTURE_MAP** maps, u32* out_instance_id);
b8 webgpu_renderer_shader_instance_resources_release(RENDERER_PLUGIN* plugin, struct SHADER* s, u32 instance_id);
b8 webgpu_renderer_uniform_set(RENDERER_PLUGIN* plugin, struct SHADER* frontend_shader, struct SHADER_UNIFORM* uniform, const void* value);
b8 webgpu_shader_after_renderpass(RENDERER_PLUGIN* plugin, struct SHADER *shader);

RHI_SAMPLER webgpu_renderer_sampler_create(RENDERER_PLUGIN* plugin, const RHI_SAMPLER_DESC* desc);
void webgpu_renderer_sampler_destroy(RENDERER_PLUGIN* plugin, RHI_SAMPLER sampler);

b8 webgpu_renderpass_create(RENDERER_PLUGIN* plugin, const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass);
void webgpu_renderpass_destroy(RENDERER_PLUGIN* plugin, RENDERPASS* pass);

b8 webgpu_renderer_render_target_create(RENDERER_PLUGIN* plugin, u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target);
void webgpu_renderer_render_target_destroy(RENDERER_PLUGIN* plugin, RENDER_TARGET* target, b8 free_internal_memory);
void webgpu_renderer_render_target_retire(RENDERER_PLUGIN* plugin, RENDER_TARGET* target);

TEXTURE* webgpu_renderer_window_attachment_get(RENDERER_PLUGIN* plugin, u8 index);
b8 webgpu_renderer_window_picture_copy(RENDERER_PLUGIN* plugin, u8 index, u8 eye, struct RENDER_BUFFER* buffer, b8* out_is_bgra);
TEXTURE* webgpu_renderer_depth_attachment_get(RENDERER_PLUGIN* plugin, u8 index);
u8 webgpu_renderer_window_attachment_index_get(RENDERER_PLUGIN* plugin);
u8 webgpu_renderer_window_attachment_count_get(RENDERER_PLUGIN* plugin);

b8 webgpu_renderer_is_multithreaded(RENDERER_PLUGIN* plugin);
b8 webgpu_renderer_flag_enabled_get(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag);
void webgpu_renderer_flag_enabled_set(RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag, b8 enabled);

b8 webgpu_buffer_create_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);
void webgpu_buffer_destroy_internal(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);
b8 webgpu_buffer_resize(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 new_size);
b8 webgpu_buffer_bind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset);
b8 webgpu_buffer_unbind(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);
void* webgpu_buffer_map_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);
void webgpu_buffer_unmap_memory(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);
b8 webgpu_buffer_flush(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);
b8 webgpu_buffer_read(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory);
b8 webgpu_buffer_load_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data);
b8 webgpu_buffer_copy_range(RENDERER_PLUGIN* plugin, RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size);
b8 webgpu_buffer_draw(RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only);
b8 webgpu_renderer_draw_indexed_indirect(RENDERER_PLUGIN* plugin, RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride);

RHI_COMPUTE_PIPELINE webgpu_renderer_compute_pipeline_create(RENDERER_PLUGIN* plugin, const RHI_COMPUTE_PIPELINE_DESC* desc);
void webgpu_renderer_compute_pipeline_destroy(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline);
b8 webgpu_renderer_compute_dispatch(RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z);

b8 webgpu_renderer_light_grid_set(RENDERER_PLUGIN* plugin, const struct RENDER_LIGHT_GRID* grid);
b8 webgpu_renderer_instanced_cubes_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset);

void webgpu_renderer_gpu_timing_scope_begin(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope);
void webgpu_renderer_gpu_timing_scope_end(RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope);
b8 webgpu_renderer_gpu_timings_get(RENDERER_PLUGIN* plugin, RHI_GPU_FRAME_TIMINGS* out_timings);
