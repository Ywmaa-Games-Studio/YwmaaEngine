#pragma once

#include "renderer_types.inl"

struct SHADER;
struct SHADER_UNIFORM;
struct FRAME_DATA;
struct RENDER_GRAPH;

typedef struct RENDERER_SYSTEM_CONFIG {
    char* application_name;
    RENDERER_PLUGIN plugin;
} RENDERER_SYSTEM_CONFIG;

YAPI b8 renderer_system_init(u64* memory_requirement, void* state, void* config);
YAPI b8 renderer_post_device_init(void);
YAPI void renderer_system_shutdown(void* state);

YAPI void renderer_device_wait_idle(void);
/** @brief Waits for any in-flight Render Thread frame to finish and drains ready retired resources. */
YAPI void renderer_render_thread_flush(void);
/** @brief Returns true if the renderer is running in 1-frame overlapped Render Thread mode. */
YAPI b8 renderer_render_thread_is_overlapped(void);
YAPI const RHI_CAPABILITIES* renderer_device_capabilities_get(void);
/** @brief How textures of materials should be stored on this GPU: compressed, if it can and engine_texture_compression_set() allows it. */
YAPI E_TEXTURE_FORMAT renderer_texture_format_get(void);
YAPI b8 renderer_vram_budget_get(RHI_VRAM_BUDGET* out_budget);
YAPI struct RENDER_GRAPH* renderer_frame_graph_get(void);
YAPI void renderer_frame_stats_get(RENDERER_FRAME_STATS* out_stats);
/** @brief Returns the number of frames actually rendered and presented (excludes skipped resize frames). */
YAPI u64 renderer_frames_presented_get(void);
/** @brief Whether drawing the main window won't make the others wait: with VSync, only once the system wants its next picture. */
YAPI b8 renderer_main_window_ready(void);
/** @brief RENDERER_PLUGIN.window_begin; 0 also if the renderer can't draw into other windows. */
YAPI RENDER_TARGET* renderer_window_begin(PLATFORM_WINDOW window, u32 width, u32 height, RENDERPASS* pass);
YAPI void renderer_frame_stats_log(void);
/** @brief Adds to this frame's count of world objects uploaded to the GPU. */
YAPI void renderer_object_updates_add(u32 count);
/** @brief Counts drawn shadow cascades for this frame's stats. */
YAPI void renderer_shadow_draws_add(u32 count);
/**
 * @brief Goes up whenever a texture, texture map or geometry is created or destroyed. If it hasn't changed, whatever was
 * looked up from them (such as transparency or a bindless slot) is still right.
 */
YAPI u64 renderer_resources_revision_get(void);
/** @brief Opens/closes a GPU timestamp profiling scope (must be called outside any active renderpass). */
YAPI void renderer_gpu_timing_scope_begin(E_RHI_GPU_TIMING_SCOPE scope);
YAPI void renderer_gpu_timing_scope_end(E_RHI_GPU_TIMING_SCOPE scope);

YAPI E_RENDERER_BACKEND_API renderer_get_backend_api(void);
/** @brief The name of the plugin with this backend (core/plugin_loader.h), or 0. */
YAPI const char* renderer_plugin_name_get(E_RENDERER_BACKEND_API api);

YAPI void renderer_on_resized(u16 width, u16 height);

YAPI b8 renderer_draw_frame(RENDER_PACKET* packet, const struct FRAME_DATA* p_frame_data);

/**
 * @brief Sets the renderer viewport to the given rectangle. Must be done within a renderpass.
 *
 * @param rect The viewport rectangle to be set.
 */
YAPI void renderer_viewport_set(Vector4 rect);

/**
 * @brief Resets the viewport to the default, which matches the application window.
 * Must be done within a renderpass.
 */
YAPI void renderer_viewport_reset(void);

/**
 * @brief Sets the renderer scissor to the given rectangle. Must be done within a renderpass.
 *
 * @param rect The scissor rectangle to be set.
 */
YAPI void renderer_scissor_set(Vector4 rect);

/**
 * @brief Resets the scissor to the default, which matches the application window.
 * Must be done within a renderpass.
 */
YAPI void renderer_scissor_reset(void);

YAPI void renderer_texture_create(const u8* pixels, struct TEXTURE* texture);
YAPI void renderer_texture_destroy(struct TEXTURE* texture);

