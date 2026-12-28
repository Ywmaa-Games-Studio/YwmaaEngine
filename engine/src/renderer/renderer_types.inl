#pragma once

#include "defines.h"
#include "math/math_types.h"
#include "resources/resource_types.h"
#include "memory/freelist.h"
#include "renderer/render_device.h"
#include "platform/platform.h"

struct SHADER;
struct SHADER_UNIFORM;
struct FRAME_DATA;
struct RENDER_LIGHT_GRID;
struct RENDER_MATERIAL_BUFFER;

typedef enum E_RENDERER_BACKEND_API {
    RENDERER_BACKEND_API_VULKAN,
    RENDERER_BACKEND_API_WEBGPU,

    RENDERER_BACKEND_API_UNKNOWN
} E_RENDERER_BACKEND_API;

typedef struct MATERIAL_SHADER_GLOBAL_UBO {
    Matrice4 projection;   // 64 bytes
    Matrice4 view;         // 64 bytes
    Matrice4 m_reserved0;  // 64 bytes, reserved for future use
    Matrice4 m_reserved1;  // 64 bytes, reserved for future use
} MATERIAL_SHADER_GLOBAL_UBO;

typedef struct MATERIAL_SHADER_INSTANCE_UBO {
    Vector4 diffuse_color;  // 16 bytes
    Vector4 v_reserved0;    // 16 bytes, reserved for future use
    Vector4 v_reserved1;    // 16 bytes, reserved for future use
    Vector4 v_reserved2;    // 16 bytes, reserved for future use
    // works with vulkan but exceeds the 256 bytes limit in webgpu
//    Matrice4 m_reserved0;    // 64 bytes, reserved for future use
//    Matrice4 m_reserved1;    // 64 bytes, reserved for future use
//    Matrice4 m_reserved2;    // 64 bytes, reserved for future use
} MATERIAL_SHADER_INSTANCE_UBO;

/**
 * @brief uniform buffer object for the ui shader.
 */
typedef struct UI_SHADER_GLOBAL_UBO {
    Matrice4 projection;   // 64 bytes
    Matrice4 view;         // 64 bytes
    Matrice4 m_reserved0;  // 64 bytes, reserved for future use
    Matrice4 m_reserved1;  // 64 bytes, reserved for future use
} UI_SHADER_GLOBAL_UBO;

/**
 * @brief ui material instance uniform buffer object for the ui shader.
 */
typedef struct UI_SHADER_INSTANCE_UBO {
    Vector4 diffuse_color;  // 16 bytes
    Vector4 v_reserved0;    // 16 bytes, reserved for future use
    Vector4 v_reserved1;    // 16 bytes, reserved for future use
    Vector4 v_reserved2;    // 16 bytes, reserved for future use
    // works with vulkan but exceeds the 256 bytes limit in webgpu
//    Matrice4 m_reserved0;    // 64 bytes, reserved for future use
//    Matrice4 m_reserved1;    // 64 bytes, reserved for future use
//    Matrice4 m_reserved2;    // 64 bytes, reserved for future use
} UI_SHADER_INSTANCE_UBO;

typedef struct GEOMETRY_RENDER_DATA {
    Matrice4 model;
    GEOMETRY* geometry;
    /** @brief 0 for the default one. Pass it through material_system_drawn_get(). */
    MATERIAL* material;
    u32 unique_id;
} GEOMETRY_RENDER_DATA;

typedef enum E_RENDERER_DEBUG_VIEW_MODE {
    RENDERER_VIEW_MODE_DEFAULT = 0,
    RENDERER_VIEW_MODE_LIGHTING = 1,
    RENDERER_VIEW_MODE_NORMALS = 2
} E_RENDERER_DEBUG_VIEW_MODE;

typedef enum E_RENDER_TARGET_ATTACHMENT_TYPE {
    RENDER_TARGET_ATTACHMENT_TYPE_COLOR = 0x1,
    RENDER_TARGET_ATTACHMENT_TYPE_DEPTH = 0x2,
    RENDER_TARGET_ATTACHMENT_TYPE_STENCIL = 0x4
} E_RENDER_TARGET_ATTACHMENT_TYPE;

typedef enum E_RENDER_TARGET_ATTACHMENT_SOURCE {
    RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT = 0x1,
    RENDER_TARGET_ATTACHMENT_SOURCE_VIEW = 0x2
} E_RENDER_TARGET_ATTACHMENT_SOURCE;

typedef enum E_RENDER_TARGET_ATTACHMENT_LOAD_OPERATION {
    RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE = 0x0,
    RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_LOAD = 0x1
} E_RENDER_TARGET_ATTACHMENT_LOAD_OPERATION;

typedef enum E_RENDER_TARGET_ATTACHMENT_STORE_OPERATION {
    RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE = 0x0,
    RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE = 0x1
} E_RENDER_TARGET_ATTACHMENT_STORE_OPERATION;

typedef struct RENDER_TARGET_ATTACHMENT_CONFIG {
    E_RENDER_TARGET_ATTACHMENT_TYPE type;
    E_RENDER_TARGET_ATTACHMENT_SOURCE source;
    E_RENDER_TARGET_ATTACHMENT_LOAD_OPERATION load_operation;
    E_RENDER_TARGET_ATTACHMENT_STORE_OPERATION store_operation;
    b8 present_after;
    b8 is_hdr;
} RENDER_TARGET_ATTACHMENT_CONFIG;

typedef struct RENDER_TARGET_CONFIG {
    u8 attachment_count;
    RENDER_TARGET_ATTACHMENT_CONFIG* attachments;
} RENDER_TARGET_CONFIG;

/** @brief RENDER_TARGET_ATTACHMENT.layer: what each eye sees goes to its own layer. */
#define RENDER_TARGET_LAYER_PER_EYE 0xFFFFFFFFu

typedef struct RENDER_TARGET_ATTACHMENT {
    E_RENDER_TARGET_ATTACHMENT_TYPE type;
    E_RENDER_TARGET_ATTACHMENT_SOURCE source;
    E_RENDER_TARGET_ATTACHMENT_LOAD_OPERATION load_operation;
    E_RENDER_TARGET_ATTACHMENT_STORE_OPERATION store_operation;
    b8 present_after;
    b8 is_hdr;
    struct TEXTURE* texture;
    /** @brief The layer to draw to, for a TEXTURE_TYPE_2D_ARRAY. In a pass for both XR eyes RENDER_TARGET_LAYER_PER_EYE. */
    u32 layer;
} RENDER_TARGET_ATTACHMENT;

