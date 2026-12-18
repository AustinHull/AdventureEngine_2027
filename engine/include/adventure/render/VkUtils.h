#pragma once

#include <volk.h>

#include <filesystem>

// Aborts with a readable message if a Vulkan call fails. Vulkan returns error
// codes instead of setting global state like glGetError(), so check every call
// that returns VkResult.
#define AE_VK_CHECK(expr)                                                  \
    do {                                                                   \
        VkResult ae_vk_result_ = (expr);                                   \
        if (ae_vk_result_ != VK_SUCCESS) {                                 \
            ::ae::vk::fatal(ae_vk_result_, #expr, __FILE__, __LINE__);     \
        }                                                                  \
    } while (0)

namespace ae::vk {

[[noreturn]] void fatal(VkResult result, const char* expr, const char* file, int line);
const char* resultString(VkResult result);

VkImageSubresourceRange colorSubresourceRange();
VkImageSubresourceRange depthSubresourceRange();

// Inserts a pipeline barrier that moves `image` from `oldLayout` to `newLayout`.
//
// Coming from OpenGL: the driver used to do this for you. In Vulkan you tell
// the GPU when an image changes role (render target -> texture -> copy
// source), and which earlier work must finish first.
//
// This helper is deliberately conservative: it waits on ALL_COMMANDS. That is
// correct but not optimal. A render graph (roadmap milestone 9) will compute
// tight stage/access masks automatically.
void transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout);

// Same, for an explicit subresource range (specific mip levels, or a depth image).
void transitionImage(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                     const VkImageSubresourceRange& range);

// Copies (and scales/format-converts) `src` into `dst`. Both must already be in
// TRANSFER_SRC_OPTIMAL / TRANSFER_DST_OPTIMAL layouts respectively.
void blitImage(VkCommandBuffer cmd, VkImage src, VkExtent2D srcSize, VkImage dst, VkExtent2D dstSize);

// Loads a compiled .spv file. Returns VK_NULL_HANDLE (and logs) on failure.
VkShaderModule loadShaderModule(VkDevice device, const std::filesystem::path& path);

}  // namespace ae::vk