//START Without waiting for the Render Thread, see renderer/render_commands.h
/**
 * @brief Before the next picture, `target` gets the pixels and becomes `texture`, but keeps its ID. What it showed before goes
 * once nothing uses it.
 * @param pixels Has to stay until `done` is called, which can be on the Render Thread.
 */
YAPI void renderer_texture_replace_later(TEXTURE* target, const TEXTURE* texture, const u8* pixels, void (*done)(void* user), void* user);
/** @brief Frees the image of a texture that no picture uses any more: for render_retire_add(). The texture itself isn't needed after. */
YAPI void renderer_texture_free_unused(TEXTURE* texture);
/** @brief As renderer_geometry_create() for a new one. The vertices and indices have to stay until a render command that is added after this. */
YAPI b8 renderer_geometry_create_later(GEOMETRY* geometry, u32 vertex_size, u32 vertex_count, const void* vertices, u32 index_size, u32 index_count, const void* indices);
/** @brief As renderer_geometry_destroy(), for one that no picture uses any more. */
YAPI void renderer_geometry_free_unused(GEOMETRY* geometry);
/** @brief As renderer_renderbuffer_load_range(). The data has to stay until a render command that is added after this. */
YAPI void renderer_renderbuffer_load_range_later(RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data);
/** @brief As renderer_shader_instance_resources_release(), for one that no picture uses any more. */
YAPI b8 renderer_shader_instance_resources_free_unused(struct SHADER* s, u32 instance_id);
/** @brief Waits for the GPU and runs all that waits, before the systems for the GPU end. */
YAPI void renderer_retired_run_all(void);
/** @brief In turns without a picture: what is loaded meanwhile still goes to the GPU. @returns Whether something did. */
YAPI b8 renderer_idle_update(void);
//END Without waiting for the Render Thread

/**
 * @brief Creates a new writeable texture with no data written to it.
 *
 * @param t A pointer to the texture to hold the resources.
 */
YAPI void renderer_texture_create_writeable(TEXTURE* t);

/**
 * @brief Resizes a texture. There is no check at this level to see if the
 * texture is writeable. Internal resources are destroyed and re-created at
 * the new resolution. Data is lost and would need to be reloaded.
 *
 * @param t A pointer to the texture to be resized.
 * @param new_width The new width in pixels.
 * @param new_height The new height in pixels.
 */
YAPI void renderer_texture_resize(TEXTURE* t, u32 new_width, u32 new_height);

/**
 * @brief Writes the given data to the provided texture.
 *
 * @param t A pointer to the texture to be written to. NOTE: Must be a writeable texture.
 * @param offset The offset in bytes from the beginning of the data to be written.
 * @param size The number of bytes to be written.
 * @param pixels The raw image data to be written.
 */
YAPI void renderer_texture_write_data(TEXTURE* t, u32 offset, u32 size, const u8* pixels);

/**
 * @brief Reads the given data from the provided texture.
 *
 * @param t A pointer to the texture to be read from.
 * @param offset The offset in bytes from the beginning of the data to be read.
 * @param size The number of bytes to be read.
 * @param out_memory A pointer to a block of memory to write the read data to.
 */
YAPI void renderer_texture_read_data(TEXTURE* t, u32 offset, u32 size, void** out_memory);

/**
 * @brief Copies a pixel of a texture within the frame that is being recorded, outside of a renderpass. Nothing waits for it:
 * ask renderer_texture_read_pixel_poll in later frames. One at a time.
 *
 * @param t The texture to read from: a colour target with 4 channels, drawn to in this frame.
 * @param x The pixel x-coordinate.
 * @param y The pixel y-coordinate.
 * @return False if an earlier read was not handed out yet, or it failed.
 */
YAPI b8 renderer_texture_read_pixel_begin(TEXTURE* t, u32 x, u32 y);

/**
 * @brief Hands out the pixel once the GPU has copied it, usually one or two frames later. Never waits.
 *
 * @param out_rgba 4 bytes, only written if the result is RHI_PIXEL_READ_READY.
 */
YAPI E_RHI_PIXEL_READ renderer_texture_read_pixel_poll(u8* out_rgba);

/**
 * @brief Transitions a texture between portable RHI resource states.
 */