/** @brief Represents a render target, which is used for rendering to a texture or set of textures. */
typedef struct RENDER_TARGET {
    /** @brief Indicates if this render target should be updated on window resize. */
    b8 sync_to_window_size;
    /** @brief The number of attachments */
    u8 attachment_count;
    /** @brief An array of attachments. */
    struct RENDER_TARGET_ATTACHMENT* attachments;
    /** @brief The renderer API internal framebuffer object. */
    void* internal_framebuffer;
} RENDER_TARGET;

/**
 * @brief The types of clearing to be done on a renderpass.
 * Can be combined together for multiple clearing functions.
 */
typedef enum E_RENDERPASS_CLEAR_FLAG {
    /** @brief No clearing should be done. */
    RENDERPASS_CLEAR_NONE_FLAG = 0x0,
    /** @brief Clear the color buffer. */
    RENDERPASS_CLEAR_COLOR_BUFFER_FLAG = 0x1,
    /** @brief Clear the depth buffer. */
    RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG = 0x2,
    /** @brief Clear the stencil buffer. */
    RENDERPASS_CLEAR_STENCIL_BUFFER_FLAG = 0x4
} E_RENDERPASS_CLEAR_FLAG;

typedef struct RENDERPASS_CONFIG {
    /** @brief The name of this renderpass. */
    const char* name;
    f32 depth;
    u32 stencil;
    /** @brief The current render area of the renderpass. */
    Vector4 render_area;
    /** @brief The clear color used for this renderpass. */
    Vector4 clear_color;

    /** @brief The clear flags for this renderpass. */
    u8 clear_flags;

    /** @brief The number of render targets created according to the render target config. */
    u8 render_target_count;
    /** @brief The render target configuration. */
    RENDER_TARGET_CONFIG target;
    /**
     * @brief Draws a picture for each eye in XR, into textures with a layer for each.
     * Passes that draw to the window's textures always do.
     */
    b8 per_eye;
} RENDERPASS_CONFIG;

/**
 * @brief Represents a generic renderpass.
 */
typedef struct RENDERPASS {
    /** @brief The id of the renderpass */
    u16 id;

    char* name;

    /** @brief The current render area of the renderpass. */
    Vector4 render_area;
    /** @brief The clear color used for this renderpass. */
    Vector4 clear_color;

    /** @brief The clear flags for this renderpass. */
    u8 clear_flags;
    /** @brief The number of render targets for this renderpass. */
    u8 render_target_count;
    /** @brief An array of render targets used by this renderpass. */
    RENDER_TARGET* targets;
    /** @brief How many eyes each draw call is for: 1, or 2 for passes in XR that are per eye. Shaders tell them apart by view_index. */
    u8 eye_count;

    /** @brief Internal renderpass data */
    void* internal_data;
} RENDERPASS;

typedef enum E_RENDERBUFFER_TYPE {
    /** @brief Buffer is use is unknown. Default, but usually invalid. */
    RENDERBUFFER_TYPE_UNKNOWN,
    /** @brief Buffer is used for vertex data. */
    RENDERBUFFER_TYPE_VERTEX,
    /** @brief Buffer is used for index data. */
    RENDERBUFFER_TYPE_INDEX,
    /** @brief Buffer is used for uniform data. */
    RENDERBUFFER_TYPE_UNIFORM,
    /** @brief Buffer is used for staging purposes (i.e. from host-visible to device-local memory) */
    RENDERBUFFER_TYPE_STAGING,
    /** @brief Buffer is used for reading purposes (i.e copy to from device local, then read) */
    RENDERBUFFER_TYPE_READ,
    /** @brief Buffer is used for data storage. */
    RENDERBUFFER_TYPE_STORAGE,
    /** @brief Buffer holds indirect draw/dispatch commands. */
    RENDERBUFFER_TYPE_INDIRECT,
    /** @brief Vertex data rewritten every frame: host-visible, so loads skip the staging copy. Keep a region per frame in flight. */
    RENDERBUFFER_TYPE_VERTEX_DYNAMIC,
    /** @brief The same for index data. */
    RENDERBUFFER_TYPE_INDEX_DYNAMIC
} E_RENDERBUFFER_TYPE;

/** @brief Portable 20-byte indexed indirect draw command matching VkDrawIndexedIndirectCommand and WebGPU. */
typedef struct RHI_DRAW_INDEXED_INDIRECT_COMMAND {
    u32 index_count;
    u32 instance_count;
    u32 first_index;
    i32 vertex_offset;
    u32 first_instance;
} RHI_DRAW_INDEXED_INDIRECT_COMMAND;

typedef struct RENDER_BUFFER {
    /** @brief The type of buffer, which typically determines its use. */
    E_RENDERBUFFER_TYPE type;
    /** @brief The total size of the buffer in bytes. */
    u64 total_size;
    /** @brief The amount of memory required to store the freelist. 0 if not used. */
    u64 freelist_memory_requirement;
    /** @brief The buffer freelist, if used. */
    FREELIST buffer_freelist;
    /** @brief The freelist memory block, if needed. */
    void* freelist_block;
    /** @brief Contains internal data for the renderer-API-specific buffer. */
    void* internal_data;
} RENDER_BUFFER;

/** @brief Buffer binding entry for a compute dispatch (size == 0 means buffer->total_size - offset). */
typedef struct RHI_COMPUTE_BINDING {
    u32 binding;
    RENDER_BUFFER* buffer;
    u64 offset;
    u64 size;
    TEXTURE* texture;
} RHI_COMPUTE_BINDING;


/** @brief What a Multi-Draw Indirect backend keeps on the GPU for each world object. */
typedef struct RHI_MDI_OBJECT {
    /** @brief When this object last changed. The backend only uploads objects newer than what it has. */
    u64 revision;
    Matrice4 model;
    /** @brief The place of its material in the material buffer. */
    u32 material;
} RHI_MDI_OBJECT;

#define RENDER_MAX_EYES 2

/**
 * @brief What a picture is seen from: the camera, or both eyes in XR, which are drawn at once. Laid out like uniforms
 * that are per eye (see SHADER_UNIFORM_CONFIG), so the arrays can be set as such.
 */
typedef struct RENDER_EYES {
    Matrice4 projections[RENDER_MAX_EYES];
    Matrice4 views[RENDER_MAX_EYES];
    Vector4 positions[RENDER_MAX_EYES];  // w is unused
    u32 count;
} RENDER_EYES;

YINLINE RENDER_EYES render_eyes_single(Matrice4 projection, Matrice4 view, Vector3 position) {
    RENDER_EYES eyes = {0};
    eyes.projections[0] = projection;
    eyes.views[0] = view;
    eyes.positions[0] = (Vector4){{{position.x, position.y, position.z, 0.0f}}};
    eyes.count = 1;
    return eyes;
}

