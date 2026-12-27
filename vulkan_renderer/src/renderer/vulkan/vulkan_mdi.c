#include "vulkan_mdi.h"

#include <stddef.h>
#include <stdio.h>

#include "vulkan_types.inl"
#include "vulkan_pipeline.h"
#include "vulkan_shader_compiler.h"
#include "vulkan_utils.h"
#include "vulkan_light_grid.h"
#include "vulkan_materials.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/math_types.h"
#include "renderer/gpu_driven.h"
#include "renderer/render_objects.h"
#include "renderer/renderer_frontend.h"
#include "renderer/render_commands.h"
#include "renderer/shader_source.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/texture_system.h"

#define VULKAN_MDI_MAX_DRAWS RENDER_OBJECT_MAX_COUNT
// Changed objects closer together than this are uploaded as one range.
#define VULKAN_MDI_UPLOAD_GAP 16u
#define VULKAN_MDI_MAX_BINDLESS_TEXTURES 2048u
#define VULKAN_MDI_GLOBAL_UBO_STRIDE 1280u
#define VULKAN_MDI_MAX_RANGES GPU_CULL_CAMERA_LISTS

/**
 * @brief Parts of global_uniform_object in shader.wgsl (MDI), as std140 lays them out. What the shader is seen from is
 * before and between them, once per eye.
 */
typedef struct VULKAN_MDI_GLOBAL_SHADOWS {
    Matrice4 light_spaces[4];
    Vector4 cascade_splits;
    Vector4 shadow_windows[4];
    Vector4 ambient_color;
} VULKAN_MDI_GLOBAL_SHADOWS;

typedef struct VULKAN_MDI_GLOBAL_LIGHTS {
    Vector4 light_options;
    Vector4 dir_light_color;
    Vector4 dir_light_direction;
    f32 time;
    f32 unused[3];
} VULKAN_MDI_GLOBAL_LIGHTS;

// With two eyes, mode is alone in the last 16 bytes before the lights; with one it is where the position's w is.
#define VULKAN_MDI_GLOBAL_UBO_MAX_SIZE \
    (sizeof(VULKAN_MDI_GLOBAL_SHADOWS) + sizeof(VULKAN_MDI_GLOBAL_LIGHTS) + RENDER_MAX_EYES * (2 * sizeof(Matrice4) + sizeof(Vector4)) + 16)
STATIC_ASSERT(VULKAN_MDI_GLOBAL_UBO_MAX_SIZE <= VULKAN_MDI_GLOBAL_UBO_STRIDE, "VULKAN_MDI_GLOBAL_UBO_STRIDE is too small.");

/** @brief Exact std430 match with draw_data in shader.wgsl (80 bytes). */
typedef struct VULKAN_MDI_DRAW_DATA {
    Matrice4 model;
    /** @brief The place of the material in the material buffer. */
    u32 material;
    u32 unused[3];
} VULKAN_MDI_DRAW_DATA;

/** @brief push_constants in shadow.wgsl. Only casters that need their material get more than the matrix. */
typedef struct VULKAN_MDI_SHADOW_CONSTANTS {
    Matrice4 light_space;
    Vector3 view_position;
    f32 time;
} VULKAN_MDI_SHADOW_CONSTANTS;

typedef struct VULKAN_MDI_BINDLESS_ENTRY {
    u32 image_serial;  // 0: the place is free
    VkSampler sampler;
} VULKAN_MDI_BINDLESS_ENTRY;

/** @brief One more bit in the variant of the pipelines for shadows. */
#define VULKAN_MDI_VARIANT_SHADOW SHADER_VARIANT_COUNT
#define VULKAN_MDI_MAX_PIPELINES 256

/** @brief Made when it is needed. The layouts of all that draw the world are the same, and those for shadows that need their material. */
typedef struct VULKAN_MDI_PIPELINE {
    /** @brief Empty if this place is free. */
    char shader[SHADER_SOURCE_NAME_MAX];
    /** @brief E_SHADER_VARIANT bits and VULKAN_MDI_VARIANT_SHADOW. */
    u32 variant;
    b8 failed;
    VULKAN_PIPELINE pipeline;
} VULKAN_MDI_PIPELINE;

/** @brief What shadow casters are drawn with, either those with material_has_own_shadow() or all others. */
typedef struct VULKAN_MDI_SHADOW {
    VkDescriptorSetLayout set_layout;
    VkDescriptorPool pool;
    VkDescriptorSet sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    b8 initialized;
    b8 failed;
} VULKAN_MDI_SHADOW;

// Descriptor sets and buffer slots go by image_index.
typedef struct VULKAN_MDI_STATE {
    VULKAN_MDI_PIPELINE pipelines[VULKAN_MDI_MAX_PIPELINES];
    /** @brief None from here on was ever used. */
    u32 pipelines_end;
    VkDescriptorSetLayout global_set_layout;
    VkDescriptorSetLayout bindless_set_layout;
    VkDescriptorPool global_pool;
    VkDescriptorSet global_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    VkDescriptorPool bindless_pool;
    VkDescriptorSet bindless_set;
    VkSampler default_sampler;

    RENDER_BUFFER global_ubo_buffer;
    RENDER_BUFFER draw_ssbo_buffer;
    VULKAN_MDI_DRAW_DATA* draw_cpu_scratch;
    // The object revision each frame slot's part of draw_ssbo_buffer is at.
    u64 draw_slot_revision[VULKAN_MAX_SWAPCHAIN_IMAGES];

    VULKAN_MDI_BINDLESS_ENTRY entries[VULKAN_MDI_MAX_BINDLESS_TEXTURES];
    u32 entry_count;

    b8 textures_initialized;
    b8 textures_failed;
    b8 initialized;
    b8 failed;
    b8 objects_failed;

    // [0] works without bindless textures. [1] is for casters that need their material, only made when there are some.
    VULKAN_MDI_SHADOW shadows[2];

    // Instanced cubes pipeline & geometry state (works on both modern & legacy Vulkan).
    VULKAN_PIPELINE cube_pipeline;
    VkDescriptorSetLayout cube_set_layout;
    VkDescriptorPool cube_pool;
    VkDescriptorSet cube_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    RENDER_BUFFER cube_draw_ubo;
    RENDER_BUFFER cube_vb;
    RENDER_BUFFER cube_ib;
    b8 cube_initialized;
    b8 cube_failed;
} VULKAN_MDI_STATE;

static u64 bytes_add(u8* bytes, u64 at, const void* data, u64 size) {
    ycopy_memory(bytes + at, data, size);
    return at + size;
}

