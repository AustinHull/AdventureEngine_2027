#include "adventure/render/PipelineBuilder.h"

#include "adventure/core/Log.h"
#include "adventure/render/VkUtils.h"

#include <array>

namespace ae {

PipelineBuilder::PipelineBuilder() {
    m_raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    m_depth = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_FALSE,
        .depthWriteEnable = VK_FALSE,
        .depthCompareOp = VK_COMPARE_OP_ALWAYS,
        .minDepthBounds = 0.0f,
        .maxDepthBounds = 1.0f,
    };
    m_blend = {
        .blendEnable = VK_FALSE,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                          VK_COLOR_COMPONENT_A_BIT,
    };
}

PipelineBuilder& PipelineBuilder::shaders(VkShaderModule vertex, VkShaderModule fragment) {
    m_stages = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vertex,
         .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = fragment,
         .pName = "main"},
    };
    return *this;
}

PipelineBuilder& PipelineBuilder::vertexInput(std::vector<VkVertexInputBindingDescription> bindings,
                                              std::vector<VkVertexInputAttributeDescription> attributes) {
    m_bindings = std::move(bindings);
    m_attributes = std::move(attributes);
    return *this;
}

PipelineBuilder& PipelineBuilder::cullBackFaces(VkFrontFace frontFace) {
    m_raster.cullMode = VK_CULL_MODE_BACK_BIT;
    m_raster.frontFace = frontFace;
    return *this;
}

PipelineBuilder& PipelineBuilder::depthTest(bool write, VkCompareOp op) {
    m_depth.depthTestEnable = VK_TRUE;
    m_depth.depthWriteEnable = write ? VK_TRUE : VK_FALSE;
    m_depth.depthCompareOp = op;
    return *this;
}

PipelineBuilder& PipelineBuilder::alphaBlend() {
    m_blend.blendEnable = VK_TRUE;
    m_blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    m_blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    m_blend.colorBlendOp = VK_BLEND_OP_ADD;
    m_blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    m_blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    m_blend.alphaBlendOp = VK_BLEND_OP_ADD;
    return *this;
}

PipelineBuilder& PipelineBuilder::colorFormat(VkFormat format) {
    m_colorFormat = format;
    return *this;
}

PipelineBuilder& PipelineBuilder::depthFormat(VkFormat format) {
    m_depthFormat = format;
    return *this;
}

PipelineBuilder& PipelineBuilder::layout(VkPipelineLayout pipelineLayout) {
    m_layout = pipelineLayout;
    return *this;
}

VkPipeline PipelineBuilder::build(VkDevice device) const {
    VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = static_cast<uint32_t>(m_bindings.size()),
        .pVertexBindingDescriptions = m_bindings.data(),
        .vertexAttributeDescriptionCount = static_cast<uint32_t>(m_attributes.size()),
        .pVertexAttributeDescriptions = m_attributes.data(),
    };
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    VkPipelineMultisampleStateCreateInfo multisample{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blend{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &m_blend,
    };
    const std::array<VkDynamicState, 2> dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = static_cast<uint32_t>(dynamicStates.size()),
        .pDynamicStates = dynamicStates.data(),
    };
    // Dynamic rendering: attachment formats go here instead of a VkRenderPass.
    VkPipelineRenderingCreateInfo rendering{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = 1,
        .pColorAttachmentFormats = &m_colorFormat,
        .depthAttachmentFormat = m_depthFormat,
    };

    VkGraphicsPipelineCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering,
        .stageCount = static_cast<uint32_t>(m_stages.size()),
        .pStages = m_stages.data(),
        .pVertexInputState = &vertexInput,
        .pInputAssemblyState = &inputAssembly,
        .pViewportState = &viewport,
        .pRasterizationState = &m_raster,
        .pMultisampleState = &multisample,
        .pDepthStencilState = &m_depth,
        .pColorBlendState = &blend,
        .pDynamicState = &dynamic,
        .layout = m_layout,
    };

    VkPipeline pipeline = VK_NULL_HANDLE;
    const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    if (result != VK_SUCCESS) {
        log::error("vkCreateGraphicsPipelines failed: {}", vk::resultString(result));
        return VK_NULL_HANDLE;
    }
    return pipeline;
}

}  // namespace ae
