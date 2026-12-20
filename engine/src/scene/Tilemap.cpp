#include "adventure/scene/Tilemap.h"

namespace ae {

bool Tilemap::parse(std::string_view text, std::string& error) {
    std::vector<std::string_view> rows;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view row = text.substr(start, end - start);
        if (!row.empty() && row.back() == '\r') {
            row.remove_suffix(1);
        }
        if (!row.empty()) {
            rows.push_back(row);
        }
        start = end + 1;
    }
    if (rows.empty()) {
        error = "the map is empty";
        return false;
    }
    m_width = static_cast<int>(rows[0].size());
    m_height = static_cast<int>(rows.size());
    m_tiles.clear();
    m_tiles.reserve(static_cast<size_t>(m_width * m_height));
    for (size_t y = 0; y < rows.size(); ++y) {
        if (static_cast<int>(rows[y].size()) != m_width) {
            error = "row " + std::to_string(y + 1) + " is " + std::to_string(rows[y].size()) +
                    " tiles wide; the first row is " + std::to_string(m_width);
            return false;
        }
        m_tiles.insert(m_tiles.end(), rows[y].begin(), rows[y].end());
    }
    return true;
}

char Tilemap::at(int x, int y, char outside) const {
    return inside(x, y) ? m_tiles[static_cast<size_t>(y * m_width + x)] : outside;
}

void Tilemap::set(int x, int y, char tile) {
    if (inside(x, y)) {
        m_tiles[static_cast<size_t>(y * m_width + x)] = tile;
    }
}

bool Tilemap::solid(int x, int y) const {
    if (!inside(x, y)) {
        return true;
    }
    return m_solidChars.find(at(x, y)) != std::string::npos;
}

std::vector<glm::ivec2> Tilemap::find(char tile) const {
    std::vector<glm::ivec2> out;
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            if (at(x, y) == tile) {
                out.emplace_back(x, y);
            }
        }
    }
    return out;
}

bool Tilemap::overlapsSolid(glm::vec2 center, glm::vec2 halfSize) const {
    // A tiny inset so a box resting exactly on a tile edge doesn't count as
    // overlapping the tile beyond it.
    constexpr float kInset = 1e-3f;
    const glm::ivec2 a = tileAt(center - halfSize + kInset);
    const glm::ivec2 b = tileAt(center + halfSize - kInset);
    for (int y = a.y; y <= b.y; ++y) {
        for (int x = a.x; x <= b.x; ++x) {
            if (solid(x, y)) {
                return true;
            }
        }
    }
    return false;
}

glm::vec2 Tilemap::move(glm::vec2 center, glm::vec2 halfSize, glm::vec2 delta) const {
    // One axis at a time: try the move; if it ends inside a wall, snap the
    // box flush against the wall's edge on that axis.
    for (int axis = 0; axis < 2; ++axis) {
        if (delta[axis] == 0.0f) {
            continue;
        }
        glm::vec2 next = center;
        next[axis] += delta[axis];
        if (overlapsSolid(next, halfSize)) {
            if (delta[axis] > 0.0f) {
                const float edge = std::floor((next[axis] + halfSize[axis]) / tileSize) * tileSize;
                next[axis] = edge - halfSize[axis];
            } else {
                const float edge = (std::floor((next[axis] - halfSize[axis]) / tileSize) + 1.0f) * tileSize;
                next[axis] = edge + halfSize[axis];
            }
            if (overlapsSolid(next, halfSize)) {
                next[axis] = center[axis];  // still stuck (it started inside a wall): don't move on this axis
            }
        }
        center = next;
    }
    return center;
}

}  // namespace ae
