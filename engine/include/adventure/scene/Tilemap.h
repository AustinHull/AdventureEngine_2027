#pragma once

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace ae {

// A grid of tiles, one character per tile, loaded from plain text:
//
//   ##########
//   #..P....S#      each character is a tile type; the game decides what
//   #..####..#      they mean ('#' wall, '.' floor, 'P' player start...)
//   ##########
//
// Tile (0, 0) is the top-left; tile (x, y) covers world x in
// [x*tileSize, (x+1)*tileSize) and y likewise, with y down (see Camera2D).
//
// Collision: some characters are solid (setSolid). move() slides an
// axis-aligned box through the map, stopping at solid tiles. It moves along
// x, then along y, so a box pushing diagonally into a wall slides along it
// instead of sticking.
class Tilemap {
public:
    // Every row must be the same width (trailing '\r' is ignored, so Windows
    // line endings work). Returns false with a message otherwise.
    bool parse(std::string_view text, std::string& error);

    int width() const { return m_width; }
    int height() const { return m_height; }
    float tileSize = 16.0f;
    glm::vec2 worldSize() const { return glm::vec2(static_cast<float>(m_width), static_cast<float>(m_height)) * tileSize; }

    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < m_width && y < m_height; }
    // The tile character, or `outside` for coordinates off the map.
    char at(int x, int y, char outside = '\0') const;
    void set(int x, int y, char tile);

    // Which characters block movement. Off-map counts as solid.
    void setSolid(std::string_view chars) { m_solidChars = std::string(chars); }
    bool solid(int x, int y) const;

    glm::ivec2 tileAt(glm::vec2 world) const {
        return {static_cast<int>(std::floor(world.x / tileSize)), static_cast<int>(std::floor(world.y / tileSize))};
    }
    glm::vec2 tileCenter(int x, int y) const {
        return (glm::vec2(static_cast<float>(x), static_cast<float>(y)) + 0.5f) * tileSize;
    }
    // Every tile with this character, e.g. spawn points.
    std::vector<glm::ivec2> find(char tile) const;

    // Does a box (center, half size) overlap any solid tile?
    bool overlapsSolid(glm::vec2 center, glm::vec2 halfSize) const;
    // Moves a box by `delta`, stopping flush against solid tiles. Each axis
    // step must be smaller than one tile (true at fixed-timestep speeds).
    glm::vec2 move(glm::vec2 center, glm::vec2 halfSize, glm::vec2 delta) const;

    // Calls fn(x, y, tile) for every tile touching the world rectangle, e.g.
    // the camera's view, so drawing skips the parts of the map off screen.
    template <typename Fn>
    void forEachTileIn(glm::vec2 topLeft, glm::vec2 bottomRight, Fn&& fn) const {
        const glm::ivec2 a = tileAt(topLeft);
        const glm::ivec2 b = tileAt(bottomRight);
        for (int y = std::max(a.y, 0); y <= std::min(b.y, m_height - 1); ++y) {
            for (int x = std::max(a.x, 0); x <= std::min(b.x, m_width - 1); ++x) {
                fn(x, y, m_tiles[static_cast<size_t>(y * m_width + x)]);
            }
        }
    }

private:
    int m_width = 0;
    int m_height = 0;
    std::vector<char> m_tiles;
    std::string m_solidChars = "#";
};

}  // namespace ae
