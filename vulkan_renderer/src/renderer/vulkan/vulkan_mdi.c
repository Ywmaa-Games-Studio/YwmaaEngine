#include "vulkan_mdi.h"

#include <stddef.h>

#include "vulkan_types.inl"
#include "vulkan_pipeline.h"
#include "vulkan_shader_compiler.h"
#include "vulkan_utils.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/math_types.h"
#include "renderer/gpu_driven.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/texture_system.h"

#define VULKAN_MDI_MAX_DRAWS 2048u
#define VULKAN_MDI_MAX_BINDLESS_TEXTURES 2048u
#define VULKAN_MDI_GLOBAL_UBO_STRIDE 1024u

typedef struct VULKAN_MDI_POINT_LIGHT {
    Vector4 color;
    Vector4 position;
    Vector4 params;
} VULKAN_MDI_POINT_LIGHT;

/** @brief Exact std140 match with mdi_global_uniform_object in builtin.mdi.*.glsl (976 bytes). */
typedef struct VULKAN_MDI_GLOBAL_UBO {
    Matrice4 projection;
    Matrice4 view;
    Matrice4 light_spaces[4];
    Vector4 cascade_splits;
    Vector4 ambient_color;
    Vector3 view_position;
    i32 mode;
    Vector4 pbr_params;
    Vector4 dir_light_color;
    Vector4 dir_light_direction;
    VULKAN_MDI_POINT_LIGHT point_lights[RHI_MDI_MAX_POINT_LIGHTS];
    i32 num_point_lights;
    f32 pad0;
    f32 pad1;
    f32 pad2;
} VULKAN_MDI_GLOBAL_UBO;

/** @brief Exact std430 match with mdi_draw_data in builtin.mdi.*.glsl (96 bytes). */
typedef struct VULKAN_MDI_DRAW_DATA {
    Matrice4 model;
    Vector4 diffuse_color;
    u32 diffuse_tex;
    u32 specular_tex;
    u32 normal_tex;
    f32 shininess;
} VULKAN_MDI_DRAW_DATA;

typedef struct VULKAN_MDI_BINDLESS_ENTRY {
    VkImageView view;
    VkSampler sampler;
    u32 tex_id;
    u32 tex_gen;
} VULKAN_MDI_BINDLESS_ENTRY;