/** @brief Per-frame world globals and lights for a bindless Multi-Draw Indirect pass. */
typedef struct RHI_MDI_WORLD_GLOBALS {
    RENDER_EYES eyes;
    Matrice4 light_spaces[4];
    Vector4 cascade_splits;
    Vector4 shadow_windows[4];
    Vector4 ambient_color;
    i32 mode;
    Vector4 light_options;
    Vector4 dir_light_color;
    Vector4 dir_light_direction;
    struct TEXTURE_MAP* shadow_map;
    struct TEXTURE_MAP* env_cubemap;
    struct TEXTURE_MAP* irradiance_map;
    struct TEXTURE_MAP* prefilter_map;
    struct TEXTURE_MAP* brdf_lut;
    /** @brief In seconds. */
    f32 time;
} RHI_MDI_WORLD_GLOBALS;

typedef enum E_RHI_SHADER_STATUS {
    RHI_SHADER_PENDING,
    RHI_SHADER_READY,
    /** @brief The shader is wrong. The log says why. */
    RHI_SHADER_FAILED
} E_RHI_SHADER_STATUS;

/** @brief The draw commands of all objects that need the same pipeline, one after another. */
typedef struct RHI_MDI_DRAW_RANGE {
    /** @brief The WGSL, for shader_source_load(). */
    const char* shader;
    /** @brief E_SHADER_VARIANT bits. */
    u32 variant;
    u32 draw_count;
    u64 indirect_offset;
    u64 count_offset;  // where the number of draws is, if the draw call gets a count buffer
} RHI_MDI_DRAW_RANGE;

/** @brief Per-cascade indirect batch for a Multi-Draw Indirect shadow pass. */
typedef struct RHI_MDI_SHADOW_CASCADE_BATCH {
    /**
     * @brief 0, or for material_has_own_shadow(): the WGSL, for shader_source_load(). Needs a device with bindless textures.
     */
    const char* shader;
    /** @brief With a shader: SHADER_VARIANT_CUTOUT for materials with holes, which only a pixel shader can leave open, or 0. */
    u32 variant;
    Matrice4 light_space;
    // What only those materials can see.
    Vector3 view_position;
    f32 time;
    Vector4 viewport;
    Vector4 scissor;
    u64 indirect_offset;
    u32 draw_count;
    u64 count_offset;  // where the number of draws is, if the draw call gets a count buffer
} RHI_MDI_SHADOW_CASCADE_BATCH;

typedef enum E_RENDERER_CONFIG_FLAG_BITS {
    /** @brief Indicates that vsync should be enabled. */
    RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT = 0x1,
    /** @brief Configures the renderer plugin in a way that conserves power where possible. */
    RENDERER_CONFIG_FLAG_POWER_SAVING_BIT = 0x2,
} E_RENDERER_CONFIG_FLAG_BITS;

typedef u32 RENDERER_CONFIG_FLAGS;

/** @brief The generic configuration for a renderer plugin. */
typedef struct RENDERER_BACKEND_CONFIG {
    /** @brief The name of the application */
    const char* application_name;
    /** @brief Various configuration flags for renderer plugin setup. */
    RENDERER_CONFIG_FLAGS flags;
} RENDERER_BACKEND_CONFIG;

// Where and how a picture is shown by a headset's compositor, for one frame.
typedef struct RENDERER_XR_LAYER {
    u32 x, y, width, height;  // the part of the picture to show, in pixels from its top left
    Vector3 position;         // of the centre, in the tracking space
    Quaternion orientation;   // its front looks along +Z turned by this, the only side it is seen from
    Vector2 size;             // in metres
    f32 distance;             // from the eyes: nearer layers are drawn over the others
    b8 on_top;                // over all that aren't
    b8 straight_alpha;        // false: the colours have their alpha multiplied in
} RENDERER_XR_LAYER;

/** @brief The bytes of a row when a picture is copied to a buffer: 4 per pixel, padded to 256 as WebGPU asks for. */
YINLINE u32 renderer_picture_row_size(u32 width) {
    return (width * 4u + 255u) & ~255u;
}

