#pragma once

#include "adventure/render/DeletionQueue.h"

#include <volk.h>

#include <array>
#include <cstdint>

namespace ae {

class VulkanContext;

// How many frames the CPU may record ahead of the GPU. 2 is the usual choice:
// the CPU builds frame N+1 while the GPU draws frame N.
inline constexpr uint32_t kFramesInFlight = 2;

struct FrameData {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;           // signaled when the GPU finishes this frame
    VkSemaphore imageAcquired = VK_NULL_HANDLE;  // signaled when the swapchain image is ready
    DeletionQueue deletions;                     // flushed once this slot's fence signals again
};

// Owns the per-frame command buffers and sync objects and cycles through them.
class FrameManager {
public:
    FrameManager() = default;
    ~FrameManager();

    FrameManager(const FrameManager&) = delete;
    FrameManager& operator=(const FrameManager&) = delete;

    void init(VulkanContext& ctx);
    void destroy();

    FrameData& current() { return m_frames[m_index]; }
    uint32_t index() const { return m_index; }
    void flushAllDeletions();  // GPU must be idle
    void advance() { m_index = (m_index + 1) % kFramesInFlight; }

private:
    VulkanContext* m_ctx = nullptr;
    std::array<FrameData, kFramesInFlight> m_frames{};
    uint32_t m_index = 0;
};

}  // namespace ae