YAPI void renderer_texture_transition(TEXTURE* t, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state);

/**
 * @brief Makes a picture that a headset's compositor draws over the eyes, which is sharper than drawing it into them.
 *
 * @return False when not rendering in XR, or if the runtime can't.
 */
YAPI b8 renderer_xr_layer_create(u32 width, u32 height, u32* out_layer);
YAPI void renderer_xr_layer_destroy(u32 layer);
/**
 * @brief Copies a texture that shaders can read to the layer's picture, which stays until the next copy. Only within a frame,
 * outside of renderpasses, and once per frame. The texture has the layer's size, 4 channels, and colours that are ready for the display.
 */
YAPI b8 renderer_xr_layer_copy(u32 layer, TEXTURE* source);
/**
 * @brief Shows the layer in the current frame, in both eyes. It can be called several times, for several places.
 *
 * @return False if it can't be shown, such as when there are too many.
 */
YAPI b8 renderer_xr_layer_show(u32 layer, const RENDERER_XR_LAYER* placement);

/** @brief The next size of a buffer that needs more space: twice as large, or more if that isn't enough. 0 if max_size is too small. */
YAPI u64 renderer_buffer_grown_size(u64 size, u64 needed, u64 max_size);
/** @brief Only between frames, as the buffers of all geometries may have to grow for it. */
YAPI b8 renderer_geometry_create(GEOMETRY* geometry, u32 vertex_size, u32 vertex_count, const void* vertices, u32 index_size, u32 index_count, const void* indices);
YAPI void renderer_geometry_destroy(GEOMETRY* geometry);

/**
 * @brief Draws the given geometry. Should only be called inside a renderpass, within a frame.
 *
 * @param data The render data of the geometry to be drawn.
 */
YAPI void renderer_geometry_draw(GEOMETRY_RENDER_DATA* data);

/**
 * @brief Returns the uploaded index count for a geometry (0 if invalid or non-indexed).
 */
YAPI u32 renderer_geometry_index_count_get(GEOMETRY* geometry);

/**
 * @brief Binds geometry vertex/index buffers and executes one indexed indirect draw from indirect_buffer at indirect_offset.
 */
YAPI b8 renderer_geometry_draw_indirect(GEOMETRY_RENDER_DATA* data, RENDER_BUFFER* indirect_buffer, u64 indirect_offset);

/**
 * @brief Returns Multi-Draw Indirect offset parameters within the shared vertex/index buffers.
 */
YAPI b8 renderer_geometry_mdi_info_get(GEOMETRY* geometry, u32* out_index_count, u32* out_first_index, i32* out_vertex_offset);

/** @brief The buffer with the vertices of all geometry, for compute shaders that change them. */
YAPI RENDER_BUFFER* renderer_geometry_vertex_buffer_get(void);

/**
 * @brief Binds the shared object vertex and index buffers at offset 0 for Multi-Draw Indirect.
 */
YAPI b8 renderer_geometry_bind_shared_buffers(void);

/**
 * @brief Brings the backend's copy of the world objects up to date (optional fast path). Call it outside a renderpass,
 * before the draws below, which select their object with each command's first_instance.
 */
YAPI b8 renderer_mdi_objects_update(RENDERPASS* pass, const RHI_MDI_OBJECT* objects, u32 object_count, u64 revision);

/** @brief Makes these the point lights of the world shader in this frame. Call it outside a renderpass, before drawing. */
YAPI b8 renderer_light_grid_set(const struct RENDER_LIGHT_GRID* grid);

/** @brief Uploads what changed in the values of the materials, for multi-draw. Call it outside a renderpass, before drawing. */
YAPI b8 renderer_material_buffer_update(const struct RENDER_MATERIAL_BUFFER* materials);

/** @brief The number by which shaders find a texture with multi-draw, or 0 if the backend doesn't draw that way. */
YAPI u32 renderer_texture_number_get(const struct TEXTURE_MAP* map);

/**
 * @brief Issues one bindless Multi-Draw Indirect call per range for world objects that aren't see-through (optional fast
 * path). It draws all of them or, when it returns false, none.
 *
 * @param count_buffer Optional: the GPU reads the number of draws from it, up to draw_count. Devices that can't do that
 * run all draw_count commands, so the unused ones must have no instances.
 */
