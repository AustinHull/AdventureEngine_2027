#pragma once

#include "adventure/render/Vma.h"

#include <cstdint>
#include <filesystem>

namespace ae {

class VulkanContext;
namespace ktx2 {
struct Image;
}

// A sampled 2D texture with a full mip chain, ready for shaders to read
// (SHADER_READ_ONLY_OPTIMAL). Movable, not copyable.
//
// Coming from OpenGL: this replaces glTexImage2D + glGenerateMipmap. Vulkan has
// no "generate mipmaps" call. We upload level 0, then blit each level from the
// one above it (see Texture.cpp).
class Texture {
public:
    Texture() = default;
    ~Texture();
    Texture(Texture&& other) noexcept;
    Texture& operator=(Texture&& other) noexcept;
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    // `rgba` is width*height*4 bytes. Color images should use srgb=true so the
    // sampler converts them to linear values for lighting math.
    bool createFromPixels(VulkanContext& ctx, const uint8_t* rgba, uint32_t width, uint32_t height, bool srgb = true,
                          bool mipmaps = true);

    // Uploads a parsed KTX2 file: its format and every pre-built mip level, as is.
    bool createFromKtx2(VulkanContext& ctx, const ktx2::Image& ktx);

    // Loads .ktx2 files through the KTX2 reader, and PNG/JPG/TGA/BMP via
    // stb_image (`srgb` only applies to the latter; KTX2 says its own format).
    // `mipmaps` = false for pixel art and atlases, where averaging texels
    // would bleed neighbouring sprites into each other.
    bool loadFromFile(VulkanContext& ctx, const std::filesystem::path& path, bool srgb = true, bool mipmaps = true);

    // Magenta/black checkerboard: the engine's "missing texture".
    bool createFallback(VulkanContext& ctx);

    void destroy();
    bool valid() const { return image != VK_NULL_HANDLE; }

    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkExtent2D extent{};
    uint32_t mipLevels = 1;

private:
    VkDevice m_device = VK_NULL_HANDLE;
    VmaAllocator m_allocator = VK_NULL_HANDLE;
    VmaAllocation m_allocation = VK_NULL_HANDLE;
};

// A sampler describes *how* to read a texture (filtering, wrapping). In Vulkan
// it's a separate object from the image, like OpenGL's sampler objects.
VkSampler createSampler(VulkanContext& ctx, bool linear = true, bool repeat = true);

}  // namespace ae
