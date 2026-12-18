#pragma once

#include "adventure/render/Vma.h"

namespace ae {

class VulkanContext;

// An offscreen color image the scene renders into (like an FBO color
// attachment in OpenGL). The runtime blits it to the swapchain; the editor
// samples it as a texture inside its Viewport panel.
//
// `layout` tracks the image's current layout so callers can transition it
// without guessing.
class RenderTarget {
public:
    static constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;

    RenderTarget() = default;
    ~RenderTarget();

    RenderTarget(const RenderTarget&) = delete;
    RenderTarget& operator=(const RenderTarget&) = delete;

    bool create(VulkanContext& ctx, VkExtent2D extent);
    void destroy();

    // Records a layout transition (no-op if already in `newLayout`).
    void transition(VkCommandBuffer cmd, VkImageLayout newLayout);

    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;

private:
    VulkanContext* m_ctx = nullptr;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
};

}  // namespace ae
