#include <adventure/render/Ktx2.h>

#include <doctest/doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

// Builds a minimal KTX2 file in memory: identifier, header, index, one
// level index entry per mip, then the pixel data.
struct Ktx2Builder {
    uint32_t vkFormat = 37;  // VK_FORMAT_R8G8B8A8_UNORM
    uint32_t width = 4;
    uint32_t height = 4;
    uint32_t faceCount = 1;
    uint32_t supercompression = 0;
    uint32_t levels = 1;
    bool corruptLevelOffset = false;

    std::vector<uint8_t> build() const {
        std::vector<uint8_t> file = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
        auto u32 = [&](uint32_t v) {
            for (int i = 0; i < 4; ++i) file.push_back(static_cast<uint8_t>(v >> (8 * i)));
        };
        auto u64 = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) file.push_back(static_cast<uint8_t>(v >> (8 * i)));
        };
        u32(vkFormat);
        u32(1);  // typeSize
        u32(width);
        u32(height);
        u32(0);  // pixelDepth
        u32(0);  // layerCount
        u32(faceCount);
        u32(levels);
        u32(supercompression);
        u32(0), u32(0), u32(0), u32(0);  // dfd, kvd offset/length
        u64(0), u64(0);                  // sgd offset/length

        // Level data follows the index; each level is w*h*4 bytes.
        uint64_t offset = 80 + 24ull * levels;
        std::vector<uint64_t> sizes;
        for (uint32_t i = 0; i < levels; ++i) {
            const uint64_t w = std::max(1u, width >> i), h = std::max(1u, height >> i);
            sizes.push_back(w * h * 4);
        }
        for (uint32_t i = 0; i < levels; ++i) {
            u64(corruptLevelOffset ? 1u << 30 : offset);
            u64(sizes[i]);
            u64(sizes[i]);
            offset += sizes[i];
        }
        for (uint64_t s : sizes) {
            file.insert(file.end(), s, 0x7F);
        }
        return file;
    }
};

std::filesystem::path writeTemp(const std::vector<uint8_t>& bytes, const char* name) {
    const auto path = std::filesystem::temp_directory_path() / name;
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                                static_cast<std::streamsize>(bytes.size()));
    return path;
}

}  // namespace

TEST_CASE("KTX2: a valid file with mips loads") {
    Ktx2Builder b;
    b.levels = 3;  // 4x4, 2x2, 1x1
    const auto path = writeTemp(b.build(), "ae_test_valid.ktx2");
    ae::ktx2::Image image;
    std::string error;
    REQUIRE_MESSAGE(ae::ktx2::load(path, image, error), error);
    CHECK(image.format == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(image.width == 4);
    CHECK(image.height == 4);
    REQUIRE(image.levels.size() == 3);
    CHECK(image.levels[0].size == 64);
    CHECK(image.levels[2].size == 4);
    CHECK(image.data[image.levels[1].offset] == 0x7F);
    std::filesystem::remove(path);
}

TEST_CASE("KTX2: files that aren't KTX2 are rejected") {
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.resize(200, 0);
    const auto path = writeTemp(png, "ae_test_notktx.ktx2");
    ae::ktx2::Image image;
    std::string error;
    CHECK_FALSE(ae::ktx2::load(path, image, error));
    CHECK(error == "not a KTX2 file");
    std::filesystem::remove(path);
}

TEST_CASE("KTX2: supercompressed files get a clear error") {
    Ktx2Builder b;
    b.supercompression = 2;  // zstd
    const auto path = writeTemp(b.build(), "ae_test_zstd.ktx2");
    ae::ktx2::Image image;
    std::string error;
    CHECK_FALSE(ae::ktx2::load(path, image, error));
    CHECK(error.find("supercompressed") != std::string::npos);
    std::filesystem::remove(path);
}

TEST_CASE("KTX2: cubemaps are rejected") {
    Ktx2Builder b;
    b.faceCount = 6;
    const auto path = writeTemp(b.build(), "ae_test_cube.ktx2");
    ae::ktx2::Image image;
    std::string error;
    CHECK_FALSE(ae::ktx2::load(path, image, error));
    std::filesystem::remove(path);
}

TEST_CASE("KTX2: a level pointing past the end of the file is rejected") {
    Ktx2Builder b;
    b.corruptLevelOffset = true;
    const auto path = writeTemp(b.build(), "ae_test_corrupt.ktx2");
    ae::ktx2::Image image;
    std::string error;
    CHECK_FALSE(ae::ktx2::load(path, image, error));
    CHECK(error.find("out of bounds") != std::string::npos);
    std::filesystem::remove(path);
}

TEST_CASE("KTX2: BC formats are recognized as block-compressed") {
    CHECK(ae::ktx2::isBlockCompressed(VK_FORMAT_BC1_RGB_SRGB_BLOCK));
    CHECK(ae::ktx2::isBlockCompressed(VK_FORMAT_BC7_UNORM_BLOCK));
    CHECK_FALSE(ae::ktx2::isBlockCompressed(VK_FORMAT_R8G8B8A8_SRGB));
}