typedef struct RENDERER_PLUGIN {
    struct PLATFORM_STATE* platform_state;
    E_RENDERER_BACKEND_API backend_api;
    u64 frame_number;
    /**
     * @brief The size of the plugin-specific renderer context.
     */
    u64 internal_context_size;
    /**
     * @brief The plugin-specific renderer context.
     */
    void* internal_context;

    b8 (*init)(struct RENDERER_PLUGIN* plugin, const RENDERER_BACKEND_CONFIG* config, u8* out_window_render_target_count);

    void (*shutdown)(struct RENDERER_PLUGIN* plugin);

    void (*wait_idle)(struct RENDERER_PLUGIN* plugin);
    void (*capabilities_get)(struct RENDERER_PLUGIN* plugin, RHI_CAPABILITIES* out_caps);
    b8 (*vram_budget_get)(struct RENDERER_PLUGIN* plugin, RHI_VRAM_BUDGET* out_budget);

    void (*resized)(struct RENDERER_PLUGIN* plugin, u16 width, u16 height);

    /**
     * @param has_main_window False: only other windows are drawn in this frame, with window_begin. The main one keeps its
     * picture, and its attachments can't be used. Ignored in XR.
     */
    b8 (*frame_begin)(struct RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data, b8 has_main_window);
    b8 (*frame_end)(struct RENDERER_PLUGIN* plugin, const struct FRAME_DATA* p_frame_data);

    /**
     * @brief Sets the renderer viewport to the given rectangle. Must be done within a renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param rect The viewport rectangle to be set.
     */
    void (*viewport_set)(struct RENDERER_PLUGIN* plugin, Vector4 rect);

    /**
     * @brief Resets the viewport to the default, which matches the application window.
     * Must be done within a renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    void (*viewport_reset)(struct RENDERER_PLUGIN* plugin);

    /**
     * @brief Sets the renderer scissor to the given rectangle. Must be done within a renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param rect The scissor rectangle to be set.
     */
    void (*scissor_set)(struct RENDERER_PLUGIN* plugin, Vector4 rect);

    /**
     * @brief Resets the scissor to the default, which matches the application window.
     * Must be done within a renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    void (*scissor_reset)(struct RENDERER_PLUGIN* plugin);


    b8 (*renderpass_begin)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, RENDER_TARGET* target);
    b8 (*renderpass_end)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass);
    /** @brief Makes `pass` take over the pass that was started as `open_pass`, on the same textures. Only `pass` is ended. */
    void (*renderpass_continue)(struct RENDERER_PLUGIN* plugin, RENDERPASS* open_pass, RENDERPASS* pass, RENDER_TARGET* target);

    void (*texture_create)(struct RENDERER_PLUGIN* plugin, const u8* pixels, struct TEXTURE* texture);
    void (*texture_destroy)(struct RENDERER_PLUGIN* plugin, TEXTURE* texture);
    /** @brief Like texture_destroy, without waiting: the GPU's part goes once the frames that use it are done. */
    void (*texture_retire)(struct RENDERER_PLUGIN* plugin, TEXTURE* texture);

    /**
     * @brief Creates a new writeable texture with no data written to it.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param t A pointer to the texture to hold the resources.
     */
    void (*texture_create_writeable)(struct RENDERER_PLUGIN* plugin, TEXTURE* t);

    /**
     * @brief Resizes a texture. There is no check at this level to see if the
     * texture is writeable. Internal resources are destroyed and re-created at
     * the new resolution. Data is lost and would need to be reloaded.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param t A pointer to the texture to be resized.
     * @param new_width The new width in pixels.
     * @param new_height The new height in pixels.
     */
    void (*texture_resize)(struct RENDERER_PLUGIN* plugin, TEXTURE* t, u32 new_width, u32 new_height);

    /**
     * @brief Writes the given data to the provided texture.
     * NOTE: At this level, this can either be a writeable or non-writeable texture because
     * this also handles the initial texture load. The texture system itself should be
     * responsible for blocking write requests to non-writeable textures.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param t A pointer to the texture to be written to.
     * @param offset The offset in bytes from the beginning of the data to be written.
     * @param size The number of bytes to be written.
     * @param pixels The raw image data to be written.
     */
    void (*texture_write_data)(struct RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, const u8* pixels);

    /**
     * @brief Reads the given data from the provided texture.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param t A pointer to the texture to be read from.
     * @param offset The offset in bytes from the beginning of the data to be read.
     * @param size The number of bytes to be read.
     * @param out_memory A pointer to a block of memory to write the read data to.
     */
    void (*texture_read_data)(struct RENDERER_PLUGIN* plugin, TEXTURE* t, u32 offset, u32 size, void** out_memory);

    /**
     * @brief Copies a pixel of a texture within the frame that is being recorded, outside of a renderpass. Nothing waits
     * for it: ask texture_read_pixel_poll in later frames. One at a time.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param t The texture to read from: a colour target with 4 channels, drawn to in this frame.
     * @param x The pixel x-coordinate.
     * @param y The pixel y-coordinate.
     * @return False if an earlier read was not handed out yet, or it failed.
     */
    b8 (*texture_read_pixel_begin)(struct RENDERER_PLUGIN* plugin, TEXTURE* t, u32 x, u32 y);

    /**
     * @brief Hands out the pixel once the GPU has copied it. Never waits.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param out_rgba 4 bytes, only written if the result is RHI_PIXEL_READ_READY.
     */
    E_RHI_PIXEL_READ (*texture_read_pixel_poll)(struct RENDERER_PLUGIN* plugin, u8* out_rgba);

    /**
     * @brief Transitions a texture between portable resource states (barrier on Vulkan/DX12, no-op on WebGPU/Metal).
     */
    void (*texture_transition)(struct RENDERER_PLUGIN* plugin, struct TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state);

    /**
     * @brief Creates internal shader resources using the provided parameters.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader.
     * @param config A constant pointer to the shader config.
     * @param pass A pointer to the renderpass to be associated with the shader.
     * @param stage_count The total number of stages.
     * @param stage_filenames An array of shader stage filenames to be loaded. Should align with stages array.
     * @param stages A array of shader_stages indicating what render stages (vertex, fragment, etc.) used in this shader.
     * @return b8 True on success; otherwise false.
     */
    b8 (*shader_create)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char** stage_filenames, E_SHADER_STAGE* stages);

    /**
     * @brief Destroys the given shader and releases any resources held by it.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to be destroyed.
     */
    void (*shader_destroy)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader);

    /**
     * @brief Initializes a configured shader. Will be automatically destroyed if this step fails.
     * Must be done after vulkan_shader_create().
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to be initialized.
     * @return True on success; otherwise false.
     */
    b8 (*shader_init)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader);

    /**
     * @brief Uses the given shader, activating it for updates to attributes, uniforms and such,
     * and for use in draw calls.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to be used.
     * @return True on success; otherwise false.
     */
    b8 (*shader_use)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader);

    /**
     * @brief Draws with a variant of the shader in use from now on. It is made when it is needed for the first time, and
     * keeps what is bound.
     * @param variant E_SHADER_VARIANT bits, 0 for the shader itself.
     */
    b8 (*shader_variant_use)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant);

    /**
     * @brief Starts making a variant, and says how far it is. With SHADER_CONFIG.is_async this doesn't stop the frame, where
     * the backend can do that. Backends that make it on first use say it is ready.
     */
    E_RHI_SHADER_STATUS (*shader_variant_prepare)(struct RENDERER_PLUGIN* plugin, struct SHADER* shader, u32 variant);

    /**
     * @brief Binds global resources for use and updating.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader whose globals are to be bound.
     * @return True on success; otherwise false.
     */
    b8 (*shader_bind_globals)(struct RENDERER_PLUGIN* plugin, struct SHADER* s);

    /**
     * @brief Binds instance resources for use and updating.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader whose instance resources are to be bound.
     * @param instance_id The identifier of the instance to be bound.
     * @return True on success; otherwise false.
     */
    b8 (*shader_bind_instance)(struct RENDERER_PLUGIN* plugin, struct SHADER* s, u32 instance_id);

    /**
     * @brief Applies global data to the uniform buffer.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to apply the global data for.
     * @return True on success; otherwise false.
     */
    b8 (*shader_apply_globals)(struct RENDERER_PLUGIN* plugin, struct SHADER* s);

    /**
     * @brief Applies data for the currently bound instance.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to apply the instance data for.
     * @param needs_update Indicates if the shader uniforms need to be updated or just bound.
     * @return True on success; otherwise false.
     */
    b8 (*shader_apply_instance)(struct RENDERER_PLUGIN* plugin, struct SHADER* s, b8 needs_update);

    /**
     * @brief Acquires internal instance-level resources and provides an instance id.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to acquire resources from.
     * @param maps An array of pointers to texture maps. Must be one map per instance texture.
     * @param out_instance_id A pointer to hold the new instance identifier.
     * @return True on success; otherwise false.
     */
    b8 (*shader_instance_resources_acquire)(struct RENDERER_PLUGIN* plugin, struct SHADER* s, TEXTURE_MAP** maps, u32* out_instance_id);

    /**
     * @brief Releases internal instance-level resources for the given instance id.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A pointer to the shader to release resources from.
     * @param instance_id The instance identifier whose resources are to be released.
     * @return True on success; otherwise false.
     */
    b8 (*shader_instance_resources_release)(struct RENDERER_PLUGIN* plugin, struct SHADER* s, u32 instance_id);

    /**
     * @brief Sets the uniform of the given shader to the provided value.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param s A ponter to the shader.
     * @param uniform A constant pointer to the uniform.
     * @param value A pointer to the value to be set.
     * @return b8 True on success; otherwise false.
     */
    b8 (*shader_uniform_set)(struct RENDERER_PLUGIN* plugin, struct SHADER* frontend_shader, struct SHADER_UNIFORM* uniform, const void* value);

    b8 (*shader_after_renderpass)(struct RENDERER_PLUGIN* plugin, struct SHADER* s);

    /**
     * @brief Creates a GPU sampler handle from the given descriptor.
     */
    RHI_SAMPLER (*sampler_create)(struct RENDERER_PLUGIN* plugin, const RHI_SAMPLER_DESC* desc);

    /**
     * @brief Destroys a previously created GPU sampler handle.
     */
    void (*sampler_destroy)(struct RENDERER_PLUGIN* plugin, RHI_SAMPLER sampler);

    /**
     * @brief Creates a new render target using the provided data.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param attachment_count The number of attachments.
     * @param attachments An array of attachments.
     * @param renderpass A pointer to the renderpass the render target is associated with.
     * @param width The width of the render target in pixels.
     * @param height The height of the render target in pixels.
     * @param out_target A pointer to hold the newly created render target.
     */
    b8 (*render_target_create)(struct RENDERER_PLUGIN* plugin, u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target);

    /**
     * @brief Destroys the provided render target.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param target A pointer to the render target to be destroyed.
     * @param free_internal_memory Indicates if internal memory should be freed.
     */
    void (*render_target_destroy)(struct RENDERER_PLUGIN* plugin, RENDER_TARGET* target, b8 free_internal_memory);
    /** @brief Like render_target_destroy, but frames on their way can still use it. Its attachments stay. */
    void (*render_target_retire)(struct RENDERER_PLUGIN* plugin, RENDER_TARGET* target);

    /**
     * @brief Creates a new renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param config A constant pointer to the configuration to be used when creating the renderpass.
     * @param out_renderpass A pointer to the generic renderpass.
     */
    b8 (*renderpass_create)(struct RENDERER_PLUGIN* plugin, const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass);

    /**
     * @brief Destroys the given renderpass.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param pass A pointer to the renderpass to be destroyed.
     */
    void (*renderpass_destroy)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass);

    /**
     * @brief Attempts to get the window render target at the given index.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param index The index of the attachment to get. Must be within the range of window render target count.
     * @return A pointer to a texture attachment if successful; otherwise 0.
     */
    TEXTURE* (*window_attachment_get)(struct RENDERER_PLUGIN* plugin, u8 index);

    /**
     * @brief Returns a pointer to the main depth texture target.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    TEXTURE* (*depth_attachment_get)(struct RENDERER_PLUGIN* plugin, u8 index);

    /**
     * @brief Records a copy of the finished picture of a window attachment (or an eye of it in XR) into a buffer, to be read after
     * the frame is submitted. Only works if engine_pictures_get() returned a folder when the swapchain was created.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param index The index of the attachment.
     * @param eye The XR eye, whose layer is copied. 0 for a window.
     * @param buffer Of type RENDERBUFFER_TYPE_READ. Rows are renderer_picture_row_size() bytes long.
     * @param out_is_bgra Whether blue comes first in a pixel.
     * @return True if the copy was recorded.
     */
    b8 (*window_picture_copy)(struct RENDERER_PLUGIN* plugin, u8 index, u8 eye, struct RENDER_BUFFER* buffer, b8* out_is_bgra);

    /**
     * @brief Returns the current window attachment index.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    u8 (*window_attachment_index_get)(struct RENDERER_PLUGIN* plugin);

    /**
     * @brief Returns the number of attachments required for window-based render targets.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    u8 (*window_attachment_count_get)(struct RENDERER_PLUGIN* plugin);

    //START Windows besides the main one. Optional
    /**
     * @brief Gets the next image of a window, between frame_begin and frame_end, which presents it. Makes what the window
     * needs, also again when its size changed. Never waits for an image if the system allows that.
     *
     * @param width The window's size in pixels. The attachment's can differ while it is being resized.
     * @param pass The pass that will draw into it: the same for all windows, with one color attachment.
     * @return What to draw into, or 0 if there is no image now: try again in the next frame.
     */
    RENDER_TARGET* (*window_begin)(struct RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window, u32 width, u32 height, RENDERPASS* pass);
    /** @brief Waits for the GPU and frees what window_begin made, before the system's window goes away. Not during a frame. */
    void (*window_destroy)(struct RENDERER_PLUGIN* plugin, PLATFORM_WINDOW window);
    //END Windows besides the main one

    /**
     * @brief Returns the number of XR eyes to render this frame, or 0 when not rendering in XR. They are drawn at once,
     * into the layers of the window attachments.
     * Optional, only for plugins supporting XR. Valid after frame_begin.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    u8 (*xr_eye_count_get)(struct RENDERER_PLUGIN* plugin);

    /**
     * @brief Obtains the size of the XR eye images, which views render at in XR. Optional.
     *
     * @return True when rendering in XR; otherwise false.
     */
    b8 (*xr_eye_size_get)(struct RENDERER_PLUGIN* plugin, u32* out_width, u32* out_height);

    /**
     * @brief Sets how much less detail the eyes get at the edge of view, see RENDERER_GRAPHICS_SETTINGS.xr_foveation.
     * Called before each XR frame is drawn. Optional, see RHI_CAPABILITIES.supports_xr_foveation.
     */
    void (*xr_foveation_set)(struct RENDERER_PLUGIN* plugin, u32 strength);

    // Pictures that the headset's compositor draws over the eyes. All optional, see renderer_xr_layer_*.
    b8 (*xr_layer_create)(struct RENDERER_PLUGIN* plugin, u32 width, u32 height, u32* out_layer);
    void (*xr_layer_destroy)(struct RENDERER_PLUGIN* plugin, u32 layer);
    b8 (*xr_layer_copy)(struct RENDERER_PLUGIN* plugin, u32 layer, TEXTURE* source);
    b8 (*xr_layer_show)(struct RENDERER_PLUGIN* plugin, u32 layer, const RENDERER_XR_LAYER* placement);

    /**
     * @brief Indicates if the renderer is capable of multi-threading.
     *
     * @param plugin A pointer to the renderer plugin interface.
     */
    b8 (*is_multithreaded)(struct RENDERER_PLUGIN* plugin);

    /**
     * @brief Indicates if the provided renderer flag is enabled. If multiple
     * flags are passed, all must be set for this to return true.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param flag The flag to be checked.
     * @return True if the flag(s) set; otherwise false.
     */
    b8 (*flag_enabled_get)(struct RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag);
    /**
     * @brief Sets whether the included flag(s) are enabled or not. If multiple flags
     * are passed, multiple are set at once.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param flag The flag to be checked.
     * @param enabled Indicates whether or not to enable the flag(s).
     */
    void (*flag_enabled_set)(struct RENDERER_PLUGIN* plugin, RENDERER_CONFIG_FLAGS flag, b8 enabled);

    /**
     * @brief Creates and assigns the renderer-plugin-specific buffer.
     *
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to create the internal buffer for.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_internal_create)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);

    /**
     * @brief Destroys the given buffer.
     *
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to be destroyed.
     */
    void (*renderbuffer_internal_destroy)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);

    /**
     * @brief Binds the given buffer at the provided offset.
     *
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to bind.
     * @param offset The offset in bytes from the beginning of the buffer.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_bind)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset);
    /**
     * @brief Unbinds the given buffer.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to be unbound.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_unbind)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer);

    /**
     * @brief Maps memory from the given buffer in the provided range to a block of memory and returns it.
     * This memory should be considered invalid once unmapped.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to map.
     * @param offset The number of bytes from the beginning of the buffer to map.
     * @param size The amount of memory in the buffer to map.
     * @returns A mapped block of memory. Freed and invalid once unmapped.
     */
    void* (*renderbuffer_map_memory)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);
    /**
     * @brief Unmaps memory from the given buffer in the provided range to a block of memory.
     * This memory should be considered invalid once unmapped.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to unmap.
     * @param offset The number of bytes from the beginning of the buffer to unmap.
     * @param size The amount of memory in the buffer to unmap.
     */
    void (*renderbuffer_unmap_memory)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);

    /**
     * @brief Flushes buffer memory at the given range. Should be done after a write.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to unmap.
     * @param offset The number of bytes from the beginning of the buffer to flush.
     * @param size The amount of memory in the buffer to flush.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_flush)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size);

    /**
     * @brief Reads memory from the provided buffer at the given range to the output variable.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to read from.
     * @param offset The number of bytes from the beginning of the buffer to read.
     * @param size The amount of memory in the buffer to read.
     * @param out_memory A pointer to a block of memory to read to. Must be of appropriate size.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_read)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory);

    /**
     * @brief Resizes the given buffer to new_total_size. new_total_size must be
     * greater than the current buffer size. Data from the old internal buffer is copied
     * over.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to be resized.
     * @param new_total_size The new size in bytes. Must be larger than the current size.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_resize)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 new_total_size);

    /**
     * @brief Loads provided data into the specified rage of the given buffer.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to load data into.
     * @param offset The offset in bytes from the beginning of the buffer.
     * @param size The size of the data in bytes to be loaded.
     * @param data The data to be loaded.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_load_range)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data);

    /**
     * @brief Copies data in the specified rage fron the source to the destination buffer.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param source A pointer to the source buffer to copy data from.
     * @param source_offset The offset in bytes from the beginning of the source buffer.
     * @param dest A pointer to the destination buffer to copy data to.
     * @param dest_offset The offset in bytes from the beginning of the destination buffer.
     * @param size The size of the data in bytes to be copied.
     * @returns True on success; otherwise false.
     */
    b8 (*renderbuffer_copy_range)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size);

    /**
     * @brief Attempts to draw the contents of the provided buffer at the given offset
     * and element count. Only meant for use with vertex and index buffers.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param buffer A pointer to the buffer to be drawn.
     * @param offset The offset in bytes from the beginning of the buffer.
     * @param element_count The number of elements to be drawn.
     * @param bind_only Only binds the buffer, but does not call draw.
     * @return True on success; otherwise false.
     */
    b8 (*renderbuffer_draw)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only);

    /**
     * @brief Issues one or more indexed indirect draws sourced from an indirect command buffer.
     *
     * @param plugin A pointer to the renderer plugin interface.
     * @param indirect_buffer Buffer created with RENDERBUFFER_TYPE_INDIRECT.
     * @param offset Byte offset to the first RHI_DRAW_INDEXED_INDIRECT_COMMAND.
     * @param draw_count Number of commands to execute.
     * @param stride Byte stride between consecutive commands (typically sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND)).
     * @return True on success; otherwise false.
     */
    b8 (*draw_indexed_indirect)(struct RENDERER_PLUGIN* plugin, RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride);

    RHI_COMPUTE_PIPELINE (*compute_pipeline_create)(struct RENDERER_PLUGIN* plugin, const RHI_COMPUTE_PIPELINE_DESC* desc);
    void (*compute_pipeline_destroy)(struct RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline);
    b8 (*compute_dispatch)(struct RENDERER_PLUGIN* plugin, RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z);

    /**
     * @brief Brings the backend's copy of the world objects up to date for this frame, before the draws below use it.
     * Draw commands select their object with first_instance. pass is the world renderpass.
     */
    b8 (*mdi_objects_update)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, const RHI_MDI_OBJECT* objects, u32 object_count, u64 revision);

    /**
     * @brief Optional bindless Multi-Draw Indirect world draw, one call per range (Vulkan fast path). Draws all or nothing.
     * With count_buffer, the GPU reads the number of draws from it, up to draw_count. Without device support for that,
     * all draw_count commands run, so unused ones must have no instances.
     */
    b8 (*mdi_world_draw)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, const RHI_MDI_WORLD_GLOBALS* globals, RENDER_BUFFER* indirect_buffer, RENDER_BUFFER* count_buffer, const RHI_MDI_DRAW_RANGE* ranges, u32 range_count);

    /**
     * @brief Makes what multi-draw needs for a shader, so that a mistake in it shows before something is drawn with it.
     * @param shader As in RHI_MDI_DRAW_RANGE, or if is_shadow as in RHI_MDI_SHADOW_CASCADE_BATCH, like the variant.
     * @return False if the shader is wrong. True without device support, then it is drawn in another way.
     */
    b8 (*mdi_shader_prepare)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, const char* shader, u32 variant, b8 is_shadow);
    /** @brief Destroys all that was made for a shader. The GPU has to be done with it. */
    void (*mdi_shader_release)(struct RENDERER_PLUGIN* plugin, const char* shader);

    /** @brief Makes these the point lights of the world shader in this frame. Called outside a renderpass. */
    b8 (*light_grid_set)(struct RENDERER_PLUGIN* plugin, const struct RENDER_LIGHT_GRID* grid);

    /**
     * @brief Optional, for multi-draw: uploads what changed in the values of the materials since the last call.
     * Called outside a renderpass.
     */
    b8 (*material_buffer_update)(struct RENDERER_PLUGIN* plugin, const struct RENDER_MATERIAL_BUFFER* materials);

    /**
     * @brief Optional, for bindless drawing: the number by which shaders find a texture. It stays the same until the
     * texture or its sampler is replaced.
     */
    u32 (*texture_number_get)(struct RENDERER_PLUGIN* plugin, const struct TEXTURE_MAP* map);

    /** @brief Optional Multi-Draw Indirect shadow pass (Vulkan fast path). count_buffer as above. */
    b8 (*mdi_shadow_draw)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, RENDER_BUFFER* indirect_buffer, RENDER_BUFFER* count_buffer, const RHI_MDI_SHADOW_CASCADE_BATCH* cascades, u32 cascade_count);

    /** @brief Optional GPU-driven instanced cube stress draw (Vulkan & WebGPU). */
    b8 (*instanced_cubes_draw)(struct RENDERER_PLUGIN* plugin, RENDERPASS* pass, const void* draw_ubo_data, u64 draw_ubo_size, RENDER_BUFFER* instances_ssbo, RENDER_BUFFER* visible_indices_ssbo, RENDER_BUFFER* indirect_buffer, u64 indirect_offset);

    /** @brief Optional GPU timestamp profiling hooks (Vulkan & WebGPU). */
    void (*gpu_timing_scope_begin)(struct RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope);
    void (*gpu_timing_scope_end)(struct RENDERER_PLUGIN* plugin, E_RHI_GPU_TIMING_SCOPE scope);
    b8 (*gpu_timings_get)(struct RENDERER_PLUGIN* plugin, RHI_GPU_FRAME_TIMINGS* out_timings);
} RENDERER_PLUGIN;

