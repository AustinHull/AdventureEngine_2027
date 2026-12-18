#include "adventure/render/Screenshot.h"

#include "adventure/core/Log.h"
#include "adventure/render/RenderTarget.h"
#include "adventure/render/VkUtils.h"
#include "adventure/render/VulkanContext.h"

#include <stb_image_write.h>

namespace ae {

bool saveRenderTargetPng(VulkanContext& ctx, RenderTarget& target, const std::filesystem::path& path) {
    static_assert(RenderTarget::kFormat == VK_FORMAT_R8G8B8A8_UNORM, "readback assumes RGBA8");

    const uint32_t width = target.extent.width;
    const uint32_t height = target.extent.height;
    const VkDeviceSize size = VkDeviceSize{width} * height * 4;

    // Host-visible staging buffer the GPU copies into.
    VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
    };
    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
    allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VmaAllocationInfo allocResult{};
    AE_VK_CHECK(vmaCreateBuffer(ctx.allocator, &bufferInfo, &allocInfo, &buffer, &allocation, &allocResult));

    const VkImageLayout original = target.layout;
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        target.transition(cmd, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

        VkBufferImageCopy region{
            .bufferOffset = 0,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {0, 0, 0},
            .imageExtent = {width, height, 1},
        };
        vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);

        if (original != VK_IMAGE_LAYOUT_UNDEFINED) {
            target.transition(cmd, original);
        }
    });

    vmaInvalidateAllocation(ctx.allocator, allocation, 0, VK_WHOLE_SIZE);
    const int ok = stbi_write_png(path.string().c_str(), static_cast<int>(width), static_cast<int>(height), 4,
                                  allocResult.pMappedData, static_cast<int>(width * 4));
    vmaDestroyBuffer(ctx.allocator, buffer, allocation);

    if (ok == 0) {
        log::error("Failed to write screenshot '{}'", path.string());
        return false;
    }
    log::info("Saved screenshot {} ({}x{})", path.string(), width, height);
    return true;
}

}  // namespace ae
