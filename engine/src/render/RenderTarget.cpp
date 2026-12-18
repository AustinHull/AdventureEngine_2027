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
    return true;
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
    image = VK_NULL_HANDLE;
    view = VK_NULL_HANDLE;
    m_allocation = VK_NULL_HANDLE;
    layout = VK_IMAGE_LAYOUT_UNDEFINED;
}

}  // namespace ae