// Returns the size.
static u64 global_ubo_write(const RHI_MDI_WORLD_GLOBALS* globals, u32 eye_count, u8 out_bytes[VULKAN_MDI_GLOBAL_UBO_MAX_SIZE]) {
    VULKAN_MDI_GLOBAL_SHADOWS shadows;
    ycopy_memory(shadows.light_spaces, globals->light_spaces, sizeof(shadows.light_spaces));
    shadows.cascade_splits = globals->cascade_splits;
    ycopy_memory(shadows.shadow_windows, globals->shadow_windows, sizeof(shadows.shadow_windows));
    shadows.ambient_color = globals->ambient_color;

    VULKAN_MDI_GLOBAL_LIGHTS lights;
    lights.light_options = globals->light_options;
    lights.dir_light_color = globals->dir_light_color;
    lights.dir_light_direction = globals->dir_light_direction;
    lights.time = globals->time;
    yzero_memory(lights.unused, sizeof(lights.unused));

    yzero_memory(out_bytes, VULKAN_MDI_GLOBAL_UBO_MAX_SIZE);
    const RENDER_EYES* eyes = &globals->eyes;
    u64 at = bytes_add(out_bytes, 0, eyes->projections, eye_count * sizeof(Matrice4));
    at = bytes_add(out_bytes, at, eyes->views, eye_count * sizeof(Matrice4));
    at = bytes_add(out_bytes, at, &shadows, sizeof(shadows));
    at = bytes_add(out_bytes, at, eyes->positions, eye_count > 1 ? eye_count * sizeof(Vector4) : sizeof(Vector3));
    at = bytes_add(out_bytes, at, &globals->mode, sizeof(globals->mode));
    return bytes_add(out_bytes, get_aligned(at, 16), &lights, sizeof(lights));
}

static VkSampler vulkan_mdi_resolve_sampler(VULKAN_CONTEXT* context, VULKAN_MDI_STATE* state, const TEXTURE_MAP* map) {
    if (map) {
        u32 samp_id = (u32)(uintptr_t)map->internal_data;
        if (samp_id != RHI_HANDLE_INVALID_ID && samp_id <= VULKAN_MAX_SAMPLERS) {
            VkSampler s = context->samplers[samp_id - 1];
            if (s != VK_NULL_HANDLE) {
                return s;
            }
        }
    }
    return state->default_sampler;
}

static u32 vulkan_mdi_register_texture(VULKAN_CONTEXT* context, VULKAN_MDI_STATE* state, const TEXTURE_MAP* map) {
    TEXTURE* tex = map ? map->texture : 0;
    if (!tex || !tex->internal_data) tex = map ? texture_system_get_default_for_use(map->use) : texture_system_get_default_texture();
    if (!tex || !tex->internal_data) {
        return 0;
    }
    VULKAN_IMAGE* img = (VULKAN_IMAGE*)tex->internal_data;
    VkImageView view = img->view;
    if (view == VK_NULL_HANDLE) {
        return 0;
    }
    VkSampler sampler = vulkan_mdi_resolve_sampler(context, state, map);

    u32 slot = state->entry_count;
    for (u32 i = 0; i < state->entry_count; ++i) {
        const VULKAN_MDI_BINDLESS_ENTRY* e = &state->entries[i];
        if (e->image_serial == img->serial && e->sampler == sampler) {
            return i;
        }
        if (!e->image_serial && slot == state->entry_count) slot = i;
    }

    if (slot >= VULKAN_MDI_MAX_BINDLESS_TEXTURES) {
        return 0;
    }
    if (slot == state->entry_count) state->entry_count++;
    state->entries[slot] = (VULKAN_MDI_BINDLESS_ENTRY){.image_serial = img->serial, .sampler = sampler};

    VkDescriptorImageInfo img_info = {0};
    img_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    img_info.imageView = view;
    img_info.sampler = sampler;

    VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = state->bindless_set;
    write.dstBinding = 0;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &img_info;
    vkUpdateDescriptorSets(context->device.logical_device, 1, &write, 0, 0);

    return slot;
}

void vulkan_mdi_image_forget(VULKAN_CONTEXT* context, u32 image_serial) {
    render_resources_lock();
    VULKAN_MDI_STATE* state = context->mdi_state;
    for (u32 i = 0; state && image_serial && i < state->entry_count; ++i) {
        if (state->entries[i].image_serial == image_serial) state->entries[i] = (VULKAN_MDI_BINDLESS_ENTRY){0};
    }
    render_resources_unlock();
}

static VULKAN_MDI_STATE* vulkan_mdi_state_get(VULKAN_CONTEXT* context) {
    render_resources_lock();
    if (!context->mdi_state) {
        context->mdi_state = yallocate_aligned(sizeof(VULKAN_MDI_STATE), 8, MEMORY_TAG_VULKAN);
        yzero_memory(context->mdi_state, sizeof(VULKAN_MDI_STATE));
    }
    VULKAN_MDI_STATE* state = context->mdi_state;
    render_resources_unlock();
    return state;
}

// All textures of materials in one descriptor set, which shaders index by their numbers.
static b8 mdi_textures_init_locked(VULKAN_CONTEXT* context, VULKAN_MDI_STATE* state) {
    if (state->textures_initialized || state->textures_failed) {
        return state->textures_initialized;
    }
    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;
    state->textures_failed = true;

    // Default fallback sampler.
    VkSamplerCreateInfo samp_info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samp_info.magFilter = VK_FILTER_LINEAR;
    samp_info.minFilter = VK_FILTER_LINEAR;
    samp_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samp_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samp_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samp_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samp_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samp_info.maxAnisotropy = 1.0f;
    samp_info.maxLod = VK_LOD_CLAMP_NONE;
    if (!vulkan_result_is_success(vkCreateSampler(device, &samp_info, alloc, &state->default_sampler))) {
        PRINT_ERROR("vulkan_mdi: failed to create default sampler.");
        return false;
    }

    // Bindless sampled texture array (partially bound + update after bind).
    VkDescriptorSetLayoutBinding bindless_binding = {0};
    bindless_binding.binding = 0;
    bindless_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindless_binding.descriptorCount = VULKAN_MDI_MAX_BINDLESS_TEXTURES;
    bindless_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorBindingFlags binding_flags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    flags_info.bindingCount = 1;
    flags_info.pBindingFlags = &binding_flags;

    VkDescriptorSetLayoutCreateInfo bindless_layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    bindless_layout_info.pNext = &flags_info;
    bindless_layout_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    bindless_layout_info.bindingCount = 1;
    bindless_layout_info.pBindings = &bindless_binding;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &bindless_layout_info, alloc, &state->bindless_set_layout))) {
        PRINT_ERROR("vulkan_mdi: failed to create bindless descriptor set layout.");
        return false;
    }

    // Bindless descriptor pool & single persistent set.
    VkDescriptorPoolSize bindless_pool_size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VULKAN_MDI_MAX_BINDLESS_TEXTURES};
    VkDescriptorPoolCreateInfo bindless_pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    bindless_pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    bindless_pool_info.poolSizeCount = 1;
    bindless_pool_info.pPoolSizes = &bindless_pool_size;
    bindless_pool_info.maxSets = 1;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &bindless_pool_info, alloc, &state->bindless_pool))) {
        PRINT_ERROR("vulkan_mdi: failed to create bindless descriptor pool.");
        return false;
    }

    VkDescriptorSetAllocateInfo bindless_alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    bindless_alloc.descriptorPool = state->bindless_pool;
    bindless_alloc.descriptorSetCount = 1;
    bindless_alloc.pSetLayouts = &state->bindless_set_layout;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &bindless_alloc, &state->bindless_set))) {
        PRINT_ERROR("vulkan_mdi: failed to allocate bindless descriptor set.");
        return false;
    }

    // Seed slot 0 with the default texture so index 0 is always valid.
    vulkan_mdi_register_texture(context, state, 0);
    state->textures_initialized = true;
    state->textures_failed = false;
    return true;
}

