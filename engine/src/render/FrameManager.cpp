#include "adventure/render/FrameManager.h"

#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

namespace ae {

FrameManager::~FrameManager() {
    destroy();
}

void FrameManager::init(VulkanContext& ctx) {
    m_ctx = &ctx;

    VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = ctx.graphicsQueueFamily,
    };
    // Start signaled so the very first wait on each frame returns immediately.
    VkFenceCreateInfo fenceInfo{
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    VkSemaphoreCreateInfo semInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};

    for (FrameData& frame : m_frames) {
        AE_VK_CHECK(vkCreateCommandPool(ctx.device, &poolInfo, nullptr, &frame.commandPool));

        VkCommandBufferAllocateInfo allocInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = frame.commandPool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        AE_VK_CHECK(vkAllocateCommandBuffers(ctx.device, &allocInfo, &frame.cmd));
        AE_VK_CHECK(vkCreateFence(ctx.device, &fenceInfo, nullptr, &frame.inFlight));
        AE_VK_CHECK(vkCreateSemaphore(ctx.device, &semInfo, nullptr, &frame.imageAcquired));
    }
}

void FrameManager::flushAllDeletions() {
    for (FrameData& frame : m_frames) {
        frame.deletions.flush();
    }
}

void FrameManager::destroy() {
    if (m_ctx == nullptr) {
        return;
    }
    flushAllDeletions();
    for (FrameData& frame : m_frames) {
        vkDestroySemaphore(m_ctx->device, frame.imageAcquired, nullptr);
        vkDestroyFence(m_ctx->device, frame.inFlight, nullptr);
        vkDestroyCommandPool(m_ctx->device, frame.commandPool, nullptr);  // frees its buffers too
        frame.commandPool = VK_NULL_HANDLE;
        frame.cmd = VK_NULL_HANDLE;
        frame.inFlight = VK_NULL_HANDLE;
        frame.imageAcquired = VK_NULL_HANDLE;
    }
    m_ctx = nullptr;
}

}  // namespace ae
