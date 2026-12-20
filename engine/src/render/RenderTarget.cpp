#include "adventure/render/RenderTarget.h"

#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

namespace ae {

RenderTarget::~RenderTarget() {
    destroy();
}

bool RenderTarget::create(VulkanContext& ctx, VkExtent2D newExtent) {
    destroy();
    m_ctx = &ctx;
    extent = newExtent;
    layout = VK_IMAGE_LAYOUT_UNDEFINED;

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = kFormat,
        .extent = {extent.width, extent.height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT  // render into it
                 | VK_IMAGE_USAGE_TRANSFER_SRC_BIT    // blit to swapchain / screenshot
                 | VK_IMAGE_USAGE_SAMPLED_BIT,        // show in the editor viewport
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;  // recommended for render targets

    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &imageInfo, &allocInfo, &image, &m_allocation, nullptr));

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = kFormat,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    AE_VK_CHECK(vkCreateImageView(ctx.device, &viewInfo, nullptr, &view));

    // Depth buffer: same size, only ever used as a depth attachment.
    VkImageCreateInfo depthInfo = imageInfo;
    depthInfo.format = kDepthFormat;
    depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    AE_VK_CHECK(vmaCreateImage(ctx.allocator, &depthInfo, &allocInfo, &depthImage, &m_depthAllocation, nullptr));

    VkImageViewCreateInfo depthViewInfo = viewInfo;
    depthViewInfo.image = depthImage;
    depthViewInfo.format = kDepthFormat;
    depthViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    AE_VK_CHECK(vkCreateImageView(ctx.device, &depthViewInfo, nullptr, &depthView));
    return true;
}

void RenderTarget::prepareDepth(VkCommandBuffer cmd) {
    // UNDEFINED as the old layout means "we don't need the old contents", which
    // is right for depth: it's cleared at the start of every frame anyway.
    vk::transitionImage(cmd, depthImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
}

void RenderTarget::transition(VkCommandBuffer cmd, VkImageLayout newLayout) {
    if (layout == newLayout) {
        return;
    }
    vk::transitionImage(cmd, image, layout, newLayout);
    layout = newLayout;
}

void RenderTarget::destroy() {
    if (m_ctx == nullptr || image == VK_NULL_HANDLE) {
        return;
    }
    vkDestroyImageView(m_ctx->device, view, nullptr);
    vmaDestroyImage(m_ctx->allocator, image, m_allocation);
    vkDestroyImageView(m_ctx->device, depthView, nullptr);
    vmaDestroyImage(m_ctx->allocator, depthImage, m_depthAllocation);
    depthImage = VK_NULL_HANDLE;
    depthView = VK_NULL_HANDLE;
    m_depthAllocation = VK_NULL_HANDLE;
    image = VK_NULL_HANDLE;
    view = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    layout = VK_IMAGE_LAYOUT_UNDEFINED;
}

void RenderTarget::presentTo(VkCommandBuffer cmd, VkImage swapchainImage, VkExtent2D swapchainExtent) {
    transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk::transitionImage(cmd, swapchainImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk::blitImage(cmd, image, extent, swapchainImage, swapchainExtent);
    vk::transitionImage(cmd, swapchainImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

}  // namespace ae
