#pragma once

#include "adventure/render/Texture.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ae {

class BindlessTextures;
class SpriteBatch;
class VulkanContext;

enum class TextAlign { Left, Center, Right };

// One glyph's quad, ready to become a Sprite.
struct GlyphQuad {
    glm::vec2 center;
    glm::vec2 size;
    glm::vec4 uv;
};

// An MSDF font's metrics and atlas layout, without the GPU texture. Parsed
// from the .font file tools/bake_font.py writes; lays out text on the CPU.
//
// Sizes: `size` is the font size in world units (pixels, with a screen
// camera): the height of one em. Glyph metrics in the file are in ems.
struct FontData {
    struct Glyph {
        float advance = 0.0f;       // ems to move right after this glyph
        glm::vec4 plane{0.0f};      // quad relative to the pen: left, top, right, bottom (ems, y down)
        glm::vec4 atlas{0.0f};      // the same in atlas pixels
        bool visible = false;       // false for space and other blank glyphs
    };

    std::string imageFile;
    glm::vec2 imageSize{0.0f};
    float distanceRange = 0.0f;  // atlas pixels; becomes Sprite::msdfRange
    float lineHeight = 1.2f;     // ems between baselines
    float ascender = -1.0f;      // ems from the baseline to the top of tall letters (negative: y down)
    float descender = 0.25f;
    std::unordered_map<uint32_t, Glyph> glyphs;
    std::unordered_map<uint64_t, float> kerning;  // (first << 32 | second) -> extra advance in ems

    bool parse(std::string_view text, std::string& error);

    // Width of the widest line and height of all lines, at `size`.
    glm::vec2 measure(std::string_view text, float size) const;
    // One quad per visible glyph. `anchor` is the top of the first line; its x
    // is the left edge, center or right edge of each line depending on `align`.
    // '\n' starts a new line. Characters the font lacks are drawn as '?'.
    std::vector<GlyphQuad> layout(std::string_view text, glm::vec2 anchor, float size,
                                  TextAlign align = TextAlign::Left) const;

private:
    const Glyph* glyph(uint32_t codepoint) const;
    float lineWidth(std::string_view line, float size) const;
};

// An MSDF font with its atlas on the GPU. Text drawn with it stays sharp at
// any size and any zoom, from one small texture.
class Font {
public:
    // Loads the .font file and the atlas image it names. `sampler` must
    // filter linearly (the shader interpolates distances).
    bool load(VulkanContext& ctx, BindlessTextures& textures, const std::filesystem::path& fontFile, VkSampler sampler);
    void destroy();

    void draw(SpriteBatch& batch, std::string_view text, glm::vec2 anchor, float size, glm::vec4 color,
              TextAlign align = TextAlign::Left, float order = 0.0f) const;
    glm::vec2 measure(std::string_view text, float size) const { return m_data.measure(text, size); }
    const FontData& data() const { return m_data; }

private:
    FontData m_data;
    Texture m_texture;
    BindlessTextures* m_textures = nullptr;
    uint32_t m_textureIndex = 0;
};

}  // namespace ae