// The main thread looks up numbers while the Render Thread draws.
static b8 vulkan_mdi_textures_init(VULKAN_CONTEXT* context, VULKAN_MDI_STATE* state) {
    render_resources_lock();
    const b8 result = mdi_textures_init_locked(context, state);
    render_resources_unlock();
    return result;
}

// Where the MDI variant of shader.wgsl finds its resources, see the set layouts in vulkan_mdi_init.
static const YNAGA_BINDING vulkan_mdi_world_bindings[] = {
    // {group, binding, set, vulkan_binding}: a sampler and its texture share one descriptor.
    {2, 0, 0, 1}, {2, 1, 0, 1},  // shadow_map
    {2, 2, 0, 2}, {2, 3, 0, 2},  // env_cubemap
    {2, 4, 0, 3}, {2, 5, 0, 3},  // irradiance_map
    {2, 6, 0, 4}, {2, 7, 0, 4},  // prefilter_map
    {2, 8, 0, 5}, {2, 9, 0, 5},  // brdf_lut
    {1, 0, 1, 0}, {1, 1, 1, 0},  // bindless textures
    {0, 1, 0, 7},                // light_grid
    {0, 2, 0, 8},                // material_buffer
};

static void vertex_attributes_get(VkVertexInputAttributeDescription out_attributes[5]) {
    const u32 offsets[5] = {offsetof(Vertex3D, position), offsetof(Vertex3D, normal), offsetof(Vertex3D, texcoord), offsetof(Vertex3D, color), offsetof(Vertex3D, tangent)};
    const VkFormat formats[5] = {VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT};
    for (u32 i = 0; i < 5; ++i) {
        out_attributes[i] = (VkVertexInputAttributeDescription){.location = i, .format = formats[i], .offset = offsets[i]};
    }
}

static VULKAN_MDI_PIPELINE* pipeline_find(VULKAN_MDI_STATE* state, const char* shader, u32 variant) {
    for (u32 i = 0; i < state->pipelines_end; ++i) {
        VULKAN_MDI_PIPELINE* pipeline = &state->pipelines[i];
        if (pipeline->variant == variant && strings_equal(pipeline->shader, shader)) return pipeline;
    }
    return 0;
}

// A new one is failed until something is put into it.
static VULKAN_MDI_PIPELINE* pipeline_add(VULKAN_MDI_STATE* state, const char* shader, u32 variant) {
    for (u32 i = 0; i < VULKAN_MDI_MAX_PIPELINES; ++i) {
        VULKAN_MDI_PIPELINE* pipeline = &state->pipelines[i];
        if (pipeline->shader[0]) continue;
        yzero_memory(pipeline, sizeof(*pipeline));
        snprintf(pipeline->shader, sizeof(pipeline->shader), "%s", shader);
        pipeline->variant = variant;
        pipeline->failed = true;
        state->pipelines_end = YMAX(state->pipelines_end, i + 1);
        return pipeline;
    }
    PRINT_ERROR("vulkan_mdi: there are too many pipelines.");
    return 0;
}