typedef struct VULKAN_MDI_STATE {
    VULKAN_PIPELINE pipeline;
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

    VULKAN_MDI_BINDLESS_ENTRY entries[VULKAN_MDI_MAX_BINDLESS_TEXTURES];
    u32 entry_count;

    b8 initialized;
    b8 failed;

    // Shadow MDI pipeline & SSBO state (independent of bindless world state).
    VULKAN_PIPELINE shadow_pipeline;
    VkDescriptorSetLayout shadow_set_layout;
    VkDescriptorPool shadow_pool;
    VkDescriptorSet shadow_sets[VULKAN_MAX_SWAPCHAIN_IMAGES];
    RENDER_BUFFER shadow_model_ssbo;
    b8 shadow_initialized;
    b8 shadow_failed;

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
    TEXTURE* tex = (map && map->texture && map->texture->internal_data) ? map->texture : texture_system_get_default_texture();
    if (!tex || !tex->internal_data) {
        return 0;
    }
    VULKAN_IMAGE* img = (VULKAN_IMAGE*)tex->internal_data;
    VkImageView view = img->view;
    if (view == VK_NULL_HANDLE) {
        return 0;
    }
    VkSampler sampler = vulkan_mdi_resolve_sampler(context, state, map);

    for (u32 i = 0; i < state->entry_count; ++i) {
        const VULKAN_MDI_BINDLESS_ENTRY* e = &state->entries[i];
        if (e->view == view && e->sampler == sampler && e->tex_id == tex->id && e->tex_gen == tex->generation) {
            return i;
        }
    }

    if (state->entry_count >= VULKAN_MDI_MAX_BINDLESS_TEXTURES) {
        return 0;
    }

    u32 slot = state->entry_count++;
    state->entries[slot].view = view;
    state->entries[slot].sampler = sampler;
    state->entries[slot].tex_id = tex->id;
    state->entries[slot].tex_gen = tex->generation;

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

static VkShaderModule vulkan_mdi_compile_stage(VULKAN_CONTEXT* context, const char* file_name, glslang_stage_t stage) {
    RESOURCE text_resource;
    if (!resource_system_load(file_name, RESOURCE_TYPE_TEXT, 0, &text_resource)) {
        PRINT_ERROR("vulkan_mdi: unable to read shader '%s'.", file_name);
        return VK_NULL_HANDLE;
    }
    SpirVBinary spirv = compileShaderToSPIRV_Vulkan(
        stage,
        (const char*)text_resource.data,
        file_name,
        context->api_version_minor);
    resource_system_unload(&text_resource);
    if (spirv.size == 0 || !spirv.words) {
        PRINT_ERROR("vulkan_mdi: failed to compile shader '%s'.", file_name);
        return VK_NULL_HANDLE;
    }

    VkShaderModuleCreateInfo module_info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module_info.codeSize = (size_t)spirv.size;
    module_info.pCode = spirv.words;

    VkShaderModule module = VK_NULL_HANDLE;
    VkResult res = vkCreateShaderModule(context->device.logical_device, &module_info, context->allocator, &module);
    spirv_binary_free(&spirv);
    if (!vulkan_result_is_success(res)) {
        PRINT_ERROR("vulkan_mdi: vkCreateShaderModule failed for '%s': %s", file_name, vulkan_result_string(res, true));
        return VK_NULL_HANDLE;
    }
    return module;
}

static b8 vulkan_mdi_init(VULKAN_CONTEXT* context, VULKAN_RENDERPASS* pass) {
    if (!context->mdi_state) {
        context->mdi_state = yallocate_aligned(sizeof(VULKAN_MDI_STATE), 8, MEMORY_TAG_VULKAN);
        yzero_memory(context->mdi_state, sizeof(VULKAN_MDI_STATE));
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    if (state->initialized) {
        return true;
    }
    if (state->failed) {
        return false;
    }

    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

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
    if (!vulkan_result_is_success(vkCreateSampler(device, &samp_info, alloc, &state->default_sampler))) {
        PRINT_ERROR("vulkan_mdi: failed to create default sampler.");
        goto fail;
    }

    // Set 0 layout: binding 0 UBO, bindings 1..5 combined image samplers, binding 6 SSBO.
    VkDescriptorSetLayoutBinding global_bindings[7];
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
    global_bindings[6].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo global_layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    global_layout_info.bindingCount = 7;
    global_layout_info.pBindings = global_bindings;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &global_layout_info, alloc, &state->global_set_layout))) {
        PRINT_ERROR("vulkan_mdi: failed to create global descriptor set layout.");
        goto fail;
    }

    // Set 1 layout: bindless sampled texture array (partially bound + update after bind).
    VkDescriptorSetLayoutBinding bindless_binding = {0};
    bindless_binding.binding = 0;
    bindless_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindless_binding.descriptorCount = VULKAN_MDI_MAX_BINDLESS_TEXTURES;
    bindless_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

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
        goto fail;
    }

    // Global descriptor pool & sets (one per swapchain image/slot).
    VkDescriptorPoolSize global_pool_sizes[3] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 * VULKAN_MAX_SWAPCHAIN_IMAGES},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES},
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

    // Bindless descriptor pool & single persistent set.
    VkDescriptorPoolSize bindless_pool_size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VULKAN_MDI_MAX_BINDLESS_TEXTURES};
    VkDescriptorPoolCreateInfo bindless_pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    bindless_pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    bindless_pool_info.poolSizeCount = 1;
    bindless_pool_info.pPoolSizes = &bindless_pool_size;
    bindless_pool_info.maxSets = 1;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &bindless_pool_info, alloc, &state->bindless_pool))) {
        PRINT_ERROR("vulkan_mdi: failed to create bindless descriptor pool.");
        goto fail;
    }

    VkDescriptorSetAllocateInfo bindless_alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    bindless_alloc.descriptorPool = state->bindless_pool;
    bindless_alloc.descriptorSetCount = 1;
    bindless_alloc.pSetLayouts = &state->bindless_set_layout;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &bindless_alloc, &state->bindless_set))) {
        PRINT_ERROR("vulkan_mdi: failed to allocate bindless descriptor set.");
        goto fail;
    }

    // Compile shaders & build graphics pipeline.
    VkShaderModule vert_mod = vulkan_mdi_compile_stage(context, "shaders/builtin.mdi.vertex.glsl", GLSLANG_STAGE_VERTEX);
    VkShaderModule frag_mod = vulkan_mdi_compile_stage(context, "shaders/builtin.mdi.fragment.glsl", GLSLANG_STAGE_FRAGMENT);
    if (!vert_mod || !frag_mod) {
        if (vert_mod) {
            vkDestroyShaderModule(device, vert_mod, alloc);
        }
        if (frag_mod) {
            vkDestroyShaderModule(device, frag_mod, alloc);
        }
        goto fail;
    }

    VkPipelineShaderStageCreateInfo stages[2];
    yzero_memory(stages, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert_mod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "main";

    VkVertexInputAttributeDescription attrs[5];
    yzero_memory(attrs, sizeof(attrs));
    attrs[0].location = 0;
    attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[0].offset = (u32)offsetof(Vertex3D, position);
    attrs[1].location = 1;
    attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[1].offset = (u32)offsetof(Vertex3D, normal);
    attrs[2].location = 2;
    attrs[2].format = VK_FORMAT_R32G32_SFLOAT;
    attrs[2].offset = (u32)offsetof(Vertex3D, texcoord);
    attrs[3].location = 3;
    attrs[3].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[3].offset = (u32)offsetof(Vertex3D, color);
    attrs[4].location = 4;
    attrs[4].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[4].offset = (u32)offsetof(Vertex3D, tangent);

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
    pipe_cfg.cull_mode = FACE_CULL_MODE_BACK;
    pipe_cfg.is_wireframe = false;
    pipe_cfg.shader_flags = SHADER_FLAG_DEPTH_TEST | SHADER_FLAG_DEPTH_WRITE;
    pipe_cfg.push_constant_range_count = 0;
    pipe_cfg.push_constant_ranges = 0;

    b8 pipe_ok = vulkan_graphics_pipeline_create(context, &pipe_cfg, &state->pipeline);
    vkDestroyShaderModule(device, vert_mod, alloc);
    vkDestroyShaderModule(device, frag_mod, alloc);
    if (!pipe_ok) {
        PRINT_ERROR("vulkan_mdi: failed to create graphics pipeline.");
        goto fail;
    }

    // Create & bind host-visible UBO and SSBO buffers (one slice per swapchain slot).
    u64 ubo_total = (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * VULKAN_MDI_GLOBAL_UBO_STRIDE;
    u64 ssbo_total = (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, ubo_total, false, &state->global_ubo_buffer) ||
        !renderer_renderbuffer_bind(&state->global_ubo_buffer, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, ssbo_total, false, &state->draw_ssbo_buffer) ||
        !renderer_renderbuffer_bind(&state->draw_ssbo_buffer, 0)) {
        PRINT_ERROR("vulkan_mdi: failed to create/bind UBO or SSBO buffers.");
        goto fail;
    }

    state->draw_cpu_scratch = yallocate_aligned((u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA), 16, MEMORY_TAG_RENDERER);
    if (!state->draw_cpu_scratch) {
        goto fail;
    }

    // Seed slot 0 with the default texture so index 0 is always valid.
    vulkan_mdi_register_texture(context, state, 0);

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
    if (state->pipeline.handle || state->pipeline.pipeline_layout) {
        vulkan_pipeline_destroy(context, &state->pipeline);
    }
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

    if (state->shadow_model_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&state->shadow_model_ssbo);
        renderer_renderbuffer_destroy(&state->shadow_model_ssbo);
    }
    if (state->shadow_pipeline.handle || state->shadow_pipeline.pipeline_layout) {
        vulkan_pipeline_destroy(context, &state->shadow_pipeline);
    }
    if (state->shadow_pool) {
        vkDestroyDescriptorPool(device, state->shadow_pool, alloc);
    }
    if (state->shadow_set_layout) {
        vkDestroyDescriptorSetLayout(device, state->shadow_set_layout, alloc);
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

b8 vulkan_renderer_mdi_world_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    const RHI_MDI_WORLD_DRAW_ITEM* items,
    u32 item_count,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset) {
    if (!plugin || !pass || !pass->internal_data || !globals || !items || item_count == 0 || !indirect_buffer || !indirect_buffer->internal_data) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.supports_bindless || !context->device.supports_multi_draw_indirect) {
        return false;
    }
    if (item_count > VULKAN_MDI_MAX_DRAWS) {
        return false;
    }

    if (!vulkan_mdi_init(context, (VULKAN_RENDERPASS*)pass->internal_data)) {
        return false;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;

    // Require valid cubemap views for the global IBL samplers.
    if (!globals->env_cubemap || !globals->env_cubemap->texture || !globals->env_cubemap->texture->internal_data ||
        !globals->irradiance_map || !globals->irradiance_map->texture || !globals->irradiance_map->texture->internal_data ||
        !globals->prefilter_map || !globals->prefilter_map->texture || !globals->prefilter_map->texture->internal_data) {
        return false;
    }

    // Register/resolve bindless texture indices for all items.
    for (u32 i = 0; i < item_count; ++i) {
        state->draw_cpu_scratch[i].model = items[i].model;
        state->draw_cpu_scratch[i].diffuse_color = items[i].diffuse_color;
        state->draw_cpu_scratch[i].diffuse_tex = vulkan_mdi_register_texture(context, state, items[i].diffuse_map);
        state->draw_cpu_scratch[i].specular_tex = vulkan_mdi_register_texture(context, state, items[i].specular_map);
        state->draw_cpu_scratch[i].normal_tex = vulkan_mdi_register_texture(context, state, items[i].normal_map);
        state->draw_cpu_scratch[i].shininess = items[i].shininess;
    }

    // Pack global UBO.
    VULKAN_MDI_GLOBAL_UBO ubo;
    yzero_memory(&ubo, sizeof(ubo));
    ubo.projection = globals->projection;
    ubo.view = globals->view;
    for (u32 i = 0; i < 4; ++i) {
        ubo.light_spaces[i] = globals->light_spaces[i];
    }
    ubo.cascade_splits = globals->cascade_splits;
    ubo.ambient_color = globals->ambient_color;
    ubo.view_position = globals->view_position;
    ubo.mode = globals->mode;
    ubo.pbr_params = globals->pbr_params;
    ubo.dir_light_color = globals->dir_light_color;
    ubo.dir_light_direction = globals->dir_light_direction;
    for (u32 i = 0; i < RHI_MDI_MAX_POINT_LIGHTS; ++i) {
        ubo.point_lights[i].color = globals->point_light_colors[i];
        ubo.point_lights[i].position = globals->point_light_positions[i];
        ubo.point_lights[i].params = globals->point_light_params[i];
    }
    ubo.num_point_lights = globals->num_point_lights;

    u32 set_index = context->command_buffer_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->command_buffer_index : 0;
    u64 ubo_offset = (u64)set_index * VULKAN_MDI_GLOBAL_UBO_STRIDE;
    u64 ssbo_slot_size = (u64)VULKAN_MDI_MAX_DRAWS * sizeof(VULKAN_MDI_DRAW_DATA);
    u64 ssbo_offset = (u64)set_index * ssbo_slot_size;

    if (!renderer_renderbuffer_load_range(&state->global_ubo_buffer, ubo_offset, sizeof(VULKAN_MDI_GLOBAL_UBO), &ubo) ||
        !renderer_renderbuffer_load_range(&state->draw_ssbo_buffer, ssbo_offset, (u64)item_count * sizeof(VULKAN_MDI_DRAW_DATA), state->draw_cpu_scratch)) {
        return false;
    }

    // Update Set 0 for this frame slot.
    VkDescriptorBufferInfo ubo_info = {
        ((VULKAN_BUFFER*)state->global_ubo_buffer.internal_data)->handle,
        ubo_offset,
        sizeof(VULKAN_MDI_GLOBAL_UBO)};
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
    VkWriteDescriptorSet writes[7];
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
    vkUpdateDescriptorSets(context->device.logical_device, 7, writes, 0, 0);

    // Bind pipeline, Set 0 + Set 1, and issue ONE Multi-Draw Indirect call!
    VULKAN_COMMAND_BUFFER* cmd = &context->graphics_command_buffers[context->command_buffer_index];
    vkCmdBindPipeline(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->pipeline.handle);
    VkDescriptorSet sets[2] = {global_set, state->bindless_set};
    vkCmdBindDescriptorSets(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->pipeline.pipeline_layout, 0, 2, sets, 0, 0);

    VkBuffer indirect_vk = ((VULKAN_BUFFER*)indirect_buffer->internal_data)->handle;
    vkCmdDrawIndexedIndirect(cmd->handle, indirect_vk, indirect_offset, item_count, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));

    // Invalidate cached regular-shader state so subsequent transparent/fallback draws rebind cleanly.
    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    return true;
}

