#include "adventure/scene/Camera2D.h"

namespace ae {

glm::mat4 Camera2D::viewProjection() const {
    // Map [left, right] to [-1, 1] in x and [top, bottom] to [-1, 1] in y.
    // GLM matrices are column-major: m[column][row].
    const glm::vec2 tl = topLeft();
    const glm::vec2 size = visibleSize();
    glm::mat4 m(1.0f);
    m[0][0] = 2.0f / size.x;
    m[1][1] = 2.0f / size.y;
    m[3][0] = -1.0f - tl.x * m[0][0];
    m[3][1] = -1.0f - tl.y * m[1][1];
    // z stays 0 (and the 2D pipeline has no depth test): draw order comes from
    // sorting sprites, not from depth.
    return m;
}

Camera2D Camera2D::screen(glm::vec2 viewportSize) {
    Camera2D camera;
    camera.viewportSize = viewportSize;
    camera.zoom = 1.0f;
    camera.position = viewportSize * 0.5f;
    return camera;
}

}  // namespace ae
