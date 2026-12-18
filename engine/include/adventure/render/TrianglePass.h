#pragma once

#include <volk.h>

#include <glm/vec4.hpp>

namespace ae {

class VulkanContext;
class RenderTarget;

// Milestone 1: the "hello triangle" pass. Draws a spinning triangle into a
// RenderTarget using dynamic rendering. There's no vertex buffer: the vertex
// shader builds positions from gl_VertexIndex.
class TrianglePass {
public:
    struct Params {
        glm::vec4 clearColor{0.08f, 0.09f, 0.12f, 1.0f};
        glm::vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
        float rotation = 0.0f;  // radians
    };

    TrianglePass() = default;
    ~TrianglePass();

    TrianglePass(const TrianglePass&) = delete;
    TrianglePass& operator=(const TrianglePass&) = delete;

    bool init(VulkanContext& ctx, VkFormat colorFormat);
    void destroy();

    // Leaves `target` in COLOR_ATTACHMENT_OPTIMAL layout.
    void record(VkCommandBuffer cmd, RenderTarget& target, const Params& params);

private:
    VulkanContext* m_ctx = nullptr;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};

}  // namespace ae
