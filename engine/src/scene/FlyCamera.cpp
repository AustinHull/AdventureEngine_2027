#include "adventure/scene/FlyCamera.h"

#include <SDL3/SDL_keyboard.h>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace ae {

FlyCameraInput readFlyCameraKeys() {
    const bool* keys = SDL_GetKeyboardState(nullptr);
    FlyCameraInput input;
    if (keys == nullptr) {
        return input;
    }
    input.move.z = static_cast<float>(keys[SDL_SCANCODE_W]) - static_cast<float>(keys[SDL_SCANCODE_S]);
    input.move.x = static_cast<float>(keys[SDL_SCANCODE_D]) - static_cast<float>(keys[SDL_SCANCODE_A]);
    input.move.y = static_cast<float>(keys[SDL_SCANCODE_E]) - static_cast<float>(keys[SDL_SCANCODE_Q]);
    input.fast = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
    return input;
}

void FlyCamera::update(float dt, const FlyCameraInput& input) {
    yaw += input.lookDelta.x * lookSensitivity;
    pitch -= input.lookDelta.y * lookSensitivity;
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