YAPI b8 renderer_mdi_world_draw(
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_DRAW_RANGE* ranges,
    u32 range_count);

/**
 * @brief Issues one Multi-Draw Indirect call per batch of shadow casters (optional fast path). count_buffer works as above.
 */
YAPI b8 renderer_mdi_shadow_draw(
    RENDERPASS* pass,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count);

/**
 * @brief Draws instanced cubes driven by a GPU indirect command buffer (works on Vulkan and WebGPU).
 */
YAPI b8 renderer_instanced_cubes_draw(
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset);

/**
 * @brief Begins the given renderpass.
 *
 * @param pass A pointer to the renderpass to begin.
 * @param target A pointer to the render target to be used.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderpass_begin(RENDERPASS* pass, RENDER_TARGET* target);

/**
 * @brief Ends the given renderpass.
 *
 * @param pass A pointer to the renderpass to end.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderpass_end(RENDERPASS* pass);

/**
 * @brief Keeps the next renderpass open when it is ended, so that the one after it can continue in it instead of
 * storing the images and loading them again, which is slow on phones. That only happens if both have the same
 * textures. What the second pass clears must not have been drawn to yet, because it isn't cleared again.
 * Nothing that can't run inside a renderpass may happen between the two.
 */
void renderer_renderpass_keep_open(void);

/** @brief Really ends a renderpass that was kept open, if no other pass continued it. */
void renderer_renderpass_close(void);

/**
 * @brief Creates internal shader resources using the provided parameters.
 *
 * @param s A pointer to the shader.
 * @param config A constant pointer to the shader config.
 * @param pass A pointer to the renderpass to be associated with the shader.
 * @param stage_count The total number of stages.
 * @param stage_filenames An array of shader stage filenames to be loaded. Should align with stages array.
 * @param stages A array of shader_stages indicating what render stages (vertex, fragment, etc.) used in this shader.
 * @return b8 True on success; otherwise false.
 */
YAPI b8 renderer_shader_create(struct SHADER* s, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char** stage_filenames, E_SHADER_STAGE* stages);

/**
 * @brief Destroys the given shader and releases any resources held by it.
 * @param s A pointer to the shader to be destroyed.
 */
YAPI void renderer_shader_destroy(struct SHADER* s);

/**
 * @brief Initializes a configured shader. Will be automatically destroyed if this step fails.
 * Must be done after vulkan_shader_create().
 *
 * @param s A pointer to the shader to be initialized.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_init(struct SHADER* s);

/**
 * @brief Uses the given shader, activating it for updates to attributes, uniforms and such,
 * and for use in draw calls.
 *
 * @param s A pointer to the shader to be used.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_use(struct SHADER* s);

/**
 * @brief Draws with a variant of the shader in use from now on, see E_SHADER_VARIANT. Go back to 0 afterwards.
 * @return False if it can't be made. Then nothing changes.
 */
YAPI b8 renderer_shader_variant_use(struct SHADER* s, u32 variant);

/**
 * @brief Starts making a variant of a shader, and says how far it is. See SHADER_CONFIG.is_async.
 */
YAPI E_RHI_SHADER_STATUS renderer_shader_variant_prepare(struct SHADER* s, u32 variant);

/**
 * @brief Makes what multi-draw needs for a shader, so that a mistake in it shows before something is drawn with it.
 * @param shader Its WGSL, for shader_source_load(). With is_shadow, the one for shadows, which has only the variant SHADER_VARIANT_CUTOUT.
 * @return False if the shader is wrong. True without device support, then it is drawn in another way.
 */
YAPI b8 renderer_mdi_shader_prepare(RENDERPASS* pass, const char* shader, u32 variant, b8 is_shadow);
/** @brief Destroys what multi-draw made for a shader. The GPU has to be done with it. */
YAPI void renderer_mdi_shader_release(const char* shader);