/** @brief Known render view types, which have logic associated with them. */
typedef enum E_RENDER_VIEW_KNOWN_TYPE {
    /** @brief A view which only renders objects with *no* transparency. */
    RENDERER_VIEW_KNOWN_TYPE_WORLD = 0x01,
    /** @brief A view which only renders ui objects. */
    RENDERER_VIEW_KNOWN_TYPE_UI = 0x02,
    /** @brief A view which only renders skybox objects. */
    RENDERER_VIEW_KNOWN_TYPE_SKYBOX = 0x03,
    /** @brief A view which only renders ui and world objects to be picked. */
    RENDERER_VIEW_KNOWN_TYPE_PICK = 0x04,
} E_RENDER_VIEW_KNOWN_TYPE;

/** @brief Known view matrix sources. */
typedef enum E_RENDER_VIEW_VIEW_MATRIX_SOURCE {
    RENDER_VIEW_VIEW_MATRIX_SOURCE_SCENE_CAMERA = 0x01,
    RENDER_VIEW_VIEW_MATRIX_SOURCE_UI_CAMERA = 0x02,
    RENDER_VIEW_VIEW_MATRIX_SOURCE_LIGHT_CAMERA = 0x03,
} E_RENDER_VIEW_VIEW_MATRIX_SOURCE;

