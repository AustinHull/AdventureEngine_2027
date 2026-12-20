#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace ae {

class Input;

// What the camera should do this frame.
struct FlyCameraInput {
    glm::vec3 move{0.0f};       // x = right, y = up, z = forward; each in [-1, 1]
    glm::vec2 lookDelta{0.0f};  // mouse movement in pixels (a distance: already per frame)
    glm::vec2 lookRate{0.0f};   // gamepad stick, -1..1 (a speed: scaled by dt)
    bool fast = false;
};

// Which devices may drive the camera this frame.
struct FlyCameraSources {
    bool keyboard = true;
    bool mouse = true;  // mouse movement turns the camera
    bool gamepad = true;
};

// Gathers fly controls from the enabled devices:
//   move   WASD, Q/E down/up; or the left stick, triggers down/up
//   look   mouse movement; or the right stick
//   fast   Shift; or pressing the left stick in
FlyCameraInput readFlyCameraInput(const Input& input, FlyCameraSources sources = {});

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
    float stickLookSpeed = 120.0f;   // degrees per second at full stick

    void update(float dt, const FlyCameraInput& input);

    glm::vec3 forward() const;
    glm::vec3 right() const;  // horizontal, perpendicular to forward
    glm::vec3 up() const;     // perpendicular to forward and right
    glm::mat4 view() const;

    // Editor-style controls. All keep the camera level (no roll).
    // Turns to face `target` from where the camera is.
    void lookAt(const glm::vec3& target);
    // Circles around `pivot` at the same distance, by yaw/pitch degrees.
    void orbit(const glm::vec3& pivot, float yawDegrees, float pitchDegrees);
    // Slides sideways and up/down, in world units, without turning.
    void pan(float rightAmount, float upAmount);
    // Moves along the view direction (positive = forward).
    void dolly(float amount) { position += forward() * amount; }
    // Places the camera to frame a sphere (center, radius), keeping its
    // direction: the sphere just fits the vertical field of view.
    void frame(const glm::vec3& center, float radius);
    // Vulkan's clip space has +Y down and depth 0..1, so the projection flips
    // Y. (GLM_FORCE_DEPTH_ZERO_TO_ONE handles the depth range.)
    glm::mat4 projection(float aspect) const;
};

}  // namespace ae