/**
 * @brief Binds global resources for use and updating.
 *
 * @param s A pointer to the shader whose globals are to be bound.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_bind_globals(struct SHADER* s);

/**
 * @brief Binds instance resources for use and updating.
 *
 * @param s A pointer to the shader whose instance resources are to be bound.
 * @param instance_id The identifier of the instance to be bound.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_bind_instance(struct SHADER* s, u32 instance_id);

/**
 * @brief Applies global data to the uniform buffer.
 *
 * @param s A pointer to the shader to apply the global data for.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_apply_globals(struct SHADER* s);

/**
 * @brief Applies data for the currently bound instance.
 *
 * @param s A pointer to the shader to apply the instance data for.
 * @param needs_update Indicates if the shader uniforms need to be updated or just bound.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_apply_instance(struct SHADER* s, b8 needs_update);

/**
 * @brief Acquires internal instance-level resources and provides an instance id.
 *
 * @param s A pointer to the shader to acquire resources from.
 * @param maps An array of texture map pointers. Must be one per texture in the instance.
 * @param out_instance_id A pointer to hold the new instance identifier.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_instance_resources_acquire(struct SHADER* s, TEXTURE_MAP** maps, u32* out_instance_id);

/**
 * @brief Releases internal instance-level resources for the given instance id.
 *
 * @param s A pointer to the shader to release resources from.
 * @param instance_id The instance identifier whose resources are to be released.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_shader_instance_resources_release(struct SHADER* s, u32 instance_id);

/**
 * @brief Sets the uniform of the given shader to the provided value.
 *
 * @param s A ponter to the shader.
 * @param uniform A constant pointer to the uniform.
 * @param value A pointer to the value to be set.
 * @return b8 True on success; otherwise false.
 */
YAPI b8 renderer_shader_uniform_set(struct SHADER* s, struct SHADER_UNIFORM* uniform, const void* value);

YAPI b8 renderer_shader_after_renderpass(struct SHADER* s);

YAPI RHI_SAMPLER renderer_sampler_create(const RHI_SAMPLER_DESC* desc);
YAPI void renderer_sampler_destroy(RHI_SAMPLER sampler);

/**
 * @brief Acquires internal resources for the given texture map.
 *
 * @param map A pointer to the texture map to obtain resources for.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_texture_map_resources_acquire(struct TEXTURE_MAP* map);

/**
 * @brief Releases internal resources for the given texture map.
 *
 * @param map A pointer to the texture map to release resources from.
 */
YAPI void renderer_texture_map_resources_release(struct TEXTURE_MAP* map);

/**
 * @brief Creates a new render target using the provided data.
 *
 * @param attachment_count The number of attachments.
 * @param attachments An array of attachments.
 * @param renderpass A pointer to the renderpass the render target is associated with.
 * @param width The width of the render target in pixels.
 * @param height The height of the render target in pixels.
 * @param out_target A pointer to hold the newly created render target.
 */
YAPI void renderer_render_target_create(u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target);

/**
 * @brief Destroys the provided render target.
 *
 * @param target A pointer to the render target to be destroyed.
 * @param free_internal_memory Indicates if internal memory should be freed.
 */
YAPI void renderer_render_target_destroy(RENDER_TARGET* target, b8 free_internal_memory);

/**
 * @brief Attempts to get the window render target at the given index.
 *
 * @param index The index of the attachment to get. Must be within the range of window render target count.
 * @return A pointer to a texture attachment if successful; otherwise 0.
 */
YAPI TEXTURE* renderer_window_attachment_get(u8 index);

/**
 * @brief Returns a pointer to the main depth texture target.
 *
 * @param index The index of the attachment to get. Must be within the range of window render target count.
 * @return A pointer to a texture attachment if successful; otherwise 0.
 */
YAPI TEXTURE* renderer_depth_attachment_get(u8 index);
/**
 * @brief Prepares a copy of a depth attachment for a shader to read. Backends tell textures apart by ID, which the
 * window's have none of, and by generation, which they count up for every depth attachment they create.
 */
void renderer_depth_texture_copy(TEXTURE* copy, const TEXTURE* depth, u32 id);
/** @brief What the passes of authors over the whole picture are drawn in (renderer/picture_effects.h). Makes it on first use, 0 if that fails. */
RENDERPASS* renderer_picture_pass_get(b8 is_light_stage);
/** @brief Before creating a texture that is drawn per eye: gives it a layer for each eye in XR, and none otherwise. */
void renderer_eye_layers_set(TEXTURE* texture);

/**
 * @brief Gets what the world is seen from in the picture that is being drawn, which in a headset is both eyes.
 *
 * @return 0 if the frame doesn't show a world.
 */
const RENDER_EYES* renderer_world_eyes_get(void);