// Returns 0 if there is none, because the shader is wrong.
static VULKAN_PIPELINE* world_pipeline_get(VULKAN_CONTEXT* context, VULKAN_MDI_STATE* state, VULKAN_RENDERPASS* pass, const char* shader, u32 variant) {
    VULKAN_MDI_PIPELINE* entry = pipeline_find(state, shader, variant);
    if (entry) {
        return entry->failed ? 0 : &entry->pipeline;
    }
    entry = pipeline_add(state, shader, variant);
    if (!entry) {
        return 0;
    }
    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    u32 binding_count = sizeof(vulkan_mdi_world_bindings) / sizeof(vulkan_mdi_world_bindings[0]);
    char defined_names[64];
    snprintf(defined_names, sizeof(defined_names), "VULKAN MDI%s%s%s", pass->view_mask ? " MULTIVIEW" : "",
             (variant & SHADER_VARIANT_CUTOUT) ? " CUTOUT" : "", (variant & SHADER_VARIANT_DOUBLE_SIDED) ? " DOUBLE_SIDED" : "");
    VkShaderModule vert_mod = vulkan_wgsl_module_create(context, shader, YNAGA_STAGE_VERTEX, "vs_main", defined_names, vulkan_mdi_world_bindings, binding_count);
    VkShaderModule frag_mod = vert_mod ? vulkan_wgsl_module_create(context, shader, YNAGA_STAGE_FRAGMENT, "fs_main", defined_names, vulkan_mdi_world_bindings, binding_count) : 0;
    if (!vert_mod || !frag_mod) {
        if (vert_mod) {
            vkDestroyShaderModule(device, vert_mod, alloc);
        }
        return 0;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    yzero_memory(stages, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "vs_main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "fs_main";

    VkVertexInputAttributeDescription attrs[5];
    vertex_attributes_get(attrs);

    VkDescriptorSetLayout set_layouts[2] = {state->global_set_layout, state->bindless_set_layout};

    VkViewport viewport = {0};
    viewport.width = (f32)(context->framebuffer_width > 0 ? context->framebuffer_width : 1280);
    viewport.height = (f32)(context->framebuffer_height > 0 ? context->framebuffer_height : 720);
    viewport.maxDepth = 1.0f;
    VkRect2D scissor = {0};
    scissor.extent.width = (u32)viewport.width;
    scissor.extent.height = (u32)viewport.height;

    VULKAN_PIPELINE_CONFIG pipe_cfg = {0};
    pipe_cfg.renderpass = pass;
    pipe_cfg.stride = sizeof(Vertex3D);
    pipe_cfg.attribute_count = 5;
    pipe_cfg.attributes = attrs;
    pipe_cfg.descriptor_set_layout_count = 2;
    pipe_cfg.descriptor_set_layouts = set_layouts;
    pipe_cfg.stage_count = 2;
    pipe_cfg.stages = stages;
    pipe_cfg.viewport = viewport;
    pipe_cfg.scissor = scissor;
    pipe_cfg.cull_mode = (variant & SHADER_VARIANT_DOUBLE_SIDED) ? FACE_CULL_MODE_NONE : FACE_CULL_MODE_BACK;
    pipe_cfg.is_wireframe = false;
    pipe_cfg.shader_flags = SHADER_FLAG_DEPTH_TEST | SHADER_FLAG_DEPTH_WRITE;
    pipe_cfg.push_constant_range_count = 0;
    pipe_cfg.push_constant_ranges = 0;

    b8 pipe_ok = vulkan_graphics_pipeline_create(context, &pipe_cfg, &entry->pipeline);
    vkDestroyShaderModule(device, vert_mod, alloc);
    vkDestroyShaderModule(device, frag_mod, alloc);
    if (!pipe_ok) {
        PRINT_ERROR("vulkan_mdi: failed to create graphics pipeline.");
        return 0;
    }
    entry->failed = false;
    return &entry->pipeline;
}

static b8 vulkan_mdi_init(VULKAN_CONTEXT* context) {
    VULKAN_MDI_STATE* state = vulkan_mdi_state_get(context);
    if (state->initialized) {
        return true;
    }
    if (state->failed) {
        return false;
    }

    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    if (!vulkan_mdi_textures_init(context, state)) {
        goto fail;
    }

    // Set 0 layout: binding 0 UBO, bindings 1..5 combined image samplers, bindings 6 to 8 SSBOs (draws, light_grid and
    // material_buffer).
    VkDescriptorSetLayoutBinding global_bindings[9];
    yzero_memory(global_bindings, sizeof(global_bindings));
    global_bindings[0].binding = 0;
    global_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    global_bindings[0].descriptorCount = 1;
    global_bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    for (u32 i = 1; i <= 5; ++i) {
        global_bindings[i].binding = i;
        global_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        global_bindings[i].descriptorCount = 1;
        global_bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    global_bindings[6].binding = 6;
    global_bindings[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    global_bindings[6].descriptorCount = 1;
    global_bindings[6].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    global_bindings[7] = global_bindings[6];
    global_bindings[7].binding = 7;
    global_bindings[7].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    global_bindings[8] = global_bindings[7];
    global_bindings[8].binding = 8;
    global_bindings[8].stageFlags |= VK_SHADER_STAGE_VERTEX_BIT;  // for vertex()

    VkDescriptorSetLayoutCreateInfo global_layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    global_layout_info.bindingCount = 9;
    global_layout_info.pBindings = global_bindings;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &global_layout_info, alloc, &state->global_set_layout))) {
        PRINT_ERROR("vulkan_mdi: failed to create global descriptor set layout.");
        goto fail;
    }

    // Global descriptor pool & sets (one per swapchain image/slot).
    VkDescriptorPoolSize global_pool_sizes[3] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 * VULKAN_MAX_SWAPCHAIN_IMAGES},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * VULKAN_MAX_SWAPCHAIN_IMAGES},
    };
    VkDescriptorPoolCreateInfo global_pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    global_pool_info.poolSizeCount = 3;
    global_pool_info.pPoolSizes = global_pool_sizes;
    global_pool_info.maxSets = VULKAN_MAX_SWAPCHAIN_IMAGES;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &global_pool_info, alloc, &state->global_pool))) {
        PRINT_ERROR("vulkan_mdi: failed to create global descriptor pool.");
        goto fail;
    }

    VkDescriptorSetLayout global_layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        global_layouts[i] = state->global_set_layout;
    }
    VkDescriptorSetAllocateInfo global_alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    global_alloc.descriptorPool = state->global_pool;
    global_alloc.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    global_alloc.pSetLayouts = global_layouts;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &global_alloc, state->global_sets))) {
        PRINT_ERROR("vulkan_mdi: failed to allocate global descriptor sets.");
        goto fail;
    }

    // Create & bind the host-visible UBO (one slice per swapchain slot).
    u64 ubo_total = (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * VULKAN_MDI_GLOBAL_UBO_STRIDE;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, ubo_total, false, &state->global_ubo_buffer) ||
        !renderer_renderbuffer_bind(&state->global_ubo_buffer, 0)) {
        PRINT_ERROR("vulkan_mdi: failed to create/bind the UBO.");
        goto fail;
    }

    state->initialized = true;
    PRINT_INFO("Vulkan bindless Multi-Draw Indirect world pipeline ready (max %u draws, %u textures).", VULKAN_MDI_MAX_DRAWS, VULKAN_MDI_MAX_BINDLESS_TEXTURES);
    return true;

fail:
    state->failed = true;
    return false;
}

void vulkan_mdi_shutdown(VULKAN_CONTEXT* context) {
    if (!context || !context->mdi_state) {
        return;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    if (state->draw_cpu_scratch) {
        yfree(state->draw_cpu_scratch);
        state->draw_cpu_scratch = 0;
    }
    if (state->draw_ssbo_buffer.internal_data) {
        renderer_renderbuffer_unbind(&state->draw_ssbo_buffer);
        renderer_renderbuffer_destroy(&state->draw_ssbo_buffer);
    }
    if (state->global_ubo_buffer.internal_data) {
        renderer_renderbuffer_unbind(&state->global_ubo_buffer);
        renderer_renderbuffer_destroy(&state->global_ubo_buffer);
    }
    for (u32 i = 0; i < state->pipelines_end; ++i) vulkan_pipeline_destroy(context, &state->pipelines[i].pipeline);
    if (state->bindless_pool) {
        vkDestroyDescriptorPool(device, state->bindless_pool, alloc);
    }
    if (state->global_pool) {
        vkDestroyDescriptorPool(device, state->global_pool, alloc);
    }
    if (state->bindless_set_layout) {
        vkDestroyDescriptorSetLayout(device, state->bindless_set_layout, alloc);
    }
    if (state->global_set_layout) {
        vkDestroyDescriptorSetLayout(device, state->global_set_layout, alloc);
    }
    if (state->default_sampler) {
        vkDestroySampler(device, state->default_sampler, alloc);
    }

    for (u32 i = 0; i < 2; ++i) {
        VULKAN_MDI_SHADOW* shadow = &state->shadows[i];
        if (shadow->pool) vkDestroyDescriptorPool(device, shadow->pool, alloc);
        if (shadow->set_layout) vkDestroyDescriptorSetLayout(device, shadow->set_layout, alloc);
    }

    if (state->cube_vb.internal_data) {
        renderer_renderbuffer_unbind(&state->cube_vb);
        renderer_renderbuffer_destroy(&state->cube_vb);
    }
    if (state->cube_ib.internal_data) {
        renderer_renderbuffer_unbind(&state->cube_ib);
        renderer_renderbuffer_destroy(&state->cube_ib);
    }
    if (state->cube_draw_ubo.internal_data) {
        renderer_renderbuffer_unbind(&state->cube_draw_ubo);
        renderer_renderbuffer_destroy(&state->cube_draw_ubo);
    }
    if (state->cube_pipeline.handle || state->cube_pipeline.pipeline_layout) {
        vulkan_pipeline_destroy(context, &state->cube_pipeline);
    }
    if (state->cube_pool) {
        vkDestroyDescriptorPool(device, state->cube_pool, alloc);
    }
    if (state->cube_set_layout) {
        vkDestroyDescriptorSetLayout(device, state->cube_set_layout, alloc);
    }

    yfree(state);
    context->mdi_state = 0;
}

// The object buffer is shared by the world and shadow draws, which can each be unavailable on their own.
static b8 vulkan_mdi_object_buffer_init(VULKAN_CONTEXT* context) {
    VULKAN_MDI_STATE* state = vulkan_mdi_state_get(context);
    if (state->draw_cpu_scratch) {
        return true;
    }
    if (state->objects_failed) {
        return false;
    }
    u64 total = (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, total, false, &state->draw_ssbo_buffer) ||
        !renderer_renderbuffer_bind(&state->draw_ssbo_buffer, 0)) {
        PRINT_ERROR("vulkan_mdi: failed to create/bind the object buffer.");
        state->objects_failed = true;
        return false;
    }
    state->draw_cpu_scratch = yallocate_aligned((u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA), 16, MEMORY_TAG_RENDERER);
    return true;
}

