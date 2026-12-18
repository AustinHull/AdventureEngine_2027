#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace ae {

// What the camera should do this frame, gathered from input by the app.
struct FlyCameraInput {
    glm::vec3 move{0.0f};       // x = right, y = up, z = forward; each in [-1, 1]
    glm::vec2 lookDelta{0.0f};  // mouse movement in pixels
    bool fast = false;
};

// Reads WASD (move), Q/E (down/up) and Shift (fast) from the keyboard.
// The caller supplies mouse movement (it decides when looking is active).
FlyCameraInput readFlyCameraKeys();

// A free-flying first-person camera: yaw/pitch plus position.
class FlyCamera {
public:
    glm::vec3 position{0.0f, 2.0f, 6.0f};
    float yaw = -90.0f;  // degrees; -90 looks down -Z
    float pitch = -12.0f;
    float fovY = 60.0f;  // degrees
    float nearPlane = 0.05f;
    float farPlane = 200.0f;
    float moveSpeed = 4.0f;          // units per second
    float lookSensitivity = 0.12f;   // degrees per pixel

    void update(float dt, const FlyCameraInput& input);

    glm::vec3 forward() const;
    glm::mat4 view() const;
    // Vulkan's clip space has +Y down and depth 0..1, so the projection flips
    // Y. (GLM_FORCE_DEPTH_ZERO_TO_ONE handles the depth range.)
    glm::mat4 projection(float aspect) const;
};

}  // namespace ae
