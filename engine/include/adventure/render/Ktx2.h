#pragma once

#include <volk.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ae::ktx2 {

// KTX2 is Khronos' container for GPU-ready textures: the pixel data is stored
// in a VkFormat (often block-compressed, like BC7) with every mip level already
// built, so loading is close to a straight copy into VRAM.
//
// This reader covers one 2D image (no arrays or cubemaps):
//   - any uncompressed or BC1..BC7 format, optionally zstd-compressed
//   - Basis Universal (ETC1S and UASTC): one file that's converted while
//     loading into whatever this GPU can use. Ours use BC7, or plain RGBA
//     where BC isn't supported.

struct Level {
    uint64_t offset = 0;  // into Image::data
    uint64_t size = 0;
};

struct Image {
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<Level> levels;  // levels[0] is full size; offsets are 16-byte aligned
    std::vector<uint8_t> data;
};

// Returns false and sets `error` on failure. `allowBC`: whether Basis files
// may be converted to BC7 (VulkanContext::supportsBC).
bool load(const std::filesystem::path& path, Image& out, std::string& error, bool allowBC = true);

// Writes an uncompressed RGBA8 image (VK_FORMAT_R8G8B8A8_UNORM or _SRGB).
bool save(const std::filesystem::path& path, const Image& image, std::string& error);

// True for the BC1..BC7 formats (which need the textureCompressionBC feature).
bool isBlockCompressed(VkFormat format);
// The sRGB or UNORM version of a format; the same format if it has only one.
VkFormat withSrgb(VkFormat format, bool srgb);

}  // namespace ae::ktx2