u32 vulkan_renderer_texture_number_get(RENDERER_PLUGIN* plugin, const struct TEXTURE_MAP* map) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context->device.supports_bindless || !context->device.supports_multi_draw_indirect) {
        return 0;
    }
    VULKAN_MDI_STATE* state = vulkan_mdi_state_get(context);
    render_resources_lock();
    const u32 number = mdi_textures_init_locked(context, state) ? vulkan_mdi_register_texture(context, state, map) : 0;
    render_resources_unlock();
    return number;
}

b8 vulkan_renderer_mdi_objects_update(RENDERER_PLUGIN* plugin, RENDERPASS* pass, const RHI_MDI_OBJECT* objects, u32 object_count, u64 revision) {
    if (!plugin || !pass || !pass->internal_data || !objects || object_count == 0 || object_count > VULKAN_MDI_MAX_DRAWS) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.supports_multi_draw_indirect || !vulkan_mdi_object_buffer_init(context)) {
        return false;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;

    u32 set_index = context->image_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->image_index : 0;
    u64 slot_revision = state->draw_slot_revision[set_index];
    if (slot_revision == revision) {
        return true;
    }

    u64 slot_offset = (u64)set_index * (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
    for (u32 i = 0; i < object_count;) {
        if (objects[i].revision <= slot_revision) {
            ++i;
            continue;
        }
        // Find the end of this range of changed objects.
        u32 first = i;
        u32 end = i + 1;
        for (; i < object_count && i < end + VULKAN_MDI_UPLOAD_GAP; ++i) {
            if (objects[i].revision > slot_revision) {
                end = i + 1;
            }
        }
        for (u32 k = first; k < end; ++k) {
            VULKAN_MDI_DRAW_DATA* draw = &state->draw_cpu_scratch[k - first];
            draw->model = objects[k].model;
            draw->material = objects[k].material;
        }
        if (!renderer_renderbuffer_load_range(
                &state->draw_ssbo_buffer,
                slot_offset + (u64)first * sizeof(VULKAN_MDI_DRAW_DATA),
                (u64)(end - first) * sizeof(VULKAN_MDI_DRAW_DATA),
                state->draw_cpu_scratch)) {
            return false;
        }
        i = end;
    }
    state->draw_slot_revision[set_index] = revision;
    return true;
}

// With count_buffer, the GPU reads the number of draws from it, up to draw_count.
static void vulkan_mdi_draw(
    VULKAN_CONTEXT* context,
    VkCommandBuffer cmd,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset,
    u32 draw_count,
    RENDER_BUFFER* count_buffer,
    u64 count_offset) {
    const u32 stride = sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
    VkBuffer indirect_vk = ((VULKAN_BUFFER*)indirect_buffer->internal_data)->handle;
    // The same function: part of Vulkan 1.2, an extension before that.
    PFN_vkCmdDrawIndexedIndirectCount draw_with_count = vkCmdDrawIndexedIndirectCount ? vkCmdDrawIndexedIndirectCount : vkCmdDrawIndexedIndirectCountKHR;
    if (count_buffer && count_buffer->internal_data && context->device.supports_draw_indirect_count && draw_with_count) {
        VkBuffer count_vk = ((VULKAN_BUFFER*)count_buffer->internal_data)->handle;
        draw_with_count(cmd, indirect_vk, indirect_offset, count_vk, count_offset, draw_count, stride);
    } else {
        vkCmdDrawIndexedIndirect(cmd, indirect_vk, indirect_offset, draw_count, stride);
    }
}

b8 vulkan_renderer_mdi_world_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_DRAW_RANGE* ranges,
    u32 range_count) {
    if (!plugin || !pass || !pass->internal_data || !globals || range_count == 0 || range_count > VULKAN_MDI_MAX_RANGES || !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.supports_bindless || !context->device.supports_multi_draw_indirect) {
        return false;
    }
    if (!vulkan_mdi_init(context)) {
        return false;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    // All of them first, because this has to draw everything or nothing.
    VULKAN_PIPELINE* pipelines[VULKAN_MDI_MAX_RANGES];
    for (u32 i = 0; i < range_count; ++i) {
        pipelines[i] = world_pipeline_get(context, state, (VULKAN_RENDERPASS*)pass->internal_data, ranges[i].shader, ranges[i].variant);
        if (ranges[i].draw_count > VULKAN_MDI_MAX_DRAWS || !pipelines[i]) {
            return false;
        }
    }
    if (!state->draw_cpu_scratch || !vulkan_materials_ensure(plugin)) {
        return false;  // vulkan_renderer_mdi_objects_update comes first.
    }

    // Require valid cubemap views for the global IBL samplers.
    if (!globals->env_cubemap || !globals->env_cubemap->texture || !globals->env_cubemap->texture->internal_data ||
        !globals->irradiance_map || !globals->irradiance_map->texture || !globals->irradiance_map->texture->internal_data ||
        !globals->prefilter_map || !globals->prefilter_map->texture || !globals->prefilter_map->texture->internal_data) {
        return false;
    }

    // Pack global UBO.
    u8 ubo[VULKAN_MDI_GLOBAL_UBO_MAX_SIZE];
    u64 ubo_size = global_ubo_write(globals, pass->eye_count, ubo);

    u32 set_index = context->image_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->image_index : 0;
    u64 ubo_offset = (u64)set_index * VULKAN_MDI_GLOBAL_UBO_STRIDE;
    u64 ssbo_slot_size = (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
    u64 ssbo_offset = (u64)set_index * ssbo_slot_size;

    if (!renderer_renderbuffer_load_range(&state->global_ubo_buffer, ubo_offset, ubo_size, ubo)) {
        return false;
    }

    // Update Set 0 for this frame slot.
    VkDescriptorBufferInfo ubo_info = {
        ((VULKAN_BUFFER*)state->global_ubo_buffer.internal_data)->handle,
        ubo_offset,
        ubo_size};
    VkDescriptorBufferInfo ssbo_info = {
        ((VULKAN_BUFFER*)state->draw_ssbo_buffer.internal_data)->handle,
        ssbo_offset,
        ssbo_slot_size};

    const TEXTURE_MAP* global_maps[5] = {
        globals->shadow_map,
        globals->env_cubemap,
        globals->irradiance_map,
        globals->prefilter_map,
        globals->brdf_lut};
    VkDescriptorImageInfo global_img_infos[5];
    for (u32 i = 0; i < 5; ++i) {
        TEXTURE* t = (global_maps[i] && global_maps[i]->texture && global_maps[i]->texture->internal_data)
            ? global_maps[i]->texture
            : texture_system_get_default_texture();
        global_img_infos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        global_img_infos[i].imageView = ((VULKAN_IMAGE*)t->internal_data)->view;
        global_img_infos[i].sampler = vulkan_mdi_resolve_sampler(context, state, global_maps[i]);
    }

    VkDescriptorSet global_set = state->global_sets[set_index];
    VkDescriptorBufferInfo light_info = vulkan_light_grid_descriptor_get(context, set_index);
    VkDescriptorBufferInfo materials_info = vulkan_materials_descriptor_get(context, set_index);
    VkWriteDescriptorSet writes[9];
    yzero_memory(writes, sizeof(writes));
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = global_set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &ubo_info;
    for (u32 i = 0; i < 5; ++i) {
        writes[1 + i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1 + i].dstSet = global_set;
        writes[1 + i].dstBinding = 1 + i;
        writes[1 + i].descriptorCount = 1;
        writes[1 + i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1 + i].pImageInfo = &global_img_infos[i];
    }
    writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[6].dstSet = global_set;
    writes[6].dstBinding = 6;
    writes[6].descriptorCount = 1;
    writes[6].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[6].pBufferInfo = &ssbo_info;
    writes[7] = writes[6];
    writes[7].dstBinding = 7;
    writes[7].pBufferInfo = &light_info;
    writes[8] = writes[6];
    writes[8].dstBinding = 8;
    writes[8].pBufferInfo = &materials_info;
    vkUpdateDescriptorSets(context->device.logical_device, 9, writes, 0, 0);

    // One call for each pipeline that is needed. Usually that is a single one.
    VULKAN_COMMAND_BUFFER* cmd = &context->graphics_command_buffers[context->command_buffer_index];
    VkDescriptorSet sets[2] = {global_set, state->bindless_set};
    vkCmdBindDescriptorSets(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[0]->pipeline_layout, 0, 2, sets, 0, 0);
    for (u32 i = 0; i < range_count; ++i) {
        vkCmdBindPipeline(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines[i]->handle);
        vulkan_mdi_draw(context, cmd->handle, indirect_buffer, ranges[i].indirect_offset, ranges[i].draw_count, count_buffer, ranges[i].count_offset);
    }

    // Invalidate cached regular-shader state so subsequent transparent/fallback draws rebind cleanly.
    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    return true;
}

static b8 vulkan_mdi_shadow_init(RENDERER_PLUGIN* plugin, b8 needs_material) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    if (!state || !state->draw_cpu_scratch) {
        return false;  // vulkan_renderer_mdi_objects_update comes first.
    }
    VULKAN_MDI_SHADOW* shadow = &state->shadows[needs_material ? 1 : 0];
    if (shadow->initialized || shadow->failed) {
        return shadow->initialized;
    }
    // Those of [1] also need the values and textures of their materials.
    if (needs_material && (!context->device.supports_bindless || !vulkan_mdi_textures_init(context, state) || !vulkan_materials_ensure(plugin))) {
        shadow->failed = true;
        return false;
    }
    const u32 buffer_count = needs_material ? 2 : 1;

    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    // draws and material_buffer.
    const VkDescriptorSetLayoutBinding buffer_bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, 0},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0}};
    VkDescriptorSetLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout_info.bindingCount = buffer_count;
    layout_info.pBindings = buffer_bindings;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &layout_info, alloc, &shadow->set_layout))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create descriptor set layout.");
        goto fail;
    }

    VkDescriptorPoolSize pool_size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, buffer_count * VULKAN_MAX_SWAPCHAIN_IMAGES};
    VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    pool_info.maxSets = VULKAN_MAX_SWAPCHAIN_IMAGES;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &pool_info, alloc, &shadow->pool))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create descriptor pool.");
        goto fail;
    }

    VkDescriptorSetLayout layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        layouts[i] = shadow->set_layout;
    }
    VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc_info.descriptorPool = shadow->pool;
    alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    alloc_info.pSetLayouts = layouts;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &alloc_info, shadow->sets))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to allocate descriptor sets.");
        goto fail;
    }

    // Written once: the shadows can take several passes in one frame, and a set must not change once it is bound.
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        const u64 slot_size = (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
        VkDescriptorBufferInfo buf_infos[2] = {{((VULKAN_BUFFER*)state->draw_ssbo_buffer.internal_data)->handle, i * slot_size, slot_size}};
        if (needs_material) buf_infos[1] = vulkan_materials_descriptor_get(context, i);
        VkWriteDescriptorSet writes[2];
        for (u32 b = 0; b < buffer_count; ++b) {
            writes[b] = (VkWriteDescriptorSet){
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = shadow->sets[i],
                .dstBinding = b,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &buf_infos[b]};
        }
        vkUpdateDescriptorSets(device, buffer_count, writes, 0, 0);
    }

    shadow->initialized = true;
    return true;

