#pragma once

#include "adventure/render/Vma.h"

namespace ae {

class VulkanContext;

// An offscreen color image (plus a depth buffer) the scene renders into (like an FBO color
// attachment in OpenGL). The runtime blits it to the swapchain; the editor
// samples it as a texture inside its Viewport panel.
//
// `layout` tracks the image's current layout so callers can transition it
// without guessing.
class RenderTarget {
public:
    static constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
    // 32-bit float depth: supported as a depth attachment on all desktop GPUs.
    static constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;

    RenderTarget() = default;
    ~RenderTarget();

    RenderTarget(const RenderTarget&) = delete;
    RenderTarget& operator=(const RenderTarget&) = delete;

    bool create(VulkanContext& ctx, VkExtent2D extent);
    void destroy();

    // Records a layout transition of the color image (no-op if already in `newLayout`).
    void transition(VkCommandBuffer cmd, VkImageLayout newLayout);
    // Prepares the depth image to be rendered into (its contents are discarded).
    void prepareDepth(VkCommandBuffer cmd);
    // Copies (and scales) this image onto a swapchain image that arrived in
    // UNDEFINED layout, leaving it in PRESENT_SRC_KHR, ready to present.
    void presentTo(VkCommandBuffer cmd, VkImage swapchainImage, VkExtent2D swapchainExtent);

    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImage depthImage = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;

private:
    VulkanContext* m_ctx = nullptr;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
    VmaAllocation m_depthAllocation = VK_NULL_HANDLE;
};

}  // namespace ae
