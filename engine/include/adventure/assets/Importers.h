#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ae {

// How an asset is imported: the settings in its .meta file. Only the part for
// its own type matters.
struct ImportSettings {
    // Textures
    bool compress = true;   // Basis Universal: about 1/4 the video memory, slightly lossy
    bool mipmaps = true;    // smaller copies for when it's far away
    bool color = true;      // false for data such as masks, which must not be treated as sRGB
    int maxSize = 0;        // shrink so neither side is longer than this; 0 = keep
    // Models
    float scale = 1.0f;

    bool operator==(const ImportSettings&) const = default;
};

// Importers turn a source file into what the engine loads. They run on a
// background thread, so they touch no GPU, scene or shared state. Each writes
// its result to `output` and a preview to `output` + ".thumb".
//
// Bump kImporterVersion when any of them changes what it writes: everything
// is then imported again.
inline constexpr int kImporterVersion = 1;

bool importTexture(const std::filesystem::path& source, const ImportSettings& settings,
                   const std::filesystem::path& output, std::string& error);
// `sourcePath` is the model's own path relative to assets/, to work out what
// its texture paths refer to. Images inside the file become `output` + ".0", ".1"...
bool importModel(const std::filesystem::path& source, const std::string& sourcePath, const ImportSettings& settings,
                 const std::filesystem::path& output, std::string& error);
bool importAudio(const std::filesystem::path& source, const std::filesystem::path& output, std::string& error);

// Other files a source needs (a .gltf's .bin), so a change to them counts too.
std::vector<std::filesystem::path> importDependencies(const std::filesystem::path& source);

// Encodes RGBA pixels the way importTexture does.
bool encodeTexture(std::vector<uint8_t> rgba, int width, int height, const ImportSettings& settings,
                   const std::filesystem::path& output, std::string& error);

// --- Previews: kThumbnailSize squared RGBA pixels ---
inline constexpr int kThumbnailSize = 96;
using Thumbnail = std::vector<uint8_t>;

struct ModelData;
struct AudioClip;
Thumbnail textureThumbnail(const std::vector<uint8_t>& rgba, int width, int height);
struct Picture {
    std::vector<uint8_t> rgba;
    int width = 0;
    int height = 0;
};
// A small software renderer. `embedded` holds the images inside the model
// file; textures in files of their own show as plain material color.
Thumbnail modelThumbnail(const ModelData& model, const std::vector<Picture>& embedded = {});
Thumbnail audioThumbnail(const AudioClip& clip);  // the waveform
bool saveThumbnail(const std::filesystem::path& path, const Thumbnail& thumbnail);
bool loadThumbnail(const std::filesystem::path& path, Thumbnail& out);

// Shrinks an RGBA image by averaging the pixels each new one covers, weighted
// by alpha. `color`: average as light (sRGB values are not proportional to
// brightness), or shrunk images come out too dark.
std::vector<uint8_t> shrinkImage(const std::vector<uint8_t>& rgba, int width, int height, int newWidth, int newHeight,
                                 bool color);

bool readFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out);

}  // namespace ae