fail:
    shadow->failed = true;
    return false;
}

// shader and variant are those of RHI_MDI_SHADOW_CASCADE_BATCH. Returns 0 if there is no pipeline.
static VULKAN_PIPELINE* shadow_pipeline_get(RENDERER_PLUGIN* plugin, VULKAN_RENDERPASS* pass, const char* shader, u32 variant) {
    const b8 needs_material = shader != 0;
    const b8 cutout = needs_material && (variant & SHADER_VARIANT_CUTOUT) != 0;
    if (!needs_material) shader = "shaders/shadow.wgsl";
    variant = VULKAN_MDI_VARIANT_SHADOW | (cutout ? SHADER_VARIANT_CUTOUT : 0);
    if (!vulkan_mdi_shadow_init(plugin, needs_material)) {
        return 0;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    VULKAN_MDI_PIPELINE* entry = pipeline_find(state, shader, variant);
    if (entry) {
        return entry->failed ? 0 : &entry->pipeline;
    }
    entry = pipeline_add(state, shader, variant);
    if (!entry) {
        return 0;
    }
    const VULKAN_MDI_SHADOW* shadow = &state->shadows[needs_material ? 1 : 0];
    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    const YNAGA_BINDING bindings[] = {{1, 0, 1, 0}, {1, 1, 1, 0}};  // as in vulkan_mdi_world_bindings
    const char* defined_names = cutout ? "VULKAN MDI MATERIAL CUTOUT" : needs_material ? "VULKAN MDI MATERIAL" : "VULKAN MDI";
    VkShaderModule vert_mod = vulkan_wgsl_module_create(context, shader, YNAGA_STAGE_VERTEX, "vs_main", defined_names, bindings, needs_material ? 2 : 0);
    VkShaderModule frag_mod = cutout && vert_mod ? vulkan_wgsl_module_create(context, shader, YNAGA_STAGE_FRAGMENT, "fs_main", defined_names, bindings, 2) : 0;
    if (!vert_mod || (cutout && !frag_mod)) {
        if (vert_mod) vkDestroyShaderModule(device, vert_mod, alloc);
        return 0;
    }

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "vs_main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "fs_main";

    VkVertexInputAttributeDescription attrs[5];
    vertex_attributes_get(attrs);
    const VkDescriptorSetLayout set_layouts[2] = {shadow->set_layout, state->bindless_set_layout};

    range pc_range = {0, needs_material ? sizeof(VULKAN_MDI_SHADOW_CONSTANTS) : sizeof(Matrice4)};
    VkViewport viewport = {0, 0, 2048.0f, 2048.0f, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {2048, 2048}};

    VULKAN_PIPELINE_CONFIG pipe_cfg = {0};
    pipe_cfg.renderpass = pass;
    pipe_cfg.stride = sizeof(Vertex3D);
    pipe_cfg.attribute_count = 5;
    pipe_cfg.attributes = attrs;
    pipe_cfg.descriptor_set_layout_count = needs_material ? 2 : 1;
    pipe_cfg.descriptor_set_layouts = (VkDescriptorSetLayout*)set_layouts;
    pipe_cfg.stage_count = cutout ? 2 : 1;
    pipe_cfg.stages = stages;
    pipe_cfg.viewport = viewport;
    pipe_cfg.scissor = scissor;
    pipe_cfg.cull_mode = FACE_CULL_MODE_NONE;
    pipe_cfg.is_wireframe = false;
    pipe_cfg.shader_flags = SHADER_FLAG_DEPTH_TEST | SHADER_FLAG_DEPTH_WRITE;
    pipe_cfg.push_constant_range_count = 1;
    pipe_cfg.push_constant_ranges = &pc_range;

    b8 ok = vulkan_graphics_pipeline_create(context, &pipe_cfg, &entry->pipeline);
    vkDestroyShaderModule(device, vert_mod, alloc);
    if (frag_mod) vkDestroyShaderModule(device, frag_mod, alloc);
    if (!ok) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create graphics pipeline.");
        return 0;
    }

    entry->failed = false;
    PRINT_INFO("Vulkan Multi-Draw Indirect shadow pipeline ready%s (max %u casters).", cutout ? " for casters with holes" : needs_material ? " for casters with a vertex()" : "", VULKAN_MDI_MAX_DRAWS);
    return &entry->pipeline;
}