/**
 * @brief Gets the matrices that the camera of the world had in the last frame. In a headset, the tracking space's origin is there.
 *
 * @return True if the frame showed a world.
 */
YAPI b8 renderer_camera_matrices_get(Matrice4* out_view, Matrice4* out_projection);

/**
 * @brief Returns a pointer to the HDR floating-point color render target for the given attachment index.
 *
 * @param index The index of the attachment to get. Must be within the range of window render target count.
 * @return A pointer to the HDR texture attachment if successful; otherwise 0.
 */
YAPI TEXTURE* renderer_hdr_attachment_get(u8 index);

/**
 * @brief The target of a view's pass for an output: an image of the window, or what a camera texture is drawn with
 * (renderer/camera_texture.h). Sets the pass's render area to its size, so call it right before the pass begins.
 * @return 0 if there is none.
 */
RENDER_TARGET* renderer_pass_target_get(RENDERPASS* pass, u64 output_index);
/** @brief Which part of buffers with a part for each image of the window belongs to this frame. The output can be a camera texture's. */
u32 renderer_frame_slot_get(u64 output_index);

/**
 * @brief Returns the current window attachment index.
 */
YAPI u8 renderer_window_attachment_index_get(void);

/**
 * @brief Returns the number of attachments required for window-based render targets.
 */
YAPI u8 renderer_window_attachment_count_get(void);

/**
 * @brief Creates a new renderpass.
 * @param config A constant pointer to the configuration to be used when creating the renderpass.
 * @param out_renderpass A pointer to the generic renderpass.
 */
YAPI b8 renderer_renderpass_create(const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass);

/**
 * @brief Destroys the given renderpass.
 *
 * @param pass A pointer to the renderpass to be destroyed.
 */
YAPI void renderer_renderpass_destroy(RENDERPASS* pass);

/**
 * @brief Indicates if the renderer is capable of multi-threading.
 */
YAPI b8 renderer_is_multithreaded(void);

/**
 * @brief Indicates if the provided renderer flag is enabled. If multiple
 * flags are passed, all must be set for this to return true.
 *
 * @param flag The flag to be checked.
 * @return True if the flag(s) set; otherwise false.
 */
YAPI b8 renderer_flag_enabled_get(RENDERER_CONFIG_FLAGS flag);
/**
 * @brief Sets whether the included flag(s) are enabled or not. If multiple flags
 * are passed, multiple are set at once.
 *
 * @param flag The flag to be checked.
 * @param enabled Indicates whether or not to enable the flag(s).
 */
YAPI void renderer_flag_enabled_set(RENDERER_CONFIG_FLAGS flag, b8 enabled);

/**
 * @brief Creates a new RENDER_BUFFER to hold data for a given purpose/use. Backed by a
 * renderer-backend-specific buffer resource.
 *
 * @param type The type of buffer, indicating it's use (i.e. vertex/index data, uniforms, etc.)
 * @param total_size The total size in bytes of the buffer.
 * @param use_freelist Indicates if the buffer should use a freelist to track allocations.
 * @param out_buffer A pointer to hold the newly created buffer.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_create(E_RENDERBUFFER_TYPE type, u64 total_size, b8 use_freelist, RENDER_BUFFER* out_buffer);

/**
 * @brief Destroys the given RENDER_BUFFER.
 *
 * @param buffer A pointer to the buffer to be destroyed.
 */
YAPI void renderer_renderbuffer_destroy(RENDER_BUFFER* buffer);

/**
 * @brief Binds the given buffer at the provided offset.
 *
 * @param buffer A pointer to the buffer to bind.
 * @param offset The offset in bytes from the beginning of the buffer.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_bind(RENDER_BUFFER* buffer, u64 offset);

/**
 * @brief Unbinds the given buffer.
 *
 * @param buffer A pointer to the buffer to be unbound.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_unbind(RENDER_BUFFER* buffer);

/**
 * @brief Maps memory from the given buffer in the provided range to a block of memory and returns it.
 * This memory should be considered invalid once unmapped.
 * @param buffer A pointer to the buffer to map.
 * @param offset The number of bytes from the beginning of the buffer to map.
 * @param size The amount of memory in the buffer to map.
 * @returns A mapped block of memory. Freed and invalid once unmapped.
 */
