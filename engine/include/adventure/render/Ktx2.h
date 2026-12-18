#pragma once

#include <volk.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ae::ktx2 {

// KTX2 is Khronos' container for GPU-ready textures: the pixel data is stored
// in a VkFormat (often block-compressed, like BC7) with every mip level already
// built, so loading is a straight copy into VRAM. No decoding, no mip
// generation at load time.
//
// This reader covers the common case: one 2D image (no arrays or cubemaps),
// no supercompression. Files encoded to Basis Universal (`toktx --encode`) or
// zstd-compressed (`--zcmp`) are rejected with a clear message; supporting
// those needs the KTX-Software library and is left for the asset pipeline
// milestone.

struct Level {
    uint64_t offset = 0;  // into Image::data
    uint64_t size = 0;
};

struct Image {
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<Level> levels;  // levels[0] is full size
    std::vector<uint8_t> data;  // the whole file
};

// Returns false and sets `error` on failure.
bool load(const std::filesystem::path& path, Image& out, std::string& error);

// True for the BC1..BC7 formats (which need the textureCompressionBC feature).
bool isBlockCompressed(VkFormat format);

}  // namespace ae::ktx2