b8 vulkan_renderer_mdi_shader_prepare(RENDERER_PLUGIN* plugin, RENDERPASS* pass, const char* shader, u32 variant, b8 is_shadow) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context->device.supports_bindless || !context->device.supports_multi_draw_indirect || !vulkan_mdi_object_buffer_init(context) || !vulkan_mdi_init(context)) {
        return true;
    }
    if (is_shadow) {
        return !vulkan_mdi_shadow_init(plugin, true) || shadow_pipeline_get(plugin, (VULKAN_RENDERPASS*)pass->internal_data, shader, variant) != 0;
    }
    return world_pipeline_get(context, (VULKAN_MDI_STATE*)context->mdi_state, (VULKAN_RENDERPASS*)pass->internal_data, shader, variant) != 0;
}

void vulkan_renderer_mdi_shader_release(RENDERER_PLUGIN* plugin, const char* shader) {
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    for (u32 i = 0; state && shader[0] && i < state->pipelines_end; ++i) {
        VULKAN_MDI_PIPELINE* pipeline = &state->pipelines[i];
        if (strings_equal(pipeline->shader, shader)) {
            vulkan_pipeline_destroy(context, &pipeline->pipeline);
            yzero_memory(pipeline, sizeof(*pipeline));
        }
    }
}

b8 vulkan_renderer_mdi_shadow_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count) {
    if (!plugin || !pass || !pass->internal_data || !indirect_buffer || !indirect_buffer->internal_data || !cascades || cascade_count == 0) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.supports_multi_draw_indirect) {
        return false;
    }
    for (u32 c = 0; c < cascade_count; ++c) {
        if (cascades[c].draw_count > 0 && !shadow_pipeline_get(plugin, (VULKAN_RENDERPASS*)pass->internal_data, cascades[c].shader, cascades[c].variant)) {
            return false;
        }
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;

    u32 set_index = context->image_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->image_index : 0;

    VULKAN_COMMAND_BUFFER* cmd = &context->graphics_command_buffers[context->command_buffer_index];

    for (u32 c = 0; c < cascade_count; ++c) {
        if (cascades[c].draw_count == 0) {
            continue;
        }
        const b8 needs_material = cascades[c].shader != 0;
        const VULKAN_PIPELINE* pipeline = shadow_pipeline_get(plugin, (VULKAN_RENDERPASS*)pass->internal_data, cascades[c].shader, cascades[c].variant);
        const VULKAN_MDI_SHADOW* shadow = &state->shadows[needs_material ? 1 : 0];
        const VkDescriptorSet sets[2] = {shadow->sets[set_index], state->bindless_set};
        vkCmdBindPipeline(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->handle);
        vkCmdBindDescriptorSets(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline_layout, 0, needs_material ? 2 : 1, sets, 0, 0);
        VkViewport vp = {
            cascades[c].viewport.x,
            cascades[c].viewport.y,
            cascades[c].viewport.z,
            cascades[c].viewport.w,
            0.0f,
            1.0f};
        VkRect2D sc = {
            {(i32)cascades[c].scissor.x, (i32)cascades[c].scissor.y},
            {(u32)cascades[c].scissor.z, (u32)cascades[c].scissor.w}};
        vkCmdSetViewport(cmd->handle, 0, 1, &vp);
        vkCmdSetScissor(cmd->handle, 0, 1, &sc);
        const VULKAN_MDI_SHADOW_CONSTANTS constants = {cascades[c].light_space, cascades[c].view_position, cascades[c].time};
        vkCmdPushConstants(
            cmd->handle,
            pipeline->pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            needs_material ? sizeof(constants) : sizeof(Matrice4),
            &constants);
        vulkan_mdi_draw(
            context,
            cmd->handle,
            indirect_buffer,
            cascades[c].indirect_offset,
            cascades[c].draw_count,
            count_buffer,
            cascades[c].count_offset);
    }

    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    return true;
}