YAPI void* renderer_renderbuffer_map_memory(RENDER_BUFFER* buffer, u64 offset, u64 size);

/**
 * @brief Unmaps memory from the given buffer in the provided range to a block of memory.
 * This memory should be considered invalid once unmapped.
 * @param buffer A pointer to the buffer to unmap.
 * @param offset The number of bytes from the beginning of the buffer to unmap.
 * @param size The amount of memory in the buffer to unmap.
 */
YAPI void renderer_renderbuffer_unmap_memory(RENDER_BUFFER* buffer, u64 offset, u64 size);

/**
 * @brief Flushes buffer memory at the given range. Should be done after a write.
 * @param buffer A pointer to the buffer to unmap.
 * @param offset The number of bytes from the beginning of the buffer to flush.
 * @param size The amount of memory in the buffer to flush.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_flush(RENDER_BUFFER* buffer, u64 offset, u64 size);

/**
 * @brief Reads memory from the provided buffer at the given range to the output variable.
 * @param buffer A pointer to the buffer to read from.
 * @param offset The number of bytes from the beginning of the buffer to read.
 * @param size The amount of memory in the buffer to read.
 * @param out_memory A pointer to a block of memory to read to. Must be of appropriate size.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_read(RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory);

/**
 * @brief Resizes the given buffer to new_total_size. new_total_size must be
 * greater than the current buffer size. Data from the old internal buffer is copied
 * over.
 *
 * @param buffer A pointer to the buffer to be resized.
 * @param new_total_size The new size in bytes. Must be larger than the current size.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_resize(RENDER_BUFFER* buffer, u64 new_total_size);

/**
 * @brief Attempts to allocate memory from the given buffer. Should only be used on
 * buffers that were created with use_freelist = true.
 *
 * @param buffer A pointer to the buffer to be allocated from.
 * @param size The size in bytes to allocate.
 * @param out_offset A pointer to hold the offset in bytes of the allocation from the beginning of the buffer.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_allocate(RENDER_BUFFER* buffer, u64 size, u64* out_offset);

/**
 * @brief Frees memory from the given buffer.
 *
 * @param buffer A pointer to the buffer to be freed from.
 * @param size The size in bytes to free.
 * @param offset The offset in bytes from the beginning of the buffer to free.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_free(RENDER_BUFFER* buffer, u64 size, u64 offset);

/**
 * @brief Loads provided data into the specified rage of the given buffer.
 *
 * @param buffer A pointer to the buffer to load data into.
 * @param offset The offset in bytes from the beginning of the buffer.
 * @param size The size of the data in bytes to be loaded.
 * @param data The data to be loaded.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_load_range(RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data);

/**
 * @brief Copies data in the specified rage fron the source to the destination buffer.
 *
 * @param source A pointer to the source buffer to copy data from.
 * @param source_offset The offset in bytes from the beginning of the source buffer.
 * @param dest A pointer to the destination buffer to copy data to.
 * @param dest_offset The offset in bytes from the beginning of the destination buffer.
 * @param size The size of the data in bytes to be copied.
 * @returns True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_copy_range(RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size);

/**
 * @brief Attempts to draw the contents of the provided buffer at the given offset
 * and element count. Only meant to be used with vertex and index buffers.
 *
 * @param buffer A pointer to the buffer to be drawn.
 * @param offset The offset in bytes from the beginning of the buffer.
 * @param element_count The number of elements to be drawn.
 * @param bind_only Only bind the buffer, but don't draw.
 * @return True on success; otherwise false.
 */
YAPI b8 renderer_renderbuffer_draw(RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only);

/**
 * @brief Issues indexed indirect draws sourced from a RENDERBUFFER_TYPE_INDIRECT buffer.
 */
YAPI b8 renderer_draw_indexed_indirect(RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride);

/**
 * @brief Creates a portable compute pipeline from a shader file (<base>.wgsl), shared by all backends.
 */
YAPI RHI_COMPUTE_PIPELINE renderer_compute_pipeline_create(const RHI_COMPUTE_PIPELINE_DESC* desc);

/**
 * @brief Destroys a compute pipeline handle created by renderer_compute_pipeline_create.
 */
YAPI void renderer_compute_pipeline_destroy(RHI_COMPUTE_PIPELINE pipeline);