/** @brief Known projection matrix sources. */
typedef enum E_RENDER_VIEW_PROJECTION_MATRIX_SOURCE {
    RENDER_VIEW_PROJECTION_MATRIX_SOURCE_DEFAULT_PERSPECTIVE = 0x01,
    RENDER_VIEW_PROJECTION_MATRIX_SOURCE_DEFAULT_ORTHOGRAPHIC = 0x02,
} E_RENDER_VIEW_PROJECTION_MATRIX_SOURCE;

/**
 * @brief The configuration of a render view.
 * Used as a serialization target.
 */
typedef struct RENDER_VIEW_CONFIG {
    /** @brief The name of the view. */
    const char* name;

    /**
     * @brief The name of a custom shader to be used
     * instead of the view's default. Must be 0 if
     * not used.
     */
    const char* custom_shader_name;
    /** @brief The width of the view. Set to 0 for 100% width. */
    u16 width;
    /** @brief The height of the view. Set to 0 for 100% height. */
    u16 height;
    /** @brief The known type of the view. Used to associate with view logic. */
    E_RENDER_VIEW_KNOWN_TYPE type;
    /** @brief The source of the view matrix. */
    E_RENDER_VIEW_VIEW_MATRIX_SOURCE view_matrix_source;
    /** @brief The source of the projection matrix. */
    E_RENDER_VIEW_PROJECTION_MATRIX_SOURCE projection_matrix_source;
    /** @brief The number of renderpasses used in this view. */
    u8 pass_count;
    /** @brief The configuration of renderpasses used in this view. */
    RENDERPASS_CONFIG* passes;
} RENDER_VIEW_CONFIG;

