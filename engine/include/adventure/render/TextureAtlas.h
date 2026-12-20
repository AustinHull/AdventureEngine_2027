#pragma once

#include "adventure/render/Texture.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace ae {

class BindlessTextures;
class VulkanContext;

// One named rectangle in an atlas.
struct AtlasRegion {
    glm::vec4 uv{0.0f, 0.0f, 1.0f, 1.0f};  // u0, v0, u1, v1, ready for Sprite::uv
    glm::vec2 pixelSize{0.0f};              // its size in the image, in pixels
};

// The atlas description, without the GPU texture: which image, and where each
// named sprite sits in it. Parsed from a small text file (an .atlas), for
// example as written by tools/make_gem_arena_art.py:
//
//   # comment
//   texture gem_arena.png 256 128    <- image file (next to the .atlas) and its size
//   sprite player_0 0 0 16 16        <- name, x, y, width, height in pixels
//
// Packing many sprites into one image means one texture for everything, and
// thanks to the bindless array, sprites from different atlases still share a
// draw call.
struct AtlasData {
    // Lets the map be searched with a std::string_view or a string literal
    // without building a temporary std::string for every lookup (C++20
    // "heterogeneous lookup"); games look regions up for every sprite drawn.
    struct NameHash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };

    std::string imageFile;
    glm::vec2 imageSize{0.0f};
    std::unordered_map<std::string, AtlasRegion, NameHash, std::equal_to<>> regions;

    // Returns false and sets `error` (with a line number) on malformed input.
    bool parse(std::string_view text, std::string& error);
    const AtlasRegion* find(std::string_view name) const;
};

// An atlas with its texture loaded and registered in the bindless array.
class TextureAtlas {
public:
    // Loads the .atlas file and the image it names (as UNORM, no mipmaps, so
    // pixels come out exactly as drawn). `sampler` sets the filtering:
    // nearest for pixel art.
    bool load(VulkanContext& ctx, BindlessTextures& textures, const std::filesystem::path& atlasFile,
              VkSampler sampler);
    void destroy();

    // Logs a warning (once per name) and returns an empty region if the name
    // is missing, so a typo shows up in the console rather than crashing.
    const AtlasRegion& region(std::string_view name) const;
    const AtlasRegion* find(std::string_view name) const { return m_data.find(name); }
    uint32_t texture() const { return m_textureIndex; }

private:
    AtlasData m_data;
    Texture m_texture;
    BindlessTextures* m_textures = nullptr;
    uint32_t m_textureIndex = 0;
    mutable std::unordered_set<std::string> m_warned;
};

// Reads a whole text file. Returns false if it can't be opened.
bool readTextFile(const std::filesystem::path& path, std::string& out);

}  // namespace ae