/**
 * @brief Records a compute dispatch outside of any active renderpass.
 */
YAPI b8 renderer_compute_dispatch(RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z);

/**
 * @brief Object count (instanced cubes + scene geometries) at which automatic culling switches from CPU to compute + Hi-Z.
 * 10k instances is break-even; 25k is a clear win even on an integrated GPU.
 */
#define RENDERER_AUTO_GPU_CULL_MIN_INSTANCES 25000u

/**
 * @brief The same, for scene geometries drawn with one multi-draw (Vulkan). From 1000 the GPU wins on PC and phone.
 * Below that it depends on how much is hidden: 400 boxes are faster with Hi-Z on phone and Quest, Sponza with 401 is not.
 * Without multi-draw (WebGPU) every geometry still needs its own draw call, so culling on the CPU stays faster.
 */
#define RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES 1000u

/**
 * @brief The same, where the CPU's way uses faster single draws (RHI_CAPABILITIES.prefers_single_draws). On a Quest 3S these win
 * with 2000 boxes, and the GPU does with 3000.
 */
#define RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES_SINGLE_DRAWS 2001u

/** @brief Runtime graphics feature toggles and post-processing tuning parameters. */
typedef struct RENDERER_GRAPHICS_SETTINGS {
    b8 sky_enabled;  // false = not drawn, but the scene keeps its light
    b8 shadows_enabled;
    b8 shadow_lag_enabled;  // true = distant shadows may show moving objects up to 3 frames late, which is faster
    b8 debug_shadow_cascades;
    b8 bloom_enabled;
    b8 ibl_enabled;
    b8 culling_auto;  // true = gpu_culling_enabled and hiz_occlusion_enabled are chosen from the workload
    b8 gpu_culling_enabled;
    b8 hiz_occlusion_enabled;
    b8 bindless_mdi_enabled;
    u32 xr_foveation;  // less detail at the edge of view in VR, where lenses blur anyway: 0 = off, 1 = low, 2 = medium, 3 = high
    u32 antialiasing;  // smooths edges: 0 = off, 1 = FXAA
    b8 ambient_occlusion_enabled;  // darkens corners and gaps, which light from all around reaches less
    f32 ibl_intensity;
    u32 tonemap_mode;       // 0 = ACES Filmic, 1 = Reinhard, 2 = Off (Passthrough)
    u32 cube_stress_count;  // 0 = off, up to 1,000,000 instanced cubes
    f32 tonemap_exposure;
    f32 tonemap_gamma;
    f32 bloom_threshold;
    f32 bloom_knee;
    f32 bloom_intensity;
} RENDERER_GRAPHICS_SETTINGS;

YAPI RENDERER_GRAPHICS_SETTINGS renderer_graphics_settings_default(void);
/**
 * @brief If culling_auto is set, picks CPU culling or compute + Hi-Z culling from the workload. Manual choices are kept.
 * @param scene Totals of the visible scene. Can be null if no scene is loaded.
 * @param caps What the renderer can do. Can be null if unknown.
 */
YAPI void renderer_graphics_settings_resolve_culling(RENDERER_GRAPHICS_SETTINGS* settings, const SCENE_ANALYSIS* scene, const RHI_CAPABILITIES* caps);
/**
 * @brief Whether the scene is drawn with multi-draw. While culling_auto is set and the CPU culls, GPUs that prefer single draws
 * (RHI_CAPABILITIES.prefers_single_draws) get those. GPU culling keeps multi-draw, and so does culling chosen by hand.
 */
YAPI b8 renderer_graphics_settings_multi_draw(const RENDERER_GRAPHICS_SETTINGS* settings, const RHI_CAPABILITIES* caps);
/** @brief Tells the renderer what the current scene contains, and updates the automatic choices. Called every frame by the render scene. */
YAPI void renderer_scene_analysis_set(const SCENE_ANALYSIS* scene);
YAPI SCENE_ANALYSIS renderer_scene_analysis_get(void);
YAPI RENDERER_GRAPHICS_SETTINGS renderer_graphics_settings_get(void);
YAPI void renderer_graphics_settings_set(const RENDERER_GRAPHICS_SETTINGS* settings);
/** @brief Goes up when the settings are set. */
YAPI u64 renderer_graphics_settings_revision_get(void);
