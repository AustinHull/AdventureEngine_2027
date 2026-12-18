#include "adventure/render/VkUtils.h"

#include "adventure/core/Log.h"


#include <cstdlib>
#include <fstream>
#include <vector>

namespace ae::vk {

void fatal(VkResult result, const char* expr, const char* file, int line) {
    log::error("Vulkan call failed: {} returned {} ({}:{})", expr, resultString(result), file, line);
    std::abort();
}

const char* resultString(VkResult result) {
    switch (result) {
#define AE_CASE(x) \
    case x: return #x;
        AE_CASE(VK_SUCCESS)
        AE_CASE(VK_NOT_READY)
        AE_CASE(VK_TIMEOUT)
        AE_CASE(VK_INCOMPLETE)
        AE_CASE(VK_SUBOPTIMAL_KHR)
        AE_CASE(VK_ERROR_OUT_OF_HOST_MEMORY)
        AE_CASE(VK_ERROR_OUT_OF_DEVICE_MEMORY)
        AE_CASE(VK_ERROR_INITIALIZATION_FAILED)
        AE_CASE(VK_ERROR_DEVICE_LOST)
        AE_CASE(VK_ERROR_MEMORY_MAP_FAILED)
        AE_CASE(VK_ERROR_LAYER_NOT_PRESENT)
        AE_CASE(VK_ERROR_EXTENSION_NOT_PRESENT)
        AE_CASE(VK_ERROR_FEATURE_NOT_PRESENT)
        AE_CASE(VK_ERROR_INCOMPATIBLE_DRIVER)
        AE_CASE(VK_ERROR_TOO_MANY_OBJECTS)
        AE_CASE(VK_ERROR_FORMAT_NOT_SUPPORTED)
        AE_CASE(VK_ERROR_FRAGMENTED_POOL)
        AE_CASE(VK_ERROR_OUT_OF_POOL_MEMORY)
        AE_CASE(VK_ERROR_SURFACE_LOST_KHR)
        AE_CASE(VK_ERROR_NATIVE_WINDOW_IN_USE_KHR)
        AE_CASE(VK_ERROR_OUT_OF_DATE_KHR)
        AE_CASE(VK_ERROR_UNKNOWN)
#undef AE_CASE
        default: return "VK_ERROR_<other>";
    }
}

VkImageSubresourceRange colorSubresourceRange() {
    return {
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = VK_REMAINING_MIP_LEVELS,
        .baseArrayLayer = 0,
        .layerCount = VK_REMAINING_ARRAY_LAYERS,
    };
}

VkImageSubresourceRange depthSubresourceRange() {
    VkImageSubresourceRange range = colorSubresourceRange();
    range.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    return range;
}

void transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout) {
    const bool depth = newLayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL ||
                       newLayout == VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
    transitionImage(cmd, image, oldLayout, newLayout, depth ? depthSubresourceRange() : colorSubresourceRange());
}

void transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                     const VkImageSubresourceRange& range) {
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .dstAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
        .oldLayout = oldLayout,
        .newLayout = newLayout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = range,
    };

    VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

void blitImage(VkCommandBuffer cmd, VkImage src, VkExtent2D srcSize, VkImage dst, VkExtent2D dstSize) {
    VkImageBlit2 region{
        .sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2,
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
    };
    region.srcOffsets[1] = {static_cast<int32_t>(srcSize.width), static_cast<int32_t>(srcSize.height), 1};
    region.dstOffsets[1] = {static_cast<int32_t>(dstSize.width), static_cast<int32_t>(dstSize.height), 1};

    VkBlitImageInfo2 info{
        .sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2,
        .srcImage = src,
        .srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .dstImage = dst,
        .dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .regionCount = 1,
        .pRegions = &region,
        .filter = VK_FILTER_LINEAR,
    };
    vkCmdBlitImage2(cmd, &info);
}

VkShaderModule loadShaderModule(VkDevice device, const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        log::error("Could not open shader '{}'", path.string());
        return VK_NULL_HANDLE;
    }

    // SPIR-V is a stream of 32-bit words.
    const auto size = static_cast<size_t>(file.tellg());
    std::vector<uint32_t> code(size / sizeof(uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(size));

    // Reject truncated or non-SPIR-V files before they reach the driver
    // (matters for hot-reload, where a file can be read mid-write).
    constexpr uint32_t kSpirvMagic = 0x07230203;
    if (size < 20 || size % sizeof(uint32_t) != 0 || !file || code[0] != kSpirvMagic) {
        log::error("'{}' is not a valid SPIR-V file", path.string());
        return VK_NULL_HANDLE;
    }

    VkShaderModuleCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = code.size() * sizeof(uint32_t),
        .pCode = code.data(),
    };
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device, &info, nullptr, &module) != VK_SUCCESS) {
        log::error("vkCreateShaderModule failed for '{}'", path.string());
        return VK_NULL_HANDLE;
    }
    return module;
}

}  // namespace ae::vk
