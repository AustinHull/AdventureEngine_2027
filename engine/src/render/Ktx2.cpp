#include "adventure/render/Ktx2.h"

#include <cstring>
#include <fstream>

namespace ae::ktx2 {
namespace {

// The KTX2 file starts with this 12-byte identifier: "«KTX 20»\r\n\x1A\n".
constexpr uint8_t kIdentifier[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};

// Header + the 32-bit part of the index, as laid out in the file (little-endian).
// The file continues with sgdByteOffset/sgdByteLength (2 x uint64), which we
// don't need; they're left out so the struct has no padding.
struct Header {
    uint32_t vkFormat;
    uint32_t typeSize;
    uint32_t pixelWidth;
    uint32_t pixelHeight;
    uint32_t pixelDepth;
    uint32_t layerCount;
    uint32_t faceCount;
    uint32_t levelCount;
    uint32_t supercompressionScheme;
    uint32_t dfdByteOffset;
    uint32_t dfdByteLength;
    uint32_t kvdByteOffset;
    uint32_t kvdByteLength;
};
static_assert(sizeof(Header) == 52, "KTX2 header layout");
constexpr size_t kHeaderAndIndexSize = 52 + 16;  // + sgdByteOffset, sgdByteLength

struct LevelIndex {
    uint64_t byteOffset;
    uint64_t byteLength;
    uint64_t uncompressedByteLength;
};

}  // namespace

bool isBlockCompressed(VkFormat format) {
    return format >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && format <= VK_FORMAT_BC7_SRGB_BLOCK;
}

bool load(const std::filesystem::path& path, Image& out, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "cannot open file";
        return false;
    }
    const auto size = static_cast<size_t>(file.tellg());
    out.data.resize(size);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(out.data.data()), static_cast<std::streamsize>(size));

    if (size < sizeof(kIdentifier) + kHeaderAndIndexSize || std::memcmp(out.data.data(), kIdentifier, 12) != 0) {
        error = "not a KTX2 file";
        return false;
    }
    Header h{};
    std::memcpy(&h, out.data.data() + 12, sizeof(Header));

    if (h.supercompressionScheme != 0) {
        error = "supercompressed KTX2 (Basis/zstd) is not supported yet; re-export without --encode/--zcmp";
        return false;
    }
    if (h.vkFormat == VK_FORMAT_UNDEFINED) {
        error = "KTX2 has no VkFormat (Basis Universal data); not supported yet";
        return false;
    }
    if (h.pixelDepth > 1 || h.layerCount > 1 || h.faceCount != 1 || h.pixelHeight == 0) {
        error = "only single 2D textures are supported (no 3D, arrays or cubemaps)";
        return false;
    }

    const uint32_t levelCount = h.levelCount == 0 ? 1 : h.levelCount;  // 0 means "generate mips yourself"
    const size_t indexOffset = 12 + kHeaderAndIndexSize;  // level index starts at byte 80
    if (indexOffset + levelCount * sizeof(LevelIndex) > size) {
        error = "truncated level index";
        return false;
    }

    out.format = static_cast<VkFormat>(h.vkFormat);
    out.width = h.pixelWidth;
    out.height = h.pixelHeight;
    out.levels.resize(levelCount);
    for (uint32_t i = 0; i < levelCount; ++i) {
        LevelIndex li{};
        std::memcpy(&li, out.data.data() + indexOffset + i * sizeof(LevelIndex), sizeof(LevelIndex));
        if (li.byteOffset + li.byteLength > size || li.byteLength == 0) {
            error = "level " + std::to_string(i) + " is out of bounds";
            return false;
        }
        out.levels[i] = {li.byteOffset, li.byteLength};
    }
    return true;
}

}  // namespace ae::ktx2
