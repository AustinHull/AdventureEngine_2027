#pragma once

#include "adventure/render/Vma.h"

#include <functional>
#include <string>

namespace ae {

class Window;

struct VulkanContextDesc {
    std::string appName = "AdventureEngine";
    bool enableValidation = false;  // needs the Vulkan validation layers installed
    Window* window = nullptr;       // nullptr = headless (no surface, no swapchain)
};

// Owns the core Vulkan objects that live for the whole program:
// instance, debug messenger, surface, physical/logical device, queue, and the
// memory allocator.
//
// The engine targets Vulkan 1.3 and relies on these core features:
//   - dynamicRendering    : no VkRenderPass / VkFramebuffer objects
//   - synchronization2    : simpler, more readable barriers
//   - bufferDeviceAddress : GPU pointers into buffers (bindless-style rendering later)
//   - descriptorIndexing  : large descriptor arrays (bindless textures later)
class VulkanContext {
public:
    VulkanContext() = default;
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    bool init(const VulkanContextDesc& desc);
    void shutdown();

    // Records and submits a one-off command buffer, then waits for it to finish.
    // Fine for uploads and screenshots. Never use it per frame.
    void immediateSubmit(const std::function<void(VkCommandBuffer)>& record);

    bool headless() const { return surface == VK_NULL_HANDLE; }

    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = 0;
    VmaAllocator allocator = VK_NULL_HANDLE;
    std::string deviceName;
    VkPhysicalDeviceProperties properties{};  // limits such as maxSamplerAnisotropy
    bool supportsBC = false;                  // BC1-7 block-compressed textures (desktop GPUs)

private:
    VkCommandPool m_immediatePool = VK_NULL_HANDLE;
    VkCommandBuffer m_immediateCmd = VK_NULL_HANDLE;
    VkFence m_immediateFence = VK_NULL_HANDLE;
};

}  // namespace ae
