#pragma once

#include <volk.h>

#include <vector>

namespace ae {

// Builds a graphics VkPipeline with sensible defaults, so each pass only states
// what differs. A VkPipeline bakes almost all of OpenGL's global state
// (shaders, vertex layout, blending, depth test, culling...) into one immutable
// object. Viewport and scissor stay dynamic so resizing never rebuilds it.
class PipelineBuilder {
public:
    PipelineBuilder();

    PipelineBuilder& shaders(VkShaderModule vertex, VkShaderModule fragment);
    PipelineBuilder& vertexInput(std::vector<VkVertexInputBindingDescription> bindings,
                                 std::vector<VkVertexInputAttributeDescription> attributes);
    PipelineBuilder& cullBackFaces(VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE);
    PipelineBuilder& depthTest(bool write, VkCompareOp op = VK_COMPARE_OP_LESS);
    PipelineBuilder& alphaBlend();
    PipelineBuilder& colorFormat(VkFormat format);
    PipelineBuilder& depthFormat(VkFormat format);
    PipelineBuilder& layout(VkPipelineLayout layout);

    // Returns VK_NULL_HANDLE on failure (useful for shader hot-reload).
    VkPipeline build(VkDevice device) const;

private:
    std::vector<VkPipelineShaderStageCreateInfo> m_stages;
    std::vector<VkVertexInputBindingDescription> m_bindings;
    std::vector<VkVertexInputAttributeDescription> m_attributes;
    VkPipelineRasterizationStateCreateInfo m_raster{};
    VkPipelineDepthStencilStateCreateInfo m_depth{};
    VkPipelineColorBlendAttachmentState m_blend{};
    VkFormat m_colorFormat = VK_FORMAT_UNDEFINED;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
};

}  // namespace ae
