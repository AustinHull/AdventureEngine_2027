#pragma once

#include <volk.h>

#include <vector>

namespace ae {

class VulkanContext;

// The swapchain is a queue of images owned by the window system. Each frame we
// acquire one, render into it, then hand it back to be presented. (In OpenGL
// this was hidden behind SwapBuffers.)
class Swapchain {
public:
    Swapchain() = default;
    ~Swapchain();

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    bool create(VulkanContext& ctx, VkExtent2D extent, bool vsync);
    // Call after a resize or VK_ERROR_OUT_OF_DATE_KHR. The GPU must be idle.
    bool recreate(VkExtent2D extent);
    void destroy();

    VkSwapchainKHR handle = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;

    // One "render finished" semaphore per swapchain image (not per frame in
    // flight): presentation may still be using it after the frame's fence
    // signals, so it can only be reused once that same image is acquired again.
    std::vector<VkSemaphore> renderFinished;

private:
    bool build(VkExtent2D extent, VkSwapchainKHR oldSwapchain);
    void destroyImageResources();

    VulkanContext* m_ctx = nullptr;
    bool m_vsync = true;
};

}  // namespace ae
