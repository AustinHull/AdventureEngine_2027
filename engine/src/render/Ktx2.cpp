#include "adventure/render/Ktx2.h"

#include <transcoder/basisu_transcoder.h>
#include <zstd/zstd.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>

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

VkFormat withSrgb(VkFormat format, bool srgb) {
    static constexpr VkFormat kPairs[][2] = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB},
        {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB},
        {VK_FORMAT_BC1_RGB_UNORM_BLOCK, VK_FORMAT_BC1_RGB_SRGB_BLOCK},
        {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC1_RGBA_SRGB_BLOCK},
        {VK_FORMAT_BC2_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK},
        {VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC3_SRGB_BLOCK},
        {VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK},
    };
    for (const auto& pair : kPairs) {
        if (format == pair[0] || format == pair[1]) {
            return pair[srgb ? 1 : 0];
        }
    }
    return format;
}

namespace {

constexpr uint32_t kMaxSize = 16384;  // largest width or height we accept
constexpr uint32_t kSchemeNone = 0;
constexpr uint32_t kSchemeZstd = 2;

// Appends space for a level to `data`, aligned as buffer-to-image copies need.
uint8_t* addLevel(Image& image, size_t bytes) {
    const size_t offset = (image.data.size() + 15) & ~size_t{15};
    image.data.resize(offset + bytes);
    image.levels.push_back({offset, bytes});
    return image.data.data() + offset;
}

// Bytes in one mip level, or 0 for formats whose size we don't know.
uint64_t levelBytes(VkFormat format, uint32_t w, uint32_t h) {
    if (isBlockCompressed(format)) {
        const bool small = format <= VK_FORMAT_BC1_RGBA_SRGB_BLOCK ||
                           format == VK_FORMAT_BC4_UNORM_BLOCK || format == VK_FORMAT_BC4_SNORM_BLOCK;
        return uint64_t{(w + 3) / 4} * ((h + 3) / 4) * (small ? 8 : 16);
    }
    if (format >= VK_FORMAT_R8G8B8A8_UNORM && format <= VK_FORMAT_B8G8R8A8_SRGB) {
        return uint64_t{w} * h * 4;
    }
    return 0;
}

bool loadBasis(const std::vector<uint8_t>& file, Image& out, std::string& error, bool allowBC) {
    static std::once_flag once;
    std::call_once(once, [] { basist::basisu_transcoder_init(); });

    basist::ktx2_transcoder transcoder;
    if (!transcoder.init(file.data(), static_cast<uint32_t>(file.size())) || !transcoder.start_transcoding()) {
        error = "damaged or unsupported Basis Universal data";
        return false;
    }
    const bool srgb = transcoder.get_dfd_transfer_func() == basist::KTX2_KHR_DF_TRANSFER_SRGB;
    const auto target =
        allowBC ? basist::transcoder_texture_format::cTFBC7_RGBA : basist::transcoder_texture_format::cTFRGBA32;
    out.format = withSrgb(allowBC ? VK_FORMAT_BC7_UNORM_BLOCK : VK_FORMAT_R8G8B8A8_UNORM, srgb);
    out.width = transcoder.get_width();
    out.height = transcoder.get_height();
    const uint32_t levels = std::max(1u, transcoder.get_levels());
    for (uint32_t i = 0; i < levels; ++i) {
        const uint32_t w = std::max(1u, out.width >> i);
        const uint32_t h = std::max(1u, out.height >> i);
        const uint32_t units = allowBC ? ((w + 3) / 4) * ((h + 3) / 4) : w * h;  // blocks or pixels
        uint8_t* data = addLevel(out, size_t{units} * (allowBC ? 16 : 4));
        if (!transcoder.transcode_image_level(i, 0, 0, data, units, target)) {
            error = "could not convert mip level " + std::to_string(i);
            return false;
        }
    }
    return true;
}

}  // namespace

