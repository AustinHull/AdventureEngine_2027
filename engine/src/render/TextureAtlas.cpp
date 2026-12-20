#include "adventure/render/TextureAtlas.h"

#include "adventure/core/Log.h"
#include "adventure/render/BindlessTextures.h"

#include <fstream>
#include <sstream>

namespace ae {

bool readTextFile(const std::filesystem::path& path, std::string& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    out = ss.str();
    return true;
}

bool AtlasData::parse(std::string_view text, std::string& error) {
    std::istringstream in{std::string(text)};
    std::string line;
    int lineNumber = 0;
    while (std::getline(in, line)) {
        ++lineNumber;
        std::istringstream words(line);
        std::string keyword;
        if (!(words >> keyword) || keyword[0] == '#') {
            continue;  // blank line or comment
        }
        if (keyword == "texture") {
            if (!(words >> imageFile >> imageSize.x >> imageSize.y) || imageSize.x <= 0 || imageSize.y <= 0) {
                error = "line " + std::to_string(lineNumber) + ": expected 'texture <file> <width> <height>'";
                return false;
            }
        } else if (keyword == "sprite") {
            std::string name;
            float x = 0, y = 0, w = 0, h = 0;
            if (!(words >> name >> x >> y >> w >> h)) {
                error = "line " + std::to_string(lineNumber) + ": expected 'sprite <name> <x> <y> <w> <h>'";
                return false;
            }
            if (imageSize.x <= 0) {
                error = "line " + std::to_string(lineNumber) + ": 'sprite' before 'texture'";
                return false;
            }
            regions[name] = AtlasRegion{
                .uv = {x / imageSize.x, y / imageSize.y, (x + w) / imageSize.x, (y + h) / imageSize.y},
                .pixelSize = {w, h},
            };
        } else {
            error = "line " + std::to_string(lineNumber) + ": unknown keyword '" + keyword + "'";
            return false;
        }
    }
    if (imageFile.empty()) {
        error = "no 'texture' line";
        return false;
    }
    return true;
}

const AtlasRegion* AtlasData::find(std::string_view name) const {
    auto it = regions.find(name);
    return it == regions.end() ? nullptr : &it->second;
}

bool TextureAtlas::load(VulkanContext& ctx, BindlessTextures& textures, const std::filesystem::path& atlasFile,
                        VkSampler sampler) {
    std::string text;
    std::string error;
    if (!readTextFile(atlasFile, text)) {
        log::error("Could not open atlas {}", atlasFile.string());
        return false;
    }
    if (!m_data.parse(text, error)) {
        log::error("Atlas {}: {}", atlasFile.string(), error);
        return false;
    }
    if (!m_texture.loadFromFile(ctx, atlasFile.parent_path() / m_data.imageFile, /*srgb=*/false, /*mipmaps=*/false)) {
        return false;
    }
    m_textures = &textures;
    m_textureIndex = textures.add(m_texture, sampler);
    log::info("Loaded atlas {} ({} sprites)", atlasFile.filename().string(), m_data.regions.size());
    return true;
}

void TextureAtlas::destroy() {
    if (m_textures != nullptr) {
        m_textures->remove(m_textureIndex);
        m_textures = nullptr;
    }
    m_texture.destroy();
}

const AtlasRegion& TextureAtlas::region(std::string_view name) const {
    static const AtlasRegion kMissing{};
    if (const AtlasRegion* r = m_data.find(name)) {
        return *r;
    }
    if (m_warned.insert(std::string(name)).second) {
        log::warn("Atlas has no sprite named '{}'", name);
    }
    return kMissing;
}

}  // namespace ae
