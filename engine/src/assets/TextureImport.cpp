#include "adventure/assets/Importers.h"
#include "adventure/render/Ktx2.h"

#include <encoder/basisu_comp.h>
#include <stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>

namespace ae {

bool readFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return false;
    }
    out.resize(static_cast<size_t>(std::max<std::streamoff>(0, file.tellg())));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(file);
}

std::vector<uint8_t> shrinkImage(const std::vector<uint8_t>& rgba, int width, int height, int newWidth, int newHeight,
                                 bool color) {
    static const std::array<float, 256> kToLinear = [] {
        std::array<float, 256> table{};
        for (size_t i = 0; i < table.size(); ++i) {
            const float s = static_cast<float>(i) / 255.0f;
            table[i] = s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
        }
        return table;
    }();
    const auto toByte = [](float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };

    std::vector<uint8_t> out(static_cast<size_t>(newWidth) * static_cast<size_t>(newHeight) * 4);
    const float sx = static_cast<float>(width) / static_cast<float>(newWidth);
    const float sy = static_cast<float>(height) / static_cast<float>(newHeight);
    for (int y = 0; y < newHeight; ++y) {
        const float y0 = static_cast<float>(y) * sy;
        const float y1 = y0 + sy;
        for (int x = 0; x < newWidth; ++x) {
            const float x0 = static_cast<float>(x) * sx;
            const float x1 = x0 + sx;
            float sum[4] = {};
            float area = 0.0f;
            for (int v = static_cast<int>(y0); v < std::min(height, static_cast<int>(std::ceil(y1))); ++v) {
                const float h = std::min(y1, static_cast<float>(v + 1)) - std::max(y0, static_cast<float>(v));
                for (int u = static_cast<int>(x0); u < std::min(width, static_cast<int>(std::ceil(x1))); ++u) {
                    // How much of the old pixel lies inside the new one.
                    const float covered = h * (std::min(x1, static_cast<float>(u + 1)) - std::max(x0, static_cast<float>(u)));
                    const uint8_t* p = &rgba[(static_cast<size_t>(v) * static_cast<size_t>(width) + static_cast<size_t>(u)) * 4];
                    const float a = static_cast<float>(p[3]) / 255.0f * covered;
                    for (int c = 0; c < 3; ++c) {
                        sum[c] += a * (color ? kToLinear[p[c]] : static_cast<float>(p[c]) / 255.0f);
                    }
                    sum[3] += a;
                    area += covered;
                }
            }
            uint8_t* to = &out[(static_cast<size_t>(y) * static_cast<size_t>(newWidth) + static_cast<size_t>(x)) * 4];
            for (int c = 0; c < 3 && sum[3] > 0.0f; ++c) {
                const float v = sum[c] / sum[3];
                to[c] = toByte(!color ? v : v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
            }
            to[3] = toByte(sum[3] / std::max(area, 1e-9f));
        }
    }
    return out;
}

namespace {

bool encodeBasis(const std::vector<uint8_t>& rgba, int width, int height, const ImportSettings& settings,
                 const std::filesystem::path& output, std::string& error) {
    static std::once_flag once;
    std::call_once(once, [] { basisu::basisu_encoder_init(); });

    // UASTC, the higher-quality of the two Basis modes, packed with zstd.
    uint32_t flags = basisu::cFlagUASTC | basisu::cFlagKTX2 | basisu::cFlagKTX2UASTCSuperCompression |
                     basisu::cFlagThreaded | basisu::cPackUASTCLevelDefault;
    if (settings.color) {
        flags |= basisu::cFlagSRGB;
    }
    if (settings.mipmaps) {
        flags |= basisu::cFlagGenMipsWrap;
    }
    size_t size = 0;
    void* file = basisu::basis_compress(rgba.data(), static_cast<uint32_t>(width), static_cast<uint32_t>(height),
                                        static_cast<uint32_t>(width), flags, 0.0f, &size);
    if (file == nullptr) {
        error = "the texture encoder failed";
        return false;
    }
    std::ofstream out(output, std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(file), static_cast<std::streamsize>(size));
    out.close();
    basisu::basis_free_data(file);
    if (!out) {
        error = "could not write " + output.string();
        return false;
    }
    return true;
}

}  // namespace

bool encodeTexture(std::vector<uint8_t> rgba, int width, int height, const ImportSettings& settings,
                   const std::filesystem::path& output, std::string& error) {
    if (const int longest = std::max(width, height); settings.maxSize > 0 && longest > settings.maxSize) {
        const int w = std::max(1, static_cast<int>(int64_t{width} * settings.maxSize / longest));
        const int h = std::max(1, static_cast<int>(int64_t{height} * settings.maxSize / longest));
        rgba = shrinkImage(rgba, width, height, w, h, settings.color);
        width = w;
        height = h;
    }
    if (settings.compress) {
        return encodeBasis(rgba, width, height, settings, output, error);
    }
    ktx2::Image image;
    image.format = settings.color ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    while (true) {
        image.levels.push_back({image.data.size(), rgba.size()});
        image.data.insert(image.data.end(), rgba.begin(), rgba.end());
        if (!settings.mipmaps || (width == 1 && height == 1)) {
            break;
        }
        const int w = std::max(1, width / 2);
        const int h = std::max(1, height / 2);
        rgba = shrinkImage(rgba, width, height, w, h, settings.color);
        width = w;
        height = h;
    }
    return ktx2::save(output, image, error);
}

bool importTexture(const std::filesystem::path& source, const ImportSettings& settings,
                   const std::filesystem::path& output, std::string& error) {
    std::vector<uint8_t> file;
    if (!readFileBytes(source, file)) {
        error = "can't read the file";
        return false;
    }
    int w = 0;
    int h = 0;
    int channels = 0;
    const int size = static_cast<int>(file.size());
    // Look at the size first: a tiny file can claim to be enormous.
    if (stbi_info_from_memory(file.data(), size, &w, &h, &channels) != 0 && (w > 16384 || h > 16384)) {
        error = "images can be at most 16384 pixels wide or high";
        return false;
    }
    stbi_uc* pixels = stbi_load_from_memory(file.data(), size, &w, &h, &channels, STBI_rgb_alpha);
    if (pixels == nullptr) {
        error = std::string("not an image we can read (") + stbi_failure_reason() + ")";
        return false;
    }
    std::vector<uint8_t> rgba(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    stbi_image_free(pixels);
    auto thumb = output;
    thumb += ".thumb";
    return saveThumbnail(thumb, textureThumbnail(rgba, w, h)) &&
           encodeTexture(std::move(rgba), w, h, settings, output, error);
}

}  // namespace ae