static b8 vulkan_mdi_shadow_init(VULKAN_CONTEXT* context, VULKAN_RENDERPASS* pass) {
    if (!context->mdi_state) {
        context->mdi_state = yallocate_aligned(sizeof(VULKAN_MDI_STATE), 8, MEMORY_TAG_VULKAN);
        yzero_memory(context->mdi_state, sizeof(VULKAN_MDI_STATE));
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
    if (state->shadow_initialized) {
        return true;
    }
    if (state->shadow_failed) {
        return false;
    }

    VkDevice device = context->device.logical_device;
    VkAllocationCallbacks* alloc = context->allocator;

    VkDescriptorSetLayoutBinding binding = {0};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;
    if (!vulkan_result_is_success(vkCreateDescriptorSetLayout(device, &layout_info, alloc, &state->shadow_set_layout))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create descriptor set layout.");
        goto fail;
    }

    VkDescriptorPoolSize pool_size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VULKAN_MAX_SWAPCHAIN_IMAGES};
    VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    pool_info.maxSets = VULKAN_MAX_SWAPCHAIN_IMAGES;
    if (!vulkan_result_is_success(vkCreateDescriptorPool(device, &pool_info, alloc, &state->shadow_pool))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create descriptor pool.");
        goto fail;
    }

    VkDescriptorSetLayout layouts[VULKAN_MAX_SWAPCHAIN_IMAGES];
    for (u32 i = 0; i < VULKAN_MAX_SWAPCHAIN_IMAGES; ++i) {
        layouts[i] = state->shadow_set_layout;
    }
    VkDescriptorSetAllocateInfo alloc_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc_info.descriptorPool = state->shadow_pool;
    alloc_info.descriptorSetCount = VULKAN_MAX_SWAPCHAIN_IMAGES;
    alloc_info.pSetLayouts = layouts;
    if (!vulkan_result_is_success(vkAllocateDescriptorSets(device, &alloc_info, state->shadow_sets))) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to allocate descriptor sets.");
        goto fail;
    }

    VkShaderModule vert_mod = vulkan_mdi_compile_stage(context, "shaders/builtin.shadow.mdi.vertex.glsl", GLSLANG_STAGE_VERTEX);
    if (!vert_mod) {
        goto fail;
    }

    VkPipelineShaderStageCreateInfo stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    stage.module = vert_mod;
    stage.pName = "main";

    VkVertexInputAttributeDescription attrs[5];
    yzero_memory(attrs, sizeof(attrs));
    attrs[0].location = 0;
    attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[0].offset = (u32)offsetof(Vertex3D, position);
    attrs[1].location = 1;
    attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[1].offset = (u32)offsetof(Vertex3D, normal);
    attrs[2].location = 2;
    attrs[2].format = VK_FORMAT_R32G32_SFLOAT;
    attrs[2].offset = (u32)offsetof(Vertex3D, texcoord);
    attrs[3].location = 3;
    attrs[3].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attrs[3].offset = (u32)offsetof(Vertex3D, color);
    attrs[4].location = 4;
    attrs[4].format = VK_FORMAT_R32G32B32_SFLOAT;
    attrs[4].offset = (u32)offsetof(Vertex3D, tangent);

    range pc_range = {0, sizeof(Matrice4)};
    VkViewport viewport = {0, 0, 2048.0f, 2048.0f, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {2048, 2048}};

    VULKAN_PIPELINE_CONFIG pipe_cfg = {0};
    pipe_cfg.renderpass = pass;
    pipe_cfg.stride = sizeof(Vertex3D);
    pipe_cfg.attribute_count = 5;
    pipe_cfg.attributes = attrs;
    pipe_cfg.descriptor_set_layout_count = 1;
    pipe_cfg.descriptor_set_layouts = &state->shadow_set_layout;
    pipe_cfg.stage_count = 1;
    pipe_cfg.stages = &stage;
    pipe_cfg.viewport = viewport;
    pipe_cfg.scissor = scissor;
    pipe_cfg.cull_mode = FACE_CULL_MODE_NONE;
    pipe_cfg.is_wireframe = false;
    pipe_cfg.shader_flags = SHADER_FLAG_DEPTH_TEST | SHADER_FLAG_DEPTH_WRITE;
    pipe_cfg.push_constant_range_count = 1;
    pipe_cfg.push_constant_ranges = &pc_range;

    b8 ok = vulkan_graphics_pipeline_create(context, &pipe_cfg, &state->shadow_pipeline);
    vkDestroyShaderModule(device, vert_mod, alloc);
    if (!ok) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create graphics pipeline.");
        goto fail;
    }

    u64 ssbo_total = (u64)VULKAN_MAX_SWAPCHAIN_IMAGES * (u64)VULKAN_MDI_MAX_DRAWS * sizeof(Matrice4);
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, ssbo_total, false, &state->shadow_model_ssbo) ||
        !renderer_renderbuffer_bind(&state->shadow_model_ssbo, 0)) {
        PRINT_ERROR("vulkan_mdi_shadow: failed to create/bind model SSBO.");
        goto fail;
    }

    state->shadow_initialized = true;
    PRINT_INFO("Vulkan Multi-Draw Indirect shadow atlas pipeline ready (max %u casters).", VULKAN_MDI_MAX_DRAWS);
    return true;

