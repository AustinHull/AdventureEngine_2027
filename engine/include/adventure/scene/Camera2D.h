#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

namespace ae {

// An orthographic camera for 2D: no perspective, so objects keep their size
// at any distance.
//
// 2D world coordinates have x to the right and y DOWN, like screen pixels and
// like the rows of a tilemap. Vulkan's clip space also has y down, so the
// projection needs no flip (unlike FlyCamera's).
//
//   position  the world point at the center of the screen
//   zoom      screen pixels per world unit (3 = each world unit is 3 pixels)
struct Camera2D {
    glm::vec2 position{0.0f};
    float zoom = 1.0f;
    glm::vec2 viewportSize{1280.0f, 720.0f};  // in pixels

    // World units visible on screen.
    glm::vec2 visibleSize() const { return viewportSize / zoom; }
    glm::vec2 topLeft() const { return position - visibleSize() * 0.5f; }
    glm::vec2 bottomRight() const { return position + visibleSize() * 0.5f; }

    // World -> clip space: the visible rectangle maps to x, y in [-1, 1].
    glm::mat4 viewProjection() const;

    glm::vec2 worldToScreen(glm::vec2 world) const { return (world - topLeft()) * zoom; }
    glm::vec2 screenToWorld(glm::vec2 screen) const { return topLeft() + screen / zoom; }

    // A camera whose world units are screen pixels, origin at the top-left:
    // for HUD text and UI drawn on top of the game.
    static Camera2D screen(glm::vec2 viewportSize);
};

}  // namespace ae
