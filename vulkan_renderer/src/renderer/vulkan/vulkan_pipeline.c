#include "vulkan_pipeline.h"
#include "vulkan_utils.h"

#include "core/ymemory.h"
#include "core/logger.h"

#include "systems/shader_system.h"

#include "math/math_types.h"

b8 vulkan_graphics_pipeline_create(VULKAN_CONTEXT* context, const VULKAN_PIPELINE_CONFIG* config, VULKAN_PIPELINE* out_pipeline) {
    // Viewport state
    VkPipelineViewportStateCreateInfo viewport_state = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport_state.viewportCount = 1;
    viewport_state.pViewports = &config->viewport;
    viewport_state.scissorCount = 1;
    viewport_state.pScissors = &config->scissor;

    // Rasterizer
    VkPipelineRasterizationStateCreateInfo rasterizer_create_info = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterizer_create_info.depthClampEnable = VK_FALSE;
    rasterizer_create_info.rasterizerDiscardEnable = VK_FALSE;
    rasterizer_create_info.polygonMode = config->is_wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rasterizer_create_info.lineWidth = 1.0f;
    switch (config->cull_mode) {
        case FACE_CULL_MODE_NONE:
            rasterizer_create_info.cullMode = VK_CULL_MODE_NONE;
            break;
        case FACE_CULL_MODE_FRONT:
            rasterizer_create_info.cullMode = VK_CULL_MODE_FRONT_BIT;
            break;
        default:
        case FACE_CULL_MODE_BACK:
            rasterizer_create_info.cullMode = VK_CULL_MODE_BACK_BIT;
            break;
        case FACE_CULL_MODE_FRONT_AND_BACK:
            rasterizer_create_info.cullMode = VK_CULL_MODE_FRONT_AND_BACK;
            break;
    }
    rasterizer_create_info.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;//VK_FRONT_FACE_COUNTER_CLOCKWISE/VK_FRONT_FACE_CLOCKWISE
    rasterizer_create_info.depthBiasEnable = VK_FALSE;
    rasterizer_create_info.depthBiasConstantFactor = 0.0f;
    rasterizer_create_info.depthBiasClamp = 0.0f;
    rasterizer_create_info.depthBiasSlopeFactor = 0.0f;

    // Multisampling.
    VkPipelineMultisampleStateCreateInfo multisampling_create_info = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisampling_create_info.sampleShadingEnable = VK_FALSE;
    multisampling_create_info.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    multisampling_create_info.minSampleShading = 1.0f;
    multisampling_create_info.pSampleMask = 0;
    multisampling_create_info.alphaToCoverageEnable = VK_FALSE;
    multisampling_create_info.alphaToOneEnable = VK_FALSE;

    // Depth and stencil testing.
    VkPipelineDepthStencilStateCreateInfo depth_stencil = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    if (config->shader_flags & SHADER_FLAG_DEPTH_TEST) {
        depth_stencil.depthTestEnable = VK_TRUE;
        if (config->shader_flags & SHADER_FLAG_DEPTH_WRITE) {
            depth_stencil.depthWriteEnable = VK_TRUE;
        }
        depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS;
        depth_stencil.depthBoundsTestEnable = VK_FALSE;
        depth_stencil.stencilTestEnable = VK_FALSE;
    }

    VkPipelineColorBlendAttachmentState color_blend_attachment_state;
    yzero_memory(&color_blend_attachment_state, sizeof(VkPipelineColorBlendAttachmentState));
    color_blend_attachment_state.blendEnable = VK_TRUE;
    color_blend_attachment_state.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    color_blend_attachment_state.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    color_blend_attachment_state.colorBlendOp = VK_BLEND_OP_ADD;
    // So that what is drawn into a transparent picture keeps its opacity, for drawing that somewhere else.
    color_blend_attachment_state.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    color_blend_attachment_state.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    color_blend_attachment_state.alphaBlendOp = VK_BLEND_OP_ADD;

    color_blend_attachment_state.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    b8 has_color = config->renderpass->color_attachment_count > 0;
    VkPipelineColorBlendStateCreateInfo color_blend_state_create_info = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color_blend_state_create_info.logicOpEnable = VK_FALSE;
    color_blend_state_create_info.logicOp = VK_LOGIC_OP_COPY;
    color_blend_state_create_info.attachmentCount = has_color ? 1 : 0;
    color_blend_state_create_info.pAttachments = has_color ? &color_blend_attachment_state : 0;

    // Dynamic state
    const u32 dynamic_state_count = 3;
    VkDynamicState dynamic_states[dynamic_state_count] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_LINE_WIDTH};

    VkPipelineDynamicStateCreateInfo dynamic_state_create_info = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic_state_create_info.dynamicStateCount = dynamic_state_count;
    dynamic_state_create_info.pDynamicStates = dynamic_states;

    // Vertex input
    VkVertexInputBindingDescription binding_description;
    binding_description.binding = 0;  // Binding index
    binding_description.stride = config->stride;
    binding_description.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;  // Move to next data entry for each vertex.

    // Attributes
    VkPipelineVertexInputStateCreateInfo vertex_input_info = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertex_input_info.vertexBindingDescriptionCount = 1;
    vertex_input_info.pVertexBindingDescriptions = &binding_description;
    vertex_input_info.vertexAttributeDescriptionCount = config->attribute_count;
    vertex_input_info.pVertexAttributeDescriptions = config->attributes;

    // Input assembly
    VkPipelineInputAssemblyStateCreateInfo input_assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    input_assembly.primitiveRestartEnable = VK_FALSE;

    // Pipeline layout
    VkPipelineLayoutCreateInfo pipeline_layout_create_info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

    // Push constants
    VkPushConstantRange ranges[32];
    if (config->push_constant_range_count > 0) {
        if (config->push_constant_range_count > 32) {
            PRINT_ERROR("vulkan_graphics_pipeline_create: cannot have more than 32 push constant ranges. Passed count: %i", config->push_constant_range_count);
            return false;
        }

        // NOTE: 32 is the max number of ranges we can ever have, since spec only guarantees 128 bytes with 4-byte alignment.
        yzero_memory(ranges, sizeof(VkPushConstantRange) * 32);
        for (u32 i = 0; i < config->push_constant_range_count; ++i) {
            ranges[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            ranges[i].offset = config->push_constant_ranges[i].offset;
            ranges[i].size = config->push_constant_ranges[i].size;
        }
        pipeline_layout_create_info.pushConstantRangeCount = config->push_constant_range_count;
        pipeline_layout_create_info.pPushConstantRanges = ranges;
    } else {
        pipeline_layout_create_info.pushConstantRangeCount = 0;
        pipeline_layout_create_info.pPushConstantRanges = 0;
    }

    // Descriptor set layouts
    pipeline_layout_create_info.setLayoutCount = config->descriptor_set_layout_count;
    pipeline_layout_create_info.pSetLayouts = config->descriptor_set_layouts;

    // Create the pipeline layout.
    VK_CHECK(vkCreatePipelineLayout(
        context->device.logical_device,
        &pipeline_layout_create_info,
        context->allocator,
        &out_pipeline->pipeline_layout));

    // Pipeline create
    VkGraphicsPipelineCreateInfo pipeline_create_info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline_create_info.stageCount = config->stage_count;
    pipeline_create_info.pStages = config->stages;
    pipeline_create_info.pVertexInputState = &vertex_input_info;
    pipeline_create_info.pInputAssemblyState = &input_assembly;

    pipeline_create_info.pViewportState = &viewport_state;
    pipeline_create_info.pRasterizationState = &rasterizer_create_info;
    pipeline_create_info.pMultisampleState = &multisampling_create_info;
    pipeline_create_info.pDepthStencilState = (config->shader_flags & SHADER_FLAG_DEPTH_TEST) || config->renderpass->has_depth_attachment ? &depth_stencil : 0;
    pipeline_create_info.pColorBlendState = &color_blend_state_create_info;
    pipeline_create_info.pDynamicState = &dynamic_state_create_info;
    pipeline_create_info.pTessellationState = 0;

    pipeline_create_info.layout = out_pipeline->pipeline_layout;

    VkPipelineRenderingCreateInfo rendering_info = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    b8 use_dynamic_rendering = context->device.supports_dynamic_rendering && (vkCmdBeginRendering || vkCmdBeginRenderingKHR);
    if (use_dynamic_rendering) {
        rendering_info.viewMask = config->renderpass->view_mask;
        rendering_info.colorAttachmentCount = config->renderpass->color_attachment_count;
        rendering_info.pColorAttachmentFormats = config->renderpass->color_attachment_count > 0 ? config->renderpass->color_attachment_formats : 0;
        rendering_info.depthAttachmentFormat = config->renderpass->has_depth_attachment ? config->renderpass->depth_attachment_format : VK_FORMAT_UNDEFINED;
        rendering_info.stencilAttachmentFormat = VK_FORMAT_UNDEFINED;
        pipeline_create_info.pNext = &rendering_info;
        if (config->renderpass->is_foveated) {
            pipeline_create_info.flags |= VK_PIPELINE_CREATE_RENDERING_FRAGMENT_DENSITY_MAP_ATTACHMENT_BIT_EXT;
        }
        pipeline_create_info.renderPass = VK_NULL_HANDLE;
    } else {
        pipeline_create_info.renderPass = config->renderpass->handle;
    }
    pipeline_create_info.subpass = 0;
    pipeline_create_info.basePipelineHandle = VK_NULL_HANDLE;
    pipeline_create_info.basePipelineIndex = -1;

    VkResult result = vkCreateGraphicsPipelines(
        context->device.logical_device,
        VK_NULL_HANDLE,
        1,
        &pipeline_create_info,
        context->allocator,
        &out_pipeline->handle);

    if (vulkan_result_is_success(result)) {
        PRINT_DEBUG("Graphics pipeline created!");
        return true;
    }

    PRINT_ERROR("vkCreateGraphicsPipelines failed with %s.", vulkan_result_string(result, true));
    return false;
}

void vulkan_pipeline_destroy(VULKAN_CONTEXT* context, VULKAN_PIPELINE* pipeline) {
    if (pipeline) {
        // Destroy pipeline
        if (pipeline->handle) {
            vkDestroyPipeline(context->device.logical_device, pipeline->handle, context->allocator);
            pipeline->handle = 0;
        }

        // Destroy layout
        if (pipeline->pipeline_layout) {
            vkDestroyPipelineLayout(context->device.logical_device, pipeline->pipeline_layout, context->allocator);
            pipeline->pipeline_layout = 0;
        }
    }
}

void vulkan_pipeline_bind(VULKAN_COMMAND_BUFFER* command_buffer, VkPipelineBindPoint bind_point, VULKAN_PIPELINE* pipeline) {
    vkCmdBindPipeline(command_buffer->handle, bind_point, pipeline->handle);
}