bool load(const std::filesystem::path& path, Image& out, std::string& error, bool allowBC) {
    out = {};
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "cannot open file";
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(std::max<std::streamoff>(0, file.tellg())));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    const uint64_t size = bytes.size();

    if (size < sizeof(kIdentifier) + kHeaderAndIndexSize || std::memcmp(bytes.data(), kIdentifier, 12) != 0) {
        error = "not a KTX2 file";
        return false;
    }
    Header h{};
    std::memcpy(&h, bytes.data() + 12, sizeof(Header));
    if (h.pixelDepth > 1 || h.layerCount > 1 || h.faceCount != 1 || h.pixelHeight == 0) {
        error = "only single 2D textures are supported (no 3D, arrays or cubemaps)";
        return false;
    }
    if (h.pixelWidth == 0 || h.pixelWidth > kMaxSize || h.pixelHeight > kMaxSize || h.levelCount > 15) {
        error = "bad size or mip count";
        return false;
    }
    if (h.vkFormat == VK_FORMAT_UNDEFINED) {
        return loadBasis(bytes, out, error, allowBC);
    }
    if (h.supercompressionScheme != kSchemeNone && h.supercompressionScheme != kSchemeZstd) {
        error = "unsupported supercompression scheme " + std::to_string(h.supercompressionScheme);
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
    for (uint32_t i = 0; i < levelCount; ++i) {
        const std::string level = "level " + std::to_string(i);
        LevelIndex li{};
        std::memcpy(&li, bytes.data() + indexOffset + i * sizeof(LevelIndex), sizeof(LevelIndex));
        if (li.byteLength == 0 || li.byteLength > size || li.byteOffset > size - li.byteLength) {
            error = level + " is out of bounds";
            return false;
        }
        // The GPU copy reads this many bytes, so a shorter level must not get through.
        const uint64_t need = levelBytes(out.format, std::max(1u, out.width >> i), std::max(1u, out.height >> i));
        const uint64_t have = h.supercompressionScheme == kSchemeZstd ? li.uncompressedByteLength : li.byteLength;
        if ((need != 0 && have != need) || have > uint64_t{kMaxSize} * kMaxSize * 16) {
            error = level + " has the wrong size";
            return false;
        }
        uint8_t* data = addLevel(out, static_cast<size_t>(have));
        if (h.supercompressionScheme == kSchemeZstd) {
            const size_t got = ZSTD_decompress(data, static_cast<size_t>(have), bytes.data() + li.byteOffset,
                                               static_cast<size_t>(li.byteLength));
            if (ZSTD_isError(got) || got != have) {
                error = level + ": damaged zstd data";
                return false;
            }
        } else {
            std::memcpy(data, bytes.data() + li.byteOffset, static_cast<size_t>(have));
        }
    }
    return true;
}

bool save(const std::filesystem::path& path, const Image& image, std::string& error) {
    const bool srgb = image.format == VK_FORMAT_R8G8B8A8_SRGB;
    if (!srgb && image.format != VK_FORMAT_R8G8B8A8_UNORM) {
        error = "only RGBA8 images can be written";
        return false;
    }
    std::vector<uint8_t> file(std::begin(kIdentifier), std::end(kIdentifier));
    const auto put = [&](const auto& value) {
        const auto* p = reinterpret_cast<const uint8_t*>(&value);
        file.insert(file.end(), p, p + sizeof(value));
    };
    // The Data Format Descriptor says what the bytes mean: 4 samples of 8 bits.
    constexpr uint32_t kDfdSize = 4 + 24 + 4 * 16;
    const auto levels = static_cast<uint32_t>(image.levels.size());
    const auto dfdOffset = static_cast<uint32_t>(12 + kHeaderAndIndexSize + levels * sizeof(LevelIndex));
    put(Header{.vkFormat = static_cast<uint32_t>(image.format), .typeSize = 1, .pixelWidth = image.width,
               .pixelHeight = image.height, .pixelDepth = 0, .layerCount = 0, .faceCount = 1, .levelCount = levels,
               .supercompressionScheme = 0, .dfdByteOffset = dfdOffset, .dfdByteLength = kDfdSize,
               .kvdByteOffset = 0, .kvdByteLength = 0});
    put(uint64_t{0});
    put(uint64_t{0});
    uint64_t offset = (dfdOffset + kDfdSize + 15) & ~15u;
    std::vector<uint64_t> offsets(levels);
    for (uint32_t i = levels; i-- > 0;) {  // smallest level first, as the format asks
        offsets[i] = offset;
        offset = (offset + image.levels[i].size + 15) & ~uint64_t{15};
    }
    for (uint32_t i = 0; i < levels; ++i) {
        put(LevelIndex{offsets[i], image.levels[i].size, image.levels[i].size});
    }
    put(kDfdSize);
    put(uint32_t{0});                                  // Khronos basic descriptor
    put(uint32_t{2 | ((kDfdSize - 4) << 16)});         // version 2, block size
    put(uint32_t{1 | (1u << 8) | ((srgb ? 2u : 1u) << 16)});  // RGBSDA, BT.709, sRGB or linear
    put(uint32_t{0});                                  // 1x1 texel blocks
    put(uint32_t{4});                                  // 4 bytes per texel
    put(uint32_t{0});
    for (uint32_t c = 0; c < 4; ++c) {
        const uint32_t channel = c == 3 ? (15u | (srgb ? 0x10u : 0u)) : c;  // alpha is always linear
        put(uint32_t{c * 8 | (7u << 16) | (channel << 24)});
        put(uint32_t{0});
        put(uint32_t{0});
        put(uint32_t{255});
    }
    file.resize(static_cast<size_t>(offset));
    for (uint32_t i = 0; i < levels; ++i) {
        std::memcpy(file.data() + offsets[i], image.data.data() + image.levels[i].offset, image.levels[i].size);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    out.close();
    if (!out) {
        error = "could not write " + path.string();
        return false;
    }
    return true;
}

}  // namespace ae::ktx2
