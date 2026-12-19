#include "adventure/scene/FlyCamera.h"

#include "adventure/core/Input.h"

#include <glm/common.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace ae {

FlyCameraInput readFlyCameraInput(const Input& input, FlyCameraSources sources) {
    FlyCameraInput out;
    if (sources.keyboard) {
        auto axis = [&](Key positive, Key negative) {
            return static_cast<float>(input.keyDown(positive)) - static_cast<float>(input.keyDown(negative));
        };
        out.move = {axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::W, Key::S)};
        out.fast = input.keyDown(Key::LeftShift) || input.keyDown(Key::RightShift);
    }
    if (sources.mouse) {
        out.lookDelta = input.mouseDelta();
    }

    if (sources.gamepad && input.gamepadConnected()) {
        const glm::vec2 left = input.gamepadStick(GamepadAxis::LeftX, GamepadAxis::LeftY);
        const float vertical = input.gamepadAxis(GamepadAxis::RightTrigger) - input.gamepadAxis(GamepadAxis::LeftTrigger);
        // Stick up is negative Y, and up means forward.
        out.move += glm::vec3(left.x, vertical, -left.y);
        out.move = glm::clamp(out.move, glm::vec3(-1.0f), glm::vec3(1.0f));
        out.lookRate = input.gamepadStick(GamepadAxis::RightX, GamepadAxis::RightY);
        out.fast = out.fast || input.gamepadDown(GamepadButton::LeftStick);
    }
    return out;
}

void FlyCamera::update(float dt, const FlyCameraInput& input) {
    yaw += input.lookDelta.x * lookSensitivity + input.lookRate.x * stickLookSpeed * dt;
    pitch -= input.lookDelta.y * lookSensitivity + input.lookRate.y * stickLookSpeed * dt;
    pitch = std::clamp(pitch, -89.0f, 89.0f);

    const glm::vec3 f = forward();
    const glm::vec3 right = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
    const glm::vec3 up(0, 1, 0);

    const float speed = moveSpeed * (input.fast ? 4.0f : 1.0f) * dt;
    position += (f * input.move.z + right * input.move.x + up * input.move.y) * speed;
}

glm::vec3 FlyCamera::forward() const {
    const float y = glm::radians(yaw);
    const float p = glm::radians(pitch);
    return glm::normalize(glm::vec3(std::cos(y) * std::cos(p), std::sin(p), std::sin(y) * std::cos(p)));
}

glm::mat4 FlyCamera::view() const {
    return glm::lookAt(position, position + forward(), glm::vec3(0, 1, 0));
}

glm::mat4 FlyCamera::projection(float aspect) const {
    glm::mat4 proj = glm::perspective(glm::radians(fovY), aspect, nearPlane, farPlane);
    proj[1][1] *= -1.0f;  // flip Y for Vulkan
    return proj;
}

}  // namespace ae
