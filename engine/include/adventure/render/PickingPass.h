#pragma once

#include "adventure/render/Buffer.h"
#include "adventure/render/FrameManager.h"
#include "adventure/render/Vma.h"

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include <array>
#include <cstdint>
#include <span>

namespace ae {

class VulkanContext;
struct DrawItem;

// Finds which object is under a pixel, the way most editors do it: draw the
// scene again with each object's ID (DrawItem::id) as its "color" into an
// integer image, with depth testing, then read back the pixel. Whatever is
// nearest the camera wins, exactly as on screen, for any shape. (Ray casting
// against bounding boxes would need a box per mesh and would pick a box's
// empty corners.)
//
// Only the one pixel under the mouse matters, so the ID image is 1x1: the
// viewport is shifted so that pixel lands on it. No full-size ID buffer,
// nothing to resize with the window, and it only runs on frames with a click.
//
// The result isn't ready until the GPU has run the frame: record() in frame
// N, then result() once frame slot `frameIndex` comes round again (its fence
// has been waited on), i.e. kFramesInFlight frames later. No stall.
class PickingPass {
public:
    PickingPass() = default;
    ~PickingPass();
    PickingPass(const PickingPass&) = delete;
    PickingPass& operator=(const PickingPass&) = delete;

    bool init(VulkanContext& ctx);
    void destroy();

    // `pixel` is in the coordinates of a render target of size `extent`
    // that `viewProjection` renders.
    void record(VkCommandBuffer cmd, uint32_t frameIndex, VkExtent2D extent, const glm::mat4& viewProjection,
                std::span<const DrawItem> items, glm::ivec2 pixel);
    // The ID found by the record() made with this frame slot (0 = nothing).
    uint32_t result(uint32_t frameIndex);

private:
    VulkanContext* m_ctx = nullptr;
    VkImage m_idImage = VK_NULL_HANDLE;
    VkImageView m_idView = VK_NULL_HANDLE;
    VmaAllocation m_idAllocation = VK_NULL_HANDLE;
    VkImage m_depthImage = VK_NULL_HANDLE;
    VkImageView m_depthView = VK_NULL_HANDLE;
    VmaAllocation m_depthAllocation = VK_NULL_HANDLE;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    std::array<GpuBuffer, kFramesInFlight> m_readback;
};

}  // namespace ae
