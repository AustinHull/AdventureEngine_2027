#include "adventure/render/Swapchain.h"

#include "adventure/core/Log.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <VkBootstrap.h>

namespace ae {

Swapchain::~Swapchain() {
    destroy();
}

bool Swapchain::create(VulkanContext& ctx, VkExtent2D newExtent, bool vsync) {
    m_ctx = &ctx;
    m_vsync = vsync;
    return build(newExtent, VK_NULL_HANDLE);
}

bool Swapchain::recreate(VkExtent2D newExtent) {
    VkSwapchainKHR old = handle;
    destroyImageResources();
    const bool ok = build(newExtent, old);
    vkDestroySwapchainKHR(m_ctx->device, old, nullptr);
    return ok;
}

bool Swapchain::build(VkExtent2D newExtent, VkSwapchainKHR oldSwapchain) {
    vkb::SwapchainBuilder builder(m_ctx->physicalDevice, m_ctx->device, m_ctx->surface);

    // UNORM (not SRGB) so ImGui's colors come out as designed. The scene is
    // blitted in, and gamma will be handled in a tonemapping pass later.
    builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
        .add_fallback_format({VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
        .set_desired_extent(newExtent.width, newExtent.height)
        .add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        .set_old_swapchain(oldSwapchain);

    if (m_vsync) {
        builder.set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR);  // always supported
    } else {
        builder.set_desired_present_mode(VK_PRESENT_MODE_MAILBOX_KHR)
            .add_fallback_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR)
            .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);
    }

    auto result = builder.build();
    if (!result) {
        log::error("Failed to create swapchain: {}", result.error().message());
        handle = VK_NULL_HANDLE;
        return false;
    }

    vkb::Swapchain vkbSwapchain = result.value();
    handle = vkbSwapchain.swapchain;
    format = vkbSwapchain.image_format;
    extent = vkbSwapchain.extent;
    images = vkbSwapchain.get_images().value();
    views = vkbSwapchain.get_image_views().value();

    VkSemaphoreCreateInfo semInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    renderFinished.resize(images.size());
    for (auto& sem : renderFinished) {
        AE_VK_CHECK(vkCreateSemaphore(m_ctx->device, &semInfo, nullptr, &sem));
    }

    log::info("Swapchain {}x{}, {} images", extent.width, extent.height, images.size());
    return true;
}

void Swapchain::destroyImageResources() {
    for (VkImageView view : views) {
        vkDestroyImageView(m_ctx->device, view, nullptr);
    }
    for (VkSemaphore sem : renderFinished) {
        vkDestroySemaphore(m_ctx->device, sem, nullptr);
    }
    views.clear();
    images.clear();
    renderFinished.clear();
}

void Swapchain::destroy() {
    if (m_ctx == nullptr || handle == VK_NULL_HANDLE) {
        return;
    }
    destroyImageResources();
    vkDestroySwapchainKHR(m_ctx->device, handle, nullptr);
    handle = VK_NULL_HANDLE;
}

}  // namespace ae