fail:
    state->shadow_failed = true;
    return false;
}

b8 vulkan_renderer_mdi_shadow_draw(
    RENDERER_PLUGIN* plugin,
    RENDERPASS* pass,
    const Matrice4* models,
    u32 model_count,
    RENDER_BUFFER* indirect_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count) {
    if (!plugin || !pass || !pass->internal_data || !models || model_count == 0 || !indirect_buffer || !indirect_buffer->internal_data || !cascades || cascade_count == 0) {
        return false;
    }
    VULKAN_CONTEXT* context = (VULKAN_CONTEXT*)plugin->internal_context;
    if (!context || !context->device.supports_multi_draw_indirect || model_count > VULKAN_MDI_MAX_DRAWS) {
        return false;
    }
    if (!vulkan_mdi_shadow_init(context, (VULKAN_RENDERPASS*)pass->internal_data)) {
        return false;
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;

    u32 set_index = context->command_buffer_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->command_buffer_index : 0;
    u64 slot_size = (u64)VULKAN_MDI_MAX_DRAWS * sizeof(Matrice4);
    u64 slot_offset = (u64)set_index * slot_size;
    if (!renderer_renderbuffer_load_range(&state->shadow_model_ssbo, slot_offset, (u64)model_count * sizeof(Matrice4), models)) {
        return false;
    }

    VkDescriptorBufferInfo buf_info = {
        ((VULKAN_BUFFER*)state->shadow_model_ssbo.internal_data)->handle,
        slot_offset,
        slot_size};
    VkDescriptorSet dst_set = state->shadow_sets[set_index];
    VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = dst_set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &buf_info;
    vkUpdateDescriptorSets(context->device.logical_device, 1, &write, 0, 0);

    VULKAN_COMMAND_BUFFER* cmd = &context->graphics_command_buffers[context->command_buffer_index];
    vkCmdBindPipeline(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->shadow_pipeline.handle);
    vkCmdBindDescriptorSets(cmd->handle, VK_PIPELINE_BIND_POINT_GRAPHICS, state->shadow_pipeline.pipeline_layout, 0, 1, &dst_set, 0, 0);

    VkBuffer indirect_vk = ((VULKAN_BUFFER*)indirect_buffer->internal_data)->handle;
    for (u32 c = 0; c < cascade_count; ++c) {
        if (cascades[c].draw_count == 0) {
            continue;
        }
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
        vkCmdPushConstants(
            cmd->handle,
            state->shadow_pipeline.pipeline_layout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(Matrice4),
            &cascades[c].light_space);
        vkCmdDrawIndexedIndirect(
            cmd->handle,
            indirect_vk,
            cascades[c].indirect_offset,
            cascades[c].draw_count,
            sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
    }

    context->bound_pipeline = VK_NULL_HANDLE;
    context->bound_pipeline_layout = VK_NULL_HANDLE;
    context->bound_descriptor_sets[0] = VK_NULL_HANDLE;
    context->bound_descriptor_sets[1] = VK_NULL_HANDLE;
    return true;
}

static b8 vulkan_instanced_cubes_init(VULKAN_CONTEXT* context, VULKAN_RENDERPASS* pass) {
    if (!context->mdi_state) {
        context->mdi_state = yallocate_aligned(sizeof(VULKAN_MDI_STATE), 8, MEMORY_TAG_VULKAN);
        yzero_memory(context->mdi_state, sizeof(VULKAN_MDI_STATE));
    }
    VULKAN_MDI_STATE* state = (VULKAN_MDI_STATE*)context->mdi_state;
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

    VkShaderModule vert_mod = vulkan_mdi_compile_stage(context, "shaders/builtin.cube_instanced.vertex.glsl", GLSLANG_STAGE_VERTEX);
    VkShaderModule frag_mod = vulkan_mdi_compile_stage(context, "shaders/builtin.cube_instanced.fragment.glsl", GLSLANG_STAGE_FRAGMENT);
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
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag_mod;
    stages[1].pName = "main";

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

    u32 set_index = context->command_buffer_index < VULKAN_MAX_SWAPCHAIN_IMAGES ? context->command_buffer_index : 0;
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