static b8 vulkan_instanced_cubes_init(VULKAN_CONTEXT* context, VULKAN_RENDERPASS* pass) {
    VULKAN_MDI_STATE* state = vulkan_mdi_state_get(context);
    if (state->cube_initialized) {
        return true;
    }
    if (state->cube_failed) {
        return false;
    }

    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    VkDescriptorSetLayoutBinding bindings[3];
    yzero_memory(bindings, sizeof(bindings));
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout_info.bindingCount = 3;
    layout_info.pBindings = bindings;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &layout_info, alloc, &state->cube_set_layout))) {
        PRINT_ERROR("vulkan_cubes: failed to create descriptor set layout.");
        goto fail;
    }

    VkDescriptorPoolSize pool_sizes[2] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * VULKAN_MAX_SWAPCHAIN_IMAGES},
    };
    VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = pool_sizes;
    pool_info.maxSets = VULKAN_MAX_SWAPCHAIN_IMAGES;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &pool_info, alloc, &state->cube_pool))) {
        PRINT_ERROR("vulkan_cubes: failed to create descriptor pool.");
        goto fail;
    }

    VkDescriptorSetLayout layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        layouts[i] = state->cube_set_layout;
    }
    VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc_info.descriptorPool = state->cube_pool;
    alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    alloc_info.pSetLayouts = layouts;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &alloc_info, state->cube_sets))) {
        PRINT_ERROR("vulkan_cubes: failed to allocate descriptor sets.");
        goto fail;
    }

    const char* defined_names = pass->view_mask ? "VULKAN MULTIVIEW" : "VULKAN";
    VkShaderModule vert_mod = vulkan_wgsl_module_create(context, "shaders/builtin.cube_instanced.wgsl", YNAGA_STAGE_VERTEX, "vs_main", defined_names, 0, 0);
    VkShaderModule frag_mod = vulkan_wgsl_module_create(context, "shaders/builtin.cube_instanced.wgsl", YNAGA_STAGE_FRAGMENT, "fs_main", defined_names, 0, 0);
    if (!vert_mod || !frag_mod) {
        if (vert_mod) vkDestroyShaderModule(device, vert_mod, alloc);
        if (frag_mod) vkDestroyShaderModule(device, frag_mod, alloc);
        goto fail;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    yzero_memory(stages, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "vs_main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "fs_main";

    VkVertexInputAttributeDescription attrs[2];
    yzero_memory(attrs, sizeof(attrs));
    attrs[0].location = 0;
    attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[0].offset = 0;
    attrs[1].location = 1;
    attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[1].offset = sizeof(f32) * 3;

    VkViewport viewport = {0};
    viewport.width = (f32)(context->framebuffer_width > 0 ? context->framebuffer_width : 1280);
    viewport.height = (f32)(context->framebuffer_height > 0 ? context->framebuffer_height : 720);
    viewport.maxDepth = 1.0f;
    VkRect2D scissor = {{0, 0}, {(u32)viewport.width, (u32)viewport.height}};

    VULKAN_PIPELINE_CONFIG pipe_cfg = {0};
    pipe_cfg.renderpass = pass;
    pipe_cfg.stride = sizeof(f32) * 6;
    pipe_cfg.attribute_count = 2;
    pipe_cfg.attributes = attrs;
    pipe_cfg.descriptor_set_layout_count = 1;
    pipe_cfg.descriptor_set_layouts = &state->cube_set_layout;
    pipe_cfg.stage_count = 2;
    pipe_cfg.stages = stages;
    pipe_cfg.viewport = viewport;
    pipe_cfg.scissor = scissor;
    pipe_cfg.cull_mode = FACE_CULL_MODE_BACK;
    pipe_cfg.is_wireframe = false;
    pipe_cfg.shader_flags = SHADER_FLAG_DEPTH_TEST | SHADER_FLAG_DEPTH_WRITE;

    b8 pipe_ok = vulkan_graphics_pipeline_create(context, &pipe_cfg, &state->cube_pipeline);
    vkDestroyShaderModule(device, vert_mod, alloc);
    vkDestroyShaderModule(device, frag_mod, alloc);
    if (!pipe_ok) {
        PRINT_ERROR("vulkan_cubes: failed to create graphics pipeline.");
        goto fail;
    }

    const f32* verts = 0;
    u32 vert_bytes = 0;
    const u32* indices = 0;
    u32 idx_bytes = 0;
    gpu_cube_unit_mesh_get(&verts, &vert_bytes, &indices, &idx_bytes);

    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * 256u, false, &state->cube_draw_ubo) ||
        !renderer_renderbuffer_bind(&state->cube_draw_ubo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, vert_bytes, false, &state->cube_vb) ||
        !renderer_renderbuffer_bind(&state->cube_vb, 0) ||
        !renderer_renderbuffer_load_range(&state->cube_vb, 0, vert_bytes, verts) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, idx_bytes, false, &state->cube_ib) ||
        !renderer_renderbuffer_bind(&state->cube_ib, 0) ||
        !renderer_renderbuffer_load_range(&state->cube_ib, 0, idx_bytes, indices)) {
        PRINT_ERROR("vulkan_cubes: failed to create/upload cube buffers.");
        goto fail;
    }

    state->cube_initialized = true;
    PRINT_INFO("Vulkan instanced cube stress pipeline ready.");
    return true;

fail:
    state->cube_failed = true;
    return false;
}

b8 vulkan_renderer_instanced_cubes_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset) {
    if (!plugin || !pass || !pass->internal_data || !draw_ubo_data || draw_ubo_size == 0 || draw_ubo_size > 256u ||
        !instances_ssbo || !instances_ssbo->internal_data ||
        !visible_indices_ssbo || !visible_indices_ssbo->internal_data ||
        !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !vulkan_instanced_cubes_init(context, (VULKAN_RENDERPASS*)pass->internal_data)) {
        return false;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;

    u32 set_index = context->image_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->image_index : 0;
    u64 ubo_offset = (u64)set_index * 256u;
    if (!renderer_renderbuffer_load_range(&state->cube_draw_ubo, ubo_offset, draw_ubo_size, draw_ubo_data)) {
        return false;
    }

    VkDescriptorBufferInfo ubo_info = {((VULKAN_BUFFER*)state->cube_draw_ubo.internal_data)->handle, ubo_offset, draw_ubo_size};
    VkDescriptorBufferInfo inst_info = {((VULKAN_BUFFER*)instances_ssbo->internal_data)->handle, 0, instances_ssbo->total_size};
    VkDescriptorBufferInfo vis_info = {((VULKAN_BUFFER*)visible_indices_ssbo->internal_data)->handle, 0, visible_indices_ssbo->total_size};

    VkDescriptorSet dst_set = state->cube_sets[set_index];
    VkWriteDescriptorSet writes[3];
    yzero_memory(writes, sizeof(writes));
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = dst_set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &ubo_info;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = dst_set;
    writes[1].dstBinding = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].pBufferInfo = &inst_info;
    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = dst_set;
    writes[2].dstBinding = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[2].pBufferInfo = &vis_info;
    vkUpdateDescriptorSets(context->device.logical_device, 3, writes, 0, 0);

    VULKAN_COMMAND_BUFFER* cmd = &context->graphics_command_buffers[context->command_buffer_index];
    vkCmdBindPipeline(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->cube_pipeline.handle);
    vkCmdBindDescriptorSets(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->cube_pipeline.pipeline_layout, 0, 1, &dst_set, 0, 0);

    VkBuffer vb = ((VULKAN_BUFFER*)state->cube_vb.internal_data)->handle;
    VkDeviceSize zero_off = 0;
    vkCmdBindVertexBuffers(cmd->handle, 0, 1, &vb, &zero_off);
    VkBuffer ib = ((VULKAN_BUFFER*)state->cube_ib.internal_data)->handle;
    vkCmdBindIndexBuffer(cmd->handle, ib, 0, VK_INDEX_TYPE_UINT32);

    VkBuffer indirect_vk = ((VULKAN_BUFFER*)indirect_buffer->internal_data)->handle;
    vkCmdDrawIndexedIndirect(cmd->handle, indirect_vk, indirect_offset, 1, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));

    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    context->bound_vertex_buffer = VK_NULL_HANDLE;
    context->bound_vertex_offset = 0;
    context->bound_index_buffer = VK_NULL_HANDLE;
    context->bound_index_offset = 0;
    return true;
}