struct RENDER_VIEW_PACKET;
struct LINEAR_ALLOCATOR;
/**
 * @brief A render view instance, responsible for the generation
 * of view packets based on internal logic and given config.
 */
typedef struct RENDER_VIEW {
    /** @brief The unique identifier of this view. */
    u16 id;
    /** @brief The name of the view. */
    const char* name;
    /** @brief The current width of this view. */
    u16 width;
    /** @brief The current height of this view. */
    u16 height;
    /** @brief The known type of this view. */
    E_RENDER_VIEW_KNOWN_TYPE type;

    /** @brief The number of renderpasses used by this view. */
    u8 renderpass_count;
    /** @brief An array of renderpasses used by this view. */
    RENDERPASS* passes;

    /** @brief The name of the custom shader used by this view, if there is one. */
    const char* custom_shader_name;
    /** @brief The internal, view-specific data for this view. */
    void* internal_data;

    /**
     * @brief A pointer to a function to be called when this view is created.
     *
     * @param self A pointer to the view being created.
     * @return True on success; otherwise false.
     */
    b8 (*on_create)(struct RENDER_VIEW* self);
    /**
     * @brief A pointer to a function to be called when this view is destroyed.
     *
     * @param self A pointer to the view being destroyed.
     */
    void (*on_destroy)(struct RENDER_VIEW* self);

    /**
     * @brief A pointer to a function to be called when the owner of this view (such
     * as the window) is resized.
     *
     * @param self A pointer to the view being resized.
     * @param width The new width in pixels.
     * @param width The new height in pixels.
     */
    void (*on_resize)(struct RENDER_VIEW* self, u32 width, u32 height);

    /**
     * @brief Builds a render view packet using the provided view and meshes.
     *
     * @param self A pointer to the view to use.
     * @param frame_allocator A frame allocator used this frame when building the packet.
     * @param data Freeform data used to build the packet.
     * @param out_packet A pointer to hold the generated packet.
     * @return True on success; otherwise false.
     */
    b8 (*on_packet_build)(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet);

    /**
     * @param self A pointer to the view to use.
     * @param packet A pointer to the packet to be destroyed.
     */
    void (*on_packet_destroy)(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet);

    /**
     * @brief Optional. Work that can't run inside a renderpass (culling, shadow maps). Called before on_render,
     * and before the renderpass that on_render draws in has started. Same parameters as on_render.
     */
    b8 (*on_prepare)(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);

    /**
     * @brief Uses the given view and packet to render the contents therein.
     *
     * @param self A pointer to the view to use.
     * @param packet A pointer to the packet whose data is to be rendered.
     * @param frame_number The current renderer frame number, typically used for data synchronization.
     * @param render_target_index The current render target index for renderers that use multiple render targets at once (i.e. Vulkan).
     * @return True on success; otherwise false.
     */
    b8 (*on_render)(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index);

    /**
     * @brief Regenerates the resources for the given attachment at the provided pass index.
     *
     * @param self A pointer to the view to use.
     * @param pass_index The index of the renderpass to generate for.
     * @param attachment A pointer to the attachment whose resources are to be regenerated.
     * @return True on success; otherwise false.
     */
    b8 (*attachment_target_regenerate)(struct RENDER_VIEW* self, u32 pass_index, struct RENDER_TARGET_ATTACHMENT* attachment);
} RENDER_VIEW;

