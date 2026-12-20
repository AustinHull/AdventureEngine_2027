#include "adventure/render/Font.h"

#include "adventure/core/Log.h"
#include "adventure/render/BindlessTextures.h"
#include "adventure/render/SpriteBatch.h"
#include "adventure/render/TextureAtlas.h"

#include <algorithm>
#include <sstream>

namespace ae {

namespace {

uint64_t pairKey(uint32_t a, uint32_t b) {
    return (static_cast<uint64_t>(a) << 32) | b;
}

// Splits text at '\n'.
std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    size_t start = 0;
    while (true) {
        const size_t end = text.find('\n', start);
        lines.push_back(text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (end == std::string_view::npos) {
            return lines;
        }
        start = end + 1;
    }
}

}  // namespace

bool FontData::parse(std::string_view text, std::string& error) {
    std::istringstream in{std::string(text)};
    std::string line;
    int lineNumber = 0;
    while (std::getline(in, line)) {
        ++lineNumber;
        std::istringstream words(line);
        std::string keyword;
        if (!(words >> keyword) || keyword[0] == '#') {
            continue;
        }
        const std::string where = "line " + std::to_string(lineNumber) + ": ";
        if (keyword == "atlas") {
            if (!(words >> imageFile >> imageSize.x >> imageSize.y >> distanceRange)) {
                error = where + "expected 'atlas <file> <width> <height> <distanceRange>'";
                return false;
            }
        } else if (keyword == "metrics") {
            if (!(words >> lineHeight >> ascender >> descender)) {
                error = where + "expected 'metrics <lineHeight> <ascender> <descender>'";
                return false;
            }
        } else if (keyword == "glyph") {
            uint32_t codepoint = 0;
            Glyph g;
            if (!(words >> codepoint >> g.advance)) {
                error = where + "expected 'glyph <codepoint> <advance> ...'";
                return false;
            }
            // Blank glyphs (space) have only an advance.
            if (words >> g.plane.x >> g.plane.y >> g.plane.z >> g.plane.w >> g.atlas.x >> g.atlas.y >> g.atlas.z >>
                g.atlas.w) {
                g.visible = true;
            }
            glyphs[codepoint] = g;
        } else if (keyword == "kern") {
            uint32_t a = 0, b = 0;
            float advance = 0.0f;
            if (!(words >> a >> b >> advance)) {
                error = where + "expected 'kern <first> <second> <advance>'";
                return false;
            }
            kerning[pairKey(a, b)] = advance;
        } else {
            error = where + "unknown keyword '" + keyword + "'";
            return false;
        }
    }
    if (imageFile.empty() || glyphs.empty()) {
        error = "missing 'atlas' line or glyphs";
        return false;
    }
    return true;
}

const FontData::Glyph* FontData::glyph(uint32_t codepoint) const {
    auto it = glyphs.find(codepoint);
    if (it == glyphs.end()) {
        it = glyphs.find('?');
    }
    return it == glyphs.end() ? nullptr : &it->second;
}

float FontData::lineWidth(std::string_view line, float size) const {
    float pen = 0.0f;
    for (size_t i = 0; i < line.size(); ++i) {
        const auto c = static_cast<unsigned char>(line[i]);
        if (const Glyph* g = glyph(c)) {
            pen += g->advance;
        }
        if (i + 1 < line.size()) {
            auto k = kerning.find(pairKey(c, static_cast<unsigned char>(line[i + 1])));
            if (k != kerning.end()) {
                pen += k->second;
            }
        }
    }
    return pen * size;
}

glm::vec2 FontData::measure(std::string_view text, float size) const {
    const auto lines = splitLines(text);
    float width = 0.0f;
    for (std::string_view line : lines) {
        width = std::max(width, lineWidth(line, size));
    }
    return {width, static_cast<float>(lines.size()) * lineHeight * size};
}

std::vector<GlyphQuad> FontData::layout(std::string_view text, glm::vec2 anchor, float size, TextAlign align) const {
    std::vector<GlyphQuad> quads;
    // The first baseline sits one ascender below the top. (ascender < 0 with y down.)
    float baseline = anchor.y - ascender * size;
    for (std::string_view line : splitLines(text)) {
        float pen = anchor.x;
        if (align != TextAlign::Left) {
            const float w = lineWidth(line, size);
            pen -= align == TextAlign::Center ? w * 0.5f : w;
        }
        for (size_t i = 0; i < line.size(); ++i) {
            const auto c = static_cast<unsigned char>(line[i]);
            const Glyph* g = glyph(c);
            if (g == nullptr) {
                continue;
            }
            if (g->visible) {
                const glm::vec2 topLeft(pen + g->plane.x * size, baseline + g->plane.y * size);
                const glm::vec2 bottomRight(pen + g->plane.z * size, baseline + g->plane.w * size);
                quads.push_back(GlyphQuad{
                    .center = (topLeft + bottomRight) * 0.5f,
                    .size = bottomRight - topLeft,
                    .uv = g->atlas / glm::vec4(imageSize, imageSize),
                });
            }
            pen += g->advance * size;
            if (i + 1 < line.size()) {
                auto k = kerning.find(pairKey(c, static_cast<unsigned char>(line[i + 1])));
                if (k != kerning.end()) {
                    pen += k->second * size;
                }
            }
        }
        baseline += lineHeight * size;
    }
    return quads;
}

bool Font::load(VulkanContext& ctx, BindlessTextures& textures, const std::filesystem::path& fontFile,
                VkSampler sampler) {
    std::string text;
    std::string error;
    if (!readTextFile(fontFile, text)) {
        log::error("Could not open font {}", fontFile.string());
        return false;
    }
    if (!m_data.parse(text, error)) {
        log::error("Font {}: {}", fontFile.string(), error);
        return false;
    }
    // Distances, not colors: UNORM, and no mipmaps (averaging distances
    // across glyph boundaries would blur edges together).
    if (!m_texture.loadFromFile(ctx, fontFile.parent_path() / m_data.imageFile, /*srgb=*/false, /*mipmaps=*/false)) {
        return false;
    }
    m_textures = &textures;
    m_textureIndex = textures.add(m_texture, sampler);
    log::info("Loaded font {} ({} glyphs)", fontFile.filename().string(), m_data.glyphs.size());
    return true;
}

void Font::destroy() {
    if (m_textures != nullptr) {
        m_textures->remove(m_textureIndex);
        m_textures = nullptr;
    }
    m_texture.destroy();
}

void Font::draw(SpriteBatch& batch, std::string_view text, glm::vec2 anchor, float size, glm::vec4 color,
                TextAlign align, float order) const {
    for (const GlyphQuad& q : m_data.layout(text, anchor, size, align)) {
        batch.draw(Sprite{
            .position = q.center,
            .size = q.size,
            .uv = q.uv,
            .color = color,
            .texture = m_textureIndex,
            .order = order,
            .msdfRange = m_data.distanceRange,
        });
    }
}

}  // namespace ae