/**
 * @brief A packet for and generated by a render view, which contains
 * data about what is to be rendered.
 */
typedef struct RENDER_VIEW_PACKET {
    /** @brief A constant pointer to the view this packet is associated with. */
    const RENDER_VIEW* view;
    /** @brief The current matrices and positions, of both eyes in XR. */
    RENDER_EYES eyes;
    /** @brief The current scene ambient color, if applicable. */
    Vector4 ambient_color;
    /** @brief The number of geometries to be drawn. */
    u32 geometry_count;
    /** @brief The geometries to be drawn. */
    GEOMETRY_RENDER_DATA* geometries;
    /** @brief World views only: all objects of the scene. They all cast shadows. */
    const struct RENDER_OBJECT_LIST* objects;
    /** @brief World views only: where the shadow cascades are and extend to. Both XR eyes share the shadows, so this is the first one's. */
    Vector3 shadow_position;
    Vector3 shadow_forward;
    f32 shadow_start;  // how far that is in front of the camera
    /** @brief World views only: the materials that change the whole picture, in their order. All of them can be drawn. */
    MATERIAL* picture_effects[PICTURE_EFFECTS_MAX];
    u32 picture_effect_count;
    /** @brief World views only: nothing in the picture may come from the frame before, neither what is hidden nor shadows. */
    b8 is_exact;
    /** @brief World views only: the opaque objects to draw, or 0 if the GPU decides that. */
    u32* opaque_indices;
    u32 opaque_count;
    /** @brief World views only: the transparent objects to draw, furthest first. */
    u32* transparent_indices;
    u32 transparent_count;
    /** @brief The name of the custom shader to use, if applicable. Otherwise 0. */
    const char* custom_shader_name;
    /** @brief Holds a pointer to freeform data, typically understood both by the object and consuming view. */
    void* extended_data;
} RENDER_VIEW_PACKET;

typedef struct UI_QUADS_PACKET_DATA {
    u32 count;
    GEOMETRY_RENDER_DATA* draws;
} UI_QUADS_PACKET_DATA;

typedef struct WORLD_PACKET_DATA {
    /** @brief All objects of the scene. Must stay alive until the frame is rendered. */
    const struct RENDER_OBJECT_LIST* objects;
    /** @brief For a picture other than the window's (0: the default camera, in the window's shape). */
    struct Camera* camera;
    f32 aspect;
    b8 is_exact;
    /** @brief As in RENDER_VIEW_PACKET. */
    MATERIAL* const* picture_effects;
    u32 picture_effect_count;
} WORLD_PACKET_DATA;

typedef struct UI_PACKET_DATA {
    UI_QUADS_PACKET_DATA quads;
    // What the UI plugins draw (ui_host_draw_layers_get), after the quads. Optional.
    const struct UI_DRAW_LAYERS* ui_layers;
} UI_PACKET_DATA;

typedef struct PICK_PACKET_DATA {
    // The world's objects, or 0.
    const struct RENDER_OBJECT_LIST* objects;
    UI_QUADS_PACKET_DATA ui_quads;
    u32 ui_geometry_count;
    // Snapshot of camera, viewport, and pointer state captured on the Main Thread during extract.
    Matrice4 world_view;
    Matrice4 world_projection;
    Vector3 camera_position;
    Vector3 camera_forward;
    Vector3 camera_right;
    Vector3 camera_up;
    f32 camera_fov;
    f32 world_aspect;
    Vector4 viewport;
    b8 has_viewport;
    i16 mouse_x;
    i16 mouse_y;
    u64 pick_request_seq;
    // The number of a render_view_pick_request(), then the rest is about that one. 0: what the pointer is on.
    // For building the packet: not 0 if the objects are those of the request.
    u32 request_number;
} PICK_PACKET_DATA;

struct Skybox;
typedef struct SKYBOX_PACKET_DATA {
    struct Skybox* sb;
    /** @brief 1: as in its pictures. */
    f32 brightness;
    /** @brief As in WORLD_PACKET_DATA. */
    struct Camera* camera;
    f32 aspect;
} SKYBOX_PACKET_DATA;


/*
 * @brief A structure which is generated by the application and sent once
 * to the renderer to render a given frame. Consists of any data required,
 * such as delta time and a collection of views to be rendered.
 */
/** @brief What a window besides the main one shows (platform_window_open): only UI, which can contain pictures of the world. */
typedef struct RENDER_WINDOW_PACKET {
    PLATFORM_WINDOW window;
    /** @brief In the window's framebuffer pixels. All of it, also when it didn't change: it may have to be drawn again. */
    const struct UI_DRAW_LAYERS* ui_layers;
    /** @brief Behind the UI. */
    Vector4 clear_color;
    /** @brief False: the same as in the last frame, so the window isn't drawn unless its size changed. */
    b8 is_changed;
} RENDER_WINDOW_PACKET;

/** @brief The camera texture to draw in a frame, see renderer/camera_texture.h. */
typedef struct RENDER_CAMERA_PACKET {
    struct CAMERA_TEXTURE* texture;  // 0: none
    u32 width, height;
    b8 shows_debug_lines;
    /** @brief In place of all lights of the scenes. */
    b8 has_own_light;
    Vector4 light_color, light_direction;
    /** @brief Of the sky and the world. */
    u32 view_count;
    RENDER_VIEW_PACKET* views;
} RENDER_CAMERA_PACKET;

typedef struct RENDER_PACKET {
    /** The number of views to be rendered. */
    u16 view_count;
    /** An array of views to be rendered. */
    RENDER_VIEW_PACKET* views;
    /** @brief The other windows, in any order. One that isn't here keeps its picture. Must stay valid until the frame is drawn. */
    u32 window_count;
    const RENDER_WINDOW_PACKET* windows;
    /** @brief Set by the engine: the main window keeps its picture, because it didn't change or nobody can see it. */
    b8 skips_main_window;
    /** @brief The views have no world, only UI on black. */
    b8 has_no_world;
    RENDER_CAMERA_PACKET camera;
} RENDER_PACKET;
